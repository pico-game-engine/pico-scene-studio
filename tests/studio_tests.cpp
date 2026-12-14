#define STUDIO_TESTS
#include "main.cpp"
#include "play_collision.hpp"
#include "node_canvas.hpp"
#include "settings_nodes.hpp"
#include "blender.hpp"
#include "asset_generator.hpp"
#include <QTemporaryDir>
#include <QStandardPaths>
#include <QTest>
#include <QWizard>
#include <QContextMenuEvent>
#include <QTabBar>
#include <QScrollArea>
#include <QScrollBar>
#include <archive.h>
#include <archive_entry.h>

#define CHECK(condition) do { if (!(condition)) qFatal("Line %d: %s",__LINE__,#condition); } while (false)

static QMap<QString,QByteArray> unzip(const QString &path) {
    QFile f(path);
    CHECK(f.open(QIODevice::ReadOnly));
    const auto bytes = f.readAll();
    archive *reader = archive_read_new();
    archive_read_support_format_zip(reader);
    CHECK(archive_read_open_memory(reader,bytes.constData(),bytes.size())==ARCHIVE_OK);
    archive_entry *entry;
    QMap<QString,QByteArray> contents;
    while (archive_read_next_header(reader,&entry)==ARCHIVE_OK) {
        QByteArray data(archive_entry_size(entry),Qt::Uninitialized);
        CHECK(archive_read_data(reader,data.data(),data.size())==data.size());
        contents.insert(QString::fromUtf8(archive_entry_pathname_utf8(entry)),data);
    }
    archive_read_free(reader);
    return contents;
}

// Use a real Qt file chooser and cancel either Qt's own prompt or the final-name prompt.
static void choose(const QString &path, int *count = nullptr) {
    QTimer::singleShot(40,[path,count] {
        auto *d = qobject_cast<QFileDialog*>(QApplication::activeModalWidget());
        CHECK(d);
        d->setDirectory(QFileInfo(path).absolutePath());
        auto *edit = d->findChild<QLineEdit*>("fileNameEdit");
        CHECK(edit);
        edit->setText(QFileInfo(path).fileName());
        if (count) {
            QTimer::singleShot(50,[count,d=QPointer<QFileDialog>(d)] {
                auto *box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
                CHECK(box);
                ++*count;
                box->reject();
                if (d) QTimer::singleShot(10,d,&QDialog::reject);
            });
        }
        QMetaObject::invokeMethod(d,"accept");
    });
}

struct StudioTest {
    static void displays(const QDir &root) {
        const auto dir=qEnvironmentVariable("STUDIO_BOARD_CAPTURE");
        auto capture=[&](QWidget *widget,const QString &name) {
            if (!dir.isEmpty()) CHECK(widget->grab().save(QDir(dir).filePath(name+".png")));
        };
        auto sample=[&](const QString &name,const QByteArray &app) {
            if (!dir.isEmpty()) CHECK(writeBytesToFile(QDir(dir).filePath(name+".py"),app).isEmpty());
        };
        Editor host;
        host.resize(1200,750);
        host.show();
        host.newProject(false,Starter::Exploration,root.filePath("BeaconRun"));
        const auto manifest=host.project;
        CHECK(GameTarget::read({}).display.id==3 && !GameTarget::read({}).automatic);
        CHECK(GameTarget::read(projectInfo(manifest)).automatic);
        auto select=[&](int id,int previewId,bool save) {
            QTimer::singleShot(40,[&] {
                auto *dialog=qobject_cast<QDialog*>(QApplication::activeModalWidget());
                CHECK(dialog);
                auto *box=dialog->findChild<QComboBox*>("TargetBoard");
                auto *preview=dialog->findChild<QComboBox*>("PreviewBoard");
                CHECK(box && preview && box->count()==23 && preview->count()==23);
                box->setCurrentIndex(box->findData(id));
                CHECK(preview->isVisible()==(id<0));
                if (id<0) preview->setCurrentIndex(preview->findData(previewId));
                QTest::qWait(30);
                if (id<0 && previewId==9) capture(dialog,"board-settings");
                if (id==12) capture(dialog,"board-fixed");
                auto *buttons=dialog->findChild<QDialogButtonBox*>();
                buttons->button(save ? QDialogButtonBox::Save : QDialogButtonBox::Cancel)->click();
            });
            for(auto *action:host.findChildren<QAction*>()) if(action->text()=="Project Settings…") {
                action->trigger();
                return;
            }
            qFatal("Missing project settings");
        };
        select(-1,9,true);
        select(12,0,false);
        host.openDocument(manifest);
        host.changeMode(Preview::Playing);
        auto *view=host.playView();
        CHECK(view->isPlaying() && view->world.target.automatic);
        CHECK(view->world.target.display.size()==QSize(240,135));
        QTest::qWait(65);
        capture(view,"board-play");
        QString error;
        auto room=buildPicoCalcApp(view->world,host.library,error);
        CHECK(error.isEmpty() && room.contains("TARGET_SIZE = None"));
        sample("AutoRoom",room);
        host.changeMode(Preview::Editing);
        select(9,0,true);
        CHECK(GameTarget::read(projectInfo(manifest)).display.id==9);
        host.openDocument(manifest);
        const auto zip=root.filePath("BeaconRun.zip");
        choose(zip);
        host.buildApp(Editor::BuildTarget::Package);
        const auto files=unzip(zip);
        CHECK(files["README.txt"].contains("Cardputer"));
        CHECK(files["picoware/apps/games/Game_BeaconRun.py"].contains("TARGET_SIZE = (240, 135)"));
        CHECK(host.buildLog.contains("Cardputer"));
        host.buildWindow->resize(760,620);
        QTest::qWait(45);
        capture(host.buildWindow,"board-package");
        host.buildWindow->hide();
        host.buildApp(Editor::BuildTarget::Check);
        QTest::qWait(45);
        capture(host.buildWindow,"board-check");
        host.buildWindow->hide();
        host.newProject(false,Starter::Tiles,root.filePath("Gems"));
        select(-1,12,true);
        host.togglePlayAction->trigger();
        CHECK(host.tileWorkspace && host.tileWorkspace->screen().monochrome());
        QTest::qWait(40);
        capture(host.tileWorkspace,"board-tiles");
        host.stop->click();
        auto tiles=starterWorld(Starter::Tiles);
        tiles.flow=flow::defaults(tiles);
        tiles.flow["start"]=QJsonObject{{"kind","start"},{"to",QJsonArray{"n2"}}};
        tiles.flow["n2"]=QJsonObject{{"kind","menu"},{"title","Gem Trail"},
            {"art",flow::encodePicture(QImage(":/packaging/studio.png"))},
            {"choices",QJsonArray{"Play","Exit"}},{"to",QJsonArray{"n1","n3"}}};
        tiles.flow["n3"]=QJsonObject{{"kind","exit"},{"to",QJsonArray{}}};
        CHECK(flow::validate(tiles.flow).isEmpty());
        tiles.target=GameTarget::read(projectInfo(host.project));
        const auto app=buildPicoCalcApp(tiles,host.library,error);
        CHECK(error.isEmpty() && app.contains("TARGET_BOARD = -1"));
        sample("AutoTiles",app);
        tiles.target.display=gameDisplays[0];
        CHECK(buildPicoCalcApp(tiles,host.library,error)==app);
        tiles.target=GameTarget::read({{"board","auto"},{"grayLevels",4}});
        CHECK(tiles.target.display.levels==4);
        sample("GrayTiles",buildPicoCalcApp(tiles,host.library,error));
        for (const auto &board:gameDisplays) {
            if (board.id==22) continue;
            tiles.target={false,board};
            const auto fixed=buildPicoCalcApp(tiles,host.library,error);
            CHECK(error.isEmpty() && fixed.count("#@img ")==(qMin(board.width,board.height)+3)/4);
            CHECK(fixed.contains("TARGET_BOARD = "+QByteArray::number(board.id)+"\n"));
            sample("Fixed"+QString::number(board.id),fixed);
        }
    }

    static void sceneRibbon() {
        using R=SceneRibbon;
        QSettings prefs("PicoGameEngine","SceneStudio");
        Editor w;
        auto *r=w.ribbon;
        w.resize(1540,900);
        w.show();
        auto settle=[] {QTest::qWait(46);};
        auto button=[&](QString label)->QAbstractButton*{
            for(auto *b:r->findChildren<QAbstractButton*>())
                if(b->isVisible() && b->text()==label)return b;
            return nullptr;
        };
        auto capture=[&](QString name,QWidget *widget){
            auto path=qEnvironmentVariable("STUDIO_TEST_SCREENSHOTS");
            if(!path.isEmpty())CHECK(widget->grab().save(QDir(path).filePath(name+".png")));
        };
        auto checkIcons=[&] {
            for(auto *b:r->findChildren<QAbstractButton*>()) {
                if(!b->isVisible() || b->text().isEmpty() || b->window()!=w.window())continue;
                if(b->icon().isNull())qFatal("Missing ribbon icon for %s",qPrintable(b->text()));
                CHECK(!b->icon().pixmap(16,16).isNull());
            }
        };
        auto tab=[&](R::Tab i) {
            r->tabs->setCurrentIndex(i);settle();
            CHECK(r->tabs->currentIndex()==i);
            capture("ribbon-"+r->tabs->tabText(i),r);
            checkIcons();
            if(r->tabs->isVisible())for(int t=0;t<r->tabs->count();++t)
                if(r->tabs->isTabVisible(t))CHECK(r->tabs->rect().contains(r->tabs->tabRect(t)));
        };
        settle();
        CHECK(button("Add Asset") && w.play->isVisible());
        const int full=r->height();
        w.changeSelection({0,1},SelectOperation::Replace);settle();
        auto *space=button("Space X");
        CHECK(space && !space->isEnabled() && space->toolTip().contains("three free props"));
        w.changeSelection({0,1,2},SelectOperation::Replace);settle();
        CHECK(space->isEnabled() && button("Align Z"));
        button("Align Z")->click();
        space->click();settle();
        const auto &objects=w.scene.objects;
        CHECK(objects[0].position.y()==objects[1].position.y() && objects[1].position.y()==objects[2].position.y());
        QList<double> xs;
        for(int i:{0,1,2})xs<<objects[i].position.x();
        std::sort(xs.begin(),xs.end());
        CHECK(qAbs(xs[1]*2-xs[0]-xs[2])<0.001);
        capture("ribbon-arrange",r);checkIcons();
        tab(R::View);
        tab(R::Insert);
        auto *gallery=qobject_cast<QToolButton*>(button("Gallery ▾"));
        CHECK(gallery && gallery->menu());
        int count=w.scene.objects.size();
        gallery->menu()->popup(w.mapToGlobal(QPoint(100,180)));settle();
        auto *items=gallery->menu()->findChild<QListWidget*>();
        CHECK(items && items->count() && !items->item(0)->icon().isNull());
        items->itemClicked(items->item(0));settle();
        CHECK(w.scene.objects.size()==count+1 && r->tabs->currentIndex()==R::Design);
        tab(R::City);CHECK(button("Add road segment…"));
        tab(R::Terrain);CHECK(button("Generate") && !button("Sculpt")->isEnabled());
        tab(R::Build);CHECK(button("Check Game"));
        tab(R::Gameplay);CHECK(button("Game Flow") && !button("Game Flow")->isEnabled());
        auto *presets=qobject_cast<QToolButton*>(button("Presets ▾"));
        CHECK(presets && presets->menu());
        presets->menu()->popup(w.mapToGlobal(QPoint(100,190)));settle();
        auto *entries=presets->menu()->findChild<QListWidget*>();
        CHECK(entries && entries->count() && !entries->item(0)->icon().isNull());
        capture("ribbon-presets",entries);
        presets->menu()->close();
        button("Node Editor")->click();w.nodeEditor->showSceneRules();settle();
        capture("ribbon-rules",r);checkIcons();
        CHECK(button("Add Rule"));
        button("Add Rule")->click();settle();
        CHECK(button("Duplicate Nodes") && button("Duplicate Nodes")->isEnabled());
        CHECK(button("Arrange Nodes") && button("Arrange Nodes")->isEnabled());
        button("Arrange Nodes")->click();settle();
        w.nodePanel->toggleAction()->setChecked(false);settle();
        tab(R::Design);
        w.select(0);settle();
        CHECK(button("Object Nodes") && !button("Align X"));
        const auto wide=r->state();
        auto custom=wide;
        custom["pins"]=QStringList{"Project › Game Flow"};
        custom["hidden"]=QStringList{"0/Create"};
        custom["mode"]=int(R::Compact);
        r->restore(custom);settle();
        CHECK(!button("Add Asset") && button("More…") && button("Game Flow"));
        CHECK(r->height()<full);
        r->persist();
        {
            Editor reopened;
            CHECK(reopened.ribbon->state()==custom);
        }
        r->restore(wide);r->persist();settle();
        CHECK(button("Add Asset") && !button("Game Flow"));
        r->setMode(R::Compact);settle();
        w.resize(825,680);settle();
        CHECK(button("More…") && w.play->isVisible() && r->modeButton->isVisible());
        auto *overflow=qobject_cast<QToolButton*>(button("More…"))->menu();
        overflow->aboutToShow();
        CHECK(!overflow->actions().isEmpty());
        capture("ribbon-compact",r);
        if(!r->tabs->isVisible())CHECK(button("Design ▾"));
        w.resize(665,670);settle();
        for(auto *b:{w.play,r->modeButton,r->search,r->problems})
            CHECK(r->rect().contains(QRect(b->mapTo(r,QPoint()),b->size())));
        w.resize(1540,790);settle();
        CHECK(r->tabs->isVisible());
        const int compact=r->height();
        r->setMode(R::Collapsed);settle();
        CHECK(!button("Add Asset") && w.play->isVisible() && r->height()<compact);
        QTest::mouseClick(r->tabs,Qt::LeftButton,{},r->tabs->tabRect(0).center());settle();
        CHECK(button("Add Asset"));
        QTest::mouseClick(r->tabs,Qt::LeftButton,{},r->tabs->tabRect(0).center());settle();
        CHECK(!button("Add Asset"));
        r->setMode(R::Expanded);settle();
        w.activateWindow();settle();
        QTest::keyClick(&w,Qt::Key_F10);QTest::keyClick(&w,Qt::Key_5);settle();
        CHECK(r->tabs->currentIndex()==R::Gameplay);
        QTest::keyClick(&w,Qt::Key_A);settle();
        CHECK(w.nodeEditor->isVisible());
        w.nodePanel->toggleAction()->setChecked(false);settle();
        w.nodeEditor->reload();
        w.setDocument(starterWorld(Starter::Tiles).rooms.first(),{},{});settle();
        CHECK(r->tiles->isVisible() && !r->tabs->isTabVisible(R::Terrain));
        capture("ribbon-tiles",r);checkIcons();
        tab(R::Gameplay);CHECK(!button("Game Settings") && button("Node Editor"));
        w.setDocument(starterScene(),{},{});settle();
        CHECK(r->tabs->isTabVisible(R::Insert) && button("Add Asset"));
        prefs.remove("ribbon");
        prefs.remove("commands/pins");
    }

    static void dockRestart() {
        QSettings prefs("PicoGameEngine","SceneStudio");
        // Tests run with an isolated settings directory. Exercise real closeEvent
        // and constructor serialization, including the native Qt splitter state.
        const QSize desktop(2110,1398);
        using Layout = QMap<QString,QRect>;
        auto layout=[](Editor &w) {
            Layout result;
            for (auto *dock : w.findChildren<QDockWidget *>(QString(),Qt::FindDirectChildrenOnly))
                if (dock->isVisible() && !dock->isFloating()) result[dock->objectName()]=dock->geometry();
            return result;
        };
        auto dock=[](CanvasPanel *panel,QString command) {
            panel->open();
            for(auto *action:panel->findChildren<QAction*>()) if(action->text()==command) {
                action->trigger();
                auto *parent=qobject_cast<QDockWidget*>(panel->parentWidget());
                CHECK(parent);
                return parent;
            }
            qFatal("Missing panel action %s",qPrintable(command));
        };
        Layout saved;
        {
            Editor w;
            w.resize(desktop);
            w.show();
            QTest::qWait(50);
            auto *objects=dock(w.panels.first(),"Dock Left");
            auto *library=dock(w.libraryPanel,"Dock Left");
            auto *inspector=dock(w.inspectorPanel,"Dock Right");
            auto *nodes=dock(w.nodePanel,"Dock Bottom");
            QTest::qWait(250);
            w.resizeDocks({library,w.previewDock,inspector},{323,1413,362},Qt::Horizontal);
            w.resizeDocks({nodes,w.previewDock},{437,822},Qt::Vertical);
            w.resizeDocks({objects,library},{299,509},Qt::Vertical);
            QTest::qWait(250);
            saved=layout(w);
            CHECK(saved.size()==5 && library->width()>300 && nodes->height()>390);
            CHECK(w.close());
        }
        {
            Editor w;
            w.show();
            QTest::qWait(80);
            CHECK(w.size()==desktop && layout(w)==saved);
            CHECK(w.close());
        }
        {
            // Existing installations have the splitters but no window size.
            // Simulate a tiling window manager assigning the size on first show.
            prefs.remove("canvas/size");
            Editor w;
            w.show();
            w.resize(desktop);
            QTest::qWait(100);
            CHECK(layout(w)==saved);
            w.nodePanel->toggleAction()->setChecked(false);
            QTest::qWait(250);
            CHECK(w.close());
        }
        {
            Editor w;
            w.show();
            QTest::qWait(60);
            CHECK(!w.nodePanel->toggleAction()->isChecked());
            w.nodePanel->open();
            QTest::qWait(250);
            auto *nodes=qobject_cast<QDockWidget*>(w.nodePanel->parentWidget());
            CHECK(nodes && nodes->height()==saved.value("Dock_NodeEditor").height());
            CHECK(nodes->maximumHeight()>nodes->height() && nodes->minimumHeight()<nodes->height());
        }
        prefs.remove("canvas");
        prefs.remove("panels");
        const auto screenshots=qEnvironmentVariable("STUDIO_TEST_SCREENSHOTS");
        if(!screenshots.isEmpty()) {
            Editor w;
            QTemporaryDir project;
            CHECK(project.isValid());
            w.newProject(false,Starter::Exploration,QDir(project.path()).filePath("Beacon Run"));
            w.resize(1540,930);
            w.show();
            auto capture=[&](QString name,QWidget *widget){
                QTest::qWait(175);
                CHECK(widget->grab().save(QDir(screenshots).filePath(name+".png")));
            };
            w.select(-1);
            capture("canvas-workspace",&w);
            w.ribbon->tabs->setCurrentIndex(SceneRibbon::Gameplay);
            capture("gameplay-toolbar",w.ribbon);
            w.ribbon->tabs->setCurrentIndex(SceneRibbon::Design);
            w.helpPanel->open();
            capture("help-docked",&w);
            w.helpPanel->toggleAction()->setChecked(false);
            w.resize(1050,770);
            w.changeView(2);w.openLibrary();
            capture("compact-split",&w);
            w.changeView(0);w.resize(1540,930);
            w.assetBrowser->findAsset("house");
            capture("library",&w);
            w.inspectorPanel->open();
            w.assetBrowser->findChild<QLineEdit*>()->setText("crate");
            w.select(2);
            capture("floating-panels",&w);
            w.assetBrowser->findChild<QLineEdit*>()->clear();
            auto *library=dock(w.libraryPanel,"Dock Left");
            auto *inspector=dock(w.inspectorPanel,"Dock Right");
            QTest::qWait(250);
            w.resizeDocks({library,w.previewDock,inspector},{308,930,290},Qt::Horizontal);
            QTest::qWait(250);
            CHECK(w.grab().save(QDir(screenshots).filePath("docked-panels.png")));
            QTimer::singleShot(100,&w,[&]{
                auto *workspace=dynamic_cast<author::Workspace*>(w.findChild<QWidget*>("AssetWorkspace"));
                CHECK(workspace);
                capture("asset-tools",workspace);
                workspace->leave();
            });
            w.openAsset("crate");
        }
    }

    static void liveNodes(Editor &host) {
        host.setDocument(starterScene(),{},{});
        host.nodePanel->open();
        host.nodeEditor->showSceneRules();
        QTest::qWait(50);
        auto *feedback=host.nodeEditor->findChild<QLabel*>("NodeFeedback");
        QAction *live=nullptr;
        for (auto *action:host.findChildren<QAction*>())
            if (action->text()=="Live node updates") live=action;
        studio_nodes::Canvas *canvas=nullptr;
        for (auto *widget:host.nodeEditor->findChildren<QWidget*>())
            if (auto *c=dynamic_cast<studio_nodes::Canvas*>(widget); c && !c->eventTools) canvas=c;
        CHECK(canvas && feedback && live && !live->isChecked());
        const QJsonArray rows{QJsonArray{"signal:ping","always","","add","coins=1"}};
        canvas->append(studio_nodes::fromRules(rows));
        CHECK(host.nodeEditor->pending() && host.scene.rules.isEmpty());
        live->trigger();
        CHECK(host.scene.rules==rows && !host.nodeEditor->pending() && host.isWindowModified());
        host.history.undo();
        CHECK(host.scene.rules.isEmpty() && canvas->graph.isEmpty());
        host.history.redo();
        CHECK(host.scene.rules==rows && !canvas->graph.isEmpty());
        host.play->click();
        CHECK(host.playView()->isPlaying());
        auto *state=host.playView()->liveState();
        state->room.cues<<"ping";
        QTest::qWait(120);
        CHECK(state->counters.value("coins")==1);
        canvas->checkpoint();
        canvas->graph.last().value="coins=3";
        canvas->refresh();
        CHECK(host.playView()->isPlaying() && !host.nodeEditor->pending());
        state->room.cues<<"ping";
        QTest::qWait(120);
        CHECK(state->counters.value("coins")==4);
        const auto valid=host.scene.rules;
        canvas->checkpoint();
        canvas->graph.last().input=-1;
        canvas->refresh();
        CHECK(host.nodeEditor->pending() && host.scene.rules==valid && feedback->isVisible());
        CHECK(feedback->text().contains("Connect the red input"));
        state->room.cues<<"ping";
        QTest::qWait(120);
        CHECK(state->counters.value("coins")==7);
        host.stop->click();
        host.play->click();
        CHECK(!host.playView()->isPlaying() && canvas->current()==canvas->graph.size()-1);
        host.buildLog="Build check passed";
        host.buildApp(Editor::BuildTarget::Check);
        CHECK(host.buildLog.contains("did not run") && !host.buildLog.contains("passed"));
        host.buildWindow->hide();
        const auto screenshots=qEnvironmentVariable("STUDIO_TEST_SCREENSHOTS");
        if (!screenshots.isEmpty()) {
            host.nodeEditor->showSceneRules();
            QTest::qWait(90);
            CHECK(host.nodeEditor->grab().save(QDir(screenshots).filePath("live-nodes.png")));
        }
        host.scanProblems();
        CHECK(host.problems->isVisible() && host.issues.size()>=2 && host.retryButton->isVisible());
        const auto edits=host.nodeEditor->draftData();
        CHECK(edits.contains("graph"));
        {
            SceneRecovery saved;
            CHECK(saved.snapshot({}, {},serialize(host.scene,host.library),edits));
        }
        auto records=SceneRecovery::available();
        CHECK(records.size()==1);
        SceneRecovery reader;
        QString file,project,error;Scene restored;Library library=host.library;QJsonObject draft;
        CHECK(reader.claim(records.first(),file,project,library,restored,error,&draft));
        CHECK(draft==edits && restored.rules==valid);
        reader.clear();
        // Exercise the same restoration path that a reopened editor uses.
        {
            Editor recovered;
            recovered.setDocument(restored,{},{});
            recovered.nodeEditor->restoreDraft(draft);
            CHECK(recovered.nodeEditor->pending() && recovered.nodeEditor->draftData()==draft);
            recovered.scanProblems();
            CHECK(recovered.issues.size()>=2 && recovered.scene.rules==valid);
        }
        host.locateIssue(host.issues.first());
        CHECK(canvas->current()==canvas->graph.size()-1);
        if(!screenshots.isEmpty()) {
            QTest::qWait(100);
            CHECK(host.problems->grab().save(QDir(screenshots).filePath("problems.png")));
        }
        canvas->history(true);
        CHECK(!host.nodeEditor->pending() && host.scene.rules==valid && host.nodeEditor->blockingIssue().isEmpty());
        live->trigger();
        CHECK(!feedback->isVisible());
        host.scanProblems();
        // The fixture sends ping from the test harness, so its unused-handler warning remains.
        CHECK(std::all_of(host.issues.cbegin(),host.issues.cend(),[](const auto &i){return i.warning;}));
        host.retryButton->click();
        CHECK(host.buildLog.contains("Build check passed") && host.buildReports.size()>=2);
        host.buildWindow->hide();
        host.problems->hide();
    }

    static void workflows(Editor &host,const QDir &sandbox) {
        host.setDocument(starterScene(),{},{});
        auto action=[&](QString name)->QAction* {
            for(auto *a:host.findChildren<QAction*>()) if(a->text()==name)return a;
            qFatal("Missing action %s",qPrintable(name));
        };
        auto *debug=action("Debug Scene");
        CHECK(debug->shortcut()==QKeySequence(Qt::Key_F7));
        CHECK(action("World Map…")->shortcut()==QKeySequence("Ctrl+Shift+M"));
        CHECK(action("Play Game")->shortcut()==QKeySequence(Qt::Key_F9));
        CHECK(action("Check Game Compatibility")->shortcut()==QKeySequence(Qt::Key_F8));
        CHECK(action("Package and Reveal")->shortcut()==QKeySequence("Ctrl+Shift+F8"));
        CHECK(!studio_commands::conflict(&host,debug,QKeySequence(Qt::Key_F9)).isEmpty());
        host.roomsDock->show();
        debug->trigger();
        CHECK(host.preview->isPlaying());
        host.focusGame->trigger();
        CHECK(host.roomsDock->isHidden());
        host.stop->click();
        CHECK(!host.roomsDock->isHidden() && !host.focusGame->isChecked());
        host.roomsDock->hide();
        for(auto *d:host.findChildren<QDialog*>()) if(d->windowTitle()=="Play Inspector")d->hide();
        QTimer::singleShot(60,&host,[&]{
            auto *d=QApplication::activeModalWidget();CHECK(d && d->windowTitle()=="Command palette");
            auto *input=d->findChild<QLineEdit*>();CHECK(input);
            input->setText("project");
            auto *results=d->findChild<QListWidget*>();CHECK(results && results->count()>1);
            const auto dir=qEnvironmentVariable("STUDIO_TEST_SCREENSHOTS");
            if(!dir.isEmpty())CHECK(d->grab().save(QDir(dir).filePath("commands.png")));
            d->close();
        });
        action("Command palette…")->trigger();
        QTimer::singleShot(60,&host,[&]{
            auto *wizard=qobject_cast<QWizard*>(QApplication::activeModalWidget());
            CHECK(wizard && wizard->currentId()==0);
            wizard->findChild<QListWidget*>()->setCurrentRow(3);
            wizard->next();
            const auto fields=wizard->currentPage()->findChildren<QLineEdit*>();
            CHECK(fields.size()==2);
            fields.last()->setText(sandbox.path());fields.first()->setText("Quick Start");
            auto *quick=wizard->button(QWizard::CustomButton1);
            CHECK(quick && quick->isVisible() && quick->isEnabled());
            for(auto which:{QWizard::CustomButton1,QWizard::BackButton,QWizard::FinishButton,QWizard::CancelButton})
                CHECK(!wizard->button(which)->icon().isNull());
            const auto dir=qEnvironmentVariable("STUDIO_TEST_SCREENSHOTS");
            if(!dir.isEmpty()) CHECK(wizard->grab().save(QDir(dir).filePath("create-play.png")));
            quick->click();
        });
        host.startGame->trigger();
        CHECK(host.preview->isPlaying() && host.roomList->count()>=2);
        host.stop->click();
        auto path=host.roomList->item(host.roomList->currentRow()==0?1:0)->text();
        host.openRoom(path);
        CHECK(relativeProjectScene(host.project,host.file)==path);
        auto draft=QJsonObject{{"start",QJsonObject{{"kind","start"},{"to",QJsonArray{""}}}}};
        host.nodeEditor->flowEditor->restoreDraft(draft);
        CHECK(host.nodeEditor->draftData()["flow"].toObject()==draft);
        host.scanProblems();CHECK(!host.issues.isEmpty());
        host.setDocument(starterScene(),{},{});
        CHECK(!host.nodeEditor->pending());
        ObjectEvent pickup;pickup.trigger="touch";pickup.id="initial";pickup.give="Coin";
        host.scene.objects[0].event=pickup;
        host.select(0);
        host.changeSelection({0,1,2},SelectOperation::Replace);
        const auto initial=serialize(host.scene,host.library);
        QTimer::singleShot(50,&host,[]{
            auto *ask=qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
            CHECK(ask && ask->windowTitle()=="Copy prop behavior");
            ask->button(QMessageBox::Ok)->click();
        });
        host.batchProps();
        CHECK(host.scene.objects[1].event.give=="Coin" && host.scene.objects[2].event.give=="Coin");
        CHECK(!host.scene.objects[1].event.id.isEmpty() && host.scene.objects[1].event.id!=host.scene.objects[2].event.id);
        host.history.undo();
        CHECK(serialize(host.scene,host.library)==initial);
        QJsonObject graph{
            {"start",QJsonObject{{"kind","start"},{"to",QJsonArray{"a"}}}},
            {"a",QJsonObject{{"kind","fade"},{"to",QJsonArray{"b"}}}},
            {"b",QJsonObject{{"kind","fade"},{"to",QJsonArray{"a"}}}},
            {"c",QJsonObject{{"kind","splash"},{"to",QJsonArray{""}}}}};
        auto issues=studio_checks::projectIssues({}, {},host.scene,host.library,&graph);
        CHECK(issues.size()>=3);
        CHECK(std::any_of(issues.begin(),issues.end(),[](auto i){return i.cycle.size()==2;}));
        PlayState state;
        QSet<QString> items;
        QString message,ending;
        RuleContext ctx{items,message,ending};
        ctx.run(QJsonArray{QJsonArray{"start","count","Key=2","finish","done"}},"start",state);
        CHECK(ending.isEmpty() && state.executionLog.first().contains("Key=2 · actual 0"));
        for(int i=0;i<130;++i)state.record(QString::number(i));
        CHECK(state.executionLog.size()==120 && state.executionLog.first()=="129");
        state.slot="test";
        CHECK(state.readSlot("missing").isEmpty() && state.slotError.contains("No save"));
        CHECK(!state.writeSlot("big",QJsonObject{{"field",QString(66000,'x')}}) && state.slotError.contains("64 KiB"));
        CHECK(state.writeSlot("test",QJsonObject{{"key",1}}) && state.slotError.isEmpty());
        CHECK(state.readSlot("test")["key"]==1);
        const auto root=QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)+"/play-saves";
        QFile damaged(root+"/"+QCryptographicHash::hash("test",QCryptographicHash::Sha256).toHex()+"-test.json");
        CHECK(damaged.open(QIODevice::WriteOnly));damaged.write("{");damaged.close();
        CHECK(state.readSlot("test").isEmpty() && state.slotError.contains("Corrupt"));
    }

    static void logging(Editor &host) {
        QFile log(StudioLog::path());
        CHECK(log.open(QIODevice::ReadWrite) && log.readAll().contains("started on"));
        CHECK(log.resize(1024 * 1024));
        log.close();
        qWarning("Diagnostic rotation test");
        CHECK(QFile::exists(StudioLog::path() + ".1"));
        for (auto *action : host.findChildren<QAction*>()) {
            if (action->text() != "View Log…") continue;
            QTimer::singleShot(50, [] {
                auto *dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
                CHECK(dialog);
                auto *text = dialog->findChild<QPlainTextEdit*>();
                CHECK(text && text->isReadOnly() && text->toPlainText().contains("Diagnostic rotation test"));
                qInfo("Diagnostic refresh test");
                for (auto *b : dialog->findChildren<QPushButton*>())
                    if (b->text() == "Refresh") b->click();
                CHECK(text->toPlainText().contains("Diagnostic refresh test"));
                dialog->accept();
            });
            action->trigger();
            return;
        }
        qFatal("Missing View Log command");
    }

    static void textures(Editor &host, const QDir &root) {
        Library library;
        author::Workspace w(&host, library, {}, -1);
        w.setGeometry(host.rect());
        w.show();
        w.selection->setCurrentIndex(author::Islands);
        w.tabs->setCurrentIndex(author::TextureMode);
        CHECK(w.currentPick().mode == author::Triangles && w.currentPick().items.isEmpty());
        auto click = [&](const QString &label) {
            for (auto *b : w.findChildren<QPushButton*>())
                if (b->text() == label || b->accessibleName() == label) {
                    b->click();
                    return;
                }
            qFatal("Missing command %s", qPrintable(label));
        };
        auto &doc = w.state.doc;
        w.startGenerator();
        w.tabs->setCurrentIndex(author::TextureMode);
        const auto recipe = doc.generator;
        CHECK(!recipe.isEmpty() && doc.mapped);
        const auto originalUVs = doc.compile("Tree", false).uv;
        const auto generatedRevision = w.revision;
        w.uvMove[0]->setValue(.125);
        click("Apply UV transform");
        CHECK(doc.generator.isEmpty());
        w.undo->trigger();
        w.uvMove[0]->setValue(0);
        click("Apply UV transform");
        click("Project UVs");
        CHECK(doc.generator == recipe && w.revision == generatedRevision && w.redo->isEnabled());
        CHECK(doc.compile("Tree", false).uv == originalUVs);
        w.redo->trigger();
        CHECK(doc.generator.isEmpty() && doc.compile("Tree", false).uv != originalUVs);

        w.uvMove[0]->setValue(.125);
        w.uvMove[1]->setValue(.25);
        w.uvScale->setValue(.5);
        w.uvAngle->setValue(90);
        w.projection->setCurrentIndex(2);
        w.load(nullptr);
        CHECK(w.uvMove[0]->value() == 0 && w.uvMove[1]->value() == 0 && w.uvScale->value() == 1 &&
              w.uvAngle->value() == 0 && w.projection->currentIndex() == 0);
        w.useTool("Delete");
        w.tabs->setCurrentIndex(author::TextureMode);
        const auto emptyRevision = w.revision;
        CHECK(doc.mesh.isEmpty());
        for (auto command : {"Project UVs", "Apply UV transform", "Check UVs"}) {
            click(command);
            CHECK(w.status->text().contains("Create a mesh") && !doc.mapped && w.revision == emptyRevision);
        }
        w.load(nullptr);
        w.tabs->setCurrentIndex(author::TextureMode);
        click("Apply UV transform");
        CHECK(doc.mapped && w.revision == 1);
        click("Project UVs");
        CHECK(w.revision == 1);
        CHECK(author::checkUVs(doc.mesh).contains("overlap"));
        CHECK(author::checkUVs(doc.mesh.mid(0, 2)).contains("passed")); // shared diagonal
        w.uvMove[0]->setValue(.125);
        click("Apply UV transform");
        CHECK(author::checkUVs(doc.mesh).contains("outside"));
        auto flat = doc.compile("Mapped", false);
        CHECK(flat.texture.isEmpty() && flat.uv.size() == 12 * 24);
        QStringList errors;
        auto path = root.filePath("Mapped.sprite3d");
        CHECK(author::exportAsset(flat, path, true).isEmpty());
        CHECK(importAssets({path}, library, errors) == QStringList{flat.key()} && errors.isEmpty());
        CHECK(author::Document::fromAsset(library[flat.key()]).compile("Mapped", false).uv == flat.uv);

        w.chooseColor(qRgb(6,168,141));
        click("New Texture");
        CHECK(doc.compile("Mapped", false).uv == flat.uv);
        CHECK(doc.texture == author::readTexture(author::textureBytes(doc.texture)));
        const auto unpainted = doc.texture;
        w.inspector->toggleAction()->setChecked(false);
        w.toolsPanel->restore({{"visible", true}, {"placed", true}, {"size", QSize(325, 752)},
                               {"anchor", QPointF(.37, .65)}});
        auto *canvas = w.canvas;
        QTest::qWait(40);
        const QRect tools(canvas->mapFromGlobal(w.toolsPanel->mapToGlobal(QPoint())), w.toolsPanel->size());
        CHECK(w.toolsPanel->isVisible() && !canvas->pixels.isEmpty() && !canvas->imageArea.intersects(tools));
        click("Show UV Inspector");
        CHECK(w.inspector->isVisible());
        w.resize(900, 650);
        w.toolsPanel->fitToCanvas();
        w.inspector->fitToCanvas();
        QTest::qWait(40);
        const auto texturePane = canvas->imageArea;
        CHECK(texturePane.height() > 150 && texturePane.bottom() < canvas->height() / 2);
        const auto modelCenter = QPoint(texturePane.center().x(), texturePane.bottom() + texturePane.height() / 2);
        QTest::mouseClick(canvas, Qt::LeftButton, {}, modelCenter);
        CHECK(w.currentPick().items.size() == 1 && doc.texture == unpainted);
        w.currentPick().items.clear();
        w.resize(host.size());
        w.resetPanels();
        QTest::qWait(40);
        const auto point = [canvas](int x, int y) {
            const auto &r = canvas->pixels;
            return (r.topLeft() + QPointF((x + .5) * r.width() / 64, (y + .5) * r.height() / 64)).toPoint();
        };
        w.chooseColor(qRgb(255, 0, 0));
        for (QString tool : {"Line", "Rectangle", "Pencil", "Brush"}) {
            for (auto *action : w.brush->actions())
                if (action->text() == tool) action->trigger();
            CHECK(w.paintTool() == tool);
            QTest::mousePress(canvas, Qt::LeftButton, {}, point(10, 8));
            QTest::mouseMove(canvas, point(30, 30));
            QTest::mouseRelease(canvas, Qt::LeftButton, {}, point(55, 52));
            CHECK(doc.texture.pixel(55, 52) == qRgb(255, 0, 0));
            w.undo->trigger();
            CHECK(doc.texture == unpainted);
        }
        const auto raw = root.filePath("square.rgb565");
        QFile pixels(raw);
        CHECK(pixels.open(QIODevice::WriteOnly) && pixels.write(QByteArray(32768, 'x')) == 32768);
        pixels.close();
        choose(raw);
        w.imageFile(false);
        CHECK(doc.texture.size() == QSize(128,128) && w.textureSize->currentData().toSize() == doc.texture.size());
        w.undo->trigger();
        CHECK(w.textureSize->currentData().toSize() == QSize(64,64));
        w.redo->trigger();
        CHECK(w.textureSize->currentData().toSize() == QSize(128,128));
        auto asset = doc.compile("Square", false);
        path = root.filePath("Square.sprite3d");
        CHECK(author::exportAsset(asset, path, true).isEmpty());
        CHECK(importAssets({path, path+".uv", path+".rgb565"}, library, errors) == QStringList{asset.key()});
        CHECK(errors.isEmpty() && library[asset.key()].textureHeight() == 128);
        Sprite3D sprite;
        CHECK(sprite.fromPath(path.toUtf8().constData()));
        CHECK(applyMaterial(sprite, asset));
        const uint16_t *data = nullptr;
        uint16_t width = 0, height = 0;
        CHECK(sprite.getTexture(data, width, height) && width == 128 && height == 128);
        Scene scene;
        scene.objects.append(Object{asset.key(), {0,0}});
        CHECK(generateHeader(scene, library, "Square").contains(".rgb565\", 128, 128)"));
        QFile corrupted(path + ".uv");
        CHECK(corrupted.open(QIODevice::ReadWrite) && corrupted.write("x", 1) == 1);
        corrupted.close();
        CHECK(importAssets({path}, library, errors).isEmpty() && !errors.isEmpty());

        w.uvScale->setValue(100);
        for (int i = 0; i < 3; ++i) click("Apply UV transform");
        const auto before = doc.compile("Square", false).uv;
        click("Apply UV transform");
        CHECK(w.status->text().contains("cancelled") && doc.compile("Square", false).uv == before);
        doc.texture = QImage(64,64,QImage::Format_ARGB32);
        doc.texture.fill(Qt::red);
        for (int y = 0; y < 64; ++y) doc.texture.setPixel(32,y,qRgb(0,255,0));
        auto &v = doc.mesh[0].v;
        v[0].uv = {.502f,.2f};
        v[1].uv = {.507f,.2f};
        v[2].uv = {.505f,.8f};
        author::colorsFromTexture(doc.mesh, doc.texture);
        CHECK(doc.mesh[0].color == 0x07e0);
        v[1].uv = v[0].uv;
        CHECK(author::checkUVs(doc.mesh).contains("collapsed"));
    }

    static void billboards(const QDir &root) {
        author::Document doc;
        auto &sheet = doc.sheet;
        sheet.frames.fill(QImage(128, 128, QImage::Format_ARGB32), 8);
        sheet.views = 4;
        sheet.facing = -90;
        sheet.fps = 60;
        for (auto &frame : sheet.frames) frame.fill(Qt::transparent);
        bool rejected = false;
        try { doc.compile("Invisible", true); }
        catch (const QString &error) { rejected = error.contains("transparent"); }
        CHECK(rejected);
        sheet.frames[0].setPixel(1, 1, qRgb(0,0,0)); // black is opaque, blank poses are intentional
        auto board = doc.compile("Beacon", true);
        auto path = root.filePath("Beacon.bin");
        CHECK(author::exportAsset(board, path, false).isEmpty());
        Asset copy;
        QString error;
        CHECK(readBillboard(path, copy, error) && copy.pack() == board.pack());
        CHECK(QFile::copy(path, root.filePath("legacy.bin")));
        QFile sidecar(root.filePath("legacy.bin.colliders"));
        CHECK(sidecar.open(QIODevice::WriteOnly) && sidecar.write("PCB1\0\0\0\0", 8) == 8);
        sidecar.close();
        QStringList warnings;
        CHECK(readBillboard(root.filePath("legacy.bin"), copy, error, &warnings));
        CHECK(copy.viewZeroDegrees == 90 && !warnings.isEmpty());
        pico_studio::SceneBillboard animated("Test", board.frames(), {});
        auto first = animated.frameFor(0, 0);
        animated.advanceTime(1.f/30);
        CHECK(animated.frameFor(0, 0) != first);
        animated.advanceTime(1.f/30);
        CHECK(animated.frameFor(0, 0) == first);

        Library library;
        PlayWorld world;
        world.entry = "Hall";
        for (int i = 0; i < 10; ++i) {
            board.name = QString("Board %1").arg(i);
            const auto key = board.key();
            library.insert(key,board);
            world.rooms[world.entry].objects.append(Object{key, {2., double(i)}});
        }
        CHECK(largeRoomWarning(world, library).contains("180 KiB"));
        for (auto &object : world.rooms[world.entry].objects) object.asset = library.firstKey();
        CHECK(largeRoomWarning(world,library).isEmpty()); // share at most four views
    }

    static void replaceModel(Editor &w) {
        w.select(-2);
        CHECK(!w.editBlender->isEnabled());
        CHECK(w.placeAsset("crate",{3,0,2}));
        CHECK(w.editBlender->isEnabled() && !w.editBlender->icon().isNull());
        const int index = w.selected;
        const auto before = serialize(w.scene,w.library);
        QTimer::singleShot(40,[&] {
            auto *editor = static_cast<author::Workspace *>(w.findChild<QWidget*>("AssetWorkspace"));
            CHECK(editor);
            CHECK(editor->libraryAction->text() == "Save to Library and Return to Scene");
            CHECK(editor->libraryAction->shortcut() == QKeySequence("Ctrl+Shift+S"));
            CHECK(editor->undo->shortcuts() == QKeySequence::keyBindings(QKeySequence::Undo));
            CHECK(editor->redo->shortcuts() == QKeySequence::keyBindings(QKeySequence::Redo));
            auto *tabs = editor->findChild<QTabBar*>();
            CHECK(tabs);
            QToolButton *blender = nullptr;
            for (auto *button : editor->findChildren<QToolButton*>())
                if (button->accessibleName()=="Edit in Blender…") blender = button;
            CHECK(blender && blender->isVisible() && blender->isEnabled() && !blender->icon().isNull());
            tabs->setCurrentIndex(author::AnimationMode);
            for (auto *button : editor->findChildren<QPushButton*>())
                if (button->accessibleName()=="Bake in Studio") button->click();
            CHECK(tabs->currentIndex()==author::BillboardMode);
            CHECK(editor->libraryAction->text() == "Save Billboard and Return to Scene");
            CHECK(!blender->isEnabled());
            for (auto *box : editor->findChildren<QComboBox*>())
                if (box->accessibleName()=="Apply changes") {
                    CHECK(box->isEnabled() && box->currentIndex()==author::LibraryOnly);
                    box->setCurrentIndex(author::One);
                }
            auto *save = editor->findChild<QToolButton*>("play");
            CHECK(save && save->isEnabled());
            QTest::keyClick(editor->canvas, Qt::Key_S, Qt::ControlModifier | Qt::ShiftModifier);
            CHECK(!editor->savedKey.isEmpty());
        });
        w.openAsset("crate",index);
        const auto key = w.scene.objects[index].asset;
        CHECK(!w.library.value(key).billboard.isEmpty());
        CHECK(!w.editBlender->isEnabled());
        w.history.undo();
        CHECK(serialize(w.scene,w.library)==before);
        w.history.redo();
        CHECK(w.scene.objects[index].asset==key);
        w.history.undo();
        w.history.undo();
    }

    static void proceduralAssets(Editor &host, const QDir &root) {
        using namespace author;
        for (const auto &g : generators()) {
            auto recipe = g.defaults();
            const auto asset = generate(recipe).compile(g.name, false);
            CHECK(asset.key() == generate(recipe).compile(g.name, false).key());
            CHECK(asset.mesh != generate(g.defaults(314)).compile(g.name, false).mesh);
            CHECK(asset.uv.size() == asset.faces.size() * 24);
            CHECK(Document::fromAsset(asset).generator == recipe);
            Library imported;
            QStringList errors;
            auto path = root.filePath(g.name + ".sprite3d");
            CHECK(exportAsset(asset, path, true).isEmpty());
            CHECK(importAssets({path}, imported, errors) == QStringList{asset.key()} && errors.isEmpty());
            for (bool maximum : {false, true}) {
                for (const auto &p : g.fields) recipe[p.key] = maximum ? p.maximum : p.minimum;
                recipe["uv"] = false;
                const auto doc = generate(recipe);
                CHECK(doc.compile(g.name, false).uv.isEmpty());
                float bottom = 1e6;
                for (const auto &face : doc.mesh) {
                    CHECK(!face.normal().isNull());
                    for (auto v : face.v) bottom = qMin(bottom, v.p.y());
                }
                CHECK(qAbs(bottom) < .0001f);
            }
            recipe[g.fields.first().key] = 100000;
            CHECK(!generatorFor(recipe));
        }
        QTimer::singleShot(90, [&] {
            auto *w = static_cast<Workspace *>(host.findChild<QWidget *>("AssetWorkspace"));
            CHECK(w && !w->state.doc.generator.isEmpty());
            auto *kind = w->findChild<QComboBox *>("GeneratorKind");
            auto *seed = w->findChild<QDoubleSpinBox *>("GeneratorSeed");
            CHECK(kind && seed && kind->currentText() == "Tree" && seed->value() == 42);
            seed->setValue(17);
            kind->activated(kind->findText("Building"));
            CHECK(w->name->text() == "Building 17");
            w->name->setText("Town hall");
            auto *floors = w->findChild<QDoubleSpinBox *>("floors");
            floors->setValue(4);
            CHECK(w->state.doc.generator["floors"] == 4);
            w->history(false);
            CHECK(floors->value() == 2 && w->name->text() == "Town hall");
            w->history(true);
            CHECK(floors->value() == 4);
            auto *presets = w->findChild<QMenu *>("GeneratorPresets");
            presets->aboutToShow();
            QTimer::singleShot(30, [] {
                auto *box = qobject_cast<QInputDialog *>(QApplication::activeModalWidget());
                CHECK(box);
                box->setTextValue("Arcade");
                box->accept();
            });
            presets->actions().first()->trigger();
            kind->activated(kind->findText("Rock"));
            presets->aboutToShow();
            CHECK(presets->actions().last()->text().contains("Arcade"));
            presets->actions().last()->trigger();
            CHECK(floors->value() == 4 && kind->currentText() == "Building" && seed->value() == 17);
            for (auto *b : w->findChildren<QPushButton *>())
                if (b->text() == "Bake to Mesh") b->click();
            CHECK(w->state.doc.generator.isEmpty());
            w->history(false);
            CHECK(w->state.doc.generator["floors"] == 4 && kind->isVisible());
            w->saveAsset();
        });
        host.openAsset({}, -1, Editor::AssetTool::Generate);
        auto key = host.assets->currentKey();
        CHECK(host.assets->currentName() == "Town hall" && host.assets->categories.get(key) == "Buildings");
        const auto stored = readLibrary().value(key);
        CHECK(Document::fromAsset(stored).generator["seed"] == 17);
        Workspace reopened(&host, host.library, key, -1);
        CHECK(reopened.state.doc.generator["floors"] == 4);
        reopened.change([&] { reopened.state.doc.mesh.last().color = 0; });
        CHECK(reopened.state.doc.generator.isEmpty() && host.library.value(key).key() == stored.key());
    }

    static void libraryMenu(Editor &host) {
        host.refreshAssets("house");
        host.openLibrary();
        auto *list = host.assets;
        auto *viewport = list->viewport();
        auto *crate = list->findItems("crate\n", Qt::MatchStartsWith).first();
        list->scrollToItem(crate);
        QTest::qWait(50);
        auto action = [](const QString &label) {
            auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
            CHECK(menu && menu->objectName() == "AssetMenu");
            for (auto *a : menu->actions()) if (a->text() == label) return a;
            qFatal("Missing library action");
        };
        auto activate = [&](const QString &name) {
            auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
            auto *a = action(name);
            CHECK(a->isEnabled());
            menu->setActiveAction(a);
            QTest::keyClick(menu, Qt::Key_Return);
        };
        auto enterName = [](QString name) {
            QTimer::singleShot(40, [name] {
                auto *dialog = qobject_cast<QInputDialog *>(QApplication::activeModalWidget());
                CHECK(dialog);
                dialog->setTextValue(name);
                dialog->accept();
            });
        };
        QTimer::singleShot(40, [&] {
            CHECK(list->currentKey() == "crate");
            CHECK(!action("Delete from Library…")->isEnabled() && !action("Rename in Library…")->isEnabled());
            CHECK(action("Generate Asset…")->isEnabled());
            CHECK(action("Edit in Blender…")->isEnabled() && action("Add to scene")->isEnabled());
            enterName("Menu crate");
            activate("Duplicate…");
        });
        const auto pos = list->visualItemRect(crate).center();
        QContextMenuEvent rightClick(QContextMenuEvent::Mouse, pos, viewport->mapToGlobal(pos));
        QApplication::sendEvent(viewport, &rightClick);
        CHECK(list->currentName() == "Menu crate");
        const auto key = list->currentKey();
        CHECK(readLibrary().contains(key) && list->categories.get(key) == "Props");
        CHECK(bundledAsset(exitBeaconAsset().key()));
        enterName("Library crate");
        QTest::keyClick(list, Qt::Key_F2);
        CHECK(list->currentName() == "Library crate" && list->currentKey() == key);
        QTimer::singleShot(40, [&] { activate("Add to Favorites"); });
        QTest::keyClick(list, Qt::Key_F10, Qt::ShiftModifier);
        CHECK(list->favorite());
        CHECK(host.placeAsset(key, {1, 0, 1}));
        const auto snapshot = serialize(host.scene, host.library);
        auto confirm = [](bool erase) {
            QTimer::singleShot(40, [erase] {
                auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
                CHECK(box && box->text().contains("Library crate"));
                CHECK(box->defaultButton() == box->button(QMessageBox::Cancel));
                if (!erase) QTest::keyClick(box, Qt::Key_Return);
                else for (auto *button : box->buttons())
                    if (box->buttonRole(button) == QMessageBox::DestructiveRole) { button->click(); return; }
            });
        };
        confirm(false);
        QTest::keyClick(list, Qt::Key_Delete);
        CHECK(readLibrary().contains(key) && list->favorite() && list->currentKey() == key);
        QTimer::singleShot(40, [&] {
            CHECK(action("Select in Scene (1)")->isEnabled());
            confirm(true);
            activate("Delete from Library…");
        });
        QTest::keyClick(list, Qt::Key_Menu);
        CHECK(!readLibrary().contains(key) && list->removed.contains(key) && list->currentKey() != key);
        CHECK(list->categories.get(key).isEmpty() && serialize(host.scene, host.library) == snapshot);
        host.history.undo();
        host.history.redo();
        CHECK(serialize(host.scene, host.library) == snapshot);
        host.history.undo();
        auto fresh = readLibrary();
        Scene scene;
        QString error;
        CHECK(deserialize(snapshot, fresh, scene, error) && serialize(scene, fresh) == snapshot);
        AssetCatalog reopened;
        reopened.refresh(fresh);
        CHECK(reopened.assets->removed.contains(key));
        CHECK(storeAsset(host.library.value(key), fresh, error));
        reopened.refresh(fresh, key);
        CHECK(reopened.assets->currentKey() == key && !reopened.assets->favorite());
        host.refreshAssets("crate");
        host.libraryPanel->hide();
    }

    static void assetCommands(Editor &host) {
        CHECK(host.viewChoice->itemText(3) == "Quad View");
        auto doc = author::Document::fromAsset(host.library.value("crate"));
        doc.clip.poses.append(doc.clip.poses.first());
        const auto animated = doc.compile("Moving crate", false);
        CHECK(animated.animatedMesh);
        host.library.insert(animated.key(), animated);
        host.refreshAssets(animated.key());
        host.resize(900, 650);
        host.openLibrary();
        auto *scroll = host.libraryPanel->findChild<QScrollArea *>();
        auto *search = host.assetBrowser->findChild<QLineEdit *>();
        for (auto query : {"Moving crate", "no match xyz", ""}) {
            search->setText(query);
            QTest::qWait(30);
            CHECK(scroll && !scroll->horizontalScrollBar()->isVisible() && !scroll->verticalScrollBar()->isVisible());
            CHECK(host.addToScene->isVisible() && !host.addToScene->visibleRegion().isEmpty());
        }
        CHECK(!scroll->isAncestorOf(host.addToScene));
        host.refreshAssets(animated.key());
        auto *edit = host.libraryPanel->findChild<QPushButton *>("LibraryBlender");
        CHECK(edit && !edit->isEnabled() && !edit->icon().isNull());
        CHECK(host.placeAsset(animated.key(), {1,0,1}));
        CHECK(!host.editBlender->isEnabled() && host.editBlender->toolTip() == edit->toolTip());
        author::Workspace draft(&host, host.library, animated.key(), host.selected);
        CHECK(!draft.blenderAction->isEnabled() && draft.blenderAction->toolTip() == edit->toolTip());
        draft.tabs->setCurrentIndex(author::AnimationMode);
        QPushButton *local = nullptr, *external = nullptr;
        for (auto *button : draft.findChildren<QPushButton *>()) {
            if (button->text() == "Bake in Studio") local = button;
            if (button->text() == "Bake in Blender…") external = button;
        }
        CHECK(local && external && local->parentWidget() == external->parentWidget() && external->isEnabled());
        host.history.undo();
        host.library.remove(animated.key());
        host.refreshAssets("crate");
        CHECK(edit->isEnabled());
        host.libraryPanel->hide();
        host.resize(1280,720);
    }

    static void cancelBlenderEdit(Editor &host) {
        QSettings settings("PicoGameEngine", "SceneStudio");
        settings.setValue(Blender::setting, QCoreApplication::applicationFilePath());
        host.resize(900, 650);
        QTimer::singleShot(50, [&] {
            auto *w = static_cast<author::Workspace *>(host.findChild<QWidget *>("AssetWorkspace"));
            CHECK(w);
            const auto draft = w->state.doc.compile("Draft", false).pack();
            for (int i = 0; i < 3; ++i) {
                QTimer::singleShot(0, w, [&] {
                    auto *dock = w->findChild<QDockWidget *>("BlenderExchange");
                    CHECK(!QApplication::activeModalWidget());
                    CHECK(dock && dock->isVisible() && !dock->isFloating());
                    CHECK(w->dockWidgetArea(dock) == Qt::BottomDockWidgetArea);
                    CHECK(w->cancelBlender && w->cancelBlender->isEnabled() && w->cancelBlender->isVisible());
                    CHECK(!w->save->isEnabled() && !w->canvas->isEnabled());
                    QTest::keyClick(w->cancelBlender, Qt::Key_S, Qt::ControlModifier | Qt::ShiftModifier);
                    if (i == 0) w->cancelBlender->click();
                    else if (i == 1) QTest::keyClick(w->cancelBlender, Qt::Key_Escape);
                    else host.close();
                });
                w->editInBlender();
                CHECK(!w->cancelBlender && !w->findChild<QDockWidget *>("BlenderExchange"));
                CHECK(w->save->isEnabled() && w->canvas->isEnabled() && w->loop.isRunning());
                CHECK(w->state.doc.compile("Draft", false).pack() == draft && w->past.isEmpty());
            }
            w->leave();
        });
        host.openAsset("crate");
        host.resize(1280, 720);
        settings.remove(Blender::setting);
    }

    static void gameFlow(Editor &host, const QDir &root) {
        host.newProject(false, Starter::Exploration, root.filePath("Flow"));
        auto *panel=host.nodeEditor->flowEditor;
        host.nodePanel->open();
        host.nodeEditor->showFlow();
        QTest::qWait(35);
        auto click=[panel](const QString &text) {
            for (auto *b:panel->findChildren<QPushButton*>()) if (b->isVisible() && b->text()==text) {
                b->click();
                return;
            }
            qFatal("Missing Game Flow control %s",qPrintable(text));
        };
        CHECK(!panel->pending());
        click("Title Menu Setup");
        CHECK(panel->pending() && host.isWindowModified());
        auto *canvas=panel->findChild<QWidget*>("GameFlowCanvas");
        CHECK(canvas);
        QTimer::singleShot(30,[&]{
            auto *pie=host.findChild<QWidget*>("CanvasPie");
            CHECK(pie);
            auto *first=pie->findChildren<QPushButton*>().first();
            CHECK(first->text()=="Edit Menu");
            QTimer::singleShot(35,[]{
                auto *dialog=QApplication::activeModalWidget();
                CHECK(dialog && dialog->windowTitle()=="Main Menu Editor");
                QTest::keyClick(dialog,Qt::Key_Escape);
            });
            first->click();
        });
        QContextMenuEvent menu(QContextMenuEvent::Keyboard,QPoint(),canvas->mapToGlobal(QPoint()));
        QApplication::sendEvent(canvas,&menu);
        click("Undo"); CHECK(!panel->pending());
        click("Redo");
        host.nodeEditor->setLiveUpdates(true);
        QTest::qWait(250);
        CHECK(host.nodeEditor->blockingIssue().isEmpty());
        const auto original=host.scene.spawn;
        host.scene.spawn=host.scene.objects.first().position;
        click("Check");
        CHECK(host.nodeEditor->blockingIssue().contains("overlaps"));
        host.scene.spawn=original;
        click("Check");
        CHECK(host.nodeEditor->blockingIssue().isEmpty());
        host.nodeEditor->setLiveUpdates(false);
        QFile manifest(host.project);
        CHECK(manifest.open(QIODevice::ReadOnly));
        const auto saved=manifest.readAll();
        manifest.close();
        QTimer::singleShot(100,[]{
            auto *dialog=qobject_cast<QDialog*>(QApplication::activeModalWidget());
            CHECK(dialog && dialog->windowTitle()=="Play Game");
            dialog->reject();
        });
        host.playGame();
        CHECK(panel->pending() && manifest.open(QIODevice::ReadOnly) && saved==manifest.readAll());
        manifest.close();
        host.buildApp(Editor::BuildTarget::Check);
        CHECK(host.buildLog.contains("Build check passed") && host.buildLog.contains("Game Flow"));
        host.buildWindow->hide();
        CHECK(panel->pending() && manifest.open(QIODevice::ReadOnly) && saved==manifest.readAll());
        manifest.close();
        // Opening a level should preserve even an unfinished project graph.
        panel->openLevel("scenes/second.picoscene");
        CHECK(host.file.endsWith("second.picoscene") && panel->pending());
        host.nodePanel->open();
        host.nodeEditor->showFlow();
        QTest::qWait(35);
        click("Save Flow");
        CHECK(!panel->pending());
        host.openDocument(host.project);
        Library library=host.library;
        PlayWorld world;
        CHECK(flow::load(host.project,host.file,host.scene,library,world).isEmpty());
        CHECK(world.flow.size()==7 && world.rooms.size()==2);
        QString error;
        auto bytes=buildPicoCalcApp(world,library,error);
        CHECK(error.isEmpty() && bytes.contains("FLOW, LEVELS, TILES"));
        auto package=root.filePath("Flow.zip");
        CHECK(GamePackage::write(package,"Game_Flow",bytes,false,false,{},true).isEmpty());
        auto contents=unzip(package);
        CHECK(contents.value("picoware/apps/games/Game_Flow.py")==bytes);
        CHECK(contents.value("README.txt").contains("menu item"));
        // Prompt changes in the player must leave room offsets byte-accurate.
        auto marker=QByteArray("ENTRY, HUD, ROOMS, HAS_CHIME = json.loads(a2b_base64(b'");
        auto pos=bytes.indexOf(marker)+marker.size();
        auto settings=QJsonDocument::fromJson(QByteArray::fromBase64(bytes.mid(pos,bytes.indexOf('\'',pos)-pos))).array();
        for (auto key:world.rooms.keys())
            CHECK(bytes.mid(settings.at(2).toObject()[key].toInt(),8)=="#@start ");
        auto graph=world.flow;
        auto logoId=flow::destination(graph["start"].toObject(),0);
        auto logo=graph[logoId].toObject();
        const auto untouched=logo;
        QTimer::singleShot(40,[]{
            auto *dialog=QApplication::activeModalWidget();
            CHECK(dialog && dialog->windowTitle()=="Logo Editor");
            auto *art=dialog->findChild<QWidget*>("ScreenArtwork");
            CHECK(art);
            QTest::mouseClick(art,Qt::LeftButton);
            QTest::keyClick(dialog,Qt::Key_Escape);
        });
        CHECK(!flow::editScreen(&host,logo) && logo==untouched);
        auto menuId=flow::destination(logo,0);
        CHECK(graph[menuId].toObject()["kind"]=="menu");
        logo["to"]=QJsonArray{logoId};
        graph[logoId]=logo;
        CHECK(flow::validate(graph).contains("loop"));
        logo["to"]=QJsonArray{"missing"};
        graph[logoId]=logo;
        CHECK(!flow::validate(graph).isEmpty());
        QTimer::singleShot(60,[]{
            auto *dialog=QApplication::activeModalWidget();
            CHECK(dialog && dialog->objectName()=="GameFlowPlayer");
            QTest::keyClick(dialog,Qt::Key_Return); // Skip the logo.
            QTest::keyClick(dialog,Qt::Key_Up);     // Wrap to Quit.
            QTest::keyClick(dialog,Qt::Key_Return);
            CHECK(!dialog->isVisible());
        });
        host.playGame();
        host.nodePanel->toggleAction()->setChecked(false);

        auto tiles=starterWorld(Starter::Tiles);
        tiles.flow=flow::defaults(tiles);
        auto start=tiles.flow["start"].toObject();
        start["to"]=QJsonArray{"n2"};
        tiles.flow["start"]=start;
        logo["to"]=QJsonArray{"n1"};
        logo["art"]=flow::encodePicture(QImage(":/packaging/studio.png"));
        tiles.flow["n2"]=logo;
        CHECK(flow::validate(tiles.flow).isEmpty());
        CHECK(flow::picture(logo).size()==QSize(320,320));
        const auto game=buildPicoCalcApp(tiles,library,error);
        CHECK(error.isEmpty() && game.count("#@img ")==80 && game.count("#@flow ")==4);
        QSet<QString> items;
        QString message,ending;
        RuleContext ctx{items,message,ending};
        QJsonArray rows{QJsonArray{"step","always","","fail","Try again"}};
        CHECK(validateRules(rows,GameKind::Tiles).isEmpty());
        PlayState state;
        ctx.run(rows,"step",state);
        CHECK(ctx.failed && ending=="Try again");
    }

    static void textureExport() {
        author::Document doc;
        author::primitive(doc.mesh, "Box", 1, {}, 0xffff);
        doc.texture = QImage(64, 64, QImage::Format_ARGB32);
        doc.texture.fill(Qt::red);
        for (int y = 0; y < 64; ++y)
            for (int x = 32; x < 64; ++x) doc.texture.setPixel(x, y, qRgb(0,255,0));
        for (int i = 0; i < doc.mesh.size(); ++i) {
            const float u = (i % 2) * .5f;
            doc.mesh[i].v[0].uv = {u, 0};
            doc.mesh[i].v[1].uv = {u + .45f, 0};
            doc.mesh[i].v[2].uv = {u, 1};
        }
        doc.mesh[2].color = 0x07ff;
        const auto asset = doc.compile("Painted Box", false);
        Library library{{asset.key(), asset}};
        Scene room;
        room.objects.append(Object{asset.key(), {0,0}});
        room.objects.append(Object{asset.key(), {0,3}});
        PlayWorld world;
        world.entry = "A";
        world.rooms = {{"A", room}, {"B", room}};
        const auto before = serialize(room, library);
        QString error;
        QStringList baked;
        const auto app = buildPicoCalcApp(world, library, error, &baked);
        CHECK(error.isEmpty() && app.count("#@mesh ") == 4 && baked == QStringList{asset.name});
        CHECK(serialize(room, library) == before && library[asset.key()].faces[0].color == 0xffff);

        // A manual bake must produce identical colliders, render batches and shadows.
        auto manual = author::Document::fromAsset(asset);
        author::colorsFromTexture(manual.mesh, manual.texture);
        CHECK(manual.mesh[0].color == 0xf800 && manual.mesh[1].color == 0x07e0 && manual.mesh[2].color == 0);
        manual.texture = {};
        const auto flat = manual.compile(asset.name, false);
        for (auto &level : world.rooms)
            for (auto &obj : level.objects) obj.asset = flat.key();
        CHECK(buildPicoCalcApp(world, Library{{flat.key(), flat}}, error, &baked) == app && baked.isEmpty());

        world.rooms = {{"A", room}};
        world.rooms["A"].objects.fill(room.objects.first(), 400);
        CHECK(!largeRoomWarning(world, library).isEmpty());
        world.rooms["A"] = room;
        library[asset.key()].uv.clear();
        CHECK(buildPicoCalcApp(world, library, error, &baked).isEmpty() && baked.isEmpty());
        CHECK(error.contains("A: Object 1 (Painted Box)") && error.contains("UV map"));
        library[asset.key()] = asset;
        library[asset.key()].name = "road-flat-straight";
        CHECK(buildPicoCalcApp(world, library, error).isEmpty() && error.contains("PicoGTA roads"));
    }

    static void terrainWorkflow() {
        Terrain t;
        for (int i=0; i<Terrain::presets().size(); ++i) {
            t.preset=i;
            t.generate();
            auto prior=t.heights;
            t.generate();
            CHECK(prior==t.heights && t.chunks.size()==4);
        }
        t.cells=32;
        t.generate();
        CHECK(t.heights.size()*2==2178 && t.chunks.size()==16);
        CHECK(t.sculpt({0,0},Terrain::Raise,5,2,0,0));
        CHECK(t.sculpt({0,0},Terrain::Paint,5,0,0,3));
        CHECK(t.height({0,0})==2 && t.height({-32,0})==0);
        auto hit=t.intersect({0,20,0},{0,-1,0},.1f);
        CHECK(hit && qAbs(hit->y()-2)<.0001);
        for (const auto &chunk : t.chunks) {
            CHECK(chunk.size()==128);
            for (const auto &f : chunk) {
                QVector3D p;
                for (int k : {0,3,6}) p+=QVector3D(f.v[k],f.v[k+1],f.v[k+2])/3;
                CHECK(qAbs(p.y()-t.height({p.x(),p.z()}))<.0001);
            }
        }
        Scene sample, restored;
        Object surface{"terrain"};
        surface.terrain=std::make_shared<Terrain>(t);
        sample.objects.append(surface);
        Library library;
        QString error;
        auto bytes=serialize(sample);
        CHECK(deserialize(bytes,library,restored,error) && serialize(restored)==bytes);
        auto app=buildPicoCalcApp(restored,library,error);
        CHECK(app.count("#@terrain ")==1 && app.count("#@land ")==16 && !app.contains("#@mesh "));
        auto header=generateHeader(sample,library,"Island");
        CHECK(header.contains("terrainHeight(") && header.count("level->markRoad(")==16);
        auto invalid=QJsonDocument::fromJson(bytes).object();
        auto item=invalid["objects"].toArray().first().toObject();
        auto land=item["terrain"].toObject();
        land["heights"]=QJsonArray{2,3};
        item["terrain"]=land;
        invalid["objects"]=QJsonArray{item};
        CHECK(!deserialize(QJsonDocument(invalid).toJson(),library,restored,error));
        CHECK(serialize(restored)==bytes);

        auto legacy=QJsonDocument::fromJson(bytes).object();
        legacy["version"]=9;
        legacy["terrain"]=t.json();
        legacy["objects"]=QJsonArray{};
        CHECK(deserialize(QJsonDocument(legacy).toJson(),library,restored,error));
        CHECK(serialize(restored,library)==bytes);

        Editor host;
        host.resize(1200,760);
        host.show();
        host.scene=Scene{};
        host.resetScene();
        auto *panel=host.terrainPanel;
        panel->show();
        panel->add(t);
        CHECK(host.placeAsset("crate",{0,0,0}));
        CHECK(host.scene.objects.last().height==2);
        host.moveSelection(1,{4,0},2,false);
        CHECK(host.scene.objects.last().height==t.height({4,0}));
        host.refreshAssets("tree");
        panel->scatter(false,9,6,0,16,45);
        CHECK(host.scene.objects.size()==8);
        auto saved=serialize(host.scene,host.library);
        host.undo->trigger();
        CHECK(host.scene.objects.size()==2);
        panel->scatter(false,9,6,0,16,45);
        CHECK(serialize(host.scene,host.library)==saved);
        panel->bake(0,0,"Terrain section");
        CHECK(host.library.value(host.assets->currentKey()).faces.size()==128);
        host.select(0);
        panel->saveAsset("Painted hill");
        const auto key=host.assets->currentKey();
        CHECK(readLibrary().value(key).terrain && host.assets->categories.get(key)=="Terrain");
        CHECK(!host.editBlender->isEnabled() && !host.rotationX->isEnabled() && host.angle->isEnabled());
        host.scene=Scene{};
        host.resetScene();
        CHECK(host.placeAsset(key,{-32,0,0}));
        CHECK(host.duplicateSelection(false)==1);
        host.moveSelection(1,{32,0},0,false);
        CHECK(host.scene.ground({-32,0})==2 && host.scene.ground({32,0})==2);
        CHECK(host.scene.ground({0,0})==0);
        CHECK(playerStartError(host.scene,host.library).isEmpty());
        auto copies=buildPicoCalcApp(host.scene,host.library,error);
        CHECK(copies.count("#@terrain ")==2 && copies.count("#@grid ")==1 && copies.count("#@land ")==16);
        auto changed=t;
        CHECK(changed.sculpt({4,0},Terrain::Raise,2,3,0,0));
        panel->replace(changed,true,false);
        CHECK(host.scene.objects[0].terrain->heights==t.heights);
        CHECK(host.library.value(key).terrain->heights==t.heights);
        CHECK(host.scene.objects[1].terrain->heights==changed.heights);
        host.undo->trigger();
        CHECK(host.scene.objects[1].terrain->heights==t.heights);
        host.redo->trigger();
        host.angle->setValue(90);
        host.scale[0]->setValue(2);
        host.scale[1]->setValue(1.5);
        host.y->setValue(1);
        CHECK(qAbs(host.scene.ground({32,8})-(1+changed.height({4,0})*1.5))<.001);
        auto point=host.scene.intersectGround({32,24,8},{0,-1,0},.01);
        CHECK(point && qAbs(point->y()-host.scene.ground({32,8}))<.001);
        auto placed=serialize(host.scene,host.library);
        Library clean;
        CHECK(deserialize(placed,clean,restored,error));
        CHECK(clean.value(key).terrain && serialize(restored,clean)==placed);
        CHECK(restored.objects[1].terrain->paint==t.paint && restored.ground({32,8})==host.scene.ground({32,8}));
        CHECK(buildPicoCalcApp(restored,clean,error).count("#@grid ")==2);
        CHECK(generateHeader(restored,clean,"Ranges").count("level->markRoad(")==32);
    }

    static void timedGate(Editor &host) {
        const auto path=QFINDTESTDATA("../examples/Timed Gate.picoscene");
        Scene room;
        QString error;
        CHECK(!path.isEmpty() && readSceneFile(path,host.library,room).isEmpty());
        auto &ev=room.objects[0].event;
        CHECK(room.objectIndex(ev.openTarget)==1 && ev.openSeconds==5);
        auto invalid=ev.json();
        invalid["openSeconds"]=0;
        ObjectEvent draft;
        CHECK(!ObjectEvent::read(invalid,draft));
        room.objects.swapItemsAt(1,2);
        CHECK(room.objectIndex(ev.openTarget)==2);
        Scene restored;
        CHECK(deserialize(serialize(room),host.library,restored,error));
        CHECK(restored.objects[0].event.openTarget==restored.objects[2].id);
        auto app=buildPicoCalcApp(restored,host.library,error);
        CHECK(error.isEmpty() && app.contains("\"openTarget\":2") && !app.contains(ev.openTarget.toByteArray(QUuid::WithoutBraces)));
        restored.objects.removeAt(2);
        CHECK(buildPicoCalcApp(restored,host.library,error).isEmpty() && error.contains("Open target"));
        host.setDocument(room,{}, {});
        host.select(0);
        host.refreshList({0,2});
        CHECK(host.duplicateSelection(false)==room.objects.size());
        CHECK(host.scene.objects.last().id!=ev.openTarget);
        CHECK(host.scene.objects[room.objects.size()].event.openTarget==host.scene.objects.last().id);
        host.history.undo();
        CHECK(serialize(host.scene)==serialize(room));

        // Edit the target through the prop's node, then exercise the live game.
        host.select(0);
        host.openNodes();
        QTest::qWait(40);
        studio_nodes::Canvas *property=nullptr;
        for (auto *widget:host.nodeEditor->findChildren<QWidget*>()) {
            auto *canvas=dynamic_cast<studio_nodes::Canvas*>(widget);
            if (canvas && canvas->isVisible() && canvas->eventTools) property=canvas;
        }
        CHECK(property);
        int target=-1;
        for (int i=0;i<property->graph.size();++i) if (property->graph[i].op=="open") target=i;
        CHECK(target>=0);
        property->eventTools->menu(target,property->mapToGlobal(QPoint(50,50)));
        auto *menu=qobject_cast<QMenu*>(QApplication::activePopupWidget());
        CHECK(menu);
        QTimer::singleShot(30,[]{
            auto *picker=qobject_cast<QDialog*>(QApplication::activeModalWidget());
            CHECK(picker && picker->windowTitle()=="Open target");
            CHECK(picker->findChild<QComboBox*>("openTarget")->currentText().contains("#3"));
            picker->findChild<QSpinBox*>()->setValue(1);
            picker->accept();
        });
        menu->close();
        for (auto *action:menu->actions()) if (action->text()=="Open target…") {action->trigger();break;}
        host.nodePanel->toggleAction()->setChecked(false);
        CHECK(host.scene.objects[0].event.openSeconds==1);
        host.changeMode(Preview::Playing);
        auto *view=host.playView();
        QTest::keyClick(view,Qt::Key_E);
        CHECK(view->inspectPlay().contains("uses = 1") && view->inspectPlay().contains("Open   wooden-door #3"));
        host.changeMode(Preview::Paused);
        const auto paused=view->inspectPlay();
        QTest::qWait(1050);
        CHECK(paused==view->inspectPlay());
        host.changeMode(Preview::Playing);
        QTest::keyClick(view,Qt::Key_E);
        CHECK(view->inspectPlay().contains("uses = 2"));
        CHECK(QTest::qWaitFor([&]{return !view->inspectPlay().contains("Open   wooden-door");},2000));
        host.changeMode(Preview::Editing);
        host.changeMode(Preview::Playing);
        CHECK(!view->inspectPlay().contains("uses ="));
        host.changeMode(Preview::Editing);
        host.history.undo();
        CHECK(serialize(host.scene)==serialize(room));
    }

    static void streamedProfile(Editor &host) {
        Scene room;
        QString error;
        CHECK(readSceneFile(QFINDTESTDATA("../examples/Switchyard.picoscene"),host.library,room).isEmpty());
        auto crate=room.objects.first();
        crate.event={};
        room={};
        room.spawn={0,0};
        for(int x=-12;x<=12;++x) for(int z=-12;z<=12;++z) {
            crate.id=QUuid::createUuid();
            crate.position=QPointF(x*4+2,z*4+2);
            room.objects.append(crate);
        }
        room.rules={QJsonArray{"start","always","","stream","7"},QJsonArray{"start","always","","budget","15,48"},
                    QJsonArray{"start","always","","profile","on"},QJsonArray{"start","always","","every","beat=250"},
                    QJsonArray{"timer:beat","always","","add","beats=1"}};
        const auto app=buildPicoCalcApp(room,host.library,error);
        CHECK(error.isEmpty() && app.count("#@page ")==625);
        CHECK(app.contains("class _Profile") && !app.contains("class _RoomTools"));
        const auto start=app.indexOf("#@start ");
        CHECK(start>=0);
        auto header=QJsonDocument::fromJson(app.mid(start+8,app.indexOf('\n',start)-start-8)).array();
        CHECK(header.size()==5 && header.last().toInt()==room.objects.size());

        // Reassemble only the compressed code literals. No scene values may
        // enter the executable blocks, and functions must stay intact.
        const QByteArray prefix="exec(_unpack(b'";
        QByteArray decoded;
        for(const auto &line:app.split('\n')) {
            if(!line.startsWith(prefix)) continue;
            const auto end=line.indexOf('\'',prefix.size());
            CHECK(end>prefix.size());
            const auto block=qUncompress(QByteArray::fromBase64(line.mid(prefix.size(),end-prefix.size())));
            CHECK(!block.isEmpty() && block.size()<=8192);
            CHECK(block.startsWith("#") || block.startsWith("def "));
            decoded+=block;
        }
        QFile logic(":/scene/gameplay.py"), actors(":/scene/actors.py");
        CHECK(logic.open(QIODevice::ReadOnly) && actors.open(QIODevice::ReadOnly));
        CHECK(decoded==logic.readAll()+actors.readAll());
    }

    static void roomTools(Editor &host) {
        Scene ferry;
        QString error,notice,ending;
        CHECK(readSceneFile(QFINDTESTDATA("../examples/Sky Ferry.picoscene"),host.library,ferry).isEmpty());
        CHECK(ferry.checkTargets().isEmpty());
        QJsonArray rows;
        CHECK(logic::compile(logic::decode(logic::encode(logic::fromRules(ferry.rules))),GameKind::Room,rows).isEmpty());
        CHECK(rows==ferry.rules);
        auto app=buildPicoCalcApp(ferry,host.library,error);
        CHECK(error.isEmpty() && app.contains("class _RoomTools") && app.contains("#@actor "));
        const auto key=ferry.objects[2].id,post=ferry.objects[3].id;
        auto id=[](QUuid prop){return prop.toString(QUuid::WithoutBraces);};
        auto invalid=[&](QString action,QString value) {
            const QJsonArray rule{"start","always","",action,value};
            return !validateRules(QJsonArray{rule},GameKind::Room).isEmpty();
        };
        CHECK(invalid("box",id(key)+"|1,256,1,1,1,0,sensor"));
        CHECK(invalid("machine",id(key)+"|idle;idle,use,open,-,0;idle,use,closed,-,0"));
        CHECK(invalid("body","18,0,10,5") && invalid("particles","rain,65,0,1,1"));
        CHECK(invalid("rig","fixed,1,5,50") && invalid("panel","menu|Title|0|0|-"));
        PlayState state;
        QSet<QString> bag;
        auto run=[&](QString name,QUuid target=QUuid{}) {
            RuleContext ctx{bag,notice,ending};
            ctx.source=ctx.instance=target;
            return ctx.run(rows,name,state);
        };
        auto calls=[&](QUuid prop){return state.counters.value("@"+id(prop)+".calls");};
        auto &room=state.room;
        CHECK(run("start") && room.gravity==18 && room.avatar==ferry.objects[0].id);
        CHECK(room.boxes[key].kind=="sensor" && !room.boxes[key].meets(room.boxes[post]));
        CHECK(calls(key)==1 && calls(post)==1 && state.profiler.enabled);
        CHECK(run("timer:follow") && room.remaining==650);
        room.tick(650);
        CHECK(room.view({{4,0},1,0}).eye==QPointF(1,0));
        CHECK(run("pressed:jump") && !room.grounded && room.vertical==7);
        CHECK(calls(post)==2 && calls(key)==1 && room.machines[post].state=="lit");
        room.tick(950);
        CHECK(room.effect.isEmpty());
        auto snapshot=state.snapshot(bag);
        CHECK(run("contact:"+id(key),key) && bag.contains("Key") && calls(key)==2);
        CHECK(run("contact:"+id(key),key) && calls(key)==2 && room.machines[key].state=="collected");
        CHECK(state.restore(snapshot,bag) && calls(key)==1 && !bag.contains("Key"));
        CHECK(room.boxes[key].kind=="sensor" && room.machines[key].state=="waiting" && state.profiler.enabled);
        run("pressed:menu");
        CHECK(room.panel.startsWith("menu|"));
        room.choose(Qt::Key_Up,0);
        CHECK(room.selected==3);
        room.choose(Qt::Key_Down,0);
        CHECK(room.choose(Qt::Key_Return,0)=="signal:shop" && room.panel.isEmpty());

        // Repeated prefabs must not cross-trigger events, functions or panels.
        ferry.rules.append(QJsonArray{"function:reward","always","","panel","menu|Prize|0|0|-|Open=bag"});
        Scene part,placed;
        QSet<int> added;
        CHECK(makePrefab(ferry,{2},part).isEmpty());
        CHECK(insertPrefab(placed,part,{1,0},added).isEmpty());
        CHECK(insertPrefab(placed,part,{3,0},added).isEmpty());
        CHECK(placed.checkTargets().isEmpty() && validateRules(placed.rules,GameKind::Room).isEmpty());
        rows=placed.rules;
        state={};
        bag.clear();
        const auto first=placed.objects[0].id,second=placed.objects[1].id;
        CHECK(run("start") && calls(first)==1 && calls(second)==1);
        run("contact:"+id(first),first);
        CHECK(room.machines[first].state=="collected" && room.machines[second].state=="waiting");
        CHECK(calls(first)==2 && calls(second)==1 && state.hidden.contains(first) && !state.hidden.contains(second));
        const auto openBag=room.choose(Qt::Key_Return,bag.size());
        CHECK(openBag.startsWith("signal:bag_"));
        run(openBag);
        CHECK(room.panel.startsWith("inventory|"));
    }

    static void mechanics(Editor &host) {
        Scene cloud,trip;
        QString error;
        CHECK(readSceneFile(QFINDTESTDATA("../examples/Cloud Run.picoscene"),host.library,cloud).isEmpty());
        CHECK(readSceneFile(QFINDTESTDATA("../examples/Round Trip.picoscene"),host.library,trip).isEmpty());
        auto &tiles=*cloud.tiles;
        TileGame copy;
        CHECK(TileGame::read(tiles.json(),copy) && copy.json()==tiles.json());
        CHECK(copy.playError().isEmpty() && copy.blocked({10,7}) && !copy.blocked({9,7}));
        copy.resizeMap(64,64);
        CHECK(copy.cell(0,63,63)=='.' && copy.blocked({10,7}));
        CHECK(TileGame::read(copy.json(),copy));
        QJsonArray rows;
        CHECK(logic::compile(logic::fromRules(tiles.rules),GameKind::Tiles,rows).isEmpty() && rows==tiles.rules);
        CHECK(!buildPicoCalcApp(cloud,host.library,error).isEmpty() && error.isEmpty());
        CHECK(buildPicoCalcApp(trip,host.library,error).contains("#@obstacle ") && error.isEmpty());
        QSet<QString> bag;
        QString notice,ending;
        PlayState state;
        auto event=[&](QString name) {
            RuleContext ctx{bag,notice,ending};
            return ctx.run(rows,name,state);
        };
        CHECK(event("start") && state.motion.physics && state.motion.zoom==120);
        CHECK(state.controls.press(Qt::Key_Right)=="east" && event("held:east"));
        CHECK(state.motion.animation()=="run");
        CHECK(state.controls.release(Qt::Key_Right)=="east" && event("released:east"));
        CHECK(state.counters["stops"]==1);
        CHECK(event("pressed:wave") && state.motion.animation()=="interact");
        state.motion.poseTime=0;
        CHECK(event("pressed:wave") && !state.motion.poseTime);
        state.advance(1200,event);
        CHECK(state.motion.follow && event("pressed:wave") && state.motion.poseTime==500);
        CHECK(event("pickup") && event("pickup") && state.counters["points"]==20 && notice=="Halfway!");
        auto snapshot=state.snapshot(bag);
        PlayState reloaded;
        CHECK(reloaded.restore(snapshot,bag) && reloaded.controls.press(Qt::Key_Up)=="leap");
        CHECK(reloaded.motion.animation()=="interact");
        QPoint pos(9,7);
        auto tick=[&](int ms) {
            state.motion.tick(ms,pos,[&](QPoint p){return tiles.blocked(p);},
                [&](QPoint p){pos=p;return true;});
        };
        tick(180);
        CHECK(pos==QPoint(9,7) && state.motion.grounded);
        CHECK(event("pressed:leap"));
        tick(150);
        CHECK(pos.y()<7 && !state.motion.grounded);
        for(int i=0;i<9;++i) {event("held:east");tick(100);}
        CHECK(pos.x()>10 && pos.y()==7);
        for(auto arg:QStringList{"x=(1+","x=run()","x=a.b","x=3 3","x=1.5","x=1234567"}) {
            QJsonArray invalid{QJsonArray{"start","always","","calc",arg}};
            CHECK(!validateRules(invalid,GameKind::Tiles).isEmpty());
        }
        rows=QJsonArray{QJsonArray{"start","always","","call","total"},
                        QJsonArray{"start","compare","local.n == -3","add","passed=1"},
                        QJsonArray{"function:total","always","","calc","local.n=(-5*2+1)/2+1"}};
        CHECK(validateRules(rows,GameKind::Room).isEmpty());
        CHECK(event("start") && state.counters["passed"]==1);
        PlayDebugger debug;
        debug.breakpoint=3;
        QList<int> hit;
        debug.inspect=[&](PlayState &live,int index,const QString &){
            hit<<index;
            if(index==3) {debug.step=true;live.counters["passed"]=10;}
        };
        RuleContext ctx{bag,notice,ending};
        ctx.beforeAction=[&](int index,const QString &line){debug.stop(state,index,line);};
        CHECK(ctx.run(rows,"start",state));
        CHECK(hit==QList<int>({3,2}) && state.counters["passed"]==11);
        ActorRoom room;
        CHECK(room.start(trip,host.library) && room.obstacles.size()==2);
        room.command("route",trip.rules[0].toArray()[4].toString(),state);
        for(int i=0;i<75;i++) {
            room.advance(.05,trip.spawn);
            for(auto &box:room.obstacles) CHECK(!box.contains(room.level.objects[0].position));
        }
        CHECK(room.level.objects[0].position.x()<-2.9);
        ActorRoom again;
        CHECK(again.start(trip,host.library) && again.restore(room.save()));
        CHECK(again.motion.first().waypoint==1);
        again.command("navigate",trip.rules[2].toArray()[4].toString(),state);
        for(int i=0;i<25;i++) again.advance(.05,trip.spawn);
        CHECK(QLineF(trip.spawn,again.level.objects[0].position).length()<.46);
    }

    static void dynamicNodes(Editor &host) {
        Scene yard;
        QString error;
        CHECK(readSceneFile(QFINDTESTDATA("../examples/Switchyard.picoscene"),host.library,yard).isEmpty());
        CHECK(yard.checkTargets().isEmpty());
        QJsonArray rows;
        CHECK(logic::compile(logic::decode(logic::encode(logic::fromRules(yard.rules))),GameKind::Room,rows).isEmpty());
        CHECK(rows==yard.rules);
        const auto app=buildPicoCalcApp(yard,host.library,error);
        CHECK(error.isEmpty() && app.contains("#@page ") && app.contains("#@actor ") && app.contains("collision:9|1"));
        CHECK(!app.contains("class _RoomTools"));
        Scene part,placed;
        CHECK(!makePrefab(yard,{0},part).isEmpty());
        CHECK(makePrefab(yard,{0,8},part).isEmpty() && part.objects.size()==2);
        QSet<int> added;
        CHECK(insertPrefab(placed,part,{2,0},added).isEmpty() && added.size()==2);
        CHECK(insertPrefab(placed,part,{4,0},added).isEmpty() && placed.checkTargets().isEmpty());
        CHECK(placed.objects[0].id!=placed.objects[2].id && placed.objects[0].event.id!=placed.objects[2].event.id);
        CHECK(placed.rules[2].toArray()[0].toString().contains(placed.objects[0].id.toString(QUuid::WithoutBraces)));
        CHECK(placed.rules[part.rules.size()+2].toArray()[0].toString().contains(placed.objects[2].id.toString(QUuid::WithoutBraces)));
        ActorRoom room;
        CHECK(room.start(yard,host.library) && room.stream(yard.spawn));
        CHECK(room.level.objects.size()<yard.objects.size());
        const auto active=room.level.objects.size();
        CHECK(room.stream({2,0}) && room.level.objects.size()>active);
        PlayState state;
        auto id=yard.objects[9].id;
        auto command=[&](QString op,QString arg=QString()){
            return room.command(op,id.toString(QUuid::WithoutBraces)+"|"+arg,state);
        };
        auto position=[&]{return room.level.objects[room.level.objectIndex(id)].position;};
        const auto initial=position();
        command("patrol","0,4.6,1.2");room.advance(.5,{});
        CHECK(qAbs(position().y()-initial.y()-.6)<.00001);
        command("idle");auto still=position();room.advance(.5,{});
        CHECK(position()==still);
        for (auto op:{"follow","chase","flee","wander"}) {
            const auto prior=position();
            command(op,QString(op)=="follow" ? "1" : "10,1");
            room.advance(.2,{4,0});
            CHECK(position()!=prior);
        }
        CHECK(command("duplicate","1,0") && room.prototypes.size()==1);
        CHECK(command("spawn","3,2") && room.prototypes.size()==2);
        auto snapshot=room.save();
        command("destroy");CHECK(room.destroyed.contains(id));
        ActorRoom restored;CHECK(restored.start(yard,host.library) && restored.restore(snapshot));
        CHECK(restored.prototypes.size()==2 && restored.motion.contains(id));
        CHECK(yard.objects[9].position==initial);
        QSet<QString> bag;
        QString message,ending;
        RuleContext ctx{bag,message,ending};
        rows={QJsonArray{"start","always","","health","10"},QJsonArray{"start","always","","hurtPlayer","4"},
              QJsonArray{"hurt","healthBelow","8","recover","2"},QJsonArray{"healed","always","","setFlag","alive"},
              QJsonArray{"pickup","always","","hurtPlayer","20"},QJsonArray{"death","always","","fail","Down"}};
        CHECK(ctx.run(rows,"start",state) && state.hp==8 && state.flags.contains("alive") && state.traceRow==4);
        CHECK(!ctx.run(rows,"pickup",state) && state.hp==0 && ending=="Down" && ctx.failed);
        for (auto bad:QJsonArray{QJsonArray{"start","always","","budget","0,1"},
            QJsonArray{"start","always","","hud","bad|bar|HP|500|0"},
            QJsonArray{"start","always","","sound","Tune|100|10000"},
            QJsonArray{"start","always","","patrol",id.toString(QUuid::WithoutBraces)+"|2,3,-1"},
            QJsonArray{"start","always","","stream","3"}})
            CHECK(!validateRules(QJsonArray{bad},GameKind::Room).isEmpty());
    }

    static void gameplayNodes(Editor &host) {
        Scene room, shop;
        QString error, message, ending;
        CHECK(readSceneFile(QFINDTESTDATA("../examples/Twin Locks.picoscene"),host.library,room).isEmpty());
        CHECK(readSceneFile(QFINDTESTDATA("../examples/Market Day.picoscene"),host.library,shop).isEmpty());
        QJsonArray rows;
        CHECK(logic::compile(logic::fromRules(shop.tiles->rules),GameKind::Tiles,rows).isEmpty());
        CHECK(rows==shop.tiles->rules);
        CHECK(logic::compile(logic::fromRules(room.rules),GameKind::Room,rows).isEmpty());
        CHECK(rows==room.rules);
        room.objects.swapItemsAt(1,2);
        auto app=buildPicoCalcApp(room,host.library,error);
        CHECK(error.isEmpty() && app.contains("\"object:0\"") && app.contains("\"hide\",2"));
        QSet<QString> items;
        PlayState state;
        RuleContext ctx{items,message,ending};
        const auto source=room.rules[1].toArray()[0].toString();
        CHECK(ctx.run(rows,"start",state));
        CHECK(!ctx.run(rows,source,state) && state.flags.contains("ready") && state.hidden.isEmpty());
        CHECK(ctx.run(rows,source,state));
        const auto door=room.objects[2].id;
        CHECK(state.hidden.contains(door) && !state.solidity.value(door,true));
        CHECK(state.disabled.contains(room.objects[0].id));
        room.objects.removeAt(2);
        CHECK(buildPicoCalcApp(room,host.library,error).isEmpty() && error.contains("missing target"));

        state={};
        items.clear();
        rows=shop.tiles->rules;
        ctx.run(rows,"start",state);
        CHECK(state.request=="checkpoint" && state.quantity(items,"Coin")==3);
        state.request.clear();
        const auto entered=state.zoneEvents(rows,{2,1});
        CHECK(entered.size()==1 && state.zoneEvents(rows,{2,1}).isEmpty());
        ctx.run(rows,entered.first(),state);
        CHECK(state.dialogue.size()==4 && state.flags.contains("local.market"));
        ctx.run(rows,state.answer(),state);
        CHECK(state.request=="save" && state.slot=="market" && state.quantity(items,"Coin")==1);
        CHECK(items.contains("Apple") && items.contains("Pass") && state.flags.contains("paid"));
        state.timers["bell"]={200,1000};
        const auto snapshot=state.snapshot(items);
        CHECK(state.zoneEvents(rows,{3,1})==QStringList{"leave:2,1,1,1"});
        state.leaveRoom();
        CHECK(!state.flags.contains("local.market") && state.flags.contains("paid") && state.timers.isEmpty());
        CHECK(state.restore(snapshot,items) && state.timers.value("bell").remaining==200);
        CHECK(state.zoneEvents(rows,{2,1}).isEmpty() && state.flags.contains("local.market"));
        CHECK(!ctx.run(QJsonArray{QJsonArray{"step","always","","trade","Coin=2|Pass=2"}},"step",state));
        CHECK(state.quantity(items,"Pass")==1 && state.quantity(items,"Coin")==1);
        CHECK(!ctx.run(QJsonArray{QJsonArray{"signal:loop","always","","emit","loop"}},"signal:loop",state));
        for (auto bad:QJsonArray{QJsonArray{"enter:1,2,-1,1","always","","checkpoint",""},
                                 QJsonArray{"start","chance","101","loot","Coin|Pass"},
                                 QJsonArray{"start","always","","ask","shop|Buy?|Yes"},
                                 QJsonArray{"start","always","","load","../bad"},
                                 QJsonArray{"start","always","","consume","Key=0"}})
            CHECK(!validateRules(QJsonArray{bad},GameKind::Room).isEmpty());
    }

    static void timerRules() {
        QJsonArray rows{
            QJsonArray{"start","always","","every","beat=100"},
            QJsonArray{"start","always","","after","bell=300"},
            QJsonArray{"timer:beat","running","bell","add","ticks=1","cancel","beat"},
            QJsonArray{"timer:bell","chain",QJsonArray{QJsonArray{"AND","has","Blue Key"},QJsonArray{"OR","equals","ticks=3"},
                       QJsonArray{"AND NOT","running","bell"}},"add","ticks=1","fail","Unexpected"},
            QJsonArray{"pickup","chain",QJsonArray{QJsonArray{"AND","has","Key"},QJsonArray{"AND","lacks","Lock"},
                       QJsonArray{"OR","has","Pass"}},"finish","Clear","message","Locked"}};
        QJsonArray compiled;
        auto graph=logic::decode(logic::encode(logic::fromRules(rows)));
        CHECK(logic::compile(graph,GameKind::Room,compiled).isEmpty() && compiled==rows);
        const auto group=logic::selectedRules(graph,{15});
        CHECK(logic::compile(group,GameKind::Room,compiled).isEmpty() && compiled.size()==1 && compiled[0]==rows[3]);
        auto cycle=graph;
        cycle[11].input=12;
        CHECK(!logic::compile(cycle,GameKind::Room,compiled).isEmpty());
        graph.append(graph.last());
        CHECK(!logic::compile(graph,GameKind::Room,compiled).isEmpty());
        for (const auto &bad:QJsonArray{QJsonArray{"AND","score","1"},QJsonArray{"AND","always",""},
                                        QJsonArray{"AND","running","2x"},QJsonArray{"BAD","has","Key"}}) {
            QJsonArray invalid{QJsonArray{"start","chain",QJsonArray{bad},"give","Key"}};
            CHECK(!validateRules(invalid,GameKind::Room).isEmpty());
        }
        for (auto bad:{"a=0","a=-1","3=5","a=3600001","a=1=1"}) {
            QJsonArray invalid{QJsonArray{"start","always","","after",bad}};
            CHECK(!validateRules(invalid,GameKind::Tiles).isEmpty());
        }
        QSet<QString> items{"Lock","Key"};
        QString message,ending;
        PlayState state;
        RuleContext ctx{items,message,ending};
        auto fire=[&](const QString &event){ctx.run(rows,event,state);};
        fire("start");
        state.advance(99,fire);
        CHECK(state.counters.isEmpty());
        state.advance(101,fire); // Missed intervals coalesce into one event.
        CHECK(state.counters.value("ticks")==1 && state.timers["beat"].remaining==100);
        state={};
        fire("start");
        for (int i=0;i<4;i++) state.advance(100,fire);
        CHECK(state.timers.isEmpty() && state.counters.value("ticks")==4 && ending.isEmpty());
        fire("pickup");
        CHECK(message=="Locked" && ending.isEmpty());
        items.insert("Pass");
        fire("pickup");
        CHECK(ending=="Clear");
        state.timers={{"a",{10,0}},{"b",{10,0}},{"c",{10,0}}};
        QStringList fired;
        state.advance(10,[&](const QString &event) {
            fired<<event;
            state.timers.remove("b");
            state.timers["c"]={10,0};
        });
        CHECK(fired==QStringList{"timer:a"} && state.timers["c"].remaining==10);
    }

    static void counterRules() {
        QJsonArray rows{
            QJsonArray{"step","below","coins=1","set","coins=2"},
            QJsonArray{"step","equals","coins=2","add","coins=-1"},
            QJsonArray{"step","atleast","coins=1","finish","Done"}};
        QJsonArray compiled;
        CHECK(logic::compile(logic::fromRules(rows),GameKind::Tiles,compiled).isEmpty() && compiled==rows);
        QSet<QString> items;
        QString message,ending;
        PlayState state;
        RuleContext ctx{items,message,ending};
        ctx.run(rows,"step",state);
        CHECK(ending=="Done" && state.counters.value("coins")==1);
        for (auto bad:{"coins","coins=3.5","2coins=1","coins=1000000","coins=1=3"}) {
            QJsonArray invalid{QJsonArray{"start","always","","add",bad}};
            CHECK(!validateRules(invalid,GameKind::Room).isEmpty());
        }
    }

    static void run(const QDir &root) {
        sceneRibbon();
        dockRestart();
        counterRules();
        timerRules();
        {
            Editor host;
            host.resize(1200,760);
            host.show();
            liveNodes(host);
            workflows(host,root);
            streamedProfile(host);
            roomTools(host);
            mechanics(host);
            dynamicNodes(host);
            gameplayNodes(host);
            timedGate(host);
            host.setDocument(starterWorld(Starter::Arena).rooms.first(),{},{});
            host.nodePanel->open();
            host.nodeEditor->showSettings();
            auto *settings=dynamic_cast<SettingsNodes*>(host.nodeEditor->findChild<QGraphicsView*>("SettingsNodes"));
            CHECK(settings && settings->isVisible());
            for (auto *item:settings->scene()->items()) {
                auto *proxy=dynamic_cast<QGraphicsProxyWidget*>(item);
                if (!proxy) continue;
                if (auto *spin=proxy->widget()->findChild<QSpinBox*>())
                    if (spin->accessibleName()=="Enemy HP") spin->setValue(4);
                if (auto *box=proxy->widget()->findChild<QComboBox*>())
                    if (box->isEditable()) box->setEditText("Pass");
            }
            CHECK(host.nodeEditor->pending() && host.nodeEditor->apply());
            CHECK(host.scene.arena->enemyHP==4 && host.scene.hud.item=="Pass" && !host.nodeEditor->pending());
        }
        textureExport();
        terrainWorkflow();
        Editor w;
        w.resize(1280,720);
        w.show();
        QTest::qWait(60);
        logging(w);
        textures(w, root);
        billboards(root);
        libraryMenu(w);
        assetCommands(w);
        replaceModel(w);
        cancelBlenderEdit(w);
        proceduralAssets(w, root);
        CHECK(Blender::executable(QCoreApplication::applicationFilePath()) == QCoreApplication::applicationFilePath());
        CHECK(Blender::executable(root.filePath("missing blender")).isEmpty());
        CHECK(QFile::exists(":/scene/bridge.zip") && QFile::exists(":/scene/blender_session.py"));
        {
            AssetCatalog catalog;
            auto sample = w.library.value("crate");
            sample.name = "Category test";
            const QString key = "test-" + root.dirName();
            Library items{{"house", w.library.value("house")}, {key, sample}};
            catalog.refresh(items, key);
            auto *groups = catalog.findChild<QComboBox*>("assetCategory");
            auto *assign = catalog.findChild<QPushButton*>("setCategory");
            groups->setCurrentText("Uncategorized");
            CHECK(catalog.assets->currentKey() == key);
            auto set = [&](const QString &text) {
                QTimer::singleShot(30, [text] {
                    auto *input = qobject_cast<QInputDialog*>(QApplication::activeModalWidget());
                    CHECK(input && input->isComboBoxEditable());
                    input->setTextValue(text);
                    input->accept();
                });
                assign->click();
            };
            set("Garden props");
            CHECK(groups->currentText() == "Garden props");
            AssetCatalog reopened;
            reopened.refresh(items);
            auto *search = reopened.findChild<QLineEdit*>();
            search->setText("garden test");
            CHECK(reopened.assets->currentKey() == key);
            reopened.findChild<QComboBox*>("assetCategory")->setCurrentText("Buildings");
            CHECK(!reopened.assets->currentItem());
            search->clear();
            CHECK(reopened.assets->currentKey() == "house");
            set("Uncategorized");
            reopened.syncPreferences();
            CHECK(reopened.assets->categories.get(key).isEmpty());
            CHECK(groups->findText("Garden props") == -1);
        }
        for (const auto &suffix : {QString("picoscene"),QString("hpp"),QString("sprite3d"),QString("png")}) {
            QFile original(root.filePath("existing."+suffix));
            CHECK(original.open(QIODevice::NewOnly|QIODevice::WriteOnly));
            original.write("keep");
            original.close();
            for (auto path : {root.filePath("existing"),original.fileName()}) {
                int prompts = 0;
                choose(path,&prompts);
                if (suffix=="picoscene") CHECK(!w.save(true));
                else if (suffix=="hpp") w.exportHeader();
                else CHECK(chooseSavePath(&w,"Test",{}, "File (*."+suffix+")").isEmpty());
                CHECK(prompts==1);
                CHECK(original.open(QIODevice::ReadOnly) && original.readAll()=="keep");
                original.close();
            }
        }
        choose(root.filePath("math.py"));
        w.buildApp();
        CHECK(w.buildLog.contains("picoware/apps/games/Game_math.py"));
        CHECK(QFileInfo::exists(root.filePath("Game_math.py")) && !QFileInfo::exists(root.filePath("math.py")));
        w.buildWindow->hide();
        int prompts=0;
        choose(root.filePath("math"),&prompts);
        CHECK(chooseSavePath(&w,"Test",{},"SD (*.py)",true).isEmpty() && prompts==1);
        CHECK(GamePackage::appName("Moon Run")=="Game_Moon_Run_3120cbde00");
        auto large = starterWorld(Starter::Room);
        auto &objects = large.rooms[large.entry].objects;
        const auto example = objects.first();
        while (objects.size()<1024) objects.append(example);
        CHECK(!largeRoomWarning(large,w.library).isEmpty());
        gameFlow(w,root);
        for (auto starter : {Starter::Room,Starter::KeyDoor,Starter::Tiles,Starter::Exploration,Starter::Maze,
                             Starter::Escape,Starter::Dungeon,Starter::Quest,Starter::Mystery,Starter::Arena}) {
            const auto folder = root.filePath("Sample "+QString::number(int(starter)));
            w.newProject(false,starter,folder);
            CHECK(w.project.startsWith(folder+"/"));
            const auto manifest=w.project;
            const auto expected=serialize(w.scene,w.library);
            CHECK(w.save(false));
            w.openDocument(manifest);
            CHECK(serialize(w.scene,w.library)==expected);
            w.togglePlayAction->trigger();
            QTest::qWait(40);
            CHECK(w.stop->isEnabled() && (w.tileWorkspace || w.playView()->isPlaying()));
            w.stop->click();
            w.buildApp(Editor::BuildTarget::Check);
            CHECK(w.buildLog.contains("Build check passed"));
            const QDir screenshots(qEnvironmentVariable("STUDIO_TEST_SCREENSHOTS"));
            const bool capture=qEnvironmentVariableIsSet("STUDIO_TEST_SCREENSHOTS");
            if(starter==Starter::Exploration) {
                CHECK(w.buildLog.contains("Estimated startup peak"));
                if(capture) {
                    const auto old=w.buildWindow->size();
                    w.buildWindow->resize(760,665);
                    QTest::qWait(70);
                    CHECK(w.buildWindow->grab().save(screenshots.filePath("check-build.png")));
                    w.buildWindow->resize(old);
                }
                w.buildWindow->hide();
                for(auto action:w.findChildren<QAction*>()) if(action->text()=="First game walkthrough…") action->trigger();
                auto *tour=w.findChild<QDialog*>("FirstGameTour");
                CHECK(tour && tour->isVisible());
                auto *progress=tour->findChild<QProgressBar*>();
                CHECK(progress && progress->value()==1);
                for(int i=1;i<6;++i) {
                    for(auto *b:tour->findChildren<QPushButton*>()) if(b->text()=="Next") {b->click();break;}
                    CHECK(progress->value()==i+1);
                    if(i==3 && capture) {
                        QTest::qWait(340);
                        CHECK(tour->grab().save(screenshots.filePath("first-game.png")));
                    }
                }
                tour->close();
                CHECK(serialize(w.scene,w.library)==expected);
            }
            w.buildWindow->hide();
            auto library=readLibrary();
            PlayWorld world;
            Scene entry;
            QString path,error;
            CHECK(projectOpeningScene(manifest,path).isEmpty());
            CHECK(readSceneFile(path,library,entry).isEmpty());
            CHECK(loadPlayWorld(manifest,path,entry,path,entry,library,world).isEmpty());
            auto bytes=buildPicoCalcApp(world,library,error);
            CHECK(error.isEmpty() && bytes.contains("def start("));
            CHECK(GamePackage::write(folder+".zip","Game_Test",bytes,bool(entry.tiles),bool(entry.arena),
                                     {{"author","Sample Author"}}).isEmpty());
            const auto game = unzip(folder+".zip");
            CHECK(game.value("README.txt").contains("Sample Author"));
            CHECK(game.value("README.txt").contains("Applications > Games"));
            CHECK(!game.contains("picoware/apps/Game_Test.py"));
            CHECK(game.value("picoware/apps/games/Game_Test.py")==bytes);
            const auto scenes = projectScenes(manifest);
            CHECK(scenes.size()==world.rooms.size());
            CHECK(GamePackage::archiveProject(folder+"-source.zip",manifest,scenes).isEmpty());
            const auto source = unzip(folder+"-source.zip");
            CHECK(source.size()==scenes.size()+1 && source.value(world.entry)==expected);
            if (starter==Starter::Exploration) {
                {
                    SceneRecovery active;
                    CHECK(active.snapshot(path,manifest,expected));
                    CHECK(SceneRecovery::available().isEmpty());
                }
                CHECK(SceneRecovery::available().size()==1);
                QTimer::singleShot(80,[]{
                    auto *dialog=QApplication::activeModalWidget();
                    for (auto *b : dialog->findChildren<QPushButton*>())
                        if (b->text()=="Recover scene") { b->click(); return; }
                    qFatal("Missing recovery action");
                });
                w.welcome(true);
                CHECK(w.isWindowModified() && w.recovered && serialize(w.scene,w.library)==expected);
                choose(root.filePath("recovered"));
                CHECK(w.save(false) && w.file.endsWith("recovered.picoscene"));
                CHECK(SceneRecovery::available().isEmpty());
            }
        }
        auto *reader = createHelpReader(&w);
        reader->show();
        auto *search = reader->findChild<QLineEdit*>();
        auto *topics = reader->findChild<QListWidget*>();
        CHECK(topics->count()>=28);
        for (auto term : {"Target board","Preview board","Customize ribbon","key tips","Space X","divider between them","Command palette","Debug Scene","Package and Reveal","Create and Play","Solo selected layer","Live node updates","Preview a draft Game Flow","Build did not run","Guard patrol","Graph diagnostics","Typed reward","UI Designer","First game walkthrough","Estimated startup peak","Beacon Run","World Map","Advance quest","Remember room","Watch for player","Edit collision box","Camera timeline","Insert Linked Prefab","Sky Ferry","Run prop function","Collision box","State machine","Performance profiler","Design panel","Cloud Run","Round Trip","Edit waypoints","Bind control","Input cooldown","Calculate variable","Camera pan","Animation state","Breakpoint","Switchyard","Track manager","Design HUD","Stream scenery","Props collide","Save Prop Prefab","Pick in view","Trade items","Answer chosen","Set checkpoint","Market Day","Random item","Game Settings","HUD item indicator","AND NOT","Timer expires","Repeat timer","Beat the Clock","Open target","Play Inspector","Set counter","Game Flow","Title Menu Setup","Fail level","Back Up and Install","Applications → Games","Logo Editor","Edit Logo","Game Flow canvas","Project Browser","Recover scene","Check Game Compatibility","Archive Project",
                          "Set category", "Blender executable", "Send to Studio", "Cancel a Blender edit", "Bake in Blender",
                          "Save to Library and Return to Scene", "compact library", "Quad View", "Review bake",
                          "Delete from Library", "Rename in Library", "Select in Scene",
                          "Generate Asset", "Procedural Generator", "Bake to Mesh", "Window bays",
                          "Terrain Editor", "Save Terrain to Library", "Regenerate Active Terrain", "Bake Chunk to Library", "Crater stamp", "Scatter Assets",
                          "Check UVs", "Bake Texture Atlas", "Textures baked to face colors", "View Log", "Open Log Folder", "Close after send"}) {
            search->setText(term);
            search->returnPressed();
            CHECK(topics->currentItem() && !topics->currentItem()->isHidden());
        }
    }
};

int main(int argc,char **argv) {
    // The cancel test launches this binary as a disposable Blender stand-in.
    if (argc > 1 && QByteArray(argv[1]) == "--factory-startup") return 0;
    QTemporaryDir tmp;
    CHECK(tmp.isValid());
    qputenv("XDG_CONFIG_HOME",tmp.path().toUtf8());
    qputenv("XDG_DATA_HOME",tmp.path().toUtf8());
    QApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
    QApplication app(argc,argv);
    app.setApplicationName("SceneStudioTest-"+QFileInfo(tmp.path()).fileName());
    QSettings::setPath(QSettings::NativeFormat,QSettings::UserScope,tmp.path());
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,tmp.path());
    StudioLog::start(tmp.path());
    if(app.arguments().contains("--ribbon"))StudioTest::sceneRibbon();
    else if(app.arguments().contains("--boards")) StudioTest::displays(QDir(tmp.path()));
    else StudioTest::run(QDir(tmp.path()));
}
