#include "saved_items.hpp"
#pragma once
#include <QKeySequenceEdit>
#include <QCryptographicHash>

namespace studio_commands {
using saved_items::key;
inline void chooseSaved(QWidget *parent,QString title,QString kind,bool editable,std::function<QString(QString)> apply,int row=0) {
    auto &d=*new ToolForm(parent);d.setWindowTitle(title);
    auto &layout=*new QVBoxLayout(&d);
    auto &names=d.control<QComboBox>();names.setEditable(editable);
    names.setInsertPolicy(QComboBox::NoInsert);
    names.addItems(saved_items::names(kind));names.setCurrentIndex(row);
    names.setAccessibleName(kind=="layout"?"Layout name":"Package profile");
    layout.addWidget(new QLabel(editable?"Choose an entry or enter a new name":"Choose an entry"));
    layout.addWidget(&names);
    auto *error=new QLabel;
    error->setWordWrap(true);
    layout.addWidget(error);
    auto &buttons=d.control<QDialogButtonBox>(QDialogButtonBox::Apply|QDialogButtonBox::Cancel);
    layout.addWidget(&buttons);
    auto *remove=buttons.addButton(kind=="layout"?"Forget Layout…":"Forget Profile…",QDialogButtonBox::ActionRole);
    auto update=[remove,&names]{remove->setEnabled(names.findText(names.currentText(),Qt::MatchExactly)>=0);};
    QObject::connect(&names,&QComboBox::currentTextChanged,&d,update);
    update();
    QObject::connect(remove,&QPushButton::clicked,&d,[=,&d,&names]{
        const auto name=names.currentText();
        if(QMessageBox::question(&d,"Forget "+kind,"Forget "+name+"? No project or output files will be removed.",
            QMessageBox::Yes|QMessageBox::Cancel,QMessageBox::Cancel)!=QMessageBox::Yes)return;
        auto issue=saved_items::forget(kind,name);
        if(!issue.isEmpty())error->setText(issue);
        else d.reject();
    });
    QObject::connect(buttons.button(QDialogButtonBox::Apply),&QPushButton::clicked,&d,[=,&d,&names]{
        const auto name=names.currentText().trimmed();
        auto issue=name.isEmpty()?QString("Choose or enter a name."):apply(name);
        if(issue.isEmpty())d.accept();
        else error->setText(issue);
    });
    QObject::connect(&buttons,&QDialogButtonBox::rejected,&d,&QDialog::reject);
    d.present();
    names.setFocus();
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

inline QString bind(QWidget *host,QAction *a,const QKeySequence &sequence,bool restore,bool preview,
                    QList<QKeySequence> &keys) {
    keys=restore ? QKeySequence::listFromString(a->property("factoryKeys").toString())
                 : (sequence.isEmpty()?QList<QKeySequence>{}:QList<QKeySequence>{sequence});
    for(const auto &k:keys) {
        const auto used=conflict(host,a,k);
        if(!used.isEmpty())return "Already assigned to "+used+". Choose another shortcut.";
    }
    if(preview)return {};
    const auto path="commands/keys/"+key(a->property("commandName").toString());
    auto issue=EditorSettings::store({{path,restore?QVariant():QVariant(sequence.toString())}});
    if(issue.isEmpty())a->setShortcuts(keys);
    return issue;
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

QString Editor::useLayout(QString name,bool save) {
    QSettings prefs("PicoGameEngine","SceneStudio");
    prefs.beginGroup("workspaces");
    auto names=prefs.value("names").toStringList();
    auto id=studio_commands::key(name)+"/";
    if(save) {
        const QString error="Cannot save this layout. Check the settings folder.";
        if(!prefs.isWritable() || prefs.status()!=QSettings::NoError) return error;
        // QSettings shares pending changes across instances, even when sync fails.
        QVariantMap previous;
        auto put=[&](const QString &key,const QVariant &value) {
            previous.insert(key,prefs.value(key));
            prefs.setValue(key,value);
        };
        if(!names.contains(name))names<<name;
        put("names",names);
        put(id+"state",saveState(1));
        put(id+"groups",dock_groups::save(this));
        put(id+"quad",quad->isChecked());
        put(id+"restoreMap",restoreMapAfterQuad);
        put(id+"ribbon",ribbon->state());
        for(auto *panel:panels) put(id+panel->objectName(),panel->state());
        prefs.sync();
        if(prefs.status()!=QSettings::NoError) {
            for(auto i=previous.cbegin();i!=previous.cend();++i) {
                if(i.value().isValid()) prefs.setValue(i.key(),i.value());
                else prefs.remove(i.key());
            }
            return error;
        }
    } else {
        const auto saved=prefs.value(id+"state").toByteArray();
        const QString error="Cannot restore this layout. Use Restore Default Layout.";
        if(!names.contains(name) || saved.isEmpty() || prefs.status()!=QSettings::NoError) return error;
        // Switching Quad View hides or raises docks. Undo those changes too if Qt rejects the state.
        const auto previous=saveState(1);
        const bool wasQuad=quad->isChecked(), restoreMap=restoreMapAfterQuad;
        // Qt recreates title icons on restore. Each new icon key keeps another
        // set of identical pixmaps in the application cache until eviction.
        struct TitleIcon {
            QPointer<QAbstractButton> button;
            QDockWidget *dock;
            bool floating;
            QIcon icon;
        };
        QList<TitleIcon> titles;
        for(auto *dock:{mapDock,previewDock})
            for(auto *button:dock->findChildren<QAbstractButton *>(QString(),Qt::FindDirectChildrenOnly))
                titles.append(TitleIcon{button,dock,dock->isFloating(),button->icon()});
        quad->setChecked(prefs.value(id+"quad").toBool());
        const bool restored=restoreState(saved,1);
        if(!restored) {
            quad->setChecked(wasQuad);
            restoreMapAfterQuad=restoreMap;
            restoreState(previous,1);
        }
        auto restoreIcons=[&] {
            for(const auto &title:titles)
                if(title.button && title.dock->isFloating()==title.floating && !title.icon.isNull())
                    title.button->setIcon(title.icon);
        };
        if(!restored) { restoreIcons(); return error; }
        restoreMapAfterQuad=prefs.value(id+"restoreMap",restoreMapAfterQuad).toBool();
        if(prefs.contains(id+"ribbon")) {
            ribbon->restore(prefs.value(id+"ribbon").toMap());
            ribbon->persist();
        }
        const auto groups=prefs.value(id+"groups").toList();
        const bool rebuild=!groups.isEmpty() || !dock_groups::save(this).isEmpty();
        if (rebuild) dock_groups::clear(this);
        for(auto *panel:panels) panel->restore(prefs.value(id+panel->objectName()).toMap());
        if (rebuild) {
            dock_groups::restore(this,groups);
            // Replay splitter positions once the saved group hosts exist.
            restoreState(saved,1);
        }
        restoreIcons();
        for(auto *panel:panels)panel->syncDock();
        syncViewChoice();
    }
    return {};
}

void Editor::setPackageProfile(QString name,QString path) {
    QSettings prefs("PicoGameEngine","SceneStudio");
    prefs.beginGroup("packages");
    auto names=prefs.value("names").toStringList();
    if(!names.contains(name))names<<name;
    prefs.setValue("names",names);
    prefs.setValue("active",name);
    prefs.setValue(studio_commands::key(name),path);
}

void Editor::setupCommands(QMenu *files,QMenu *projects,QMenu *editMenu,QMenu *viewMenu,QMenu *options,
                           QMenu *buildMenu,QAction *playGameAction) {
    using namespace studio_commands;
    QSettings prefs("PicoGameEngine","SceneStudio");
    auto setting=[&](QString label,QString name,QString option) {
        auto *action=options->addAction(label);action->setCheckable(true);action->setChecked(prefs.value(name,true).toBool());
        action->setProperty("preferencePath",name);
        preferenceFlags.insert(option,action);
        connect(action,&QAction::toggled,this,[this,name](bool on) {
            QSettings("PicoGameEngine","SceneStudio").setValue(name,on);
            if(name=="checks/auto") {if(on)scanProblems();else reviewDelay.stop();}
        });
    };
    setting("Automatically check project","checks/auto","autoCheck");
    setting("Preview linked changes","checks/confirm","previewLinkedChanges");
    setting("Update item references on rename","checks/relink","relinkItems");
    roomsDock=new QDockWidget("Project Explorer",this);
    roomsDock->setObjectName("StudioRooms");
    roomsDock->setWidget(explorer);
    dock_groups::install(this,roomsDock);
    addDockWidget(Qt::LeftDockWidgetArea,roomsDock);roomsDock->hide();
    auto *explore=roomsDock->toggleViewAction();
    explore->setIcon(studio_icons::glyph(studio_icons::Mark::List));
    explore->setToolTip("Show or hide Project Explorer · Search, group and switch levels");
    explorer->toggle->setDefaultAction(explore);
    explorer->toggle->setAccessibleName("Project Explorer");
    explorer->toggle->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    viewMenu->addAction(explore);
    // Retain the Rooms shortcut and previously pinned commands.
    auto *rooms=viewMenu->addAction("Rooms");
    rooms->setCheckable(true);rooms->setProperty("panelToggle",true);
    connect(rooms,&QAction::triggered,roomsDock,&QDockWidget::setVisible);
    connect(explore,&QAction::toggled,rooms,&QAction::setChecked);
    explorer->refresh=[this]{updateRooms();};
    // Index committed changes after a burst of edits, including Undo and Redo.
    auto *refreshTree=new QTimer(explorer);
    refreshTree->setSingleShot(true);
    connect(refreshTree,&QTimer::timeout,explorer,[this]{
        if(explorer->isVisible())explorer->refreshLevel(scene,library);
    });
    connect(&history,&QUndoStack::indexChanged,explorer,[this,refreshTree]{
        if(explorer->isVisible())refreshTree->start(180);
    });
    explorer->run=[this](QString op,QJsonObject item){projectAction(op,item);};
    explorer->save=[this](QJsonObject data){
        if(project.isEmpty() || stop->isEnabled() || projectPlayer)return QString("Open a project and stop Play first.");
        return writeManifest(project,"explorer",data);
    };
    connect(roomsDock,&QDockWidget::visibilityChanged,this,[this,first=true](bool shown) mutable {
        if(!shown)return;
        updateRooms();
        if(!first)return;
        first=false;
        // The scene views are docks too. Give them the remaining width on first open.
        QTimer::singleShot(0,roomsDock,[this]{
            if(!roomsDock->isVisible() || roomsDock->isFloating() || dockWidgetArea(roomsDock)!=Qt::LeftDockWidgetArea
                || roomsDock->width()<width()*2/5)return;
            QList<QDockWidget*> docks{roomsDock};
            const int extent=qBound(200,width()/4,275);
            QList<int> sizes{extent};
            for(auto *view:{mapDock,previewDock})if(view && view->isVisible() && !view->isFloating())docks<<view;
            for(int i=1;i<docks.size();++i)sizes<<(width()-extent)/(docks.size()-1);
            resizeDocks(docks,sizes,Qt::Horizontal);
        });
    });
    updateRooms();
    playGameAction->setShortcut(Qt::Key_F9);
    auto *check=buildMenu->actions().first();check->setShortcut(Qt::Key_F8);
    auto *debug=viewMenu->addAction("Debug Scene",this,[this] {
        if(kingWorkspace) {
            playInspector->open();
            kingWorkspace->debugger->start();
            return;
        }
        if(!stop->isEnabled()) togglePlayAction->trigger();
        if(!stop->isEnabled()) return;
        playInspector->open();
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
        chooseSaved(this,save?"Save layout":"Restore layout","layout",save,[this,save](QString name)->QString {
            if(stop->isEnabled())return "Stop Play to change workspace layouts.";
            const auto names=saved_items::names("layout");
            if(!save && !names.contains(name))return "That layout is no longer available.";
            if(save && names.contains(name) && QMessageBox::question(this,"Save layout","Replace "+name+"?")!=QMessageBox::Yes)
                return "Choose a different name.";
            auto issue=useLayout(name,save);
            if(issue.isEmpty())statusBar()->showMessage((save?"Saved layout · ":"Restored layout · ")+name,4000);
            return issue;
        });
    });
    editMenu->addAction("Copy behavior to selection…",this,&Editor::batchProps);
    editMenu->addAction("Undo history…",this,[this] {
        auto *d=new ToolForm(this);d->setWindowTitle("Undo history");
        auto *layout=new QVBoxLayout(d);
        auto *hint=new QLabel("Scene history · select a row to undo or redo.\nPending nodes, Game Flow and Asset Editor have local Undo.\nApplied scene nodes enter this history.");
        // QUndoView calls setIndex directly, bypassing file conflict checks.
        auto *rows=new QListWidget;
        rows->setObjectName("SceneHistory");
        rows->setAccessibleName("Scene history");
        auto refresh=[this,rows] {
            QSignalBlocker block(rows);
            rows->clear();
            rows->addItem("Initial state");
            for(int i=0;i<history.count();++i)rows->addItem(history.text(i));
            rows->setCurrentRow(history.index());
        };
        connect(&history,&QUndoStack::indexChanged,rows,refresh);
        connect(rows,&QListWidget::currentRowChanged,d,[this,rows,hint](int target) {
            if(target<0 || target>history.count())return;
            while(history.index()!=target) {
                const auto issue=stepHistory(target<history.index());
                if(!issue.isEmpty()) {
                    hint->setText(issue);
                    QSignalBlocker block(rows);
                    rows->setCurrentRow(history.index());
                    break;
                }
            }
        });
        refresh();
        layout->addWidget(hint);layout->addWidget(rows);d->present();
    });
    QAction *world=nullptr;
    for(auto *a:projects->actions()) if(a->text()=="World Map…")world=a;
    if(world)world->setShortcut(QKeySequence("Ctrl+Shift+M"));
    itemShortcuts(list,[this,world](auto add,auto *item) {
        const int index=list->row(item)-1;
        if(index< -1 || index>=scene.objects.size() || (index>=0 && !scene.objects[index].selectable()))return;
        select(index);
        add("Object Properties",[this]{propertiesPanel->openFromPie();});
        if(index==-1) {
            add("Reset Direction",[this]{angle->setValue(0);})->setEnabled(angle->value()!=0);
            return;
        }
        const auto &obj=scene.objects.at(index);
        if(obj.placement)add(editGrid->text(),[this]{editGrid->trigger();});
        else add(obj.terrain?"Terrain Editor…":"Edit Asset…",[this,index]{openAsset(scene.objects[index].asset,index);});
        if(!obj.placement && !obj.terrain && library.value(obj.asset).billboard.isEmpty())
            add("Edit UVs…",[this,index]{openAsset(scene.objects[index].asset,index,AssetTool::UV);});
        if(!obj.placement && !obj.terrain && library.value(obj.asset).billboard.isEmpty())
            add("Create 2D animation…",[this,key=obj.asset]{sprites::start(this,library,{},key);});
        if(objectNodes->isEnabled())add("Open Node Editor",[this]{openNodes();});
        if(world && world->isEnabled() && worldDoor(scene,index))
            add("Link door in World Map…",[this]{openWorldMap();});
        if(objectNodes->isEnabled()) {
            auto favorites=QSettings("PicoGameEngine","SceneStudio").value("gameplay/presets/favorites").toStringList();
            for(const auto &preset:studio_nodes::behaviorLibrary(project)) if(preset.available &&
                    (preset.name=="Collectible" || favorites.contains(preset.key()))) {
                add("Apply behavior · "+preset.name,[this,index,preset] {
                    if(!applyNodes())return;
                    if(index==selected && objectNodes->isEnabled() && nodeEditor->applyObjectPreset(preset))openNodes();
                });
            }
        }
        const QJsonObject target{{"kind","prop"},{"standalone",project.isEmpty()},
            {"room",relativeProjectScene(project,file)},{"name",item->text().section("  #",0,0)},
            {"objectId",obj.id.toString()}};
        add({},{});
        if(duplicateAction->isEnabled())add("Duplicate object",[this,target]{projectAction("duplicateProp",target);});
        add("Remove object…",[this,target]{projectAction("remove",target);});
    });
    toolsForRibbon.budget=buildMenu->addAction("Resource budget…");
    toolsForRibbon.profile=buildMenu->addAction("Package profile…",this,[this] {
        QSettings prefs("PicoGameEngine","SceneStudio");prefs.beginGroup("packages");
        auto names=prefs.value("names").toStringList();
        chooseSaved(this,"Package profile","profile",true,[this](QString name)->QString {
            QSettings prefs("PicoGameEngine","SceneStudio");
            auto path=prefs.value("packages/"+key(name)).toString();
            path=QFileDialog::getExistingDirectory(this,"Package output",path);
            if(path.isEmpty())return "Choose an output folder to use this profile.";
            setPackageProfile(name,path);
            statusBar()->showMessage("Package profile · "+name+" · "+path,6000);
            return {};
        },qMax(0,names.indexOf(prefs.value("active").toString())));
    });
    auto *package=buildMenu->addAction("Package and Reveal",this,[this] {
        QScopedValueRollback<bool> quick(quickPackage,true);buildApp(BuildTarget::Package);
    });package->setShortcut(QKeySequence("Ctrl+Shift+F8"));
    auto *repeat=editMenu->addAction("Repeat last action",this,[this] {
        if(repeatCommand && repeatCommand->isEnabled())repeatCommand->trigger();
        else statusBar()->showMessage("Run Check project, Check Game Compatibility or Debug Scene first.",6000);
    });repeat->setShortcut(QKeySequence("Ctrl+Shift+R"));
    auto *favorites=viewMenu->addAction("Favorite assets");
    meshCommands<<favorites;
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
            if(a==check || a==debug || a->text()=="Check project") {
                a->setProperty("repeatTool",a==check?"build.check":a==debug?"play.start":"studio.problems");
                connect(a,&QAction::triggered,this,[this,a]{repeatCommand=a;});
            }
            if(projectActions.contains(a)) a->setStatusTip("Open a project to use this command.");
        }
    };
    for(auto *a:menuBar()->actions()) if(a->menu()) collect(a->menu(),a->text().remove('&'));
    connect(ribbon->search,&QToolButton::clicked,palette,&QAction::trigger);
    auto searchHint=[this,palette]{
        ribbon->search->setToolTip("Find and run commands by name or keyboard shortcut · "+palette->shortcut().toString(QKeySequence::NativeText));
    };
    connect(palette,&QAction::changed,ribbon,searchHint);
    searchHint();
    palette->setProperty("commandPalette",true);
    auto showPalette=[this,palette](QWidget *owner,bool shortcutsOnly) {
        const QString id=shortcutsOnly?"ShortcutEditor":"CommandPalette";
        if(auto *existing=owner->findChild<QDialog*>(id)) {
            if(!shortcutsOnly)toolShelf->showForm(existing);
            existing->findChild<QLineEdit*>()->setFocus();
            return;
        }
        auto &dialog=*new ToolForm(owner);
        dialog.setObjectName(id);
        dialog.setWindowTitle(shortcutsOnly?"Keyboard shortcuts":"Command palette");
        connect(&dialog,&QDialog::finished,&dialog,[&dialog]{dialog.setObjectName({});});
        QSettings prefs("PicoGameEngine","SceneStudio");
        auto &pins=dialog.keep<QStringList>(prefs.value("commands/pins").toStringList());
        auto &layout=*new QVBoxLayout(&dialog);
        auto &search=dialog.control<QLineEdit>();
        search.setPlaceholderText("Search commands or shortcuts");layout.addWidget(&search);
        auto &results=dialog.control<QListWidget>();
        results.setMinimumHeight(140);layout.addWidget(&results);
        auto &hint=dialog.control<QLabel>();
        hint.setWordWrap(true);layout.addWidget(&hint);
        auto &capture=dialog.control<QKeySequenceEdit>();
        layout.addWidget(&capture);
        auto &keys=*new QHBoxLayout;layout.addLayout(&keys);
        auto &assign=dialog.control<QPushButton>("Assign"),&reset=dialog.control<QPushButton>("Reset"),
             &star=dialog.control<QPushButton>("Pin"),&run=dialog.control<QPushButton>("Run");
        for(auto *b:{&assign,&reset,&star,&run}){keys.addWidget(b);b->setAutoDefault(false);}
        run.setVisible(!shortcutsOnly);
        auto &done=dialog.control<QPushButton>("Done");
        done.setVisible(shortcutsOnly);
        if(shortcutsOnly) {
            keys.addWidget(&done);done.setAutoDefault(false);
            connect(&done,&QPushButton::clicked,&dialog,&QDialog::reject);
        }
        auto current=[this,&results]()->QAction* {
            return results.currentItem()?commandsIndex.value(results.currentItem()->data(Qt::UserRole).toInt()).data():nullptr;
        };
        auto refresh=[this,current,palette,&pins,&results,&search,&run,&hint] {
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
        connect(&results,&QListWidget::currentRowChanged,&dialog,[current,shortcutsOnly,&capture,&run,&star,&pins,&hint] {
            auto *a=current();if(!a)return;
            capture.setKeySequence(a->shortcut());run.setEnabled(a->isEnabled());
            star.setText(pins.contains(a->property("commandName").toString())?"Unpin":"Pin");
            auto why=a->statusTip();
            if(why.isEmpty()) why=a->toolTip();
            if(why.isEmpty() || why==a->text().remove('&')) why="Stop Play and check the selection and active workspace.";
            hint.setText(shortcutsOnly?"Record a shortcut and choose Assign. Changes save immediately.":
                         a->isEnabled()?"Enter runs the command. Record a shortcut below and choose Assign.":"Unavailable · "+why);
        });
        connect(&search,&QLineEdit::textChanged,&dialog,refresh);
        connect(&star,&QPushButton::clicked,&dialog,[this,current,refresh,&pins,&hint] {
            if(auto *a=current()) {
                auto next=pins;
                auto name=a->property("commandName").toString();
                if(!next.removeAll(name))next<<name;
                auto issue=EditorSettings::store({{"commands/pins",next}});
                if(!issue.isEmpty()){hint.setText(issue);return;}
                pins=next;ribbon->updatePins();refresh();
            }
        });
        auto change=[this,current,refresh,&capture,&hint](bool restore) {
            auto *a=current();if(!a)return;
            QList<QKeySequence> keys;
            auto issue=studio_commands::bind(this,a,capture.keySequence(),restore,false,keys);
            if(!issue.isEmpty()){hint.setText(issue);return;}
            refresh();
        };
        connect(&assign,&QPushButton::clicked,&dialog,[change]{change(false);});
        connect(&reset,&QPushButton::clicked,&dialog,[change]{change(true);});
        auto execute=[shortcutsOnly,current,&dialog,refresh]{
            if(shortcutsOnly)return;
            QPointer<QAction> action=current();
            if(!action || !action->isEnabled() || !action->isVisible()){refresh();return;}
            dialog.accept();
            if(action)action->trigger();
        };
        connect(&results,&QListWidget::itemActivated,&dialog,execute);
        connect(&search,&QLineEdit::returnPressed,&dialog,execute);
        connect(&run,&QPushButton::clicked,&dialog,execute);
        if(shortcutsOnly) {
            dialog.setParent(owner,Qt::Widget);
            owner->layout()->addWidget(&dialog);
            connect(&dialog,&QDialog::finished,&dialog,&QObject::deleteLater);
            dialog.show();
        } else dialog.present();
        refresh();
        search.setFocus();
    };
    editShortcuts=[showPalette](QWidget *parent){showPalette(parent,true);};
    connect(palette,&QAction::triggered,this,[this,showPalette]{showPalette(this,false);});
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
