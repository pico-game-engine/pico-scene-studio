#include "king.hpp"
#include "sprite_studio.hpp"
#include "adventure_items.hpp"
#include "project.hpp"
#include "studio_tools.hpp"
#include <QBuffer>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QImageReader>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>

namespace king {
using Obj=QJsonObject;
using Array=QJsonArray;

Obj emptyRoom(int id,const QString &name) {
    return {{"id",id},{"name",name},{"background",""},{"cast",Array{}},{"spots",Array{}},{"look",Array{}}};
}

static Obj document(const QString &manifest,const QString &path) {
    const auto root=QFileInfo(manifest).absoluteDir();
    if(manifest.isEmpty() || QDir::isAbsolutePath(path) || QDir::cleanPath(path)!=path ||
       path.startsWith("../") || path=="..")return {};
    QFile f(root.filePath(path));
    if(QFileInfo(f).canonicalFilePath()!=QDir(root.canonicalPath()).filePath(path)) return {};
    if(!f.open(QIODevice::ReadOnly) || f.size()>32*1024*1024) return {};
    return QJsonDocument::fromJson(f.readAll()).object();
}

// Only the first room owns story settings. Unsaved edits in that room
// take priority over the last saved version, including Undo and removal.
static Obj openingRoom(const QString &manifest) {
    auto header=document(manifest,QFileInfo(manifest).fileName());
    return document(manifest,header["openingScene"].toString())["adventure"].toObject();
}
bool illustrated(const QString &manifest,const Obj &active) {
    if(!projectInfo(manifest)["blankAdventure"].toBool())return true;
    const auto room=active["id"]==0?active:openingRoom(manifest);
    return room["story"].toObject()["classic"].toBool();
}

QString openingIssue(const QString &manifest,const QString &relative) {
    auto game=projectInfo(manifest);
    if(openingRoom(manifest).contains("story"))return "Remove the opening story before changing the starting room.";
    if(game["king"].toBool()) return "The opening spell uses the Throne Room.";
    if(game["adventure"].toBool()!=document(manifest,relative).contains("adventure"))
        return "Use Game Flow to start in a different game type.";
    return {};
}

bool usesFlow(const QString &manifest) {
    const auto doc=document(manifest,QFileInfo(manifest).fileName());
    return doc.contains("flow") || (!doc["game"].toObject()["king"].toBool() &&
                                    !doc["game"].toObject()["adventure"].toBool());
}

// Numeric slots survive sorting and removing other rooms. Only the two player
// adapters need to know about the extra stages reserved for the King's spell.
Array roomList(const QString &manifest,QString &issue) {
    Array result;
    if(manifest.isEmpty()) {issue="Open an adventure project.";return {};}
    auto header=document(manifest,QFileInfo(manifest).fileName());
    auto owner=header["assetProject"].toString();
    if(QUuid(owner).isNull()) {issue="Missing adventure project ID.";return {};}
    const bool classic=illustrated(manifest);
    QSet<int> used;
    for(const auto &path:projectScenes(manifest)) {
        const auto doc=document(manifest,path);
        auto room=doc["adventure"].toObject();
        if(doc["sceneVersion"]!=12 && !doc.contains("adventure") && !doc.isEmpty()) continue;
        int id=room["id"].toInt(-1);
        if(doc["version"]!=11 || doc["sceneVersion"]!=12 || doc["assetProject"]!=owner ||
           id<0 || id>=32 || used.contains(id)) {
            issue="Invalid adventure room, opening scene or duplicate room ID in "+path;
            return {};
        }
        used.insert(id);
        Obj info{{"id",id},{"path",path},{"name",room["name"]}};
        if(classic)info["illustrated"]=true;
        if(header["game"].toObject()["king"].toBool())info["king"]=true;
        if(room.contains("lettering"))info["lettering"]=room["lettering"];
        const auto items=inventoryOf(room),uses=inventoryUses(room);
        if(!items.isEmpty()) info["items"]=Array::fromStringList(items);
        if(!uses.isEmpty()) info["uses"]=Array::fromStringList(uses);
        result.append(info);
    }
    return result;
}

QString createRoom(const QString &manifest,const QString &name,const QString &source,Obj &result) {
    QString issue;
    auto rooms=roomList(manifest,issue);
    if(!issue.isEmpty()) return issue;
    QSet<int> used;
    for(auto raw:rooms) used.insert(raw.toObject()["id"].toInt());
    int id=0;
    while(used.contains(id)) ++id;
    if(id>=32) return "An adventure can contain up to 32 rooms.";
    result=emptyRoom(id,name);
    if(!source.isEmpty()) {
        auto copy=document(manifest,source)["adventure"].toObject();
        if(copy.isEmpty()) return "Choose an adventure room to duplicate.";
        for(auto key:{"cast","spots","look"}) result[key]=copy[key];
        if(copy.contains("props")) result["props"]=copy["props"];
        if(copy.contains("backdrop"))result["backdrop"]=copy["backdrop"];
        QJsonArray rewards;
        for(auto raw:copy.value("cinematics").toArray())
            if(!raw.toObject()["opening"].toBool())rewards.append(raw);
        if(!rewards.isEmpty())result["cinematics"]=rewards;
        for(auto key:{"clips","motion","walk"})if(copy.contains(key))result[key]=copy[key];
        result["background"]=copy["background"].toString(QString("assets/graphics/room%1.png").arg(copy["id"].toInt()));
    }
    return validateRoom(result);
}

static QSet<int> exits(const Obj &room) {
    QSet<int> ids;
    for(auto s:room["spots"].toArray())
        for(auto r:s.toObject()["rules"].toArray())
            for(auto code:r.toArray().at(2).toString().split(' ',Qt::SkipEmptyParts))
                if(code.startsWith('@')) ids.insert(code.mid(1).toInt());
    return ids;
}

// Game Flow names entry scenes. Local exits expand the playable set without
// creating another level or another Game Flow node for each door.
Obj overview(const QString &manifest,const Obj &active,QStringList path) {
    QString error;
    QHash<int,QString> paths;
    QHash<QString,Obj> rooms;
    for(auto raw:roomList(manifest,error)) {
        auto row=raw.toObject();
        auto file=row["path"].toString();
        paths.insert(row["id"].toInt(),file);
        rooms.insert(file,row["id"]==active["id"]?active:document(manifest,file)["adventure"].toObject());
    }
    int actions=0,objects=0,comments=0,goals=0;
    Obj goal;
    for(int i=0;i<path.size();++i) {
        auto room=rooms.value(path.at(i));
        for(auto id:exits(room)) if(paths.contains(id) && !path.contains(paths[id])) path.append(paths[id]);
        objects+=room["cast"].toArray().size()+room["props"].toArray().size();
        comments+=room["look"].toArray().size();
        auto spots=room["spots"].toArray();
        for(int s=0;s<spots.size();++s) {
            auto spot=spots.at(s).toObject();
            auto rules=spot["rules"].toArray();
            for(int r=0;r<rules.size();++r) {
                ++actions;
                if(!rules.at(r).toArray().at(2).toString().split(' ').contains("end"))continue;
                if(!goals++) goal={{"path",path.at(i)},{"mode",0},{"index",s},{"rule",r},{"name",spot["name"]},{"editor","nodes"}};
            }
        }
    }
    auto omitted=projectScenes(manifest);
    for(auto file:path) omitted.removeAll(file);
    return {{"unreachable",Array::fromStringList(omitted)},{"actions",actions},{"sprites",objects},
            {"comments",comments},{"goal",goal},{"completions",goals},{"connected",path.size()}};
}

QString checkExits(const Obj &room,const Array &rooms) {
    auto items=projectItems(room,rooms);
    if(room.contains("lettering"))for(auto raw:rooms) {
        auto other=raw.toObject();
        if(other["id"]!=room["id"] && other.contains("lettering"))
            return "Edit the shared dialogue font in "+other["name"].toString();
    }
    auto uses=inventoryUses(room);
    for(auto raw:rooms) {
        auto info=raw.toObject();
        if(info["id"]!=room["id"])
            for(auto item:info["uses"].toArray())uses.append(item.toString());
    }
    for(auto item:uses)
        if(!items.contains(item) && !flagNames().contains(item))
            return "Inventory item "+item+" needs a prop. Remove its rule references before renaming or deleting it.";
    auto links=exits(room);
    for(auto raw:rooms) links.remove(raw.toObject()["id"].toInt());
    if(!links.isEmpty()) return room["name"].toString()+" has an exit to a missing room. Choose a destination.";
    return {};
}

QString removeIssue(const QString &manifest,const QString &relative) {
    if(!projectScenes(manifest).contains(relative) || !document(manifest,relative).contains("adventure")) return {};
    QString issue;
    auto rooms=roomList(manifest,issue);
    if(!issue.isEmpty()) return issue;
    int id=-1;
    for(auto raw:rooms)
        if(raw.toObject()["path"]==relative) id=raw.toObject()["id"].toInt();
    if(id<0) return {};
    if(rooms.size()>1 && document(manifest,relative)["adventure"].toObject().contains("lettering"))
        return "Remove the shared dialogue font in Bitmap Font Designer before removing its room.";
    auto remaining=rooms;
    for(int i=0;i<remaining.size();++i)
        if(remaining.at(i).toObject()["id"]==id){remaining.removeAt(i);break;}
    auto itemIssue=checkExits({},remaining);
    if(!itemIssue.isEmpty())return itemIssue;
    if(!document(manifest,relative)["adventure"].toObject()["spriteLibrary"].toObject().isEmpty())
        return "Remove shared sprite sources from this room before removing the room.";
    if(document(manifest,relative)["adventure"].toObject().contains("story"))
        return "Remove the opening story before removing this room.";
    if(id<8 && projectInfo(manifest)["king"].toBool()) return "The King's cutscenes require the eight original rooms.";
    for(auto raw:rooms) {
        auto path=raw.toObject()["path"].toString();
        if(path!=relative && exits(document(manifest,path)["adventure"].toObject()).contains(id))
            return "Remove or redirect the exit in "+path+" first.";
    }
    return {};
}

QImage background(const QString &manifest,const Obj &room,QString &issue) {
    if(room.contains("backdrop")) {
        sprites::Sequence seq;
        seq.append(QImage(320,240,QImage::Format_ARGB32));
        issue=seq.restore(room["backdrop"].toObject());
        return issue.isEmpty()?seq.frames.first():QImage{};
    }
    auto relative=room["background"].toString(QString("assets/graphics/room%1.png").arg(room["id"].toInt()));
    if(relative.isEmpty()) {
        QImage blank(320,240,QImage::Format_RGB32);
        if(manifest.isEmpty() || projectInfo(manifest)["blankAdventure"].toBool()) {
            blank.fill(Qt::black);
            return blank;
        }
        blank.fill(QColor("#303e58"));
        for(int y=188;y<240;++y) for(int x=0;x<320;++x)
            blank.setPixel(x,y,qRgb(34,42,62));
        return blank;
    }
    const auto root=QFileInfo(manifest).absoluteDir();
    QFileInfo f(root.filePath(relative));
    if(!relative.startsWith("assets/graphics/") || !relative.endsWith(".png",Qt::CaseInsensitive) ||
       f.fileName().isEmpty() || relative!="assets/graphics/"+f.fileName() || f.isSymLink() || !f.isFile() ||
       f.size()>1024*1024 || f.canonicalFilePath()!=QDir(root.canonicalPath()).filePath(relative)) {
        issue="Missing or invalid room background "+relative;
        return {};
    }
    QImageReader reader(f.filePath(),"png");
    QImage image;
    if(reader.size()==QSize(320,240)) image=reader.read();
    if(image.size()!=QSize(320,240)) issue="Choose a 320 × 240 PNG for the room background.";
    return image;
}

QImage propImage(const QString &manifest,const QString &relative,QString &issue) {
    // Drawn sprites have a transparent base. Only their room-local clip stores pixels.
    if(relative.startsWith("sprite:")) {
        static const QRegularExpression sprite("^sprite:([0-9]{1,3})x([0-9]{1,3})/([^/\\\\]{1,36})$");
        const auto match=sprite.match(relative);
        int w=match.captured(1).toInt(),h=match.captured(2).toInt();
        if(w<1 || w>128 || h<1 || h>128){issue="Invalid embedded sprite.";return {};}
        QImage blank(w,h,QImage::Format_ARGB32);
        blank.fill(Qt::transparent);
        return blank;
    }
    auto root=QFileInfo(manifest).absoluteDir();
    QFileInfo file(root.filePath(relative));
    if(relative!="assets/graphics/"+file.fileName() || !relative.endsWith(".png",Qt::CaseInsensitive) ||
       !file.isFile() || file.isSymLink() || file.size()>1024*1024 ||
       file.canonicalFilePath()!=QDir(root.canonicalPath()).filePath(relative)) {
        issue="Missing or invalid sprite "+relative;
        return {};
    }
    QImageReader reader(file.filePath(),"png");
    const auto size=reader.size();
    if(size.isValid() && size.width()<=320 && size.height()<=240) {
        auto sprite=reader.read();
        if(!sprite.isNull()) return sprite;
    }
    issue="Choose a PNG sprite up to 320 × 240 pixels.";
    return {};
}

// Imports never overwrite a shared image. Undo changes the reference and the
// source remains available to other rooms and to Project Assets.
QString importBackground(const QString &manifest,const QString &path,Obj &room,bool preview,bool sprite) {
    if(!QFileInfo(path).isFile() || QFileInfo(path).size()>16*1024*1024) return "Choose a PNG up to 16 MiB.";
    QImageReader reader(path,"png");
    auto size=reader.size();
    if(!size.isValid() || size.width()>4096 || size.height()>4096) return "Choose a PNG up to 4096 × 4096.";
    auto image=reader.read();
    if(image.isNull()) return "Cannot read this PNG.";
    QBuffer bytes;
    bytes.open(QIODevice::WriteOnly);
    if(sprite && (size.width()>320 || size.height()>240)) return "Choose a sprite up to 320 × 240 pixels.";
    if(!sprite) image=image.scaled(320,240,Qt::IgnoreAspectRatio,Qt::FastTransformation);
    if(!image.save(&bytes,"PNG"))
        return "Cannot prepare the room background.";
    auto hash=QCryptographicHash::hash(bytes.data(),QCryptographicHash::Sha256).toHex().left(16);
    auto stem=QFileInfo(path).completeBaseName().left(48).replace(QRegularExpression("[^a-zA-Z0-9 _-]"),"_");
    QString relative="assets/graphics/"+stem+"-"+hash+".png";
    const auto root=QFileInfo(manifest).absoluteDir();
    QFile output(root.filePath(relative));
    if(!manifest.isEmpty() && !QFileInfo(root.filePath("assets")).isSymLink() &&
       !root.exists("assets/graphics") && !preview) root.mkpath("assets/graphics");
    if(manifest.isEmpty() || (root.exists("assets/graphics") && QFileInfo(output).absoluteDir().canonicalPath()!=QDir(root.canonicalPath()).filePath("assets/graphics"))
       || QFileInfo(output).isSymLink()) return "Keep the graphics folder inside the project.";
    if(output.exists()) {
        if(!output.open(QIODevice::ReadOnly) || output.read(bytes.size()+1)!=bytes.data()) return "Conflicting background file.";
    } else if(!preview) {
        if(!output.open(QIODevice::NewOnly|QIODevice::WriteOnly)) return output.errorString();
        if(output.write(bytes.data())!=bytes.size() || !output.flush()) {
            output.remove();
            return "Cannot write background.";
        }
    }
    if(!sprite)room.remove("backdrop");
    room[sprite?"source":"background"]=relative;
    return {};
}
} // namespace king
