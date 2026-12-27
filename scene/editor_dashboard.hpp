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
    const auto &cmd=toolsForRibbon;
    const auto info=projectInfo(project);
    const auto target=GameTarget::read(info);
    const auto current=game ? relativeProjectScene(project,file) : QFileInfo(file).fileName();
    const auto all=game ? projectScenes(project) : QStringList{};
    const auto title=info["title"].toString();
    const auto filename=QFileInfo(project).completeBaseName();
    Model m;
    m.title=game ? (title.isEmpty() ? filename : title) : "Start a game";
    m.subtitle=game ? QStringList{tiles ? "2D tile game" : scene.arena ? "3D arena" : "3D game",
        QFileInfo(project).fileName(),info["version"].toString(),info["author"].toString()}.filter(QRegularExpression(".+")).join("   ·   ")
        : "Choose a starter, open a project or build on your current scene.";
    m.scene=current.isEmpty() ? "Untitled scene" : current;
    m.target=target.automatic ? "Automatic" : "Fixed screen";
    m.screen=target.display.label();
    QWidget *view=tileWorkspace ? static_cast<QWidget*>(tileWorkspace) :
        preview->isVisible() ? static_cast<QWidget*>(preview) : static_cast<QWidget*>(layoutView);
    if(capture && view->isVisible()) m.preview=view->grab();
    if(tiles) m.mapSize=QString("%1 × %2 tiles  ·  %3 gems").arg(scene.tiles->rows.value(0).size())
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
    const Task create{"New Game…","Start with an editable 2D or 3D preset.",route(startGame)};
    const Task open{"Open…","Continue a .picoproject or open a single scene.",route(openFile)};
    const Task edit{tiles ? "Tile Map" : "Scene Editor", "Return to "+m.scene+".", [this]{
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
        end|=room.arena.has_value() || (room.tiles && !room.tiles->rulesGoal && room.tiles->gemCount()>0);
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
    count(linked?"Connected levels":"Current scene",loaded.rooms.size());
    if(!tiles) {count("Objects",objects); count("Unique models",models.size());}
    count("Rules and events",ruleCount);
    count("Music loops",tracks.size());
    count("Sound effects",effects.size()+int(chime));

    const bool checked=checkRevision==revision && error.isEmpty();
    const bool packaged=packageRevision==revision && QFileInfo(packagePath).isFile() && error.isEmpty();
    Run revealPackage=[path=packagePath]{
        QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(path).absolutePath()));
    };
    if(game) {
        const int omitted=all.size()-loaded.rooms.size();
        Page home{"Overview",Mark::Home,"Project progress",
            !error.isEmpty() ? error : nodeEditor->pending() ?
            "Scene counts reflect applied rules. Save your changes before release." :
            omitted>0 ? QString("%1 saved level(s) outside the game path. Review World before publishing.").arg(omitted) :
            "Choose a step to open its editor. Optional items are excluded from progress.",{
            {"Project created",filename+".picoproject",browser,Done},
            {"Target screen",target.display.label()+(target.automatic ? " preview" : ""),setup,Done},
            {"Levels and player start",!error.isEmpty() ? "Review the issue above." :
                QString("%1 of %2 saved levels connected").arg(loaded.rooms.size()).arg(all.size()),
                error.isEmpty() ? browser : route(cmd.check),error.isEmpty() ? Done : Attention},
            {"Victory condition",!goalIssue.isEmpty() ? goalIssue : end ? "Finish action or built-in goal found." : "Choose how the player wins.",
                rules,!goalIssue.isEmpty() ? Attention : end ? Done : Pending},
            {"Main menu",menu ? "Menu connected in Game Flow." : "Optional · Add Title Menu Setup in Game Flow.",flow,menu ? Included : Optional},
            {"Music and sound",tracks.isEmpty() ? (chime || !effects.isEmpty() ? "Sound effects enabled · Music optional" : "Optional · Compose a loop or sound effect.") :
                QString("Music loops in gameplay · %1").arg(tracks.size()),music,!tracks.isEmpty() || !effects.isEmpty() || chime ? Included : Optional},
            {"Compatibility check",checked ? "Passed for this revision." : "Check the current game before sharing.",m.check,checked ? Done : Pending},
            {"Player package",packaged ? QFileInfo(packagePath).fileName() : "Create the playable ZIP.",packaged ? revealPackage : m.package,packaged ? Done : Pending}
        }};
        m.pages.append(home);
    } else {
        m.pages.append({"Overview",Mark::Home,"Choose a starting point",
            "A project keeps levels, Game Flow, audio and shared assets together.",{create,open,convert,edit}});
    }
    Page projectPage{"Project",Mark::Settings,"Project","Set the game identity and target screen.",{}};
    if(game) projectPage.tasks<<settings<<saveTask;
    else projectPage.tasks<<convert;
    projectPage.tasks<<create<<open;
    if(game) projectPage.tasks<<archive;
    m.pages.append(projectPage);
    Page assetPage{"Assets",Mark::Group,"Assets","Create and reuse artwork, models and sound.",{}};
    if(game) assetPage.tasks.append({projectAssetsAction->isEnabled() ? "Project Assets…" : "Upgrade Project…",
        projectAssetsAction->isEnabled() ? "Review saved files, dependencies and unused assets." : "Create a copy with shared asset folders.",assets});
    if(!tiles) {
        assetPage.tasks.append({"Asset Library","Find and place models and billboards.",[this]{openLibrary();}});
        assetPage.tasks.append({"Asset Editor","Model, paint, animate and import artwork.",route(cmd.editAsset)});
        assetPage.tasks.append({"Generate Asset…","Start with a procedural model.",route(cmd.generate)});
    } else assetPage.tasks.append({"Game and sprites…","Edit tile art and player frames.",[this]{tileWorkspace->settings();}});
    assetPage.tasks<<audioTask;
    m.pages.append(assetPage);
    Page levels{"World",Mark::Map,"World","Build a room, set the player start and connect levels.",{edit}};
    if(game) {
        levels.tasks.append({"Project Browser…","Open a level or change the opening scene.",browser});
        levels.tasks.append({"New level…",tiles ? "Start a new tile map." : "Start a new 3D room.",[this]{createLevel(false);}});
        levels.tasks.append({"Duplicate level…","Copy the current level into scenes/ and open it for editing.",[this]{createLevel(true);}});
        if(!tiles && !scene.arena) levels.tasks.append({"World Map…","Connect rooms with doors and edit player starts.",world});
        levels.tasks<<viewFlow;
    } else levels.tasks<<convert;
    m.pages.append(levels);
    m.pages.append({"Gameplay",Mark::Link,"Gameplay","Give objects behavior and define what ends a level.",{
        sceneTask,{"Game Settings","Configure the rules for this type of game.",[this]{nodePanel->open();nodeEditor->showSettings();}},
        {"Node Library","Insert a preset or use a saved group.",[this]{nodePanel->open();nodeEditor->showLibrary();}},audioTask}});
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
    const auto title=duplicate ? "Duplicate level" : "New level";
    const auto name=QInputDialog::getText(this,title,"New level name",QLineEdit::Normal,
        duplicate ? QFileInfo(source.isEmpty()?file:source).completeBaseName()+" copy" : QString()).trimmed();
    if(name.isEmpty()) return;
    QString relative;
    auto issue=writeLevel(name,duplicate,relative,false,source,group);
    if(!issue.isEmpty()) {QMessageBox::warning(this,title,issue);return;}
    const auto path=QFileInfo(project).absoluteDir().filePath(relative);
    openRoom(relative);
    if(QFileInfo(file)==QFileInfo(path))
        statusBar()->showMessage(scene.tiles ? "Level created. Connect it in Game Flow." :
            "Level created. Connect it in Game Flow or World Map.",8000);
}

QString Editor::writeLevel(QString name,bool duplicate,QString &relative,bool preview,QString source,QString group) {
    if(kingWorkspace) return "The King player uses eight fixed rooms. Edit their contents in Adventure.";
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
    if(preview) return {};
    if(duplicate) {
        if(!QFile::copy(source.isEmpty()?file:folder.filePath(source),path)) return "Could not copy the current level.";
    } else {
        Scene blank;
        if(scene.tiles)blank.tiles=TileGame::starter();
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
