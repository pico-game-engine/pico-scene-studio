#pragma once
#include "prefabs.hpp"
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QSettings>
#include <QUrl>

void Editor::openRoom(const QString &path) {
    if(project.isEmpty() || path.isEmpty())return;
    const auto full=QFileInfo(project).dir().absoluteFilePath(path);
    if(relativeProjectScene(project,full)!=path || QFileInfo(full)==QFileInfo(file))return;
    if(stop->isEnabled() || projectPlayer) {
        statusBar()->showMessage("Stop Play before switching levels.",4000);return;
    }
    openScene(full,project);
}

QJsonObject Editor::explorerFlow() const {
    if(project.isEmpty())return {};
    return nodeEditor->flowEditor->document();
}

void Editor::updateRooms() {
    if(!roomsDock)return;
    explorer->load(project,file,scene,library,explorer->isVisible()?explorerFlow():QJsonObject{},isWindowModified());
}

void Editor::rememberView() {
    auto room=relativeProjectScene(project,file);
    if(room.isEmpty() || tileWorkspace || stop->isEnabled())return;
    LevelView state;
    state.map=layoutView->framing();
    for(auto *view:sceneViews)state.views<<view->framing();
    state.player=selected==-1;
    for(int i:selection)if(i>=0 && i<scene.objects.size()) {
        state.selected<<scene.objects[i].id;
        if(i==selected)state.active=scene.objects[i].id;
    }
    levelViews[room]=state;
}

void Editor::restoreView() {
    if(project.isEmpty() || tileWorkspace)return;
    auto it=levelViews.constFind(relativeProjectScene(project,file));
    if(it==levelViews.cend())return;
    QSet<int> hits;
    for(auto id:it->selected) {
        int i=scene.objectIndex(id);
        if(i>=0 && scene.objects[i].selectable())hits.insert(i);
    }
    selected=it->player?-1:hits.isEmpty()?-2:scene.objectIndex(it->active);
    if(!hits.isEmpty() && !hits.contains(selected))selected=*hits.begin();
    refreshList(hits);
    layoutView->restoreFraming(it->map);
    for(int i=0;i<sceneViews.size();++i)sceneViews[i]->restoreFraming(it->views.at(i));
}

void Editor::projectAction(QString action,QJsonObject item) {
    if(stop->isEnabled() || projectPlayer) {
        statusBar()->showMessage("Stop Play first.",5000);return;
    }
    if(action=="openFile"){openFile->trigger();return;}
    if(action=="asset"){openLibrary();return;}
    if(action=="tileAssets" && !item.contains("assetId")){showTileLibrary();return;}
    if(project.isEmpty() && (action=="create" || action=="new" || action=="addGroup")) {
        newProject(true);
        if(project.isEmpty() || action=="create")return;
        if(action=="addGroup"){explorer->newGroup();return;}
    }
    if(project.isEmpty() && !item.value("standalone").toBool())return;
    const auto room=item["room"].toString(),kind=item["kind"].toString();
    const auto root=QFileInfo(project).absoluteDir();
    const auto current=relativeProjectScene(project,file);
    auto warn=[this](QString message){statusBar()->showMessage(message,6000);};
    if(action=="new" || action=="duplicate") {
        createLevel(action=="duplicate",action=="duplicate"?room:QString(),item["group"].toString());
        return;
    }
    if(action=="close") {
        if(room==current) {
            auto tabs=explorer->openTabs();
            if(tabs.size()<2)return;
            int index=tabs.indexOf(room);
            openRoom(tabs[index?index-1:1]);
        }
        if(room!=relativeProjectScene(project,file))explorer->closeTab(room);
        return;
    }
    if(action=="opening") {
        if(projectScenes(project).contains(room) && QMessageBox::question(this,"Opening scene",
           "Set "+room+" as the opening scene? Saved Game Flow still controls playback.",
           QMessageBox::Yes|QMessageBox::Cancel,QMessageBox::Cancel)==QMessageBox::Yes) {
            openScene(root.filePath(room),project,true);
            updateRooms();
        }
        return;
    }
    if(action=="remove" && kind=="level") {
        const auto manifest=project;
        QJsonObject result;
        auto issue=removeLevel(room,true,result);
        if(issue.isEmpty() && QMessageBox::question(this,"Remove Level","Move "+room+" to .studio/recovery?",
            QMessageBox::Yes|QMessageBox::Cancel,QMessageBox::Cancel)==QMessageBox::Yes && project==manifest)
            issue=removeLevel(room,false,result);
        if(!issue.isEmpty())QMessageBox::information(this,"Remove Level",issue);
        else if(result.contains("backup"))statusBar()->showMessage("Moved to "+result["backup"].toString(),4000);
        return;
    }
    if((action=="remove" || action=="duplicateProp") && kind=="prop" && !project.isEmpty() && room!=current) {
        warn("Open the level before editing its objects.");return;
    }
    if(action=="level"){openRoom(room);return;}
    if(action=="assets") {showProjectAssets(project,item["path"].toString());return;}
    if(kind=="flow" || item.contains("flowId")) {
        const auto id=item.value("flowId").toString();
        if(!id.isEmpty() && explorerFlow().value(id).toObject()["kind"]!=item["type"]) {
            warn("Game Flow changed. Refresh Project Explorer.");return;
        }
        nodePanel->open();nodeEditor->showFlow();
        if(action=="locate")nodeEditor->flowEditor->locate(id,-1,{});
        else if(!id.isEmpty())nodeEditor->flowEditor->openItem(id);
        return;
    }
    if(kind=="prefab") {
        if(tileWorkspace || scene.arena){warn("Open a 3D room to insert a prop prefab.");return;}
        const auto path=root.filePath(item["path"].toString());
        auto assets=library;
        Scene draft=scene;
        QSet<int> added;
        auto issue=preparePrefab(path,false,draft,assets,added);
        if(!issue.isEmpty()){warn(issue);return;}
        if(QMessageBox::question(this,"Insert prefab",QString("Insert %1 props from %2 into %3?").arg(added.size())
           .arg(item["path"].toString(),current),QMessageBox::Yes|QMessageBox::Cancel,QMessageBox::Cancel)==QMessageBox::Yes) {
            if(nodeEditor->pending() || nodeEditor->cuts->pending() || nodeEditor->designerPending()){warn("Finish pending edits first.");return;}
            applyPrefab(std::move(draft),std::move(assets),added);
        }
        return;
    }
    if(item.contains("assetId")) {
        QJsonValue data;
        auto issue=project_assets::Store(root).read(item["assetId"].toString(),data);
        if(!issue.isEmpty()){warn(issue);return;}
        if(tileWorkspace && scene.tiles->beatmap.isEmpty() && item["type"]=="sprite" && data.isString())
            tileWorkspace->openLibrary(project,data.toString());
        else if(kind=="music" || kind=="sound") {
            audio->openTrack({data.toString(),kind=="sound"});audioPanel->open();
        } else if(kind=="model" && !tileWorkspace && !scene.arena) {
            Asset asset;
            if(!unpackAsset(data.toObject(),asset,issue)){warn(issue);return;}
            if(asset.terrain){showProjectAssets(project,item["path"].toString());return;}
            library.insert(asset.key(),asset);openAsset(asset.key());
        } else showProjectAssets(project,item["path"].toString());
        return;
    }
    if(!project.isEmpty()) {
        if(room.isEmpty())return;
        if(room!=current)openRoom(room);
        if(relativeProjectScene(project,file)!=room)return;
    } else if(!item["standalone"].toBool())return;
    if(kind=="level")return;
    if(kind=="adventure" && kingWorkspace){kingWorkspace->openEntry(item);return;}
    int index=item["index"].toInt(-1);
    if(kind=="composite") {
        const auto name=item["name"].toString();
        if(tileWorkspace && scene.tiles->uses.contains(name))tileWorkspace->composite(name);
        else warn("Placement changed. Refresh Project Explorer.");
        return;
    }
    if(kind=="actor") {
        if(tileWorkspace && index>=0 && index<scene.tiles->actors.size() && scene.tiles->actors[index].name==item["name"].toString())
            tileWorkspace->actors(index);
        else warn("Actor changed. Refresh Project Explorer.");
        return;
    }
    if(kind=="prop") {
        index=scene.objectIndex(QUuid(item["objectId"].toString()));
        if(index<0 || !scene.objects[index].selectable()){warn("The object is missing, locked or hidden.");return;}
        const auto &obj=scene.objects.at(index);
        if(action=="renderSprite") {
            if(!obj.terrain && library.contains(obj.asset) && library.value(obj.asset).billboard.isEmpty())
                sprites::start(this,library,{},obj.asset);
            else warn("Select a 3D mesh.");
            return;
        }
        if(action=="remove" || action=="duplicateProp") {
            if(nodeEditor->cuts->pending()){warn("Apply or cancel the cutscene draft first.");return;}
            if(action=="remove" && !obj.terrain) {
                const auto id=obj.id;
                const auto before=revision;
                if(QMessageBox::question(this,"Remove object",QString("Remove %1 (#%2) from this level? The library asset stays available.")
                     .arg(item["name"].toString()).arg(index+1),QMessageBox::Yes|QMessageBox::Cancel,QMessageBox::Cancel)!=QMessageBox::Yes)return;
                if(revision!=before || scene.objectIndex(id)!=index || !scene.objects.at(index).selectable()) {
                    warn("Object changed. Refresh Project Explorer.");return;
                }
            }
            select(index);
            if(action=="remove")remove->click();
            else if(duplicateAction->isEnabled())duplicateAction->trigger();
            else warn("Cannot duplicate this object. Check the level's object limit.");
            return;
        }
        select(index);
        if(action=="nodes") {
            if(objectNodes->isEnabled())openNodes();
            else warn("Choose a free prop to edit its nodes.");
        } else if(action=="editAsset")openAsset(scene.objects.at(index).asset,index);
        else propertiesPanel->openFromPie();
        return;
    }
    if(nodeEditor->pending() || nodeEditor->cuts->pending()){warn("Finish the pending edits before opening another clip.");return;}
    auto graph=logic::sceneGraph(scene.nodeLayout,scene.tiles?scene.tiles->rules:scene.rules,
        scene.tiles?GameKind::Tiles:scene.arena?GameKind::Arena:GameKind::Room);
    const QUuid id(item["nodeId"].toString());
    if(index<0 || index>=graph.size() || graph[index].id!=id) {
        index=-1;
        for(int i=0;i<graph.size();++i)if(graph[i].id==id){index=i;break;}
    }
    if(index<0 || graph[index].op!=item["op"].toString()) {
        warn("Rules changed. Refresh Project Explorer.");return;
    }
    nodeEditor->sync();nodePanel->open();
    if(action=="locate")nodeEditor->locateNode(index);
    else nodeEditor->openNodeEditor(index,action=="code");
}

void Editor::updateFocus(bool on) {
    if(on) {
        if(!preview->isPlaying()) {
            focusGame->setChecked(false);
            statusBar()->showMessage("Start Play Scene in this window before focusing the game.",6000);
            return;
        }
        for(auto *panel:panels) if(panel->toggleAction()->isChecked()) {
            foldedPanels<<panel->toggleAction();panel->toggleAction()->setChecked(false);
        }
        for(auto *dock:findChildren<QDockWidget*>(QString(),Qt::FindDirectChildrenOnly))
            if(dock!=previewDock && !dock->isHidden()) {folded.insert(dock);dock->hide();}
        preview->setFocus();
    } else {
        for(auto *dock:folded) dock->show();
        for(auto *action:foldedPanels) action->setChecked(true);
        folded.clear();foldedPanels.clear();
    }
}

void Editor::batchProps() {
    if(!allFreeProps() || selection.size()<2 || tileWorkspace) {
        statusBar()->showMessage("Select two or more unlocked props in Scene Objects.",5000);return;
    }
    for(int i:selection) if(scene.objects[i].terrain) {
        statusBar()->showMessage("Deselect terrain before copying prop behavior.",5000);return;
    }
    if(!applyNodes()) return;
    if(selection.size()<2 || !allFreeProps())return;
    const auto source=selection.contains(selected) ? selected : *selection.begin();
    const auto event=scene.objects[source].event;
    if(!hasBehavior(scene,scene.objects[source])) {
        statusBar()->showMessage("Select a prop with a behavior first, then extend the selection.",6000);return;
    }
    QStringList names;
    for(int i:selection) if(i!=source) names<<list->item(i+1)->text();
    QJsonObject plan;
    const auto problem=copyBehavior(source,true,&plan);
    if(!problem.isEmpty()) {blocked("Copy behavior",problem);return;}
    QMessageBox confirm(QMessageBox::Question,"Copy prop behavior",
        "Replace the behavior on "+QString::number(names.size())+" props with "+
        list->item(source+1)->text()+"? "+behaviorSummary(plan),
        QMessageBox::Ok|QMessageBox::Cancel,this);
    confirm.setDetailedText(names.join('\n')+"\n"+event.trigger+" "+event.prompt+" "+event.message+"\n"+behaviorDetails(scene,plan));
    confirm.setDefaultButton(QMessageBox::Cancel);
    if(confirm.exec()!=QMessageBox::Ok) return;
    const auto issue=copyBehavior(source,false);
    if(!issue.isEmpty()) blocked("Copy behavior",issue);
}

QString Editor::copyBehavior(int source,bool preview,QJsonObject *plan) {
    const auto &o=scene.objects.at(source);
    auto targets=selection;
    targets.remove(source);
    QJsonArray layout;
    const auto rows=ownedRules(scene,{o.id},false,&layout);
    return pasteBehavior(targets,o.event,o.id,rows,preview,layout,plan);
}

QString Editor::pasteBehavior(const QSet<int> &targets,ObjectEvent event,QUuid source,const QJsonArray &rules,bool preview,const QJsonArray &layout,QJsonObject *plan) {
    if(nodeEditor->pending() || nodeEditor->designerPending()) return "Apply or discard pending node edits first.";
    auto draft=scene;
    const auto kind=scene.arena ? GameKind::Arena : GameKind::Room;
    QSet<QUuid> replaced;
    if(event.trigger.isEmpty() && !hasPhysicalRule(rules,source)) return "Choose an interaction, contact or collision behavior.";
    if(!rules.isEmpty()) {
        auto error=validateRules(rules,kind);
        if(!error.isEmpty())return error;
        Scene part;
        part.rules=rules;
        if(source.isNull() || rules!=ownedRules(part,{source},false))
            return "Choose a behavior owned by the source prop.";
    }
    for(int i:targets) {
        if(i<0 || i>=scene.objects.size() || !scene.objects[i].selectable() || scene.objects[i].terrain ||
           scene.objects[i].placement) return "Choose an unlocked prop.";
        const auto id=scene.objects[i].id;
        replaced.insert(id);
    }
    auto problem=prepareBehavior(draft,replaced,source,rules,layout,plan);
    if(!problem.isEmpty())return problem;
    for(int i:targets) {
        auto &target=draft.objects[i].event;
        const auto id=target.id;
        target=event;
        if(!target.trigger.isEmpty())target.id=id.isEmpty()?QUuid::createUuid().toString(QUuid::WithoutBraces):id;
    }
    Scene checked;Library assets=library;QString issue=draft.checkTargets();
    if(!issue.isEmpty() || !deserialize(serialize(draft,library),assets,checked,issue)) return issue;
    if(preview) return {};
    if(stop->isEnabled()) stop->click();
    beforeEdit("copy prop behavior");
    scene=std::move(draft);refreshList(selection);edit(true);nodeEditor->reload();scanProblems();
    return {};
}

void Editor::showBudget() {
    auto &d=*new ToolForm(this);d.setObjectName("budget");d.setWindowTitle("Resource budget");d.resize(800,440);
    auto &layout=*new QVBoxLayout(&d);
    auto *hint=new QLabel("Estimated startup memory by room. Expand a room for logic and largest assets. Double-click to open it.");
    hint->setWordWrap(true);layout.addWidget(hint);
    auto &tree=d.control<QTreeWidget>();tree.setHeaderLabels({"Room and costs","Peak"});tree.setColumnWidth(0,345);
    layout.addWidget(&tree);
    const auto current=project.isEmpty()?QString():relativeProjectScene(project,file);
    auto paths=project.isEmpty()?QStringList{}:projectScenes(project);
    if(!paths.contains(current)) paths.prepend(current);
    for(const auto &path:paths) {
        Scene room;Library assets=library;QString error;
        if(path==current) room=scene;
        else error=readSceneFile(QFileInfo(project).dir().filePath(path),assets,room);
        qint64 peak=0;
        auto *row=new QTreeWidgetItem(&tree,{path.isEmpty()?"Current scene":path});
        row->setData(0,Qt::UserRole,path);
        if(!error.isEmpty() || room.tiles) new QTreeWidgetItem(row,{error.isEmpty()?"Use Check Game Compatibility for tile maps.":error});
        else {
            const auto report=resourceBudget(room,assets,&peak);
            row->setText(1,QString::number(peak/1024.,'f',1)+" KiB");
            for(const auto &line:report) new QTreeWidgetItem(row,{line.trimmed()});
        }
        row->setExpanded(path==current);
    }
    connect(&tree,&QTreeWidget::itemActivated,&d,[&](QTreeWidgetItem *row,int) {
        const auto path=(row->parent()?row->parent():row)->data(0,Qt::UserRole).toString();
        d.accept();openRoom(path);
    });
    d.present();
}
