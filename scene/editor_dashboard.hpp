#pragma once

// The dashboard reads the same reachable world as Play Game and the exporter.
// It never applies an editor draft just to measure progress.
void Editor::openDashboard() {
    using namespace dashboard;
    if(dashboardView && dashboardView->isVisible()) { dashboardView->leave(); return; }
    if(stop->isEnabled()) {
        statusBar()->showMessage("Stop Play to open the Project Dashboard.",4000);
        return;
    }
    dashboardView=new Workspace(this,dashboardModel(true));
}

dashboard::Model Editor::dashboardModel(bool capture) {
    using namespace dashboard;
    const bool game=!project.isEmpty(), tiles=scene.tiles.has_value();
    const bool adventure=kingWorkspace!=nullptr;
    const bool beat=tiles && !scene.tiles->beatmap.isEmpty();
    const bool emptyBeat=beat && scene.tiles->beatmap["notes"].toArray().isEmpty();
    Run chart=[this]{if(tileWorkspace)tileWorkspace->beatmap();};
    const auto &cmd=toolsForRibbon;
    const auto info=projectInfo(project);
    const auto target=GameTarget::read(info);
    const auto current=game ? relativeProjectScene(project,file) : QFileInfo(file).fileName();
    const auto all=game ? projectScenes(project) : QStringList{};
    const auto title=info["title"].toString();
    const auto filename=QFileInfo(project).completeBaseName();
    Model m;
    m.title=game ? (title.isEmpty() ? filename : title) : "Start a game";
    m.subtitle=game ? QStringList{adventure ? "2D adventure" : beat ? "Rhythm game" : tiles ? "2D tile game" : scene.arena ? "3D arena" : "3D game",
        QFileInfo(project).fileName(),info["version"].toString(),info["author"].toString()}.filter(QRegularExpression(".+")).join("   ·   ")
        : "Start empty, copy an example or open a project.";
    m.scene=current.isEmpty() ? "Untitled scene" : current;
    m.target=target.automatic ? "Automatic" : "Fixed screen";
    m.screen=target.display.label();
    QWidget *view=kingWorkspace ? static_cast<QWidget*>(kingWorkspace) : tileWorkspace ? static_cast<QWidget*>(tileWorkspace) :
        preview->isVisible() ? static_cast<QWidget*>(preview) : static_cast<QWidget*>(layoutView);
    if(capture && view->isVisible()) m.preview=view->grab();
    if(adventure) m.mapSize="320 × 240 room";
    else if(beat)m.mapSize=rhythm::summary(*scene.tiles);
    else if(tiles) m.mapSize=QString("%1 × %2 tiles  ·  %3 gems").arg(scene.tiles->rows.value(0).size())
                        .arg(scene.tiles->rows.size()).arg(scene.tiles->gemCount());
    else resourceBudget(scene,library,&m.peak);

    auto route=[](QAction *action)->Run {return [action]{action->trigger();};};
    auto playScene=route(togglePlayAction);
    auto rules=[this]{openNodes();nodeEditor->showSceneRules();};
    auto music=[this]{audioPanel->open();};
    auto design=[this]{designerPanel->open();};
    Run browser=[this]{openProjectBrowser();};
    Run world=[this]{openWorldMap();};
    auto flow=[this]{nodePanel->open();nodeEditor->showFlow();nodeEditor->setFocus();};
    auto setup=route(projectSettings);
    auto output=[this]{showBuildOutput();};
    auto assets=projectAssetsAction->isEnabled()?route(projectAssetsAction):route(upgradeAction);
    auto playProject=route(cmd.game);

    const auto saveState=isWindowModified() || nodeEditor->pending();
    m.saveState=saveState ? "Unsaved changes · Save scene and flow" :
        file.isEmpty() ? "Unsaved scene" : "Scene saved";
    m.save=route(cmd.save);
    m.check=route(cmd.checkDevice);
    m.package=route(cmd.package);
    m.budget=[this]{showBudget();};
    if(game) {m.settings=setup; m.play=playProject;}
    const Task create{"New Game…","Start an empty 3D, tile or point and click game.",route(startGame)};
    const Task examples{"Examples…","Make an editable copy of a sample game.",route(exampleGames)};
    const Task open{"Open…","Continue a .picoproject or open a single scene.",route(openFile)};
    const Task edit{adventure ? "Room canvas" : beat ? "Rhythm canvas" : tiles ? "Tile Map" : "Scene Editor", "Return to "+m.scene+".", [this]{
        if(kingWorkspace){kingWorkspace->tool("Select");return;}
        ribbon->tabs->setCurrentIndex(SceneRibbon::Design);
        if(tileWorkspace) tileWorkspace->setFocus(); else preview->setFocus();
    }};
    const Task convert{"Create Project from Current Scene…","Keep the current scene and add project tools.",[this]{newProject(true);}};
    const Task settings{"Project Settings…","Change title, author, version, board and display.",setup};
    const Task viewFlow{"Game Flow","Connect the start menu, levels, retries and credits.",flow};
    const Task audioTask{"Audio Studio","Compose music and sound effects, then add them to the scene.",music};
    const Task interfaceTask{"UI Designer","Lay out the HUD, dialogue and inventory panels.",design};
    const Task sceneTask{"Scene rules","Edit triggers, conditions and actions in the Node Editor.",rules};
    const Task checkTask{"Check Game Compatibility","Build in memory and inspect the report.   F8",m.check};
    const Task budgetTask{"Resource budget","Compare estimated startup memory across rooms.",m.budget};
    const Task saveTask{"Save scene and flow","Save applied changes and valid node drafts.   Ctrl+S",m.save};
    const Task playTask{"Play Game","Start from Game Start or the opening scene.   F9",playProject};
    const Task packageTask{"Package Game…","Create a player ZIP with the Picoware app and instructions.",m.package};
    const Task archive{"Archive Project…","Save an editable ZIP with scenes and project assets.",[this]{archiveProject();}};
    const Task outputTask{"Build Output","Review the last result or open its output folder.",output};

    Library content=library;
    PlayWorld loaded;
    QString error;
    if(game) error=flow::load(project,file,scene,content,loaded,nodeEditor->flowEditor->draft());
    const bool linked=game && error.isEmpty();
    if(!linked) {
        loaded={};
        loaded.rooms.insert(current,scene);
    }
    if(error.isEmpty()) error=checkPlayerStarts(loaded,content,true);
    QSet<QString> models,tracks,effects;
    bool end=false,menu=false,credits=false,chime=false;
    QString goalIssue;
    int objects=0,ruleCount=0;
    for(const auto &room:std::as_const(loaded.rooms)) {
        if(room.tiles) {
            const auto check=room.tiles->check(room.tiles->rules);
            if(error.isEmpty()) error=check.error;
            if(!check.error.isEmpty()) goalIssue=check.error;
            else if(goalIssue.isEmpty()) goalIssue=check.warning;
        }
        end|=room.arena.has_value() || (room.tiles && (!room.tiles->beatmap.isEmpty() ?
            !room.tiles->beatmap["notes"].toArray().isEmpty() : !room.tiles->rulesGoal && room.tiles->gemCount()>0));
        chime|=room.tiles && room.tiles->sound;
        for(const auto &obj:room.objects) {
            ++objects;
            models.insert(obj.asset);
            if(!obj.event.trigger.isEmpty()) {
                ++ruleCount;
                end|=obj.event.finish;
                chime|=obj.event.sound;
            }
        }
        const auto &rows=room.tiles ? room.tiles->rules : room.rules;
        ruleCount+=rows.size();
        for(auto item:rows) {
            const auto rule=item.toArray();
            for(int i=3;i+1<rule.size();i+=2) {
                const auto op=rule[i].toString();
                if(op=="music" || op=="musicOnce" || op=="queueMusic") tracks.insert(rule[i+1].toString());
                if(op=="sound" || op=="soundIdle") effects.insert(rule[i+1].toString());
                chime|=op=="chime";
                end|=op=="finish";
            }
        }
    }
    for(auto node:loaded.flow) {
        menu|=node.toObject()["kind"]=="menu";
        credits|=node.toObject()["kind"]=="credits";
    }
    auto count=[&](QString name,int n){m.counts.append({name,QString::number(n)});};
    QJsonObject goal;
    int connected=loaded.rooms.size();
    if(game && (adventure || !loaded.adventureManifest.isEmpty())) {
        auto stats=king::overview(project,scene.adventure,loaded.rooms.keys()+loaded.sets.keys());
        goal=stats["goal"].toObject();
        connected=stats["connected"].toInt();
        ruleCount+=stats["actions"].toInt();
        objects+=stats["sprites"].toInt();
        end|=stats["completions"].toInt()>0;
        count("Scenery comments",stats["comments"].toInt());
    }
    count(linked?"Connected levels":"Current scene",connected);
    if(!tiles) count(adventure?"Sprites and objects":"Objects",objects);
    if(!adventure && !tiles) count("Unique models",models.size());
    count(adventure?"Actions and rules":"Rules and events",ruleCount);
    if(!adventure) {
        count("Music loops",tracks.size());
        count("Sound effects",effects.size()+int(chime));
    }

    const bool checked=checkRevision==revision && error.isEmpty();
    const bool packaged=packageRevision==revision && QFileInfo(packagePath).isFile() && error.isEmpty();
    Run revealPackage=[path=packagePath]{
        QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(path).absolutePath()));
    };
    if(game) {
        const int omitted=all.size()-connected;
        Page home{"Overview",Mark::Home,"Project progress",
            !error.isEmpty() ? error : nodeEditor->pending() ?
            "Scene counts reflect applied rules. Save your changes before release." :
            omitted>0 ? QString("%1 saved level(s) outside the game path. Review World before publishing.").arg(omitted) :
            "Choose a step to open its editor. Optional items are excluded from progress.",{
            {"Project created",filename+".picoproject",browser,Done},
            {"Target screen",target.display.label()+(target.automatic ? " preview" : ""),setup,Done},
            {"Levels and player start",!error.isEmpty() ? "Review the issue above." :
                QString("%1 of %2 saved levels connected").arg(connected).arg(all.size()),
                !error.isEmpty() ? route(cmd.check) : omitted>0 ? Run(flow) : browser,
                !error.isEmpty() || omitted>0 ? Attention : Done},
            {"Victory condition",!goalIssue.isEmpty() ? goalIssue : emptyBeat ? "Draw notes to make this stage playable." :
                beat ? scene.tiles->goalText()+"." : end ? "Finish action or built-in goal found." : "Choose how the player wins.",
                beat ? chart : Run(rules),!goalIssue.isEmpty() ? Attention : emptyBeat ? Pending : end ? Done : Pending},
            {"Main menu",menu ? "Menu connected in Game Flow." : "Optional · Add Title Menu Setup in Game Flow.",flow,menu ? Included : Optional},
            {"Music and sound",tracks.isEmpty() ? (chime || !effects.isEmpty() ? "Sound effects enabled · Music optional" : "Optional · Compose a loop or sound effect.") :
                QString("Music loops in gameplay · %1").arg(tracks.size()),music,!tracks.isEmpty() || !effects.isEmpty() || chime ? Included : Optional},
            {"Compatibility check",checked ? "Passed for this revision." : "Check the current game before sharing.",m.check,checked ? Done : Pending},
            {"Player package",packaged ? QFileInfo(packagePath).fileName() : "Create the playable ZIP.",packaged ? revealPackage : m.package,packaged ? Done : Pending}
        }};
        if(adventure) {
            home.tasks.removeAt(5); // No scene audio controls in the adventure player.
            if(omitted<=0 && error.isEmpty())home.tasks[2].run=[this]{kingWorkspace->tool("Walk Area");};
            if(!goal.isEmpty())home.tasks[3].run=[this,goal]{
                auto path=goal["path"].toString();
                if(relativeProjectScene(project,file)!=path)openRoom(path);
                if(kingWorkspace && relativeProjectScene(project,file)==path)kingWorkspace->openEntry(goal);
            };
            home.tasks[3].detail=end?"Complete level action found.":"Add Complete level in the Node Editor.";
        }
        m.pages.append(home);
    } else {
        m.pages.append({"Overview",Mark::Home,"Choose a starting point",
            "A project keeps levels, Game Flow, audio and shared assets together.",{create,examples,open,convert,edit}});
    }
    Page projectPage{"Project",Mark::Settings,"Project","Set the game identity and target screen.",{}};
    if(game) projectPage.tasks<<settings<<saveTask;
    else projectPage.tasks<<convert;
    projectPage.tasks<<create<<examples<<open;
    if(game) projectPage.tasks<<archive;
    m.pages.append(projectPage);
    if(adventure) {
        auto tool=[this](QString name)->Run{return [this,name]{kingWorkspace->tool(name);};};
        m.pages.append({"Assets",Mark::Group,"Room artwork","Choose a thumbnail, then place it on the canvas.",{
            {"Background…","Choose or import a room image.",route(backgroundAction)},
            {"Paint background","Paint a layered backdrop.",[this]{kingWorkspace->paintBackground();}},
            {"Bitmap Font Designer","Draw letters for dialogue across rooms.",[this]{kingWorkspace->designFont();}},
            {"Character","Place a character and edit its sprite and animation.",tool("Character")},
            {"Object","Place a prop or import a PNG.",tool("Object")},
            {"Sprite Animator…","Draw a new sprite or render a 3D model into frames.",route(findChild<QAction*>("SpriteAnimator"))},
            {"Player sprite and animation…","Paint the player poses in this room.",[this]{kingWorkspace->editSprite(true);}}}});
        m.pages.append({"World",Mark::Map,"Rooms","Use exits within an adventure and Game Flow between game types.",{
            edit,{"New Room…","Create an adventure room, tile map or 3D scene.",route(newLevelAction)},
            {"Exit","Click in the room to choose a destination.",tool("Exit")},
            {"Walk Area","Drag the walk boundaries and starting position.",tool("Walk Area")},viewFlow}});
        m.pages.append({"Gameplay",Mark::Link,"Interactions","Give the player something to do.",{
            {"Hotspot","Place a walk-up action.",tool("Hotspot")},{"Look","Place a scenery comment.",tool("Look")},
            {"Node Editor","Edit dialogue, requirements, items and exits.",rules},viewFlow}});
        m.pages.append({"Test",Mark::Debug,"Test","Try the room or the complete game.",{
            {"Play Room","Start here with empty pockets.   F5",playScene},playTask,checkTask}});
        m.pages.append({"Publish",Mark::Build,"Publish","Save before exporting.",{saveTask,checkTask,packageTask,archive,outputTask}});
        return m;
    }
    Page assetPage{"Assets",Mark::Group,"Assets","Create and reuse artwork, models and sound.",{}};
    if(game) assetPage.tasks.append({projectAssetsAction->isEnabled() ? "Project Assets…" : "Upgrade Project…",
        projectAssetsAction->isEnabled() ? "Review saved files, dependencies and unused assets." : "Create a copy with shared asset folders.",assets});
    if(!tiles) {
        assetPage.tasks.append({"Asset Library","Find and place models and billboards.",[this]{openLibrary();}});
        assetPage.tasks.append({"Asset Editor","Model, paint, animate and import artwork.",route(cmd.editAsset)});
        assetPage.tasks.append({"Generate Asset…","Start with a procedural model.",route(cmd.generate)});
    } else {
        if(!beat)assetPage.tasks.append({"Asset Library","Choose a 2D tile brush for the map.",[this]{showTileLibrary();}});
        assetPage.tasks.append({"Game and sprites…","Edit tile art and player frames.",[this]{tileWorkspace->settings();}});
        assetPage.tasks.append({"Beatmap…","Draw four or seven lanes or import a MIDI take.",[this]{tileWorkspace->beatmap();}});
    }
    assetPage.tasks<<audioTask;
    m.pages.append(assetPage);
    Page levels{"World",Mark::Map,"World","Build a room, set the player start and connect levels.",{edit}};
    if(game) {
        levels.tasks.append({"Project Browser…","Open a level or change the opening scene.",browser});
        levels.tasks.append({"New level…","Add an adventure room, tile map or 3D scene.",[this]{createLevel(false);}});
        levels.tasks.append({"Duplicate level…","Copy the current level into scenes/ and open it for editing.",[this]{createLevel(true);}});
        if(!tiles && !scene.arena) levels.tasks.append({"World Map…","Connect rooms with doors and edit player starts.",world});
        levels.tasks<<viewFlow;
    } else levels.tasks<<convert;
    m.pages.append(levels);
    m.pages.append({"Gameplay",Mark::Link,"Gameplay","Give objects behavior and define what ends a level.",{
        sceneTask,{"Game Settings","Configure the rules for this type of game.",[this]{nodePanel->open();nodeEditor->showSettings();}},
        {"Node Library","Insert a preset or use a saved group.",[this]{nodePanel->open();nodeEditor->showLibrary();}},audioTask}});
    if(beat)m.pages.last().tasks.prepend({"Beatmap…",m.mapSize+" · "+scene.tiles->goalText(),chart});
    Page ui{"Interface",Mark::Eye,"Interface","Design in-game layers and the screens between levels.",{interfaceTask}};
    if(game) {
        ui.tasks<<viewFlow;
        ui.tasks.append({"Credits",credits ? "Edit the connected credits in Game Flow." : "Add a Credits screen in Game Flow.",flow});
    } else ui.tasks<<convert;
    m.pages.append(ui);
    Page tests{"Test",Mark::Debug,"Test","Try this scene, then test the complete game.",{
        {"Play Scene","Play the current scene directly.   F5",playScene}}};
    if(game) tests.tasks<<playTask;
    tests.tasks.append({"Debug Scene","Start Play with the inspector open.   F7",route(cmd.debug)});
    tests.tasks.append({"Check project","Find issues in rooms, objects and node connections.",route(cmd.check)});
    tests.tasks<<budgetTask<<checkTask;
    m.pages.append(tests);
    Page release{"Publish",Mark::Build,"Publish","Save tool drafts first. Check the game, then export a player or editable ZIP.",{saveTask,checkTask,packageTask}};
    if(game) {
        release.tasks.prepend({"Save, check and package…","Save scene and flow, then offer a player ZIP if the check passes.",[this] {
            if(!save(false) || project.isEmpty()) return;
            buildApp(BuildTarget::Check);
            if(checkRevision==revision) buildApp(BuildTarget::Package);
        }});
        release.tasks<<archive;
    }
    release.tasks.append({"Build Picoware App…","Save a standalone Python app.",route(cmd.buildApp)});
    release.tasks<<outputTask;
    m.pages.append(release);
    return m;
}

void Editor::createLevel(bool duplicate,QString source,QString group) {
    if(project.isEmpty() || file.isEmpty()) return;
    if(isWindowModified() || nodeEditor->pending()) {
        if(QMessageBox::question(this,"Save current level","Save the current scene and Game Flow before creating a level?",
            QMessageBox::Save|QMessageBox::Cancel)!=QMessageBox::Save || !save(false) || project.isEmpty()) return;
    }
    auto &dialog=*new ToolForm(this);
    dialog.setWindowTitle(duplicate ? "Duplicate level" : "New level");
    auto form=new QFormLayout(&dialog);
    auto field=new QLineEdit;
    field->setObjectName("LevelName");
    if(duplicate)field->setText(QFileInfo(source.isEmpty()?file:source).completeBaseName()+" copy");
    form->addRow("New level name",field);
    auto type=new QComboBox(&dialog);
    type->setObjectName("LevelType");
    if(!duplicate && !project_assets::projectId(project).isEmpty()) {
        type->addItem("2D Adventure room","adventure");
        type->addItem("2D Tile map","tiles");
        type->addItem("3D Scene","room");
        type->addItem("Rhythm game","rhythm");
        type->setCurrentIndex(kingWorkspace?0:scene.tiles?(scene.tiles->beatmap.isEmpty()?1:3):2);
        form->addRow("Scene type",type);
        auto limit=new QLabel("Connect adventure rooms, tile maps, rhythm stages and 3D scenes in Game Flow. Select a Level to choose what carries over.");
        limit->setWordWrap(true);
        form->addRow(limit);
    } else type->hide();
    auto buttons=new QDialogButtonBox(QDialogButtonBox::Ok|QDialogButtonBox::Cancel);
    buttons->button(QDialogButtonBox::Ok)->setText(duplicate?"Duplicate":"Create");
    auto error=new QLabel;
    error->setWordWrap(true);
    error->setTextFormat(Qt::PlainText);
    form->addRow(error);
    form->addRow(buttons);
    auto check=[=,original=project,level=file](bool preview,QString &relative)->QString{
        if(project!=original || file!=level || isWindowModified() || nodeEditor->pending())
            return "Return to the original level and save changes first.";
        return writeLevel(field->text().trimmed(),duplicate,relative,preview,source,group,type->currentData().toString());
    };
    auto validate=[=]{
        QString relative;
        auto issue=check(true,relative);
        error->setText(field->text().trimmed().isEmpty()?QString():issue);
        buttons->button(QDialogButtonBox::Ok)->setEnabled(issue.isEmpty());
    };
    connect(field,&QLineEdit::textChanged,&dialog,validate);
    connect(type,&QComboBox::currentIndexChanged,&dialog,validate);
    validate();
    connect(buttons,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);
    dialog.present();
    field->selectAll();
    field->setFocus();
    connect(buttons,&QDialogButtonBox::accepted,&dialog,[=,&dialog]{
        QString relative;
        auto issue=check(false,relative);
        if(!issue.isEmpty()) {error->setText(issue);return;}
        dialog.accept();
        const auto path=QFileInfo(project).absoluteDir().filePath(relative);
        openRoom(relative);
        if(QFileInfo(file)==QFileInfo(path))
            statusBar()->showMessage(kingWorkspace ? "Add an exit to another room or connect this level in Game Flow." : scene.tiles ? "Level created. Connect it in Game Flow." :
                "Level created. Connect it in Game Flow or World Map.",8000);
    });
}

QString Editor::writeLevel(QString name,bool duplicate,QString &relative,bool preview,QString source,QString group,QString kind) {
    auto folder=QFileInfo(project).absoluteDir();
    relative="scenes/"+name+(name.endsWith(".picoscene",Qt::CaseInsensitive)?"":".picoscene");
    const auto path=folder.filePath(relative);
    if(name.isEmpty() || name.contains(QChar(0)) || name.startsWith('.') || name.contains('/') ||
       name.contains('\\') || QFileInfo::exists(path) || QFileInfo(path).isSymLink() ||
       QFileInfo(folder.filePath("scenes")).isSymLink() || (!preview && !folder.mkpath("scenes")))
        return "Choose an unused level name without path separators in a writable project.";
    if(!source.isEmpty() && (!duplicate || !projectScenes(project).contains(source)))return "Choose a saved level to duplicate.";
    QFile manifest(project);
    if(!manifest.open(QIODevice::ReadOnly) || manifest.size()>flow::manifestLimit)return "Cannot read the project.";
    auto data=QJsonDocument::fromJson(manifest.readAll()).object()["explorer"].toObject();
    manifest.close();
    if(!group.isEmpty() && !data["groups"].toArray().contains(group))return "Choose an existing level group.";
    if(!kind.isEmpty() && (duplicate || !QStringList{"adventure","tiles","room","rhythm"}.contains(kind)))
        return "Choose adventure, tiles, rhythm or room for a new level.";
    if(kind.isEmpty()) kind=kingWorkspace?"adventure":scene.tiles?(scene.tiles->beatmap.isEmpty()?"tiles":"rhythm"):"room";
    QString origin;
    if(duplicate) {
        origin=source.isEmpty()?relativeProjectScene(project,file):source;
        Scene saved;
        auto assets=library;
        auto issue=readSceneFile(folder.filePath(origin),assets,saved);
        if(!issue.isEmpty()) return issue;
        kind=saved.adventure.isEmpty()?"copy":"adventure";
    }
    Scene blank;
    if(kind=="adventure") {
        auto issue=king::createRoom(project,QFileInfo(path).completeBaseName(),origin,blank.adventure);
        if(!issue.isEmpty()) return issue;
    }
    if(preview) return {};
    if(kind=="copy") {
        if(!QFile::copy(folder.filePath(origin),path)) return "Could not copy the current level.";
    } else {
        if(kind=="tiles" || kind=="rhythm") blank.tiles=TileGame::blank(QFileInfo(path).completeBaseName());
        if(kind=="rhythm")blank.tiles->beatmap={{"lanes",7},{"notes",QJsonArray{}}};
        auto bytes=serialize(blank,library);
        const auto id=project_assets::projectId(project);
        if(!id.isEmpty()) {
            auto error=project_assets::Store(folder).encodeScene(bytes,id,QFileInfo(path).completeBaseName());
            if(!error.isEmpty()) return error;
        }
        QFile out(path);
        if(!out.open(QIODevice::NewOnly|QIODevice::WriteOnly)) return out.errorString();
        if(out.write(bytes)!=bytes.size() || !out.flush()) {
            const auto reason=out.errorString();
            out.remove();
            return reason;
        }
    }
    auto levels=data["levels"].toObject();
    if(!group.isEmpty() || levels.contains(relative)) {
        if(group.isEmpty())levels.remove(relative);
        else levels[relative]=QJsonObject{{"group",group}};
        data["levels"]=levels;
        auto issue=writeManifest(project,"explorer",data);
        if(!issue.isEmpty()) {
            QFile::remove(path); // Only the new file created by this command.
            return issue;
        }
    }
    return {};
}
