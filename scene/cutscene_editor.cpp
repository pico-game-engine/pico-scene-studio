#include "cutscene_editor.hpp"
#include "cutscene_path.hpp"
#include "tile_workspace.hpp"
#include <QDialogButtonBox>
#include <QComboBox>
#include <QCheckBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QShortcut>
#include <QSlider>
#include <QSplitter>
#include <QTableWidget>
#include <QToolButton>
#include <QVBoxLayout>

namespace studio_nodes {
namespace {
using namespace cutscene;

QPushButton *push(QHBoxLayout *layout,QString text,std::function<void()> run={}) {
    auto *button=new QPushButton(text);
    button->setAutoDefault(false);
    layout->addWidget(button);
    if(run)QObject::connect(button,&QPushButton::clicked,button,run);
    return button;
}

class Workspace final : public QDialog {
    const Scene &scene;
    Scene copy;
    const logic::Graph graph;
    int index;
    bool creating;
    Draft d,initial,before;
    QList<Draft> undo,redo;
    std::optional<Clip> clipboard;
    QMap<QString,QString> labels;
    QMap<QString,Data> external;
    Strip *strip=new Strip(d);
    Bin *bin=new Bin;
    QWidget *shelf=new QWidget;
    Monitor *monitor;
    PathView *path=nullptr;
    QWidget *tiles=nullptr;
    QLineEdit *name=new QLineEdit;
    QSpinBox *length=new QSpinBox;
    QSlider *scrub=new QSlider(Qt::Horizontal);
    QLabel *time=new QLabel,*line=new QLabel,*status=new QLabel;
    QPushButton *play,*edit,*remove,*library,*mode=nullptr;
    QMenu *commands=new QMenu(this),*addition=new QMenu(this);
    QTimer timer;
    QElapsedTimer clock;
    int origin=0,previous=-1;
    TrackPlayer player;
    PlayState mix;
    Data baked;
    QString issue;
    std::function<void(logic::Graph)> apply;
    std::function<void()> updateCommands;
    QString title(QString k) const {return labels.value(k,"Missing prop");}
    bool linked(QString id) const {
        int uses=0;
        for(auto &c:d.clips)if(c.source==id)++uses;
        return uses>1 || external.contains(id);
    }
    bool protectedSource(QString id) const {
        for(int i=0;i<d.clips.size();++i)if(d.clips[i].source==id && d.fixed(i))return true;
        return false;
    }
    void halt() {
        timer.stop();player.stop();mix=PlayState();play->setText("Play");
    }
    void seek(int at) {halt();scrub->setValue(at);}
    QSet<int> animated;
    void sample() {
        int at=scrub->value();
        strip->playhead=at;strip->viewport()->update();
        time->setText(QString::number(at/1000.,'f',3)+" s");
        if(!issue.isEmpty())return;
        if(tiles)scrubTileCut(tiles,baked,at);
        else {
            copy=scene;
            monitor->scrubCut(copy,scene,baked,at);
            path->shot=monitor->view();
            if(path->isVisible()) {
                if(!animated.isEmpty())path->updateObjects(animated);
                else path->update();
            }
        }
        line->clear();
        if(timer.isActive())mix.advance(qMax(0,at-previous),[](const QString &){});
        const Plan plan(baked);
        for(auto &cue:plan.cues) {
            int tick=cue[0].toInt();
            if(tick>at)break;
            if(cue[1]=="message") {
                if(at-tick<2500)line->setText(cue[2].toString());
            } else if(timer.isActive() && tick>previous) {
                if(cue[1]=="music")mix.startMusic(cue[2].toString());
                else mix.requestEffect(cue[2].toString(),false);
            }
        }
        if(timer.isActive())player.sync(mix);
        previous=at;
    }
    void refresh() {
        halt();
        baked=d.data();
        issue=prepare(scene,baked);
        play->setEnabled(issue.isEmpty());
        status->setText(issue.isEmpty()?QString():issue);
        if(path && issue.isEmpty()) {
            path->path.clear();
            // Include the previous selection once to restore removed motion.
            auto previous=animated;
            animated.clear();
            for(auto v:baked["frames"].toArray()) {
                auto r=v.toArray();
                if(r.at(1)=="camera")path->path[r.at(0).toInt()]=r;
                else if(!cue(r.at(1).toString())) {
                    int slot=scene.objectIndex(QUuid(r.at(1).toString()));
                    if(slot>=0)animated.insert(slot);
                }
            }
            previous.subtract(animated);
            if(!previous.isEmpty()) {
                copy=scene;
                path->updateObjects(previous);
            }
        }
        strip->viewport()->update();
        if(path)path->update();
        sample();
    }
    void controls() {
        edit->setEnabled(!d.fixed(d.current.clip));
        remove->setEnabled(!d.fixed(d.current.clip));
        remove->setText(d.current.key<0?"Remove clip":"Remove key");
        edit->setText(d.current.key<0?"Edit clip":"Edit key");
        if(updateCommands)updateCommands();
        if(path)path->update();
        strip->viewport()->update();
    }
    void sync() {
        QSignalBlocker b(name),l(length),s(scrub);
        name->setText(d.name);length->setValue(d.duration);
        scrub->setMaximum(d.duration);
        strip->rebuild();controls();
        auto id=bin->currentItem()?bin->currentItem()->data(Qt::UserRole).toString():QString();
        bin->clear();
        auto entries=external;
        entries.insert(d.sources);
        for(auto i=entries.begin();i!=entries.end();++i) {
            auto src=i.value();
            QStringList tracks;
            for(auto r:src["frames"].toArray()) {
                auto text=title(r.toArray()[1].toString());
                if(!tracks.contains(text))tracks<<text;
            }
            auto *item=new QListWidgetItem(src["name"].toString()+"  ·  "+QString::number(src["duration"].toInt()/1000.)+"s",bin);
            item->setData(Qt::UserRole,i.key());
            item->setToolTip(tracks.join(", ")+(linked(i.key())?" · Linked":""));
            if(i.key()==id)bin->setCurrentItem(item);
        }
        bin->sortItems();
        if(!bin->currentItem())bin->setCurrentRow(0);
        refresh();
    }
    void begin() {halt();before=d;}
    void finish() {
        if(before.data()!=d.data()) {
            undo.append(before);if(undo.size()>60)undo.removeFirst();
            redo.clear();
        }
        sync();
    }
    void history(QList<Draft> &from,QList<Draft> &to) {
        if(from.isEmpty())return;
        to<<d;d=from.takeLast();sync();
    }
    void choose(Selection s,bool extend=false) {
        d.select(s,extend);
        if(s.key>=0)seek(d.clips[s.clip].time(d.frames(s.clip).at(s.key).toArray().at(0).toInt()));
        controls();
    }
    void toggle() {
        if(timer.isActive()){halt();return;}
        if(!issue.isEmpty())return;
        if(scrub->value()==d.duration)scrub->setValue(0);
        origin=scrub->value();previous=origin-1;clock.start();timer.start(33);
        play->setText("Pause");sample();
    }
    void commit() {
        halt();
        if(creating || d.data()!=initial.data()) {
            auto next=graph;
            auto error=cutscene::update(scene,next,index,d.data());
            if(!error.isEmpty()){status->setText(error);return;}
            QStringList affected;
            for(int i=0;i<next.size();++i)if(i!=index && graph[i].value!=next[i].value)
                affected<<read(next[i].value)["name"].toString();
            if(!affected.isEmpty() && QMessageBox::question(this,"Update linked clips",
                "Also update "+affected.join(", ")+"?",QMessageBox::Apply|QMessageBox::Cancel,QMessageBox::Cancel)!=QMessageBox::Apply)return;
            apply(std::move(next));
        }
        accept();
    }
    void place(Clip c) {
        if(c.end()>60000){status->setText("The clip extends past 60 seconds.");return;}
        auto rows=d.sources.value(c.source,external.value(c.source))["frames"].toArray();
        if(rows.isEmpty())return;
        for(auto r:rows)if(d.locked.contains(c.track(r.toArray()[1].toString()))) {
            status->setText("Unlock the track first.");return;
        }
        begin();
        if(!d.sources.contains(c.source))d.sources[c.source]=external[c.source];
        d.duration=qMax(d.duration,c.end());
        d.clips<<c;d.select({int(d.clips.size())-1,-1});finish();
    }
    void insert(QString id,int at) {
        int len=d.sources.value(id,external.value(id))["duration"].toInt();
        place({id,at,len,0,len});
    }
    void erase() {
        auto s=d.current;
        if(d.fixed(s.clip))return;
        auto id=d.clips[s.clip].source;
        auto rows=d.frames(s.clip);
        if(s.key>=0) {
            if(protectedSource(id))return;
            if(rows.size()==1){status->setText("Last key. Select the clip body and remove this use.");return;}
            if(linked(id) && QMessageBox::question(this,"Remove shared key",
                "Remove this key from every linked use?",QMessageBox::Yes|QMessageBox::No,QMessageBox::No)!=QMessageBox::Yes)return;
            begin();rows.removeAt(s.key);d.sources[id]["frames"]=rows;d.select({s.clip,-1});
        } else {
            begin();d.clips.removeAt(s.clip);d.select({});
        }
        finish();
    }
    void split() {
        int i=d.current.clip,at=scrub->value();
        if(d.fixed(i))return;
        auto a=d.clips[i],b=a;
        int local=a.localTime(at);
        if(a.loops!=1 || local<=a.in || local>=a.out) {
            status->setText("Place the playhead inside a single repetition to split.");return;
        }
        begin();a.out=b.in=local;a.length=at-a.start;b.length-=a.length;b.start=at;
        d.clips[i]=a;d.clips<<b;d.select({int(d.clips.size())-1,-1});finish();
    }
    void compound() {
        if(d.selected.size()<2 || !issue.isEmpty())return;
        int start=d.duration,end=0;
        auto ids=d.selected.values();
        std::sort(ids.begin(),ids.end(),std::greater<int>());
        Draft group=d;
        group.clips.clear();group.muted.clear();
        for(int i:ids) {
            if(d.fixed(i))return;
            group.clips.prepend(d.clips[i]);
            start=qMin(start,d.clips[i].start);end=qMax(end,d.clips[i].end());
        }
        for(auto &c:group.clips)c.start-=start;
        Data data;
        auto error=group.bake(scene,data);
        if(!error.isEmpty()){status->setText(error);return;}
        auto label=QInputDialog::getText(this,"Compound clip","Name").trimmed();
        if(label.isEmpty())return;
        begin();
        for(int i:ids)d.clips.removeAt(i);
        auto id=d.add(label,end-start,data["frames"].toArray());
        d.clips.append({id,start,end-start,0,end-start});
        d.select({int(d.clips.size())-1,-1});finish();
    }
    void curve() {
        auto s=d.current;
        if(d.fixed(s.clip) || s.key<0)return;
        auto r=d.frames(s.clip).at(s.key).toArray();
        if(r.at(1)!="camera" || protectedSource(d.clips[s.clip].source))return;
        begin();
        if(r.size()==8)r.removeLast();
        else r.append(Row{Row{-.5,0,0},Row{.5,0,0}});
        d.replace(s,r);finish();
    }
    void properties(int i,QString id,int selected,bool adding=false);
    void editCurrent() {
        auto s=d.current;
        if(!d.fixed(s.clip))properties(s.clip,d.clips[s.clip].source,s.key);
    }
    void addKey(QString k,bool record=false);
    void buildMenus();
    void shelfAction(QString id,int action);
    void arrange(const Library &assets);
public:
    Workspace(QWidget *parent,const Scene &source,const Library &assets,const logic::Graph &g,int node,
              const std::function<QString(QString)> &propName,std::function<void(logic::Graph)> commit,bool create)
        :QDialog(parent),scene(source),copy(source),graph(g),index(node),creating(create),apply(std::move(commit)) {
        setObjectName("CutsceneEditor");setWindowTitle(creating?"New cutscene · Game starts":"Edit cutscene");resize(1040,726);
        setWindowFlag(Qt::WindowMaximizeButtonHint);
        auto data=read(graph[index].value);
        d.name=data["name"].toString("Intro");d.duration=data["duration"].toInt(1500);
        d.load(data);
        labels={{"camera","Camera"},{"player","Player"},{"message","Dialogue"},{"music","Music"},{"sound","Sound FX"}};
        for(int i=0;i<scene.objects.size();++i)if(scene.canOpen(-1,i)) {
            auto id=scene.objects[i].id.toString(QUuid::WithoutBraces);
            labels[id]=propName(id);
        }
        for(int i=0;i<g.size();++i)if(i!=index && g[i].op=="cutscene") {
            auto sources=read(g[i].value)["sources"].toObject();
            for(auto it=sources.begin();it!=sources.end();++it)external[it.key()]=it.value().toObject();
        }
        for(int i=0;i<d.clips.size();++i)if(d.tracks(i).contains("camera")){d.select({i,-1});break;}
        initial=d;
        arrange(assets);buildMenus();
        QTimer::singleShot(0,this,[this]{
            if(path)path->resetScene();
            sync();
            if(path)path->fit();
            strip->setFocus();
        });
    }
    ~Workspace() override {
        halt();
        if(path)path->endSession();
        monitor->endSession();
    }
};

void Workspace::arrange(const Library &assets) {
    auto *layout=new QVBoxLayout(this);
    auto *top=new QHBoxLayout;
    layout->addLayout(top);
    name->setObjectName("SequenceName");name->setAccessibleName("Sequence name");name->setMaxLength(13);
    name->setMinimumWidth(60);name->setMaximumWidth(185);
    length->setAccessibleName("Duration in milliseconds");length->setRange(1,60000);length->setSuffix(" ms");
    if(creating)top->addWidget(new QLabel("Game starts"));
    top->addWidget(name,1);top->addWidget(length);top->addStretch();
    auto *splitter=new QSplitter(Qt::Vertical);
    splitter->setChildrenCollapsible(false);
    layout->addWidget(splitter,1);
    auto *upper=new QWidget;
    auto *views=new QHBoxLayout(upper);views->setContentsMargins(0,0,0,0);
    splitter->addWidget(upper);
    views->addWidget(shelf);shelf->hide();shelf->setMaximumWidth(230);
    auto *list=new QVBoxLayout(shelf);list->setContentsMargins(0,0,0,0);
    bin->setAccessibleName("Clip library");bin->setMinimumWidth(120);
    bin->setDragEnabled(true);bin->setDragDropMode(QAbstractItemView::DragOnly);
    list->addWidget(bin);
    auto *use=new QHBoxLayout;list->addLayout(use);
    auto pick=[this](int n){if(auto *item=bin->currentItem())shelfAction(item->data(Qt::UserRole).toString(),n);};
    push(use,"Insert",[pick]{pick(0);});push(use,"Delete source",[pick]{pick(2);});
    library=push(top,"Library");library->setCheckable(true);
    connect(library,&QPushButton::toggled,shelf,&QWidget::setVisible);
    monitor=new Monitor(copy,assets);monitor->setParent(upper);
    if(scene.tiles) {
        monitor->hide();tiles=tileCutPreview(*copy.tiles,upper);
        views->addWidget(tiles,1);
    } else {
        path=new PathView(copy,assets,d);views->addWidget(path,3);
        views->addWidget(monitor,2);
        mode=push(top,"3D path");mode->setCheckable(true);mode->setChecked(true);
        connect(mode,&QPushButton::toggled,this,[this](bool show){
            path->setVisible(show);if(show)path->rebuild(copy);
        });
        push(top,"Frame path",[this]{mode->setChecked(true);path->fit();});
        auto *record=push(top,"Add camera key",[this]{addKey("camera",true);});
        record->setObjectName("RecordCamera");
        record->setToolTip("Capture X, Z, height and yaw from the free view at the playhead. Playback stays level.");
        connect(mode,&QPushButton::toggled,record,&QPushButton::setEnabled);
    }
    auto *lower=new QWidget;
    auto *bottom=new QVBoxLayout(lower);bottom->setContentsMargins(0,0,0,0);
    line->setAlignment(Qt::AlignCenter);line->setTextFormat(Qt::PlainText);
    line->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);bottom->addWidget(line);
    auto *bar=new QHBoxLayout;bottom->addLayout(bar);
    play=push(bar,"Play",[this]{toggle();});
    play->setToolTip("Play from here or pause (Space)");
    time->setMinimumWidth(65);bar->addWidget(time);
    scrub->setObjectName("SequenceTime");scrub->setAccessibleName("Playhead in milliseconds");
    bar->addWidget(scrub,1);
    auto *add=push(bar,"Add");add->setMenu(addition);
    edit=push(bar,"Edit clip",[this]{editCurrent();});
    remove=push(bar,"Remove clip",[this]{erase();});
    auto *more=push(bar,"More");more->setMenu(commands);
    bottom->addWidget(strip,1);
    splitter->addWidget(lower);splitter->setSizes({360,295});
    status->setWordWrap(true);status->setTextFormat(Qt::PlainText);
    status->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    auto *footer=new QHBoxLayout;layout->addLayout(footer);
    footer->addWidget(status,1);
    auto *buttons=new QDialogButtonBox(QDialogButtonBox::Apply|QDialogButtonBox::Cancel);
    footer->addWidget(buttons);
    connect(buttons,&QDialogButtonBox::rejected,this,&QDialog::reject);
    connect(buttons->button(QDialogButtonBox::Apply),&QPushButton::clicked,this,[this]{commit();});
    connect(name,&QLineEdit::textChanged,this,[this]{d.name=name->text();refresh();});
    connect(length,&QSpinBox::valueChanged,this,[this]{
        d.duration=length->value();scrub->setMaximum(d.duration);strip->updateRange();refresh();
    });
    connect(scrub,&QSlider::sliderPressed,this,[this]{halt();});
    connect(scrub,&QSlider::valueChanged,this,[this]{sample();});
    connect(&timer,&QTimer::timeout,this,[this] {
        scrub->setValue(qMin<qint64>(origin+clock.elapsed(),d.duration));
        if(scrub->value()==d.duration)halt();
    });
    strip->title=[this](QString k){return title(k);};
    strip->seek=[this](int at){seek(at);};
    strip->insert=[this](QString id,int at){insert(id,at);};
    auto wire=[this](auto *widget) {
        widget->choose=[this](Selection s,bool extend){choose(s,extend);};
        widget->changed=[this]{refresh();};
        widget->begin=[this]{begin();};
        widget->finish=[this]{finish();};
        widget->edit=[this]{editCurrent();};
        widget->popup=[this](QPoint p){commands->exec(p);};
    };
    wire(strip);if(path)wire(path);
    bin->menu=[this](QString id,QPoint p) {
        QMenu m;
        auto *edit=m.addAction("Edit source");
        auto *place=m.addAction("Insert clip");
        auto *del=m.addAction("Delete source");
        auto *choice=m.exec(p);
        if(choice)shelfAction(id,choice==edit?1:choice==place?0:2);
        Q_UNUSED(del)
    };
    connect(bin,&QListWidget::itemActivated,this,[pick]{pick(1);});
    auto *f10=new QShortcut(QKeySequence(Qt::Key_F10),this);
    connect(f10,&QShortcut::activated,this,[this,more]{commands->exec(more->mapToGlobal(QPoint(0,more->height())));});
}

void Workspace::shelfAction(QString id,int action) {
    if(action==0){insert(id,scrub->value());return;}
    if(action==1){properties(-1,id,-1);return;}
    if(!d.sources.contains(id)) {
        status->setText("This source belongs to another cutscene. Remove it there.");return;
    }
    for(auto &c:d.clips)if(c.source==id){status->setText("Remove the clip placements before deleting this source.");return;}
    const auto message=external.contains(id)?
        "Remove this local copy? Linked cutscenes keep the source available in Library.":
        "Delete "+d.sources[id]["name"].toString()+" from the library?";
    if(QMessageBox::question(this,"Delete source",message,
       QMessageBox::Yes|QMessageBox::No,QMessageBox::No)!=QMessageBox::Yes)return;
    begin();d.sources.remove(id);finish();
}

void Workspace::buildMenus() {
    for(auto k:QStringList{"camera","player","message","music","sound"}) {
        if(k=="player" && !tiles)continue;
        addition->addAction(title(k),this,[this,k]{addKey(k);});
    }
    if(!tiles) {
        auto *props=addition->addMenu("Prop motion");
        for(auto id:labels.keys())if(!QUuid(id).isNull())props->addAction(title(id),this,[this,id]{addKey(id);});
        props->setEnabled(!props->isEmpty());
        auto *shots=addition->addMenu("Camera moves");
        for(auto label:QStringList{"Dolly in","Dolly out","Pan","Crane","Orbit","Fly through","Close-up"}) {
            shots->addAction(label,this,[this,label]{
                int at=scrub->value();
                if(at>58000 || d.locked.contains("camera")){status->setText("Unlock Camera and leave two seconds free.");return;}
                auto pose=monitor->view();
                auto a=qDegreesToRadians(pose.heading);
                auto dir=QPointF(cos(a),sin(a));
                auto p=pose.eye;
                if(label=="Close-up")p+=dir;
                double travel=label=="Dolly out"?-1:label=="Dolly in"?1:label=="Fly through"?4:0;
                Row rows{Row{0,"camera",p.x(),p.y(),pose.height,pose.heading,1},
                    Row{2000,"camera",p.x()+travel*dir.x(),p.y()+travel*dir.y(),
                        pose.height+(label=="Crane"?2:0),pose.heading+(label=="Pan"?90:0),1}};
                begin();
                Clip c{d.add(label,2000,rows),at,2000,0,2000};
                if(label=="Orbit"){c.aim="orbit";c.point=p+dir*2;}
                d.clips<<c;d.select({int(d.clips.size())-1,-1});
                d.duration=qMax(d.duration,c.end());finish();
            });
        }
    }
    auto command=[this](QString text,QKeySequence key,std::function<void()> run){
        auto *action=commands->addAction(text,this,run);
        if(!key.isEmpty()){action->setShortcut(key);action->setShortcutContext(Qt::WidgetWithChildrenShortcut);strip->addAction(action);}
        return action;
    };
    auto *change=command("Edit clip",{},[this]{editCurrent();});
    auto *bezier=command("Bézier handles",{},[this]{curve();});
    auto *unique=command("Make unique",{},[this] {
        int i=d.current.clip;
        if(d.fixed(i))return;
        begin();auto &c=d.clips[i];auto src=d.sources[c.source];
        c.source=d.add(src["name"].toString()+" copy",src["duration"].toInt(),src["frames"].toArray());finish();
    });
    auto *divide=command("Split at playhead",QKeySequence("Ctrl+K"),[this]{split();});
    auto *group=command("Create compound clip…",{},[this]{compound();});
    auto *duplicate=command("Duplicate clip",QKeySequence("Ctrl+D"),[this] {
        if(d.current.clip<0)return;
        auto c=d.clips[d.current.clip];c.start=c.end();place(c);
    });
    auto *copyClip=command("Copy clip",QKeySequence::Copy,[this]{if(d.current.clip>=0)clipboard=d.clips[d.current.clip];updateCommands();});
    auto *paste=command("Paste at playhead",QKeySequence::Paste,[this]{if(clipboard){auto c=*clipboard;c.start=scrub->value();place(c);}});
    auto *del=command("Remove clip",QKeySequence::Delete,[this]{erase();});
    commands->addSeparator();
    auto *back=command("Undo",QKeySequence::Undo,[this]{history(undo,redo);});
    auto *forward=command("Redo",QKeySequence::Redo,[this]{history(redo,undo);});
    auto *snap=command("Snap",{},[this]{strip->snap=!strip->snap;});snap->setCheckable(true);snap->setChecked(true);
    command("Zoom in",QKeySequence::ZoomIn,[this]{strip->zoomBy(1.5);});
    command("Zoom out",QKeySequence::ZoomOut,[this]{strip->zoomBy(1/1.5);});
    command("Fit timeline",{},[this]{strip->zoomBy(0);});
    auto *space=new QShortcut(QKeySequence(Qt::Key_Space),strip);
    connect(space,&QShortcut::activated,this,[this]{toggle();});
    updateCommands=[=] {
        auto s=d.current;bool can=!d.fixed(s.clip);
        change->setText(s.key>=0?"Edit key…":"Edit clip…");del->setText(remove->text());
        for(auto a:{change,unique,divide,del,duplicate})a->setEnabled(can);
        group->setVisible(d.selected.size()>1);
        copyClip->setEnabled(s.clip>=0);paste->setEnabled(clipboard.has_value());
        back->setEnabled(!undo.isEmpty());forward->setEnabled(!redo.isEmpty());
        auto r=d.frames(s.clip).at(s.key).toArray();
        bezier->setVisible(path && can && r.at(1)=="camera");
        bezier->setText(r.size()==8?"Remove Bézier handles":"Add Bézier handles");
    };
    connect(commands,&QMenu::aboutToShow,this,updateCommands);
}

void Workspace::addKey(QString k,bool record) {
    halt();
    if(d.locked.contains(k)){status->setText("Unlock the track first.");return;}
    int at=scrub->value();
    Row r{0,k,0,0,0,0,1};
    if(cue(k)) {
        if(k=="message") {
            auto text=QInputDialog::getText(this,"Dialogue","Line (up to 36 characters)");
            if(text.trimmed().isEmpty())return;
            r={0,k,text};
        } else {
            QStringList names,values;
            for(int i=0;i<graph.size();++i) {
                auto &n=graph[i];
                if((k=="music"?logic::musicClip(n.op):logic::effectClip(n.op)) &&
                    !n.value.isEmpty() && !n.value.startsWith("arg.")) {
                    names<<n.value.section('|',0,0)+QString(" · node %1").arg(i+1);values<<n.value;
                }
            }
            if(names.isEmpty()){status->setText("Add a "+title(k)+" node with a clip to this scene first.");return;}
            auto label=QInputDialog::getItem(this,title(k),"Clip",names,0,false);
            if(label.isEmpty())return;
            r={0,k,values[names.indexOf(label)]};
        }
    } else {
        auto pose=record?path->view():monitor->view();
        if(tiles)r={0,k,scene.tiles->start().x(),scene.tiles->start().y(),0,0,1};
        else if(k=="camera")r={0,k,pose.eye.x(),pose.eye.y(),pose.height,pose.heading,1};
        if(!record && issue.isEmpty()) {
            auto track=Plan(baked).tracks.value(k);
            if(!track.isEmpty()) {
                QStringList ignored;
                auto p=KeyPose::sample(track,at,at,ignored);
                r={0,k,p.point.x(),p.point.y(),p.height,p.yaw,p.scale};
            }
        }
        int i=d.current.clip;
        auto inside=[&](int n){return n>=0 && d.tracks(n).contains(k) && at>=d.clips[n].start && at<=d.clips[n].end();};
        if(!inside(i)) {
            i=-1;
            for(int j=0;j<d.clips.size();++j)if(inside(j)){i=j;break;}
        }
        if(i>=0) {
            auto &c=d.clips[i];
            if(d.fixed(i) || protectedSource(c.source)){status->setText("Unlock the linked clip first.");return;}
            int local=c.localTime(at);
            if(k=="camera" && (c.relative || c.aim=="follow" || c.aim=="orbit")) {
                status->setText("Use free yaw or a look-at mode with absolute positions to record a camera key.");return;
            }
            auto rows=d.frames(i);
            QString original=k;
            for(int j=0;j<rows.size();++j) {
                auto f=rows.at(j).toArray();
                if(c.track(f.at(1).toString())!=k)continue;
                original=f.at(1).toString();
                if(f.at(0).toInt()==local) {
                    choose({i,j});
                    if(!record){editCurrent();return;}
                    if(QMessageBox::question(this,"Replace camera key","Replace the selected source key with this view?",
                        QMessageBox::Yes|QMessageBox::No,QMessageBox::No)!=QMessageBox::Yes)return;
                    begin();r[0]=local;
                    if(f.size()==8)r.append(f.at(7));
                    d.replace({i,j},r);finish();return;
                }
            }
            begin();r[0]=local;r[1]=original;rows.append(r);
            d.sources[c.source]["frames"]=rows;d.select({i,int(rows.size())-1});
            if(record)finish();
            else properties(i,c.source,d.current.key,true);
            return;
        }
    }
    int len=qMax(1,qMin(60000-at,k=="message"?2500:cue(k)?500:1500));
    if(at+len>60000){status->setText("Move the playhead before 60 seconds.");return;}
    begin();
    auto label=cue(k)?r.at(2).toString().section('|',0,0):title(k);
    auto id=d.add(label,len,{r});
    d.duration=qMax(d.duration,at+len);
    d.clips.append({id,at,len,0,len});d.select({int(d.clips.size())-1,0});
    if(!cue(k) && !record)properties(d.current.clip,id,0,true);
    else finish();
}

void Workspace::properties(int i,QString id,int selected,bool adding) {
    halt();
    if(protectedSource(id)){status->setText("Unlock linked tracks to edit their source.");return;}
    auto source=d.sources.value(id,external.value(id));
    auto rows=source["frames"].toArray();
    Clip c;
    if(i>=0)c=d.clips[i];
    QDialog panel(this);
    panel.setObjectName("ClipProperties");
    panel.setWindowTitle(i<0?"Edit source":selected>=0?"Edit key":"Edit clip");
    auto *layout=new QVBoxLayout(&panel);
    auto *form=new QFormLayout;
    layout->addLayout(form);
    auto *label=new QLineEdit(source["name"].toString());
    form->addRow(linked(id)?"Shared source":"Source",label);
    auto spin=[](int value,int low=0,int limit=60000) {
        auto *s=new QSpinBox;s->setRange(low,limit);s->setValue(value);return s;
    };
    auto *duration=spin(source["duration"].toInt(),1);
    form->addRow("Source length (ms)",duration);
    QSpinBox *start=nullptr,*len=nullptr,*in=nullptr,*out=nullptr,*loops=nullptr;
    QComboBox *aim=nullptr,*target=nullptr,*bind=nullptr;
    QCheckBox *relative=nullptr;
    QDoubleSpinBox *px=nullptr,*pz=nullptr;
    if(i>=0) {
        auto *timing=new QHBoxLayout;
        start=spin(c.start);len=spin(c.length,1);loops=spin(c.loops,1,32);
        timing->addWidget(start);timing->addWidget(new QLabel("Length"));timing->addWidget(len);
        timing->addWidget(new QLabel("Loops"));timing->addWidget(loops);
        form->addRow("Start (ms)",timing);
        auto *trim=new QHBoxLayout;
        in=spin(c.in);out=spin(c.out,1);trim->addWidget(in);trim->addWidget(new QLabel("Out"));trim->addWidget(out);
        form->addRow("Trim in (ms)",trim);
        auto props=[&](QString selection) {
            auto *box=new QComboBox;box->addItem("Original",{});
            for(auto key:labels.keys())if(!QUuid(key).isNull())box->addItem(title(key),key);
            box->setCurrentIndex(qMax(0,box->findData(selection)));return box;
        };
        auto tracks=d.tracks(i);
        int count=0;
        for(auto k:tracks)if(!QUuid(k).isNull())++count;
        if(count==1){bind=props(c.bind);form->addRow("Animate prop",bind);}
        if(path && tracks.contains("camera")) {
            aim=new QComboBox;
            aim->addItem("Free yaw","");aim->addItem("Look at point","point");
            aim->addItem("Look at object","object");aim->addItem("Follow character","follow");
            aim->addItem("Face path","path");aim->addItem("Orbit","orbit");
            aim->setCurrentIndex(aim->findData(c.aim));
            target=props(c.target);target->setItemText(0,"Use point");
            auto *camera=new QHBoxLayout;camera->addWidget(aim);camera->addWidget(target);
            form->addRow("Camera",camera);
            relative=new QCheckBox("Relative to target");relative->setChecked(c.relative);
            auto *point=new QHBoxLayout;
            auto coord=[](double v){auto *s=new QDoubleSpinBox;s->setRange(-420,420);s->setDecimals(4);s->setValue(v);return s;};
            px=coord(c.point.x());pz=coord(c.point.y());point->addWidget(px);point->addWidget(pz);point->addWidget(relative);
            form->addRow("Target X / Z",point);
            auto visibility=[=] {
                auto k=aim->currentData().toString();
                target->setEnabled(k=="object" || k=="follow" || k=="orbit" || relative->isChecked());
                px->setEnabled(!target->currentIndex() && (k=="point" || k=="orbit" || relative->isChecked()));
                pz->setEnabled(px->isEnabled());
            };
            connect(aim,&QComboBox::currentIndexChanged,&panel,visibility);
            connect(target,&QComboBox::currentIndexChanged,&panel,visibility);
            connect(relative,&QCheckBox::toggled,&panel,visibility);visibility();
        }
    }
    auto *keys=new QTableWidget(rows.size(),8);
    keys->setObjectName("SequenceFrames");
    keys->setHorizontalHeaderLabels({"ms","Track","X",tiles?"Y":"Z","Height","Yaw (°)","Scale","Line or clip"});
    keys->setSelectionBehavior(QAbstractItemView::SelectRows);
    keys->setSelectionMode(QAbstractItemView::SingleSelection);
    bool motion=false,cues=false,prop=false;
    for(int j=0;j<rows.size();++j) {
        auto r=rows.at(j).toArray();
        auto k=r.at(1).toString();
        motion|=!cue(k);cues|=cue(k);prop|=!QUuid(k).isNull();
        for(int col=0;col<8;++col) {
            auto *cell=new QTableWidgetItem;
            if(col==1){cell->setText(title(k));cell->setFlags(cell->flags()&~Qt::ItemIsEditable);}
            else if(col==0 || (!cue(k) && col<7))cell->setText(QString::number(r.at(col).toDouble(),'g',16));
            else if(col==7 && k=="message")cell->setText(r.at(2).toString());
            else cell->setFlags(Qt::NoItemFlags);
            keys->setItem(j,col,cell);
        }
        if(k=="music" || k=="sound") {
            auto *box=new QComboBox;
            auto prior=r.at(2).toString();box->addItem(prior.section('|',0,0)+" · saved copy",prior);
            for(int n=0;n<graph.size();++n) {
                const auto &node=graph[n];
                if((k=="music"?logic::musicClip(node.op):logic::effectClip(node.op)) && !node.value.isEmpty() && !node.value.startsWith("arg."))
                    box->addItem(node.value.section('|',0,0)+QString(" · node %1").arg(n+1),node.value);
            }
            keys->setCellWidget(j,7,box);
        }
    }
    for(int col=2;col<7;++col)keys->setColumnHidden(col,!motion || (tiles && col>3) || (!prop && col==6));
    keys->setColumnHidden(7,!cues);keys->resizeColumnsToContents();
    keys->horizontalHeader()->setStretchLastSection(true);
    keys->setCurrentCell(qMax(0,selected),0);
    layout->addWidget(keys);
    auto *error=new QLabel;
    error->setWordWrap(true);layout->addWidget(error);
    auto *actions=new QDialogButtonBox(QDialogButtonBox::Apply|QDialogButtonBox::Cancel);
    layout->addWidget(actions);
    connect(actions,&QDialogButtonBox::rejected,&panel,&QDialog::reject);
    connect(actions->button(QDialogButtonBox::Apply),&QPushButton::clicked,&panel,[&]{
        Row next;
        for(int j=0;j<rows.size();++j) {
            auto f=rows.at(j).toArray();
            auto k=f.at(1).toString();
            bool ok;
            int at=keys->item(j,0)->text().toInt(&ok);
            if(!ok){error->setText("Enter a key time in milliseconds.");return;}
            f[0]=at;
            if(k=="message")f[2]=keys->item(j,7)->text();
            else if(cue(k))f[2]=static_cast<QComboBox*>(keys->cellWidget(j,7))->currentData().toString();
            else for(int col=2;col<=6;++col) {
                double field=keys->item(j,col)->text().toDouble(&ok);
                if(!ok){error->setText("Enter numeric coordinates.");return;}
                f[col]=field;
            }
            next.append(f);
        }
        Draft trial=d;
        if(i>=0) {
            c.start=start->value();c.length=len->value();c.loops=loops->value();c.in=in->value();c.out=out->value();
            if(bind)c.bind=bind->currentData().toString();
            if(aim) {
                c.aim=aim->currentData().toString();c.target=target->isEnabled()?target->currentData().toString():QString();
                c.point={px->value(),pz->value()};c.relative=relative->isChecked();
            }
            trial.clips[i]=c;
            trial.duration=qMax(trial.duration,c.end());
        }
        QString title=label->text();
        if(rows.size()==1 && rows.first().toArray().at(1)=="message" && rows.first().toArray().at(2)==title)
            title=next.first().toArray().at(2).toString();
        trial.sources[id]={{"name",title},{"duration",duration->value()},{"frames",next}};
        auto check=trial.data();
        auto problem=prepare(scene,check);
        if(!problem.isEmpty()){error->setText(problem);return;}
        if(!adding)begin();
        d=trial;finish();panel.accept();
    });
    panel.resize(620,450);
    if(panel.exec()!=QDialog::Accepted && adding){d=before;sync();}
}
}
void cutsceneDialog(QWidget *parent,const Scene &scene,const Library &library,
                    const logic::Graph &graph,int index,const std::function<QString(QString)> &propName,
                    const std::function<void(logic::Graph)> &apply,bool creating) {
    Workspace editor(parent,scene,library,graph,index,propName,apply,creating);
    editor.exec();
}
}
