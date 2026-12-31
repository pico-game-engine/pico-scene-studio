#include "rhythm.hpp"
#include "tool_form.hpp"
#include "play_media.hpp"
#include "midi.hpp"
#include "midi_ports.hpp"
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QElapsedTimer>
#include <QFile>
#include <QDragEnterEvent>
#include <QMimeData>
#include <QUrl>
#include <QFormLayout>
#include <QGridLayout>
#include <QSignalBlocker>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QSpinBox>

namespace rhythm {
using Arr=QJsonArray;
using Obj=QJsonObject;

class MidiPath final:public QLineEdit {
    bool accepts(const QMimeData *data) const {
        auto urls=data->urls();
        return urls.size()==1 && urls.first().isLocalFile() &&
            (urls.first().path().endsWith(".mid",Qt::CaseInsensitive) || urls.first().path().endsWith(".midi",Qt::CaseInsensitive));
    }
    void dragEnterEvent(QDragEnterEvent *event) override {
        if(!event->mimeData()->hasUrls()){QLineEdit::dragEnterEvent(event);return;}
        if(!accepts(event->mimeData())){event->ignore();return;}
        setStyleSheet("border: 2px solid palette(highlight)");event->acceptProposedAction();
    }
    void dragMoveEvent(QDragMoveEvent *event) override {
        if(accepts(event->mimeData()))event->acceptProposedAction();else QLineEdit::dragMoveEvent(event);
    }
    void dragLeaveEvent(QDragLeaveEvent *event) override {
        setStyleSheet({});QLineEdit::dragLeaveEvent(event);
    }
    void dropEvent(QDropEvent *event) override {
        setStyleSheet({});
        if(!accepts(event->mimeData())){QLineEdit::dropEvent(event);return;}
        setText(event->mimeData()->urls().first().toLocalFile());event->acceptProposedAction();
    }
};

class Grid final:public QWidget {
    int anchor=-1;
    QPoint cell(QPoint p) const {
        return {qBound(0,(p.x()-24)*16/(width()-24),15),qBound(0,(p.y()-20)/30,lanes-1)};
    }
    void stroke(QPoint pos,bool erase) {
        cursor=cell(pos);
        if(anchor<0) {anchor=cursor.x();row=cursor.y();}
        if(!erase)cursor.setY(row);
        int start=page*16+(erase?cursor.x():qMin(anchor,cursor.x()));
        int end=page*16+(erase?cursor.x():qMax(anchor,cursor.x()));
        set(start,cursor.y(),end,erase);
    }
    int row=0;
    QMap<int,int> original;
public:
    QMap<int,int> spans;
    int page=0,play=-1,lanes=4;
    bool recording=false;
    QPoint cursor;
    std::function<void()> changed;
    Grid() {
        setObjectName("BeatGrid");
        setMinimumSize(250,142);setFocusPolicy(Qt::StrongFocus);
        setAccessibleName("Beatmap grid");
        setToolTip("Drag to hold. Right-drag erases. Arrows move, Space draws, Delete erases.");
    }
    Arr notes() const {
        Arr out;
        for(auto it=spans.begin();it!=spans.end();++it)out.append(Arr{it.key()/maxLanes,it.key()%maxLanes,it.value()});
        return out;
    }
    void load(Arr list) {
        spans.clear();
        for(auto v:list) {
            auto a=v.toArray();spans[a[0].toInt()*maxLanes+a[1].toInt()]=a[2].toInt();
        }
        update();
    }
    void set(int start,int lane,int end,bool erase=false) {
        for(auto it=spans.begin();it!=spans.end();) {
            int t=it.key()/maxLanes;
            if(it.key()%maxLanes==lane && t<=end && t+it.value()>=start)it=spans.erase(it);
            else ++it;
        }
        if(!erase)spans[start*maxLanes+lane]=end-start;
        changed();update();
    }
    void mousePressEvent(QMouseEvent *e) override {
        if(e->pos().x()<24 || e->pos().y()<20)return;
        if(e->button()!=Qt::RightButton && e->button()!=Qt::LeftButton)return;
        original=spans;setFocus();anchor=-1;stroke(e->pos(),e->button()==Qt::RightButton);
    }
    void mouseMoveEvent(QMouseEvent *e) override {
        if(anchor<0)return;
        if(!e->buttons().testFlag(Qt::RightButton))spans=original;
        stroke(e->pos(),e->buttons().testFlag(Qt::RightButton));
    }
    void mouseReleaseEvent(QMouseEvent *) override {anchor=-1;}
    void keyPressEvent(QKeyEvent *e) override {
        if(recording && play>=0) {
            int lane=keyLane(e->key(),lanes);
            if(lane>=0) {if(!e->isAutoRepeat())set(page*16+play,lane,page*16+play);return;}
        }
        switch(e->key()) {
        case Qt::Key_Left:cursor.rx()=(cursor.x()+15)%16;break;
        case Qt::Key_Right:cursor.rx()=(cursor.x()+1)%16;break;
        case Qt::Key_Up:cursor.ry()=(cursor.y()+lanes-1)%lanes;break;
        case Qt::Key_Down:cursor.ry()=(cursor.y()+1)%lanes;break;
        case Qt::Key_Space:case Qt::Key_Delete:
            set(page*16+cursor.x(),cursor.y(),page*16+cursor.x(),e->key()==Qt::Key_Delete);break;
        default:QWidget::keyPressEvent(e);return;
        }
        update();
    }
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        auto x=[&](int i){return 24+i*(width()-24)/16;};
        p.fillRect(rect(),QColor("#111b28"));
        QColor colors[maxLanes];
        for(int i=0;i<maxLanes;++i)colors[i]=QColor(laneColors[i]);
        for(int i=0;i<16;++i) {
            if(i%4==0) {p.setPen(Qt::white);p.drawText(x(i)+3,15,QString::number(i/4+1));}
            for(int j=0;j<lanes;++j) {
                if(!i){p.setPen(colors[j]);p.drawText(4,40+j*30,laneLabels[j]);}
                p.fillRect(x(i),20+j*30,x(i+1)-x(i)-1,28,play==i?QColor("#876927"):QColor(i%4?"#233449":"#375068"));
            }
        }
        for(auto it=spans.begin();it!=spans.end();++it) {
            int t=it.key()/maxLanes-page*16,l=it.key()%maxLanes;
            if(t>=16 || t+it.value()<0)continue;
            int y=24+l*30;
            p.fillRect(x(qMax(0,t)),y+6,x(qMin(16,t+it.value()+1))-x(qMax(0,t))-1,9,colors[l]);
            if(t>=0)p.fillRect(x(t)+1,y,x(t+1)-x(t)-3,20,colors[l]);
        }
        int i=cursor.x();
        p.setPen(QPen(Qt::white,hasFocus()?2:1));p.drawRect(x(i),21+cursor.y()*30,x(i+1)-x(i)-2,26);
    }
};

void edit(QWidget *parent,TileGame &game,std::function<bool()> ready,Change change,OpenAudio openAudio) {
    if(ToolForm::resume(parent,"Beatmap"))return;
    auto &d=*new ToolForm(parent);
    d.setObjectName("Beatmap");d.setWindowTitle("Beatmap");
    auto base=game.beatmap;
    auto &layout=*new QVBoxLayout(&d);
    auto label=[&](QString text){
        auto *l=new QLabel(text);l->setWordWrap(true);layout.addWidget(l);return l;
    };
    auto row=[&]{auto *r=new QHBoxLayout;layout.addLayout(r);return r;};
    auto button=[](QHBoxLayout *r,QString name){
        auto *b=new QPushButton(name);b->setAutoDefault(false);r->addWidget(b);return b;
    };
    auto dirty=[&d]{d.setProperty("roomDraft",true);};
    auto *header=row();
    auto &count=d.control<QComboBox>();
    count.setAccessibleName("Lanes");count.setObjectName("BeatLanes");
    count.addItem("4 lanes",4);count.addItem("7 lanes",7);
    count.setCurrentIndex(laneCount(base)==7?1:0);
    header->addWidget(&count);
    auto &buttons=d.control<QDialogButtonBox>(QDialogButtonBox::Apply|QDialogButtonBox::Cancel);
    header->addStretch();
    auto *issue=label("");
    auto report=[issue](const QString &text){issue->setText(text);issue->setVisible(!text.isEmpty());};
    report({});
    label("Click to tap, drag to hold, right-drag to erase. Arrows move the cursor. Space draws.");
    auto *nav=row();
    auto *back=button(nav,"Previous");
    auto &bar=d.control<QSpinBox>();bar.setRange(1,128);bar.setPrefix("Bar ");bar.setAccessibleName("Bar");nav->addWidget(&bar);
    auto *next=button(nav,"Next");
    auto &grid=d.control<Grid>();layout.addWidget(&grid);
    grid.load(base["notes"].toArray());
    auto *tools=row();
    auto *remove=button(tools,"Delete note");
    auto *clear=button(tools,"Clear bar");
    auto *status=label("");
    auto *transport=row();
    auto *loop=button(transport,"Loop bar");loop->setCheckable(true);
    auto &speed=d.control<QComboBox>();speed.addItems({"50%","75%","100%"});speed.setCurrentIndex(2);
    speed.setAccessibleName("Practice speed");transport->addWidget(&speed);
    auto &record=d.control<QCheckBox>("Record taps");transport->addWidget(&record);
    record.setToolTip("During Loop bar, use the lane keys on the grid or play the assigned MIDI notes.");
    QObject::connect(&record,&QCheckBox::toggled,&grid,[&grid](bool on){grid.recording=on;if(on)grid.setFocus();});
    const auto music=clip(game.rules,"start"),over=clip(game.rules,"signal:Shift");
    auto *audioRow=new QHBoxLayout;layout.insertLayout(2,audioRow);
    auto *link=new QCheckBox("Link music to notes");
    link->setChecked(linked(game));
    link->setToolTip("Generate Start and Shift music on Apply. Uncheck to keep the current music.");
    audioRow->addWidget(link);
    auto *derive=button(audioRow,"From music");
    derive->setEnabled(!music.isEmpty());
    derive->setToolTip("Replace draft notes with one pass of the applied music. Cancel keeps the saved chart.");
    auto *tracks=new QHBoxLayout;layout.insertLayout(3,tracks);
    auto *first=button(tracks,music.isEmpty()?"Audio Studio…":"Start music…");
    first->setToolTip(music.isEmpty()?"Compose a track in Audio Studio and add it on Start.":"Edit "+music.section('|',0,0)+" in Audio Studio. Publishing unlinks the chart.");
    auto *second=button(tracks,"Shift music…");
    second->setVisible(!over.isEmpty());
    second->setToolTip("Edit "+over.section('|',0,0)+" in Audio Studio. Publishing unlinks the chart.");
    auto *replace=new QCheckBox("Replace existing music");
    layout.insertWidget(4,replace);
    replace->setToolTip("Allow the linked chart to overwrite independent Start and Shift music on Apply.");
    auto *form=new QFormLayout;layout.addLayout(form);
    auto resolved=timing(game);
    auto spin=[&](QString name,QString field,int lo,int hi,int value){
        auto *s=new QSpinBox;s->setRange(lo,hi);s->setValue(resolved[field].toInt(value));form->addRow(name,s);
        QObject::connect(s,&QSpinBox::valueChanged,&d,dirty);return s;
    };
    auto *step=spin("Step (ms)","stepMs",40,2000,125);
    auto *goal=spin("Target (%)","goal",0,100,60);
    auto *window=spin("Hit window (ms)","window",40,240,120);
    auto *offset=spin("Offset (ms)","offset",-300,300,0);
    auto *shift=spin("Shift step (0 off)","shift",0,2047,0);
    auto *fast=spin("After shift (ms)","fastMs",40,2000,step->value());
    const bool independent=!linked(game);
    auto updateLink=[=]{
        step->setEnabled(link->isChecked() || music.isEmpty());
        fast->setEnabled(link->isChecked() || over.isEmpty());
        replace->setVisible(independent && link->isChecked() && (!music.isEmpty() || !over.isEmpty()));
        replace->setChecked(false);
    };
    updateLink();
    QObject::connect(link,&QCheckBox::toggled,&d,[=]{updateLink();dirty();});
    if(!music.isEmpty())label("Editing music in Audio Studio unlinks the chart. From music replaces draft notes.");
    auto *advanced=button(row(),"Advanced MIDI mapping");
    advanced->setCheckable(true);
    auto *mapping=new QWidget;
    auto *keysRow=new QGridLayout(mapping);
    layout.addWidget(mapping);mapping->hide();
    QObject::connect(advanced,&QPushButton::toggled,mapping,&QWidget::setVisible);
    const auto mapped=midiKeys(base),defaults=midiKeys(Obj{{"lanes",7}});
    QList<QSpinBox*> keys;
    for(int i=0;i<maxLanes;i++) {
        auto *s=new QSpinBox;s->setRange(0,127);
        s->setPrefix(laneLabels.mid(i,1)+" ");s->setAccessibleName(QString("Lane %1 MIDI key").arg(i+1));
        s->setValue(i<mapped.size()?mapped[i].toInt():defaults[i].toInt());
        keys<<s;keysRow->addWidget(s,i/3,i%3);QObject::connect(s,&QSpinBox::valueChanged,&d,dirty);
    }
    auto *ports=row();
    auto &input=d.control<QComboBox>();input.addItem("Keyboard only","");
    input.setAccessibleName("MIDI input for Play");input.setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    if(!qApp->arguments().contains("--mcp-ui") || qApp->arguments().contains("--mcp-device"))
        for(auto v:studio_midi::ports()["inputs"].toArray())input.addItem(v.toString(),v.toString());
    input.setCurrentIndex(qMax(0,input.findData(qApp->property("rhythmInput").toString())));
    ports->addWidget(&input,1);
    auto *learn=button(ports,"Learn lane");learn->setCheckable(true);
    learn->setEnabled(input.currentIndex()>0);
    QObject::connect(learn,&QPushButton::clicked,advanced,[advanced](bool on){if(on)advanced->setChecked(true);});
    QObject::connect(&input,&QComboBox::currentIndexChanged,learn,[learn](int i){learn->setEnabled(i>0);});
    auto *files=row();
    auto &path=d.control<MidiPath>();path.setPlaceholderText("Drop a MIDI file or paste a path");files->addWidget(&path);
    auto *load=button(files,"Import MIDI");
    auto &disable=d.control<QCheckBox>("Remove beatmap and return to tiles");layout.addWidget(&disable);
    QObject::connect(&disable,&QCheckBox::toggled,&d,dirty);
    layout.addStretch();
    layout.addWidget(&buttons);
    auto chart=[=,&grid]{
        Obj draft=base;draft["linked"]=link->isChecked();
        Arr notes;for(int i=0;i<grid.lanes;i++)notes.append(keys[i]->value());
        if(grid.lanes==7 || base.contains("lanes"))draft["lanes"]=grid.lanes;
        draft["keys"]=notes;draft["notes"]=grid.notes();
        draft["stepMs"]=step->value();draft["goal"]=goal->value();draft["window"]=window->value();
        draft["offset"]=offset->value();draft["shift"]=shift->value();draft["fastMs"]=fast->value();
        return draft;
    };
    auto stats=[=,&grid]{status->setText(QString("%1 notes · Steps %2–%3").arg(grid.spans.size()).arg(grid.page*16).arg(grid.page*16+15));};
    grid.changed=[=]{dirty();stats();};stats();
    QObject::connect(back,&QPushButton::clicked,&bar,&QSpinBox::stepDown);
    QObject::connect(next,&QPushButton::clicked,&bar,&QSpinBox::stepUp);
    QObject::connect(remove,&QPushButton::clicked,&d,[&grid]{
        int pos=grid.page*16+grid.cursor.x();grid.set(pos,grid.cursor.y(),pos,true);
    });
    QObject::connect(clear,&QPushButton::clicked,&d,[&grid]{
        for(int i=0;i<grid.lanes;i++)grid.set(grid.page*16,i,grid.page*16+15,true);
    });
    QObject::connect(load,&QPushButton::clicked,&d,[=,&grid,&path]{
        if(qApp->arguments().contains("--mcp-ui")){report("Use midi.read and tiles.edit in MCP.");return;}
        QFile f(path.text());studio_midi::Song song;
        if(!f.open(QIODevice::ReadOnly)){report(f.errorString());return;}
        auto msg=song.read(f.read(8*1024*1024+1));
        auto draft=chart();
        if(msg.isEmpty())msg=fromMidi(song.json(),-1,draft);
        report(msg);
        if(msg.isEmpty()){
            grid.load(draft["notes"].toArray());grid.changed();
            if(step->isEnabled())step->setValue(draft["stepMs"].toInt());
        }
    });
    auto &player=d.keep<TrackPlayer>();
    auto &clock=d.keep<QElapsedTimer>();
    auto &midi=d.keep<std::unique_ptr<studio_midi::Ports>>();
    auto &timer=d.keep<QTimer>();
    auto stop=[&grid,&player,&midi,loop,learn]{
        player.stop();grid.play=-1;grid.update();loop->setChecked(false);learn->setChecked(false);midi.reset();
    };
    auto current=[=,&game]{
        if(ready() && game.beatmap==base && clip(game.rules,"start")==music && clip(game.rules,"signal:Shift")==over)return true;
        report("Stop Play or reopen this draft if its chart or music changed.");
        return false;
    };
    auto options=[=]{return Obj{{"replaceMusic",replace->isVisible() && replace->isChecked()}};};
    for(auto *b:{first,second})QObject::connect(b,&QPushButton::clicked,&d,[=,&d]{
        if(!current())return;
        if(d.property("roomDraft").toBool()){report("Apply or cancel note changes before editing the track.");return;}
        stop();
        const auto msg=openAudio(b==first?"start":"signal:Shift");
        if(msg.isEmpty())d.accept();else report(msg);
    });
    QObject::connect(derive,&QPushButton::clicked,&d,[=,&game,&grid,&bar]{
        if(!current())return;
        stop();
        auto draft=game;draft.beatmap=chart();
        auto msg=change(draft,{{"fromMusic",true}},false);
        if(!msg.isEmpty()){report(msg);return;}
        grid.load(draft.beatmap["notes"].toArray());
        step->setValue(draft.beatmap["stepMs"].toInt(125));
        fast->setValue(draft.beatmap["fastMs"].toInt(step->value()));
        link->setChecked(false);bar.setValue(1);grid.changed();grid.setFocus();
        report("Draft notes generated from music. Apply to keep them or Cancel to restore the chart.");
    });
    auto resizeGrid=[=,&grid](int n){
        grid.lanes=n;grid.cursor.setY(qMin(grid.cursor.y(),n-1));
        grid.setFixedHeight(22+n*30);
        for(int i=0;i<keys.size();++i)keys[i]->setVisible(i<n);
        grid.update();
    };
    resizeGrid(count.currentData().toInt());
    QObject::connect(&count,&QComboBox::currentIndexChanged,&d,[=,&grid,&count]{
        int n=count.currentData().toInt();
        for(auto it=grid.spans.cbegin();it!=grid.spans.cend();++it)if(it.key()%maxLanes>=n) {
            QSignalBlocker guard(&count);count.setCurrentIndex(1);
            report("Remove notes in lanes 9, O and 0 before switching to four lanes.");return;
        }
        stop();resizeGrid(n);report({});dirty();grid.setFocus();
    });
    QObject::connect(&bar,&QSpinBox::valueChanged,&d,[=,&grid](int i){stop();grid.page=i-1;stats();grid.update();});
    QObject::connect(&speed,&QComboBox::currentIndexChanged,&d,stop);
    QObject::connect(&input,&QComboBox::currentIndexChanged,&d,stop);
    auto &rate=d.keep<int>(125);
    auto start=[=,&grid,&clock,&speed,&player,&game,&rate] {
        if(!current()){stop();return;}
        auto draft=game;draft.beatmap=chart();
        auto msg=change(draft,options(),false);
        if(!msg.isEmpty()){stop();report(msg);return;}
        auto part=practice(timing(draft),draft.rules,grid.page+1,50+25*speed.currentIndex());
        if(part.contains("error")){stop();report(part["error"].toString());return;}
        rate=part["stepMs"].toInt();
        auto track=part["clip"].toString();
        if(!track.isEmpty())player.preview(track,"studio",part["startTick"].toInt());
        clock.start();grid.play=0;grid.update();
    };
    QObject::connect(loop,&QPushButton::toggled,&d,[=,&player,&grid](bool on){
        if(on){start();grid.setFocus();}else {player.stop();grid.play=-1;grid.update();}
    });
    QObject::connect(&timer,&QTimer::timeout,&d,[=,&input,&d,&grid,&clock,&rate,&record,&midi]{
        if(!d.isVisible() || !ready()) {if(midi || loop->isChecked() || learn->isChecked())stop();return;}
        if(loop->isChecked()) {
            int pos=int(clock.elapsed()/rate);
            if(pos>=16)start();else if(pos!=grid.play){grid.play=pos;grid.update();}
        }
        if(learn->isChecked() || (record.isChecked() && loop->isChecked())) {
            if(!midi) {
                if(input.currentIndex()==0){learn->setChecked(false);return;}
                midi=std::make_unique<studio_midi::Ports>();
                auto msg=midi->connect(input.currentData().toString(),{});
                if(!msg.isEmpty()){stop();report(msg);return;}
            }
            for(int j=0;j<64;j++){
                auto data=midi->receive();if(data.isEmpty())break;
                if(data.size()!=3 || (data[0]&240)!=144 || !data[2])continue;
                if(learn->isChecked()){keys[grid.cursor.y()]->setValue(data[1]);learn->setChecked(false);}
                else if(record.isChecked() && loop->isChecked())
                    for(int i=0;i<grid.lanes;i++)if(keys[i]->value()==data[1])grid.set(grid.page*16+grid.play,i,grid.page*16+grid.play);
            }
        } else midi.reset();
    });
    timer.start(15);
    QObject::connect(&buttons,&QDialogButtonBox::rejected,&d,&QDialog::reject);
    QObject::connect(&d,&QDialog::finished,&d,stop);
    QObject::connect(buttons.button(QDialogButtonBox::Apply),&QPushButton::clicked,&d,[=,&game,&input,&disable,&d]{
        if(!current())return;
        auto result=disable.isChecked()?Obj{}:chart();
        if(!base.isEmpty() && !disable.isChecked() && !d.property("roomDraft").toBool())result=base;
        auto draft=game;draft.beatmap=result;
        auto msg=result==base?QString():change(draft,options(),true);
        if(!msg.isEmpty()){
            if(msg.contains("Replace existing music"))replace->show();
            report(msg);return;
        }
        qApp->setProperty("rhythmInput",input.currentData());
        d.accept();
    });
    d.present();grid.setFocus();
}
}
