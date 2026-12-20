#pragma once
#include "studio_icons.hpp"
#include "audio_studio.hpp"
#include <QTabWidget>

void Editor::setupRibbon(QMenu *city,QMenu *terrain,SceneRibbon::Group *workspace) {
    const auto &cmd=toolsForRibbon;
    auto *live=cmd.live;
    using R=SceneRibbon;
    using I=author::Icon;
    auto icon=[](I id){return author::icon(id);};
    auto local=[this](QString name,auto run){
        auto *action=new QAction(name,ribbon);
        connect(action,&QAction::triggered,this,run);
        return action;
    };
    auto mesh=[this,&local](QString name,auto run) {
        auto *action=local(name,run);
        meshCommands<<action;
        addAction(action);
        indexCommand(action,"Design › "+name);
        return action;
    };
    for(auto *a:{cmd.add,cmd.editAsset}){
        addAction(a);
        indexCommand(a,"Design › "+a->text());
    }
    for(auto *tool:gizmoButtons) {
        auto *action=mesh(tool->text(),[tool]{tool->click();});
        action->setIcon(tool->icon());
        action->setToolTip(tool->toolTip());
        action->setCheckable(true);action->setChecked(tool->isChecked());
        connect(tool,&QPushButton::toggled,action,&QAction::setChecked);
        connect(action,&QAction::triggered,tool,[tool,action]{action->setChecked(tool->isChecked());});
        ribbon->pinMenu(tool,action);
    }
    auto quick=[this](QAction *a,QIcon ico,int pos) {
        auto *b=new QToolButton;
        a->setIcon(ico);
        b->setDefaultAction(a);
        b->setIcon(ico);
        ribbon->quick->insertWidget(pos,b);
        auto sync=[=] {
            b->setToolTip(a->text().remove('&')+" · "+a->shortcut().toString(QKeySequence::NativeText));
            b->setIcon(ico);
        };
        sync();connect(a,&QAction::changed,b,sync);
    };
    quick(cmd.save,icon(I::Save),0);
    quick(undo,icon(I::Undo),1);
    quick(redo,icon(I::Redo),2);
    quick(dashboardAction,studio_icons::glyph(studio_icons::Mark::Home),0);
    auto *check=cmd.check;
    connect(ribbon->problems,&QToolButton::clicked,check,&QAction::trigger);
    auto *inspector=mesh("Properties ↗",[this]{inspectorPanel->open();});
    inspector->setToolTip("Open Object Properties for exact position, rotation and scale.");
    auto *logic=mesh("Object Nodes",[this]{objectNodes->click();});
    auto *resetHeading=mesh("Reset Direction",[this]{angle->setValue(0);});
    auto *player=ribbon->group(R::Design,"Player start");
    player->action(inspector);
    player->action(resetHeading);
    auto *object=ribbon->group(R::Design,"Object");
    object->action(logic,{},viewportIcon(ViewportIcon::Nodes),true);
    object->action(inspector);
    object->action(resetMenu->menuAction(),"Reset");
    meshCommands<<terrain->actions().first();
    auto *land=ribbon->group(R::Design,"Terrain");
    land->action(terrain->actions().first(),"Terrain Editor…",icon(I::Brush),true);
    auto *grid=ribbon->group(R::Design,"City");
    editGrid->setStatusTip("Select one road segment or building lot.");
    grid->action(editGrid);
    auto *arrange=ribbon->group(R::Design,"Arrange");
    for(int i=0;i<3;++i) {
        QString axis=QString("XYZ").mid(i,1);
        auto *a=alignActions.at(i),*d=distributeActions.at(i);
        a->setToolTip("Match the active prop’s "+axis+" coordinate.");
        d->setToolTip("Space prop origins evenly along "+axis+".");
        arrange->action(a,"Align "+axis);
        arrange->action(d,"Space "+axis);
    }
    groupTransform->setStatusTip("Select at least two free props.");
    arrange->action(groupTransform,"Group ↗",studio_icons::glyph(studio_icons::Mark::Group),true);
    auto *objects=ribbon->group(R::Design,"Edit");
    duplicateAction->setStatusTip("Select movable props and leave room for their copies.");
    objects->action(duplicateAction,{},icon(I::Duplicate));
    objects->action(deleteAction,{},icon(I::Delete));
    auto *visibility=ribbon->group(R::Design,"Visibility");
    for(auto key:{Visibility::Hide,Visibility::Isolate,Visibility::Lock}) {
        auto *a=visibilityActions.value(key);
        a->setStatusTip("Select a scene object first.");
        visibility->action(a,a->text().section(' ',0,0));
    }
    visibility->add(menuButton("Visibility ▾",visibilityMenu));
    auto *sceneGroup=ribbon->group(R::Design,"Scene");
    sceneGroup->action(cmd.nodes,{},viewportIcon(ViewportIcon::Nodes),true);
    sceneGroup->action(cmd.gameSettings,{},viewportIcon(ViewportIcon::Hud));
    sceneGroup->action(cmd.world);

    auto *testing=ribbon->group(R::Design,"Test");
    testing->action(cmd.game,{},icon(I::Play),true);
    testing->action(cmd.debug);
    testing->action(cmd.checkDevice,"Check Game");
    auto *assetsGroup=ribbon->group(R::Insert,"Assets");
    assetsGroup->action(cmd.add,{}, {},true);
    assetsGroup->action(cmd.editAsset);
    assetsGroup->action(cmd.generate);
    auto *gallery=new QMenu("Asset gallery",ribbon);
    auto *browse=menuButton("Gallery ▾",gallery,icon(I::Frames));
    browse->setToolTip("Place a model at the scene origin. Drag it to move it.");
    assetsGroup->add(browse,true);
    connect(gallery,&QMenu::aboutToShow,this,[this,gallery]{
        gallery->clear();
        // Reuse the library's lazily rendered thumbnails and user-defined names.
        auto *galleryAction=new QWidgetAction(gallery);
        auto *items=new QListWidget;
        items->setViewMode(QListView::IconMode);
        items->setMovement(QListView::Static);
        items->setResizeMode(QListView::Adjust);
        items->setIconSize({48,48});items->setGridSize({110,82});
        items->setFixedSize(466,260);
        for(int i=0;i<assets->count();++i) {
            auto *source=assets->item(i);
            auto key=source->data(Qt::UserRole).toString();
            auto *item=new QListWidgetItem(source->icon(),source->text().section('\n',0,0),items);
            item->setData(Qt::UserRole,key);
            item->setToolTip("Place "+item->text());
        }
        galleryAction->setDefaultWidget(items);
        gallery->addAction(galleryAction);
        auto place=[this,gallery](QListWidgetItem *item){
            if(!gallery->isVisible())return;
            auto key=item->data(Qt::UserRole).toString();
            gallery->close();
            if(!tileWorkspace && placeAsset(key,{}))ribbon->tabs->setCurrentIndex(R::Design);
        };
        connect(items,&QListWidget::itemClicked,items,place);
        connect(items,&QListWidget::itemActivated,items,place);
    });
    assetsGroup->action(cmd.favorites);
    auto *prefabs=ribbon->group(R::Insert,"Prefabs");
    for(auto *a:cmd.prefabs)prefabs->action(a);

    auto *landTools=ribbon->group(R::Terrain,"Terrain Editor");
    auto *terrainTabs=terrainPanel->editorTabs();
    QList<QAction*> terrainActions;
    for(int i=0;i<terrainTabs->count();++i) {
        auto *a=mesh(terrainTabs->tabText(i),[this,i,terrainTabs]{showTerrain();terrainTabs->setCurrentIndex(i);});
        terrainActions<<a;
        landTools->action(a,{},{},true);
    }
    auto *store=mesh("Save Terrain to Library…",[this]{terrainPanel->promptSave();});
    landTools->action(store);
    terrainActions<<store;
    auto *cityMap=ribbon->group(R::City,"Map");
    auto *placement=ribbon->group(R::City,"Placement");
    for(auto *a:city->actions())if(!a->isSeparator()) {
        meshCommands<<a;
        bool map=a->text().contains("PicoGTA");
        (map?cityMap:placement)->action(a,{},{},true);
    }
    auto *nodes=ribbon->group(R::Gameplay,"Nodes");
    nodes->action(cmd.nodes,{},viewportIcon(ViewportIcon::Nodes),true);
    nodes->action(cmd.flow,{},viewportIcon(ViewportIcon::Flow),true);
    nodes->action(cmd.library,{},viewportIcon(ViewportIcon::Library));
    nodes->action(cmd.gameSettings,{},viewportIcon(ViewportIcon::Hud));
    auto *compose=audioPanel->toggleAction();
    compose->setToolTip("Compose music and sound effects for this scene");
    nodes->action(compose,{},audio_studio::icon(),true);
    auto *designer=designerPanel->toggleAction();
    designer->setToolTip("Arrange HUD elements and panels for this scene");
    nodes->action(designer,{},studio_icons::commandIcon("UI Designer"),true);
    auto *presets=new QMenu("Presets",ribbon);
    presets->setToolTipsVisible(true);
    connect(presets,&QMenu::aboutToShow,this,[this,presets]{
        presets->clear();
        auto kind=scene.tiles?GameKind::Tiles:scene.arena?GameKind::Arena:GameKind::Room;
        const auto entries=studio_nodes::scenePresets(kind);
        auto *action=new QWidgetAction(presets);
        auto *items=new QListWidget;
        items->setIconSize({120,54});
        items->setFixedSize(445,305);
        for(const auto &p:entries) {
            auto *item=new QListWidgetItem(nodeEditor->presetPreview(p),p.name+"\n"+p.category,items);
            item->setToolTip(p.description);
            if(!p.available)item->setFlags(Qt::NoItemFlags);
        }
        action->setDefaultWidget(items);
        presets->addAction(action);
        auto insert=[this,items,presets,entries](QListWidgetItem *item){
            if(!presets->isVisible())return;
            auto p=entries.at(items->row(item));
            presets->close();
            nodePanel->open();nodeEditor->insertPreset(p);
        };
        connect(items,&QListWidget::itemClicked,items,insert);
        connect(items,&QListWidget::itemActivated,items,insert);
    });
    nodes->add(menuButton("Presets ▾",presets,icon(I::Frames)),true);
    auto *graph=ribbon->group(R::Gameplay,"Scene rules");
    for(auto *a:nodeEditor->sceneCommands)graph->action(a,a->text()=="Delete"?"Delete Nodes":QString());
    auto *validation=ribbon->group(R::Gameplay,"Validation");
    validation->action(live);
    auto *diagnostics=validation->action(check);
    auto *test=ribbon->group(R::Gameplay,"Test");
    test->action(cmd.game,{},icon(I::Play),true);
    test->action(cmd.debug);
    test->action(cmd.inspector);
    auto *playTools=ribbon->group(R::Design,"Playtest");
    playTools->action(cmd.inspector);
    playTools->action(focusGame);
    workspace->action(cmd.saveLayout);
    workspace->action(cmd.restoreLayout);
    auto *windows=ribbon->group(R::View,"Project");
    windows->action(cmd.browser);
    windows->action(roomsDock->toggleViewAction());
    windows->action(cmd.inspector);
    windows->action(problems->toggleViewAction());
    auto *checks=ribbon->group(R::Build,"Validate");
    checks->action(check);
    checks->action(cmd.budget);
    checks->action(cmd.checkDevice,"Check Game",{},true);
    auto *package=ribbon->group(R::Build,"Package");
    package->action(cmd.package,{},{},true);
    package->action(cmd.profile);
    package->action(cmd.buildApp);
    package->action(cmd.exportCpp);
    auto *device=ribbon->group(R::Build,"Device");
    device->action(cmd.install);
    device->action(cmd.output);

    syncRibbon=[=] {
        updateArrangeActions();updateVisibilityActions();
        bool single=selected>=0 && selection.size()==1;
        bool cityObject=single && scene.objects.at(selected).placement.has_value();
        bool terrainObject=single && bool(scene.objects.at(selected).terrain);
        bool inPlay=stop->isEnabled();
        playTools->showWhen(inPlay);testing->showWhen(!inPlay);
        player->showWhen(!inPlay && selected==-1);
        grid->showWhen(!inPlay && cityObject);
        land->showWhen(!inPlay && terrainObject);
        object->showWhen(!inPlay && single && !cityObject && !terrainObject);
        logic->setEnabled(objectNodes->isEnabled());
        logic->setStatusTip(objectNodes->toolTip());resetHeading->setEnabled(selected==-1);
        arrange->showWhen(!inPlay && selection.size()>=2);
        objects->showWhen(!inPlay && selected>=0);
        sceneGroup->showWhen(!inPlay && selected<0);
        visibility->showWhen(!inPlay && (!selection.isEmpty() || visibilityActions.value(Visibility::ShowAll)->isEnabled()
                                            || visibilityActions.value(Visibility::UnlockAll)->isEnabled()));
        for(auto *a:alignActions)a->setStatusTip("Select at least two free props. Exclude roads and lots.");
        for(auto *a:distributeActions)a->setStatusTip(QString("Select at least three free props. %1 selected. Exclude roads and lots.").arg(selection.size()));
        for(int i=0;i<terrainActions.size();++i) {
            auto *a=terrainActions[i];
            a->setEnabled(!scene.arena && !inPlay && (!i || terrainPanel->current()>=0));
            a->setStatusTip(inPlay?"Stop Play first.":scene.arena?"Open a 3D room.":"Generate or select terrain first.");
        }
    };
    syncRibbonHealth=[=] {
        graph->showWhen(nodeEditor->sceneRulesVisible());
        const auto issue=nodeEditor->blockingIssue();
        const int count=issues.size();
        bool blocked=!lastFailure.isEmpty() || !issue.isEmpty();
        auto *b=ribbon->problems;
        bool error=blocked || (count && !issues.first().warning);
        if(b->property("alert").toBool()!=error) {
            b->setProperty("alert",error);
            b->setStyleSheet(error?"border:1px solid #e2814b;":"");
        }
        b->setText(blocked?"Blocked":count?QString("Problems (%1)").arg(count):"Problems");
        b->setToolTip(blocked?(!issue.isEmpty()?issue:lastFailure):count?issues.first().message:"Check project and show Problems");
        diagnostics->setText(!issue.isEmpty()?"Invalid draft":nodeEditor->pending()?"Check draft":live->isChecked()?"Check · Live":"Check project");
        ribbon->updateLayout();
    };
    nodeEditor->ribbonChanged=syncRibbonHealth;
    connect(nodePanel->toggleAction(),&QAction::toggled,this,[this]{QTimer::singleShot(0,this,syncRibbonHealth);});
    connect(live,&QAction::toggled,this,syncRibbonHealth);
    syncRibbon();syncRibbonHealth();
    ribbon->finish(commandsIndex);
}
