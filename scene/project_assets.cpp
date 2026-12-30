#include "asset_names.hpp"
#include "score.hpp"
#include "project_assets.hpp"
#include "shared_audio.hpp"
#include "audio_studio.hpp"
#include "node_graph.hpp"
#include "game_flow.hpp"
#include "studio_tools.hpp"
#include "tracker.hpp"
#include "midi.hpp"
#include <QCryptographicHash>
#include <QDirIterator>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QSaveFile>
#include <QTemporaryDir>

namespace project_assets {
namespace {
constexpr qint64 limit=32*1024*1024;
const QMap<QString,QString> folders{
    {"model","assets/models"},{"texture","assets/textures"},{"sprite","assets/sprites"},
    {"animation","assets/animations"},{"music","assets/audio/music"},{"sound","assets/audio/sfx"},
    {"font","assets/fonts"},{"ui","assets/ui"},{"graph","graphs"},{"group","graphs"},{"screenGroup","graphs"},{"behavior","graphs"}
};
QByteArray readBytes(const QString &path,qint64 max=limit) {
    QFile f(path);
    if (!QFileInfo(path).isFile() || !f.open(QIODevice::ReadOnly) || f.size()>max) return {};
    return f.readAll();
}
QString writeFile(const QString &path,const QByteArray &bytes) {
    QSaveFile out(path);
    if (bytes.isEmpty() || bytes.size()>limit || !out.open(QIODevice::WriteOnly) ||
        out.write(bytes)!=bytes.size() || !out.commit()) return "Could not write "+path+". "+out.errorString();
    return {};
}
QString digest(const QByteArray &bytes) {
    return QString::fromLatin1(QCryptographicHash::hash(bytes,QCryptographicHash::Sha256).toHex());
}
QString identity(const QString &kind,const QJsonValue &value) {
    return digest(QJsonDocument(QJsonArray{kind,value}).toJson(QJsonDocument::Compact));
}
QString slug(QString text) {
    return text.replace(QRegularExpression("[^a-zA-Z0-9_-]+"),"-").left(56);
}
bool safe(const QString &path) {
    return !path.isEmpty() && !QDir::isAbsolutePath(path) && !path.contains('\\') && !path.contains(':') &&
           QDir::cleanPath(path)==path && path!=".." && !path.startsWith("../");
}
bool ensure(QDir root,const QString &relative) {
    if (!safe(relative)) return false;
    for (const auto &name:relative.split('/')) {
        const QFileInfo target(root.filePath(name));
        if (target.isSymLink() || (!target.isDir() && !root.mkdir(name)) || !root.cd(name)) return false;
    }
    return true;
}
}

QString projectId(const QString &manifest) {
    if (manifest.isEmpty()) return {};
    const auto header=QJsonDocument::fromJson(readBytes(manifest,flow::manifestLimit)).object();
    const auto id=header.value("assetProject").toString();
    return header["version"]==1 && !QUuid(id).isNull() ? id : QString();
}

static QString arrangementPath(const QString &clip,bool fx) {
    return "assets/audio/sources/"+identity(fx?"sound":"music",clip)+".json";
}

QJsonObject audioSource(const QString &manifest,const QString &clip,bool fx) {
    if(projectId(manifest).isEmpty()) return {};
    const auto root=QFileInfo(manifest).absoluteDir();
    const QFileInfo path(root,arrangementPath(clip,fx));
    if(path.isSymLink() || path.canonicalFilePath()!=path.absoluteFilePath()) return {};
    auto record=QJsonDocument::fromJson(readBytes(path.filePath())).object();
    if(record["clip"]!=clip || record["effect"]!=fx) return {};
    return record["source"].toObject();
}

QString storeAudioSource(const QString &manifest,const QString &clip,bool fx,const QJsonObject &source,bool preview) {
    if(source.isEmpty()) return {};
    if(score::timed(clip)) {
        const auto result=score::command({{"name",clip.section('|',0,0)},{"source",source}});
        if(result.contains("error")) return result["error"].toString();
        if(result["clip"]!=clip || !result["audible"].toBool()) return "The arrangement and game clip differ.";
    } else {
        for(const auto key:{"track","channel","startMs"})
            if(source.contains(key) && source[key].toInt(-2)<(QString(key)=="startMs"?0:-1)) return "Check MIDI source options.";
        if(source.contains("mode") && !source["mode"].isString()) return "Choose a MIDI voice mode.";
        studio_midi::Song song;
        const auto issue=song.fromJson(source["song"].toObject());
        if(!issue.isEmpty()) return issue;
        const auto converted=song.reduce(clip.section('|',0,0),clip.section('|',1,1).toInt(),
            source["track"].toInt(-1),source["channel"].toInt(-1),source["mode"].toString("high"),source["startMs"].toInt());
        if(!converted["audible"].toBool() || converted["clip"]!=clip)
            return "The MIDI source and game clip differ. Convert the selected track again.";
    }
    if(projectId(manifest).isEmpty()) return {};
    const auto root=QFileInfo(manifest).absoluteDir();
    const QFileInfo path(root,arrangementPath(clip,fx));
    if(path.exists() || path.isSymLink()) {
        if(audioSource(manifest,clip,fx)==source) return {};
        return "Another arrangement uses these exact tones. Rename this track to keep both.";
    }
    const auto data=QJsonDocument(QJsonObject{{"clip",clip},{"effect",fx},{"source",source}}).toJson(QJsonDocument::Compact);
    if(data.size()>limit) return "The editable source exceeds 32 MiB.";
    if(preview) return {};
    if(!ensure(root,"assets/audio/sources")) return "Cannot create a safe audio source directory.";
    return writeFile(path.filePath(),data);
}

QString manifestFor(const QString &path,const QString &id) {
    if (QUuid(id).isNull()) return {};
    auto dir=QFileInfo(path).canonicalPath();
    if (dir.isEmpty()) return {};
    QDir parent(dir);
    do {
        for (const auto &file:parent.entryInfoList({"*.picoproject"},QDir::Files|QDir::NoSymLinks))
            if (projectId(file.filePath())==id) return file.filePath();
    } while (parent.cdUp());
    return {};
}

QString prepare(const QDir &root) {
    QStringList dirs{"scenes","prefabs","builds",".studio/cache",".studio/recovery"};
    dirs.append(folders.values());
    for (const auto &name:dirs)
        if (!ensure(root,name)) return "Cannot create a safe project directory for "+name+".";
    return {};
}

QString directory(const QString &manifest,const QString &relative) {
    if (projectId(manifest).isEmpty()) return {};
    auto root=QFileInfo(manifest).absoluteDir();
    return ensure(root,relative) ? root.filePath(relative) : QString();
}

// Only these source trees are project-owned. Never follow links, include
// local recovery data or accidentally archive previous builds.
QStringList sources(const QDir &root) {
    QStringList result;
    for (const auto &name:{"assets","graphs","prefabs"}) {
        const QFileInfo base(root.filePath(name));
        if (base.isSymLink() || !base.isDir()) continue;
        QDirIterator it(base.filePath(),QDir::Files|QDir::NoSymLinks,QDirIterator::Subdirectories);
        while (it.hasNext()) {
            const auto path=root.relativeFilePath(it.next());
            if (safe(path) && !path.endsWith(".picoscene",Qt::CaseInsensitive)) result<<path;
        }
    }
    result.sort();
    return result;
}

Store::Store(const QDir &dir) : root(dir) {
    // The first JSON field identifies a file even after an external rename.
    // Read the body only for requested resources or a full dependency scan.
    for (const auto &path:sources(root)) {
        if (!path.endsWith(".picoasset",Qt::CaseInsensitive)) continue;
        QFile file(root.filePath(path));
        if (!file.open(QIODevice::ReadOnly) || file.size()>limit) continue;
        const auto header=file.read(150);
        QString id;
        const QByteArray idPrefix="{\"assetId\":\"";
        if (header.startsWith(idPrefix)) id=QString::fromLatin1(header.mid(idPrefix.size(),64));
        else { file.seek(0);id=QJsonDocument::fromJson(file.readAll()).object()["assetId"].toString(); }
        if (id.size()!=64)continue;
        if (files.contains(id)) {
            const auto prior=record(files.value(id));
            const bool valid=error.isEmpty() && prior["assetId"]==id;
            error.clear();
            if(valid)continue;
            kinds.remove(id);
        }
        {
            files.insert(id,path);
            const QByteArray prefix="\"category\":\"";
            const auto marker=header.indexOf(prefix);
            if (marker>=0) kinds[id]=QString::fromLatin1(header.mid(marker+prefix.size()).split('"').first());
        }
    }
}

QJsonObject Store::record(const QString &relative) {
    auto item=QJsonDocument::fromJson(readBytes(root.filePath(relative))).object();
    const auto kind=item.value("category").toString();
    if (!folders.contains(kind) || !item.contains("data") || identity(kind,item["data"])!=item.value("assetId").toString())
        error="Damaged project asset "+relative+". Restore it from an archive.";
    return item;
}

QJsonValue Store::put(const QString &kind,const QString &name,const QJsonValue &data) {
    if (!error.isEmpty()) return {};
    if (!folders.contains(kind)) {error="Unknown asset kind "+kind;return {};}
    const auto id=identity(kind,data);
    if (!files.contains(id)) {
        const auto folder=folders.value(kind);
        if (!ensure(root,folder)) {error="Cannot write to "+folder;return {};}
        const auto base=folder+"/"+slug(name)+"-"+id.left(12);
        QString path=base+".picoasset";
        // An edited parent can retain its original filename under a new ID.
        for(int i=2;root.exists(path) || QFileInfo(root.filePath(path)).isSymLink();++i)
            path=base+"-"+QString::number(i)+".picoasset";
        const auto target=root.filePath(path);
        const QJsonObject item{{"assetId",id},{"category",kind},{"name",name},{"data",data}};
        error=writeFile(target,QJsonDocument(item).toJson(QJsonDocument::Compact));
        if (!error.isEmpty()) return {};
        files[id]=path;
    } else if (record(files.value(id))["assetId"]!=id && error.isEmpty()) error="Asset ID mismatch in "+files.value(id);
    return QJsonObject{{"$asset",id}};
}

QJsonValue Store::model(QJsonObject data) {
    const auto name=data["name"].toString();
    for (const auto &key:{"texture","uv","editor"}) {
        if (data.value(key).toString().isEmpty()) continue;
        data[key]=put(QString(key)=="editor" ? "animation" : "texture",name+"-"+key,data.value(key));
    }
    return put(data.contains("billboard") ? "sprite" : "model",name,data);
}
QString Store::addModel(const Asset &asset) {
    if (asset.imported()) model(asset.pack());
    return error;
}

QJsonValue Store::action(const QString &op,const QJsonValue &value) {
    const auto text=value.toString();
    if (text.isEmpty() || (text.startsWith("arg.") && (op=="music" || op=="queueMusic" || op=="musicOnce" || op=="sound" || op=="soundIdle"))) return value;
    if (op=="musicOnce" || op=="queueMusic" || op=="soundIdle") return put(op=="soundIdle"?"sound":"music",text.section('|',0,0),text);
    if (op=="music" || op=="sound") return put(op,text.section('|',0,0),text);
    if (op=="panel" || op=="hud") return put("ui",op+"-"+text.section('|',0,0),text);
    if (op=="timeline" || op=="cameraPath" || op=="animation") return put("animation",op,text);
    return value;
}
QJsonArray Store::layout(QJsonArray nodes) {
    for (int i=0;i<nodes.size();++i) {
        auto n=nodes.at(i).toArray();
        if (n.size()<3) continue;
        n[2]=action(n.at(1).toString(),n.at(2));
        nodes[i]=n;
    }
    return nodes;
}

QJsonArray Store::encodeRules(QJsonArray rules) {
    for(int i=0;i<rules.size();++i) {
        auto row=rules.at(i).toArray();
        for(int k=3;k+1<row.size();k+=2)row[k+1]=action(row.at(k).toString(),row.at(k+1));
        rules[i]=row;
    }
    return rules;
}

QString Store::checkGroupName(const QString &name) {
    if(name.isEmpty() || name.trimmed()!=name || name.size()>48)
        return "Choose a project group name of 1–48 characters.";
    for(const auto &pair:values("group"))
        if(!pair.first.compare(name,Qt::CaseInsensitive))
            return "This project group already exists. Choose a new name.";
    return {};
}

QString Store::save(const QString &kind,const QString &name,const QJsonValue &data) {
    if(kind=="screenGroup") {
        if(name.trimmed().isEmpty() || name.size()>48)return "Use a group name of 1–48 characters.";
        for(auto pair:values(kind))if(!pair.first.compare(name,Qt::CaseInsensitive))return "Choose a unique group name.";
        auto group=data.toObject(),nodes=group["nodes"].toObject();
        auto issue=encodeFlow(nodes);
        if(!issue.isEmpty())return issue;
        group["nodes"]=nodes;
        group["name"]=name;
        put(kind,name,group);
    }
    else if(kind=="group") {
        const auto issue=checkGroupName(name);
        if(!issue.isEmpty())return issue;
        put(kind,name,QJsonObject{{"name",name},{"nodes",layout(data.toArray())}});
    }
    else if(kind=="behavior") {
        auto event=data.toObject();
        if(event.contains("rules"))event["rules"]=encodeRules(event.value("rules").toArray());
        if(event.contains("layout"))event["layout"]=layout(event.value("layout").toArray());
        put(kind,name,QJsonObject{{"name",name},{"event",event}});
    }
    else put(kind,name,data);
    return error;
}

// This is the on-disk boundary. All other code, including Undo, recovery,
// validation, Play and the device exporter, uses the ordinary inline codec.
QString Store::encodeScene(QByteArray &bytes,const QString &id,const QString &name) {
    auto doc=QJsonDocument::fromJson(bytes).object();
    if (bytes.size()>limit) return "Scene exceeds 32 MiB.";
    if (doc.isEmpty() || QUuid(id).isNull()) return "Invalid scene or project identity.";
    auto imports=doc.value("imports").toObject();
    for (auto it=imports.begin();it!=imports.end();++it) it.value()=model(it.value().toObject());
    if (!imports.isEmpty()) doc["imports"]=imports;
    auto body=doc.contains("tiles") ? doc.value("tiles").toObject() : doc;
    for (const auto &key:{"frames","art"}) {
        auto frames=body.value(key).toArray();
        for (int i=0;i<frames.size();++i) {
            // Keep unused tile slots inline. Only authored artwork belongs in Project Assets.
            if (body.value("plain").toBool() && frames.at(i).toString()==QString(64,'0')) continue;
            frames[i]=put("sprite",name+"-"+key+"-"+QString::number(i+1),frames.at(i));
        }
        if (!frames.isEmpty()) body[key]=frames;
    }
    if(body.contains("rules"))body["rules"]=encodeRules(body.value("rules").toArray());
    if (doc.contains("tiles")) doc["tiles"]=body;
    else doc=body;
    if (doc.contains("nodeLayout")) doc["nodeLayout"]=put("graph",name,layout(doc.value("nodeLayout").toArray()));
    if (!error.isEmpty()) return error;
    doc["sceneVersion"]=doc.value("version");
    doc["version"]=11;
    doc["assetProject"]=id;
    bytes=QJsonDocument(doc).toJson();
    return {};
}

QJsonValue Store::expand(QJsonValue value,int depth,qint64 &budget) {
    if (!error.isEmpty()) return {};
    if (depth>64 || --budget<0) {error="Project asset references exceed the scene limit.";return {};}
    if (value.isObject()) {
        auto obj=value.toObject();
        if (obj.size()==1 && obj.contains("$asset")) {
            const auto id=obj.value("$asset").toString();
            if (!files.contains(id)) {error="Missing project asset "+id+". Restore the .picoasset file.";return {};}
            if (!resolved.contains(id)) {
                auto item=record(files.value(id));
                if (item.value("assetId")!=id) {error="Asset ID mismatch in "+files.value(id);return {};}
                auto expanded=expand(item.value("data"),depth+1,budget);
                if (!error.isEmpty()) return {};
                resolved[id]=expanded;
            } else {
                budget-=QJsonDocument(QJsonArray{resolved.value(id)}).toJson(QJsonDocument::Compact).size();
                if (budget<0) {error="Expanded scene exceeds 32 MiB.";return {};}
            }
            return resolved.value(id);
        }
        for (auto it=obj.begin();it!=obj.end();++it) it.value()=expand(it.value(),depth+1,budget);
        return obj;
    }
    if (value.isArray()) {
        auto array=value.toArray();
        for (int i=0;i<array.size();++i) array[i]=expand(array.at(i),depth+1,budget);
        return array;
    }
    if (value.isString()) budget-=value.toString().size();
    if (budget<0) error="Expanded scene exceeds 32 MiB.";
    return value;
}

QString Store::encodeFlow(QJsonObject &flow) {
    for (auto it=flow.begin();it!=flow.end();++it) {
        auto node=it.value().toObject();
        if(node.contains("clip")) {
            node["clip"]=action(node["kind"].toString(),node["clip"]);
            it.value()=node;
        }
        const auto art=node.value("art");
        if (!art.isString() || art.toString().isEmpty()) continue;
        node["art"]=put("ui",node.value("kind").toString()+"-"+it.key(),art);
        it.value()=node;
    }
    return error;
}

QString Store::decodeFlow(QJsonObject &flow) {
    qint64 budget=limit;
    flow=expand(flow,0,budget).toObject();
    return error;
}

QString Store::decodeScene(QByteArray &bytes) {
    error.clear();
    auto doc=QJsonDocument::fromJson(bytes).object();
    const auto version=doc.take("sceneVersion");
    doc["version"]=version;
    doc.remove("assetProject");
    qint64 budget=limit;
    auto expanded=expand(doc,0,budget);
    if (!error.isEmpty()) return error;
    bytes=QJsonDocument(expanded.toObject()).toJson(QJsonDocument::Compact);
    return bytes.size()>limit ? "Expanded scene exceeds 32 MiB." : QString();
}
QString Store::read(const QString &id,QJsonValue &value) {
    error.clear();
    qint64 budget=limit;
    value=expand(QJsonObject{{"$asset",id}},0,budget);
    return error;
}

QList<QPair<QString,QJsonValue>> Store::values(const QString &kind) {
    QList<QPair<QString,QJsonValue>> list;
    for (auto it=files.cbegin();it!=files.cend();++it) {
        error.clear();
        if (kinds.contains(it.key()) && kinds.value(it.key())!=kind) continue;
        auto item=record(it.value());
        if (item.value("category")!=kind) continue;
        QJsonValue value;
        if (read(it.key(),value).isEmpty()) list.append({item["name"].toString(),value});
    }
    error.clear();
    return list;
}

// Inspect the saved dependency graph without expanding it. A damaged record
// remains visible even when its contents cannot be loaded by Play.
namespace {
QJsonValue rewriteRefs(QJsonValue v,const std::function<QString(const QString &)> &map) {
    if(v.isObject()) {
        auto obj=v.toObject();
        if(obj.size()==1 && obj.contains("$asset"))obj["$asset"]=map(obj.value("$asset").toString());
        else for(auto i=obj.begin();i!=obj.end();++i)i.value()=rewriteRefs(i.value(),map);
        return obj;
    }
    if(v.isArray()) {
        auto a=v.toArray();
        for(int i=0;i<a.size();++i)a[i]=rewriteRefs(a.at(i),map);
        return a;
    }
    return v;
}
QSet<QString> references(const QJsonValue &value) {
    QSet<QString> ids;
    rewriteRefs(value,[&](const QString &id){ids.insert(id);return id;});
    return ids;
}
}

QString Store::inspect(const QStringList &scenes,QList<Entry> &entries) {
    entries.clear();
    QMap<QString,QStringList> users,parents;
    QMap<QString,QSet<QString>> children;
    QMap<QString,QString> modelNames;
    QMap<QString,QStringList> owners;
    QSet<QString> known;
    auto documents=scenes;
    documents.append(root.entryList({"*.picoproject"},QDir::Files|QDir::NoSymLinks));
    QMap<QString,int> fingerprints;
    for(const auto &path:sources(root)) {
        Entry entry;
        entry.path=path;
        entry.name=QFileInfo(path).fileName();
        QString fingerprint;
        if(path.endsWith(".picoasset",Qt::CaseInsensitive)) {
            const auto item=record(path);
            entry.id=item["assetId"].toString();
            entry.issue=error;
            error.clear();
            entry.kind=entry.issue.isEmpty()?item["category"].toString():QString("damaged");
            if(entry.id.size()!=64)entry.id.clear();
            if(!entry.id.isEmpty())known.insert(entry.id);
            if(!entry.issue.isEmpty()){entries.append(entry);continue;}
            entry.name=item["name"].toString();
            const auto data=item.value("data");
            entry.namedModel=entry.kind=="model" || (entry.kind=="sprite" && data.toObject().contains("billboard"));
            if(entry.namedModel) {
                modelNames.insert(entry.id,entry.name);
                for(const auto field:{"texture","uv","editor"}) {
                    const auto child=data.toObject().value(field).toObject()["$asset"].toString();
                    if(!child.isEmpty())owners[child]<<entry.id;
                }
            }
            fingerprint=entry.id;
            if(entry.kind=="music" || entry.kind=="sound")fingerprint=identity(entry.kind,data.toString().section('|',1));
            if(data.isObject()) {
                auto obj=data.toObject();
                obj.remove("name");
                fingerprint=identity(entry.kind,obj);
            }
            children[entry.id]=references(data);
            for(auto child:children.value(entry.id))parents[child]<<path;
        } else {
            entry.kind=path.endsWith(".picoprefab",Qt::CaseInsensitive) ? "prefab" : "source";
            if(entry.kind=="prefab")documents<<path;
            QFile file(root.filePath(path));
            QCryptographicHash hash(QCryptographicHash::Sha256);
            if(!file.open(QIODevice::ReadOnly) || !hash.addData(&file))entry.issue="Cannot read "+path;
            else fingerprint=QString::fromLatin1(hash.result().toHex());
        }
        if(!fingerprint.isEmpty()) {
            if(fingerprints.contains(fingerprint))entry.duplicate=entries[fingerprints.value(fingerprint)].duplicate=true;
            fingerprints[fingerprint]=entries.size();
        }
        entries.append(entry);
    }
    for(const auto &path:documents) {
        const auto doc=QJsonDocument::fromJson(readBytes(root.filePath(path))).object();
        if(doc.isEmpty()) {
            if(path.endsWith(".picoprefab",Qt::CaseInsensitive))continue;
            return "Cannot read "+path;
        }
        auto todo=references(doc).values();
        QSet<QString> seen;
        while(!todo.isEmpty()) {
            const auto id=todo.takeLast();
            if(seen.contains(id))continue;
            seen.insert(id);
            users[id]<<path;
            todo.append(children.value(id).values());
        }
    }
    for(auto id:users.keys()+parents.keys())if(!known.contains(id)) {
        Entry missing;
        missing.id=id;
        missing.kind="missing";
        missing.name="Missing "+id.left(12);
        missing.issue="Missing project asset "+id;
        entries.append(missing);
        known.insert(id);
    }
    for(auto &entry:entries)if(!entry.id.isEmpty()) {
        entry.uses=users.value(entry.id);
        entry.parents=parents.value(entry.id);
        // A shared sidecar keeps its original record. Show the models that
        // actually use it, even when the first model is no longer placed.
        const auto models=owners.value(entry.id);
        if(models.size()<2)continue;
        const auto suffix=entry.name.mid(entry.name.lastIndexOf('-'));
        if(suffix!="-texture" && suffix!="-uv" && suffix!="-editor")continue;
        QStringList active,all;
        for(const auto &model:models) {
            all<<modelNames.value(model);
            if(!users.value(model).isEmpty())active<<modelNames.value(model);
        }
        auto labels=active.isEmpty()?all:active;
        labels.removeDuplicates();
        labels.sort(Qt::CaseInsensitive);
        entry.name=labels.join(" / ")+suffix;
    }
    return {};
}

// Only indexed project files can be moved. Check saved document strings,
// including references nested in shared assets and alternate manifests.
QString moveUnused(const QString &manifest,const QString &relative,bool level,bool preview,QJsonObject &result) {
    const auto root=QFileInfo(manifest).absoluteDir();
    const auto scenes=projectScenes(manifest),files=sources(root);
    const QFileInfo target(root.filePath(relative));
    if(relative.isEmpty() || !safe(relative) || target.isSymLink() || !target.isFile() ||
       (!level && !files.contains(relative)) || (level && !scenes.contains(relative)))
        return "Choose a regular file listed in this project.";
    if(level) {
        QString opening;
        auto issue=projectOpeningScene(manifest,opening);
        if(!issue.isEmpty())return issue;
        if(target==QFileInfo(opening))return "Set a different opening scene first.";
    } else {
        const auto suffix=target.suffix().toLower();
        if(!studio_tracker::isSequence(relative) &&
           !QStringList{"ttf","otf","ogg","mp3","wav","picoprefab","blend","obj","gltf","glb","gif","apng","picosprite","png","jpg","jpeg","bmp","svg"}.contains(suffix))
            return "Choose an imported source file. Internal records are managed with their assets.";
    }
    auto documents=scenes+root.entryList({"*.picoproject"},QDir::Files|QDir::NoSymLinks);
    for(const auto &path:files)if(path.endsWith(".picoasset",Qt::CaseInsensitive) ||
        path.endsWith(".picoprefab",Qt::CaseInsensitive) || path.endsWith(".gltf",Qt::CaseInsensitive))documents<<path;
    for(const auto &path:documents) {
        if(path==relative)continue;
        const auto doc=QJsonDocument::fromJson(readBytes(root.filePath(path)));
        if(doc.isNull())return "Repair "+path+" before checking references.";
        std::function<bool(const QJsonValue &)> referencesFile=[&](const QJsonValue &v) {
            if(v.isString()) {
                auto text=v.toString();
                if(!text.contains(target.fileName(),Qt::CaseInsensitive))return false;
                text.replace('\\','/');
                return root.absoluteFilePath(relative)==QDir::cleanPath(root.absoluteFilePath(text)) ||
                    QDir::cleanPath(QFileInfo(root.filePath(path)).absoluteDir().absoluteFilePath(text))==target.absoluteFilePath() ||
                    text.contains(relative,Qt::CaseInsensitive);
            }
            if(v.isArray())for(auto item:v.toArray())if(referencesFile(item))return true;
            if(v.isObject())for(auto item:v.toObject())if(referencesFile(item))return true;
            return false;
        };
        if(referencesFile(doc.isArray()?QJsonValue(doc.array()):QJsonValue(doc.object())))
            return "Still used by "+path+". Remove or retarget that link first.";
    }
    result={{"source",relative},{"preview",preview}};
    if(preview)return {};
    const auto backup=".studio/recovery/"+QUuid::createUuid().toString(QUuid::Id128)+"-"+target.fileName()+".removed";
    if(!ensure(root,".studio/recovery") || !QFile::rename(target.absoluteFilePath(),root.filePath(backup)))
        return "Could not move the file to recovery.";
    result["backup"]=backup;
    return {};
}

static QString publishFiles(const QDir &root,const QMap<QString,QByteArray> &original,
                            const QMap<QString,QByteArray> &changed,QJsonObject &result) {
    QString issue;
    const auto recovery=".studio/recovery/"+QUuid::createUuid().toString(QUuid::WithoutBraces);
    for(auto path:changed.keys()) {
        if(!ensure(root,QDir::cleanPath(recovery+"/"+QFileInfo(path).path())))return "Cannot create recovery folder.";
        if(readBytes(root.filePath(path))!=original[path] ||
           !QFile::copy(root.filePath(path),root.filePath(recovery+"/"+path)))return "Cannot back up "+path;
    }
    result["backup"]=recovery;
    QStringList written;
    for(auto path:changed.keys()) {
        issue=writeFile(root.filePath(path),changed.value(path));
        if(!issue.isEmpty()) {
            for(auto previous:written)if(!writeFile(root.filePath(previous),original.value(previous)).isEmpty())
                issue+=" Restore "+previous+" from "+recovery;
            return issue;
        }
        written<<path;
    }
    return {};
}

#include "project_clips.inc"

// Explicitly publish a saved source graph. The selected rooms stay independent
// between publishes, so opening the project never changes another document.
QString shareRules(const QString &manifest,const QString &source,const QJsonObject &request,QJsonObject &result) {
    const auto root=QFileInfo(manifest).absoluteDir();
    const auto scenes=projectScenes(manifest);
    const auto id=projectId(manifest);
    const auto targets=request["targets"].toObject();
    if(id.isEmpty() || !scenes.contains(source) || targets.isEmpty()) return "Choose a shared project and at least one other room.";
    auto library=readLibrary();
    Scene level;
    auto issue=readSceneFile(root.filePath(source),library,level);
    if(!issue.isEmpty()) return issue;
    if(level.tiles || level.arena || level.rules.isEmpty()) return "Save a 3D room with rules first.";
    const auto base=logic::sceneGraph(level.nodeLayout,level.rules,GameKind::Room);
    QJsonArray rows;
    QMap<QString,QByteArray> original,changed;
    QMap<QString,QJsonObject> drafts;
    QByteArray review=source.toUtf8()+QJsonDocument(targets).toJson()+readBytes(root.filePath(source));
    const auto header=QFileInfo(manifest).fileName();
    original[header]=readBytes(manifest);
    auto doc=QJsonDocument::fromJson(original[header]).object();
    if(doc["assetProject"]!=id || QFileInfo(manifest).isSymLink()) return "Choose the original shared project manifest.";
    doc["sharedGraph"]=QJsonObject{{"source",source},{"targets",targets}};
    changed[header]=QJsonDocument(doc).toJson();
    if(changed[header].size()>flow::manifestLimit) return "The project manifest would be too large.";
    review+=original[header];
    for(const auto &path:targets.keys()) {
        if(path==source || !scenes.contains(path) || !targets[path].isObject()) return "Choose another project scene and its counter values.";
        Scene room;
        const auto file=root.filePath(path);
        if(QFileInfo(file).isSymLink() || relativeProjectScene(manifest,file)!=path) return "Invalid scene path.";
        issue=readSceneFile(file,library,room);
        if(!issue.isEmpty()) return issue;
        original[path]=readBytes(file);
        auto saved=QJsonDocument::fromJson(original[path]).object();
        if(!saved["clipLinks"].toObject().isEmpty())return path+" has linked audio. Make those uses unique before replacing all rules.";
        if(room.tiles || room.arena || saved["assetProject"]!=id) return path+" needs a shared 3D room.";
        review+=original[path];
        const auto params=targets[path].toObject();
        auto unused=params.keys();
        auto graph=base;
        for(auto &node:graph) {
            int trigger=node.input;
            if(trigger>=0 && graph[trigger].op=="always") trigger=graph[trigger].input;
            if(node.op=="set" && trigger>=0 && graph[trigger].op=="start") {
                const auto key=node.value.section('=',0,0);
                if(params.contains(key)) {
                    const int value=params[key].toInt(1000000);
                    if(value< -999999 || value>999999 || !unused.removeOne(key)) return "Choose a unique Start counter and an integer from -999999 to 999999.";
                    node.value=key+"="+QString::number(value);
                }
            }
            if(!objectAction(node.op) && !interactionTrigger(node.op) && node.op!="watch" && node.op!="contact" && node.op!="collision") continue;
            auto parts=node.value.split('|');
            const int count=(node.op=="collision" || node.op=="attach")?2:1;
            if(parts.size()<count) return "Choose the source props first.";
            for(int i=0;i<(node.op=="watch"?3:count);++i) {
                if(node.op=="watch" && i && (i==1 || QUuid(parts.value(i)).isNull()))continue;
                const int old=level.objectIndex(QUuid(parts[i]));
                if(old<0) return "Missing source prop.";
                if(room.objectIndex(level.objects[old].id)>=0) continue;
                const auto label=level.objects[old].instanceName;
                QList<QUuid> matches;
                for(const auto &o:room.objects) if(o.instanceName==label) matches<<o.id;
                if(label.isEmpty() || matches.size()!=1 ||
                   std::count_if(level.objects.begin(),level.objects.end(),[&](const Object &o){return o.instanceName==label;})!=1)
                    return path+" needs one uniquely named match for "+(label.isEmpty()?parts[i]:label);
                parts[i]=matches.first().toString(QUuid::WithoutBraces);
            }
            node.value=parts.join('|');
        }
        if(!unused.isEmpty()) return path+" has unknown Start counters · "+unused.join(", ");
        QJsonArray rules;
        issue=logic::compile(graph,GameKind::Room,rules);
        if(issue.isEmpty()) issue=room.checkTargets(rules);
        if(!issue.isEmpty()) return path+" · "+issue;
        rows.append(QJsonObject{{"room",path},{"before",room.rules.size()},{"after",rules.size()},{"parameters",params}});
        drafts[path]={{"rules",rules},{"nodeLayout",logic::encode(graph)}};
        review+=QJsonDocument(drafts[path]).toJson();
    }
    const auto hash=digest(review);
    result={{"rooms",rows},{"digest",hash},{"source",source}};
    if(request["preview"].toBool()) return {};
    if(!request["confirm"].toBool() || request["digest"]!=hash) return "Review the current graph and all target scenes first.";
    Store store(root);
    for(const auto &path:targets.keys()) {
        auto bytes=QJsonDocument(drafts[path]).toJson();
        issue=store.encodeScene(bytes,id,QFileInfo(path).completeBaseName());
        if(!issue.isEmpty()) return issue;
        const auto fields=QJsonDocument::fromJson(bytes).object();
        auto saved=QJsonDocument::fromJson(original[path]).object();
        for(auto key:{"rules","nodeLayout"}) saved[key]=fields[key];
        changed[path]=QJsonDocument(saved).toJson();
        if(changed[path].size()>limit) return path+" exceeds the scene size limit.";
    }
    return publishFiles(root,original,changed,result);
}

// Project IDs refer to external records. Scene import keys fingerprint the
// expanded model, so replacing even a nested texture can change both IDs.
static QString relinkImports(Store &store,const QByteArray &before,QByteArray &after) {
    auto scene=QJsonDocument::fromJson(after).object();
    const auto previous=QJsonDocument::fromJson(before).object()["imports"].toObject();
    const auto imports=scene.value("imports").toObject();
    QJsonObject next;
    QMap<QString,QString> keys;
    for(auto it=imports.begin();it!=imports.end();++it) {
        auto key=it.key();
        if(previous.value(key)!=it.value()) {
            QJsonValue expanded;
            auto issue=store.read(it.value().toObject()["$asset"].toString(),expanded);
            if(!issue.isEmpty())return issue;
            Asset model;
            if(!unpackAsset(expanded.toObject(),model,issue))return issue;
            key=model.key();
            keys.insert(it.key(),key);
        }
        if(next.contains(key) && next.value(key)!=it.value())return "Conflicting model identities.";
        next[key]=it.value();
    }
    if(keys.isEmpty())return {};
    scene["imports"]=next;
    auto objects=scene.value("objects").toArray();
    for(int i=0;i<objects.size();++i) {
        auto obj=objects.at(i).toObject();
        const auto key=obj.value("asset").toString();
        if(!keys.contains(key))continue;
        obj["asset"]=keys.value(key);
        objects[i]=obj;
    }
    scene["objects"]=objects;
    after=QJsonDocument(scene).toJson();
    return after.size()>limit ? "Scene exceeds 32 MiB." : QString();
}

QString manage(const QString &manifest,const QJsonObject &request,QJsonObject &result) {
    const auto root=QFileInfo(manifest).absoluteDir();
    if(projectId(manifest).isEmpty())return "Open a shared asset project.";
    const auto op=request["operation"].toString(),id=request["id"].toString();
    const bool preview=request["preview"].toBool();
    if(!preview && !request["confirm"].toBool())return "Preview the files first and set confirm=true to change saved assets.";
    if(op=="removeSource")return moveUnused(manifest,request["source"].toString(),false,preview,result);
    const auto scenes=projectScenes(manifest);
    QList<Entry> entries;
    Store store(root);
    auto issue=store.inspect(scenes,entries);
    if(!issue.isEmpty())return issue;
    QMap<QString,Entry> assets;
    QSet<QString> duplicates;
    for(const auto &item:entries)if(!item.id.isEmpty()) {
        if(assets.contains(item.id))duplicates.insert(item.id);
        assets[item.id]=item;
    }
    if(op=="cleanup") {
        // inspect() already propagated saved references through every parent.
        // Leave authored presets, loose sources and ambiguous records alone.
        QMap<QString,QString> candidates;
        for(const auto &item:entries) {
            if(!item.issue.isEmpty()) return "Repair missing or damaged assets before bulk cleanup.";
            if(!item.id.isEmpty() && item.uses.isEmpty() && !duplicates.contains(item.id)
               && item.kind!="group" && item.kind!="screenGroup" && item.kind!="behavior")
                candidates.insert(item.path,item.id);
        }
        bool changed;
        do {
            changed=false;
            for(const auto &path:candidates.keys())
                for(const auto &parent:assets.value(candidates.value(path)).parents)
                    if(!candidates.contains(parent)) {candidates.remove(path); changed=true; break;}
        } while(changed);
        QCryptographicHash hash(QCryptographicHash::Sha256);
        qint64 bytes=0;
        for(const auto &path:candidates.keys()) {
            QFile f(root.filePath(path));
            if(!f.open(QIODevice::ReadOnly)) return f.errorString();
            hash.addData(path.toUtf8());
            hash.addData(QByteArray(1,0));
            if(!hash.addData(&f)) return f.errorString();
            bytes+=f.size();
        }
        const auto digest=QString::fromLatin1(hash.result().toHex());
        result={{"files",QJsonArray::fromStringList(candidates.keys())},{"bytes",bytes},{"digest",digest},{"preview",preview}};
        if(preview) return {};
        if(digest!=request["digest"].toString()) return "Review the current cleanup list first.";
        if(candidates.isEmpty()) return {};
        const auto backup=".studio/recovery/"+QUuid::createUuid().toString(QUuid::WithoutBraces);
        QStringList moved;
        for(const auto &path:candidates.keys()) {
            const auto dest=backup+"/"+path;
            if(!ensure(root,QFileInfo(dest).path()) || !QFile::rename(root.filePath(path),root.filePath(dest))) {
                QStringList failed;
                for(const auto &old:moved)
                    if(!QFile::rename(root.filePath(backup+"/"+old),root.filePath(old))) failed<<old;
                return failed.isEmpty()?"Cleanup cancelled at "+path:"Restore these files from "+backup+"\n"+failed.join('\n');
            }
            moved<<path;
        }
        result["backup"]=backup;
        return {};
    }
    const auto selected=assets.value(id);
    const auto path=selected.path;
    if(op!="import" && (id.isEmpty() || !assets.contains(id) || duplicates.contains(id)))
        return "Choose one unambiguous project asset ID.";
    result={{"id",id},{"operation",op},{"preview",preview},{"uses",QJsonArray::fromStringList(selected.uses)},
            {"parents",QJsonArray::fromStringList(selected.parents)}};
    if(op=="import" || op=="restore") {
        const QFileInfo file(request["path"].toString());
        if(!file.isFile() || file.isSymLink() || file.fileName().startsWith('.') || !safe(file.fileName()))
            return "Choose a regular source file.";
        const auto suffix=file.suffix().toLower();
        QString folder;
        QByteArray record;
        if(op=="restore" || suffix=="picoasset") {
            record=readBytes(file.filePath());
            const auto item=QJsonDocument::fromJson(record).object();
            const auto kind=item["category"].toString(),key=item["assetId"].toString();
            if(!folders.contains(kind) || !item.contains("data") || identity(kind,item["data"])!=key ||
               suffix!="picoasset")return "Choose an intact .picoasset.";
            if(op=="restore" && (id!=key || selected.issue.isEmpty()))return "Restore requires the original missing or damaged asset ID.";
            if(op=="import" && assets.contains(key))return "This ID is already listed. Use Restore Original for a missing asset.";
            folder=folders.value(kind);
            result["id"]=key;
        } else if(QStringList{"ttf","otf"}.contains(suffix)) folder="assets/fonts";
        else if(QStringList{"ogg","mp3"}.contains(suffix) || studio_tracker::isSequence("file."+suffix)) folder="assets/audio/music";
        else if(suffix=="wav") folder="assets/audio/sfx";
        else if(suffix=="picoprefab") folder="prefabs";
        else if(QStringList{"blend","obj","gltf","glb"}.contains(suffix)) folder="assets/models";
        else if(QStringList{"gif","apng","picosprite","png","jpg","jpeg","bmp","svg"}.contains(suffix)) folder="assets/textures";
        else return "Unsupported source file.";
        bool repair=op=="restore" && !path.isEmpty();
        auto dest=repair ? path : folder+"/"+file.fileName();
        if(repair)folder=QFileInfo(dest).path();
        const auto target=root.filePath(dest);
        if(QFileInfo(target).isSymLink())return "Choose a regular file.";
        if(!repair && QFileInfo::exists(target)) {
            // Completely unreadable files have no ID. Only repair an exact
            // damaged path when the supplied record matches a missing ID.
            if(op=="restore")for(const auto &e:entries)
                if(e.path==dest && e.kind=="damaged" && e.id.isEmpty())repair=true;
            if(!repair)return "Choose a unique file name.";
        }
        result["path"]=dest;
        if(preview)return {};
        if(!ensure(root,folder))return "Cannot create a safe source folder.";
        if(repair) {
            if(!ensure(root,".studio/recovery"))return "Cannot create recovery folder.";
            auto backup=".studio/recovery/"+QUuid::createUuid().toString(QUuid::WithoutBraces)+".picoasset";
            if(!QFile::copy(target,root.filePath(backup)))return "Cannot back up the damaged file.";
            result["backup"]=backup;
            return writeFile(target,record);
        }
        if(!record.isEmpty())return writeFile(target,record);
        if(!QFile::copy(file.filePath(),target))return "Cannot import the source file.";
        return {};
    }
    if(op=="rename" || op=="delete") {
        if(path.isEmpty() || !selected.issue.isEmpty())return "Select an intact asset.";
        QString dest;
        if(op=="rename") {
            const auto name=request["name"].toString().trimmed();
            if(!safe(name) || name.startsWith('.') || name.contains('/') || name.contains(QChar(0)))return "Use a file name without a path.";
            dest=QFileInfo(path).path()+"/"+name+".picoasset";
        } else {
            if(!selected.uses.isEmpty() || !selected.parents.isEmpty())return "Replace the saved references before deleting this asset.";
            dest=".studio/recovery/"+QUuid::createUuid().toString(QUuid::WithoutBraces)+"-"+QFileInfo(path).fileName();
        }
        if(QFileInfo::exists(root.filePath(dest)) || QFileInfo(root.filePath(dest)).isSymLink())return "That file name is already in use.";
        result["path"]=dest;
        if(preview)return {};
        if(!ensure(root,QFileInfo(dest).path()) || !QFile::rename(root.filePath(path),root.filePath(dest)))return "Cannot move this asset.";
        return {};
    }
    const bool renameModel=op=="renameModel";
    if(!renameModel && op!="replace")return "Choose import, restore, rename, renameModel, delete or replace.";
    for(const auto &file:root.entryList({"*.picoproject"},QDir::Files|QDir::NoSymLinks)) {
        const auto header=QJsonDocument::fromJson(readBytes(root.filePath(file))).object();
        if(references(header["sharedClips"]).contains(id))
            return "This content belongs to a shared clip. Update it through Shared clips instead.";
    }
    QMap<QString,QByteArray> original,changed;
    auto replacement=request["replacement"].toString();
    if(renameModel) {
        const auto name=request["name"].toString().trimmed();
        if(!asset_names::valid(name))return "Enter a single-line name between 1 and 255 characters.";
        if(!selected.namedModel || !selected.issue.isEmpty())return "Choose an intact model or billboard.";
        if(selected.name==name)return "Choose a different name.";
        for(const auto &entry:entries)
            if(entry.id!=id && entry.namedModel && entry.name.compare(name,Qt::CaseInsensitive)==0)
                return "That name is already in the project.";
        QJsonValue expanded;
        issue=store.read(id,expanded);
        if(!issue.isEmpty())return issue;
        Asset asset;
        if(!unpackAsset(expanded.toObject(),asset,issue))return issue;
        original[path]=readBytes(root.filePath(path));
        auto record=QJsonDocument::fromJson(original.value(path)).object();
        auto data=record["data"].toObject();
        if(record["assetId"]!=id || identity(selected.kind,data)!=id)return "Asset changed. Refresh Project Assets.";
        // Dependent records are content addressed. Only their generated labels
        // belong to this model, and only while they have a single owner.
        for(const auto field:{"texture","uv","editor"}) {
            const auto child=assets.value(data.value(field).toObject()["$asset"].toString());
            const QString suffix=QString("-")+field;
            if(child.parents!=QStringList{path} || child.name!=asset.name+suffix ||
               !child.issue.isEmpty() || duplicates.contains(child.id))continue;
            original[child.path]=readBytes(root.filePath(child.path));
            auto item=QJsonDocument::fromJson(original.value(child.path)).object();
            if(item["assetId"]!=child.id || item["name"]!=child.name)return "Dependency changed. Refresh Project Assets.";
            item["name"]=name+suffix;
            changed[child.path]=QJsonDocument(item).toJson(QJsonDocument::Compact);
        }
        data["name"]=name;
        replacement=identity(selected.kind,data);
        if(assets.contains(replacement))return "That model already exists.";
        record["assetId"]=replacement;
        record["name"]=name;
        record["data"]=data;
        changed[path]=QJsonDocument(record).toJson(QJsonDocument::Compact);
        result["name"]=name;
        result["path"]=path;
    } else {
        const auto other=assets.value(replacement);
        if(other.path.isEmpty() || !other.issue.isEmpty() || replacement==id || duplicates.contains(replacement) ||
           (selected.kind!="missing" && selected.kind!=other.kind))return "Choose a different intact asset of the same kind.";
        if(selected.uses.isEmpty() && selected.parents.isEmpty())return "No saved references to replace.";
        QJsonValue target;
        issue=store.read(replacement,target);
        if(!issue.isEmpty())return issue;
    }

    // Rehash every parent after its children, then relink all saved documents.
    QMap<QString,QString> mapped{{id,replacement}};
    QMap<QString,QJsonObject> parents;
    QSet<QString> affected{id};
    QStringList todo{id};
    while(!todo.isEmpty()) {
        for(const auto &parent:assets.value(todo.takeLast()).parents) {
            if(parents.contains(parent))continue;
            const auto bytes=readBytes(root.filePath(parent));
            const auto record=QJsonDocument::fromJson(bytes).object();
            const auto key=record["assetId"].toString();
            if(key==replacement || duplicates.contains(key))return "Cannot replace a dependency with its parent or rewrite duplicate IDs.";
            parents[parent]=record;
            original[parent]=bytes;
            affected.insert(key);
            todo<<key;
        }
    }
    auto rewrite=[&](QJsonValue v){return rewriteRefs(v,[&](const QString &key){return mapped.value(key,key);});};
    while(!parents.isEmpty()) {
        const auto count=parents.size();
        for(auto path:parents.keys()) {
            auto record=parents.value(path);
            bool ready=true;
            for(auto child:references(record["data"]))if(affected.contains(child) && !mapped.contains(child))ready=false;
            if(!ready)continue;
            record["data"]=rewrite(record["data"]);
            const auto key=identity(record["category"].toString(),record["data"]);
            mapped[record["assetId"].toString()]=key;
            record["assetId"]=key;
            changed[path]=QJsonDocument(record).toJson(QJsonDocument::Compact);
            parents.remove(path);
        }
        if(parents.size()==count)return "Circular asset references.";
    }
    for(const auto &doc:selected.uses) {
        const auto bytes=readBytes(root.filePath(doc));
        const auto updated=rewrite(QJsonDocument::fromJson(bytes).object()).toObject();
        original[doc]=bytes;
        changed[doc]=QJsonDocument(updated).toJson();
        if(updated.isEmpty() || changed[doc].size()>(doc.endsWith(".picoproject") ? flow::manifestLimit : limit))
            return "Invalid document or file too large: "+doc;
    }
    result["files"]=QJsonArray::fromStringList(changed.keys());
    result["replacement"]=replacement;
    // Load the exact proposed bytes before touching the project, even in preview.
    QTemporaryDir stage;
    if(!stage.isValid())return "Cannot stage the replacement.";
    QDir draft(stage.path());
    auto files=changed.keys();
    for(const auto &e:entries)if(!e.id.isEmpty() && !e.path.isEmpty() && !changed.contains(e.path))files<<e.path;
    for(const auto &relative:files) {
        if(!safe(relative) || !draft.mkpath(QFileInfo(relative).path()))return "Cannot stage "+relative;
        if(changed.contains(relative))issue=writeFile(draft.filePath(relative),changed.value(relative));
        else if(!QFile::copy(root.filePath(relative),draft.filePath(relative)))issue="Cannot stage "+relative;
        if(!issue.isEmpty())return issue;
    }
    if(renameModel && selected.uses.isEmpty()) {
        QJsonValue expanded;
        issue=Store(draft).read(replacement,expanded);
        if(!issue.isEmpty())return issue;
        Asset model;
        if(!unpackAsset(expanded.toObject(),model,issue))return issue;
    }
    auto library=readLibrary();
    for(const auto &doc:selected.uses) {
        auto bytes=changed.value(doc);
        Store staged(draft);
        if(doc.endsWith(".picoproject",Qt::CaseInsensitive)) {
            auto graph=flow::savedGraph(QJsonDocument::fromJson(bytes).object());
            issue=staged.decodeFlow(graph);
            if(issue.isEmpty() && !graph.isEmpty())issue=flow::validate(graph);
        } else {
            if(QJsonDocument::fromJson(bytes).object()["version"]==11) {
                issue=relinkImports(staged,original.value(doc),bytes);
                if(issue.isEmpty()) {
                    changed[doc]=bytes;
                    issue=staged.decodeScene(bytes);
                }
            }
            Scene level;
            if(issue.isEmpty() && !deserialize(bytes,library,level,issue) && issue.isEmpty())issue="Invalid scene.";
        }
        if(!issue.isEmpty())return doc+" · "+issue;
    }
    QCryptographicHash digest(QCryptographicHash::Sha256);
    for(auto it=changed.cbegin();it!=changed.cend();++it) {
        digest.addData(it.key().toUtf8());
        digest.addData(QCryptographicHash::hash(original.value(it.key()),QCryptographicHash::Sha256));
        digest.addData(QCryptographicHash::hash(it.value(),QCryptographicHash::Sha256));
    }
    result["digest"]=QString::fromLatin1(digest.result().toHex());
    if(preview)return {};
    if(request.contains("digest") && request["digest"]!=result["digest"])return "Project changed. Preview the files again.";
    return publishFiles(root,original,changed,result);
}

QString upgrade(const QString &manifest,const QString &folder,Library library,QString &result) {
    QString opening;
    auto error=projectOpeningScene(manifest,opening);
    if (!error.isEmpty()) return error;
    if (!projectId(manifest).isEmpty()) return "This project already uses shared assets.";
    const auto source=QFileInfo(manifest).absoluteDir();
    const QFileInfo target(folder);
    const auto parent=target.absoluteDir().canonicalPath();
    if (target.exists() || target.isSymLink() || parent.isEmpty() || parent==source.canonicalPath() ||
        parent.startsWith(source.canonicalPath()+"/")) return "Choose a new folder outside the current project.";
    QTemporaryDir stage(target.dir().filePath(".studio-upgrade-XXXXXX"));
    if (!stage.isValid()) return "Cannot stage the project copy.";
    QDir root(stage.path());
    error=prepare(root);
    if (!error.isEmpty()) return error;
    auto header=QJsonDocument::fromJson(readBytes(manifest,flow::manifestLimit)).object();
    const auto id=QUuid::createUuid().toString(QUuid::WithoutBraces);
    header["assetProject"]=id;
    const auto name=target.fileName()+".picoproject";
    for (const auto &path:sources(source)) {
        if (!ensure(root,QFileInfo(path).path()) || !QFile::copy(source.filePath(path),root.filePath(path)))
            return "Cannot copy "+path;
    }
    Store store(root);
    if (header.contains("flow")) {
        auto flow=flow::savedGraph(header);
        error=store.encodeFlow(flow);
        if (!error.isEmpty()) return error;
        header["flow"]=flow;
    }
    const auto bytes=QJsonDocument(header).toJson();
    if (bytes.size()>flow::manifestLimit) return "The upgraded project manifest is too large.";
    error=writeFile(root.filePath(name),bytes);
    if (!error.isEmpty()) return error;
    auto scenes=projectScenes(manifest);
    if (!scenes.contains(relativeProjectScene(manifest,opening))) return "The opening scene is unavailable.";
    for (const auto &path:scenes) {
        if (!safe(path) || !ensure(root,QFileInfo(path).path())) return "Invalid scene path "+path;
        Scene room;
        error=readSceneFile(source.filePath(path),library,room);
        if (!error.isEmpty()) return path+" · "+error;
        // Persist the same stable IDs that the node editor assigns to older rows.
        if(room.adventure.isEmpty()) {
            const auto &rules=room.tiles ? room.tiles->rules : room.rules;
            const auto kind=room.tiles ? GameKind::Tiles : room.arena ? GameKind::Arena : GameKind::Room;
            if(room.nodeLayout.isEmpty()) room.nodeLayout=logic::encode(logic::sceneGraph({},rules,kind));
            else {
                const auto graph=logic::decode(room.nodeLayout);
                if(graph.size()!=room.nodeLayout.size())return path+" · Invalid saved node layout.";
                room.nodeLayout=logic::encode(graph);
            }
        }
        auto raw=serialize(room,library);
        const auto original=raw;
        error=store.encodeScene(raw,id,QFileInfo(path).completeBaseName());
        // The inline codec deliberately omits project-only bindings.
        const auto prior=QJsonDocument::fromJson(readBytes(source.filePath(path))).object();
        if(error.isEmpty() && prior.contains("clipLinks")) {
            auto doc=QJsonDocument::fromJson(raw).object();
            doc["clipLinks"]=prior["clipLinks"];
            raw=QJsonDocument(doc).toJson();
        }
        if (error.isEmpty()) error=writeFile(root.filePath(path),raw);
        Scene check;
        if (error.isEmpty()) error=readSceneFile(root.filePath(path),library,check);
        if (!error.isEmpty()) return path+" · "+error;
        if (serialize(check,library)!=original) return "Could not verify the upgraded scene "+path;
    }
    error=validateCopy(root.filePath(name),library);
    if(!error.isEmpty())return error;
    if (!target.dir().rename(stage.path(),target.absoluteFilePath())) return "Cannot finish the upgraded project.";
    stage.setAutoRemove(false);
    result=QDir(folder).absoluteFilePath(name);
    return {};
}
}
