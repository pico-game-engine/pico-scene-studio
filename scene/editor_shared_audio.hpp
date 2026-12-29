QString Editor::clipCommand(const QJsonObject &request,QJsonObject &reply) {
    const auto op=request.value("operation").toString("inspect");
    if(op=="inspect")return project_assets::sharedAudio(project,request,reply,clipUndo);
    if(request.value("revision").toInt(-1)!=revision)return "Supply the current editor revision.";
    if(project.isEmpty() || recovered || stop->isEnabled() || projectPlayer || isWindowModified() ||
       nodeEditor->pending() || nodeEditor->designerPending() || nodeEditor->flowEditor->pending())
        return "Stop Play and save scene and editor drafts before changing shared clips or switching rooms.";
    if(auto *tab=pendingRoomTool())return "Apply or cancel "+tab->windowTitle()+" before reloading rooms.";
    const bool locate=op=="locate";
    auto issue=project_assets::sharedAudio(project,locate?QJsonObject{}:request,reply,clipUndo);
    if(!issue.isEmpty())return issue;
    const auto current=relativeProjectScene(project,file);
    if(locate) {
        if(request.contains("preview") || request.contains("confirm"))return "Locate opens a saved node directly. Use inspect to review nodes.";
        const auto room=request.value("room").toString();
        const auto id=QUuid(request.value("nodeId").toString());
        QJsonObject use;
        for(auto v:reply["nodes"].toArray()) {
            const auto row=v.toObject();
            if(row["room"]==room && QUuid(row["nodeId"].toString())==id)use=row;
        }
        if(id.isNull() || !use.contains("index"))return "Choose an available saved audio node.";
        reply=use;
        if(room==current) {
            const auto graph=logic::sceneGraph(scene.nodeLayout,scene.tiles?scene.tiles->rules:scene.rules,
                scene.tiles?GameKind::Tiles:scene.arena?GameKind::Arena:GameKind::Room);
            const int index=use["index"].toInt(-1);
            if(index<0 || index>=graph.size() || graph[index].id!=id)
                return "The saved graph has changed. Reopen this room before locating the node.";
        } else {
            const auto path=QFileInfo(project).absoluteDir().filePath(room);
            auto assets=library;
            Scene next;
            issue=readSceneFile(path,assets,next);
            if(!issue.isEmpty())return issue;
            library=std::move(assets);
            refreshAssets();
            setDocument(std::move(next),path,project);
        }
        nodePanel->open();
        nodeEditor->showSceneRules();
        nodeEditor->locateNode(use["index"].toInt());
    } else if(!request["preview"].toBool()) {
        if(reply["files"].toArray().contains(current)) {
            Scene level;
            auto assets=library;
            issue=readSceneFile(file,assets,level);
            if(!issue.isEmpty())return "Saved. Reload failed. "+issue;
            library=std::move(assets);
            refreshAssets();
            setDocument(std::move(level),file,project);
        } else ++revision;
        audio->reloadLibrary();
    }
    return {};
}

void Editor::showSharedClips(audio_studio::Clip clip,QJsonObject source) {
    const auto id=QUuid(clip.target);
    project_assets::sharedAudioDialog(this,[this,original=project](QJsonObject request,QJsonObject &reply)->QString {
        if(project!=original)return "The project changed. Reopen Shared clips.";
        const auto op=request.value("operation").toString();
        if(op=="previewTone" || op=="editTone") {
            audio_studio::Clip track{request["clip"].toString(),request["family"]=="fx"};
            if(op=="previewTone")audio->previewClip(track);
            else {
                currentClipId=request["clipId"].toString();
                audio->finishNode();
                audio->openTrack(track);
                audioPanel->open();
            }
            return {};
        }
        request["revision"]=revision;
        return clipCommand(request,reply);
    },relativeProjectScene(project,file),id.isNull()?QString():id.toString(QUuid::WithoutBraces),
        id.isNull()?currentClipId:project_assets::linkedClip(file,clip.target),clip.value,clip.effect,source);
}
