#include "project_assets.hpp"
#include "game_flow.hpp"
#include "studio_tools.hpp"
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
    {"font","assets/fonts"},{"ui","assets/ui"},{"graph","graphs"},{"group","graphs"},{"behavior","graphs"}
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
        if (!file.open(QIODevice::ReadOnly) || file.size()>limit) {error="Cannot read "+path;return;}
        const auto header=file.read(150);
        QString id;
        const QByteArray idPrefix="{\"assetId\":\"";
        if (header.startsWith(idPrefix)) id=QString::fromLatin1(header.mid(idPrefix.size(),64));
        else { file.seek(0);id=QJsonDocument::fromJson(file.readAll()).object()["assetId"].toString(); }
        if (id.size()!=64) {error="Invalid asset ID in "+path;return;}
        if (!files.contains(id)) {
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
        QString path=folder+"/"+slug(name)+"-"+id.left(12)+".picoasset";
        const auto target=root.filePath(path);
        if (QFileInfo::exists(target) || QFileInfo(target).isSymLink()) {error="Asset path already occupied: "+path;return {};}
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
    if (text.isEmpty()) return value;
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

QString Store::save(const QString &kind,const QString &name,const QJsonValue &data) {
    if (kind=="group") put(kind,name,QJsonObject{{"name",name},{"nodes",layout(data.toArray())}});
    else if (kind=="behavior") put(kind,name,QJsonObject{{"name",name},{"event",data}});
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
        for (int i=0;i<frames.size();++i) frames[i]=put("sprite",name+"-"+key+"-"+QString::number(i+1),frames.at(i));
        if (!frames.isEmpty()) body[key]=frames;
    }
    auto rules=body.value("rules").toArray();
    for (int i=0;i<rules.size();++i) {
        auto row=rules.at(i).toArray();
        for (int k=3;k+1<row.size();k+=2) row[k+1]=action(row.at(k).toString(),row.at(k+1));
        rules[i]=row;
    }
    if (!rules.isEmpty()) body["rules"]=rules;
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

QJsonValue Store::expand(QJsonValue value,int depth,qint64 &budget,QSet<QString> *refs) {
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
                QSet<QString> children;
                auto expanded=expand(item.value("data"),depth+1,budget,&children);
                if (!error.isEmpty()) return {};
                dependencies[id]=children;
                resolved[id]=expanded;
            } else {
                budget-=QJsonDocument(QJsonArray{resolved.value(id)}).toJson(QJsonDocument::Compact).size();
                if (budget<0) {error="Expanded scene exceeds 32 MiB.";return {};}
            }
            if (refs) {refs->insert(id);refs->unite(dependencies.value(id));}
            return resolved.value(id);
        }
        for (auto it=obj.begin();it!=obj.end();++it) it.value()=expand(it.value(),depth+1,budget,refs);
        return obj;
    }
    if (value.isArray()) {
        auto array=value.toArray();
        for (int i=0;i<array.size();++i) array[i]=expand(array.at(i),depth+1,budget,refs);
        return array;
    }
    if (value.isString()) budget-=value.toString().size();
    if (budget<0) error="Expanded scene exceeds 32 MiB.";
    return value;
}

QString Store::encodeFlow(QJsonObject &flow) {
    for (auto it=flow.begin();it!=flow.end();++it) {
        auto node=it.value().toObject();
        const auto art=node.value("art");
        if (!art.isString() || art.toString().isEmpty()) continue;
        node["art"]=put("ui",node.value("kind").toString()+"-"+it.key(),art);
        it.value()=node;
    }
    return error;
}

QString Store::decodeFlow(QJsonObject &flow) {
    qint64 budget=limit;
    flow=expand(flow,0,budget,nullptr).toObject();
    return error;
}

QString Store::decodeScene(QByteArray &bytes) {
    auto doc=QJsonDocument::fromJson(bytes).object();
    const auto version=doc.take("sceneVersion");
    doc["version"]=version;
    doc.remove("assetProject");
    qint64 budget=limit;
    auto expanded=expand(doc,0,budget,nullptr);
    if (!error.isEmpty()) return error;
    bytes=QJsonDocument(expanded.toObject()).toJson(QJsonDocument::Compact);
    return bytes.size()>limit ? "Expanded scene exceeds 32 MiB." : QString();
}
QString Store::read(const QString &id,QJsonValue &value) {
    qint64 budget=limit;
    value=expand(QJsonObject{{"$asset",id}},0,budget,nullptr);
    return error;
}

QList<QPair<QString,QJsonValue>> Store::values(const QString &kind) {
    QList<QPair<QString,QJsonValue>> list;
    for (auto it=files.cbegin();it!=files.cend();++it) {
        if (kinds.contains(it.key()) && kinds.value(it.key())!=kind) continue;
        auto item=record(it.value());
        if (item.value("category")!=kind) continue;
        QJsonValue value;
        if (read(it.key(),value).isEmpty()) list.append({item["name"].toString(),value});
    }
    return list;
}

QString Store::inspect(const QStringList &scenes,QList<Entry> &entries) {
    entries.clear();
    QMap<QString,QStringList> users;
    auto documents=scenes;
    documents.append(root.entryList({"*.picoproject"},QDir::Files|QDir::NoSymLinks));
    for (const auto &scene:documents) {
        const auto doc=QJsonDocument::fromJson(readBytes(root.filePath(scene))).object();
        if (doc.isEmpty()) return "Cannot read "+scene;
        QSet<QString> refs;
        qint64 budget=limit;
        expand(doc,0,budget,&refs);
        if (!error.isEmpty()) return scene+" · "+error;
        for (const auto &id:refs) users[id]<<scene;
    }
    QMap<QString,int> fingerprints;
    for (const auto &path:sources(root)) {
        Entry entry;
        entry.path=path;
        entry.name=QFileInfo(path).fileName();
        QString fingerprint;
        if (path.endsWith(".picoasset",Qt::CaseInsensitive)) {
            const auto item=record(path);
            if (!error.isEmpty()) return error;
            entry.name=item["name"].toString();
            entry.kind=item["category"].toString();
            entry.id=item["assetId"].toString();
            entry.uses=users.value(entry.id);
            fingerprint=entry.id;
            auto data=item.value("data");
            if (entry.kind=="music" || entry.kind=="sound")
                fingerprint=identity(entry.kind,data.toString().section('|',1));
            if (data.isObject()) {
                auto obj=data.toObject();
                obj.remove("name");
                fingerprint=identity(entry.kind,obj);
            }
            if (entry.kind=="group") {
                QJsonValue graph;
                if (!read(entry.id,graph).isEmpty()) return error;
                for (const auto &child:dependencies.value(entry.id)) users[child]<<path;
            }
        } else {
            entry.kind=path.endsWith(".picoprefab",Qt::CaseInsensitive) ? "prefab" : "source";
            QFile file(root.filePath(path));
            QCryptographicHash hash(QCryptographicHash::Sha256);
            if (!file.open(QIODevice::ReadOnly) || !hash.addData(&file)) return "Cannot read "+path;
            fingerprint=QString::fromLatin1(hash.result().toHex());
        }
        if (fingerprints.contains(fingerprint)) entry.duplicate=entries[fingerprints.value(fingerprint)].duplicate=true;
        fingerprints[fingerprint]=entries.size();
        entries.append(entry);
    }
    for (auto &entry:entries) if (!entry.id.isEmpty()) entry.uses=users.value(entry.id);
    return error;
}

QString upgrade(const QString &manifest,const QString &folder,Library library,QString &result) {
    QString opening;
    auto error=projectOpeningScene(manifest,opening);
    if (!error.isEmpty()) return error;
    if (!projectId(manifest).isEmpty()) return "This project already uses shared assets.";
    const auto source=QFileInfo(manifest).absoluteDir();
    const QFileInfo target(folder);
    const auto parent=target.absoluteDir().canonicalPath();
    if (target.exists() || parent.isEmpty() || parent==source.canonicalPath() ||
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
        auto flow=header.value("flow").toObject();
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
        auto raw=serialize(room,library);
        const auto original=raw;
        error=store.encodeScene(raw,id,QFileInfo(path).completeBaseName());
        if (error.isEmpty()) error=writeFile(root.filePath(path),raw);
        Scene check;
        if (error.isEmpty()) error=readSceneFile(root.filePath(path),library,check);
        if (!error.isEmpty()) return path+" · "+error;
        if (serialize(check,library)!=original) return "Could not verify the upgraded scene "+path;
    }
    if (!target.dir().rename(stage.path(),target.absoluteFilePath())) return "Cannot finish the upgraded project.";
    stage.setAutoRemove(false);
    result=QDir(folder).absoluteFilePath(name);
    return {};
}
}
