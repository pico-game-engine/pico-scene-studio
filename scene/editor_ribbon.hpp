#pragma once
#include "studio_icons.hpp"
#include "studio_hints.hpp"
#include "audio_studio.hpp"
#include <QTabWidget>

void Editor::setupRibbon(QMenu *city,QMenu *terrain,SceneRibbon::Group *workspace) {
    const auto &cmd=toolsForRibbon;
    auto *live=cmd.live;
    using R=SceneRibbon;
    using I=author::Icon;
    auto icon=[](I id){return author::icon(id);};
    // Only a user trigger opens/closes the panel. Reflecting a layout change,
    // a tab selection or a close button must never run the entry command.
    auto bindPanel=[this](QString key,QAction *action,QAction *toggle,std::function<void()> show,
                          std::function<bool()> current={}) {
        panelShortcuts.insert(key,action);
        action->setProperty("panelToggle",true);
        action->setCheckable(true);
        auto sync=[action,toggle,current] {
            action->setChecked(toggle->isChecked() && (!current || current()));
        };
        connect(toggle,&QAction::toggled,action,sync);
        connect(action,&QAction::triggered,this,[toggle,show,sync](bool checked) {
            if(checked) show();
            else if(toggle->isChecked()) toggle->trigger();
            sync();
        });
        sync();
        return sync;
    };
    bindPanel("sprite",findChild<QAction*>("SpriteAnimator"),spriteShelf->panel->toggleAction(),[this] {
        if(spriteShelf->currentIndex()<0)newSprite();
        else spriteShelf->panel->open();
    });
    bindPanel("addAsset",cmd.add,libraryPanel->toggleAction(),[this]{openLibrary();});
    auto syncFavorites=bindPanel("favorites",cmd.favorites,libraryPanel->toggleAction(),
        [this]{openLibrary();assetBrowser->favoriteAssets();},
        [this]{return assetBrowser->showingFavorites();});
    assetBrowser->filterChanged=syncFavorites;
    // Hide the shelf without rejecting an open tool or duplicating its draft.
    auto bindTool=[this,&bindPanel](QString key,QAction *action,void (Editor::*create)()) {
        auto sync=bindPanel(key,action,toolShelf->panel->toggleAction(),[this,key,create] {
            for(int i=0;i<toolShelf->count();++i) {
                auto *form=toolShelf->form(i);
                if(form->objectName()==key) {
                    toolShelf->showForm(form);
                    return;
                }
            }
            (this->*create)();
        },[this,key] {
            const int i=toolShelf->currentIndex();
            return i>=0 && toolShelf->form(i)->objectName()==key;
        });
        connect(toolShelf,&QTabWidget::currentChanged,action,sync);
    };
    bindTool("output",cmd.output,&Editor::showBuildOutput);
    bindTool("budget",cmd.budget,&Editor::showBudget);
    bindPanel("projectBrowser",cmd.browser,roomsDock->toggleViewAction(),[this]{openProjectBrowser();});
    panelShortcuts.insert("explorer",roomsDock->toggleViewAction());
    bindTool("worldMap",cmd.world,&Editor::openWorldMap);
    panelShortcuts.insert("problems",problems->toggleViewAction());
    panelShortcuts.insert("rooms",roomsDock->toggleViewAction());

    auto *nodeToggle=nodePanel->toggleAction();
    using Page=NodeEditor::Page;
    auto syncNodes=bindPanel("nodeEditor",cmd.nodes,nodeToggle,[this]{openNodes();},
        [this]{return nodeEditor->page()==Page::Rules || nodeEditor->page()==Page::Object;});
    auto syncFlow=bindPanel("flow",cmd.flow,nodeToggle,
        [this]{nodePanel->open();nodeEditor->showFlow();nodeEditor->setFocus();},
        [this]{return nodeEditor->page()==Page::Flow;});
    auto syncLibrary=bindPanel("nodeLibrary",cmd.library,nodeToggle,
        [this]{nodePanel->open();nodeEditor->showLibrary();},[this]{return nodeEditor->libraryActive();});
    auto syncSettings=bindPanel("gameSettings",cmd.gameSettings,nodeToggle,
        [this]{nodePanel->open();nodeEditor->showSettings();},[this]{return nodeEditor->page()==Page::Settings;});

    auto local=[this](QString name,std::function<void()> run){
        auto *action=new QAction(name,ribbon);
        if(run)connect(action,&QAction::triggered,this,run);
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
            b->setToolTip(studio_hints::command(a));
            b->setIcon(ico);
        };
        sync();connect(a,&QAction::changed,b,sync);
    };
    quick(cmd.save,icon(I::Save),0);
    quick(undo,icon(I::Undo),1);
    quick(redo,icon(I::Redo),2);
    quick(dashboardAction,studio_icons::glyph(studio_icons::Mark::Home),0);
    auto *check=cmd.check;
    // These indicators keep their own live text and icons.
    auto indicator=[](QAbstractButton *button,QAction *action) {
        button->setCheckable(true);
        button->setChecked(action->isChecked());
        connect(action,&QAction::toggled,button,&QAbstractButton::setChecked);
        connect(button,&QAbstractButton::clicked,action,&QAction::trigger);
    };
    indicator(ribbon->problems,problems->toggleViewAction());
    indicator(health,problems->toggleViewAction());
    indicator(budgetIndicator,cmd.budget);
    auto *inspector=mesh("Properties ↗",nullptr);
    bindPanel("objectProperties",inspector,inspectorPanel->toggleAction(),[this]{inspectorPanel->open();});
    inspector->setToolTip("Open Object Properties for exact position, rotation and scale.");
    auto *logic=mesh("Object Nodes",nullptr);
    auto syncLogic=bindPanel("objectNodes",logic,nodeToggle,[this]{objectNodes->click();},
        [this]{return nodeEditor->page()==Page::Object;});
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
    browse->setToolTip("Click to place a model. Right-click or press Shift+F10 to edit it.");
    assetsGroup->add(browse,true);
    connect(gallery,&QMenu::aboutToShow,this,[this,gallery]{
        gallery->clear();
        // Reuse the library's lazily rendered thumbnails and user-defined names.
        auto *galleryAction=new QWidgetAction(gallery);
        auto *items=new QListWidget;
        items->setObjectName("RibbonGallery");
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
            item->setToolTip("Place "+item->text()+". Right-click or press Shift+F10 for editor shortcuts.");
        }
        galleryAction->setDefaultWidget(items);
        gallery->addAction(galleryAction);
        auto place=[this,gallery](QListWidgetItem *item){
            if(!gallery->isVisible())return;
            auto key=item->data(Qt::UserRole).toString();
            gallery->close();
            if(!tileWorkspace && placeAsset(key,{}))ribbon->tabs->setCurrentIndex(R::Design);
        };
        itemShortcuts(items,[this,gallery](auto add,auto *item) {
            const auto key=item->data(Qt::UserRole).toString();
            if(key!="terrain" && !library.value(key).terrain) {
                add("Edit Asset…",[this,gallery,key]{
                    gallery->close();
                    if(library.contains(key)) openAsset(key);
                });
                if(library.contains(key) && library.value(key).billboard.isEmpty())
                    add("Edit UVs…",[this,gallery,key]{gallery->close();openAsset(key,-1,AssetTool::UV);});
                if(library.contains(key) && library.value(key).billboard.isEmpty())
                    add("Create 2D animation…",[this,gallery,key]{
                        gallery->close();
                        if(library.contains(key))sprites::start(this,library,{},key);
                    });
                return;
            }
            // Terrain editing needs a placed instance. Never create one on right-click.
            for(int i=0;i<scene.objects.size();++i) {
                const auto &obj=scene.objects.at(i);
                if(obj.asset!=key || !obj.terrain)continue;
                add(QString("Terrain Editor… · %1 (#%2)").arg(obj.instanceName.isEmpty()?key:obj.instanceName).arg(i+1),
                    [this,gallery,key,id=obj.id]{
                        gallery->close();
                        const int index=scene.objectIndex(id);
                        if(index>=0 && scene.objects.at(index).asset==key && scene.objects.at(index).terrain)
                            openAsset(key,index);
                    });
            }
        });
        connect(items,&QListWidget::itemClicked,items,place);
        connect(items,&QListWidget::itemActivated,items,place);
    });
    assetsGroup->action(cmd.favorites);
    assetsGroup->action(findChild<QAction*>("SpriteAnimator"),"Sprite Animator",icon(I::Frames));
    auto *prefabs=ribbon->group(R::Insert,"Prefabs");
    for(auto *a:cmd.prefabs)prefabs->action(a);

    auto *landTools=ribbon->group(R::Terrain,"Terrain Editor");
    auto *terrainTabs=terrainPanel->editorTabs();
    auto *terrainToggle=terrainPanel->toggleViewAction();
    bindPanel("terrain",terrain->actions().first(),terrainToggle,[this] {
        if (scene.arena) {
            statusBar()->showMessage("Terrain editing is available in 3D rooms. Arena matches use a flat floor.",5000);
            return;
        }
        if (playView()->isPlaying() || playView()->isPaused()) changeMode(Preview::Editing);
        showTerrain();
    });
    QList<QAction*> terrainActions;
    for(int i=0;i<terrainTabs->count();++i) {
        auto *a=mesh(terrainTabs->tabText(i),nullptr);
        auto sync=bindPanel("terrain."+terrainTabs->tabText(i),a,terrainToggle,
            [this,i,terrainTabs]{showTerrain();terrainTabs->setCurrentIndex(i);},
            [terrainTabs,i]{return terrainTabs->currentIndex()==i;});
        connect(terrainTabs,&QTabWidget::currentChanged,a,sync);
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
    auto gameplay=[this,&local](QString name,QString tip,auto run){
        auto *action=local(name,run);
        action->setToolTip(tip);
        addAction(action);
        indexCommand(action,"Gameplay › "+name);
        return action;
    };
    auto *nodes=ribbon->group(R::Gameplay,"Logic");
    nodes->action(cmd.nodes,{},viewportIcon(ViewportIcon::Nodes),true);
    auto *cutscene=cutscenePanel->toggleAction();
    cutscene->setToolTip("Show or hide the cutscene timeline. Hiding pauses the preview and keeps edits.");
    nodes->action(cutscene,{},{},true);
    nodes->action(cmd.library,{},viewportIcon(ViewportIcon::Library));
    auto *sound=ribbon->group(R::Gameplay,"Audio");
    auto *compose=audioPanel->toggleAction();
    compose->setToolTip("Compose music and sound effects for this scene");
    sound->action(compose,{},audio_studio::icon(),true);
    QList<std::function<void()>> syncAudio;
    for(bool fx:{false,true}) {
        auto *action=gameplay(fx?"Sound FX":"Music",fx?"Open Sound FX in Audio Studio.":"Open Music in Audio Studio.",
            nullptr);
        syncAudio<<bindPanel(fx?"fx":"music",action,compose,
            [this,fx]{audioPanel->open();audio->selectTab(fx);},[this,fx]{return !audio->midiActive() && !audio->arrangementActive() && audio->effectTab()==fx;});
        sound->action(action);
    }
    auto *midi=gameplay("MIDI…","Open the MIDI recorder in Audio Studio for the current draft.",nullptr);
    syncAudio<<bindPanel("midi",midi,compose,[this]{audioPanel->open();audio->editSequence(false);},
                        [this]{return audio->midiActive();});
    auto *arranger=gameplay("Arrange…","Arrange the current draft or full MIDI take on a song timeline.",nullptr);
    syncAudio<<bindPanel("arrange",arranger,compose,[this]{audioPanel->open();audio->editArrangement();},
                        [this]{return audio->arrangementActive();});
    audio->tabChanged=[this,syncAudio]{
        for(auto &sync:syncAudio) sync();
        if(audio->midiActive()) QTimer::singleShot(0,audio,[this]{
            if(!audio->midiActive() || !audioPanel->isVisible()) return;
            const int height=audio->minimumSizeHint().height()+52;
            if(audioPanel->height()<height) audioPanel->restoreDockExtent({audioPanel->width(),height});
        });
    };
    auto *tracker=gameplay("Tracker…","Import a tracker module into the active Music or Sound FX draft.",
        [this]{audioPanel->open();audio->editSequence(true);});
    tracker->setEnabled(studio_tracker::available());
    tracker->setStatusTip("Requires libopenmpt.");
    sound->action(midi);sound->action(arranger);sound->action(tracker);
    auto *ui=ribbon->group(R::Gameplay,"Interface");
    auto *designer=designerPanel->toggleAction();
    designer->setToolTip("Arrange HUD elements and panels for this scene");
    ui->action(designer,{},studio_icons::commandIcon("UI Designer"),true);
    auto *type=nodeEditor->interfaceDesigner()->findChild<QComboBox*>("LayerType");
    auto *hud=gameplay("HUD","Open UI Designer with Health bar ready to add.",nullptr);
    auto *panelsAction=gameplay("Panels","Open UI Designer with Menu ready to add.",nullptr);
    for(auto *action:{hud,panelsAction}) {
        const bool menu=action==panelsAction;
        auto sync=bindPanel(menu?"menu":"hud",action,designer,
            [this,menu]{designerPanel->open();nodeEditor->chooseLayerType(menu);},
            [type,menu]{return type->currentData()==(menu?"menu":"hud");});
        connect(type,&QComboBox::currentIndexChanged,action,sync);
        ui->action(action);
    }
    auto *graph=ribbon->group(R::Gameplay,"Nodes");
    for(auto *menu:{nodeEditor->addNodeMenu,nodeEditor->subgraphsMenu}) {
        // Keep the original menu action shared with the Node Editor toolbar.
        auto *action=menu->menuAction();
        action->setToolTip(menu==nodeEditor->addNodeMenu?
            "Add a node to the current scene rules.":"Create, extract or edit reusable logic.");
        addAction(action);
        indexCommand(action,"Gameplay › "+menu->title());
        connect(menu,&QMenu::aboutToShow,this,[this]{
            if(!nodeEditor->sceneRulesVisible()) {
                nodePanel->open();
                nodeEditor->showSceneRules();
            }
        });
        connect(action,&QAction::triggered,this,[this,menu]{
            // Toolbar buttons already position the popup. Only palette and
            // shortcut dispatch need to open it themselves.
            if(!menu->isVisible()) menu->popup(ribbon->mapToGlobal(QPoint(8,ribbon->height())));
        });
        graph->action(action);
    }
    auto *rules=ribbon->group(R::Gameplay,"Scene rules");
    for(auto *a:nodeEditor->sceneCommands) {
        if(a->text()=="Add Action")indexCommand(a,"Gameplay › Add Action");
        rules->action(a,a->text()=="Delete"?"Delete Nodes":QString());
    }
    auto *game=ribbon->group(R::Gameplay,"Game");
    game->action(cmd.flow,{},viewportIcon(ViewportIcon::Flow));
    game->action(cmd.gameSettings,{},viewportIcon(ViewportIcon::Hud));
    auto *sprites=gameplay("Game and sprites…","Edit the win condition, objective and sprites.",
        [this]{if(tileWorkspace)tileWorkspace->settings();});
    game->action(sprites);
    auto *tileAssets=gameplay("Asset Library","Pick a 2D tile to paint. Click it again or press Esc to deselect.",nullptr);
    bindTool("tileAssets",tileAssets,&Editor::showTileLibrary);
    game->action(tileAssets);
    auto *beatmap=gameplay("Beatmap…","Draw four or seven lanes, import MIDI or practice a bar.",
        [this]{if(tileWorkspace)tileWorkspace->beatmap();});
    game->action(beatmap,{},studio_icons::commandIcon("Music"));
    auto *actorMenu=new QMenu("Actors",ribbon);
    connect(actorMenu,&QMenu::aboutToShow,this,[this,actorMenu]{
        if(tileWorkspace)tileWorkspace->populateActors(actorMenu);
    });
    auto *actors=gameplay("Actors","Create a tile actor or choose an actor to edit.",
        [this,actorMenu]{if(tileWorkspace)actorMenu->popup(ribbon->mapToGlobal(QPoint(8,ribbon->height())));});
    actors->setMenu(actorMenu);
    game->action(actors);
    // Tile Map shares the same actions with Gameplay, the command palette and the pie.
    auto *paint=ribbon->group(R::TileMap,"Brushes");
    auto *layers=ribbon->group(R::TileMap,"Layers");
    auto *art=ribbon->group(R::TileMap,"Tiles");
    auto *tileGameGroup=ribbon->group(R::TileMap,"Game");
    auto *viewMap=ribbon->group(R::TileMap,"View");
    tileCommands.sprites=sprites;
    tileCommands.actors=actors;
    tileCommands.assets=tileAssets;
    actors->setCheckable(true);
    auto *pit=tileCommands.group->actions().last();
    auto mapCommands=tileCommands.group->actions();
    mapCommands<<tileCommands.clear<<tileCommands.display;
    for(auto *action:mapCommands) {
        addAction(action);
        indexCommand(action,(action==pit?"Gameplay › ":"Tile Map › ")+action->text());
    }
    for(auto *action:tileCommands.group->actions()) {
        auto *button=paint->action(action,{},action->icon());
        if(action==pit) {
            button->setObjectName("TilePit");
            button->setMenu(tileCommands.pits);
            button->setPopupMode(QToolButton::MenuButtonPopup);
        }
    }
    paint->action(tileCommands.clear,{},tileCommands.clear->icon());
    layers->addSelector(tileCommands.layers);
    layers->addSelector(tileCommands.tiles);
    art->action(tileAssets,{},{},true)->setObjectName("TileLibraryButton");
    tileGameGroup->action(actors)->setObjectName("TileActors");
    tileGameGroup->action(sprites,{},studio_icons::glyph(studio_icons::Mark::Settings));
    tileGameGroup->action(beatmap,{},studio_icons::commandIcon("Music"));
    viewMap->action(tileCommands.display,{},{},true)->setObjectName("TileDisplay");
    connect(tileCommands.display,&QAction::triggered,this,[this]{
        tileCommands.display->menu()->popup(ribbon->mapToGlobal(QPoint(8,ribbon->height())));
    });
    game->action(pit);
    auto *sceneRules=gameplay("Scene rules","Open the scene graph in Node Editor.",nullptr);
    auto syncRules=bindPanel("sceneRules",sceneRules,nodeToggle,
        [this]{nodePanel->open();nodeEditor->showSceneRules();},[this]{return nodeEditor->page()==Page::Rules;});
    game->action(sceneRules,{},viewportIcon(ViewportIcon::Nodes));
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
    auto *presetButton=menuButton("Presets ▾",presets,icon(I::Frames));
    presetButton->setToolTip("Preview and insert a group of scene rules.");
    nodes->add(presetButton);
    auto *validation=ribbon->group(R::Gameplay,"Validation");
    validation->action(live);
    auto *diagnostics=validation->action(check);
    auto *test=ribbon->group(R::Gameplay,"Test");
    test->action(cmd.game,{},icon(I::Play),true);
    test->action(cmd.debug);
    test->action(cmd.inspector);
    auto *graphView=ribbon->group(R::Gameplay,"Graph view");
    for(auto *action:{nodeEditor->expandGraph,nodeEditor->minimap,nodeEditor->snapNodes,nodeEditor->gridSpacing}) {
        indexCommand(action,"Gameplay › "+action->text());
        graphView->action(action);
    }
    connect(nodeEditor->minimap,&QAction::triggered,this,[this]{
        if(!nodeEditor->sceneRulesVisible()) {nodePanel->open();nodeEditor->showSceneRules();}
    });
    auto *playTools=ribbon->group(R::Design,"Playtest");
    playTools->action(cmd.inspector);
    playTools->action(focusGame);
    workspace->action(cmd.saveLayout);
    workspace->action(cmd.restoreLayout);
    auto *windows=ribbon->group(R::View,"Project");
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
        bool tiles=scene.tiles.has_value();
        bool room=!tiles && !scene.arena;
        const bool map=tiles && scene.tiles->beatmap.isEmpty();
        layers->showWhen(map);
        if(tileAssets->isVisible()!=map) {
            for(auto *action:mapCommands)action->setVisible(map);
            tileAssets->setVisible(map);
            ribbon->updatePins();
        }
        if(sprites->isVisible()!=tiles || panelsAction->isVisible()!=room) {
            sprites->setVisible(tiles);beatmap->setVisible(tiles);
            actors->setVisible(tiles);
            panelsAction->setVisible(room);
            ribbon->updatePins();
        }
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
        syncNodes();syncFlow();syncLibrary();syncSettings();syncLogic();syncRules();
        graph->showWhen(nodeEditor->sceneRulesVisible());
        rules->showWhen(nodeEditor->sceneRulesVisible());
        graphView->showWhen(nodeEditor->sceneRulesVisible());
        cutscene->setEnabled(!scene.arena && !stop->isEnabled());
        cutscene->setStatusTip(scene.arena?"Cutscenes are available in rooms and tile games.":stop->isEnabled()?"Stop Play to edit cutscenes.":"");
        beatmap->setEnabled(!stop->isEnabled());
        actors->setEnabled(!stop->isEnabled() && (!scene.tiles || scene.tiles->beatmap.isEmpty()));
        for(auto *action:mapCommands)if(action!=tileCommands.clear)action->setEnabled(actors->isEnabled());
        tileAssets->setEnabled(actors->isEnabled());
        sprites->setEnabled(!stop->isEnabled());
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
    // Adventure shares the header, level strip, Build tab and command index.
    using M=studio_icons::Mark;
    auto roomTool=[this](R::Group *group,QString name,QString hint,QIcon icon,bool primary=false,
                         std::function<void(king::Workspace*)> run={}) {
        auto *a=new QAction(icon,name,this);
        a->setToolTip(hint);
        a->setCheckable(!run);
        a->setVisible(false);
        addAction(a);
        adventureCommands<<a;
        indexCommand(a,"Adventure › "+name);
        connect(a,&QAction::triggered,this,[this,name,run]{
            if(!kingWorkspace)return;
            if(run)run(kingWorkspace);
            else kingWorkspace->tool(name);
        });
        group->action(a,{},icon,primary);
    };
    auto *room=ribbon->group(R::Adventure,"Room");
    roomTool(room,"Select","Select or drag a sprite or marker. Right-click for editing. Escape cancels a drag.",viewportIcon(ViewportIcon::Box),true);
    room->action(backgroundAction,"Background",icon(I::Texture));
    roomTool(room,"Paint background","Paint this room in Sprite Animator.",icon(I::ImageSave),false,
             [](auto *work){work->paintBackground();});
    roomTool(room,"Motion","Bind character clips, set speed and facing, draw paths and extend walkable ground.",icon(I::Motion));
    roomTool(room,"Walk Area","Drag the top or bottom edge, or drag Start.",studio_icons::glyph(M::Floor));
    auto *place=ribbon->group(R::Adventure,"Place");
    roomTool(place,"Character","Choose a character and drag it into the room.",icon(I::Motion));
    roomTool(place,"Object","Choose an object or import a PNG and place it in the room.",studio_icons::glyph(M::Gem));
    auto *interact=ribbon->group(R::Adventure,"Interactions");
    roomTool(interact,"Hotspot","Click in the room to add an interaction.",studio_icons::glyph(M::Flag),true);
    roomTool(interact,"Look","Click to add scenery the player can examine.",studio_icons::glyph(M::Eye));
    roomTool(interact,"Exit","Click to add a door to another room or complete this level.",studio_icons::glyph(M::Return));
    auto *spritesGroup=ribbon->group(R::Adventure,"Sprites");
    spritesGroup->action(findChild<QAction*>("SpriteAnimator"),"Sprite Animator",icon(I::Frames),true);
    roomTool(spritesGroup,"Player animation","Draw or edit this room’s player poses.",icon(I::Billboard),false,
             [](auto *work){work->editSprite(true);});
    QPixmap letter(24,24);
    letter.fill(Qt::transparent);
    {
        QPainter ink(&letter);
        int y=2;
        for(int bits:{14,17,17,31,17,17,17}) {
            for(int x=0;x<5;++x)if(bits&(16>>x))ink.fillRect(4+x*3,y,3,3,Qt::white);
            y+=3;
        }
    }
    roomTool(spritesGroup,"Bitmap Font Designer","Design project dialogue letters and preview them over this room.",editorToolIcon(letter),false,
             [](auto *work){work->designFont();});
    roomTool(spritesGroup,"Shared sprites","Create, place and edit reusable animations across rooms.",studio_icons::glyph(M::Group),false,
             [](auto *work){work->sharedSprites();});
    auto *roomLogic=ribbon->group(R::Adventure,"Logic");
    roomLogic->action(cmd.nodes,"Node Editor",{},true);
    roomLogic->action(cmd.library,"Node Library");
    roomLogic->action(cmd.flow,"Game Flow");
    roomLogic->action(cutscene,"Cutscene Editor");
    auto *testGame=ribbon->group(R::Adventure,"Test");
    testGame->action(cmd.game,"Play Game",icon(I::Play),true);
    testGame->action(cmd.debug);
    testGame->action(cmd.inspector);
    ribbon->finish(commandsIndex);
}
