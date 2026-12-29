#include "king.hpp"
#include "project_assets.hpp"
#include "studio_tools.hpp"
#include "king_animation.hpp"
#include "king_workspace.hpp"
#include "sprite_studio.hpp"
#include <QTextBrowser>
#include <QMainWindow>
#include <QFileInfo>
#include <QComboBox>
#include <QScopedValueRollback>
#include <QTreeWidget>

namespace {
bool visiblePixels(const QImage &image) {
    for(int y=0;y<image.height();++y)for(int x=0;x<image.width();++x)
        if(qAlpha(image.pixel(x,y)))return true;
    return false;
}
}

namespace king {
namespace {
using namespace animation;
using namespace sprites;

struct Clip : Sequence {
    QString key;
    QString load(const QString &manifest,const Obj &room,QString id) {
        key=id;
        QString issue;
        Graphics local;
        local.blank=!illustrated(manifest,room);
        QScopedValueRollback<Graphics*> scope(graphics,&local);
        auto loadArt=[&](QString type,int from,int count) {
            if(local.blank)return;
            for(int i=from;i<from+count;++i) {
                auto file=type+QString::number(i)+".png";
                QString problem;
                auto image=readGraphic(manifest,file,problem);
                if(image.isNull()) {
                    if(projectInfo(manifest)["blankAdventure"].toBool()){issue=problem;return;}
                    image=QImage(":/examples/King/assets/graphics/"+file);
                }
                local.images.insert(file,image);
            }
        };
        if(key=="player") {
            prop=false;
            loadArt("cast",0,6);
            loadArt("action",0,8);
            if(!issue.isEmpty())return issue;
            base=local.blank ? QList<QImage>(46,canvas(44,56)) : playerFrames();
            for(int i=0;i<base.size();++i)
                names<<(i<4?"Walk right":i<6?"Idle":i<10?"Walk left":i<14?"Pick up":i<18?"Talk":
                       i<22?"Pick up left":i<26?"Talk left":i<30?"Breathe":i<38?"Reaction":"Reaction left");
        } else {
            auto kind=key.section(':',0,0);
            int i=key.section(':',1).toInt();
            prop=kind=="props";
            auto row=room[kind].toArray().at(i).toArray();
            if((!prop && kind!="cast") || i<0 || key!=kind+":"+QString::number(i) || (row.size()!=3 && row.size()!=4))
                return "Select an existing cast or props placement.";
            if(prop) {
                title=row[0].toString().section('/',-1).section('.',0,0);
                base.append(propImage(manifest,row[0].toString(),issue));
                if(!issue.isEmpty())return issue;
            } else {
                int actorId=row[0].toInt();
                if(actorId<6 || actorId>15)return "Unknown character.";
                loadArt("cast",actorId,1);
                if(actorId==7 || actorId==8 || actorId==12)loadArt("walk",actorId==8?0:actorId==7?4:8,4);
                if(!issue.isEmpty())return issue;
                base=actor(actorId,0,0).frames;
                names={"Idle","Breathe","Blink","Talk","Talk"};
                while(names.size()<base.size()-8)names<<"Walk";
                for(auto mood:{"Shock","Angry","Worried","Happy"}) names<<mood<<QString(mood)+" talking";
            }
        }
        auto clips=room.value("clips").toObject();
        const auto clip=clips.value(key).toObject();
        auto overrides=clip["frames"].toArray();
        ticks=clip.value("ticks").toInt(clip.contains("ticks")?0:1);
        if(ticks<1 || ticks>30 || (!prop && ticks!=1) ||
           (clips.contains(key) && (overrides.isEmpty() || (prop?overrides.size()>16:overrides.size()!=base.size()))))
            return "Check the animation length and frame timing.";
        if(prop && overrides.size()>1 && (base.first().width()>128 || base.first().height()>128))
            return "Use a prop up to 128 × 128 for animation.";
        auto timing=clip["holds"].toArray();
        if(clip.contains("holds") && (!prop || !clip["holds"].isArray() || timing.size()!=overrides.size()))
            return "Set one duration per prop frame.";
        for(int i=0;i<qMax(base.size(),overrides.size());++i) {
            int hold=timing.isEmpty()?ticks:timing.at(i).toInt();
            if(hold<1 || hold>30)return "Each frame must last 1–30 ticks.";
            holds.append(hold);
            auto frame=base.at(prop?0:i).convertToFormat(QImage::Format_ARGB32);
            auto png=overrides.at(i);
            if(!png.isUndefined() && !png.isString())return "Invalid sprite frame.";
            if(!png.toString().isEmpty())frame=decode(png.toString(),frame.size());
            if(frame.isNull())return "Check the PNG and dimensions for "+key;
            frames.append(frame);
            if(prop) names<<"Loop";
        }
        if(clip.contains("artwork")) {
            auto original=frames;
            auto error=restore(clip["artwork"].toObject());
            if(!error.isEmpty())return error;
            if(frames!=original)return "Layer artwork differs from its composite.";
        }
        for(int i=0;i<frames.size();++i) {
            int mood=frames.size()-8;
            groups.append(prop?0:key=="player"?
                (i<4?0:i<6?1:i<10?2:i<26?3+(i-10)/4:i<30?7:8+(i-30)/2):
                (i<5?0:i<mood?1+(i-5)/4:3+(i-mood)/2));
        }
        return {};
    }

    void store(Obj &room) const {
        auto clips=room.value("clips").toObject();
        bool changed=frames.size()!=base.size() || ticks!=1;
        Array values;
        for(int i=0;i<frames.size();++i) {
            bool painted=frames[i]!=base[prop?0:i].convertToFormat(QImage::Format_ARGB32);
            values.append(painted?encode(frames[i]):QString(""));
            changed|=painted;
        }
        Obj data{{"frames",values},{"ticks",ticks}};
        Array timing;
        for(int hold:holds)timing.append(hold);
        if(prop && std::any_of(holds.cbegin(),holds.cend(),[&](int n){return n!=ticks;})) {
            data["holds"]=timing;
            changed=true;
        }
        if(!layers.isEmpty() || !marks.isEmpty()) {
            data["artwork"]=document();
            changed=true;
        }
        if(changed) clips[key]=data;
        else clips.remove(key);
        if(clips.isEmpty())room.remove("clips");
        else room["clips"]=clips;
    }

};
}

QImage firstFrame(const Obj &room,const QString &key,QImage fallback) {
    // A blink or flash can start transparent. Keep its placement selectable.
    for(const auto &raw:room.value("clips").toObject()[key].toObject()["frames"].toArray()) {
        auto image=raw.toString().isEmpty()?fallback:decode(raw.toString());
        if(!image.isNull() && visiblePixels(image))return image;
    }
    return fallback;
}
QString animation::loadClips(const QString &manifest,const Obj &room,Graphics &target) {
    if(room.contains("clips") && !room["clips"].isObject())return "Invalid sprite animations.";
    const auto props=room["props"].toArray();
    for(int i=0;i<props.size();++i)
        if(props[i].toArray().at(0).toString().startsWith("sprite:") &&
           !room.value("clips").toObject().contains("props:"+QString::number(i)))
            return "Keep at least one visible frame or remove the drawn sprite.";
    QSet<int> animated;
    for(int i=0;i<props.size();++i)
    {
        auto options=props.at(i).toArray().at(3).toObject();
        auto marks=room["clips"].toObject()["props:"+QString::number(i)].toObject()["artwork"].toObject()["marks"].toArray();
        if(options["hide"].toBool() || options.contains("front") || options.contains("scroll") ||
           options.contains("drift") || !marks.isEmpty())animated.insert(i);
        if(options.contains("clip") && std::none_of(marks.cbegin(),marks.cend(),[&](QJsonValue m){
            return m.toObject()["clip"]==options["clip"];
        }))return "Choose an existing clip or All frames before removing a named clip.";
    }
    for(auto key:room.value("clips").toObject().keys()) {
        Clip clip;
        auto issue=clip.load(manifest,room,key);
        if(!issue.isEmpty())return issue;
        if(clip.prop && props.at(key.section(':',1).toInt()).toArray().at(0).toString().startsWith("sprite:") &&
           std::none_of(clip.frames.cbegin(),clip.frames.cend(),visiblePixels))
            return "Keep at least one visible frame or remove the drawn sprite.";
        if(clip.prop && clip.frames.size()>1)animated.insert(key.section(':',1).toInt());
        // A single painted pose is enough to start playing. Keep untouched
        // slots transparent in the source so they can be edited independently.
        if(target.blank && !clip.prop) {
            auto first=std::find_if(clip.frames.cbegin(),clip.frames.cend(),visiblePixels);
            if(first==clip.frames.cend())continue;
            const auto still=*first;
            for(auto &frame:clip.frames)if(!visiblePixels(frame))frame=still;
        }
        target.clips[room["id"].toInt()].insert(key,clip.frames);
    }
    if(animated.size()>8)return "Use up to eight animated or hideable props per room.";
    return {};
}
QString checkClips(const QString &manifest,const Obj &room) {
    Graphics target;
    auto resolved=room;
    auto issue=sprites::validateLinks(manifest,room);
    if(issue.isEmpty())issue=sprites::resolveLinks(manifest,resolved);
    return issue.isEmpty()?loadClips(manifest,resolved,target):issue;
}
}

namespace sprites {
QString place(Obj &room,const Sequence &seq,QPoint at) {
    if(!QRect(0,0,320,240).contains(at))return "Choose a point inside the room.";
    auto props=room["props"].toArray();
    if(props.size()>=64)return "Use up to 64 prop sprites in a room.";
    king::Clip clip;
    static_cast<Sequence&>(clip)=seq;
    clip.key="props:"+QString::number(props.size());
    const auto size=seq.frames.first().size();
    QImage blank(size,QImage::Format_ARGB32);
    blank.fill(Qt::transparent);
    clip.base={blank};
    if(std::none_of(seq.frames.cbegin(),seq.frames.cend(),visiblePixels))
        return "Draw at least one visible pixel before placing the sprite.";
    props.append(Array{QString("sprite:%1x%2/%3").arg(size.width()).arg(size.height()).arg(seq.title),at.x(),at.y()});
    room["props"]=props;
    clip.store(room);
    return {};
}
QString sharedCommand(const QString &,Obj &,const Obj &,Obj &,const Library &);
QString adventure(const QString &manifest,Obj &room,const Obj &args,Obj &result,const Library &library) {
    const bool edit=args["operation"]=="editSprite";
    if(args.contains("edits") && !args["edits"].isArray())return "Provide an array of sprite edits.";
    if(args["kind"]=="background") {
        if(args["frame"].toInt()!=0)return "Choose the single background frame.";
        Sequence seq;
        QString issue;
        seq.append(king::background(manifest,room,issue));
        if(!issue.isEmpty())return issue;
        seq.title="Background";
        seq.prop=false;
        seq.base=seq.frames;
        if(room.contains("backdrop"))issue=seq.restore(room["backdrop"].toObject());
        int index=0;
        if(edit && issue.isEmpty())issue=seq.modify(index,args);
        if(edit && issue.isEmpty())issue=seq.edits(index,args["edits"].toArray());
        if(!issue.isEmpty())return issue;
        if(edit)room["backdrop"]=seq.document();
        result=seq.inspect(0,true);
        return {};
    }
    if(args["kind"]=="shared")return sharedCommand(manifest,room,args,result,library);
    const bool creating=edit && args["action"]=="create";
    int frame=args["frame"].toInt(args.contains("frame")?-1:0);
    if(creating) {
        if(args["kind"]!="props" || !args["source"].isObject())return "Create a prop from a sprite source.";
        Sequence seq;
        auto issue=create(seq,args["source"].toObject(),library);
        if(!issue.isEmpty())return issue;
        if(frame<0 || frame>=seq.frames.size())return "Select an existing frame.";
        auto initial=args;
        initial.remove("action");
        issue=seq.modify(frame,initial);
        if(!issue.isEmpty())return issue;
        issue=seq.edits(frame,args["edits"].toArray());
        if(!issue.isEmpty())return issue;
        const int index=room["props"].toArray().size();
        issue=place(room,seq,{args["x"].toInt(args.contains("x")?-1:160),args["y"].toInt(args.contains("y")?-1:180)});
        if(!issue.isEmpty())return issue;
        result=seq.inspect(frame);
        result["index"]=index;
        result["key"]="props:"+QString::number(index);
        return {};
    }
    auto key=args["kind"].toString();
    if(key!="player")key+=":"+QString::number(args["index"].toInt(-1));
    const auto link=room.value("clips").toObject()[key].toObject()["shared"].toString();
    if(edit && !link.isEmpty())return "Edit the shared source or detach this placement first.";
    king::Clip clip;
    auto resolved=room;
    auto issue=resolveLinks(manifest,resolved);
    if(issue.isEmpty())issue=clip.load(manifest,resolved,key);
    if(!issue.isEmpty())return issue;
    if(frame<0 || frame>=clip.frames.size())return "Select an existing frame.";
    if(edit) {
        issue=clip.modify(frame,args);
        if(issue.isEmpty())issue=clip.edits(frame,args["edits"].toArray());
        if(!issue.isEmpty())return issue;
        clip.store(room);
    }
    result=clip.inspect(frame,clip.prop && clip.expandable());
    result["key"]=key;
    if(!link.isEmpty())result["shared"]=link;
    return {};
}
}

namespace king {
namespace {
QString projectKey(const QString &manifest) {
    return QFileInfo(manifest).canonicalFilePath()+"#"+project_assets::projectId(manifest);
}
}
void Workspace::paintBackground() {
    auto *host=qobject_cast<QMainWindow*>(window());
    QWidget *owner=host?static_cast<QWidget*>(host):this;
    const auto project=projectKey(manifest);
    const auto target=project+"#"+QString::number(room["id"].toInt())+":background";
    sprites::Sequence seq;
    QString issue;
    seq.append(king::background(manifest,room,issue));
    seq.base=seq.frames;
    seq.prop=false;
    seq.title="Background";
    if(issue.isEmpty() && room.contains("backdrop"))issue=seq.restore(room["backdrop"].toObject());
    if(!issue.isEmpty()){detail->setPlainText(issue);return;}
    sprites::edit(owner,seq,[host,owner,project,original=room](const sprites::Sequence &result)->QString {
        auto *work=dynamic_cast<Workspace*>(host?host->centralWidget():owner);
        if(!work || projectKey(work->manifest)!=project || work->room["id"]!=original.value("id") ||
           work->room["backdrop"]!=original.value("backdrop") || work->room["background"]!=original.value("background"))
            return "Return to the original room and background before applying.";
        auto draft=work->room;
        draft["backdrop"]=result.document();
        return work->apply(draft);
    },0,target);
}
void Workspace::editSprite(bool player,int initial) {
    auto mode=section->currentIndex();
    if(!player && (mode<2 || mode>3 || !tree->currentItem()))return;
    auto key=player?QString("player"):QString(mode==2?"cast:":"props:")+QString::number(tree->indexOfTopLevelItem(tree->currentItem()));
    if(room.value("clips").toObject()[key].toObject().contains("shared")) {
        sharedSprites(initial);return;
    }
    Clip clip;
    auto issue=clip.load(manifest,room,key);
    if(!issue.isEmpty()){detail->setPlainText(issue);return;}
    if(initial<0 || initial>=clip.frames.size()){detail->setPlainText("Choose an existing frame.");return;}
    if(!clip.prop) clip.title=player?QString("Player"):QString("Character");
    // The main editor survives a level switch. Resolve the active workspace
    // again on Apply, then compare the source placement and animation below.
    auto *host=qobject_cast<QMainWindow*>(window());
    QWidget *owner=host?static_cast<QWidget*>(host):this;
    const auto project=projectKey(manifest);
    const auto target=project+"#"+QString::number(room["id"].toInt())+":"+key;
    clip.title+=" · "+room["name"].toString();
    sprites::edit(owner,clip,[host,owner,project,clip,original=room](const sprites::Sequence &result) mutable -> QString {
        auto *work=dynamic_cast<Workspace*>(host?host->centralWidget():owner);
        if(!work || projectKey(work->manifest)!=project || work->room["id"]!=original.value("id"))
            return "Return to "+original.value("name").toString()+" in the original project to apply.";
        const auto &room=work->room;
        // Placement IDs are positional. Never follow a shifted list index,
        // but permit unrelated dialogue and background edits.
        const auto kind=clip.key.section(':',0,0);
        const auto placement=clip.key.section(':',1).toInt();
        if((kind!="player" && room[kind].toArray().at(placement)!=original.value(kind).toArray().at(placement)) ||
           room.value("clips").toObject().value(clip.key)!=original.value("clips").toObject().value(clip.key))
            return "Sprite changed. Reopen it before applying.";
        auto draft=room;
        static_cast<sprites::Sequence&>(clip)=result;
        clip.store(draft);
        return work->apply(draft);
    },initial,target);
}
void Workspace::createSprite(QPoint at) {
    const Library empty;
    auto *host=qobject_cast<QMainWindow*>(window());
    QWidget *owner=host?static_cast<QWidget*>(host):this;
    sprites::start(owner,spriteModels?*spriteModels:empty,
            [host,owner,at,project=projectKey(manifest),id=room["id"],name=room["name"].toString()](const sprites::Sequence &seq)->QString{
        auto *work=dynamic_cast<Workspace*>(host?host->centralWidget():owner);
        if(!work || projectKey(work->manifest)!=project || work->room["id"]!=id)
            return "Return to "+name+" in the original project to place this sprite.";
        const auto &room=work->room;
        const int index=room["props"].toArray().size();
        auto draft=room;
        auto issue=sprites::place(draft,seq,at);
        if(issue.isEmpty())issue=work->apply(draft);
        if(issue.isEmpty()) {
            work->section->setCurrentIndex(3);
            work->tool("Select");
            work->tree->setCurrentItem(work->tree->topLevelItem(index));
        }
        return issue;
    });
}
}
