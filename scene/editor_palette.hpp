#pragma once
#include <QKeySequenceEdit>
#include <QCryptographicHash>
#include <QUndoView>

namespace studio_commands {
inline QString key(const QString &name) {
    return QCryptographicHash::hash(name.toUtf8(),QCryptographicHash::Sha256).toHex();
}
inline QString conflict(QWidget *host,QAction *current,const QKeySequence &keys) {
    if(keys.isEmpty()) return {};
    auto clashes=[&](const QKeySequence &other) {
        return !other.isEmpty() && (keys.matches(other)!=QKeySequence::NoMatch ||
                                  other.matches(keys)!=QKeySequence::NoMatch);
    };
    for(auto *action:host->findChildren<QAction*>()) if(action!=current)
        for(const auto &other:action->shortcuts()) if(clashes(other))
            return action->text().isEmpty()?"an editor control":action->text().remove('&');
    for(auto *shortcut:host->findChildren<QShortcut*>())
        for(const auto &other:shortcut->keys()) if(clashes(other)) return "a view shortcut";
    return {};
}
}

void Editor::indexCommand(QAction *action,const QString &name) {
    if(commandsIndex.contains(action))return;
    commandsIndex<<action;
    action->setProperty("commandName",name);
    action->setProperty("factoryKeys",QKeySequence::listToString(action->shortcuts()));
    const auto path="commands/keys/"+studio_commands::key(name);
    QSettings prefs("PicoGameEngine","SceneStudio");
    if(prefs.contains(path)) {
        auto keys=QKeySequence::fromString(prefs.value(path).toString());
        if(studio_commands::conflict(this,action,keys).isEmpty())action->setShortcut(keys);
    }
}

void Editor::setupCommands(QMenu *files,QMenu *projects,QMenu *editMenu,QMenu *viewMenu,QMenu *options,
                           QMenu *buildMenu,QAction *playGameAction) {
    using namespace studio_commands;
    QSettings prefs("PicoGameEngine","SceneStudio");
    auto setting=[&](QString label,QString name) {
        auto *action=options->addAction(label);action->setCheckable(true);action->setChecked(prefs.value(name,true).toBool());
        connect(action,&QAction::toggled,this,[this,name](bool on) {
            QSettings("PicoGameEngine","SceneStudio").setValue(name,on);
            if(name=="checks/auto") {if(on)scanProblems();else reviewDelay.stop();}
        });
    };
    setting("Automatically check project","checks/auto");
    setting("Preview linked changes","checks/confirm");
    setting("Update item references on rename","checks/relink");
    roomsDock=new QDockWidget("Rooms",this);roomsDock->setObjectName("StudioRooms");
    roomList=new QListWidget;roomList->setObjectName("ProjectRooms");roomsDock->setWidget(roomList);
    addDockWidget(Qt::LeftDockWidgetArea,roomsDock);roomsDock->hide();updateRooms();
    viewMenu->addAction(roomsDock->toggleViewAction());
    connect(roomsDock,&QDockWidget::visibilityChanged,this,[this](bool shown){if(shown) updateRooms();});
    connect(roomList,&QListWidget::itemClicked,this,[this](QListWidgetItem *item){openRoom(item->text());});
    auto *enterRoom=new QShortcut(QKeySequence(Qt::Key_Return),roomList);
    enterRoom->setContext(Qt::WidgetShortcut);
    connect(enterRoom,&QShortcut::activated,this,[this]{if(auto *item=roomList->currentItem())openRoom(item->text());});
    playGameAction->setShortcut(Qt::Key_F9);
    auto *check=buildMenu->actions().first();check->setShortcut(Qt::Key_F8);
    auto *debug=viewMenu->addAction("Debug Scene",this,[this,viewMenu] {
        if(!stop->isEnabled()) togglePlayAction->trigger();
        if(!stop->isEnabled()) return;
        for(auto *a:viewMenu->actions()) if(a->text()=="Play Inspector") a->trigger();
        if(!tileWorkspace) preview->setFocus();
    });
    toolsForRibbon.debug=debug;
    debug->setShortcut(Qt::Key_F7);
    focusGame=viewMenu->addAction("Focus game");focusGame->setCheckable(true);focusGame->setShortcut(Qt::Key_F11);
    connect(focusGame,&QAction::toggled,this,&Editor::updateFocus);
    for(bool save:{true,false}) (save?toolsForRibbon.saveLayout:toolsForRibbon.restoreLayout)=viewMenu->addAction(save?"Save layout…":"Restore layout…",this,[this,save] {
        if(stop->isEnabled()) {statusBar()->showMessage("Stop Play to change workspace layouts.",5000);return;}
        QSettings prefs("PicoGameEngine","SceneStudio");prefs.beginGroup("workspaces");
        auto names=prefs.value("names").toStringList();
        if(!save && names.isEmpty()) {statusBar()->showMessage("Use Save layout first.",4500);return;}
        bool ok=false;
        auto name=QInputDialog::getItem(this,save?"Save layout":"Restore layout","Layout name",names,0,save,&ok).trimmed();
        if(!ok || name.isEmpty())return;
        auto id=key(name)+"/";
        if(save) {
            if(names.contains(name) && QMessageBox::question(this,"Save layout","Replace "+name+"?")!=QMessageBox::Yes)return;
            if(!names.contains(name))names<<name;
            prefs.setValue("names",names);prefs.setValue(id+"state",saveState(1));
            prefs.setValue(id+"quad",quad->isChecked());
            prefs.setValue(id+"ribbon",ribbon->state());
            for(auto *panel:panels) prefs.setValue(id+panel->objectName(),panel->state());
        } else {
            quad->setChecked(prefs.value(id+"quad").toBool());
            if(!restoreState(prefs.value(id+"state").toByteArray(),1)) {
                statusBar()->showMessage("Cannot restore this layout. Use Reset Layout.",6000);return;
            }
            if(prefs.contains(id+"ribbon")) {
                ribbon->restore(prefs.value(id+"ribbon").toMap());
                ribbon->persist();
            }
            for(auto *panel:panels) panel->restore(prefs.value(id+panel->objectName()).toMap());
            for(auto *panel:panels)panel->syncDock();
            syncViewChoice();
        }
        statusBar()->showMessage((save?"Saved layout · ":"Restored layout · ")+name,4000);
    });
    editMenu->addAction("Copy behavior to selection…",this,&Editor::batchProps);
    editMenu->addAction("Undo history…",this,[this] {
        auto *d=new QDialog(this);d->setAttribute(Qt::WA_DeleteOnClose);d->setWindowTitle("Undo history");
        auto *layout=new QVBoxLayout(d);
        auto *hint=new QLabel("Scene history · select a row to undo or redo.\nPending nodes, Game Flow and Asset Editor have local Undo.\nApplied scene nodes enter this history.");
        layout->addWidget(hint);layout->addWidget(new QUndoView(&history));d->show();
    });
    QAction *world=nullptr;
    for(auto *a:projects->actions()) if(a->text()=="World Map…")world=a;
    if(world)world->setShortcut(QKeySequence("Ctrl+Shift+M"));
    list->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(list,&QListWidget::customContextMenuRequested,this,[this,world](QPoint point) {
        auto *item=list->itemAt(point);int index=list->row(item)-1;
        if(!item || index<0 || index>=scene.objects.size() || !scene.objects[index].selectable())return;
        if(scene.objects[index].terrain)return;
        select(index);
        QMenu menu(this);
        auto favorites=QSettings("PicoGameEngine","SceneStudio").value("gameplay/presets/favorites").toStringList();
        for(const auto &preset:studio_nodes::objectPresets()) if(preset.available &&
                (preset.name=="Collectible" || favorites.contains(preset.key()))) {
            menu.addAction(preset.name,this,[this,index,preset] {
                if(!applyNodes())return;
                ObjectEvent event;
                if(!studio_nodes::chooseEvent(this,preset,project,event)) return;
                if(!scene.objects[index].event.trigger.isEmpty() &&
                   QMessageBox::question(this,"Replace behavior","Replace this prop’s current behavior with "+preset.name+"?")!=QMessageBox::Yes) return;
                event.id=scene.objects[index].event.id;
                if(event.id.isEmpty())event.id=QUuid::createUuid().toString(QUuid::WithoutBraces);
                changeObjectEvent(index,event,false,false);openNodes();
            });
        }
        if(world)menu.addAction("Link door in World Map…",world,&QAction::trigger)->setEnabled(world->isEnabled());
        menu.addAction("Edit nodes",this,&Editor::openNodes);
        menu.exec(list->viewport()->mapToGlobal(point));
    });
    toolsForRibbon.budget=buildMenu->addAction("Resource budget…",this,&Editor::showBudget);
    toolsForRibbon.profile=buildMenu->addAction("Package profile…",this,[this] {
        QSettings prefs("PicoGameEngine","SceneStudio");prefs.beginGroup("packages");
        auto names=prefs.value("names").toStringList();bool ok=false;
        const auto name=QInputDialog::getItem(this,"Package profile","Choose or name a profile",names,
            qMax(0,names.indexOf(prefs.value("active").toString())),true,&ok).trimmed();
        if(!ok || name.isEmpty())return;
        auto path=prefs.value(key(name)).toString();
        if(path.isEmpty() || QMessageBox::question(this,"Package profile","Use "+path+"?\nChoose No to change the output folder.")==QMessageBox::No)
            path=QFileDialog::getExistingDirectory(this,"Package output",path);
        if(path.isEmpty())return;
        if(!names.contains(name))names<<name;
        prefs.setValue("names",names);prefs.setValue("active",name);prefs.setValue(key(name),path);
        statusBar()->showMessage("Package profile · "+name+" · "+path,6000);
    });
    auto *package=buildMenu->addAction("Package and Reveal",this,[this] {
        QScopedValueRollback<bool> quick(quickPackage,true);buildApp(BuildTarget::Package);
    });package->setShortcut(QKeySequence("Ctrl+Shift+F8"));
    auto *repeat=editMenu->addAction("Repeat last action",this,[this] {
        if(repeatCommand && repeatCommand->isEnabled())repeatCommand->trigger();
        else statusBar()->showMessage("Run Check project, Check PicoCalc Compatibility or Debug Scene first.",6000);
    });repeat->setShortcut(QKeySequence("Ctrl+Shift+R"));
    auto *favorites=viewMenu->addAction("Favorite assets",this,[this] {
        if(tileWorkspace) {statusBar()->showMessage("Open a 3D scene to place model assets.",5000);return;}
        openLibrary();assetBrowser->favoriteAssets();
    });
    toolsForRibbon.favorites=favorites;
    favorites->setShortcut(QKeySequence("Ctrl+Shift+L"));
    auto *palette=editMenu->addAction("Command palette…");
    palette->setShortcut(QKeySequence("Ctrl+Shift+P"));
    std::function<void(QMenu*,QString)> collect=[&](QMenu *menu,QString path) {
        for(auto *a:menu->actions()) {
            auto name=path+" › "+a->text().remove('&');
            if(a->menu()) {collect(a->menu(),name);continue;}
            if(a->isSeparator() || a->text().isEmpty() || commandsIndex.contains(a) || a->shortcutContext()==Qt::WidgetShortcut) continue;
            indexCommand(a,name);
            if(a==check || a==debug || a->text()=="Check project")
                connect(a,&QAction::triggered,this,[this,a]{repeatCommand=a;});
            if(projectActions.contains(a)) a->setStatusTip("Open a project to use this command.");
        }
    };
    for(auto *a:menuBar()->actions()) if(a->menu()) collect(a->menu(),a->text().remove('&'));
    connect(ribbon->search,&QToolButton::clicked,palette,&QAction::trigger);
    auto searchHint=[this,palette]{
        ribbon->search->setToolTip("Command palette · "+palette->shortcut().toString(QKeySequence::NativeText));
    };
    connect(palette,&QAction::changed,ribbon,searchHint);
    searchHint();
    connect(palette,&QAction::triggered,this,[this,palette] {
        QDialog dialog(this);dialog.setWindowTitle("Command palette");dialog.resize(620,490);
        QSettings prefs("PicoGameEngine","SceneStudio");
        auto pins=prefs.value("commands/pins").toStringList();
        QVBoxLayout layout(&dialog);
        QLineEdit search;search.setPlaceholderText("Search commands or shortcuts");layout.addWidget(&search);
        QListWidget results;layout.addWidget(&results);
        QLabel hint;hint.setWordWrap(true);layout.addWidget(&hint);
        QHBoxLayout keys;layout.addLayout(&keys);
        QKeySequenceEdit capture;keys.addWidget(&capture,1);
        QPushButton assign("Assign"),reset("Reset"),star("Pin"),run("Run");
        for(auto *b:{&assign,&reset,&star,&run}){keys.addWidget(b);b->setAutoDefault(false);}
        auto current=[&]()->QAction* {
            return results.currentItem()?commandsIndex.value(results.currentItem()->data(Qt::UserRole).toInt()).data():nullptr;
        };
        auto refresh=[&] {
            auto *prior=current();
            results.clear();int row=0;
            for(bool pinned:{true,false}) for(int i=0;i<commandsIndex.size();++i) {
                auto *a=commandsIndex[i].data();
                if(!a || a==palette || !a->isVisible())continue;
                auto name=a->property("commandName").toString();
                if(pins.contains(name)!=pinned)continue;
                auto label=(pinned?"★  ":"")+name+"    "+a->shortcut().toString(QKeySequence::NativeText);
                if(!label.contains(search.text(),Qt::CaseInsensitive))continue;
                auto *item=new QListWidgetItem(label,&results);item->setData(Qt::UserRole,i);
                if(!a->isEnabled())item->setForeground(QColor("#ad9b88"));
                if(prior==a)row=results.row(item);
            }
            results.setCurrentRow(row);
            run.setEnabled(current() && current()->isEnabled());
            if(!current())hint.setText("No matches. Try a shorter search.");
        };
        connect(&results,&QListWidget::currentRowChanged,&dialog,[&] {
            auto *a=current();if(!a)return;
            capture.setKeySequence(a->shortcut());run.setEnabled(a->isEnabled());
            star.setText(pins.contains(a->property("commandName").toString())?"Unpin":"Pin");
            auto why=a->statusTip();
            if(why.isEmpty()) why=a->toolTip();
            if(why.isEmpty() || why==a->text().remove('&')) why="Stop Play and check the selection and active workspace.";
            hint.setText(a->isEnabled()?"Enter runs the command. Record a shortcut below and choose Assign.":"Unavailable · "+why);
        });
        connect(&search,&QLineEdit::textChanged,&dialog,refresh);
        connect(&star,&QPushButton::clicked,&dialog,[&] {
            if(auto *a=current()) {
                auto name=a->property("commandName").toString();
                if(!pins.removeAll(name))pins<<name;
                prefs.setValue("commands/pins",pins);ribbon->updatePins();refresh();
            }
        });
        auto change=[&](bool restore) {
            auto *a=current();if(!a)return;
            auto keys=restore?QKeySequence::listFromString(a->property("factoryKeys").toString()):QList<QKeySequence>{capture.keySequence()};
            for(auto k:keys) {
                auto used=conflict(this,a,k);
                if(!used.isEmpty()){hint.setText("Already assigned to "+used+". Choose another shortcut.");return;}
            }
            const auto path="commands/keys/"+key(a->property("commandName").toString());
            if(restore)prefs.remove(path);else prefs.setValue(path,capture.keySequence().toString());
            a->setShortcuts(keys);refresh();
        };
        connect(&assign,&QPushButton::clicked,&dialog,[&]{change(false);});
        connect(&reset,&QPushButton::clicked,&dialog,[&]{change(true);});
        auto execute=[&]{if(run.isEnabled() && current())dialog.accept();};
        connect(&results,&QListWidget::itemActivated,&dialog,execute);
        connect(&search,&QLineEdit::returnPressed,&dialog,execute);
        connect(&run,&QPushButton::clicked,&dialog,execute);
        refresh();search.setFocus();
        if(dialog.exec()==QDialog::Accepted) if(auto *a=current())a->trigger();
    });
    for(int i=0;i<5;++i) {
        auto *entry=files->addAction("");entry->setVisible(false);
        connect(files,&QMenu::aboutToShow,this,[entry,i] {
            const auto path=QSettings("PicoGameEngine","SceneStudio").value("files/recent").toStringList().value(i);
            entry->setVisible(!path.isEmpty());entry->setData(path);entry->setToolTip(path);
            entry->setText(QString("&%1  ").arg(i+1)+QFileInfo(path).fileName().replace("&","&&"));
        });
        connect(entry,&QAction::triggered,this,[this,entry]{openDocument(entry->data().toString());});
    }
}
