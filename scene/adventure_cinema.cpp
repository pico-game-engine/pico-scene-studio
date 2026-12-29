#include "adventure_cinema.hpp"
#include "adventure_dialogue.hpp"
#include "adventure_motion.hpp"
#include "cutscene_strip.hpp"
#include "king.hpp"
#include "pickup_sound.hpp"
#include "sprite_studio.hpp"
#include "studio_tools.hpp"
#include <QComboBox>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QShortcut>
#include <QScopedValueRollback>
#include <QSpinBox>
#include <QSplitter>
#include <QTimer>
#include <QUuid>

namespace king::cinema {
namespace {
constexpr int tickMs=120;
const QStringList tracks={"actor","expression","animation","dialogue","effect","event","camera","sound"};
bool actorTrack(QString k){return k=="actor" || k=="animation" || k=="expression" || k=="dialogue" || k=="effect";}
QStringList choices(const Obj &room,QString track,int actor,bool opening) {
    if(track=="actor")return {"hop"};
    if(track=="expression")return {"shock","angry","worried","happy"};
    if(track=="effect")return {"particles","flash"};
    if(track=="camera")return {"shake"};
    if(track=="sound")return {"chime"};
    if(track=="event")return opening?QStringList{"swap","marker"}:QStringList{"marker"};
    if(track!="animation")return {};
    QStringList states{"talk"};
    if(!actor)states<<"walk"<<"pickup";
    else if(actor==7 || actor==8 || actor==12)states<<"walk";
    if(!opening)states+=room["motion"].toObject()["actors"].toObject()[QString::number(actor)].toObject()["states"].toObject().keys();
    states.removeDuplicates();return states;
}
Obj actors(const Obj &room,bool opening) {
    if(opening)return {{"0",Obj{{"name","Pip"}}},{"8",Obj{{"name","Fumbleworth"}}}};
    return motionCatalog(room,hasSpell(room));
}
bool only(const Obj &data,QStringList names) {
    for(auto key:data.keys())if(!names.contains(key))return false;
    return true;
}
bool aligned(int n){return n>=0 && n%tickMs==0;}
QString check(const Obj &room,const Obj &seq) {
    const auto duration=seq["duration"].toInt(-1);
    const auto cues=seq["cues"].toArray();
    const bool opening=seq["opening"].toBool();
    static const QRegularExpression id("^[A-Za-z][A-Za-z0-9_]{0,39}$");
    if(!only(seq,{"id","name","duration","opening","cues"}) || !id.match(seq["id"].toString()).hasMatch() ||
       seq["name"].toString().trimmed().isEmpty() || seq["name"].toString().size()>48)
        return "Use a cutscene ID and a name up to 48 characters.";
    if(!aligned(duration) || duration<tickMs || duration>60000 || !seq["cues"].isArray() || cues.size()>64)
        return "Use up to 64 cues and 120 to 60000 ms in steps of 120 ms.";
    if((seq.contains("opening") && !seq["opening"].isBool()) || (opening && !hasSpell(room)))
        return "The opening spell needs Classic court. Remove its opening sequence before detaching the story or kit.";
    auto cast=actors(room,opening);
    QMap<QString,QList<QPair<int,int>>> periods;
    int swaps=0;
    for(auto raw:cues) {
        const auto cue=raw.toObject();
        auto k=cue["track"].toString(),v=cue["value"].toString();
        int at=cue["at"].toInt(-1),len=cue["length"].toInt(-1),actor=cue["actor"].toInt(-1);
        if(!only(cue,{"track","value","at","length","actor"}) || !tracks.contains(k) ||
           !aligned(at) || !aligned(len) || !len || at>duration || len>duration-at)
            return "Keep every cue inside the timeline, in steps of 120 ms.";
        bool needs=actorTrack(k) && !(k=="effect" && v=="flash");
        if(needs!=cue.contains("actor") || (needs && !cast.contains(QString::number(actor)) && !(opening && actor==7 && k=="effect")))
            return "Choose an actor on this stage. Reassign cutscene cues before removing a character.";
        if(k=="dialogue") {
            if(v.trimmed().isEmpty() || v.size()>108 || v.contains(QRegularExpression("[^ -~]")))
                return "Enter 1 to 108 printable ASCII characters for the line.";
        } else if(!choices(room,k,actor,opening).contains(v))return "Choose a compatible cue for "+k+".";
        if((k=="sound" || k=="event" || (k=="effect" && v=="flash")) && len!=tickMs)return "An event, sound or flash lasts one frame.";
        if(k=="event" && v=="swap") {
            ++swaps;
            if(at<tickMs || duration-at<2*tickMs)return "Leave room on both sides of the transformation.";
        }
        auto lane=k=="effect"?v:k;
        for(auto span:periods[lane])if(at<span.second && at+len>span.first)
            return "Move overlapping "+lane+" cues apart.";
        periods[lane].append({at,at+len});
    }
    if(opening && swaps!=1)return "Keep one Swap event in the opening spell.";
    return {};
}
Array actionList(const Obj &room) {
    Array entries;
    int s=0;
    for(auto raw:room["spots"].toArray()) {
        auto spot=raw.toObject();
        int r=0;
        for(auto rule:spot.value("rules").toArray()) {
            auto row=rule.toArray();
            const auto meta=row.at(4).toObject();
            auto action=row.at(0).toString();
            if(action.startsWith('*'))action="Use "+action.mid(1).replace('_',' ');
            auto label=spot.value("name").toString()+" / "+action+" #"+QString::number(r+1);
            entries.append(Obj{{"spot",s},{"rule",r++},{"name",label},{"sequence",meta["cinematic"].toString()}});
        }
        ++s;
    }
    return entries;
}
Array bindings(const Obj &room) {
    Array result;
    for(auto raw:actionList(room)) {
        auto a=raw.toObject();a.remove("name");
        if(!a.value("sequence").toString().isEmpty())result.append(a);
    }
    return result;
}
bool same(const Obj &a,const Obj &b){return a["spot"]==b["spot"] && a["rule"]==b["rule"];}
QString change(Obj &room,const Array &sequences,const Array &links) {
    auto draft=room;
    if(sequences.isEmpty())draft.remove("cinematics");else draft["cinematics"]=sequences;
    auto spots=room.value("spots").toArray();
    int matched=0;
    for(int s=0;s<spots.size();++s) {
        auto spot=spots.at(s).toObject();
        auto rules=spot.value("rules").toArray();
        for(int r=0;r<rules.size();++r) {
            auto row=rules.at(r).toArray();
            auto meta=row.at(4).toObject();
            meta.remove("cinematic");
            for(auto raw:links) {
                const auto link=raw.toObject();
                if(link["spot"]!=s || link["rule"]!=r)continue;
                if(!only(link,{"spot","rule","sequence"}) || link["sequence"].toString().isEmpty() || meta.contains("cinematic"))
                    return "Select one reward per action.";
                if(row.size()==4) {
                    auto error=dialogue::attach(row);
                    if(!error.isEmpty())return error;
                    meta=row.at(4).toObject();
                }
                meta["cinematic"]=link["sequence"];++matched;
            }
            if(row.size()>4)row[4]=meta;
            rules[r]=row;
        }
        spot["rules"]=rules;spots[s]=spot;
    }
    if(matched!=links.size())return "Choose an existing action in this room.";
    draft["spots"]=spots;
    auto issue=validateRoom(draft);
    if(issue.isEmpty())room=draft;
    return issue;
}
}
QString validate(const Obj &room) {
    const auto seqs=room["cinematics"].toArray();
    if((room.contains("cinematics") && !room["cinematics"].isArray()) || seqs.size()>16)
        return "Use up to 16 cutscenes per room.";
    QSet<QString> ids;
    QString opening;
    for(auto raw:seqs) {
        const auto seq=raw.toObject();
        auto issue=check(room,seq);
        if(!issue.isEmpty())return issue;
        auto id=seq["id"].toString();
        if(ids.contains(id))return "Give each cutscene its own ID.";
        ids.insert(id);
        if(seq["opening"].toBool()) {
            if(!opening.isEmpty())return "Choose a single opening spell.";
            opening=id;
        }
    }
    for(auto spot:room["spots"].toArray())for(auto raw:spot.toObject()["rules"].toArray()) {
        const auto row=raw.toArray();
        const auto m=row.at(4).toObject();
        if(!m.contains("cinematic"))continue;
        auto id=m["cinematic"].toString();
        if(!ids.contains(id) || id==opening)return "Choose a reward sequence in this room.";
        for(auto token:row.at(2).toString().split(' '))if(token=="end" || token.startsWith('@'))
            return "Attach rewards to actions that stay in this room.";
    }
    return {};
}

QString command(const QString &manifest,Obj &room,const Obj &args,Obj &out) {
    auto draft=room;
    if(args["operation"]=="editCinematics") {
        if(!args["sequences"].isArray() || !args["bindings"].isArray())return "Supply both sequences and bindings.";
        auto issue=change(draft,args["sequences"].toArray(),args["bindings"].toArray());
        if(!issue.isEmpty())return issue;
    }
    auto seqs=draft.value("cinematics").toArray();
    Obj catalog;
    for(auto k:tracks)catalog[k]=Array::fromStringList(choices(draft,k,0,hasSpell(draft)));
    out={{"sequences",seqs},{"bindings",bindings(draft)},{"actions",actionList(draft)},{"actors",actors(draft,false)},
         {"tracks",catalog},{"tickMs",tickMs}};
    Obj available;
    for(auto id:actors(draft,false).keys())available[id]=Array::fromStringList(choices(draft,"animation",id.toInt(),false));
    out["animations"]=available;
    if(hasSpell(draft)) {
        out["openingActors"]=actors(draft,true);
        out["openingParticleTarget"]=Obj{{"id",7},{"name","King Reginald"}};
    }
    if(args.contains("sequenceId") || args.contains("atMs")) {
        Obj found;
        for(auto raw:seqs)if(raw.toObject()["id"]==args["sequenceId"])found=raw.toObject();
        int at=args.contains("atMs")?args["atMs"].toInt(-1):0;
        if(found.isEmpty() || !aligned(at) || at>=found.value("duration").toInt())return "Select a sequence ID and a frame inside its duration.";
        Obj motion;
        QImage image;
        auto issue=sampler(manifest,draft)(found,at/tickMs,motion,image);
        if(!issue.isEmpty())return issue;
        out["motion"]=motion;
        out["previewPng"]=sprites::encode(image);
    }
    room=draft;
    return {};
}
}

#include <QHideEvent>
#include <QScrollArea>
#include <QSlider>
#include <QTabWidget>
#include <QToolButton>
#include <QVBoxLayout>
#include <QPointer>

namespace king::cinema {
namespace {
QString pretty(QString text) {
    if(!text.isEmpty())text[0]=text.at(0).toUpper();
    return text;
}
int snap(int value){return qRound(value/double(tickMs))*tickMs;}
QSpinBox *timeField() {
    auto field=new QSpinBox;
    field->setRange(0,60000);
    field->setSuffix(" ms");
    field->setSingleStep(tickMs);
    field->setKeyboardTracking(false);
    return field;
}
QComboBox *selector() {
    auto box=new QComboBox;
    box->setMinimumContentsLength(8);
    box->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    return box;
}
struct Edit {
    Array sequences,links;
    int index=0,selected=0;
};
}
class Timeline final : public QWidget {
    Obj base;
    Edit work,initial;
    QList<Edit> undo,redo;
    Sample sample;
    std::function<void()> changed;
    cutscene::Draft draft;
    cutscene::Strip *strip=new cutscene::Strip(draft);
    QComboBox *sequences=selector(),*type=selector(),*target=selector(),*value=selector();
    QLineEdit *name=new QLineEdit,*line=new QLineEdit;
    QSpinBox *duration=timeField(),*start=timeField(),*length=timeField(),*position=timeField();
    QSlider *scrub=new QSlider(Qt::Horizontal);
    QLabel *monitor=new QLabel,*status=new QLabel;
    QTabWidget *tabs=new QTabWidget;
    QListWidget *uses=new QListWidget;
    QFormLayout *fields=new QFormLayout;
    QPushButton *play,*del,*remove,*add,*back,*forward;
    QTimer clock;
    QImage frame;
    void fitMonitor() {
        if(!frame.isNull())monitor->setPixmap(QPixmap::fromImage(frame).scaled(monitor->size(),Qt::KeepAspectRatio));
        else monitor->clear();
    }
    bool eventFilter(QObject *o,QEvent *e) override {
        if(o==monitor && e->type()==QEvent::Resize)fitMonitor();
        return QWidget::eventFilter(o,e);
    }
    QSoundEffect *chime=nullptr;
    bool loading=false;
    Obj seq() const {return work.sequences.at(work.index).toObject();}
    Array cues() const {return seq().value("cues").toArray();}
    Obj cue() const {return cues().at(work.selected).toObject();}
    bool opening() const {return seq().value("opening").toBool();}
    int end() const {return qMax(0,seq().value("duration").toInt()-tickMs);}
    void halt() {
        clock.stop();
        if(chime)chime->stop();
        play->setText("Play");
    }
    void hideEvent(QHideEvent *e) override {halt();QWidget::hideEvent(e);}
    void showEvent(QShowEvent *e) override {
        QWidget::showEvent(e);
        seek(position->value());
        if(auto focus=focusWidget())focus->setFocus();
    }
    void seek(int ms,bool playing=false) {
        if(!playing)halt();
        int at=qBound(0,snap(ms),end());
        QSignalBlocker one(position),two(scrub);
        position->setValue(at);scrub->setValue(at);
        strip->playhead=at;strip->viewport()->update();
        if(!isVisible())return;
        if(seq().isEmpty()) {
            frame={};monitor->clear();status->setText("Add a cutscene, then add a cue.");return;
        }
        auto issue=check(base,seq());
        Obj motion;
        QImage image;
        if(issue.isEmpty())issue=sample(seq(),at/tickMs,motion,image);
        if(!issue.isEmpty()) {
            halt();frame={};monitor->clear();status->setText(issue);return;
        }
        frame=image;fitMonitor();
        auto shot=motion.value("shot").toObject();
        QStringList notes;
        for(auto key:{"event","sound"})if(shot.contains(key))notes<<pretty(shot.value(key).toString());
        if(playing && shot.value("sound")=="chime")playChime(chime,this);
        status->setText(notes.isEmpty()?QString("Frame %1 of %2").arg(at/tickMs+1).arg(end()/tickMs+1):notes.join(" · "));
    }
    void toggle() {
        if(clock.isActive()){halt();return;}
        if(seq().isEmpty())return;
        int ms=position->value();
        if(ms==end())ms=0;
        clock.start();play->setText("Pause");seek(ms,true);
    }
    void updateDirty() {
        setProperty("dirty",work.sequences!=initial.sequences || work.links!=initial.links);
        if(changed)changed();
    }
    void commit(Edit next,int ms=-1) {
        if(loading || (next.sequences==work.sequences && next.links==work.links))return;
        if(undo.size()==80)undo.removeFirst();
        undo.append(work);redo.clear();
        work=next;updateDirty();
        refresh(ms);
    }
    void restore(bool previous) {
        auto &from=previous?undo:redo;
        if(from.isEmpty())return;
        (previous?redo:undo).append(work);
        work=from.takeLast();updateDirty();refresh();
    }
    void replace(Obj item,int ms=-1) {
        if(loading || work.sequences.isEmpty())return;
        auto next=work;
        next.sequences[next.index]=item;
        commit(next,ms);
    }
    void modify(Obj item,int ms=-1) {
        if(loading || cue().isEmpty())return;
        auto rows=cues();rows[work.selected]=item;
        auto s=seq();s["cues"]=rows;replace(s,ms);
    }
    void create(bool spell) {
        auto next=work;
        next.index=work.sequences.size();
        next.selected=0;
        Array rows;
        if(spell)rows.append(Obj{{"at",1080},{"length",120},{"track","event"},{"value","swap"}});
        Obj item{{"name",spell?"Opening spell":"New reward"},{"id","c"+QUuid::createUuid().toString(QUuid::Id128)},
                 {"duration",2040},{"cues",rows}};
        if(spell)item["opening"]=true;
        next.sequences.append(item);
        commit(next,0);name->setFocus();name->selectAll();
    }
    void eraseSequence() {
        for(auto raw:work.links)if(raw.toObject()["sequence"]==seq().value("id")){
            tabs->setCurrentIndex(1);status->setText("Uncheck linked actions first. Other rewards stay available.");return;
        }
        auto next=work;
        next.sequences.removeAt(next.index);
        next.index=qMax(0,next.index-1);next.selected=0;
        commit(next,0);
    }
    void eraseCue() {
        if(cue().isEmpty())return;
        auto next=work;
        auto rows=cues();rows.removeAt(next.selected);
        auto item=seq();item["cues"]=rows;
        next.sequences[next.index]=item;next.selected=qMax(0,next.selected-1);
        commit(next);
    }
    void insert(QString k) {
        if(seq().isEmpty())return;
        auto next=work;
        auto rows=cues();
        auto at=position->value();
        QString v=k=="dialogue"?"Hello!":choices(base,k,0,opening()).value(0);
        if(k=="event" && opening())for(auto raw:rows)if(raw.toObject()["value"]=="swap")v="marker";
        int len=k=="sound" || k=="event"?tickMs:qMin(end()-at+tickMs,8*tickMs);
        Obj item{{"track",k},{"value",v},{"at",at},{"length",len}};
        if(actorTrack(k))item["actor"]=0;
        next.selected=rows.size();rows.append(item);
        auto s=seq();s["cues"]=rows;next.sequences[next.index]=s;
        commit(next);
        tabs->setCurrentIndex(0);
        if(k=="dialogue"){line->setFocus();line->selectAll();}
    }
    void options() {
        QScopedValueRollback guard(loading,true);
        const auto item=cue();
        auto k=item["track"].toString(),v=item["value"].toString();
        int actor=item["actor"].toInt();
        remove->setEnabled(!item.isEmpty());
        tabs->setTabEnabled(0,!item.isEmpty());
        fields->parentWidget()->setEnabled(!item.isEmpty());
        auto cast=actors(base,opening());
        if(opening() && k=="effect")cast["7"]=Obj{{"name","King Reginald"}};
        target->clear();
        for(auto id:cast.keys())target->addItem(cast.value(id).toObject()["name"].toString()+(opening() || id=="0"?QString():" #"+QString::number(id.toInt()-5)),id.toInt());
        target->setCurrentIndex(target->findData(actor));
        fields->setRowVisible(target,item.contains("actor"));
        fields->setRowVisible(line,k=="dialogue");
        fields->setRowVisible(value,k!="dialogue");
        if(line->text()!=v)line->setText(v);
        value->clear();
        for(auto val:choices(base,k,actor,opening()))value->addItem(pretty(val),val);
        value->setCurrentIndex(value->findData(v));
        start->setValue(item["at"].toInt());
        length->setValue(item["length"].toInt());
        length->setEnabled(k!="event" && k!="sound" && !(k=="effect" && v=="flash"));
        if(!k.isEmpty())type->setCurrentIndex(type->findData(k));
    }
    void choose(int i) {
        work.selected=i;
        draft.select({i,-1});strip->reveal(i);strip->viewport()->update();
        options();tabs->setCurrentIndex(0);
        seek(cue().value("at").toInt());
    }
    void refresh(int ms=-1) {
        QScopedValueRollback guard(loading,true);
        bool has=!seq().isEmpty(),canOpen=hasSpell(base);
        sequences->clear();
        int n=0;
        for(auto raw:work.sequences) {
            const auto s=raw.toObject();
            if(s["opening"].toBool())canOpen=false;
            sequences->addItem(QString("%1 · %2").arg(++n).arg(s["name"].toString()));
        }
        sequences->setCurrentIndex(has?work.index:-1);
        if(auto b=findChild<QPushButton*>("AddOpening"))b->setVisible(canOpen);
        name->setEnabled(has);duration->setEnabled(has);del->setEnabled(has);
        add->setEnabled(has);play->setEnabled(has);
        back->setEnabled(!undo.isEmpty());forward->setEnabled(!redo.isEmpty());
        if(name->text()!=seq().value("name").toString())name->setText(seq().value("name").toString());
        duration->setValue(end()+tickMs);position->setMaximum(end());scrub->setMaximum(end());
        draft={};draft.duration=end()+tickMs;
        for(auto raw:cues()) {
            const auto c=raw.toObject();
            auto k=c["track"].toString(),v=c["value"].toString();
            if(k=="effect" && v=="flash")k="flash";
            auto id=draft.add(pretty(v),c["length"].toInt(),Array{QJsonValue(Array{0,k})});
            cutscene::Clip clip;
            clip.source=id;clip.start=c["at"].toInt();clip.length=clip.out=c["length"].toInt();
            draft.clips.append(clip);
        }
        if(!cues().isEmpty())draft.select({work.selected,-1});
        strip->rebuild();
        strip->reveal(work.selected);
        uses->clear();
        for(auto raw:actionList(base)) {
            auto a=raw.toObject();
            auto entry=new QListWidgetItem(a.value("name").toString(),uses);
            entry->setData(Qt::UserRole,a);
            entry->setFlags(entry->flags()|Qt::ItemIsUserCheckable);
            entry->setCheckState(Qt::Unchecked);
            for(auto bound:work.links)if(same(bound.toObject(),a)) {
                if(bound.toObject()["sequence"]==seq().value("id"))entry->setCheckState(Qt::Checked);
                else {
                    entry->setFlags(entry->flags() & ~Qt::ItemIsEnabled);
                    entry->setToolTip("Detach this action from its current sequence first.");
                }
            }
        }
        tabs->setTabEnabled(1,has && !opening());
        options();
        seek(ms<0?position->value():ms);
    }
    void popup(QPoint p) {
        QMenu menu(this);
        auto edit=menu.addAction("Edit cue…");
        auto erase=menu.addAction("Remove cue");
        edit->setEnabled(!cue().isEmpty());erase->setEnabled(edit->isEnabled());
        auto addMenu=menu.addMenu("Add cue");
        for(auto k:tracks)addMenu->addAction(pretty(k),this,[this,k]{insert(k);});
        auto picked=menu.exec(p);
        if(picked==edit){tabs->setCurrentIndex(0);start->setFocus();}
        else if(picked==erase)eraseCue();
    }
public:
    void selectAction(int s,int r) {
        for(auto link:work.links)if(same(link.toObject(),{{"spot",s},{"rule",r}})){
            for(int i=0;i<work.sequences.size();++i)if(work.sequences.at(i).toObject()["id"]==link.toObject()["sequence"]){
                sequences->setCurrentIndex(i);strip->setFocus();return;
            }
        }
        for(int i=0;i<work.sequences.size();++i)if(!work.sequences.at(i).toObject()["opening"].toBool()) {
            sequences->setCurrentIndex(i);tabs->setCurrentIndex(1);
            for(int n=0;n<uses->count();++n)if(same(uses->item(n)->data(Qt::UserRole).toJsonObject(),{{"spot",s},{"rule",r}}))uses->setCurrentRow(n);
            status->setText("Check the highlighted action to play this reward.");
            return;
        }
        status->setText("Add a reward and choose its actions in Play after.");
    }
    Obj info() const {
        return {{"pending",property("dirty").toBool()},{"active",true},{"playing",clock.isActive()},
                {"atMs",position->value()},{"sequence",seq()},{"bindings",work.links}};
    }
    Timeline(QWidget *parent,const QString &path,const Obj &room,std::function<QString(const Obj &)> apply,
             std::function<void()> dirty,std::function<void()> finish)
      :QWidget(parent),base(room),sample(sampler(path,room)),changed(dirty) {
        setObjectName("AdventureTimeline");
        work.sequences=room["cinematics"].toArray();work.links=bindings(room);initial=work;
        auto main=new QVBoxLayout(this);main->setContentsMargins(2,2,2,2);main->setSpacing(3);
        auto body=new QWidget;main->addWidget(body,1);
        auto center=new QVBoxLayout(body);center->setContentsMargins(0,0,0,0);center->setSpacing(3);
        auto row=[&](){auto box=new QHBoxLayout;box->setSpacing(4);center->addLayout(box);return box;};
        auto button=[&](QHBoxLayout *box,QString text,auto fn){
            auto b=new QPushButton(text);box->addWidget(b);
            connect(b,&QPushButton::clicked,this,fn);return b;
        };
        auto header=row();
        sequences->setAccessibleName("Room cutscenes");sequences->setObjectName("AdventureSequences");
        name->setAccessibleName("Cutscene name");name->setMaxLength(48);
        name->setMinimumWidth(88);
        duration->setMinimum(tickMs);duration->setAccessibleName("Cutscene duration");
        header->addWidget(sequences,2);header->addWidget(name,2);header->addWidget(duration);
        button(header,"Add cutscene",[this]{create(false);});
        button(header,"Add spell",[this]{create(true);})->setObjectName("AddOpening");
        del=button(header,"Remove cutscene",[this]{eraseSequence();});
        back=button(header,"Undo",[this]{restore(true);});forward=button(header,"Redo",[this]{restore(false);});
        auto transport=row();
        play=button(transport,"Play",[this]{toggle();});play->setObjectName("AdventureCutPlay");
        position->setAccessibleName("Playhead");position->setObjectName("AdventurePlayhead");
        scrub->setAccessibleName("Scrub cutscene");scrub->setSingleStep(tickMs);
        transport->addWidget(position);transport->addWidget(scrub,2);
        for(auto k:tracks)type->addItem(pretty(k),k);
        type->setAccessibleName("New cue track");transport->addWidget(type);
        add=button(transport,"Add cue",[this]{insert(type->currentData().toString());});
        remove=button(transport,"Remove cue",[this]{eraseCue();});
        auto split=new QSplitter;center->addWidget(split,1);
        split->setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Ignored);
        split->setMinimumHeight(192);
        monitor->installEventFilter(this);
        monitor->setObjectName("AdventureShot");monitor->setAlignment(Qt::AlignCenter);
        monitor->setMinimumSize(142,112);monitor->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Ignored);
        split->addWidget(monitor);split->addWidget(strip);split->addWidget(tabs);
        tabs->setMinimumSize(210,192);
        auto props=new QWidget;props->setLayout(fields);
        fields->setContentsMargins(4,4,4,4);fields->setVerticalSpacing(3);
        fields->addRow("At",start);fields->addRow("Length",length);
        length->setMinimum(tickMs);
        fields->addRow("Actor",target);fields->addRow("Cue",value);
        fields->addRow("Line",line);line->setMaxLength(108);
        tabs->addTab(props,"Cue");tabs->addTab(uses,"Play after");
        uses->setAccessibleName("Play after these actions");
        split->setSizes({310,680,246});
        auto footer=new QHBoxLayout;main->addLayout(footer);
        status->setWordWrap(true);status->setTextFormat(Qt::PlainText);footer->addWidget(status,1);
        button(footer,"Cancel",finish);
        button(footer,"Apply",[=]{
            halt();
            Obj draftRoom=base;
            auto issue=change(draftRoom,work.sequences,work.links);
            if(issue.isEmpty())issue=apply(draftRoom);
            if(!issue.isEmpty()){status->setText(issue);return;}
            finish();
        });
        strip->useSpans();
        strip->setToolTip("Drag a cue or an edge in 120 ms steps. Click the ruler to seek. Arrows select and scrub. Insert adds a cue. Delete removes it. Shift+F10 edits it.");
        for(auto pair:{qMakePair(QKeySequence::Undo,back),qMakePair(QKeySequence::Redo,forward)}) {
            auto shortcut=new QShortcut(QKeySequence(pair.first),this);
            shortcut->setContext(Qt::WidgetWithChildrenShortcut);
            connect(shortcut,&QShortcut::activated,pair.second,&QPushButton::click);
        }
        strip->title=[](QString k){return pretty(k);};
        strip->seek=[this](int at){seek(at);};
        strip->choose=[this](cutscene::Selection s,bool){choose(s.clip);};
        strip->edit=[this]{tabs->setCurrentIndex(0);start->setFocus();};
        strip->begin=[this]{halt();};
        strip->changed=[this]{strip->viewport()->update();};
        strip->finish=[this]{
            if(cue().isEmpty())return;
            auto c=draft.clips.at(work.selected);
            int at=qBound(0,snap(c.start),end());
            auto item=cue();
            int len=length->isEnabled()?qBound(tickMs,snap(c.length),end()+tickMs-at):tickMs;
            item["at"]=at;item["length"]=len;
            modify(item,at);refresh(at);
        };
        strip->popup=[this](QPoint p){popup(p);};
        strip->trackMenu=[this](QPoint p,QString k,int ms,cutscene::Selection s){
            if(s.clip<0){seek(ms);type->setCurrentIndex(type->findData(k=="flash"?"effect":k));}
            popup(p);
        };
        for(auto pair:{qMakePair(Qt::Key_Insert,add),qMakePair(Qt::Key_Delete,remove),qMakePair(Qt::Key_Space,play)}) {
            auto a=new QAction(strip);a->setShortcut(pair.first);a->setShortcutContext(Qt::WidgetShortcut);
            connect(a,&QAction::triggered,pair.second,&QPushButton::click);strip->addAction(a);
        }
        connect(sequences,&QComboBox::currentIndexChanged,this,[this](int i){
            if(!loading && i>=0){work.index=i;work.selected=0;refresh(0);}
        });
        connect(name,&QLineEdit::textEdited,this,[this](QString text){auto s=seq();s["name"]=text;replace(s);});
        connect(duration,&QSpinBox::valueChanged,this,[this](int ms){
            if(loading)return;
            auto s=seq();s["duration"]=snap(ms);replace(s);
        });
        connect(position,&QSpinBox::valueChanged,this,[this](int ms){if(!loading)seek(ms);});
        connect(scrub,&QSlider::valueChanged,this,[this](int ms){if(!loading)seek(ms);});
        connect(start,&QSpinBox::valueChanged,this,[this](int ms){
            if(loading)return;
            auto c=cue();c["at"]=snap(ms);modify(c,snap(ms));
        });
        connect(length,&QSpinBox::valueChanged,this,[this](int ms){
            if(loading)return;
            auto c=cue();c["length"]=snap(ms);modify(c);
        });
        connect(line,&QLineEdit::textEdited,this,[this](QString v){
            auto c=cue();c["value"]=v;modify(c);
        });
        connect(value,&QComboBox::activated,this,[this]{
            auto c=cue();auto v=value->currentData().toString();c["value"]=v;
            if(c.value("track")=="effect") {
                if(v=="flash"){c.remove("actor");c["length"]=tickMs;}
                else c["actor"]=0;
            }
            modify(c);
        });
        connect(target,&QComboBox::activated,this,[this]{
            auto c=cue();int id=target->currentData().toInt();c["actor"]=id;
            auto list=choices(base,c.value("track").toString(),id,opening());
            if(!list.isEmpty() && !list.contains(c.value("value").toString()))c["value"]=list.first();
            modify(c);
        });
        connect(uses,&QListWidget::itemChanged,this,[this](QListWidgetItem *item){
            if(loading)return;
            auto next=work;
            auto a=item->data(Qt::UserRole).toJsonObject();
            for(int i=next.links.size()-1;i>=0;--i)if(same(a,next.links.at(i).toObject()))next.links.removeAt(i);
            if(item->checkState()==Qt::Checked){
                a.remove("name");a["sequence"]=seq().value("id");next.links.append(a);
            }
            // Keep the item alive until the view has handled this click.
            if(undo.size()==80)undo.removeFirst();
            undo.append(work);redo.clear();work=next;updateDirty();
            back->setEnabled(true);forward->setEnabled(false);
        });
        clock.setInterval(tickMs);
        connect(&clock,&QTimer::timeout,this,[this]{
            if(!isVisible() || position->value()>=end()){halt();return;}
            seek(position->value()+tickMs,true);
        });
        refresh(0);
    }
};
QWidget *timeline(QWidget *owner,const QString &manifest,const Obj &room,std::function<QString(const Obj &)> apply,
                  std::function<void()> changed,std::function<void()> finish) {
    return new Timeline(owner,manifest,room,apply,changed,finish);
}
void select(QWidget *editor,int spot,int rule){static_cast<Timeline*>(editor)->selectAction(spot,rule);}
Obj state(QWidget *editor){return static_cast<Timeline*>(editor)->info();}
}
