#include "king.hpp"
#include "adventure_debug.hpp"
#include "king_workspace.hpp"
#include <QApplication>
#include <QBuffer>
#include <QCheckBox>
#include <QComboBox>
#include <QStackedWidget>
#include <QToolButton>
#include <QScrollBar>
#include <QPointer>
#include "adventure_cinema.hpp"
#include "pickup_sound.hpp"
#include "adventure_motion.hpp"
#include "adventure_dialogue.hpp"
#include "item_shortcuts.hpp"
#include "studio_icons.hpp"
#include "adventure_items.hpp"
#include "sprite_studio.hpp"
#include "studio_tools.hpp"
#include "king_panel.hpp"
#include "board.hpp"
#include "game_package.hpp"
#include "mcp.hpp"
#include <QUuid>
#include <QDialog>
#include <QImageReader>
#include <QScopedValueRollback>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QJsonArray>
#include <QJsonDocument>
#include <QKeyEvent>
#include <QLabel>
#include <QListWidget>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QProcess>
#include <QPushButton>
#include <QRegularExpression>
#include <QFile>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTimer>
#include <QVBoxLayout>

namespace king {
namespace {
using Obj=QJsonObject;
using Array=QJsonArray;
using studio_mcp::error;

QByteArray bytes(const QString &path) {
    QFile f(path);
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
}
QByteArray compact(const Array &a) { return QJsonDocument(a).toJson(QJsonDocument::Compact); }
using namespace animation;

// Dialogue edits are data only. Reconstruct the script from the built-in rules
// and numbered overrides, never from executable content in a project.
struct Script {
    Obj original;
    Obj patch;
    QList<Obj> history;

    Obj materialize(Array *lines=nullptr) const {
        const auto &edits=patch;
        int n=0;
        auto speech=[&](QString location,QString value) {
            if(value.isEmpty()) return value;
            const auto key=QString::number(++n);
            if(edits.contains(key)) value=edits[key].toString();
            if(lines) lines->append(Obj{{"id",n},{"location",location},{"text",QString(value).replace('|','\n')}});
            return value;
        };
        auto story=original;
        story["intro"]=speech("Opening",story["intro"].toString());
        auto rooms=story["rooms"].toArray();
        for(int i=0;i<rooms.size();++i) {
            auto room=rooms[i].toObject();
            auto spots=room["spots"].toArray();
            for(int j=0;j<spots.size();++j) {
                auto spot=spots[j].toObject();
                auto rules=spot["rules"].toArray();
                for(int k=0;k<rules.size();++k) {
                    auto r=rules[k].toArray();
                    auto verb=r[0].toString().replace("*","Use ").replace('_',' ');
                    r[3]=speech(room["name"].toString()+" / "+spot["name"].toString()+" / "+verb,r[3].toString());
                    rules[k]=r;
                }
                spot["rules"]=rules;
                spots[j]=spot;
            }
            room["spots"]=spots;
            rooms[i]=room;
        }
        auto endings=story["endings"].toArray();
        for(int i=0;i<endings.size();++i)
            endings[i]=speech(QString("Ending %1").arg(i+1),endings[i].toString());
        story["endings"]=endings;
        // Append observations after the original 114 entries. An existing
        // numbered dialogue patch must still reach the same cue or ending.
        for(int i=0;i<rooms.size();++i) {
            auto room=rooms[i].toObject();
            auto sights=room["look"].toArray();
            for(int j=0;j<sights.size();++j) {
                auto row=sights[j].toArray();
                for(int k=3;k<row.size();++k) {
                    const auto verb=k==3 ? " / Look / " : " / Look again / ";
                    row[k]=speech(room["name"].toString()+verb+row[2].toString(),row[k].toString());
                }
                sights[j]=row;
            }
            room["look"]=sights;
            rooms[i]=room;
        }
        story["rooms"]=rooms;
        return story;
    }
    void commit(const Obj &next) {
        if(patch==next) return;
        if(history.size()>=100) history.removeFirst();
        history.append(patch);
        patch=next;
    }
};
const QDir example(":/examples/King");
const Obj &sources() {
    // All eight slots and sprite dimensions belong to the King player format.
    // Read paths only from Studio's embedded manifest, never from a loose project.
    static const auto files=QJsonDocument::fromJson(bytes(example.filePath("King.picoproject")))
                                .object()["adventure"].toObject();
    return files;
}
QStringList sceneFiles() {
    return sources()["rooms"].toVariant().toStringList();
}
const Array &templates() {
    static const auto rooms=[]{
        Array rows;
        for(const auto &file:sceneFiles())
            rows.append(QJsonDocument::fromJson(bytes(example.filePath(file))).object()["adventure"]);
        return rows;
    }();
    return rooms;
}
Obj assemble(Array rooms) {
    Obj story;
    for(int i=0;i<rooms.size();++i) {
        auto room=rooms[i].toObject();
        room.remove("id");
        if(!i) for(auto key:{"intro","endings","hints"}) story[key]=room.take(key);
        rooms[i]=room;
    }
    story["rooms"]=rooms;
    return story;
}
struct Project {
    Script script;
    Graphics art;
    int start=-1;
    QString slot;
    Array files;
    QString load(const QString &manifest,const Obj &active);
};
thread_local Project *current=nullptr;
Script &session() {
    static Script bundled{assemble(templates()),{},{}};
    return current ? current->script : bundled;
}

QString validate(const QString &text,int id,int count) {
    if(id<1 || id>count) return "Choose a dialogue entry.";
    const auto pages=text.split('|');
    if(pages.size()>24 || (id==1 && pages.size()!=18)) return "Keep the opening's 18 cues and use up to 24 pages elsewhere.";
    for(auto page:pages) {
        if(page.trimmed().isEmpty() || page.size()>108 || page.contains(QRegularExpression("[^ -~]")))
            return "Use 1 to 108 printable ASCII characters per page.";
    }
    return {};
}

// Static room slots are also the offsets used by the SD reader and cutscenes.
// Collect the engine's flag and inventory vocabulary from the bundled example.
QStringList tokens(const QString &s) { return s.split(' ',Qt::SkipEmptyParts); }
QString bare(QString s) {
    if(s.startsWith('!') || s.startsWith('-')) s.remove(0,1);
    return s;
}
const QSet<QString> &vocabulary() {
    static const auto words=[]{
        QSet<QString> result;
        for(auto r:templates()) {
            auto add=[&](QJsonValue v) {
                for(auto t:tokens(v.toString())) result.insert(bare(t));
            };
            for(auto h:r.toObject()["hints"].toArray()) add(h.toArray()[0]);
            for(auto p:r.toObject()["spots"].toArray())
                for(auto a:p.toObject()["rules"].toArray()) {
                    add(a.toArray()[1]);
                    add(a.toArray()[2]);
                }
        }
        return result;
    }();
    return words;
}
bool validTokens(QJsonValue v,bool effects=false) {
    if(!v.isString() || v.toString().size()>(effects?512:128)) return false;
    bool destination=false;
    for(auto word:tokens(v.toString())) {
        if(effects && word.startsWith('~'))continue;
        if(effects && (word.startsWith('@') || word=="end")) {
            if(destination) return false;
            destination=true;
            if(word=="end") continue;
        }
        if(word.startsWith(effects ? '-' : '!')) word.remove(0,1);
        else if(effects && word.startsWith('@') && word.mid(1)==QString::number(word.mid(1).toInt()) && word.mid(1).toInt()>=0 && word.mid(1).toInt()<32) continue;
        if(word.startsWith("flag_") && word.contains(QRegularExpression("^flag_[A-Za-z0-9_]{1,28}$"))) continue;
        if(itemToken(word))continue;
        if(word=="end" || word.startsWith('@') || !vocabulary().contains(word)) return false;
    }
    return true;
}
bool label(QJsonValue v,int limit=36) {
    auto s=v.toString();
    return !s.trimmed().isEmpty() && s.size()<=limit && !s.contains(QRegularExpression("[^ -~]|\\|"));
}
bool inside(QJsonValue v,int low,int high) {
    return v.toInt(-1)>=low && v.toInt(-1)<=high;
}
} // namespace

QStringList flagNames() {
    auto words=vocabulary().values();
    words.sort();
    return words;
}

// Public, fixed-size source format for the court cast, walk cycles, action
// poses, inventory and reward cards. A kit never supplies rooms or rules.
static const QMap<QString,QSize> &courtKit() {
    static const auto kit=[] {
        QMap<QString,QSize> sizes;
        auto put=[&](QString type,int i,QSize size){sizes[type+QString::number(i)+".png"]=size;};
        const int cast[]={39,41,38,41,38,36,70,60,60,45,53,88,29,39,56,63};
        const int walk[]={64,61,62,60,59,58,60,56,30,28,31,27,50,45,53,47};
        for(int i=0;i<16;++i) {
            put("cast",i,{cast[i],i<6?56:i==11?86:i==12 || i==13?38:70});
            put("walk",i,{walk[i],i<8?69:36});
        }
        for(int i=0;i<8;++i)put("action",i,{44,56});
        for(int i=0;i<24;++i)put("item",i,{32,32});
        for(int i=0;i<12;++i)put("reward",i,{208,152});
        return sizes;
    }();
    return kit;
}

static QString importCourt(const QString &manifest,const QString &path,bool preview) {
    QDir from(path),root=QFileInfo(manifest).absoluteDir();
    if(path.isEmpty() || !from.exists() || QFileInfo(path).isSymLink())return "Choose the Classic court PNG folder.";
    for(auto folder:{"assets","assets/graphics"})
        if(QFileInfo(root.filePath(folder)).isSymLink())return "Keep artwork inside the project.";
    QDir dest(root.filePath("assets/graphics"));
    QMap<QString,QByteArray> pending;
    for(auto it=courtKit().begin();it!=courtKit().end();++it) {
        const auto file=it.key();
        QFileInfo src(from.filePath(file)),out(dest.filePath(file));
        if(!src.isFile() || src.isSymLink() || src.size()>1024*1024 || out.isSymLink())
            return "Missing or invalid kit image "+file;
        QFile input(src.filePath());
        if(!input.open(QIODevice::ReadOnly))return input.errorString();
        auto data=input.read(1024*1024+1);
        QBuffer buffer(&data);
        buffer.open(QIODevice::ReadOnly);
        QImageReader png(&buffer,"png");
        if(data.size()>1024*1024 || png.size()!=it.value() || png.read().isNull())
            return QString("Use a %1 x %2 PNG for %3.").arg(it->width()).arg(it->height()).arg(file);
        if(!out.exists())pending[file]=data;
        else if(!out.isFile() || out.size()!=data.size() || bytes(out.filePath())!=data)
            return "Import would overwrite "+file+". Keep the existing artwork or choose another project.";
    }
    if(preview || pending.isEmpty())return {};
    if(!root.mkpath("assets/graphics"))return "Cannot create the artwork folder.";
    QStringList created;
    for(auto it=pending.begin();it!=pending.end();++it) {
        QFile f(dest.filePath(it.key()));
        if(f.open(QIODevice::WriteOnly|QIODevice::NewOnly)) {
            created<<f.fileName();
            if(f.write(it.value())==it->size() && f.flush())continue;
            f.close();
        }
        for(const auto &file:created)QFile::remove(file);
        return "Cannot import "+it.key();
    }
    return {};
}

QString storyCommand(const QString &manifest,Obj &draft,const Obj &args,const QString &path,Obj &result) {
    if(draft.value("id")!=0)return "Open the first adventure room to edit its story.";
    const bool original=projectInfo(manifest)["king"].toBool();
    const auto op=args["operation"].toString();
    if(op!="story") {
        if(original)return "Edit the original opening, endings and hints individually.";
        if(op=="removeStory") {
            if(!draft.contains("story"))return "This room has no story.";
            for(auto key:{"intro","endings","hints","story"})draft.remove(key);
        } else if(op=="editStory") {
            auto config=args["story"].toObject();
            for(auto key:{"intro","endings","hints"}) {
                if(!config.contains(key))return "Supply the opening, three endings and hints.";
                draft[key]=config.take(key);
            }
            draft["story"]=config;
        } else return "Choose story, editStory or removeStory.";
        auto issue=validateRoom(draft);
        if(!issue.isEmpty())return issue;
        auto header=QJsonDocument::fromJson(bytes(manifest)).object();
        auto rooms=roomList(manifest,issue);
        if(!issue.isEmpty())return issue;
        for(auto value:rooms) {
            const auto target=value.toObject();
            if(target["id"]==0 && target["path"]!=header["openingScene"])
                return "Set the first room as opening scene before adding a story.";
        }
        if(!path.isEmpty()) {
            if(!hasSpell(draft))return "Select Classic court to import its artwork.";
            issue=importCourt(manifest,path,args["preview"].toBool());
            if(!issue.isEmpty())return issue;
        } else if(hasSpell(draft)) {
            for(const auto &file:courtKit().keys())
                if(readGraphic(manifest,file,issue).isNull())return issue+". Choose the Classic court kit folder.";
        }
    }
    auto config=draft.value("story").toObject();
    if(original)config={{"classic",true},{"first","human"},{"second","bones"},{"bonusIf","trial"},
        {"bonus","Pip: The wizard now answers complaints. The echo down there is wonderful."},
        {"credits","The End: A Slightly Dead King. No monarchs were permanently inconvenienced."}};
    if(draft.contains("intro"))for(auto key:{"intro","endings","hints"})config[key]=draft.value(key);
    result["story"]=config;
    Obj kit;
    for(auto it=courtKit().begin();it!=courtKit().end();++it)
        kit[it.key()]=Array{it->width(),it->height()};
    result["artwork"]=kit;
    return {};
}


QImage readGraphic(const QString &manifest,const QString &file,QString &issue) {
    auto root=QFileInfo(manifest).absoluteDir();
    auto relative="assets/graphics/"+file;
    QFileInfo f(root.filePath(relative));
    if(manifest.isEmpty() || !f.isFile() || f.isSymLink() || f.size()>1024*1024 ||
       f.canonicalFilePath()!=QDir(root.canonicalPath()).filePath(relative)) {
        issue="Missing or invalid artwork "+file;
        return {};
    }
    QImageReader reader(f.filePath(),"png");
    auto size=courtKit().value(file);
    if(!size.isValid() || reader.size()!=size) {
        issue=QString("%1 needs to be %2 by %3 pixels.").arg(file).arg(size.width()).arg(size.height());
        return {};
    }
    auto sprite=reader.read();
    if(sprite.isNull()) issue="Cannot read "+file;
    return sprite;
}

QString validateRoom(const Obj &room) {
    int id=room["id"].toInt(-1);
    if(id<0 || id>=32 || !label(room["name"])) return "Use a room name of up to 36 printable letters.";
    if(room.contains("lettering")) {
        auto error=validateFont(room["lettering"].toObject());
        if(!error.isEmpty())return error;
    }
    if(room.contains("story")) {
        const auto config=room["story"].toObject();
        if(id || !room.contains("intro") || !config["classic"].isBool() || room["hints"].toArray().size()>64)
            return "Keep one opening story with up to 64 hints in the first room.";
        for(auto key:config.keys())if(!QStringList{"first","second","bonusIf","bonus","credits","classic","faces"}.contains(key))
            return "Unknown story option "+key;
        if(config.contains("faces")) {
            auto faces=config["faces"].toArray();
            if(!config["classic"].toBool() || faces.size()!=18)return "Choose expressions for all 18 Classic court pages.";
            for(auto raw:faces) {
                auto row=raw.toArray();
                if(row.size()!=3)return "Choose expressions for Pip, the king and Fumbleworth.";
                for(auto value:row)if(!QStringList{"auto","neutral","shock","angry","worried","happy"}.contains(value.toString()))
                    return "Choose a known opening expression.";
            }
        }
        for(auto key:{"first","second","bonusIf"})if(config.contains(key) && !validTokens(config[key]))
            return "Use flags or items for ending conditions.";
        for(auto key:{"credits","bonus"})if(config.contains(key) &&
           (!config[key].isString() || (!config[key].toString().isEmpty() && !label(config[key],108))))
            return "Use one printable page for the bonus or credits.";
    }
    if(room.contains("background") && !room["background"].isString()) return "Invalid background.";
    for(auto key:{"cast","spots","look"})
        if(!room[key].isArray() || room[key].toArray().size()>64) return "Invalid or oversized room list.";
    if(room.contains("intro") && (id!=0 || room["endings"].toArray().size()!=3 || !room["hints"].isArray()))
        return "Keep the opening, hints and three endings in the first room.";
    if(room.contains("props") && (!room["props"].isArray() || room["props"].toArray().size()>64))
        return "Use up to 64 prop sprites in a room.";
    for(auto raw:room["props"].toArray()) {
        auto row=raw.toArray();
        if((row.size()!=3 && row.size()!=4) || !row[0].isString() || !inside(row[1],0,319) || !inside(row[2],0,239))
            return "Check the prop sprite and position.";
        if(row.size()==4) {
            auto pickup=row.at(3).toObject();
            if(pickup.isEmpty())return "Choose prop settings.";
            for(auto key:pickup.keys()) {
                auto value=pickup[key];
                if(key=="front" && value.isBool())continue;
                if(key=="scroll" && inside(value,-100,100))continue;
                if(key=="drift" && inside(value,-8,8))continue;
                if(key=="clip" && label(value))continue;
                if(key!="item" && key!="hide")return "Check the prop layer, clip and movement settings.";
            }
            if(!pickup.contains("item") && !pickup.contains("hide"))continue;
            if(!itemToken(pickup.value("item").toString()) || !pickup.value("hide").isBool())
                return "Use an inventory name starting with a capital letter, up to 28 letters, digits or underscores, and a hide setting.";
        }
    }
    if(room.contains("walk")) {
        auto w=room["walk"].toArray();
        if(w.size()!=4 || !inside(w[0],56,233) || !inside(w[1],w[0].toInt()+1,234) ||
           !inside(w[2],22,298) || !inside(w[3],w[0].toInt(),w[1].toInt())) return "Keep the player inside the walk area.";
    }
    if(room.contains("poseMarks"))return "Pose markers are generated from sprite frames.";
    if(room.contains("loops"))return "Prop loops are generated by the player.";
    QSet<QString> owners;
    QSet<int> characters;
    auto cast=room["cast"].toArray();
    for(int i=0;i<cast.size();++i) {
        auto row=cast[i].toArray();
        if(row.size()==4 && (!label(row.at(3),24) || row.at(3).toString().contains(':') || row.at(3)=="Player"))
            return "Use a speaker name of 1 to 24 printable letters without a colon. Player is reserved.";
        if((row.size()!=3 && row.size()!=4) || !inside(row[0],6,15) || characters.contains(row[0].toInt()) ||
           !inside(row[1],16,304) || !inside(row[2],96,234)) return "Use each character once and keep its feet in the room.";
        characters.insert(row[0].toInt());
    }
    const auto spots=room["spots"].toArray();
    QSet<int> positions;
    for(int i=0;i<spots.size();++i) {
        auto spot=spots[i].toObject();
        auto rules=spot["rules"].toArray();
        if(spot.contains("owner")) {
            auto owner=spot["owner"].toString();
            auto kind=owner.section(':',0,0);
            int i=owner.section(':',1).toInt();
            auto row=room[kind].toArray().at(i).toArray();
            if((kind!="cast" && kind!="props") || owner!=kind+":"+QString::number(i) || row.isEmpty() ||
               owners.contains(owner) || spot["x"]!=qBound(12,row.at(1).toInt(),308)) return "Choose a unique, aligned sprite for this interaction.";
            owners.insert(owner);
        }
        if(spot.size()!=3+int(spot.contains("owner")) || !label(spot["name"]) || !inside(spot["x"],12,308) || positions.contains(spot["x"].toInt()) ||
           rules.isEmpty() || rules.size()>32)
            return "Each interaction needs a name, a unique X position and 1 to 32 actions.";
        positions.insert(spot["x"].toInt());
        for(auto a:rules) {
            auto row=a.toArray();
            if((row.size()!=4 && row.size()!=5) || !label(row[0],48) || !row[3].isString()) return "Check the action name and dialogue.";
            auto verb=row[0].toString();
            if(verb.startsWith('*') && (verb.size()<2 || !verb[1].isUpper() || (!itemToken(verb.mid(1)) && !vocabulary().contains(verb.mid(1)))))
                return "Unknown inventory item.";
            if(!validTokens(row[1]) || !validTokens(row[2],true))
                return "Choose valid items or flags and at most one room exit or level completion.";
            if(!row[3].toString().isEmpty()) {
                auto issue=validate(row[3].toString(),2,2);
                if(!issue.isEmpty()) return issue;
            }
        }
    }
    for(auto l:room["look"].toArray()) {
        auto row=l.toArray();
        if((row.size()!=4 && row.size()!=5) || !inside(row[0],14,298) || !inside(row[1],14,218) || !label(row[2]))
            return "Check the scenery label and lens position.";
        for(int i=3;i<row.size();++i) {
            auto issue=validate(row[i].toString(),2,2);
            if(!issue.isEmpty()) return issue;
        }
    }
    auto cutIssue=cinema::validate(room);
    if(!cutIssue.isEmpty())return cutIssue;
    auto dialogueIssue=dialogue::validate(room);
    if(!dialogueIssue.isEmpty())return dialogueIssue;
    auto motionIssue=validateMotion(room);
    if(!motionIssue.isEmpty())return motionIssue;
    if(room.contains("intro")) {
        auto issue=validate(room["intro"].toString(),hasSpell(room)?1:2,2);
        if(!issue.isEmpty()) return issue;
        for(auto e:room["endings"].toArray()) {
            issue=validate(e.toString(),2,2);
            if(!issue.isEmpty()) return issue;
        }
        for(auto h:room["hints"].toArray()) {
            auto row=h.toArray();
            if(row.size()!=3 || !validTokens(row[0]) || !label(row[1],102) || !label(row[2],102))
                return "Check the hint condition and its two lines.";
        }
    }
    return {};
}

namespace {
QString Project::load(const QString &manifest,const Obj &active) {
    QString issue;
    auto list=roomList(manifest,issue);
    if(!issue.isEmpty()) return issue;
    auto header=QJsonDocument::fromJson(bytes(manifest)).object();
    const auto game=header["game"].toObject();
    const bool royal=game["king"].toBool();
    art.blank=!illustrated(manifest,active);
    Obj config;
    if(list.isEmpty()) return "Add an adventure room first.";
    auto root=QFileInfo(manifest).absoluteDir();
    slot="adventure-"+QUuid(header["assetProject"].toString()).toString(QUuid::WithoutBraces)+".sav";
    if(royal) slot.replace("adventure-","king-");
    for(auto folder:{"assets","assets/graphics","scenes"})
        if(QFileInfo(root.filePath(folder)).isSymLink()) return "Keep artwork and scenes inside the project.";
    Array rooms,ids;
    Obj lettering;
    Array items;
    int opening=-1;
    for(auto raw:list) {
        auto entry=raw.toObject();
        int id=entry["id"].toInt();
        const auto file=entry["path"].toString();
        if(file==header["openingScene"]) opening=id;
        files.append(file);
        ids.append(id);
        auto r=active["id"]==id ? active :
            QJsonDocument::fromJson(bytes(root.filePath(file))).object()["adventure"].toObject();
        if(r["id"]!=id || ((royal && !id) || r.contains("story"))!=r.contains("intro") ||
           (r.contains("story") && (royal || file!=header["openingScene"])))
            return "Keep the story in the starting room (room 0). Check "+file;
        issue=validateRoom(r);
        if(r.contains("story"))config=r.take("story").toObject();
        if(issue.isEmpty()) issue=checkExits(r,list);
        if(!issue.isEmpty()) return file+" — "+issue;
        auto image=background(manifest,r,issue);
        if(r.contains("lettering")) {
            if(!lettering.isEmpty())return "Keep one dialogue font per project.";
            lettering=r.take("lettering").toObject();
        }
        bool hasBackdrop=!art.blank || r.contains("backdrop") || !r["background"].toString().isEmpty();
        if(!issue.isEmpty()) return issue;
        r.remove("backdrop");
        issue=sprites::resolveLinks(manifest,r,active);
        if(!issue.isEmpty())return file+" — "+issue;
        r.remove("spriteLibrary");
        issue=loadClips(manifest,r,art);
        if(!issue.isEmpty())return file+" — "+issue;
        auto originalClips=r.take("clips").toObject();
        Array poseMarks;
        for(auto key:originalClips.keys()) {
            if(key.startsWith("props:"))continue;
            auto marks=originalClips[key].toObject()["artwork"].toObject()["marks"].toArray();
            auto frames=art.clips.value(id).value(key);
            if(marks.isEmpty() || frames.isEmpty())continue;
            auto actor=key=="player"?Array{0}:r["cast"].toArray().at(key.section(':',1).toInt()).toArray();
            auto size=frames.first().size();
            poseMarks.append(Array{actor.at(0),actor.at(1).toInt(),actor.at(2).toInt(),size.width(),size.height(),marks});
        }
        if(!poseMarks.isEmpty())r["poseMarks"]=poseMarks;
        r.remove("nodeLayout");
        Array spots;
        for(auto raw:r["spots"].toArray()) {
            auto spot=raw.toObject();
            auto owner=spot.take("owner").toString();
            if(owner.startsWith("cast:") && art.blank)
                spot["actor"]=r.value("cast").toArray().at(owner.mid(5).toInt()).toArray().at(0);
            if(owner.startsWith("props:")) {
                auto pickup=r.value("props").toArray().at(owner.mid(6).toInt()).toArray().at(3).toObject();
                if(pickup["hide"].toBool())spot["hide"]=pickup.value("item");
            }
            spots.append(spot);
        }
        r["spots"]=spots;
        // Bake static props once. The PicoCalc still streams one background per room.
        if(r.contains("props")) {
            image=image.convertToFormat(QImage::Format_RGB32);
            QPainter canvas(&image);
            int index=0;
            Array loops;
            for(auto raw:r.take("props").toArray()) {
                auto p=raw.toArray();
                auto key="props:"+QString::number(index++);
                auto frames=art.clips.value(id).value(key);
                auto pickup=p.at(3).toObject();
                auto token=pickup.value("item").toString();
                if(!token.isEmpty()) {
                    if(!art.blank)return "Custom inventory requires a blank-origin adventure.";
                    if(frames.isEmpty())frames.append(propImage(manifest,p[0].toString(),issue));
                    if(!issue.isEmpty())return issue;
                    if(!items.contains(token)) {
                        auto icon=animation::canvas(32,32);
                        auto scaled=frames.first().scaled(32,32,Qt::KeepAspectRatio,Qt::FastTransformation);
                        QPainter(&icon).drawImage((32-scaled.width())/2,(32-scaled.height())/2,scaled);
                        art.images.insert(QString("item%1.png").arg(items.size()),icon);
                        items.append(token);
                    }
                }
                auto clip=originalClips[key].toObject();
                auto marks=clip["artwork"].toObject()["marks"].toArray();
                Obj layer;
                for(auto k:{"front","scroll","drift"})if(pickup.contains(k))layer[k]=pickup[k];
                if(frames.size()>1 || pickup["hide"].toBool() || !marks.isEmpty() || !layer.isEmpty()) {
                    if(frames.isEmpty())frames.append(propImage(manifest,p[0].toString(),issue));
                    if(!issue.isEmpty())return issue;
                    auto holds=clip["holds"].toArray();
                    const auto name=pickup["clip"].toString();
                    if(!name.isEmpty()) {
                        for(int i=frames.size()-1;i>=0;--i)if(marks.at(i).toObject()["clip"]!=name) {
                            frames.removeAt(i);
                            marks.removeAt(i);
                            if(!holds.isEmpty())holds.removeAt(i);
                        }
                        if(frames.isEmpty())return "Choose a clip on "+key;
                    }
                    const auto size=frames.first().size();
                    QPoint at(p[1].toInt()-size.width()/2,p[2].toInt()-size.height());
                    art.loops[id].append(Track{16+int(loops.size()),at,frames});
                    Array loop{frames.size(),holds.isEmpty()?QJsonValue(clip["ticks"].toInt(1)):QJsonValue(holds)};
                    if(!marks.isEmpty())layer["marks"]=marks;
                    if(pickup["hide"].toBool() || !layer.isEmpty())loop.append(pickup["hide"].toBool()?token:QString(""));
                    if(!layer.isEmpty()) {
                        layer["size"]=Array{size.width(),size.height()};
                        layer["at"]=Array{p.at(1),p.at(2)};
                        loop.append(layer);
                    }
                    loops.append(loop);
                    continue;
                }
                auto sprite=frames.isEmpty()?propImage(manifest,p[0].toString(),issue):frames.first();
                if(!issue.isEmpty())return issue;
                hasBackdrop=true;
                canvas.drawImage(p[1].toInt()-sprite.width()/2,p[2].toInt()-sprite.height(),sprite);
            }
            if(!loops.isEmpty()) r["loops"]=loops;
        }
        if(hasBackdrop)art.images.insert(QString("room%1.png").arg(id),image);
        if(r.contains("background") && (art.blank || royal || r["background"].toString().isEmpty())) r["plain"]=true;
        r.remove("background");
        while(rooms.size()<=id) rooms.append(Obj{});
        rooms[id]=r;
    }
    if(royal && !ids.contains(0)) return "Restore the first adventure room.";
    if(royal) for(int i=0;i<8;++i)
        if(!ids.contains(i)) return "Restore the King's eight original scenes.";
    script.original=assemble(rooms);
    if(!royal && config.isEmpty()) {
        script.original["intro"]="";
        script.original["endings"]=Array{"","",""};
        script.original["hints"]=Array{};
    }
    QString title=game["title"].toString("Adventure");
    title.replace(QRegularExpression("[^ -~]"),"?");
    script.original["info"]=Obj{{"ids",ids},{"start",opening>=0?opening:ids.first().toInt()},
                                {"title",title.left(36)},{"king",royal},{"blank",art.blank},{"items",items}};
    if(!config.isEmpty()) {
        auto info=script.original["info"].toObject();
        info["story"]=config;
        script.original["info"]=info;
    }
    if(!lettering.isEmpty()) {
        auto info=script.original["info"].toObject();
        info["lettering"]=lettering;
        script.original["info"]=info;
    }
    if(art.blank)return {};
    for(const auto &file:courtKit().keys()) {
        auto sprite=(!royal && config.isEmpty() && !game["adventure"].toBool()) ? QImage(example.filePath("assets/graphics/"+file))
                                                             : readGraphic(manifest,file,issue);
        if(!issue.isEmpty()) return issue;
        art.images.insert(file,sprite);
    }
    return {};
}
} // namespace

Obj projectCommand(const QString &manifest,const Obj &room,const Obj &args,const QString &path) {
    Project data;
    auto issue=data.load(manifest,room);
    if(!issue.isEmpty()) return error(issue);
    QScopedValueRollback<Project*> projectScope(current,&data);
    QScopedValueRollback<Graphics*> artScope(graphics,&data.art);
    auto op=args["operation"].toString();
    if(op=="check") {
        return {{"rooms",data.files.size()},{"images",data.art.images.size()},{"includedRooms",data.files}};
    }
    if(op!="inspect" && op!="play" && op!="build")
        return error("Edit the project's room with editRoom, studio.undo and scene.save.");
    if(args["fromRoom"].toBool()) data.start=room["id"].toInt();
    auto result=command(args,path);
    if(op=="inspect") {
        result["room"]=room;
        auto words=data.art.blank
            ? projectItems(room,roomList(manifest,issue)) : vocabulary().values();
        words.sort();
        result["vocabulary"]=Array::fromStringList(words);
    }
    return result;
}

void playProject(QWidget *parent,const QString &manifest,const Obj &room,bool fromRoom) {
    Project data;
    auto issue=data.load(manifest,room);
    if(!issue.isEmpty()) { QMessageBox::warning(parent,"Play adventure",issue); return; }
    QScopedValueRollback<Project*> projectScope(current,&data);
    QScopedValueRollback<Graphics*> artScope(graphics,&data.art);
    if(fromRoom) data.start=room["id"].toInt();
    open(parent);
    // Return keyboard shortcuts to the editor after closing the play window.
    if(parent)parent->window()->activateWindow();
}

namespace {
QByteArray pack(const Obj &story) {
    // Byte offsets keep each stage independently loadable.
    QByteArray data(512,' ');
    Array index;
    auto record=[&](QJsonValue v) {
        index.append(data.size());
        const auto row=compact({v});
        data+=row.mid(1,row.size()-2)+'\n';
    };
    // Keep the original SD indices stable. Additional room and animation
    // offsets live in the directory after the last fixed asset.
    const auto rooms=story["rooms"].toArray();
    const auto info=story["info"].toObject();
    const bool royal=info["king"].toBool(true) || info["story"].toObject()["classic"].toBool();
    Array extraRooms,extraStages;
    for(int i=0;i<qMax(8,int(rooms.size()));++i) {
        record(rooms.at(i).toObject());
        if(i>=8) extraRooms.append(index.takeAt(index.size()-1));
    }
    record(story["intro"]);
    record(story["hints"]);
    for(auto v:story["endings"].toArray()) record(v);
    auto writeImage=[&](const QImage &image,bool keyed=true){
        Q_ASSERT(!image.isNull());
        for(int y=0;y<image.height();++y)
            for(int x=0;x<image.width();++x) {
                auto pixel=image.pixel(x,y);
                int code=GameDisplay::paletteIndex(pixel);
                if(keyed) code=qAlpha(pixel)<128 ? 227 : code==227 ? 226 : code;
                data.append(char(code));
            }
    };
    index.append(data.size());
    QMap<int,int> backgrounds;
    int images=0;
    for(int i=0;i<rooms.size();++i) {
        if(rooms[i].toObject()["name"].toString().isEmpty()) continue;
        // A missing backdrop needs no SD image. Keep indices dense for
        // rooms with imported backgrounds or baked props.
        const auto image=art("room",i);
        backgrounds.insert(i,image.isNull() ? -1 : images++);
        if(!image.isNull())writeImage(image,false);
    }
    index.append(data.size());
    const bool blank=info["blank"].toBool();
    if(!blank)for(const auto &sprite:playerFrames()) writeImage(sprite);
    index.append(data.size());
    const int icons=blank?info["items"].toArray().size():24;
    for(int i=0;i<icons;++i) {
        auto slot=canvas(32,32);
        slot.fill(blank?QColor("#253349"):QColor("#ffd68c"));
        QPainter(&slot).drawImage(0,0,art("item",i));
        writeImage(slot,false);
    }
    index.append(data.size());
    if(!blank)for(int i=0;i<12;++i) writeImage(art("reward",i),false);
    for(int stage=0;stage<qMax(13,int(rooms.size())+5);++stage) {
        int id=roomFor(stage);
        if(!backgrounds.contains(id) || (!royal && stage>=8 && stage<13)) {
            if(stage<13) index.append(0);
            else extraStages.append(0);
            continue;
        }
        Array layers;
        auto painted=tracks(story,stage);
        if(graphics && (stage<8 || stage>=13) && graphics->clips.value(id).contains("player"))
            painted.append(Track{0,{},graphics->clips.value(id).value("player")});
        for(const auto &track:painted) {
            const auto &frame=track.frames.first();
            layers.append(Array{track.id,track.origin.x(),track.origin.y(),frame.width(),
                                frame.height(),data.size(),track.frames.size()});
            for(const auto &image:track.frames) writeImage(image);
        }
        record(Array{backgrounds.value(id),layers});
        if(stage>=13) extraStages.append(index.takeAt(index.size()-1));
    }
    for(bool bag:{false,true}) {
        index.append(data.size());
        if(!blank)writeImage(panel(bag),false);
    }
    index.append(data.size());
    if(!blank)for(int i=0;i<55;++i) writeImage(cameo(i),false);
    index.append(data.size());
    if(!blank)for(bool pip:{false,true}) writeImage(waymark(pip));
    index.append(data.size());
    if(!blank)writeImage(lens());
    record(Array{info,extraRooms,extraStages});
    const auto header=compact(index)+'\n';
    Q_ASSERT(header.size()<512);
    data.replace(0,header.size(),header);
    return data;
}

QByteArray source(bool device) {
    auto code=bytes(":/scene/king.py")+'\n'+bytes(device ? ":/scene/king_device.py" : ":/scene/king_desktop.py");
    if(device) code+="\nstart,run,stop=adv_start,adv_run,adv_stop\n"+bytes(":/scene/picocalc_keys.py");
    return code;
}
Obj build(const QString &path) {
    QTemporaryDir tmp;
    if(path.isEmpty() || QFileInfo::exists(path) || !tmp.isValid()) return error("Choose a new ZIP file.");
    const auto compiler=GamePackage::findTool("mpy-cross");
    if(compiler.isEmpty()) return error("Install mpy-cross to compile the PicoCalc player.");
    QFile input(tmp.filePath("king.py"));
    auto code=source(true);
    if(!input.open(QIODevice::WriteOnly) || input.write(code)!=code.size()) return error("Cannot prepare the player.");
    input.close();
    QProcess process;
    process.setWorkingDirectory(tmp.path());
    process.start(compiler,{"-o","king.mpy","king.py"});
    if(!process.waitForFinished() || process.exitCode()!=0) return error("mpy-cross failed. "+process.readAllStandardError());
    GamePackage::Build game;
    game.module=bytes(tmp.filePath("king.mpy"));
    if(!game.module.startsWith("M\x06")) return error("Expected MicroPython v6 bytecode.");
    game.extension=".mpy";
    game.data=pack(session().materialize());
    const auto info=session().original["info"].toObject();
    const auto title=info["title"].toString("A Slightly Dead King");
    const QString name=info["king"].toBool(true) ? "Game_SlightlyDeadKing" : GamePackage::appName(title);
    auto issue=GamePackage::write(tmp.filePath("game.zip"),name,game,false,false,
                                  {{"adventure",true},{"king",info["king"].toBool(true)},{"board",3},{"title",title}});
    if(!issue.isEmpty()) return error(issue);
    auto result=studio_mcp::writeNew(path,bytes(tmp.filePath("game.zip")));
    if(!result.contains("error")) {
        const auto details=game.details(name);
        for(auto it=details.begin();it!=details.end();++it) result[it.key()]=it.value();
    }
    return result;
}

struct Player {
    QProcess proc;
    ~Player() {
        proc.closeWriteChannel();
        if(proc.state()!=QProcess::NotRunning && !proc.waitForFinished(500)) {
            proc.kill();
            proc.waitForFinished();
        }
    }
    void start(const Obj &story,const QString &slot,bool sprites=false,bool debug=false) {
        auto python=GamePackage::findTool("python3");
        if(python.isEmpty()) python=GamePackage::findTool("python");
        auto program=debug ? bytes(":/scene/king.py")+'\n'+bytes(":/scene/king_debug.py") : source(false);
        QStringList args{"-I","-c",QString::fromUtf8(program),slot};
        if(sprites) args<<"--sprites";
        if(current && current->start>=0) args<<"--room"<<QString::number(current->start);
        proc.start(python,args);
        if(proc.waitForStarted()) refresh(story);
    }
    void refresh(const Obj &story) {
        proc.write(QJsonDocument(story).toJson(QJsonDocument::Compact)+'\n');
    }
    Obj play(Array keys) {return request(compact(keys));}
    Obj request(QByteArray data) {
        if(proc.state()!=QProcess::Running) return error("Desktop Play requires Python 3.");
        proc.write(data+'\n');
        while(!proc.canReadLine()) {
            if(!proc.waitForReadyRead(3000))
                return error("Player failed. "+proc.readAllStandardError());
        }
        const auto result=QJsonDocument::fromJson(proc.readLine()).object();
        return result.contains("view") ? result : error("Invalid game state.");
    }
};
} // namespace

QJsonObject command(const QJsonObject &args,const QString &path) {
    const auto op=args["operation"].toString();
    Array lines;
    auto story=session().materialize(&lines);
    if(op=="inspect") {
        Array rooms;
        for(auto room:story["rooms"].toArray()) rooms.append(room.toObject()["name"]);
        return {{"rooms",rooms},{"dialogue",lines},{"canUndo",!session().history.isEmpty()}};
    }
    if(op=="play") {
        const QStringList names{"up","down","right","left","enter","esc","i","h","s","l","","m","tick"};
        Array keys;
        if(args["keys"].toArray().size()>5000) return error("Too many keys.");
        for(auto k:args["keys"].toArray()) {
            int code=names.indexOf(k.toString().toLower());
            if(code<0 || k.toString().isEmpty()) return error("Unknown adventure key.");
            keys.append(code);
        }
        Player player;
        QTemporaryDir replay;
        if(!replay.isValid())return error("Cannot prepare an isolated replay slot.");
        player.start(story,replay.filePath("progress.sav"));
        auto result=player.play(keys);
        auto query=args.value("search").toString().trimmed();
        if(!query.isEmpty()) {
            Array matches;
            for(auto raw:result.value("history").toArray()) {
                auto row=raw.toArray();
                for(int n:{2,3,4})if(row.at(n).toString().contains(query,Qt::CaseInsensitive)){
                    matches.append(row);break;
                }
            }
            result["history"]=matches;
        }
        return result;
    }
    if(op!="preview" && !args["confirm"].toBool()) return error("Confirm the adventure change.");
    if(op=="save") return studio_mcp::writeNew(path,QJsonDocument(session().patch).toJson());
    if(op=="build") return build(path);
    if(op=="undo") {
        if(session().history.isEmpty()) return error("No dialogue change to undo.");
        session().patch=session().history.takeLast();
    } else if(op=="open") {
        if(path.isEmpty() || QFileInfo(path).size()>256000) return error("Choose a dialogue file.");
        auto doc=QJsonDocument::fromJson(bytes(path));
        if(!doc.isObject()) return error("Invalid dialogue file.");
        auto data=doc.object();
        for(auto key:data.keys()) {
            auto issue=validate(data[key].toString(),key.toInt(),lines.size());
            if(!issue.isEmpty() || key!=QString::number(key.toInt())) return error("Invalid entry "+key);
        }
        session().commit(data);
    } else if(op=="apply" || op=="preview") {
        int id=args["id"].toInt();
        auto value=args["text"].toString().replace('\n','|');
        auto issue=validate(value,id,lines.size());
        if(!issue.isEmpty()) return error(issue);
        auto next=session().patch;
        next[QString::number(id)]=value;
        if(op=="apply") session().commit(next);
        return {{"id",id},{"text",value.replace('|','\n')},{"applied",op=="apply"}};
    } else return error("Unknown adventure operation.");
    return {{"changes",session().patch.size()},{"canUndo",!session().history.isEmpty()}};
}

namespace {
bool success(QWidget *parent,const Obj &result) {
    if(!result.contains("error")) return true;
    QMessageBox::warning(parent,"A Slightly Dead King",result["error"].toString());
    return false;
}

// The bundled player's script belongs to this play session. Keep edits in
// the player and keep a separate draft for each line while browsing.
class DialoguePage final : public QWidget {
    struct Draft {QString original,text;};
    QHash<int,Draft> drafts;
    QListWidget *list=new QListWidget;
    QPlainTextEdit *text=new QPlainTextEdit;
    QLabel *issue=new QLabel;
    QPushButton *undo=nullptr;
    int editing=0;

    void reload() {
        const auto data=command({{"operation","inspect"}},{});
        const int row=list->currentRow();
        list->clear();
        for(auto item:data["dialogue"].toArray()) {
            const auto entry=item.toObject();
            const auto id=entry["id"].toInt();
            const auto value=entry["text"].toString();
            auto *line=new QListWidgetItem(QString("%1   %2\n       %3").arg(id)
                .arg(entry["location"].toString(),value.section('\n',0,0)),list);
            line->setData(Qt::UserRole,value);
            line->setData(Qt::UserRole+1,id);
            line->setToolTip(value.toHtmlEscaped());
            line->setIcon(drafts.contains(id)?studio_icons::commandIcon("Edit"):QIcon());
        }
        list->setCurrentRow(qMax(0,row));
        undo->setEnabled(data["canUndo"].toBool());
    }
    void editLine(QListWidgetItem *item) {
        if(!item)return;
        list->setCurrentItem(item);
        editing=item->data(Qt::UserRole+1).toInt();
        const auto value=item->data(Qt::UserRole).toString();
        source=drafts.value(editing,{value,value}).original;
        text->setPlainText(drafts.value(editing,{value,value}).text);
        heading->setText(item->text().section('\n',0,0));
        issue->clear();
        editor->show();
        text->setFocus();
    }
    void finish(bool apply) {
        if(!editing)return;
        if(apply) {
            const auto lines=command({{"operation","inspect"}},{})["dialogue"].toArray();
            const auto entry=lines.at(editing-1).toObject();
            if(entry["id"].toInt()!=editing || entry["text"].toString()!=source) {
                issue->setText("This line changed. Copy your draft, then Cancel and reopen the line.");
                return;
            }
            const auto result=command({{"operation","apply"},{"id",editing},{"text",text->toPlainText()},{"confirm",true}},{});
            if(result.contains("error")){issue->setText(result["error"].toString());return;}
        }
        drafts.remove(editing);
        list->setCurrentRow(editing-1);
        editing=0;
        issue->clear();
        editor->hide();
        reload();
        list->setFocus();
    }
    QString source;
    QLabel *heading=new QLabel;
    QWidget *editor=new QWidget;
public:
    bool pending() const {return !drafts.isEmpty();}
    void resume() {if(editing)text->setFocus();else list->setFocus();}
    DialoguePage(QWidget *parent,std::function<void()> back):QWidget(parent) {
        setObjectName("KingDialogue");
        setAutoFillBackground(true);
        auto *layout=new QVBoxLayout(this);
        auto *title=new QLabel("Dialogue · Edits affect future conversations and builds. Save a copy to keep applied changes.");
        title->setWordWrap(true);
        layout->addWidget(title);
        list->setAlternatingRowColors(true);
        list->setAccessibleName("King dialogue");
        layout->addWidget(list,2);
        auto *form=new QVBoxLayout(editor);
        form->setContentsMargins(0,0,0,0);
        heading->setTextFormat(Qt::PlainText);
        heading->setWordWrap(true);
        form->addWidget(heading);
        text->setAccessibleName("Dialogue pages");
        form->addWidget(text,1);
        form->addWidget(new QLabel("One page per line. Start with the speaker’s name followed by a colon."));
        auto *buttons=new QDialogButtonBox(QDialogButtonBox::Apply|QDialogButtonBox::Cancel);
        form->addWidget(buttons);
        layout->addWidget(editor,1);
        editor->hide();
        issue->setWordWrap(true);
        issue->setTextFormat(Qt::PlainText);
        layout->addWidget(issue);
        connect(text,&QPlainTextEdit::textChanged,this,[this]{
            if(!editing)return;
            if(source==text->toPlainText())drafts.remove(editing);
            else drafts[editing]={source,text->toPlainText()};
            if(auto *item=list->item(editing-1))
                item->setIcon(drafts.contains(editing)?studio_icons::commandIcon("Edit"):QIcon());
        });
        connect(buttons,&QDialogButtonBox::rejected,this,[this]{finish(false);});
        connect(buttons->button(QDialogButtonBox::Apply),&QPushButton::clicked,this,[this]{finish(true);});
        connect(list,&QListWidget::itemActivated,this,&DialoguePage::editLine);
        itemShortcuts(list,[this](auto add,auto *item){
            add(QString("Edit dialogue %1…").arg(item->data(Qt::UserRole+1).toInt()),[this,item]{editLine(item);});
        });
        auto *actions=new QDialogButtonBox;
        layout->addWidget(actions);
        auto button=[actions](QString label){
            auto *b=actions->addButton(label,QDialogButtonBox::ActionRole);
            b->setAutoDefault(false);
            return b;
        };
        connect(button("Edit dialogue…"),&QPushButton::clicked,this,[this]{editLine(list->currentItem());});
        undo=button("Undo");
        for(QString op:{"undo","open","save"}) {
            auto *b=op=="undo"?undo:button(op=="open"?"Open copy…":"Save copy…");
            connect(b,&QPushButton::clicked,this,[this,op]{
                QString file;
                if(op=="open")file=QFileDialog::getOpenFileName(this,"Open dialogue",{},"Dialogue (*.json)");
                if(op=="save")file=QFileDialog::getSaveFileName(this,"Save new dialogue file","King-lines.json","Dialogue (*.json)");
                if(op!="undo" && file.isEmpty())return;
                const auto result=command({{"operation",op},{"confirm",true}},file);
                issue->setText(result["error"].toString());
                if(!result.contains("error"))reload();
            });
        }
        auto *undoKey=new QShortcut(QKeySequence::Undo,list);
        undoKey->setContext(Qt::WidgetWithChildrenShortcut);
        connect(undoKey,&QShortcut::activated,undo,&QPushButton::click);
        connect(button("Back to game"),&QPushButton::clicked,this,back);
        reload();
    }
};

class Screen : public QWidget {
    Array state;
    QImage background;
    QList<Track> layers;
    Obj motion;
    QList<QImage> letters;

    QImage medallion;
    int current=-1,lastPortrait=-1;
    const QColor gold{"#ffd16a"}, cream{"#fff3d4"}, lilac{"#c9b9e8"};
public:
    explicit Screen(QWidget *parent):QWidget(parent) {setMinimumSize(368,368);}
    void loadLetters(const Array &sprites,int pitch) {
        for(auto sprite:sprites) {
            const auto data=QByteArray::fromHex(sprite.toString().toLatin1());
            const int w=data.size()/pitch;
            QImage indexed(reinterpret_cast<const uchar *>(data.constData()),w,pitch,w,QImage::Format_Indexed8);
            auto image=indexed.copy();
            image.setColorTable({0,qRgb(0,0,0),qRgb(255,255,255)});
            letters.append(image);
        }
    }
    void display(Array view,Obj animation) {
        motion=animation;
        state=view;
        const int index=view[0].toInt();
        if(current!=index) {
            current=index;
            background=art("room",roomFor(index));
            layers=tracks(session().original,index);
        }
        update();
    }
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        const bool blank=graphics && graphics->blank;
        p.fillRect(rect(),blank?QColor(Qt::black):QColor("#100d1c"));
        if(state.isEmpty()) return;
        const auto side=qMin(width(),height());
        p.translate((width()-side)/2,(height()-side)/2);
        p.scale(side/640.,side/640.);
        auto shot=motion["shot"].toObject();
        p.save();
        p.setClipRect(0,0,640,480);
        p.translate(shot["dx"].toInt()*2,0);
        if(!background.isNull())p.drawImage(QRect(0,0,640,480),background);
        auto poses=motion["poses"].toArray();
        auto offsets=motion["offsets"].toObject();
        QImage speakerImage;
        int face=motion["face"].toInt(-1);
        auto drawLayers=[&](bool front) {
          for(const auto &layer:layers) {
            if(motion["front"].toArray().contains(layer.id)!=front)continue;
            auto key=QString::number(layer.id);
            QPoint pos=layer.origin+QPoint(offsets[key].toInt(),motion["rise"].toObject()[key].toInt());
            if(poses[layer.id].toInt()<0)continue;
            const auto &image=layer.frames.at(poses[layer.id].toInt());
            auto frame=motion["mirrored"].toArray().contains(layer.id)?image.transformed(QTransform::fromScale(-1,1)):image;
            if(face==layer.id)speakerImage=frame;
            p.drawImage(QRect(pos*2,image.size()*2),frame);
          }
        };
        p.save();
        p.setClipRect(0,0,640,480);
        drawLayers(false);
        auto custom=graphics && (current<8 || current>=13) ? graphics->clips.value(roomFor(current)).value("player") : QList<QImage>{};
        int x=(state[1].toInt()+offsets["0"].toInt())*2;
        int y=(state[2].toInt()+motion["rise"].toObject()["0"].toInt())*2;
        if(!custom.isEmpty() || !blank) {
            const auto &sprite=(custom.isEmpty()?playerFrames():custom).at(poses[0].toInt());
            if(!blank) {
                p.setPen(Qt::NoPen);
                p.setBrush(QColor(21,8,39,120));
                p.drawEllipse(QPoint(x,y-3),34,7);
            }
            auto frame=motion["mirrored"].toArray().contains(0)?sprite.transformed(QTransform::fromScale(-1,1)):sprite;
            if(face==0)speakerImage=frame;
            p.drawImage(QRect(x-sprite.width(),y-112,sprite.width()*2,112),frame);
        }
        drawLayers(true);
        p.scale(2,2);
        if(shot["flash"].toBool())for(int y=0;y<240;y+=16)
            for(int j=0;j<16;j+=3)p.fillRect(-4,y+j,328,1,Qt::white);
        for(auto raw:shot["stars"].toArray()) {
            auto a=raw.toArray();
            int x=a[0].toInt(),y=a[1].toInt(),r=a[2].toInt();
            p.fillRect(x-r,y,r*2+1,1,Qt::white);
            p.fillRect(x,y-r,1,r*2+1,Qt::yellow);
        }
        p.restore();
        p.restore();
        p.save();p.scale(2,2);
        animation::drawFace(p,speakerImage,motion);
        p.restore();
        const auto rows=state[6].toArray();
        const int cursor=state[7].toInt();
        const bool talking=state[8].toBool(),title=state[10].toBool() && !talking;
        auto font=[&](int size,bool bold=false,bool serif=false) {
            QFont f(serif ? "DejaVu Serif" : "DejaVu Sans");
            f.setPixelSize(size);
            f.setBold(bold);
            p.setFont(f);
        };
        auto text=[&](int left,int top,int w,int h,QString s,QColor c,int flags=Qt::AlignVCenter|Qt::AlignLeft) {
            p.setPen(c);
            p.drawText(QRect(left,top,w,h),flags,s);
        };
        const auto focus=motion["focus"].toArray();
        if(!focus.isEmpty()) {
            const int fx=focus[0].toInt()*2,fy=focus[1].toInt()*2;
            if(blank) {
                p.fillRect(fx-10,fy,22,2,Qt::white);
                p.fillRect(fx,fy-10,2,22,Qt::white);
            } else p.drawImage(QRect(fx-28,fy-28,72,72),lens());
        }
        const auto card=motion["card"].toArray();
        const auto loot=motion["loot"].toArray();
        const auto bag=motion["bag"].toArray();
        const auto speech=motion["speech"].toArray();
        if(!speech.isEmpty() && letters.size()==95) {
            const auto ink=QColor::fromRgb(speech[2].toInt()).rgb();
            int top=speech[1].toInt();
            p.save();
            p.scale(2,2);
            for(auto line:speech[3].toArray()) {
                const auto words=line.toString();
                int width=0;
                for(auto c:words) width+=letters.at(c.unicode()-32).width();
                int left=qBound(4,speech[0].toInt()-width/2,316-width);
                for(auto c:words) {
                    auto &image=letters[c.unicode()-32];
                    if(image.color(2)!=ink) image.setColor(2,ink);
                    p.drawImage(left,top,image);
                    left+=image.width();
                }
                top+=letters.first().height();
            }
            p.restore();
        }
        if(!card.isEmpty()) {
            int age=card[2].toInt(), height=38*qMin(4,age+1);
            QRect box(56,110-height/2,208,height);
            p.save();
            p.scale(2,2);
            p.fillRect(box.adjusted(-4,-4,4,4),QColor("#211630"));
            p.fillRect(box.adjusted(-2,-2,2,2),gold);
            p.drawImage(box,art("reward",card[0].toInt()),QRect(0,(152-height)/2,208,height));
            for(int j=0;j<4;++j)
                glint(p,j%2 ? 267 : 52,box.y()+(age*7+j*35)%height,2+(j+age)%4);
            p.restore();
            if(age>=3) {
                p.fillRect(104,380,432,51,QColor("#211630"));
                font(23,true);
                text(104,380,432,51,card[1].toString(),gold,Qt::AlignCenter);
            }
        } else if(!loot.isEmpty()) {
            int left=320-loot.size()*36;
            p.fillRect(left-4,17,loot.size()*72+8,78,QColor("#211630"));
            for(auto id:loot) {
                p.drawImage(QRect(left,24,64,64),art("item",id.toInt()));
                left+=72;
            }
        }
        if(title && !blank) {
            p.fillRect(0,0,640,480,QColor(22,9,38,65));
            p.fillRect(0,48,640,128,QColor(24,12,39,225));
            p.fillRect(0,48,640,3,gold);
            p.fillRect(0,173,640,3,gold);
            font(17,true);
            text(0,62,640,24,"T H E   M I S A D V E N T U R E S   O F   P I P",lilac,Qt::AlignCenter);
            font(46,true,true);
            auto heading=session().original["info"].toObject()["title"].toString("A Slightly Dead King");
            if(heading.size()>20) font(26,true,true);
            text(0,85,640,74,heading,gold,Qt::AlignCenter);
        }
        // An empty project has no permanent HUD. Only show text while a
        // prompt, dialogue or menu is active.
        if(blank && rows.isEmpty() && (!speech.isEmpty() || !talking)) {
            if(!talking && !state[5].toString().isEmpty()) {
                font(22,true);
                text(36,540,568,42,state[5].toString(),Qt::white);
            }
            return;
        }
        const QColor ink=blank?QColor(Qt::white):QColor("#41172c");
        const QColor wine=blank?QColor(Qt::white):QColor("#842337");
        if(!bag.isEmpty()) {
            if(blank)p.fillRect(QRect(0,384,640,256),Qt::black);
            else p.drawImage(QRect(0,384,640,256),panel(true));
            font(21,true);
            text(32,406,576,31,state[4].toString(),wine,Qt::AlignCenter);
            int first=cursor/12*12;
            for(int i=first;i<first+12 && i<bag.size();++i) {
                QRect slot(54+(i%6)*90,442+((i-first)/6)*74,72,72);
                if(blank) {
                    p.fillRect(slot,i==cursor?Qt::white:Qt::black);
                    p.fillRect(slot.adjusted(3,3,-3,-3),QColor("#253349"));
                    if(bag[i].toInt()<0)text(slot.x(),slot.y(),72,72,"×",ink,Qt::AlignCenter);
                    else p.drawImage(slot.adjusted(4,4,-4,-4),art("item",bag[i].toInt()));
                    continue;
                }
                p.fillRect(slot,i==cursor ? wine : QColor("#ad623e"));
                p.fillRect(slot.adjusted(3,3,-3,-3),i==cursor ? gold : QColor("#ffd68c"));
                p.drawImage(slot.adjusted(4,4,-4,-4),art("item",bag[i].toInt()));
            }
            font(21,true);
            text(36,590,506,34,rows[cursor].toString(),ink,Qt::AlignCenter);
            font(17,true);
            text(512,590,90,34,QString("%1 / %2").arg(cursor+1).arg(bag.size()),wine,Qt::AlignCenter);
            return;
        }
        if(!blank)p.drawImage(QRect(0,480,640,160),panel(false));
        int portrait=motion["portrait"].toInt(-1);
        if(portrait>=0) {
            if(portrait!=lastPortrait) {
                medallion=cameo(portrait);
                lastPortrait=portrait;
            }
            p.drawImage(QRect(26,504,120,120),medallion);
        }
        int start=portrait>=0 ? 164 : 36;
        font(22,true);
        text(start,505,601-start,30,state[4].toString(),wine);
        if(!rows.isEmpty()) {
            int first=qMax(0,qMin(int(rows.size())-3,cursor-1));
            font(17,true);
            text(524,505,78,30,QString("%1 / %2").arg(cursor+1).arg(rows.size()),wine,Qt::AlignRight|Qt::AlignVCenter);
            for(int i=first;i<qMin(first+3,int(rows.size()));++i) {
                int top=535+(i-first)*30;
                if(!blank && i==cursor)p.fillRect(32,top,570,30,wine);
                font(19,true);
                text(40,top,560,30,(i==cursor ? "›   " : "    ")+rows[i].toString(),i==cursor && !blank ? cream : ink);
            }
        } else if(!speech.isEmpty() || current==12) {
            p.fillRect(164,548,408,2,QColor("#b77542"));
            font(22,true,true);
            text(164,555,430,45,current==12 ? "Enter   Skip spell" : "Enter   Continue",ink);
        } else if(talking) {
            font(19,true);
            text(34,537,562,87,state[5].toString(),ink,Qt::TextWordWrap|Qt::AlignTop);
            text(591,576,25,40,"›",wine);
        } else {
            for(auto mx:state[9].toArray()) p.drawImage(QRect(mx.toInt()*2-10,480,22,20),waymark(false));
            p.drawImage(QRect(x-10,480,22,20),waymark(true));
            font(22,true,true);
            text(start,540,601-start,42,state[5].toString(),ink);
            font(16,true);
            text(start,585,601-start,32,"I Bag    H Hint    M Look    Esc Journal",wine);
        }

    }
};

#include "king_debug.inc"

class Window final : public QDialog {
    Player player;
    Screen *screen;
    DialoguePage *dialogue=nullptr;
    QDialogButtonBox *gameButtons=nullptr;
    QWidget *transcript;
    QLineEdit *query;
    QListWidget *matches;
    QSoundEffect *chime=nullptr;
    Obj lastSound;
    Array recent;
    void searchHistory() {
        matches->clear();
        for(auto raw:recent) {
            auto line=raw.toArray();
            auto text=line.at(2).toString()+"  ·  "+line.at(3).toString();
            auto key=line.at(4).toString();
            auto term=query->text().trimmed();
            if(text.contains(term,Qt::CaseInsensitive) || key.contains(term,Qt::CaseInsensitive)) {
                auto entry=new QListWidgetItem(text,matches);
                entry->setToolTip(key);
            }
        }
        if(!matches->count())matches->addItem(recent.isEmpty()?"No dialogue yet.":"No matching lines.");
        matches->scrollToBottom();
    }
    void history(bool open) {
        held=-1;
        screen->setVisible(!open);gameButtons->setVisible(!open);
        transcript->setVisible(open);
        if(open){searchHistory();query->setFocus();query->selectAll();}
        else setFocus();
    }
    QTimer repeat;
    int held=-1;
    void send(Array keys) {
        const auto result=player.play(keys);
        if(!result.contains("view")) {
            repeat.stop();
            success(this,result);
            reject();
            return;
        }
        auto shot=result["motion"].toObject()["shot"].toObject();
        if(shot["sound"]=="chime") {
            if(lastSound!=shot)playChime(chime,this);
            lastSound=shot;
        } else lastSound={};
        recent=result["history"].toArray();
        auto view=result["view"].toArray();
        if(complete) {
            auto flags=result["flags"].toArray();
            Obj bag;
            for(auto v:flags) if(!v.toString().isEmpty() && v.toString().front().isUpper()) bag[v.toString()]=1;
            setProperty("adventureState",Obj{{"flags",flags},{"bag",bag},{"view",view}});
            if(result["completed"].toBool()) {held=-1;complete();return;}
        }
        if(view[8].toBool() || !view[6].toArray().isEmpty()) held=-1;
        if(result.contains("letters")) screen->loadLetters(result["letters"].toArray(),result["pitch"].toInt());
        screen->display(view,result["motion"].toObject());
    }
public:
    std::function<void()> complete;
    explicit Window(QWidget *parent):QDialog(parent) {
        setWindowTitle(session().original["info"].toObject()["title"].toString("A Slightly Dead King")+" · Pico Scene Studio");
        auto layout=new QVBoxLayout(this);
        const bool embedded=current && current->script.original.contains("carry");
        layout->setContentsMargins(0,0,0,embedded ? 0 : 5);
        screen=new Screen(this);
        layout->addWidget(screen,1);
        auto buttons=new QDialogButtonBox(this);
        if(embedded) buttons->hide();
        layout->addWidget(buttons);
        auto add=[&](QString label,auto fn) {
            auto b=buttons->addButton(label,QDialogButtonBox::ActionRole);
            b->setAutoDefault(false);
            connect(b,&QPushButton::clicked,this,[this,fn]{held=-1;fn();if(screen->isVisible())setFocus();});
        };
        gameButtons=buttons;
        transcript=new QWidget(this);
        auto journal=new QVBoxLayout(transcript);
        journal->addWidget(query=new QLineEdit);
        query->setPlaceholderText("Search the last 32 lines by speaker, words or key");
        query->setAccessibleName("Search dialogue history");
        connect(query,&QLineEdit::textChanged,this,&Window::searchHistory);
        journal->addWidget(matches=new QListWidget,1);
        matches->setWordWrap(true);
        matches->setSpacing(5);
        auto back=new QPushButton("Back to game");
        back->setAutoDefault(false);journal->addWidget(back);
        connect(back,&QPushButton::clicked,this,[this]{history(false);});
        layout->addWidget(transcript,1);
        transcript->hide();
        add("History",[this]{history(true);});
        buttons->buttons().last()->setToolTip("Search dialogue history (Ctrl+F)");
        if(!current) add("Dialogue…",[this,layout]{
            if(!dialogue) {
                dialogue=new DialoguePage(this,[this]{backToGame();});
                layout->addWidget(dialogue,1);
            }
            screen->hide();
            gameButtons->hide();
            dialogue->show();
            dialogue->resume();
        });
        add("Build PicoCalc…",[this]{
            const auto info=session().original["info"].toObject();
            const auto file=info["king"].toBool(true) ? QString("SlightlyDeadKing") : GamePackage::appName(info["title"].toString());
            auto path=QFileDialog::getSaveFileName(this,"New PicoCalc package",file+".zip","ZIP (*.zip)");
            if(!path.isEmpty() && success(this,command({{"operation","build"},{"confirm",true}},path)))
                QMessageBox::information(this,"PicoCalc package","Saved "+path);
        });
        add("Close",[this]{accept();});
        buttons->setStyleSheet("QPushButton {color:#ebd9f9; background:#392744; border:1px solid #6f5076;"
                               " padding:5px 13px; border-radius:4px} QPushButton:hover, QPushButton:focus {"
                               "color:#ffe798; border-color:#ffd16a;} QPushButton:pressed {background:#663f65}");
        setObjectName("KingGame");
        setStyleSheet(session().original["info"].toObject()["blank"].toBool()
            ? "QDialog#KingGame { background:black }" : "QDialog#KingGame { background:#100d1c }");
        resize(660,708);
        connect(&repeat,&QTimer::timeout,this,[this]{
            if(!isActiveWindow()) held=-1;
            if(held>=0) send({held});
        });
        repeat.start(42);
        auto animationClock=new QTimer(this);
        connect(animationClock,&QTimer::timeout,this,[this]{
            if(screen->isVisible() && isActiveWindow() && player.proc.state()==QProcess::Running) send({12});
        });
        animationClock->start(120);
        if(!embedded) QTimer::singleShot(0,this,&Window::begin);
    }
    void begin() {
        auto dir=QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
        QDir().mkpath(dir);
        player.start(session().materialize(),QDir(dir).filePath(current ? current->slot : "king.sav"),true);
        send({});
        setFocus();
    }
    void backToGame() {
        dialogue->hide();
        player.refresh(session().materialize());
        gameButtons->show();
        screen->show();
        setFocus();
    }
    void done(int result) override {
        if(dialogue && dialogue->pending() &&
           QMessageBox::question(this,"Close game","Discard unapplied dialogue drafts?",
               QMessageBox::Discard|QMessageBox::Cancel,QMessageBox::Cancel)!=QMessageBox::Discard)return;
        QDialog::done(result);
    }
    void keyPressEvent(QKeyEvent *e) override {
        if(dialogue && dialogue->isVisible()) {
            if(e->key()==Qt::Key_Escape)backToGame();
            return;
        }
        if(transcript->isVisible()){
            if(e->key()==Qt::Key_Escape)history(false);
            else if(e->matches(QKeySequence::Find)){query->setFocus();query->selectAll();}
            return;
        }
        if(e->matches(QKeySequence::Find) && gameButtons->isVisible()){history(true);return;}
        const QList<int> codes{Qt::Key_Up,Qt::Key_Down,Qt::Key_Right,Qt::Key_Left,Qt::Key_Return,
            Qt::Key_Escape,Qt::Key_I,Qt::Key_H,Qt::Key_S,Qt::Key_L,0,Qt::Key_M};
        int code=e->key()==Qt::Key_Enter ? 4 : codes.indexOf(e->key());
        if(code<0) return QDialog::keyPressEvent(e);
        if(e->isAutoRepeat()) return;
        held=code<4 ? code : -1;
        if(held>=0) repeat.start();
        send({code});
    }
    void keyReleaseEvent(QKeyEvent *e) override {
        static const QList<int> arrows{Qt::Key_Up,Qt::Key_Down,Qt::Key_Right,Qt::Key_Left};
        if(!e->isAutoRepeat() && held>=0 && arrows[held]==e->key()) {
            held=-1;
            send({10});
        }
    }
};
} // namespace

Debugger *Debugger::create(const QString &manifest,const Obj &room,QStackedWidget *stage) {
    return new DebugPane(manifest,room,stage);
}

cinema::Sample cinema::sampler(const QString &manifest,const Obj &room) {
    // Keep art and the Python player warm during a scrub. Never open a save
    // file or run interaction rules in the preview.
    struct Session {
        Project project;
        Player player;
        Screen screen{nullptr};
        QString issue;
    };
    auto live=std::make_shared<Session>();
    live->issue=live->project.load(manifest,room);
    if(live->issue.isEmpty()) {
        live->screen.resize(640,640);
        live->player.start(live->project.script.materialize(),{},true);
    }
    return [live,id=room["id"]](const Obj &sequence,int tick,Obj &out,QImage &image)->QString{
        if(!live->issue.isEmpty())return live->issue;
        QScopedValueRollback<Project*> projectScope(current,&live->project);
        QScopedValueRollback<Graphics*> artScope(graphics,&live->project.art);
        auto reply=live->player.request(QJsonDocument(Obj{{"sample",sequence},{"room",id},{"tick",tick}}).toJson(QJsonDocument::Compact));
        if(!reply.contains("view"))return reply.value("error").toString("Cannot sample this cutscene.");
        auto &screen=live->screen;
        if(reply.contains("letters"))screen.loadLetters(reply["letters"].toArray(),reply["pitch"].toInt());
        out=reply.value("motion").toObject();
        screen.display(reply["view"].toArray(),out);
        image=QImage(640,640,QImage::Format_RGB32);
        screen.render(&image);
        image=image.copy(0,0,640,480).scaled(320,240);
        return {};
    };
}

QString appendRuntime(QByteArray &app,QByteArray &data,const QString &manifest,const Obj &active) {
    Project project;
    auto issue=project.load(manifest,active);
    if(!issue.isEmpty())return issue;
    QScopedValueRollback<Graphics*> artScope(graphics,&project.art);
    app+="\nADVENTURE_OFFSET="+QByteArray::number(data.size())+"\n";
    app+=bytes(":/scene/king.py")+'\n'+bytes(":/scene/king_device.py")+'\n';
    data+=pack(project.script.original);
    return {};
}

QWidget *flowLevel(QWidget *parent,const QString &manifest,const Obj &active,int id,const Array &flags,
                   std::function<void()> complete) {
    // Flow owns one level at a time. Release its sprites on the transition.
    struct Session {
        Project data;
        QScopedValueRollback<Project*> script{current,&data};
        QScopedValueRollback<Graphics*> images{graphics,&data.art};
    };
    auto state=std::make_shared<Session>();
    auto &project=state->data;
    auto issue=project.load(manifest,active);
    if(!issue.isEmpty()) {
        QMessageBox::warning(parent,"Adventure",issue);
        return nullptr;
    }
    auto info=project.script.original["info"].toObject();
    info["flow"]=true;
    project.script.original["info"]=info;
    project.script.original["carry"]=flags;
    project.start=id;
    auto window=new Window(parent);
    window->setParent(parent,Qt::Widget);
    window->setFocusPolicy(Qt::StrongFocus);
    window->complete=[state,complete]{complete();};
    // Game Flow may deliver input immediately after opening the level.
    window->begin();
    return window;
}

void open(QWidget *parent) {
    Window game(parent);
    game.exec();
}
} // namespace king
