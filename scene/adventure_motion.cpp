#include "adventure_motion.hpp"
#include "king.hpp"
#include <QComboBox>
#include <QFormLayout>
#include <QSpinBox>
#include <QLabel>
#include <QPushButton>
#include <QLineEdit>
#include <QPainter>
#include <QMouseEvent>
#include <QScrollArea>
#include <QRegularExpression>
#include <QStackedWidget>
#include <QMenu>
#include <QSet>
#include <QTimer>
#include <QShortcut>
#include <QSettings>
#include <QCoreApplication>
#include <QJsonDocument>
#include <QFileInfo>
#include <QCryptographicHash>
#include "sprite_studio.hpp"
#include "studio_tools.hpp"

namespace king {
using Obj=QJsonObject;
using Array=QJsonArray;
namespace {
const QStringList states={"idle","walk","talk","pickup","use","reaction","entrance","exit","shock","angry","worried","happy"};
QString number(int i){return QString::number(i);}
QString actorName(const Array &row) {
    return row.isEmpty()?QString("Player"):row.at(3).toString("Character")+" #"+number(row.at(0).toInt()-5);
}
Array floorBand(const Obj &room) {
    return room["walk"].toArray({191,234,42,215});
}
bool inRange(QJsonValue v,int lo,int hi){return v.toInt(-1)>=lo && v.toInt(-1)<=hi;}
bool identifier(QString s) {
    static const QRegularExpression re("^[A-Za-z][A-Za-z0-9_]{0,23}$");
    return re.match(s).hasMatch();
}
bool allowed(const Obj &o,const QStringList &keys){
    for(auto k:o.keys())if(!keys.contains(k))return false;
    return true;
}
bool onFloor(const Obj &room,int x,int y) {
    auto band=floorBand(room);
    if(y>=band[0].toInt() && y<=band[1].toInt())return true;
    for(auto a:room["motion"].toObject()["areas"].toArray()) {
        auto rect=a.toArray();
        if(x>=rect[0].toInt() && x<=rect[2].toInt() && y>=rect[1].toInt() && y<=rect[3].toInt())return true;
    }
    return false;
}
}
QString actorLabel(bool blank,int id,bool variant) {
    if(blank)return QString("Character %1").arg(id-5);
    static const QStringList actors={"King Reginald","King Reginald","Fumbleworth","Sir Render","Nigel",
        "Bernard","Keith","Royal dog","Dr Mortis","Lady of the Lake"};
    auto label=actors.value(id-6);
    if(variant && (id==6 || id==7))label+=id==6?" · living":" · skeleton";
    return label;
}
Obj motionCatalog(const Obj &room,bool royal) {
    Obj actors;
    auto cast=room["cast"].toArray();
    for(int i=-1;i<cast.size();++i) {
        auto row=i<0?Array{}:cast.at(i).toArray();
        auto key=i<0?QString("player"):"cast:"+number(i);
        auto id=number(i<0?0:row.at(0).toInt());
        auto art=room["clips"].toObject()[key].toObject()["artwork"].toObject();
        QStringList names;
        for(auto raw:art["marks"].toArray()) {
            auto name=raw.toObject()["clip"].toString();
            if(!name.isEmpty() && !names.contains(name))names<<name;
        }
        auto available=states;
        for(auto s:room["motion"].toObject()["actors"].toObject()[id].toObject()["states"].toObject().keys())
            if(!available.contains(s))available<<s;
        auto label=actorName(row);
        if(royal || hasSpell(room))label=i<0?"Pip":actorLabel(false,id.toInt(),true);
        actors[id]=Obj{{"name",label},{"clips",Array::fromStringList(names)},{"states",Array::fromStringList(available)}};
    }
    return actors;
}
QString cueText(const Obj &c) {
    if(!allowed(c,{"actor","state","route","when","ticks"}))return {};
    return QString("%1:%2:%3:%4:%5").arg(c["actor"].toInt(-1)).arg(c["state"].toString())
        .arg(c.value("route").isUndefined()?0:c["route"].toInt(-1))
        .arg(c.contains("when")?c["when"].toString():QString("after"))
        .arg(c.contains("ticks")?c["ticks"].toInt(-1):4);
}
Obj parseCue(QString text) {
    auto f=text.split(':');
    if(f.size()!=5)return {};
    return {{"actor",f[0].toInt()},{"state",f[1]},{"route",f[2].toInt()},{"when",f[3]},{"ticks",f[4].toInt()}};
}
QString describeCue(const Obj &room,const Obj &cue,bool royal) {
    auto id=number(cue["actor"].toInt());
    auto route=room["motion"].toObject()["routes"].toObject()[number(cue["route"].toInt())].toObject();
    auto when=cue["when"].toString();
    if(when.toInt())when="page "+when;
    return motionCatalog(room,royal)[id].toObject()["name"].toString()+" · "+cue["state"].toString()+
        (route.isEmpty()?QString():" → "+route["name"].toString())+" · "+when;
}
QString validateMotion(const Obj &room) {
    auto m=room["motion"].toObject();
    if((room.contains("motion") && !room["motion"].isObject()) || !allowed(m,{"actors","routes","areas"}) ||
       (m.contains("actors") && !m.value("actors").isObject()) || (m.contains("routes") && !m.value("routes").isObject()) ||
       (m.contains("areas") && !m.value("areas").isArray()))return "Use character settings, paths and walkable areas.";
    const auto actors=m.value("actors").toObject(),routes=m.value("routes").toObject(),catalog=motionCatalog(room);
    auto areas=m.value("areas").toArray();
    if(areas.size()>12)return "Use up to 12 extra walkable areas.";
    for(auto raw:areas) {
        auto a=raw.toArray();
        if(a.size()!=4 || !inRange(a[0],22,297) || !inRange(a[1],56,233) ||
           !inRange(a[2],a[0].toInt()+1,298) || !inRange(a[3],a[1].toInt()+1,234))
            return "Draw walkable rectangles inside the room.";
    }
    for(auto id:actors.keys()) {
        const auto profile=actors[id].toObject();
        if(!catalog.contains(id))return "Remove this character’s motion settings before removing the character.";
        if(!actors[id].isObject() || !allowed(profile,{"speed","facing","states"}) ||
           (profile.contains("speed") && !inRange(profile["speed"],1,24)) ||
           (profile.contains("facing") && !QStringList{"auto","left","right"}.contains(profile["facing"].toString())) ||
           (profile.contains("states") && !profile["states"].isObject()))return "Choose speed 1–24, facing and state bindings.";
        auto bindings=profile["states"].toObject();
        if(bindings.size()>32)return "Use up to 32 bindings per character.";
        for(auto state:bindings.keys()) {
            if(!identifier(state))return "Start a state with a letter. Use up to 24 letters, numbers or underscores.";
            if(!catalog[id].toObject()["clips"].toArray().contains(bindings.value(state)))
                return "Missing clip for "+catalog[id].toObject()["name"].toString()+" · "+state+". Unbind it before renaming or deleting it.";
        }
    }
    QSet<QString> names;
    for(auto key:routes.keys()) {
        const auto route=routes[key].toObject();
        auto name=route["name"].toString().trimmed();
        auto pts=route["points"].toArray();
        if(key!=number(key.toInt()) || key.toInt()<1 || key.toInt()>32 || !allowed(route,{"name","points"}) ||
           name.isEmpty() || name.size()>32 || names.contains(name.toCaseFolded()) || name.contains(QRegularExpression("\\p{C}")))
            return "Use unique path names up to 32 letters and path IDs 1–32.";
        names.insert(name.toCaseFolded());
        if(pts.isEmpty() || pts.size()>16)return "Place 1–16 points on "+name+". The last is the standing point.";
        for(auto v:pts) {
            auto pt=v.toArray();
            if(pt.size()!=2 || !inRange(pt[0],22,298) || !inRange(pt[1],56,234))return "Keep path points inside the room.";
        }
    }
    for(auto raw:room["spots"].toArray())for(auto rule:raw.toObject()["rules"].toArray()) {
        const auto row=rule.toArray();
        auto pages=row.at(3).toString();
        bool terminal=false;
        for(auto word:row.at(2).toString().split(' ',Qt::SkipEmptyParts)) {
            if(word.startsWith('@') || word=="end")terminal=true;
            if(!word.startsWith('~'))continue;
            const auto c=parseCue(word.mid(1));
            auto id=number(c["actor"].toInt()),state=c["state"].toString(),when=c["when"].toString(),path=number(c["route"].toInt());
            if(c.isEmpty() || word.mid(1)!=cueText(c) || !catalog.contains(id) ||
               !catalog[id].toObject()["states"].toArray().contains(state) || !inRange(c["ticks"],1,60))
                return "Choose an existing character, bound state and duration of 1–60 ticks for Character motion.";
            if(terminal)return "Place motion before the room exit or level completion.";
            if(when!="before" && when!="after" && (when!=number(when.toInt()) || when.toInt()<1 || pages.isEmpty() || when.toInt()>pages.count('|')+1))
                return "Choose an existing dialogue page for Character motion.";
            if(state=="walk") {
                if(!routes.contains(path))return "Choose a path for Walk. Change any nodes using a path before removing it.";
                if(id=="0")for(auto v:routes[path].toObject()["points"].toArray()) {
                    auto pt=v.toArray();
                    if(!onFloor(room,pt[0].toInt(),pt[1].toInt()))return "Place the player’s path on walkable ground.";
                }
            } else if(path!="0")return "Only Walk uses a path.";
            if(id=="0" && (state=="entrance" || state=="exit"))return "Use Entrance and Exit on a room character.";
        }
    }
    return {};
}

CueFields::CueFields(const Obj &room,const Obj &node,bool royal) {
    auto form=new QFormLayout(this);
    form->setContentsMargins(0,0,0,0);
    form->setRowWrapPolicy(QFormLayout::WrapLongRows);
    auto combo=[&](QString label){
        auto box=new QComboBox;
        box->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        box->setMinimumContentsLength(12);
        form->addRow(label,box);
        return box;
    };
    actor=combo("Character");
    state=combo("State");
    path=combo("Path");
    phase=combo("Timing");
    ticks=new QSpinBox;
    ticks->setRange(1,60);
    ticks->setSuffix(" × 120 ms");
    form->addRow("Duration",ticks);
    auto catalog=motionCatalog(room,royal);
    auto current=node["cue"].toObject();
    for(auto id:catalog.keys())actor->addItem(catalog[id].toObject()["name"].toString(),id);
    actor->setCurrentIndex(qMax(0,actor->findData(number(current.value("actor").toInt()))));
    auto routes=room["motion"].toObject()["routes"].toObject();
    for(auto key:routes.keys())path->addItem(routes[key].toObject()["name"].toString(),key);
    if(routes.isEmpty())path->addItem("Draw a path in Motion first");
    path->setCurrentIndex(qMax(0,path->findData(number(current.value("route").toInt()))));
    phase->addItem("After dialogue","after");
    phase->addItem("Before dialogue","before");
    auto row=room["spots"].toArray().at(node["spot"].toInt()).toObject()["rules"].toArray().at(node["rule"].toInt()).toArray();
    auto pages=row.at(3).toString();
    if(!pages.isEmpty())for(int i=1;i<=pages.count('|')+1;++i)phase->addItem("During page "+number(i),number(i));
    phase->setCurrentIndex(qMax(0,phase->findData(current.value("when").toString())));
    ticks->setValue(current.value("ticks").toInt(4));
    auto sync=[=]{
        auto name=state->currentText();
        form->setRowVisible(path,name=="walk");
        form->setRowVisible(ticks,name!="walk" && name!="exit" && name!="entrance");
    };
    auto load=[=]{
        auto id=actor->currentData().toString();
        auto old=state->currentText();
        state->clear();
        for(auto raw:catalog[id].toObject()["states"].toArray()) {
            if(id=="0" && (raw=="entrance" || raw=="exit"))continue;
            state->addItem(raw.toString());
        }
        state->setCurrentIndex(qMax(0,state->findText(old)));
        sync();
    };
    connect(actor,&QComboBox::currentIndexChanged,this,load);
    connect(state,&QComboBox::currentIndexChanged,this,sync);
    load();
    state->setCurrentText(current.value("state").toString());
}
QString CueFields::value() const {
    return cueText({{"actor",actor->currentData().toInt()},{"state",state->currentText()},
        {"route",state->currentText()=="walk"?path->currentData().toInt():0},
        {"when",phase->currentData().toString()},{"ticks",ticks->value()}});
}

namespace {
QPoint location(QJsonValue v) {
    auto a=v.toArray();
    return {a.at(0).toInt(),a.at(1).toInt()};
}
Array point(QPoint p){return {p.x(),p.y()};}
QRect zone(QJsonValue v) {
    auto a=v.toArray();
    return QRect(location(v),QPoint(a.at(2).toInt(),a.at(3).toInt()));
}
Array bounds(QPoint a,QPoint b) {
    return {qMin(a.x(),b.x()),qMin(a.y(),b.y()),qMax(a.x(),b.x()),qMax(a.y(),b.y())};
}
}
struct MotionPanel::Data {
    const Obj &room;
    QWidget *canvas;
    std::function<QString(Obj)> apply;
    std::function<void(int)> edit;
    std::function<void()> leave;
    Obj base,draft,backup;
    QString settingsKey;
#ifdef Q_OS_WIN
    // The Windows registry backend needs an organization for draft persistence.
    QSettings settings{QSettings::defaultFormat(),QSettings::UserScope,"PicoGameEngine",QCoreApplication::applicationName()};
#else
    QSettings settings{};
#endif
    QComboBox *mode,*actor,*facing,*state,*clip,*path,*selection,*area;
    QLineEdit *title;
    QLabel *message,*hint;
    QSpinBox *speed;
    QPushButton *bind,*unbind,*addPathButton,*removePath,*removePoint,*addArea,*removeArea,*duplicate;
    bool syncing=false,ready=false,drag=false,royal=false;
    QTimer previewClock{nullptr};
    QList<QImage> frames;
    int frame=0,castIndex=-1;
    void refreshClip() {
        frames.clear();frame=0;castIndex=-1;
        auto cast=room["cast"].toArray();
        for(int i=0;i<cast.size();++i)if(cast.at(i).toArray().at(0)==id().toInt())castIndex=i;
        if(mode->currentIndex()==0 && clip->currentIndex()>0 && base==target()) {
            auto k=castIndex<0?QString("player"):"cast:"+number(castIndex);
            auto anim=room["clips"].toObject()[k].toObject();
            auto marks=anim["artwork"].toObject()["marks"].toArray();
            auto cells=anim["frames"].toArray();
            for(int i=0;i<marks.size();++i)if(marks.at(i).toObject()["clip"]==clip->currentText())
                frames<<sprites::decode(cells.at(i).toString());
        }
        if(frames.size()>1 && canvas->isVisible())previewClock.start(120);
        else previewClock.stop();
        canvas->update();
    }
    QPoint start;
    int index=-1;
    QString id() const {return actor->currentData().toString();}
    QString key() const {return path->currentData().toString();}
    Obj routes() const {return draft["routes"].toObject();}
    Array areas() const {return draft["areas"].toArray();}
    Obj route() const {return routes().value(key()).toObject();}
    Array points() const {return route().value("points").toArray();}
    Obj profile() const {return draft["actors"].toObject()[id()].toObject();}
    Obj bindings() const {return profile().value("states").toObject();}
    Obj target() const {
        Obj o;
        for(auto k:{"id","name","cast","walk","motion"})if(room.contains(k))o[k]=room[k];
        if(hasSpell(room))o["intro"]=true;
        return o;
    }
    void save() {
        if(!settingsKey.isEmpty()) {
            if(draft==base.value("motion").toObject())settings.remove(settingsKey);
            else settings.setValue(settingsKey,QJsonDocument(Obj{{"source",base},{"draft",draft}}).toJson(QJsonDocument::Compact));
        }
        message->setText(base!=target()?"Room changed. Restore the original or Cancel this draft.":
            draft!=base.value("motion").toObject()?"Draft · Apply before Play":"");
        message->setVisible(!message->text().isEmpty());
        canvas->update();
    }
    void put(QString k,Obj v){if(v.isEmpty())draft.remove(k);else draft[k]=v;}
    void updateActor(Obj p) {
        auto a=draft.value("actors").toObject();
        if(p.isEmpty())a.remove(id());else a[id()]=p;
        put("actors",a);
        save();
    }
    void updatePath(Obj p) {
        auto r=routes();
        if(p.isEmpty())r.remove(key());else r[key()]=p;
        put("routes",r);
    }
    void updatePoints(Array pts) {
        auto p=route();p["points"]=pts;updatePath(p);
    }
    void updateAreas(Array a){if(a.isEmpty())draft.remove("areas");else draft["areas"]=a;}
    void showBinding() {
        auto name=state->currentText().trimmed();
        auto bound=bindings().value(name).toString();
        clip->setCurrentIndex(qMax(0,clip->findText(bound)));
        unbind->setEnabled(!bound.isEmpty());
        bind->setEnabled(clip->count()>1);
    }
    void loadActor(QString name={}) {
        syncing=true;
        auto p=profile();
        speed->setValue(p.value("speed").toInt(5));
        facing->setCurrentIndex(qMax(0,facing->findText(p.value("facing").toString())));
        state->clear();state->addItems(states);
        for(auto k:bindings().keys())if(!states.contains(k))state->addItem(k);
        state->setCurrentText(name.isEmpty()?"idle":name);
        clip->clear();
        clip->addItem("Default poses");
        for(auto c:motionCatalog(room).value(id()).toObject()["clips"].toArray())clip->addItem(c.toString());
        showBinding();
        sync();refreshClip();
    }
    void sync() {
        syncing=true;
        auto pts=points();
        auto a=areas();
        title->setEnabled(!key().isEmpty());
        if(title->text()!=route().value("name").toString())title->setText(route().value("name").toString());
        int n=mode->currentIndex();
        selection->clear();
        for(int i=0;i<pts.size();++i)selection->addItem((i==pts.size()-1?"Stand · ":"Point ")+number(i+1));
        area->clear();
        for(int i=0;i<a.size();++i)area->addItem("Area "+number(i+1));
        if(n==1)selection->setCurrentIndex(index=qBound(-1,index,pts.size()-1));
        if(n==2)area->setCurrentIndex(index=qBound(-1,index,a.size()-1));
        removePoint->setEnabled(selection->currentIndex()>=0);
        removePath->setEnabled(!key().isEmpty());
        duplicate->setEnabled(!key().isEmpty() && routes().size()<32);
        removeArea->setEnabled(area->currentIndex()>=0);
        addArea->setEnabled(a.size()<12);
        addPathButton->setEnabled(routes().size()<32);
        hint->setText(n==0?"Select a state or type a new one. Name frames in Sprite Animator, then bind the clip here.":
            n==1?(key().isEmpty()?"Add a path, then click in the room to set a standing point.":
                  "Click to add points. Drag to move. The gold diamond is the final standing point."):
                 "Drag to extend the green walk band. Drag a corner to resize an area. Use Walk Area for the base and start.");
        syncing=false;
        canvas->update();
    }
    void loadPaths(QString k) {
        syncing=true;
        path->clear();
        for(auto name:routes().keys())path->addItem(routes().value(name).toObject()["name"].toString(),name);
        path->setCurrentIndex(qMax(0,path->findData(k)));
        index=points().size()-1;
        sync();
    }
    void addPath(bool copy) {
        auto r=routes();
        int i=1;
        while(r.contains(number(i)))++i;
        if(i>32)return;
        auto k=number(i);
        QStringList names;
        for(auto existing:r)names<<existing.toObject()["name"].toString();
        while(names.contains("Path "+number(i),Qt::CaseInsensitive))++i;
        r[k]=Obj{{"name","Path "+number(i)},{"points",copy?points():Array{}}};
        put("routes",r);
        loadPaths(k);
        title->setFocus();title->selectAll();save();
    }
    void erase() {
        if(index<0)return;
        if(mode->currentIndex()==1) {
            auto pts=points();
            if(index>=pts.size())return;
            pts.removeAt(index);updatePoints(pts);
        } else if(mode->currentIndex()==2) {
            auto a=areas();
            if(index>=a.size())return;
            a.removeAt(index);updateAreas(a);
        } else return;
        sync();save();
    }
    void cancelDrag() {
        if(drag){draft=backup;drag=false;sync();}
    }
    void move(QPoint at) {
        if(mode->currentIndex()==1) {
            auto pts=points();
            if(index>=0 && index<pts.size()){pts[index]=point(at);updatePoints(pts);}
        } else {
            auto a=areas();
            if(index>=0 && index<a.size()){a[index]=bounds(start,at);updateAreas(a);}
        }
        canvas->update();
    }
};

MotionPanel::MotionPanel(const Obj &room,QWidget *canvas,std::function<QString(Obj)> apply,
        std::function<void(int)> edit,std::function<void()> close):d(new Data{room,canvas,apply,edit,close}) {
    setObjectName("CharacterMotion");
    auto escape=new QShortcut(Qt::Key_Escape,this);
    escape->setContext(Qt::WidgetWithChildrenShortcut);
    connect(escape,&QShortcut::activated,this,[this]{d->leave();});
    connect(&d->previewClock,&QTimer::timeout,this,[this]{
        if(d->frames.size()>1){d->frame=(d->frame+1)%d->frames.size();d->canvas->update();}
    });
    auto root=new QVBoxLayout(this);
    root->setContentsMargins(0,0,0,0);
    auto scroll=new QScrollArea;
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    auto body=new QWidget;
    auto layout=new QVBoxLayout(body);
    layout->setContentsMargins(3,3,5,3);
    auto combo=[](QString name){
        auto box=new QComboBox;
        box->setObjectName("Motion"+name);
        box->setAccessibleName(name);
        box->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        box->setMinimumContentsLength(8);
        return box;
    };
    d->mode=combo("Mode");
    d->mode->addItems({"Character motion","Paths and standing points","Walkable areas"});
    root->addWidget(d->mode);
    root->addWidget(scroll);
    scroll->setWidget(body);
    auto stack=new QStackedWidget;
    layout->addWidget(stack);
    auto page=[&]{
        auto widget=new QWidget;
        auto form=new QFormLayout(widget);
        form->setContentsMargins(0,0,0,0);
        form->setRowWrapPolicy(QFormLayout::WrapLongRows);
        form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
        stack->addWidget(widget);
        return form;
    };
    auto button=[this](QString text,auto f) {
        auto b=new QPushButton(text);
        connect(b,&QPushButton::clicked,this,f);
        return b;
    };
    auto pair=[](QPushButton *a,QPushButton *b){
        auto row=new QHBoxLayout;row->addWidget(a);row->addWidget(b);return row;
    };
    auto form=page();
    form->addRow("Character",d->actor=combo("Character"));
    form->addRow("Speed",d->speed=new QSpinBox);
    d->speed->setObjectName("MotionSpeed");
    d->speed->setRange(1,24);
    d->speed->setSuffix(" px");
    d->speed->setToolTip("Pixels per input step or walking tick");
    form->addRow("Facing",d->facing=combo("Facing"));
    d->facing->addItems({"auto","left","right"});
    form->addRow("State",d->state=combo("State"));
    d->state->setEditable(true);
    d->state->setInsertPolicy(QComboBox::NoInsert);
    form->addRow("Clip",d->clip=combo("Clip"));
    auto bind=[this](bool clear) {
        auto p=d->profile(),b=d->bindings();
        auto s=d->state->currentText().trimmed();
        if(!identifier(s) || (!clear && d->clip->currentIndex()<=0)){
            d->message->setText("Choose a clip and a state starting with a letter.");d->message->show();return;
        }
        if(clear)b.remove(s);else b[s]=d->clip->currentText();
        if(b.isEmpty())p.remove("states");else p["states"]=b;
        d->updateActor(p);d->loadActor(clear && !states.contains(s)?QString():s);
    };
    d->bind=button("Bind clip",[=]{bind(false);});
    d->unbind=button("Unbind",[=]{bind(true);});
    form->addRow(pair(d->bind,d->unbind));
    form->addRow(button("Edit sprite and animation…",[this]{if(d->base==d->target())d->edit(d->id().toInt());}));
    form->addRow(button("Reset character",[this]{d->updateActor({});d->loadActor();}));
    form=page();
    form->addRow("Path",d->path=combo("Path"));
    form->addRow("Name",d->title=new QLineEdit);
    d->title->setMaxLength(32);
    d->title->setObjectName("MotionName");
    d->duplicate=button("Duplicate",[this]{d->addPath(true);});
    d->addPathButton=button("Add path",[this]{d->addPath(false);});
    form->addRow(pair(d->addPathButton,d->duplicate));
    form->addRow(d->removePath=button("Remove path",[this]{d->updatePath({});d->loadPaths({});d->save();}));
    form->addRow("Point",d->selection=combo("Point"));
    form->addRow(d->removePoint=button("Remove point",[this]{d->erase();}));
    form=page();
    form->addRow("Area",d->area=combo("Area"));
    form->addRow(d->addArea=button("Add area",[this]{
        auto a=d->areas(),band=floorBand(d->base);
        int x=qBound(22,band.at(2).toInt()-20,258);
        int y=qBound(56,band.at(0).toInt()-24,202);
        d->index=a.size();
        a.append(Array{x,y,x+40,y+32});
        d->updateAreas(a);d->sync();d->save();
        d->canvas->setFocus();
    }));
    form->addRow(d->removeArea=button("Remove area",[this]{d->erase();}));
    layout->addWidget(d->hint=new QLabel);
    d->hint->setWordWrap(true);
    layout->addStretch();
    root->addWidget(d->message=new QLabel);
    d->message->setWordWrap(true);d->message->setTextFormat(Qt::PlainText);
    auto *footer=new QHBoxLayout;
    root->addLayout(footer);
    footer->addStretch();
    footer->addWidget(button("Cancel",[this]{
        d->cancelDrag();d->ready=false;
        if(!d->settingsKey.isEmpty())d->settings.remove(d->settingsKey);
        d->leave();
    }));
    footer->addWidget(button("Apply",[this]{
        d->cancelDrag();
        if(d->base!=d->target()){d->save();return;}
        auto result=d->room;
        if(d->draft.isEmpty())result.remove("motion");else result["motion"]=d->draft;
        auto issue=validateMotion(result);
        if(issue.isEmpty())issue=d->apply(result);
        if(!issue.isEmpty()){d->message->setText(issue);d->message->show();return;}
        d->base=d->target();d->save();d->leave();
    }));
    connect(d->mode,&QComboBox::currentIndexChanged,this,[this,stack](int n){
        d->cancelDrag();stack->setCurrentIndex(n);d->refreshClip();
        d->index=n==1?d->points().size()-1:d->areas().size()-1;d->sync();
    });
    connect(d->actor,&QComboBox::currentIndexChanged,this,[this]{if(!d->syncing)d->loadActor();});
    connect(d->speed,&QSpinBox::valueChanged,this,[this](int v){
        if(!d->syncing){auto p=d->profile();p["speed"]=v;d->updateActor(p);}
    });
    connect(d->facing,&QComboBox::currentTextChanged,this,[this](QString s){
        if(!d->syncing){auto p=d->profile();p["facing"]=s;d->updateActor(p);}
    });
    connect(d->clip,&QComboBox::currentIndexChanged,this,[this]{if(!d->syncing)d->refreshClip();});
    connect(d->state,&QComboBox::currentTextChanged,this,[this]{if(!d->syncing)d->showBinding();});
    connect(d->path,&QComboBox::currentIndexChanged,this,[this]{
        if(!d->syncing){d->index=d->points().size()-1;d->sync();}
    });
    connect(d->title,&QLineEdit::textEdited,this,[this](QString s){
        auto p=d->route();p["name"]=s;d->updatePath(p);
        d->path->setItemText(d->path->currentIndex(),s);d->save();
    });
    for(auto box:{d->selection,d->area})connect(box,&QComboBox::currentIndexChanged,this,[this](int i){
        if(!d->syncing){d->index=i;d->sync();}
    });
}
MotionPanel::~MotionPanel(){delete d;}
void MotionPanel::open(int slot) {
    d->cancelDrag();
    if(!d->ready) {
        auto file=d->canvas->property("roomManifest").toString();
        if(!file.isEmpty()) {
            d->royal=illustrated(file,d->room);
            auto path=QFileInfo(file).absoluteFilePath()+"#"+number(d->room["id"].toInt());
            d->settingsKey="motion/"+QCryptographicHash::hash(path.toUtf8(),QCryptographicHash::Sha256).toHex();
        }
        auto record=d->settingsKey.isEmpty()?Obj{}:QJsonDocument::fromJson(d->settings.value(d->settingsKey).toByteArray()).object();
        d->base=record.value("source").toObject(d->target());
        d->draft=record.value("draft").toObject(d->base.value("motion").toObject());
        d->ready=true;
    } else if(d->draft==d->base.value("motion").toObject()) {
        d->base=d->target();d->draft=d->base.value("motion").toObject();
    }
    if(slot>=0)d->mode->setCurrentIndex(0);
    auto old=slot<0?d->id():number(slot);
    auto s=slot<0?d->state->currentText():QString();
    auto catalog=motionCatalog(d->base,d->royal);
    d->syncing=true;
    d->actor->clear();
    for(auto id:catalog.keys())d->actor->addItem(catalog[id].toObject()["name"].toString(),id);
    d->actor->setCurrentIndex(qMax(0,d->actor->findData(old)));
    d->loadActor(s);d->loadPaths(d->key());d->save();
}


void MotionPanel::showEvent(QShowEvent *) {
    if(d->frames.size()>1)d->previewClock.start(120);
}
void MotionPanel::hideEvent(QHideEvent *) {
    d->previewClock.stop();
    d->cancelDrag();
}
int MotionPanel::selectedCast() const {return d->castIndex;}
QImage MotionPanel::preview(const QImage &fallback) const {
    const auto &image=d->frames.isEmpty() || d->frames.at(d->frame).isNull()?fallback:d->frames.at(d->frame);
    if(d->facing->currentText()=="left")return image.transformed(QTransform::fromScale(-1,1));
    return image;
}
void MotionPanel::paint(QPainter &p) {
    auto band=floorBand(d->base);
    auto green=QColor("#73edd4"),gold=QColor("#ffcc60");
    int n=d->mode->currentIndex();
    p.setPen(QPen(green,1));
    p.setBrush(QColor(48,221,167,42));
    p.drawRect(QRect(QPoint(22,band[0].toInt()),QPoint(298,band[1].toInt())));
    auto a=d->areas();
    for(int i=0;i<a.size();++i) {
        auto rect=zone(a.at(i));
        p.setPen(QPen(n==2 && i==d->index?gold:green,1));
        p.drawRect(rect);
        if(n==2)for(auto pt:{rect.topLeft(),rect.topRight(),rect.bottomLeft(),rect.bottomRight()})p.drawEllipse(pt,3,3);
    }
    p.setRenderHint(QPainter::Antialiasing);
    QPoint feet(band[2].toInt(),band[3].toInt());
    for(auto raw:d->base.value("cast").toArray()) {
        auto row=raw.toArray();
        if(row.at(0)==d->id().toInt())feet={row.at(1).toInt(),row.at(2).toInt()};
    }
    p.setPen(QPen(gold,1.5));p.setBrush(QColor("#162338"));p.drawEllipse(feet,8,3);
    if(n==0)return;
    auto pts=d->points();
    auto font=p.font();font.setPixelSize(8);font.setBold(true);p.setFont(font);
    for(int i=0;i<pts.size();++i) {
        auto pt=location(pts.at(i));
        p.setPen(QPen(green,1.5,i?Qt::SolidLine:Qt::DashLine));
        p.drawLine(feet,pt);feet=pt;
    }
    for(int i=0;i<pts.size();++i) {
        auto pt=location(pts.at(i));
        p.save();p.translate(pt);
        if(n==1 && i==d->index){p.setPen(QPen(Qt::white,1));p.drawEllipse(QPoint(),9,9);}
        p.setPen(QPen(QColor("#162338"),1));
        if(i==pts.size()-1){p.setBrush(gold);p.rotate(45);p.drawRect(-5,-5,10,10);p.rotate(-45);}
        else {p.setBrush(green);p.drawEllipse(QPoint(),6,6);}
        p.drawText(QRect(-7,-6,14,12),Qt::AlignCenter,number(i+1));
        p.restore();
    }
}

bool MotionPanel::input(QEvent *event,QPoint at,bool inside) {
    int n=d->mode->currentIndex();
    if(event->type()==QEvent::KeyPress) {
        auto k=static_cast<QKeyEvent*>(event);
        if(k->key()==Qt::Key_Escape){if(d->drag)d->cancelDrag();else d->leave();return true;}
        if(k->key()==Qt::Key_Delete){if(!d->drag)d->erase();return true;}
        if(k->key()==Qt::Key_Menu || (k->key()==Qt::Key_F10 && k->modifiers()==Qt::ShiftModifier)){
            QMenu menu(this);
            if(!n)menu.addAction("Edit sprite and animation…",this,[this]{
                if(d->base==d->target())d->edit(d->id().toInt());
            });
            if(n==1)menu.addAction("Add path",d->addPathButton,&QPushButton::click);
            if(n==2)menu.addAction("Add area",d->addArea,&QPushButton::click);
            if(n && d->index>=0)menu.addAction(n==1?"Remove point":"Remove area",this,[this]{d->erase();});
            menu.exec(d->canvas->mapToGlobal(d->canvas->rect().center()));return true;
        }
        if(n==2 && d->index>=0 && !d->drag && k->key()>=Qt::Key_Left && k->key()<=Qt::Key_Down) {
            QPoint delta((k->key()==Qt::Key_Right)-(k->key()==Qt::Key_Left),
                         (k->key()==Qt::Key_Down)-(k->key()==Qt::Key_Up));
            auto a=d->areas();
            auto rect=zone(a.at(d->index));
            if(k->modifiers()&Qt::ShiftModifier)rect.setBottomRight(rect.bottomRight()+delta);
            else rect.translate(delta);
            if(rect.width()>1 && rect.height()>1 && QRect(QPoint(22,56),QPoint(298,234)).contains(rect)) {
                a[d->index]=bounds(rect.topLeft(),rect.bottomRight());d->updateAreas(a);d->save();
            }
            return true;
        }
        if(n==1 && !d->key().isEmpty() && !d->drag) {
            auto pts=d->points();
            if(k->key()==Qt::Key_Insert && pts.size()<16) {
                auto band=floorBand(d->base);
                d->index=pts.size();pts.append(Array{band.at(2),band.at(3)});
            } else if(d->index>=0 && d->index<pts.size() && k->key()>=Qt::Key_Left && k->key()<=Qt::Key_Down) {
                auto pt=location(pts.at(d->index));
                int step=k->modifiers()&Qt::ShiftModifier?5:1;
                pt.rx()+=step*((k->key()==Qt::Key_Right)-(k->key()==Qt::Key_Left));
                pt.ry()+=step*((k->key()==Qt::Key_Down)-(k->key()==Qt::Key_Up));
                pts[d->index]=Array{qBound(22,pt.x(),298),qBound(56,pt.y(),234)};
            } else return false;
            d->updatePoints(pts);d->sync();d->save();return true;
        }
    }
    if(event->type()!=QEvent::MouseButtonPress && event->type()!=QEvent::MouseMove &&
       event->type()!=QEvent::MouseButtonRelease && event->type()!=QEvent::MouseButtonDblClick)return false;
    auto mouse=static_cast<QMouseEvent*>(event);
    if(n)at={qBound(22,at.x(),298),qBound(56,at.y(),234)};
    if(event->type()==QEvent::MouseButtonPress) {
        d->canvas->setFocus();
        if(!inside || d->drag)return true;
        if(!n) {
            auto band=floorBand(d->base);
            QStringList hits;
            if(QRect(band[2].toInt()-22,band[3].toInt()-56,44,58).contains(at))hits<<"0";
            for(auto raw:d->base.value("cast").toArray()) {
                auto r=raw.toArray();
                if(QRect(r.at(1).toInt()-22,r.at(2).toInt()-56,44,58).contains(at))hits<<number(r.at(0).toInt());
            }
            if(hits.isEmpty())return true;
            if(mouse->button()==Qt::RightButton || hits.size()>1) {
                QMenu menu(this);
                for(auto slot:hits) {
                    auto i=d->actor->findData(slot);
                    auto name=d->actor->itemText(i).replace("&","&&");
                    menu.addAction("Character motion · "+name,this,[this,i]{d->actor->setCurrentIndex(i);});
                    if(d->base==d->target())menu.addAction("Edit sprite and animation · "+name+"…",this,[this,i]{
                        d->actor->setCurrentIndex(i);d->edit(d->id().toInt());
                    });
                }
                menu.exec(mouse->globalPosition().toPoint());
            } else d->actor->setCurrentIndex(d->actor->findData(hits.first()));
            return true;
        }
        d->backup=d->draft;
        d->index=-1;
        if(n==1) {
            auto pts=d->points();
            for(int i=pts.size()-1;i>=0;--i)if(QLineF(at,location(pts.at(i))).length()<=7){d->index=i;break;}
        } else {
            auto a=d->areas();
            for(int i=a.size()-1;i>=0 && d->index<0;--i) {
                auto r=zone(a.at(i));
                for(auto corner:{r.topLeft(),r.topRight(),r.bottomLeft(),r.bottomRight()})
                    if(QLineF(at,corner).length()<=6){d->index=i;d->start=r.topLeft()+r.bottomRight()-corner;break;}
                if(d->index<0 && mouse->button()==Qt::RightButton && r.contains(at))d->index=i;
            }
        }
        if(mouse->button()!=Qt::LeftButton) {
            d->sync();
            if(d->index>=0) {
                QMenu menu(this);
                menu.addAction(n==1?"Remove point":"Remove area",this,[this]{d->erase();});
                menu.exec(mouse->globalPosition().toPoint());
            }
            return true;
        }
        if(d->index<0 && n==1) {
            if(d->key().isEmpty()){d->path->setFocus();return true;}
            auto pts=d->points();
            if(pts.size()>=16){d->message->setText("Each path holds 16 points.");d->message->show();return true;}
            d->index=pts.size();pts.append(point(at));d->updatePoints(pts);
        } else if(d->index<0) {
            auto a=d->areas();
            if(a.size()>=12){d->message->setText("Each room holds 12 extra areas.");d->message->show();return true;}
            d->index=a.size();d->start=at;a.append(bounds(at,at));d->updateAreas(a);
        }
        d->drag=true;d->sync();
    } else if(d->drag) {
        d->move(at);
        if(event->type()==QEvent::MouseButtonRelease) {
            if(n==2 && (d->start.x()==at.x() || d->start.y()==at.y()))d->cancelDrag();
            d->drag=false;d->sync();d->save();
        }
    }
    return true;
}
}
