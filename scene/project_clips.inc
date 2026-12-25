// Project asset operations. Included inside project_assets to share the
// validated store, atomic file publishing and recovery implementation.
namespace {
using Obj=QJsonObject;
using Arr=QJsonArray;
QString clipFamily(const logic::Node &n) {
    if(n.type!=logic::Action || n.value.startsWith("arg."))return {};
    return logic::musicClip(n.op)?"music":logic::effectClip(n.op)?"fx":"";
}
QString audioId(const logic::Node &n) { return n.id.toString(QUuid::WithoutBraces); }
QString clipKind(const QString &family) {return family=="fx"?"sound":"music";}
struct ClipRoom {
    Obj doc,links;
    logic::Graph graph;
    GameKind kind;
    bool changed=false;
};
QString clipRoom(Store &store,const Obj &doc,ClipRoom &room) {
    room.doc=doc;
    room.links=doc.value("clipLinks").toObject();
    const auto body=doc.contains("tiles")?doc.value("tiles").toObject():doc;
    room.kind=doc.contains("tiles")?GameKind::Tiles:doc.contains("arena")?GameKind::Arena:GameKind::Room;
    // Load only rules and layout. Never reserialize unrelated room data.
    Obj fields{{"rules",body.value("rules")},{"nodeLayout",doc.value("nodeLayout")}};
    auto data=QJsonDocument(fields).toJson(QJsonDocument::Compact);
    auto issue=store.decodeScene(data);
    if(!issue.isEmpty())return issue;
    fields=QJsonDocument::fromJson(data).object();
    const auto rules=fields["rules"].toArray();
    issue=validateRules(rules,room.kind);
    if(!issue.isEmpty())return issue;
    room.graph=logic::sceneGraph(fields["nodeLayout"].toArray(),rules,room.kind);
    return {};
}
}

bool hasClipLinks(const QString &path) {
    return !path.isEmpty() && !QJsonDocument::fromJson(readBytes(path)).object()["clipLinks"].toObject().isEmpty();
}

QString linkedClip(const QString &path,const QString &nodeId) {
    if(path.isEmpty() || QUuid(nodeId).isNull())return {};
    const auto doc=QJsonDocument::fromJson(readBytes(path)).object();
    return doc["clipLinks"].toObject().value(QUuid(nodeId).toString(QUuid::WithoutBraces)).toString();
}

// Bindings are project-only. Ordinary scene saves retain matching node IDs,
// drop removed uses, and never publish a local tone edit to other rooms.
QString retainClipLinks(const QString &manifest,const QString &path,const Arr &layout,QByteArray *saved) {
    if(manifest.isEmpty() || path.isEmpty())return {};
    const auto prior=QJsonDocument::fromJson(readBytes(path)).object()["clipLinks"].toObject();
    if(prior.isEmpty())return {};
    const auto registry=QJsonDocument::fromJson(readBytes(manifest)).object()["sharedClips"].toObject();
    Obj keep;
    for(const auto &n:logic::decode(layout)) {
        const auto key=audioId(n),id=prior.value(key).toString();
        if(id.isEmpty() || (!logic::musicClip(n.op) && !logic::effectClip(n.op)))continue;
        const auto entry=registry.value(id).toObject();
        const auto family=clipFamily(n);
        if(family.isEmpty() || family!=entry["family"] || !n.sharedValue.isNull() ||
           entry["asset"].toObject()["$asset"]!=identity(clipKind(family),n.value))
            return "Shared clip on node "+key+". Choose Make unique in Shared clips before editing this use.";
        keep[key]=id;
    }
    if(saved && !keep.isEmpty()) {
        auto doc=QJsonDocument::fromJson(*saved).object();
        doc["clipLinks"]=keep;
        *saved=QJsonDocument(doc).toJson();
    }
    return {};
}

QString sharedAudio(const QString &manifest,const Obj &request,Obj &reply,ClipUndo &undo) {
    const auto project=projectId(manifest);
    if(project.isEmpty() || QFileInfo(manifest).isSymLink())return "Open a shared asset project first.";
    const auto root=QFileInfo(manifest).absoluteDir();
    const auto header=QFileInfo(manifest).fileName();
    const auto operation=request.value("operation").toString("inspect");
    const bool preview=request.value("preview").toBool();
    const auto target=request.value("room").toString(),node=request.value("nodeId").toString();
    auto id=request.value("clipId").toString();
    const auto key=QUuid(node).toString(QUuid::WithoutBraces);
    Store store(root);
    QMap<QString,QByteArray> original,changed;
    original[header]=readBytes(manifest);
    auto doc=QJsonDocument::fromJson(original[header]).object();
    auto registry=doc.value("sharedClips").toObject();
    if(doc.contains("sharedClips") && !doc["sharedClips"].isObject())return "Invalid shared clip library.";
    Obj clips;
    for(const auto &uid:registry.keys()) {
        auto clip=registry.value(uid).toObject();
        const auto family=clip.value("family").toString();
        const auto content=clip["asset"].toObject()["$asset"].toString();
        QJsonValue value;
        const auto issue=store.read(content,value);
        if(QUuid(uid).isNull() || (family!="music" && family!="fx"))return "Invalid shared clip ID or family.";
        clip["clipId"]=uid;
        clip["contentId"]=content;
        clip["uses"]=Arr{};
        if(!issue.isEmpty() || !value.isString() || identity(clipKind(family),value)!=content)
            clip["issue"]="Missing or incompatible clip "+content;
        else {
            clip["clip"]=value;
            clip["name"]=value.toString().section('|',0,0);
            clip["bytes"]=value.toString().toUtf8().size();
            clip["editable"]=!audioSource(manifest,value.toString(),family=="fx").isEmpty();
        }
        clips[uid]=clip;
    }
    Store loader(root);
    QMap<QString,ClipRoom> rooms;
    Arr nodes,issues;
    QByteArray review=digest(original[header]).toLatin1();
    auto args=request;
    for(auto k:{"revision","preview","confirm","digest"})args.remove(k);
    review+=QJsonDocument(args).toJson(QJsonDocument::Compact);
    for(const auto &path:projectScenes(manifest)) {
        const auto file=root.filePath(path);
        if(QFileInfo(file).isSymLink() || relativeProjectScene(manifest,file)!=path)return "Invalid project scene path.";
        const auto bytes=readBytes(file);
        review+=path.toUtf8()+digest(bytes).toLatin1();
        const auto raw=QJsonDocument::fromJson(bytes).object();
        if(raw["assetProject"]!=project || raw["version"]!=11)continue;
        auto &room=rooms[path];
        auto issue=clipRoom(loader,raw,room);
        if(!issue.isEmpty()) {
            if(operation!="inspect")return path+" · "+issue;
            if(room.links.isEmpty())issues.append(Obj{{"room",path},{"issue",issue}});
            for(auto k:room.links.keys()) {
                const auto uid=room.links.value(k).toString();
                auto entry=clips.value(uid).toObject();
                Obj use{{"room",path},{"nodeId",k},{"clipId",uid},{"family",entry.value("family")},{"issue",issue}};
                issues.append(use);
                nodes.append(use);
                if(clips.contains(uid)) {
                    auto uses=entry["uses"].toArray();
                    uses.append(use);entry["uses"]=uses;clips[uid]=entry;
                }
            }
            continue;
        }
        auto unseen=room.links;
        for(int i=0;i<room.graph.size();++i) {
            const auto &n=room.graph[i];
            const auto family=clipFamily(n);
            if(family.isEmpty())continue;
            const auto uuid=audioId(n),uid=unseen.take(uuid).toString();
            const auto content=identity(clipKind(family),n.value);
            Obj use{{"nodeId",uuid},{"room",path},{"index",i},{"op",n.op},{"caption",logic::caption(n.op)},
                    {"family",family},{"clip",n.value},{"clipId",uid},{"contentId",content},{"localShared",!n.sharedValue.isNull()}};
            if(!uid.isEmpty()) {
                auto entry=clips.value(uid).toObject();
                if(entry["family"]!=family || entry["contentId"]!=content || entry.contains("issue")) {
                    use["issue"]="Missing or mismatched shared clip. Make unique to keep the saved tones.";
                    issues.append(use);
                }
                if(clips.contains(uid)) {
                    auto uses=entry["uses"].toArray();
                    uses.append(use);entry["uses"]=uses;clips[uid]=entry;
                }
            }
            nodes.append(use);
        }
        for(const auto &orphan:unseen.keys())issues.append(Obj{{"room",path},{"nodeId",orphan},{"issue","Missing linked node"}});
    }
    if(operation=="inspect") {
        Arr items;
        if(!id.isEmpty() && !clips.contains(id))return "Unknown shared clip ID.";
        for(const auto &uid:clips.keys()) {
            auto entry=clips.value(uid).toObject();
            if(uid==id)entry["source"]=audioSource(manifest,entry["clip"].toString(),entry["family"]=="fx");
            items.append(entry);
        }
        reply={{"clips",items},{"nodes",nodes},{"issues",issues},{"canUndo",undo.manifest==manifest && !undo.files.isEmpty()}};
        return {};
    }
    const auto token=digest(review);
    reply={{"digest",token},{"operation",operation},{"preview",preview}};
    if(!preview && (!request.value("confirm").toBool() || request.value("digest")!=token))
        return "Preview this exact change again, then supply confirm=true and its digest.";
    if(operation=="undo") {
        if(undo.manifest!=manifest || undo.files.isEmpty())return "No shared clip change to undo.";
        for(const auto &file:undo.files.keys()) {
            if(file!=header && !rooms.contains(file))return "A room moved since this change.";
            const auto backup=root.filePath(undo.backup+"/"+file);
            const auto check=undo.files[file].toObject();
            if(QFileInfo(backup).canonicalFilePath()!=backup)return "Missing clip recovery file.";
            original[file]=readBytes(root.filePath(file));
            changed[file]=readBytes(backup);
            if(digest(original[file])!=check["after"] || digest(changed[file])!=check["before"])
                return "Files changed since the clip edit. Undo cancelled.";
        }
        // A room may have been duplicated since the reviewed edit. Undo
        // must never roll back an ID still used by that independent file.
        if(changed.contains(header)) {
            const auto prior=QJsonDocument::fromJson(changed[header]).object()["sharedClips"].toObject();
            for(auto it=rooms.cbegin();it!=rooms.cend();++it)if(!changed.contains(it.key())) {
                for(auto v:it->links) {
                    const auto uid=v.toString();
                    if(prior.value(uid)!=registry.value(uid))return "A new room uses this clip. Undo cancelled.";
                }
            }
        }
    } else {
        const bool create=operation=="create",duplicate=operation=="duplicate",update=operation=="update";
        const bool linking=operation=="link",unique=operation=="unique",remove=operation=="remove";
        if(!create && !duplicate && !update && !linking && !unique && !remove)return "Unknown shared clip operation.";
        const bool select=linking || unique || (create && (!target.isEmpty() || !node.isEmpty()));
        Obj use;
        if(select) {
            for(const auto &v:nodes) {
                auto item=v.toObject();
                if(item["room"]==target && item["nodeId"]==key)use=item;
            }
            if(use.isEmpty() || QUuid(node).isNull())return "Choose a saved room and its exact Music or Sound FX node.";
            if(use["localShared"].toBool())return "Detach the scene's shared input first.";
            if(create && !use["clipId"].toString().isEmpty())return "Make this node unique before sharing it again.";
            if(linking && use["clipId"]==id)return "This node already uses that clip.";
            if(unique) {
                if(!id.isEmpty() && id!=use["clipId"])return "The selected link changed.";
                id=use["clipId"].toString();
                if(id.isEmpty())return "This node already has its own copy.";
            }
        } else if(!target.isEmpty() || !node.isEmpty())return "Choose a node only for create, link or unique.";
        if(create && !id.isEmpty())return "New shared clips receive their own ID.";
        if(!create && !unique && !clips.contains(id))return "Unknown shared clip ID.";
        const auto old=clips.value(id).toObject();
        const auto family=create?request.value("family").toString(use["family"].toString()):old["family"].toString();
        const bool fx=family=="fx";
        if(!unique && family!="music" && !fx)return "Choose music or fx.";
        if(!unique && ((select && use["family"]!=family) || (request.contains("family") && request["family"]!=family)))
            return "Choose a clip and node of the same family.";
        const auto previous=create?use["clip"].toString():old["clip"].toString();
        auto value=request.value("clip").toString(previous);
        if(!create && !update && (request.contains("clip") || request.contains("source")))return "Supply tones only for create or update.";
        if(request.contains("name")) {
            const auto name=request["name"].toString();
            if(!(create || update || duplicate) || name.contains('|'))return "Choose a valid clip name.";
            value=name+"|"+value.section('|',1);
        }
        if(update && value==previous)return "Supply a changed clip or name.";
        if(!unique && !remove && !audio_studio::audible(value))return "Choose a valid audible clip.";
        if(remove && !old["uses"].toArray().isEmpty())return "Make each linked use unique before removing the shared clip.";
        if(create || duplicate)id=QUuid::createUuidV5(QUuid(project),token.toLatin1()).toString(QUuid::WithoutBraces);
        if((create || duplicate) && registry.contains(id))return "Clip ID already exists.";
        const auto content=identity(clipKind(family),value);
        Obj source=request.value("source").toObject();
        if(create || duplicate || update) {
            if(request.contains("source") && source.isEmpty())return "Supply a valid MIDI source.";
            if(source.isEmpty() && value.section('|',1)==previous.section('|',1))source=audioSource(manifest,previous,fx);
            auto issue=storeAudioSource(manifest,value,fx,source,true);
            if(!issue.isEmpty())return issue;
            registry[id]=Obj{{"family",family},{"asset",Obj{{"$asset",content}}}};
        }
        if(remove)registry.remove(id);
        if(registry!=doc.value("sharedClips").toObject()) {
            doc["sharedClips"]=registry;
            changed[header]=QJsonDocument(doc).toJson();
            if(changed[header].size()>flow::manifestLimit)return "Shared clip library exceeds the manifest limit.";
        }
        Arr affected;
        if(select)affected.append(use);
        if(update)affected=old["uses"].toArray();
        reply["uses"]=affected;
        reply["clipId"]=id;
        reply["clip"]=unique?use["clip"]:QJsonValue(value);
        for(auto v:affected) {
            const auto item=v.toObject();
            auto &room=rooms[item["room"].toString()];
            const auto uuid=item["nodeId"].toString();
            auto &n=room.graph[item["index"].toInt()];
            if(unique)room.links.remove(uuid);
            else {
                if(item.contains("issue") || !n.sharedValue.isNull())return "Repair the affected link or make it unique first.";
                room.links[uuid]=id;
                n.value=value;
            }
            room.changed=true;
        }
        if(!preview && (create || duplicate || update)) {
            auto issue=store.save(clipKind(family),value.section('|',0,0),value);
            if(issue.isEmpty())issue=storeAudioSource(manifest,value,fx,source);
            if(!issue.isEmpty())return issue;
        }
        for(auto it=rooms.begin();it!=rooms.end();++it)if(it->changed) {
            auto &room=it.value();
            Arr rows;
            auto issue=logic::compile(room.graph,room.kind,rows);
            if(!issue.isEmpty())return issue;
            const auto file=root.filePath(it.key());
            original[it.key()]=readBytes(file);
            if(QJsonDocument::fromJson(original[it.key()]).object()!=room.doc)return "A room changed during review.";
            if(preview) {changed[it.key()]=QByteArray();continue;}
            auto bytes=QJsonDocument(Obj{{"rules",rows},{"nodeLayout",logic::encode(room.graph)}}).toJson();
            issue=store.encodeScene(bytes,project,QFileInfo(it.key()).completeBaseName());
            if(!issue.isEmpty())return issue;
            const auto fields=QJsonDocument::fromJson(bytes).object();
            room.doc["nodeLayout"]=fields["nodeLayout"];
            if(room.kind==GameKind::Tiles) {
                auto tile=room.doc["tiles"].toObject();tile["rules"]=fields["rules"];room.doc["tiles"]=tile;
            } else room.doc["rules"]=fields["rules"];
            if(room.links.isEmpty())room.doc.remove("clipLinks");else room.doc["clipLinks"]=room.links;
            changed[it.key()]=QJsonDocument(room.doc).toJson();
            if(changed[it.key()].size()>limit)return "Scene exceeds 32 MiB.";
        }
    }
    reply["files"]=Arr::fromStringList(changed.keys());
    if(changed.isEmpty())return "No change to save.";
    if(preview)return {};
    auto issue=publishFiles(root,original,changed,reply);
    if(!issue.isEmpty())return issue;
    undo={};
    if(operation!="undo") {
        undo.manifest=manifest;undo.backup=reply["backup"].toString();
        for(auto path:changed.keys())undo.files[path]=Obj{{"before",digest(original[path])},{"after",digest(changed[path])}};
    }
    return {};
}
