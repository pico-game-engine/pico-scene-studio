#define STUDIO_TESTS
#include "main.cpp"
#include "play_collision.hpp"
#include "tile_camera.hpp"
#include "tile_library.hpp"
#include "midi.hpp"
#include "editor_themes.hpp"
#include "offscreen.hpp"
#include "midi_editor.hpp"
#include "score.hpp"
#include "midi_ports.hpp"
#include "node_canvas.hpp"
#include "node_code_panel.hpp"
#include "pie_layout.hpp"
#include "mesh_operations.hpp"
#include "event_dialog.hpp"
#include <QPlainTextEdit>
#include <QTableWidget>
#include "settings_nodes.hpp"
#include "blender.hpp"
#include "asset_generator.hpp"
#include <QTemporaryDir>
#include <QStandardPaths>
#include <QTest>
#include <QThread>
#include <QToolTip>
#include <QContextMenuEvent>
#include <QWheelEvent>
#include <QTabBar>
#include "graph_checks.hpp"
#include <QScrollArea>
#include <QScrollBar>
#include <archive.h>
#include <archive_entry.h>

#define CHECK(condition)                                 \
    do                                                   \
    {                                                    \
        if (!(condition))                                \
            qFatal("Line %d: %s", __LINE__, #condition); \
    } while (false)

static QDialog *visibleTool(QString id)
{
    CHECK(!QApplication::activeModalWidget());
    for (auto *w : QApplication::allWidgets())
        if (w->isVisible() && w->objectName() == id)
            if (auto *dialog = qobject_cast<QDialog *>(w))
                return dialog;
    qFatal("Missing tool %s", qPrintable(id));
}

static void submitDraft(QString name, bool apply = true)
{
    auto *form = visibleTool("DraftInput");
    if (auto *line = form->findChild<QLineEdit *>("DraftValue"))
        line->setText(name);
    else
    {
        auto *box = form->findChild<QComboBox *>("DraftValue");
        CHECK(box && box->isEditable());
        box->setEditText(name);
    }
    form->findChild<QDialogButtonBox *>()->button(apply ? QDialogButtonBox::Apply : QDialogButtonBox::Cancel)->click();
    CHECK(!form->isVisible());
}

static bool showsGuide(QWidget *widget, QColor color)
{
    const auto image = widget->grab().toImage().convertToFormat(QImage::Format_RGB32);
    int count = 0;
    for (int y = 0; y < image.height(); ++y)
    {
        const auto *pixels = reinterpret_cast<const QRgb *>(image.constScanLine(y));
        for (int x = 0; x < image.width(); ++x)
            if (pixels[x] == color.rgb() && ++count > 8)
                return true;
    }
    return false;
}

static QMap<QString, QByteArray> unzip(const QString &path)
{
    QFile f(path);
    CHECK(f.open(QIODevice::ReadOnly));
    const auto bytes = f.readAll();
    archive *reader = archive_read_new();
    archive_read_support_format_zip(reader);
    CHECK(archive_read_open_memory(reader, bytes.constData(), bytes.size()) == ARCHIVE_OK);
    archive_entry *entry;
    QMap<QString, QByteArray> contents;
    while (archive_read_next_header(reader, &entry) == ARCHIVE_OK)
    {
        QByteArray data(archive_entry_size(entry), Qt::Uninitialized);
        CHECK(archive_read_data(reader, data.data(), data.size()) == data.size());
        contents.insert(QString::fromUtf8(archive_entry_pathname_utf8(entry)), data);
    }
    archive_read_free(reader);
    return contents;
}

// Use a real Qt file chooser and cancel either Qt's own prompt or the final-name prompt.
static void choose(const QString &path, int *count = nullptr)
{
    QTimer::singleShot(40, [path, count]
                       {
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
        QMetaObject::invokeMethod(d,"accept"); });
}

struct StudioTest
{
    template<class Canvas, class Angle>
    static void checkOrbit(Editor &host, Canvas *canvas, Angle angle)
    {
        CHECK(canvas);
        const auto revision = host.revision;
        const double initial = angle(canvas->framing());
        CHECK(canvas->navigateView(view_nav::Motion::Orbit, {30,0}, true));
        CHECK(angle(canvas->framing()) == initial);
        auto point = canvas->rect().center();
        QTest::mousePress(canvas, Qt::MiddleButton, {}, point);
        CHECK(!canvas->navigateView(view_nav::Motion::Orbit, {30,0}, false));
        QTest::mouseRelease(canvas, Qt::MiddleButton, {}, point + QPoint(30,0));
        CHECK(angle(canvas->framing()) != initial);
        CHECK(canvas->navigateView(view_nav::Motion::Orbit, {-30,0}, false));
        CHECK(qAbs(angle(canvas->framing()) - initial) < .001);
        CHECK(host.revision == revision);
        canvas->repaint();
    }

    static void choosePopup(QString text)
    {
        auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
        if (!menu)
            qFatal("Missing popup for %s", qPrintable(text));
        for (auto *a : menu->actions())
            if (a->text() == text && a->isEnabled())
            {
                menu->setActiveAction(a);
                QTest::keyClick(menu, Qt::Key_Return);
                return;
            }
        qFatal("Missing action %s", qPrintable(text));
    }

    static QDialog *tool(Editor &host, QString title)
    {
        QTest::qWait(35);
        auto *shelf = host.toolShelf;
        CHECK(shelf->count() > 0 && !QApplication::activeModalWidget());
        auto *form = shelf->form(shelf->currentIndex());
        CHECK(form->windowTitle() == title && form->isVisible() && form->window() == &host);
        return form;
    }

    static void rhythmEditor(const QDir &root)
    {
        loadEditorAppearance();
        Editor host;
        host.resize(920, 680);
        host.show();
        QString manifest;
        auto world = rhythm::foundry();
        CHECK(createProject(root.filePath("Shift"), world, host.library, manifest).isEmpty());
        host.openDocument(manifest);
        QTest::qWait(100);
        auto *workspace = host.tileWorkspace;
        CHECK(workspace);
        auto *board = workspace->inputTarget();
        auto &map = host.scene.tiles->beatmap;
        auto original = map;
        auto initialRules = host.scene.tiles->rules;
        const auto dashboard = host.dashboardModel(false);
        CHECK(dashboard.subtitle.contains("Rhythm game") && dashboard.mapSize.contains("42 notes"));
        CHECK(dashboard.pages.first().tasks[3].detail.contains("50%"));
        CHECK(host.ribbon->tabs->tabText(SceneRibbon::Design) == "Rhythm");
        auto button = [](QWidget *parent, QString text) -> QPushButton *
        {
            for (auto *b : parent->findChildren<QPushButton *>())
                if (b->text() == text && b->isVisible())
                    return b;
            qFatal("Missing button %s", qPrintable(text));
        };
        dashboard.pages.first().tasks[3].run();
        auto *draft = tool(host, "Beatmap");
        button(draft, "From music")->click();
        CHECK(draft->property("roomDraft").toBool());
        draft->reject();
        QTest::qWait(35);
        CHECK(map == original && host.scene.tiles->rules == initialRules);
        workspace->beatmap();
        button(tool(host, "Beatmap"), "Start music…")->click();
        QTest::qWait(70);
        CHECK(host.audio->isVisible() && !QApplication::activeModalWidget());
        button(host.audio, "Cancel")->click();
        QTest::qWait(50);
        CHECK(map == original && host.scene.tiles->rules == initialRules);
        host.audioPanel->toggleAction()->setChecked(false);
        QTest::mouseClick(board, Qt::RightButton);
        auto *form = tool(host, "Beatmap");
        auto *grid = form->findChild<QWidget *>("BeatGrid");
        CHECK(grid && grid->isVisible());
        auto *lanes = form->findChild<QComboBox *>("BeatLanes");
        CHECK(lanes && lanes->currentData() == 7 && map["lanes"] == 7);
        lanes->setCurrentIndex(0);
        CHECK(lanes->currentData() == 7 && map == original);
        QTest::keyClick(grid, Qt::Key_Space);
        auto *box = form->findChild<QDialogButtonBox *>();
        auto *apply = box->button(QDialogButtonBox::Apply);
        auto *cancel = box->button(QDialogButtonBox::Cancel);
        auto *fields = form->findChild<QScrollArea *>("DraftFields");
        CHECK(fields && fields->isAncestorOf(grid) && !fields->isAncestorOf(box));
        QTest::qWait(35);
        const auto footer = apply->mapTo(form, QPoint());
        fields->verticalScrollBar()->setValue(fields->verticalScrollBar()->maximum());
        CHECK(apply->mapTo(form, QPoint()) == footer && cancel->x() < apply->x());
        CHECK(apply->property("studioApply").toBool() && !cancel->property("studioApply").toBool());
        CHECK(!apply->visibleRegion().isEmpty() && !cancel->visibleRegion().isEmpty());
        QPushButton *loop = nullptr;
        for (auto *b : form->findChildren<QPushButton *>())
            if (b->text() == "Loop bar")
                loop = b;
        CHECK(loop);
        loop->click();
        CHECK(loop->isChecked());
        host.toolShelf->panel->toggleAction()->setChecked(false);
        QTest::qWait(65);
        CHECK(!loop->isChecked() && map == original);
        workspace->beatmap();
        CHECK(tool(host, "Beatmap") == form);
        map["goal"] = 42;
        apply->click();
        CHECK(form->isVisible() && map["goal"] == 42);
        map = original;
        cancel->click();
        QTest::qWait(50);
        CHECK(map == original);
        board->setFocus();
        QTest::keyClick(board, Qt::Key_F10, Qt::ShiftModifier);
        form = tool(host, "Beatmap");
        grid = form->findChild<QWidget *>("BeatGrid");
        QTest::keyClick(grid, Qt::Key_Up);
        QTest::keyClick(grid, Qt::Key_Space);
        QTest::mousePress(grid, Qt::LeftButton, {}, QPoint(27, 30));
        QTest::mouseMove(grid, QPoint(27 + (grid->width() - 24) * 3 / 16, 30));
        QTest::mouseRelease(grid, Qt::LeftButton, {}, QPoint(27 + (grid->width() - 24) * 3 / 16, 30));
        form->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Apply)->click();
        CHECK(map["notes"].toArray().first().toArray() == QJsonArray({0, 0, 3}));
        CHECK(map["notes"].toArray()[1].toArray() == QJsonArray({0, 6, 0}));
        CHECK(rhythm::clip(host.scene.tiles->rules, "start").contains("494:360"));
        CHECK(host.scene.tiles->rules != initialRules && map["linked"].toBool());
        QTest::qWait(50);
        // Existing documents have no lane count. Their four controls stay
        // intact until the creator explicitly enables the extra rows.
        map = QJsonObject{{"notes", QJsonArray{}}};
        workspace->beatmap();
        form = tool(host, "Beatmap");
        grid = form->findChild<QWidget *>("BeatGrid");
        lanes = form->findChild<QComboBox *>("BeatLanes");
        CHECK(lanes->currentData() == 4 && grid->isVisible());
        lanes->setCurrentIndex(1);
        CHECK(!map.contains("lanes") && lanes->currentData() == 7);
        QCheckBox *record = nullptr;
        for (auto *b : form->findChildren<QCheckBox *>())
            if (b->text() == "Record taps")
                record = b;
        loop = nullptr;
        for (auto *b : form->findChildren<QPushButton *>())
            if (b->text() == "Loop bar")
                loop = b;
        CHECK(record && loop);
        record->click();
        loop->click();
        for (auto key : {Qt::Key_9, Qt::Key_O, Qt::Key_0})
            QTest::keyClick(grid, key);
        loop->click();
        form->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Apply)->click();
        CHECK(map["lanes"] == 7 && map["notes"].toArray().size() == 3);
        for (int i = 0; i < 3; i++)
            CHECK(map["notes"].toArray()[i].toArray()[1] == 4 + i);
        auto test = world.rooms[world.entry].tiles.value();
        test.beatmap["notes"] = QJsonArray{QJsonArray{1, 1, 2}, QJsonArray{4, 2, 0}, QJsonArray{6, 3, 0}};
        rhythm::Run run;
        run.start(test);
        auto event = [](QString) {};
        run.advance(166, event);
        run.key(1, true, event);
        run.key(1, false, event);
        run.advance(498 - 90, event);
        run.key(2, true, event);
        run.advance(332 + 90, event);
        run.key(3, true, event);
        run.advance(600, event);
        CHECK(run.complete && run.misses == 1 && run.perfect == 1 && run.hits == 2);
    }

    static void recoveryWorkflow(const QDir &root)
    {
        loadEditorAppearance();
        const QDir fixture(QFINDTESTDATA("fixtures/legacy-project"));
        CHECK(root.mkpath("Original/rooms"));
        const auto original = root.filePath("Original/Legacy.picoproject");
        CHECK(QFile::copy(fixture.filePath("Legacy.picoproject"), original));
        for (auto path : projectScenes(fixture.filePath("Legacy.picoproject")))
            CHECK(QFile::copy(fixture.filePath(path), root.filePath("Original/" + path)));
        auto read = [](const QString &path)
        {QFile f(path);CHECK(f.open(QIODevice::ReadOnly));return f.readAll(); };
        const auto zip = root.filePath("Museum.zip");
        const auto room = root.filePath("Museum/rooms/entry.picoscene");
        QByteArray saved;
        {
            Editor host;
            host.resize(1200, 760);
            host.show();
            host.openDocument(original);
            const auto prior = host.scene.nodeLayout;
            choose(root.filePath("Museum"));
            host.upgradeAction->trigger();
            CHECK(host.file == room && host.scene.nodeLayout == prior);
            host.beforeEdit("Move player");
            host.scene.spawn += QPointF(.1, 0);
            host.edit(true);
            CHECK(host.save(false));
            saved = read(room);
            CHECK(host.save(false) && saved == read(room));
            CHECK(writeBytesToFile(room, saved + " ").isEmpty());
            CHECK(!host.save(false) && host.lastFailure.contains("changed on disk"));
            CHECK(read(room) == saved + " ");
            CHECK(writeBytesToFile(room, saved).isEmpty());
            CHECK(host.save(false) && host.lastFailure.isEmpty());
            CHECK(host.writeProjectArchive(zip, projectScenes(host.project), false).isEmpty());
            host.beforeEdit("Move player again");
            host.scene.spawn += QPointF(.1, 0);
            host.edit(true);
            CHECK(QMetaObject::invokeMethod(host.findChild<QTimer *>("RecoveryTimer"), "timeout"));
            CHECK(SceneRecovery::available().isEmpty());
            // Interrupt an actual atomic save before commit. Release the session
            // lock without the normal close handler consuming its snapshot.
            QSaveFile interrupted(room);
            CHECK(interrupted.open(QIODevice::WriteOnly) && interrupted.write("{") == 1);
            interrupted.cancelWriting();
        }
        CHECK(saved == read(room) && SceneRecovery::available().size() == 1);
        Editor fresh;
        fresh.resize(940, 680);
        fresh.show();
        fresh.welcome(true);
        auto *welcome = visibleTool("Welcome");
        auto press = [&](QString text)
        {
            for (auto *b : welcome->findChildren<QPushButton *>())
                if (b->text() == text && b->isVisible() && b->isEnabled())
                {
                    b->setFocus();
                    QTest::keyClick(b, Qt::Key_Space);
                    QTest::qWait(35);
                    return;
                }
            qFatal("Missing action %s", qPrintable(text));
        };
        press("Preview recovery");
        fresh.toolShelf->panel->toggleAction()->setChecked(false);
        fresh.welcome();
        CHECK(visibleTool("Welcome") == welcome);
        press("Cancel");
        CHECK(!fresh.recovered && saved == read(room));
        press("Preview recovery");
        const auto shots = qEnvironmentVariable("RECOVERY_SHOTS");
        if (!shots.isEmpty())
            CHECK(welcome->grab().save(QDir(shots).filePath("recovery-preview.png")));
        CHECK(writeBytesToFile(room, saved + " ").isEmpty());
        press("Recover scene");
        CHECK(!fresh.recovered && fresh.file.isEmpty());
        CHECK(writeBytesToFile(room, saved).isEmpty());
        press("Cancel");
        press("Preview recovery");
        press("Recover scene");
        CHECK(fresh.recovered && qAbs(fresh.scene.spawn.x() - .2) < .001);
        choose(root.filePath("Recovered.picoscene"));
        CHECK(fresh.save(false) && saved == read(room) && SceneRecovery::available().isEmpty());
        fresh.openDocument(root.filePath("Recovered.picoscene"));
        CHECK(qAbs(fresh.scene.spawn.x() - .2) < .001);
        fresh.play->click();
        CHECK(fresh.playView()->isPlaying());
        fresh.stop->click();
        fresh.welcome();
        welcome = visibleTool("Welcome");
        press("Restore project ZIP…");
        for (auto *field : welcome->findChildren<QLineEdit *>())
            if (field->accessibleName() == "Project ZIP")
                field->setText(zip);
        press("Preview archive");
        press("Cancel");
        CHECK(!root.exists("Museum-restored"));
        press("Restore project ZIP…");
        press("Preview archive");
        press("Restore and open");
        CHECK(fresh.file == root.filePath("Museum-restored/rooms/entry.picoscene"));
        CHECK(read(fresh.file) == saved && qAbs(fresh.scene.spawn.x() - .1) < .001);
        fresh.play->click();
        CHECK(fresh.playView()->isPlaying());
        fresh.stop->click();
        CHECK(read(original) == read(fixture.filePath("Legacy.picoproject")));
    }

    static void projectAssets(const QDir &root)
    {
        loadEditorAppearance();
        const auto output = qEnvironmentVariable("STUDIO_ASSET_CAPTURE");
        Editor host;
        host.resize(1370, 930);
        host.show();
        auto world = starterWorld(Starter::Exploration);
        world.target = GameTarget::read({{"board", "auto"}});
        const auto track = QString("Harbor|120|262,330,392,0");
        const auto fx = QString("Bell|60|784,1047");
        author::Document doc;
        author::primitive(doc.mesh, "Box", 1, {}, 0xffff);
        doc.texture = QImage(64, 64, QImage::Format_ARGB32);
        doc.texture.fill(Qt::red);
        const auto painted = doc.compile("Painted Box", false);
        host.library.insert(painted.key(), painted);
        for (auto &room : world.rooms)
        {
            room.rules.append(QJsonArray{"start", "always", "", "music", track});
            room.rules.append(QJsonArray{"pickup", "always", "", "sound", fx});
            room.nodeLayout = logic::encode(logic::fromRules(room.rules));
            room.objects.append(Object{painted.key(), {3, 3}});
        }
        CHECK(world.rooms.size() == 2);
        const auto folder = root.filePath("Harbor");
        QString manifest, error;
        CHECK(createProject(folder, world, host.library, manifest).isEmpty());
        const QDir dir(folder);
        for (auto name : {"scenes", "assets/models", "assets/textures", "assets/sprites", "assets/animations",
                          "assets/audio/music", "assets/audio/sfx", "assets/fonts", "assets/ui", "prefabs",
                          "graphs", "builds", ".studio/cache", ".studio/recovery"})
            CHECK(dir.exists(name));
        const auto files = project_assets::sources(dir);
        CHECK(files.filter("assets/audio/music/").size() == 1 && files.filter("assets/audio/sfx/").size() == 1);
        CHECK(files.filter("assets/textures/").size() == 2 && files.filter("assets/models/").size() == 1);
        CHECK(!files.filter("graphs/").isEmpty());
        auto read = [](const QString &path)
        {QFile f(path);CHECK(f.open(QIODevice::ReadOnly));return f.readAll(); };
        const auto path = dir.filePath(world.entry);
        CHECK(!read(path).contains(track.toUtf8()) && !read(path).contains(painted.mesh.toBase64()));
        auto assets = readLibrary();
        Scene restored;
        CHECK(readSceneFile(path, assets, restored).isEmpty());
        CHECK(serialize(restored, assets) == serialize(world.rooms[world.entry], host.library));
        const auto before = buildPicoCalcApp(world, host.library, error);
        CHECK(!before.isEmpty() && error.isEmpty());
        host.openDocument(manifest);
        CHECK(host.project == manifest && host.projectAssetsAction->isEnabled() && !host.upgradeAction->isEnabled());
        CHECK(host.save(false) && project_assets::sources(dir) == files);
        host.audioPanel->open();
        host.audio->openTrack({"HarborAlt|120|262,330,392,0", false});
        host.audio->findChild<QPushButton *>("SaveTrack")->click();
        CHECK(project_assets::sources(dir).filter("assets/audio/music/").size() == 2);
        host.audioPanel->toggleAction()->setChecked(false);
        host.projectAssetsAction->trigger();
        auto *browser = tool(host, "Project Assets");
        auto *tree = browser->findChild<QTreeWidget *>("ProjectAssetList");
        auto *filter = browser->findChild<QComboBox *>("ProjectAssetFilter");
        auto *search = browser->findChild<QLineEdit *>("ProjectAssetSearch");
        CHECK(tree && filter && search);
        filter->setCurrentIndex(1);
        CHECK(tree->topLevelItemCount() == 1 && tree->topLevelItem(0)->text(0) == "HarborAlt");
        filter->setCurrentIndex(2);
        CHECK(tree->topLevelItemCount() == 2);
        filter->setCurrentIndex(0);
        search->setText("Harbor");
        auto found = tree->findItems("Harbor", Qt::MatchExactly);
        CHECK(found.size() == 1 && found.first()->text(2) == "2");
        search->clear();
        tree->setCurrentItem(tree->findItems("Harbor", Qt::MatchExactly).first());
        QTest::qWait(100);
        if (!output.isEmpty())
        {
            CHECK(host.toolShelf->panel->grab().save(QDir(output).filePath("project-assets.png")));
            CHECK(host.grab().save(QDir(output).filePath("project-assets-editor.png")));
        }
        auto *alt = tree->findItems("HarborAlt", Qt::MatchExactly).first();
        tree->customContextMenuRequested(tree->visualItemRect(alt).center());
        auto *popup = qobject_cast<QMenu *>(QApplication::activePopupWidget());
        CHECK(popup && tree->currentItem() == alt && popup->actions().last()->text() == "Delete Unused…");
        popup->hide();
        QTimer::singleShot(40, []
                           {
            auto *box=qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
            CHECK(box && box->defaultButton()==box->button(QMessageBox::Cancel));
            box->reject(); });
        popup->actions().last()->trigger();
        CHECK(project_assets::sources(dir).filter("assets/audio/music/").size() == 2);
        tree->window()->activateWindow();
        tree->setFocus();
        QTest::qWait(70);
        CHECK(tree->hasFocus() && tree->currentItem() == alt);
        QTest::keyClick(tree, Qt::Key_F10, Qt::ShiftModifier);
        popup = qobject_cast<QMenu *>(QApplication::activePopupWidget());
        CHECK(popup && popup->actions().last()->text() == "Delete Unused…");
        popup->hide();
        auto *rename = popup->actions().at(1);
        CHECK(rename->text() == "Rename file…");
        rename->trigger();
        submitDraft("Other");
        CHECK(dir.exists("assets/audio/music/Other.picoasset"));
        CHECK(dir.exists(files.filter("assets/audio/music/").first()));
        const auto font = root.filePath("Display.ttf");
        CHECK(writeBytesToFile(font, "Original font source").isEmpty());
        choose(font);
        for (auto *button : browser->findChildren<QPushButton *>())
            if (button->text() == "Add source…")
                button->click();
        CHECK(read(dir.filePath("assets/fonts/Display.ttf")) == read(font));
        browser->reject();
        const auto group = logic::encode(logic::fromRules(QJsonArray{QJsonValue(QJsonArray{"start", "always", "", "music", track})}));
        CHECK(project_assets::Store(dir).save("group", "Harbor music", group).isEmpty());
        CHECK(!project_assets::Store(dir).save("group", "harbor MUSIC", {}).isEmpty());
        host.nodePanel->open();
        host.nodeEditor->showLibrary();
        bool foundGroup = false;
        for (auto *tree : host.nodeEditor->findChildren<QTreeWidget *>())
            foundGroup |= !tree->findItems("Harbor music", Qt::MatchRecursive | Qt::MatchContains).isEmpty();
        CHECK(foundGroup);
        host.nodePanel->toggleAction()->setChecked(false);
        const auto original = dir.filePath(files.filter("assets/audio/music/").first());
        CHECK(dir.mkpath("assets/audio/music/Themes"));
        auto moved = dir.filePath("assets/audio/music/Themes/Evening.picoasset");
        CHECK(QFile::rename(original, moved));
        CHECK(readSceneFile(path, assets, restored).isEmpty());
        CHECK(host.save(false) && !QFileInfo::exists(original));
        CHECK(writeBytesToFile(dir.filePath("assets/fonts/Notes.txt"), "Typeface credits").isEmpty());
        CHECK(writeBytesToFile(dir.filePath("prefabs/Crate.picoprefab"), serialize(restored, assets)).isEmpty());
        CHECK(writeBytesToFile(dir.filePath("builds/old.zip"), "build").isEmpty());
        CHECK(writeBytesToFile(dir.filePath(".studio/cache/draft"), "private").isEmpty());
        const auto zip = root.filePath("editable.zip");
        CHECK(GamePackage::archiveProject(zip, manifest, projectScenes(manifest)).isEmpty());
        auto archive = unzip(zip);
        CHECK(archive.contains("assets/fonts/Notes.txt") && archive.contains("prefabs/Crate.picoprefab"));
        CHECK(!archive.contains("builds/old.zip") && !archive.contains(".studio/cache/draft"));
        const QDir copy(root.filePath("Extracted"));
        for (auto it = archive.cbegin(); it != archive.cend(); ++it)
        {
            const auto dest = copy.filePath(it.key());
            CHECK(root.mkpath(QFileInfo(dest).absolutePath()));
            CHECK(writeBytesToFile(dest, it.value()).isEmpty());
        }
        PlayWorld replay;
        auto clean = readLibrary();
        CHECK(flow::load(copy.filePath("Harbor.picoproject"), {}, Scene{}, clean, replay).isEmpty());
        CHECK(buildPicoCalcApp(replay, clean, error) == before && error.isEmpty());
        auto groups = project_assets::Store(copy).values("group");
        CHECK(groups.size() == 1 && groups.first().second.toObject()["nodes"].toArray() == group);
        // Use the actual Save Group command on just the caller. The callback
        // shares its name with the timer but has a separate trigger namespace.
        host.nodePanel->open();
        host.nodeEditor->showSceneRules();
        studio_nodes::Canvas *canvas = nullptr;
        for (auto *w : host.nodeEditor->findChildren<QWidget *>())
            if (auto *c = dynamic_cast<studio_nodes::Canvas *>(w); c && !c->eventTools)
                canvas = c;
        QAction *saveGroup = nullptr;
        for (auto *a : host.nodeEditor->sceneCommands)
            if (a->text() == "Save Group…")
                saveGroup = a;
        CHECK(canvas && saveGroup && saveGroup->isEnabled());
        QJsonArray example{QJsonArray{"start", "always", "", "call", "reward"},
                           QJsonArray{"function:reward", "always", "", "emit", "paid"},
                           QJsonArray{"signal:paid", "always", "", "after", "paid=100"},
                           QJsonArray{"timer:paid", "always", "", "add", "coins=1"},
                           QJsonArray{"signal:paid", "cooldown", "gate=500", "add", "starts=1"},
                           QJsonArray{"timer:gate", "always", "", "add", "bonuses=1"}};
        auto source = example;
        source.append(QJsonArray{"signal:unrelated", "always", "", "message", "Skip"});
        canvas->graph = logic::fromRules(source);
        canvas->selected = {2};
        auto saveAs = [&](QString label, bool stale = false)
        {
            saveGroup->trigger();
            CHECK(host.toolShelf->currentIndex() >= 0 && !QApplication::activeModalWidget());
            auto *form = host.toolShelf->form(host.toolShelf->currentIndex());
            auto *field = form->findChild<QLineEdit *>("NodeGroupName");
            CHECK(field);
            if (label.isEmpty())
            {
                form->reject();
                return;
            }
            field->setText(label);
            if (stale)
                canvas->selected = {1};
            form->findChild<QDialogButtonBox *>()->accepted();
            CHECK(!QApplication::activeModalWidget());
            if (!form->isHidden())
                form->reject();
            if (stale)
                canvas->selected = {2};
        };
        const auto revision = host.revision;
        saveAs({});
        saveAs("Harbor Music");
        saveAs("Wrong target", true);
        CHECK(host.revision == revision && project_assets::Store(dir).values("group").size() == 1);
        saveAs("Delayed reward");
        CHECK(host.revision == revision + 1);
        saveAs("Delayed reward");
        CHECK(host.revision == revision + 1);
        auto saved = project_assets::Store(dir).values("group");
        CHECK(saved.size() == 2);
        auto reward = std::find_if(saved.begin(), saved.end(), [](auto pair)
                                   { return pair.first == "Delayed reward"; });
        CHECK(reward != saved.end());
        QJsonArray result;
        CHECK(logic::compile(logic::decode(reward->second.toObject()["nodes"].toArray()), GameKind::Room, result).isEmpty());
        CHECK(result == example);
        host.nodeEditor->reload();
        host.nodePanel->toggleAction()->setChecked(false);
        CHECK(read(copy.filePath("assets/fonts/Display.ttf")) == read(font));
        auto graph = flow::defaults(world);
        graph["start"] = QJsonObject{{"kind", "start"}, {"to", QJsonArray{"n3"}}};
        graph["n3"] = QJsonObject{{"kind", "splash"}, {"ms", 500}, {"art", flow::encodePicture(doc.texture)}, {"to", QJsonArray{"n1"}}};
        CHECK(host.updateManifest(manifest, "flow", graph));
        CHECK(project_assets::sources(dir).filter("assets/ui/").size() == 1);
        error = flow::load(manifest, {}, Scene{}, clean, replay);
        if (!error.isEmpty())
            qFatal("Reloading project art: %s", qPrintable(error));
        CHECK(replay.flow == graph);
        CHECK(host.updateManifest(manifest, "flow", graph));
        CHECK(project_assets::sources(dir).filter("assets/ui/").size() == 1);
        CHECK(QFile::rename(moved, root.filePath("Missing.picoasset")));
        CHECK(readSceneFile(path, assets, restored).contains("Missing project asset"));
        CHECK(!GamePackage::archiveProject(zip, manifest, projectScenes(manifest)).isEmpty());
        CHECK(unzip(zip) == archive);

        const auto sample = QFINDTESTDATA("../examples/Gem Audio.picoscene");
        QDir legacy(root.filePath("Legacy"));
        CHECK(legacy.mkpath("scenes"));
        const auto oldProject = legacy.filePath("Game.picoproject");
        CHECK(writeBytesToFile(oldProject, projectManifest("scenes/main.picoscene")).isEmpty());
        const auto oldFile = legacy.filePath("scenes/main.picoscene");
        CHECK(QFile::copy(sample, oldFile));
        host.openDocument(oldProject);
        CHECK(!host.projectAssetsAction->isEnabled() && host.upgradeAction->isEnabled());
        const auto oldBytes = read(oldFile);
        choose(root.filePath("Upgrade"));
        host.upgradeAction->trigger();
        CHECK(host.project.endsWith("/Upgrade/Upgrade.picoproject") && oldBytes == read(oldFile));
        CHECK(host.scene.tiles && project_assets::sources(QFileInfo(host.project).dir()).filter("assets/sprites/").size() > 0);
        CHECK(host.audio->findChild<QListWidget *>("TrackLibrary")->findItems("Project tracks", Qt::MatchExactly).size() == 1);
        choose(root.filePath("Portable.picoscene"));
        CHECK(host.save(true) && host.project.isEmpty());
        CHECK(read(host.file).contains("Firefly|125|") && !read(host.file).contains("$asset"));
        // A right click must target the second room even when both clips sound alike.
        QString audioProject;
        CHECK(createProject(root.filePath("Shared"), world, host.library, audioProject).isEmpty());
        host.openDocument(audioProject);
        host.audioPanel->open();
        host.audio->openTrack({fx, true});
        auto *shared = host.audio->findChild<QPushButton *>("SharedClips");
        CHECK(shared && shared->isVisible());
        const auto initial = read(audioProject);
        shared->click();
        QTest::qWait(100);
        {
            auto *dialog = visibleTool("SharedAudio");
            auto *uses = dialog->findChild<QTreeWidget *>("SharedClipUses");
            CHECK(uses && uses->topLevelItemCount() == 2);
            auto *first = uses->topLevelItem(0), *second = uses->topLevelItem(1);
            uses->setCurrentItem(first);
            uses->customContextMenuRequested(uses->visualItemRect(second).center());
            auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
            CHECK(menu && uses->currentItem() == second && menu->actions().at(1)->text() == "Share node");
            auto review = [](bool apply)
            {
                QTimer::singleShot(50, [apply]
                                   {
                    auto *box=qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
                    CHECK(box && box->defaultButton()==box->button(QMessageBox::Cancel));
                    box->button(apply?QMessageBox::Save:QMessageBox::Cancel)->click(); });
            };
            menu->hide();
            review(false);
            menu->actions().at(1)->trigger();
            CHECK(read(audioProject) == initial);
            dialog->activateWindow();
            uses->setFocus();
            QTest::qWait(70);
            QTest::keyClick(uses, Qt::Key_F10, Qt::ShiftModifier);
            menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
            CHECK(menu && uses->currentItem() == second);
            menu->hide();
            review(true);
            menu->actions().at(1)->trigger();
            CHECK(uses->topLevelItem(0)->text(3) == "Independent");
            CHECK(uses->topLevelItem(1)->text(3).contains("Selected clip"));
            auto press = [&](QString label)
            {
                for (auto *b : dialog->findChildren<QPushButton *>())
                    if (b->text() == label)
                    {
                        CHECK(b->isEnabled());
                        review(true);
                        b->click();
                        return;
                    }
                CHECK(false);
            };
            uses->setCurrentItem(uses->topLevelItem(0));
            press("Link");
            CHECK(uses->topLevelItem(0)->text(3).contains("Selected clip"));
            QTest::qWait(60);
            const auto capture = qEnvironmentVariable("STUDIO_SHARED_CAPTURE");
            if (!capture.isEmpty())
                CHECK(dialog->grab().save(QDir(capture).filePath("shared-clips.png")));
            press("Make unique");
            CHECK(uses->topLevelItem(0)->text(3) == "Independent");
            press("Undo clip change");
            CHECK(uses->topLevelItem(0)->text(3).contains("Selected clip"));
            dialog->reject();
        }
        CHECK(host.save(false));
        QJsonObject report;
        CHECK(host.clipCommand({}, report).isEmpty() && report["clips"].toArray().size() == 1);
        CHECK(report["clips"].toArray().first().toObject()["uses"].toArray().size() == 2);
    }

    static void nodeRuntime(const Scene &scene)
    {
        using namespace logic;
        int peak = 0;
        for (int count : {31, 32, 33})
        {
            QJsonArray burst;
            for (int j = 0; j < count; ++j)
                burst.append(QJsonArray{"start", "always", "", "emit", "ping"});
            burst.append(QJsonArray{"signal:ping", "always", "", "add", "seen=1"});
            CHECK(inspectGraph(burst, scene).size() == (count > 32 ? 1 : 0));
            QSet<QString> inventory;
            QString msg, end;
            RuleContext ctx{inventory, msg, end};
            PlayState state;
            CHECK(ctx.run(burst, "start", state) == (count <= 32));
            CHECK(state.counters.value("seen") == qMin(32, count));
        }
        QJsonArray queued;
        for (int j = 0; j < 17; ++j)
            queued.append(QJsonArray{"start", "always", "", "emit", "ping"});
        for (int j = 0; j < 2; ++j)
            queued.append(QJsonArray{"signal:ping", "always", "", "call", "act"});
        queued.append(QJsonArray{"function:act", "always", "", "chime", ""});
        CHECK(inspectGraph(queued, scene, &peak).size() == 1 && peak > 32);
        for (auto outcome : {"object", "success", "denied", "contact"})
            CHECK(!allowedOnOutcome("attach", outcome));
        CHECK(allowedOnOutcome("attach", {}));
        Graph cycle{Node{Condition, "flag", "a", {}, 1}, Node{Condition, "flag", "b", {}, 0}};
        QJsonArray result;
        CHECK(compile(cycle, GameKind::Room, result).contains("loop"));
        Graph fan{Node{Trigger, "start"}, Node{Condition, "flag", "ready", {}, 0}, Node{Condition, "once", "paid", {}, 1},
                  Node{Action, "clearFlag", "ready", {}, 2}, Node{Action, "add", "awards=1", {}, 2}};
        CHECK(compile(fan, GameKind::Room, result).isEmpty());
        CHECK(result.size() == 2 && result[0].toArray()[2] == result[1].toArray()[2]);
        for (auto layout : {QJsonArray{}, encode(fan)})
        {
            QJsonArray restored;
            CHECK(compile(sceneGraph(layout, result, GameKind::Room), GameKind::Room, restored).isEmpty());
            CHECK(restored == result);
            QSet<QString> items;
            QString msg, end;
            PlayState state;
            for (int j = 0; j < 2; ++j)
            {
                state.flags.insert("ready");
                RuleContext ctx{items, msg, end};
                CHECK(ctx.run(restored, "start", state));
            }
            CHECK(state.counters.value("awards") == 1);
        }
        fan[2].op = "cooldown";
        fan[2].value = "wait=500";
        CHECK(compile(fan, GameKind::Room, result).isEmpty());
        QSet<QString> items;
        QString msg, end;
        PlayState state;
        RuleContext retry{items, msg, end};
        CHECK(retry.run(result, "start", state) && state.timers.isEmpty());
        state.flags.insert("ready");
        CHECK(retry.run(result, "start", state) && state.timers.contains("wait"));
    }

    static void mechanics(const QDir &root)
    {
        {
            Scene level;
            Object a, b;
            a.asset = b.asset = "crate";
            level.objects << a << b;
            const auto left = a.id.toString(QUuid::WithoutBraces), right = b.id.toString(QUuid::WithoutBraces);
            auto assets = readLibrary();
            Preview player(level, assets);
            player.resize(360, 270);
            player.rebuild(level);
            CHECK(!player.setMode(Preview::Playing));
            level.rules = QJsonArray{QJsonArray{"collision:" + left + "|" + right, "always", "", "add", "hits=1"},
                                     QJsonArray{"watch:" + left + "|enter||700|0|0|1|0", "always", "", "add", "nearby=1"}};
            CHECK(validateRules(level.rules, GameKind::Room).isEmpty() && level.checkTargets().isEmpty());
            player.updateRules();
            QTest::qWait(135);
            CHECK(player.liveActors() && player.liveState()->counters["hits"] == 1 && player.liveState()->counters["nearby"] == 1);
            player.updateRules();
            QTest::qWait(75);
            CHECK(player.liveState()->counters["hits"] == 1 && player.liveState()->counters["nearby"] == 1);
            level.rules = {};
            player.updateRules();
            CHECK(player.liveActors()->triggers.isEmpty() && player.liveActors()->watches.isEmpty());
            player.setMode(Preview::Editing);
        }

        using namespace logic;
        loadEditorAppearance();
        const auto example = QFileInfo(__FILE__).dir().filePath("../examples/Shield Practice.picoscene");
        const auto path = root.filePath("Shield Practice.picoscene");
        CHECK(QFile::copy(example, path));
        Editor w;
        w.resize(1360, 920);
        w.show();
        w.openScene(path);
        CHECK(w.scene.rules.size() == 17 && w.scene.checkTargets().isEmpty());
        const auto rows = w.scene.rules;
        QString error;
        int peak = 0;
        CHECK(inspectGraph(rows, w.scene, &peak).isEmpty() && peak == 6);
        QJsonArray heavy{QJsonValue(QJsonArray{"function:f", "always", "", "message", "Test"})};
        for (int i = 0; i < 31; ++i)
            heavy.append(QJsonArray{"start", "chance", "50", "call", "f", "call", "f"});
        CHECK(inspectGraph(heavy, w.scene, &peak).isEmpty() && peak == 32);
        heavy.append(heavy.at(1));
        CHECK(inspectGraph(heavy, w.scene, &peak).size() == 1 && peak > 32);
        nodeRuntime(w.scene);
        auto app = buildPicoCalcApp(w.scene, w.library, error);
        CHECK(error.isEmpty() && app.contains("success:0") && app.contains("success:1"));
        const auto shot = qEnvironmentVariable("MECHANIC_SHOTS");
        if (!shot.isEmpty())
        {
            QFile f(QDir(shot).filePath("practice.py"));
            CHECK(f.open(QIODevice::WriteOnly) && f.write(app) == app.size());
        }
        // Rules-only rooms and old group layouts need stable IDs on every read.
        const auto fallback = sceneGraph({}, rows, GameKind::Room);
        CHECK(!fallback.isEmpty() && encode(fallback) == encode(sceneGraph({}, rows, GameKind::Room)));
        auto ancient = encode(studio_nodes::starterRule());
        for (int i = 0; i < ancient.size(); ++i)
        {
            auto row = ancient[i].toArray();
            while (row.size() > 8)
                row.removeLast();
            ancient[i] = row;
        }
        CHECK(decode(ancient).size() == 3 && encode(decode(ancient)) == encode(decode(ancient)));
        CHECK(encode(sceneGraph(ancient, rows, GameKind::Room)) == encode(fallback));
        CHECK(studio_nodes::sceneLibrary(GameKind::Room, {}, {{"Old group", ancient}}).last().available);
        // Every preset must compile alone and when inserted a second time.
        for (auto kind : {GameKind::Room, GameKind::Tiles, GameKind::Arena})
        {
            Graph definitions;
            for (const auto &p : studio_nodes::scenePresets(kind))
            {
                auto g = decode(p.data.toArray());
                QJsonArray compiled;
                CHECK(compile(g, kind, compiled).isEmpty());
                if (p.name == "Take Damage")
                {
                    // The example keeps the stock function body and adds music and hit cues.
                    CHECK(compiled.size() == 12);
                    for (int i = 0; i < compiled.size(); ++i)
                        CHECK(compiled[i] == rows[i + 2]);
                }
                if (p.name == "Typed reward" || p.name == "Reward function")
                {
                    subgraphs::isolate(g, definitions);
                    int base = definitions.size();
                    for (auto n : g)
                    {
                        if (n.input >= 0)
                            n.input += base;
                        definitions << n;
                    }
                }
                if (p.category != "Mechanics")
                    continue;
                auto copy = g;
                subgraphs::isolate(copy, g);
                for (const auto &n : copy)
                {
                    if (n.op == "function")
                        CHECK(subgraphs::entry(g, subgraphs::name(n)) < 0);
                    if (n.op == "timer")
                        CHECK(n.value == "delay_2");
                    if (n.op == "once" && n.value.startsWith("local."))
                        CHECK(n.value.endsWith("_2"));
                }
                CHECK(compile(copy, kind, compiled).isEmpty());
            }
            QJsonArray result;
            CHECK(compile(definitions, kind, result).isEmpty());
            CHECK(result[2].toArray()[4] == "reward_2|5,1|points");
        }
        const auto key = w.scene.objects.first().id.toString(QUuid::WithoutBraces);
        const auto prefix = "@" + key + ".";
        // The SD export above includes the chime. Exercise gameplay without
        // requiring a sound server on the headless test runner.
        for (int i = 0; i < w.scene.rules.size(); ++i)
        {
            auto row = w.scene.rules[i].toArray();
            if (row[3] == "chime")
            {
                row[3] = "set";
                row[4] = "chimed=1";
                w.scene.rules[i] = row;
            }
        }
        w.play->click();
        auto *view = w.playView();
        auto *state = view->liveState();
        CHECK(state && view->isPlaying());
        QTest::keyClick(view, Qt::Key_E);
        CHECK(state->counters.value(prefix + "blocked") == 1 && state->counters.value(prefix + "hp") == 2);
        CHECK(state->music.startsWith("Duel|") && state->effect.startsWith("Block|"));
        QTest::keyClick(view, Qt::Key_E);
        CHECK(state->counters.value(prefix + "hp") == 1 && state->effect.startsWith("Strike|"));
        for (int i = 0; i < 3; ++i)
            QTest::keyClick(view, Qt::Key_E);
        CHECK(state->quantities.value("Coin") == 1 && state->counters.value("chimed") == 1);
        w.stop->click();
        w.scene.rules = rows;
        w.ribbon->tabs->setCurrentIndex(SceneRibbon::Gameplay);
        w.nodePanel->open();
        w.nodeEditor->showSceneRules();
        w.nodeEditor->setLiveUpdates(false);
        QTest::qWait(90);
        for (auto *dock : w.findChildren<QDockWidget *>())
            if (w.nodePanel->ownsDock(dock))
                w.resizeDocks({dock}, {460}, Qt::Vertical);
        QTest::qWait(80);
        studio_nodes::Canvas *canvas = nullptr;
        for (auto *widget : w.nodeEditor->findChildren<QWidget *>())
            if (auto *c = dynamic_cast<studio_nodes::Canvas *>(widget); c && !c->eventTools)
                canvas = c;
        CHECK(canvas && canvas->isVisible());
        auto &g = canvas->graph;
        auto *menu = w.nodeEditor->findChild<QMenu *>("Subgraphs");
        auto *breadcrumb = w.nodeEditor->findChild<QToolButton *>("SubgraphPath");
        CHECK(menu && breadcrumb);
        auto action = [](QMenu *menu, QString title) -> QAction *
        {
            for (auto *a : menu->actions())
                if (a->text() == title)
                    return a;
            qFatal("Missing action %s", qPrintable(title));
        };
        auto enter = [&](int i)
        {
            CHECK(canvas->shown(i));
            const auto origin = canvas->world({});
            const double units = canvas->world({1, 0}).x() - origin.x();
            const auto pt = ((g[i].pos + QPointF(38, 14) - origin) / units).toPoint();
            CHECK(canvas->rect().contains(pt));
            QTest::mouseDClick(canvas, Qt::LeftButton, Qt::NoModifier, pt);
            QTest::qWait(60);
        };
        {
            Editor demo;
            const auto rewards = root.filePath("Gem Rewards.picoscene");
            CHECK(QFile::copy(QFileInfo(__FILE__).dir().filePath("../examples/Gem Rewards.picoscene"), rewards));
            demo.resize(1360, 920);
            demo.show();
            demo.openScene(rewards);
            demo.ribbon->tabs->setCurrentIndex(SceneRibbon::Gameplay);
            demo.nodePanel->open();
            demo.nodeEditor->showSceneRules();
            demo.nodeEditor->setLiveUpdates(false);
            QTest::qWait(70);
            studio_nodes::Canvas *view = nullptr;
            for (auto *child : demo.nodeEditor->findChildren<QWidget *>())
                if (auto *c = dynamic_cast<studio_nodes::Canvas *>(child); c && !c->eventTools)
                    view = c;
            CHECK(view);
            auto &nodes = view->graph;
            int idx = -1;
            for (int j = 0; j < nodes.size(); ++j)
                if (nodes[j].type == Else && nodes[j].op == "call")
                    idx = j;
            CHECK(idx >= 0);
            const auto original = encode(nodes);
            demo.nodeEditor->locateNode(idx);
            auto *commands = demo.nodeEditor->findChild<QMenu *>("Subgraphs");
            commands->aboutToShow();
            action(commands, "Route result")->trigger();
            CHECK(nodes[idx].value == "routeResult" && subgraphs::entry(nodes, "onDenied") >= 0);
            QJsonArray rows;
            CHECK(compile(nodes, GameKind::Tiles, rows).isEmpty() && rows[1].toArray()[6] == "routeResult");
            QTest::qWait(110);
            if (!shot.isEmpty())
                CHECK(demo.grab().save(QDir(shot).filePath("route-result.png")));
            view->history(true);
            CHECK(encode(nodes) == original);
            // Exercise the new dialog on the nested call, with the outer call
            // selected first. The same shortcut is available from the keyboard.
            Scene sample = demo.scene;
            for (const auto &p : studio_nodes::scenePresets(GameKind::Tiles))
                if (p.name == "Item reward")
                {
                    sample.nodeLayout = p.data.toArray();
                    CHECK(compile(decode(sample.nodeLayout), GameKind::Tiles, sample.tiles->rules).isEmpty());
                }
            demo.setDocument(sample, {}, {});
            demo.nodePanel->open();
            demo.nodeEditor->showSceneRules();
            demo.nodeEditor->setLiveUpdates(false);
            QTest::qWait(50);
            CHECK(nodes.size() > 5 && nodes[5].value.startsWith("grantReward|"));
            const auto draft = encode(nodes);
            const auto nested = nodes[5].id;
            demo.nodeEditor->locateNode(5);
            view->selected = {2};
            view->focusNode(5);
            auto selectRoute = [&]
            {
                QTimer::singleShot(0, view, [view]
                                   {
                    auto *pie=view->window()->findChild<QWidget*>("CanvasPie");
                    CHECK(pie);
                    for(auto *b:pie->findChildren<QPushButton*>()) if(b->text()=="Route integer result…") {
                        b->click();return;
                    }
                    CHECK(false); });
            };
            selectRoute();
            QTest::mouseClick(view, Qt::RightButton, Qt::NoModifier, view->rect().center());
            auto *form = tool(demo, "Route integer result");
            CHECK(view->current() == 5 && encode(nodes) == draft);
            form->reject();
            QTest::qWait(40);
            CHECK(encode(nodes) == draft);
            selectRoute();
            QTest::keyClick(view, Qt::Key_F10, Qt::ShiftModifier);
            form = tool(demo, "Route integer result");
            auto press = [form](QString label)
            {
                for (auto *button : form->findChildren<QPushButton *>())
                    if (button->isVisible() && button->text() == label)
                    {
                        button->click();
                        return;
                    }
                CHECK(false);
            };
            press("Add exit");
            CHECK(form->findChildren<QSpinBox *>().size() == 3);
            press("Remove exit");
            QTest::qWait(25);
            auto fields = form->findChildren<QSpinBox *>();
            CHECK(fields.size() == 2);
            fields.first()->setValue(2);
            auto *ok = form->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Ok);
            ok->click();
            CHECK(form->isVisible() && encode(nodes) == draft);
            form->reject();
            QTest::qWait(30);
            commands->aboutToShow();
            action(commands, "Route integer result…")->trigger();
            form = tool(demo, "Route integer result");
            if (!shot.isEmpty())
                CHECK(form->grab().save(QDir(shot).filePath("integer-result.png")));
            form->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Ok)->click();
            CHECK(nodes[5].value == "routeResult|arg.item,arg.amount,arg.fx|local.granted");
            CHECK(nodes[2].value.startsWith("pickupReward|") && subgraphs::entry(nodes, "otherwise") >= 0);
            CHECK(compile(nodes, GameKind::Tiles, rows).isEmpty());
            CHECK(nodes[subgraphs::entry(nodes, "routeResult") + 2].id == nested);
            CHECK(subgraphs::groupRules(nodes, {2}).size() == nodes.size());
            CHECK(encode(sceneGraph(encode(nodes), rows, GameKind::Tiles)) == encode(nodes));
            QJsonArray restored;
            CHECK(compile(sceneGraph({}, rows, GameKind::Tiles), GameKind::Tiles, restored).isEmpty() && restored == rows);
            CHECK(demo.nodeEditor->apply() && demo.scene.tiles->rules == rows);
            demo.history.undo();
            CHECK(demo.scene.tiles->rules == sample.tiles->rules);
        }
        // Expand each outcome without re-evaluating the condition.
        auto savedGraph = g;
        g = fromRules(QJsonArray{QJsonValue(QJsonArray{"pickup", "chance", "50", "chime", "", "message", "Miss"})});
        CHECK(g.size() == 4 && g[3].type == Else);
        canvas->selected = {1};
        canvas->refresh();
        menu->aboutToShow();
        CHECK(action(menu, "Split branches")->isEnabled());
        action(menu, "Split branches")->trigger();
        CHECK(g[2].op == "call" && g[3].op == "call" && g[2].value != g[3].value);
        CHECK(subgraphs::entry(g, g[2].value) >= 0 && subgraphs::entry(g, g[3].value) >= 0);
        // Reopening a picker must release the previous generated submenus.
        auto menuCount = [&] {
            menu->aboutToShow();
            canvas->editNode(0);
            if (auto *popup = QApplication::activePopupWidget())
                QTest::keyClick(popup, Qt::Key_Escape);
            QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
            return w.nodeEditor->findChildren<QMenu *>().size();
        };
        const auto opened = menuCount();
        for (int n = 0; n < 5; ++n)
            CHECK(menuCount() == opened);
        QJsonArray expanded;
        CHECK(compile(g, GameKind::Room, expanded).isEmpty() && expanded.size() == 3);
        CHECK(expanded[0].toArray()[1] == "chance" && expanded[1].toArray()[3] == "chime");
        canvas->history(true);
        CHECK(g.size() == 4 && g[2].op == "chime" && g[3].op == "message");
        g = savedGraph;
        canvas->selected.clear();
        canvas->undo.clear();
        canvas->redo.clear();
        canvas->refresh();

        // The temporary demo window owned focus. Return to the original canvas.
        w.activateWindow();
        canvas->setFocus();
        CHECK(QTest::qWaitFor([&]{return w.isActiveWindow() && canvas->hasFocus();}, 1000));
        w.nodeEditor->locateNode(2);
        enter(2);
        CHECK(breadcrumb->isVisible() && breadcrumb->text().contains("takeDamage"));
        CHECK(canvas->visibleNodes.size() == 7 && !canvas->shown(2));
        if (!shot.isEmpty())
            CHECK(w.grab().save(QDir(shot).filePath("subgraphs.png")));
        QTabBar *owners = nullptr;
        for (auto *tabs : w.nodeEditor->findChildren<QTabBar *>())
            if (tabs->accessibleName() == "Rule objects")
                owners = tabs;
        CHECK(owners && owners->currentIndex() == 1);
        owners->setCurrentIndex(2);
        CHECK(canvas->visibleNodes.size() == 7 && breadcrumb->text().contains("takeDamage"));
        owners->setCurrentIndex(1);
        QToolButton *button = nullptr;
        for (auto *b : w.nodeEditor->findChildren<QToolButton *>())
            if (b->defaultAction() == menu->menuAction() && b->isVisible())
                button = b;
        CHECK(button);
        QTimer::singleShot(40, menu, [menu]
                           {CHECK(menu->isVisible());menu->close(); });
        QTest::mouseClick(button, Qt::LeftButton);
        QTest::qWait(55);
        CHECK(action(menu, "Find callers")->menu()->actions().size() == 2);
        enter(12);
        CHECK(breadcrumb->text().contains("strike"));
        menu->aboutToShow();
        auto *add = action(menu, "Add call")->menu();
        CHECK(!action(add, "takeDamage")->isEnabled() && !action(add, "strike")->isEnabled());
        breadcrumb->click();
        CHECK(canvas->current() == 12 && breadcrumb->text().contains("takeDamage"));
        breadcrumb->click();
        CHECK(canvas->current() == 2 && !breadcrumb->isVisible());
        menu->aboutToShow();
        action(menu, "Detach copy")->trigger();
        CHECK(g[2].value == "takeDamage_2" && g[5].value == "takeDamage");
        CHECK(w.nodeEditor->pending() && w.nodeEditor->apply());
        w.nodeEditor->reload();
        CHECK(subgraphs::entry(g, "takeDamage_2") >= 0 && g[2].value == "takeDamage_2");
        menu->aboutToShow();
        action(menu, "New subgraph…")->trigger();
        submitDraft("bonus");
        CHECK(breadcrumb->text().contains("bonus") && g.last().op == "chime");
        w.nodeEditor->locateNode(g.size() - 1);
        menu->aboutToShow();
        action(action(menu, "Call on Game starts")->menu(), "bonus")->trigger();
        CHECK(g.last().op == "call" && g.last().value == "bonus" && w.nodeEditor->apply());
        // Verify the guard is only consumed after earlier conditions pass.
        PlayState gated;
        QSet<QString> bag;
        QString notice, ending;
        auto gate = QJsonArray{QJsonValue(QJsonArray{"pickup", "chain", QJsonArray{QJsonArray{"AND", "count", "Coin=3"}, QJsonArray{"AND", "once", "local.paid"}}, "give", "Key"})};
        auto pickup = [&]
        {RuleContext ctx{bag,notice,ending};CHECK(ctx.run(gate,"pickup",gated)); };
        pickup();
        CHECK(!gated.counters.contains("local.paid"));
        gated.give(bag, "Coin", 3);
        pickup();
        pickup();
        CHECK(gated.quantity(bag, "Key") == 1);
        Graph sequence = fromRules(QJsonArray{QJsonValue(QJsonArray{"start", "always", "", "set", "score=4"})});
        sequence.append(Node{Action, "add", "score=3", {444, 130}, 1});
        CHECK(subgraphs::extractionIssue(sequence, {2, 3}).isEmpty());
        int at = -1;
        auto extracted = subgraphs::extract(sequence, {2, 3}, "award", at);
        QJsonArray compiled;
        CHECK(at == 2 && compile(extracted, GameKind::Room, compiled).isEmpty());
        RuleContext ctx{bag, notice, ending};
        CHECK(ctx.run(compiled, "start", gated) && gated.counters.value("score") == 7);
        sequence[1].op = "chance";
        sequence[1].value = "50";
        CHECK(!subgraphs::extractionIssue(sequence, {2, 3}).isEmpty());
    }

    static void hoverHelp(const QDir &root)
    {
        loadEditorAppearance();
        const auto example = QFileInfo(__FILE__).dir().filePath("../examples/Gem Audio.picoscene");
        auto path = root.filePath("Gem Audio.picoscene");
        CHECK(QFile::copy(example, path));
        Editor w;
        w.resize(1220, 760);
        w.show();
        CHECK(studio_hints::describe(w.x, {}).contains("X axis"));
        w.openScene(path);
        w.ribbon->tabs->setCurrentIndex(SceneRibbon::Gameplay);
        w.nodePanel->open();
        w.nodeEditor->showSceneRules();
        QTest::qWait(100);
        // A ribbon button may have a shorter name than its QAction. Verify both
        // the synced value and the text Qt actually displays on hover.
        QToolButton *checkGame = nullptr, *quickSave = nullptr;
        for (auto *button : w.ribbon->findChildren<QToolButton *>())
        {
            if (button->text() == "Check Game")
                checkGame = button;
            if (button->defaultAction() == w.toolsForRibbon.save)
                quickSave = button;
        }
        CHECK(checkGame && checkGame->toolTip().contains("in memory"));
        CHECK(quickSave && quickSave->toolTip().contains("Write"));
        CHECK(studio_hints::command(w.toolsForRibbon.check).contains("Problems"));
        CHECK(studio_hints::command(w.toolsForRibbon.buildApp).contains("SD"));
        for (const auto &pair : QList<QPair<QString, QString>>{
                 {"LoopClip", "preview"}, {"LockRests", "rest positions"}, {"ClearClip", "silence"}, {"AddLayer", "HUD"}, {"PropertyOnce", "once"}})
        {
            auto *control = w.findChild<QAbstractButton *>(pair.first);
            CHECK(control && studio_hints::describe(control, {}).contains(pair.second));
        }
        studio_nodes::Canvas *canvas = nullptr;
        for (auto *child : w.nodeEditor->findChildren<QWidget *>())
            if (auto *c = dynamic_cast<studio_nodes::Canvas *>(child); c && !c->eventTools)
                canvas = c;
        CHECK(canvas && canvas->isVisible());
        auto hover = [](QWidget *widget, QPoint pos)
        {
            CHECK(widget->rect().contains(pos));
            QHelpEvent help(QEvent::ToolTip, pos, widget->mapToGlobal(pos));
            QApplication::sendEvent(widget, &help);
            QTest::qWait(50);
            return QToolTip::text();
        };
        auto saveTip = hover(quickSave, quickSave->rect().center());
        CHECK(saveTip.contains("Write") && saveTip.count(w.toolsForRibbon.save->shortcut().toString(QKeySequence::NativeText)) == 1);
        auto *loop = w.findChild<QAbstractButton *>("LoopClip");

        auto it = std::find_if(canvas->graph.begin(), canvas->graph.end(), [](auto &n)
                               { return n.op == "sound"; });
        CHECK(it != canvas->graph.end());
        const int sound = it - canvas->graph.begin();
        canvas->openBranch(sound);
        QTest::qWait(70);
        const auto center = canvas->rect().center();
        constexpr double zoom = .8;
        const auto origin = canvas->graph[sound].pos;
        canvas->restore(studio_nodes::Canvas::Camera{zoom, origin + QPointF(-72, 38)});
        const auto input = center + QPointF(72 * zoom, 16 * zoom).toPoint();
        const auto hint = hover(canvas, input + QPoint(46, -32));
        auto output = qEnvironmentVariable("HINT_SHOTS");
        if (!output.isEmpty())
        {
            QWidget *tip = nullptr;
            for (auto *top : QApplication::topLevelWidgets())
                if (top->windowType() == Qt::ToolTip && top->isVisible())
                    tip = top;
            CHECK(tip);
            // The offscreen backend keeps the tooltip in its own top-level window.
            auto screenshot = w.grab();
            QPainter painter(&screenshot);
            painter.drawPixmap(w.mapFromGlobal(tip->mapToGlobal(QPoint())), tip->grab());
            painter.end();
            CHECK(screenshot.save(QDir(output).filePath("node-hints.png")));
        }
        CHECK(hint.contains("Play a sound effect"));
        CHECK(hover(canvas, input + QPoint(46, 8)).contains("Current value"));
        CHECK(hover(canvas, input).contains("Input"));
        CHECK(hover(canvas, input + QPoint(88, -32)).contains("breakpoint"));
        QMenu *actions = nullptr;
        for (auto *button : w.nodeEditor->findChildren<QToolButton *>())
        {
            if (button->text() != "Add Node" || !button->menu())
                continue;
            if (!button->isVisible())
            {
                CHECK(studio_hints::describe(button, {}).contains("screen"));
                continue;
            }
            CHECK(hover(button, button->rect().center()).contains("trigger"));
            for (auto *entry : button->menu()->actions())
                if (entry->text() == "Action")
                    actions = entry->menu();
        }
        CHECK(actions);
        bool hasSound = false;
        for (auto *entry : actions->actions())
        {
            if (entry->text() != "Play sound")
                continue;
            actions->popup(w.mapToGlobal(QPoint(15, 15)));
            QTest::qWait(50);
            CHECK(hover(actions, actions->actionGeometry(entry).center()).contains("sound effect"));
            actions->hide();
            hasSound = true;
        }
        CHECK(hasSound);
        w.audioPanel->open();
        QTest::qWait(90);
        auto *roll = w.findChild<QWidget *>("PianoRoll");
        CHECK(roll && roll->isVisible());
        CHECK(loop->isVisible() && hover(loop, loop->rect().center()).contains("preview"));
        CHECK(hover(roll, roll->rect().center()).contains("Step "));
        for (auto kind : {"start", "level", "menu", "splash", "credits", "over", "fade", "exit"})
            CHECK(!studio_hints::flow(kind).isEmpty());
        QFile article(":/help/48-node-reference.html");
        CHECK(article.open(QIODevice::ReadOnly));
        const auto html = article.readAll();
        for (auto kind : {GameKind::Room, GameKind::Tiles, GameKind::Arena})
        {
            RuleVocabulary v(kind);
            const auto operations = v.triggers + v.tests + v.actions;
            for (const auto &op : operations)
            {
                auto text = studio_hints::operation(op);
                CHECK(text.size() > 15 && text != logic::caption(op));
                CHECK(html.contains(text.toHtmlEscaped().toUtf8()));
                CHECK(html.contains(logic::caption(op).toHtmlEscaped().toUtf8()));
            }
        }
    }

    static void tileLibrary(const QDir &root)
    {
        loadEditorAppearance();
        Editor w;
        w.resize(1310,850);
        w.show();
        QTest::qWait(80);
        w.newProject(false, Starter::Exploration, root.filePath("TileLibrary"));
        const auto room=relativeProjectScene(w.project,w.file);
        QString a,b;
        CHECK(w.writeLevel("firstmap",false,a,false,{},{},"tiles").isEmpty());
        CHECK(w.writeLevel("secondmap",false,b,false,{},{},"tiles").isEmpty());
        w.roomsDock->show();
        QTest::qWait(100);
        auto *tree=w.explorer->findChild<QTreeWidget*>("ProjectTree");
        auto open=[&](QString level) {
            tree->expandAll();
            for(QTreeWidgetItemIterator it(tree);*it;++it) {
                auto data=(*it)->data(0,Qt::UserRole).toJsonObject();
                if(data["kind"]!="level" || data["room"]!=level)continue;
                tree->scrollToItem(*it);
                auto point=tree->visualItemRect(*it).center();
                const auto before=w.roomsDock->width();
                QTest::mouseClick(tree->viewport(),Qt::LeftButton,{},point);
                QTest::mouseDClick(tree->viewport(),Qt::LeftButton,{},point);
                QTest::qWait(100);
                CHECK(relativeProjectScene(w.project,w.file)==level);
                CHECK(w.roomsDock->width()==before);
                return;
            }
            qFatal("Missing level");
        };
        open(a);
        for(int extent:{383,253}) {
            w.resizeDocks({w.roomsDock},{extent},Qt::Horizontal);
            QTest::qWait(60);
            CHECK(w.roomsDock->width()==extent);
            open(b);open(room);open(a);
        }
        w.roomsDock->hide();
        auto *board=w.tileWorkspace->inputTarget();
        auto *button=w.findChild<QToolButton*>("TileLibraryButton");
        CHECK(button && button->isVisible() && !button->isChecked());
        auto sample=[&](QString name) {
            const auto path=qEnvironmentVariable("STUDIO_TEST_SCREENSHOTS");
            if(!path.isEmpty())CHECK(w.grab().save(QDir(path).filePath(name+".png")));
        };
        const auto before=w.scene.tiles->json();
        button->click();
        QTest::qWait(100);
        CHECK(button->isChecked());
        auto *panel=tool(w,"Asset Library");
        auto *assets=panel->findChild<QListWidget*>("TileAssets");
        auto *search=panel->findChild<QLineEdit*>("TileSearch");
        CHECK(assets && search && assets->dragEnabled());
        QSet<QString> builtins, names;
        QList<QListWidgetItem *> builtInItems;
        for(int i=0;i<assets->count();++i) {
            auto *item=assets->item(i);
            if(item->data(Qt::UserRole+1)=="Project")continue;
            const auto pixels=item->data(Qt::UserRole).toString();
            CHECK(tile_library::valid(pixels) && pixels!=QString(64,'0') && !builtins.contains(pixels));
            CHECK(!item->text().isEmpty() && !names.contains(item->text()));
            names.insert(item->text());
            builtins.insert(pixels);
            builtInItems.append(item);
        }
        CHECK(builtins.size()==450);
        const auto output=qEnvironmentVariable("STUDIO_TEST_SCREENSHOTS");
        if(!output.isEmpty()) {
            constexpr int columns=15, width=96;
            QPixmap sheet(columns*width,((builtInItems.size()+columns-1)/columns)*76);
            sheet.fill(QColor("#16272f"));
            QPainter painter(&sheet);
            painter.setPen(Qt::white);
            for(int i=0;i<builtInItems.size();++i) {
                auto *item=builtInItems.at(i);
                int x=(i%columns)*width,y=(i/columns)*76;
                painter.drawPixmap(x+(width-48)/2,y+4,item->icon().pixmap(48,48));
                painter.drawText(QRect(x,y+53,width,22),Qt::AlignCenter,item->text());
            }
            painter.end();
            CHECK(sheet.save(QDir(output).filePath("all-tiles.png")));
        }
        auto *entry=assets->findItems("Grass",Qt::MatchExactly).first();
        auto click=[&] {
            assets->scrollToItem(entry);
            QTest::mouseClick(assets->viewport(),Qt::LeftButton,{},assets->visualItemRect(entry).center());
        };
        auto active=[&]{return w.tileWorkspace->brushState()["active"].toBool();};
        auto point=[&]{
            const auto camera=w.tileWorkspace->mapView({})["camera"].toObject();
            const auto at=camera["origin"].toArray();
            return QPoint(at[0].toInt(),at[1].toInt())+QPoint(1,1)*camera["cell"].toInt()/2;
        };
        CHECK(!active());
        search->setText("space rocket");
        QTest::keyClick(search,Qt::Key_Return);
        QTest::keyClick(assets,Qt::Key_Return);
        CHECK(active() && assets->currentItem()->text()=="Rocket");
        CHECK(w.tileWorkspace->brushState()["pixels"].toString()==assets->currentItem()->data(Qt::UserRole).toString());
        QTest::keyClick(assets,Qt::Key_Escape);
        CHECK(!active() && w.scene.tiles->json()==before);
        search->clear();
        QTest::qWait(50);
        QTest::mouseClick(board,Qt::LeftButton,{},point());
        CHECK(w.tileWorkspace->brushState()["mark"]==".");
        QTest::keyClick(board,Qt::Key_Escape);
        CHECK(!active());
        CHECK(w.scene.tiles->json()==before);
        click();
        CHECK(active() && w.tileWorkspace->brushState()["pending"].toBool());
        click();
        CHECK(!active());
        search->setText("ground grass");
        QTest::keyClick(search,Qt::Key_Return);
        QTest::keyClick(assets,Qt::Key_Return);
        CHECK(active());
        button->click();
        CHECK(!button->isChecked());
        button->click();
        QTest::qWait(75);
        CHECK(button->isChecked() && search->text()=="ground grass" && active());
        search->clear();
        QTest::qWait(50);
        auto pos=point();
        QTest::mousePress(board,Qt::LeftButton,{},pos);
        QTest::keyClick(board,Qt::Key_Escape);
        QTest::mouseRelease(board,Qt::LeftButton,{},pos);
        CHECK(w.scene.tiles->json()==before && active());
        QTest::mouseClick(board,Qt::LeftButton,{},pos);
        CHECK(w.scene.tiles->cell(0,0,0)=='1' && w.scene.tiles->art[6]==entry->data(Qt::UserRole).toString());
        QTest::keyClick(board,Qt::Key_Escape);
        CHECK(!active());
        QTimer::singleShot(40,&w,[&]{
            auto *pie=w.findChild<QWidget*>("CanvasPie");
            CHECK(pie && pie->isVisible());
            QTest::keyClick(pie,Qt::Key_Escape);
        });
        QTest::mouseClick(board,Qt::RightButton,{},pos);
        CHECK(!active());
        QTest::mouseClick(board,Qt::LeftButton,{},pos);
        CHECK(w.tileWorkspace->brushState()["slot"]==1 && w.tileWorkspace->brushState()["layer"]=="Background");
        QTest::keyClick(board,Qt::Key_Escape);
        QTest::keyClick(board,Qt::Key_5);
        CHECK(w.tileWorkspace->brushState()["slot"]==5);
        QTest::keyClick(board,Qt::Key_Escape);
        CHECK(w.scene.tiles->cell(0,0,0)=='1');
        w.history.undo();
        CHECK(w.scene.tiles->json()==before);
        auto *slot3=panel->findChild<QToolButton*>("MapTile3");
        auto assign=[&](QString pixels) {
            tile_library::Drag drag(w.tileWorkspace,pixels);
#if QT_VERSION >= QT_VERSION_CHECK(6, 12, 0)
            QPointF at=slot3->rect().center();
#else
            QPoint at=slot3->rect().center();
#endif
            QDragEnterEvent enter(at,Qt::CopyAction,&drag,Qt::LeftButton,{});
            QApplication::sendEvent(slot3,&enter);
            CHECK(enter.isAccepted());
            QDropEvent finish(at,Qt::CopyAction,&drag,Qt::LeftButton,{});
            QApplication::sendEvent(slot3,&finish);
            CHECK(finish.isAccepted());
        };
        const auto rocket=assets->findItems("Rocket",Qt::MatchExactly).first()->data(Qt::UserRole).toString();
        auto *third=slot3;
        slot3=panel->findChild<QToolButton*>("MapTile255");
        CHECK(slot3);
        assign(rocket);
        CHECK(slot3->isChecked() && w.scene.tiles->art[260]==rocket);
        QTest::mouseClick(board,Qt::LeftButton,{},point());
        CHECK(w.scene.tiles->tileAt(0,0,0)==255);
        auto extended=w.scene.tiles->json();
        TileGame readback;
        CHECK(TileGame::read(extended,readback) && readback.json()==extended);
        auto invalid=extended;
        auto rows=invalid["layer0"].toArray();
        auto row=rows[0].toArray();
        row[0]=256;
        rows[0]=row;
        invalid["layer0"]=rows;
        CHECK(!TileGame::read(invalid,readback));
        slot3->setFocus();
        QTest::keyClick(slot3,Qt::Key_F10,Qt::ShiftModifier);
        choosePopup("Edit Tile 255 in Game and sprites…");
        auto *lastFrame=tool(w,"Game and sprites");
        CHECK(lastFrame->findChild<QComboBox*>("TileFrames")->currentIndex()==264);
        lastFrame->reject();
        QTest::qWait(70);
        CHECK(w.scene.tiles->json()==extended);
        QTest::keyClick(board,Qt::Key_Escape);
        QTest::mouseClick(board,Qt::LeftButton,{},point());
        CHECK(w.tileWorkspace->brushState()["slot"]==255 && w.scene.tiles->json()==extended);
        w.history.undo();
        w.history.undo();
        CHECK(w.scene.tiles->json()==before);
        w.tileWorkspace->deselect();
        slot3=third;
        assign(rocket);
        CHECK(slot3->isChecked() && w.scene.tiles->art[8]==rocket && w.scene.tiles->cell(0,0,0)=='.');
        const auto saved=w.scene.tiles->json();
        assign(entry->data(Qt::UserRole).toString());
        auto *confirm=panel->findChild<QPushButton*>("UseTileSlot");
        CHECK(confirm->isVisible() && w.scene.tiles->json()==saved);
        QTest::keyClick(confirm,Qt::Key_Escape);
        CHECK(!confirm->isVisible() && w.scene.tiles->json()==saved);
        assign(entry->data(Qt::UserRole).toString());
        confirm->click();
        CHECK(w.scene.tiles->art[8]==entry->data(Qt::UserRole).toString());
        w.history.undo();
        CHECK(w.scene.tiles->json()==saved);
        w.history.undo();
        CHECK(w.scene.tiles->json()==before);
        w.tileWorkspace->deselect();
        auto drop=[&](QString pixels,int index,bool valid,bool commit) {
            tile_library::Drag drag(w.tileWorkspace,pixels,index);
#if QT_VERSION >= QT_VERSION_CHECK(6, 12, 0)
            QPointF at=point();
#else
            QPoint at=point();
#endif
            QDragEnterEvent enter(at,Qt::CopyAction,&drag,Qt::LeftButton,{});
            QApplication::sendEvent(board,&enter);
            CHECK(enter.isAccepted()==valid);
            if(!valid)return;
            QDragMoveEvent move(at,Qt::CopyAction,&drag,Qt::LeftButton,{});
            QApplication::sendEvent(board,&move);
            CHECK(move.isAccepted());
            if(!commit) {
                QDragLeaveEvent leave;
                QApplication::sendEvent(board,&leave);
                return;
            }
            QDropEvent finish(at,Qt::CopyAction,&drag,Qt::LeftButton,{});
            QApplication::sendEvent(board,&finish);
            CHECK(finish.isAccepted() && active());
        };
        auto grass=entry->data(Qt::UserRole).toString();
        drop(grass,1,false,false);
        drop(grass,0,true,false);
        CHECK(!active() && w.scene.tiles->json()==before);
        drop(grass,0,true,true);
        CHECK(w.scene.tiles->cell(0,0,0)=='1' && w.scene.tiles->art[6]==grass);
        w.history.undo();
        CHECK(w.scene.tiles->json()==before);
        w.history.redo();
        QTest::mouseClick(board,Qt::RightButton,{},point());
        CHECK(w.scene.tiles->cell(0,0,0)=='.');
        drop(grass,1,true,true);
        CHECK(w.scene.tiles->cell(0,0,0)=='1');
        w.tileWorkspace->deselect();
        auto *slot=panel->findChild<QToolButton*>("MapTile1");
        slot->click();
        CHECK(active());
        auto *other=panel->findChild<QToolButton*>("MapTile3");
        QContextMenuEvent ctx(QContextMenuEvent::Mouse,other->rect().center(),other->mapToGlobal(other->rect().center()));
        QApplication::sendEvent(other,&ctx);
        choosePopup("Edit Tile 3 in Game and sprites…");
        auto *settings=tool(w,"Game and sprites");
        CHECK(settings->findChild<QComboBox*>("TileFrames")->currentIndex()==12);
        CHECK(!button->isChecked());
        settings->reject();
        QTest::qWait(80);
        CHECK(button->isChecked() && active());
        other->setFocus();
        QTest::keyClick(other,Qt::Key_F10,Qt::ShiftModifier);
        choosePopup("Edit Tile 3 in Game and sprites…");
        settings=tool(w,"Game and sprites");
        CHECK(settings->findChild<QComboBox*>("TileFrames")->currentIndex()==12);
        const auto oldArt=w.scene.tiles->art;
        QTest::mouseClick(settings->findChild<QWidget*>("SpritePixels"),Qt::LeftButton,{},QPoint(10,10));
        settings->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok)->click();
        QTest::qWait(70);
        CHECK(w.scene.tiles->art[8][0]=='2' && w.scene.tiles->art[6]==grass);
        w.history.undo();
        CHECK(w.scene.tiles->art==oldArt);
        w.resize(665,690);
        QTest::qWait(90);
        CHECK(button->isVisible() && board->isVisible() && other->isVisible());
        sample("tile-library-narrow");
        for(int i=0;i<8;++i)w.scene.tiles->art[6+i]=QString(63,'2')+QString::number(i);
        w.tileWorkspace->refresh();
        click();
        CHECK(w.tileWorkspace->brushState()["slot"]==9 && w.tileWorkspace->brushState()["pending"].toBool());
        w.tileWorkspace->deselect();
        w.scene.tiles->ensureTile(TileGame::maxTiles);
        for(int i=8;i<TileGame::maxTiles;++i)w.scene.tiles->art[6+i]=QString(64,'2');
        w.tileWorkspace->refresh();
        const auto full=w.scene.tiles->json();
        click();
        auto *replace=panel->findChild<QComboBox*>("ReplaceTile");
        CHECK(!active() && replace && replace->isVisible());
        replace->setCurrentIndex(2);
        panel->findChild<QPushButton*>("UseTileSlot")->click();
        CHECK(active() && w.scene.tiles->json()==full);
        w.scene.tiles->art[8]=QString(64,'5');
        w.tileWorkspace->refresh();
        CHECK(!active());
        click();
        replace->setCurrentIndex(2);
        panel->findChild<QPushButton*>("UseTileSlot")->click();
        drop(grass,0,true,true);
        CHECK(w.scene.tiles->art[8]==grass && w.scene.tiles->cell(0,0,0)=='3');
        w.history.undo();
        CHECK(w.scene.tiles->art[8]==QString(64,'5') && w.scene.tiles->cell(0,0,0)=='1');
        w.resize(1250,850);
        w.setDocument(starterWorld(Starter::Tiles).rooms.first(),{},{});
        QTest::qWait(80);
        w.showTileLibrary();
        QTest::qWait(100);
        panel=tool(w,"Asset Library");
        assets=panel->findChild<QListWidget*>("TileAssets");
        entry=assets->findItems("Grass",Qt::MatchExactly).first();
        board=w.tileWorkspace->inputTarget();
        const auto gameBefore=w.scene.tiles->json();
        const int unit=w.tileWorkspace->mapView({})["camera"].toObject()["cell"].toInt();
        QTest::mouseClick(board,Qt::LeftButton,{},point());
        CHECK(w.tileWorkspace->brushState()["mark"]=="#");
        QTest::keyClick(board,Qt::Key_Escape);
        QTest::mouseClick(board,Qt::LeftButton,{},point()+w.scene.tiles->start()*unit);
        CHECK(w.tileWorkspace->brushState()["mark"]=="P");
        QTest::keyClick(board,Qt::Key_Escape);
        CHECK(w.scene.tiles->json()==gameBefore);
        click();
        QTest::qWait(60);
        sample("tile-library");
        QTest::keyClick(board,Qt::Key_Escape);
        QTimer::singleShot(60,&w,[&]{
            auto *pie=w.findChild<QWidget*>("CanvasPie");
            CHECK(pie && pie->isVisible());
            sample("tile-brush-pie");
            QTest::keyClick(pie,Qt::Key_Escape);
        });
        QTest::mouseClick(board,Qt::RightButton,{},board->rect().center());
    }

    static void projectExplorer(const QDir &root)
    {
        loadEditorAppearance();
        Editor w;
        w.resize(1310, 850);
        w.show();
        QTest::qWait(60);
        auto *explorer = w.explorer;
        auto *tree = explorer->findChild<QTreeWidget *>("ProjectTree");
        auto *tabs = explorer->tabs;
        CHECK(tree && explorer->strip->isVisible() && tabs->count() == 1 && tabs->tabText(0) == "Untitled");
        CHECK(w.scene.objects.isEmpty() && w.scene.rules.isEmpty() && !w.isWindowModified() && w.project.isEmpty());
        CHECK(w.toolsForRibbon.browser->isEnabled());
        w.toolsForRibbon.browser->trigger();
        QTest::qWait(100);
        auto *create = explorer->findChild<QPushButton *>("CreateFromLevel");
        auto *add = explorer->findChild<QPushButton *>("ExplorerAdd");
        auto *remove = explorer->findChild<QPushButton *>("ExplorerRemove");
        auto *plus = explorer->strip->findChild<QToolButton *>("NewLevel");
        CHECK(create && create->isVisible() && plus && add && add->isEnabled() && remove && !remove->isEnabled());
        CHECK(tree->currentItem() && tree->currentItem()->text(0) == "Untitled");
        const auto output = qEnvironmentVariable("STUDIO_TOOL_CAPTURE");
        if (!output.isEmpty())
            CHECK(w.grab().save(QDir(output).filePath("project-start.png")));
        QTimer::singleShot(45, &w, []
                           {
            auto *d=qobject_cast<QFileDialog*>(QApplication::activeModalWidget());
            CHECK(d);d->reject(); });
        plus->click();
        CHECK(w.project.isEmpty() && !w.isWindowModified() && tabs->count() == 1);
        CHECK(add->menu()->actions().first()->text() == "Add Asset");
        add->menu()->actions().first()->trigger();
        CHECK(w.libraryPanel->toggleAction()->isChecked());
        w.assetBrowser->findAsset("crate");
        QTest::qWait(100);
        auto *card = w.assets->currentItem();
        CHECK(card && card->toolTip().contains("triangles") && !card->toolTip().contains("<qt>"));
        w.assets->scrollToItem(card);
        auto pos = w.assets->visualItemRect(card).center();
        auto *viewport = w.assets->viewport();
        CHECK(viewport->rect().contains(pos));
        QHelpEvent help(QEvent::ToolTip, pos, viewport->mapToGlobal(pos));
        QApplication::sendEvent(viewport, &help);
        const auto tip = QToolTip::text();
        CHECK(tip.contains("triangles") && !tip.contains("&lt;qt") && !tip.contains("&lt;br"));
        QToolTip::hideText();
        // Highlight every compatible view before entering either of them.
        const bool mapVisible = w.mapDock->isVisible();
        w.mapDock->show();
        w.previewDock->show();
        QTest::qWait(100);
        auto *map = w.layoutView;
        const auto plain = map->grab().toImage(), plain3D = w.preview->grab().toImage();
        w.assets->previewDrag("crate");
        CHECK(showsGuide(map, canvas_feedback::target));
        CHECK(showsGuide(w.preview, canvas_feedback::target));
        CHECK(w.scene.objects.isEmpty() && !w.isWindowModified());
        auto drop = [&](SelectionView *destination, QString key, bool cancel)
        {
            QMimeData data;
            data.setData(sceneAssetMime, key.toUtf8());
            data.setImageData(card->icon().pixmap(64, 64).toImage());
#if QT_VERSION >= QT_VERSION_CHECK(6, 12, 0)
            QPointF point = destination->rect().center();
#else
            QPoint point = destination->rect().center();
#endif
            if (cancel || destination == w.preview)
                point.setY(destination->height() * 3 / 4);
            QDragEnterEvent enter(point, Qt::CopyAction, &data, Qt::LeftButton, {});
            QApplication::sendEvent(destination, &enter);
            CHECK(enter.isAccepted());
            QDragMoveEvent move(point, Qt::CopyAction, &data, Qt::LeftButton, {});
            QApplication::sendEvent(destination, &move);
            CHECK(move.isAccepted() == (key == "crate"));
            if (key == "missing")
                CHECK(showsGuide(destination, canvas_feedback::blocked));
            if (cancel)
            {
                if (!output.isEmpty())
                    CHECK(w.grab().save(QDir(output).filePath("drag-targets.png")));
                QDragLeaveEvent leave;
                QApplication::sendEvent(destination, &leave);
            }
            else
            {
                QDropEvent finish(point, Qt::CopyAction, &data, Qt::LeftButton, {});
                QApplication::sendEvent(destination, &finish);
                CHECK(finish.isAccepted() == (key == "crate"));
            }
            w.assets->previewDrag({});
            CHECK(!destination->dropPoint);
        };
        drop(map, "crate", true);
        CHECK(map->grab().toImage() == plain && w.preview->grab().toImage() == plain3D);
        w.assets->previewDrag("missing");
        CHECK(map->grab().toImage() == plain && w.preview->grab().toImage() == plain3D);
        drop(map, "missing", false);
        CHECK(w.scene.objects.isEmpty() && !w.isWindowModified());
        w.assets->previewDrag("crate");
        drop(w.preview, "missing", false);
        CHECK(w.scene.objects.isEmpty() && !w.isWindowModified());
        w.assets->previewDrag("crate");
        drop(w.preview, "crate", false);
        CHECK(w.scene.objects.size() == 1 && w.scene.objects.first().asset == "crate");
        w.history.undo();
        CHECK(w.scene.objects.isEmpty() && !w.isWindowModified());
        w.assets->previewDrag("crate");
        drop(map, "crate", false);
        CHECK(w.scene.objects.size() == 1 && w.scene.objects.first().asset == "crate");
        CHECK(showsGuide(map, canvas_feedback::selected));
        w.preview->frameSelection();
        CHECK(showsGuide(w.preview, canvas_feedback::selected));
        const auto anchor = w.scene.objects.first().position;
        const auto beforeMove = w.history.index();
        for (SelectionView *view : {static_cast<SelectionView *>(map), static_cast<SelectionView *>(w.preview)})
        {
            view->setFocus();
            auto move = [&](int offset)
            {
                auto point = anchor + QPointF(offset, 0);
                if (view == map)
                    map->move(point);
                else
                    w.preview->moveObject(0, point, w.scene.objects.first().height);
            };
            view->editingGesture(true);
            move(8);
            CHECK(w.scene.objects.first().position != anchor);
            QTest::keyClick(view, Qt::Key_Escape);
            view->editingGesture(false);
            CHECK(w.scene.objects.first().position == anchor && w.history.index() == beforeMove);
            view->editingGesture(true);
            move(8);
            move(12);
            view->editingGesture(false);
            CHECK(w.history.index() == beforeMove + 1);
            w.history.undo();
            CHECK(w.scene.objects.first().position == anchor);
        }
        if (!mapVisible)
            w.mapDock->hide();
        w.libraryPanel->toggleAction()->setChecked(false);
        QTest::qWait(250);
        auto props = [&]
        {
            int count = 0;
            for (QTreeWidgetItemIterator it(tree); *it; ++it)
                if ((*it)->data(0, Qt::UserRole).toJsonObject()["kind"] == "prop")
                    ++count;
            return count;
        };
        CHECK(props() == 1 && tabs->tabText(0).contains("●"));
        w.history.undo();
        QTest::qWait(250);
        CHECK(props() == 0);
        w.history.redo();
        QTest::qWait(250);
        CHECK(props() == 1);
        const auto placed = w.scene.objects.first().id;
        auto propRow = [&](QUuid id) -> QTreeWidgetItem *
        {
            for (QTreeWidgetItemIterator it(tree); *it; ++it)
                if (QUuid((*it)->data(0, Qt::UserRole).toJsonObject()["objectId"].toString()) == id)
                    return *it;
            qFatal("Missing object");
        };
        auto invoke = [&](QTreeWidgetItem *row, QString command, bool keyboard = false, bool accept = false)
        {
            for (auto *p = row->parent(); p; p = p->parent())
                p->setExpanded(true);
            tree->scrollToItem(row);
            tree->setFocus();
            QTimer::singleShot(40, &w, [&, command, accept]
                               {
                auto *menu=qobject_cast<QMenu*>(QApplication::activePopupWidget());
                CHECK(menu);
                QAction *choice=nullptr;
                for(auto *a:menu->actions()) {
                    CHECK(a->text()!="Refresh project" && a->text()!="Undo organization");
                    if(a->text()==command)choice=a;
                }
                CHECK(choice && choice->isEnabled());
                menu->setActiveAction(choice);
                if(command=="Remove object…")QTimer::singleShot(50,&w,[accept]{
                    auto *dialog=qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
                    CHECK(dialog && dialog->defaultButton()==dialog->button(QMessageBox::Cancel));
                    dialog->button(accept?QMessageBox::Yes:QMessageBox::Cancel)->click();
                });
                QTest::keyClick(menu,Qt::Key_Return); });
            if (keyboard)
            {
                tree->setCurrentItem(row);
                QTest::keyClick(tree, Qt::Key_Menu);
            }
            else
            {
                auto p = tree->visualItemRect(row).center();
                CHECK(tree->itemAt(p) == row);
                QContextMenuEvent ctx(QContextMenuEvent::Mouse, p, tree->viewport()->mapToGlobal(p));
                QApplication::sendEvent(tree->viewport(), &ctx);
            }
            QTest::qWait(80);
        };
        auto *category = propRow(placed)->parent();
        category->setExpanded(true);
        invoke(category, "Collapse");
        CHECK(!category->isExpanded());
        invoke(category, "Expand", true);
        CHECK(category->isExpanded());
        invoke(propRow(placed), "Duplicate object");
        QTest::qWait(220);
        CHECK(props() == 2 && w.scene.objects.size() == 2);
        auto copy = w.scene.objects.last().id;
        w.select(1);
        tree->setCurrentItem(propRow(copy));
        w.propertiesPanel->findChild<QLineEdit *>("PropertySearch")->setText("no match");
        invoke(propRow(placed), "Open Object Properties");
        CHECK(w.selected == 0 && w.propertiesPanel->isVisible());
        CHECK(w.propertiesPanel->findChild<QLineEdit *>("PropertySearch")->text().isEmpty());
        auto *name = w.propertiesPanel->findChild<QLineEdit *>("InstanceName");
        name->setFocus();
        QTest::keyClicks(name, "Cargo");
        QTest::keyClick(name, Qt::Key_Return);
        QTest::qWait(230);
        CHECK(w.scene.objects[0].instanceName == "Cargo" && w.scene.objects[1].instanceName.isEmpty());
        w.history.undo();
        QTest::qWait(230);
        invoke(propRow(copy), "Open Node Editor", true);
        CHECK(w.selected == 1 && w.nodeEditor->page() == NodeEditor::Page::Object);
        w.nodePanel->toggleAction()->setChecked(false);
        w.inspectorPanel->toggleAction()->setChecked(false);
        invoke(propRow(placed), "Remove object…");
        CHECK(w.scene.objects.size() == 2 && w.selected == 1);
        invoke(propRow(copy), "Remove object…", true, true);
        QTest::qWait(230);
        CHECK(props() == 1 && w.scene.objects.first().id == placed);
        w.history.undo();
        QTest::qWait(230);
        CHECK(props() == 2);
        w.history.redo();
        QTest::qWait(230);
        CHECK(props() == 1);
        choose(root.filePath("FirstProject"));
        create->click();
        QTest::qWait(85);
        CHECK(!w.project.isEmpty() && !create->isVisible() && w.scene.objectIndex(placed) == 0 && !w.isWindowModified());
        plus->click();
        {
            auto *d = tool(w, "New level");
            auto *type = d->findChild<QComboBox *>("LevelType");
            auto *name = d->findChild<QLineEdit *>("LevelName");
            CHECK(type && type->count() == 4 && type->findData("rhythm") == 3 && type->currentData() == "room" && name);
            auto *ok = d->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Ok);
            name->setText(QFileInfo(w.file).completeBaseName());
            CHECK(!ok->isEnabled());
            name->setText("Next");
            ok->click();
        }
        QTest::qWait(100);
        CHECK(tabs->count() == 2 && w.scene.objects.isEmpty() && w.file.endsWith("Next.picoscene"));
        invoke(propRow(placed), "Open Object Properties");
        CHECK(tabs->currentIndex() == 0 && w.selected == 0 && w.propertiesPanel->isVisible());
        w.inspectorPanel->toggleAction()->setChecked(false);
        CHECK(w.scene.objectIndex(placed) == 0);
        explorer->toggle->click();
        w.newProject(false, Starter::Exploration, root.filePath("BeaconRun"));
        QTest::qWait(90);
        const auto first = relativeProjectScene(w.project, w.file);
        auto others = projectScenes(w.project);
        others.removeAll(first);
        CHECK(!others.isEmpty());
        const auto second = others.first();
        const auto original = w.scene.objects.first().id;
        CHECK(explorer->strip->isVisible() && tabs->count() == 1 && tabs->isVisible());
        explorer->toggle->click();
        QTest::qWait(100);
        CHECK(w.roomsDock->isVisible() && w.toolsForRibbon.browser->isChecked());
        CHECK(w.roomsDock->width() < w.width() * 2 / 5);
        auto level = [&](QString room) -> QTreeWidgetItem *
        {
            for (QTreeWidgetItemIterator it(tree); *it; ++it)
            {
                auto data = (*it)->data(0, Qt::UserRole).toJsonObject();
                if (data["kind"] == "level" && data["room"] == room)
                    return *it;
            }
            qFatal("Missing level %s", qPrintable(room));
        };
        auto organize = [&](QJsonObject request, bool invalid = false)
        {
            request["confirm"] = true;
            QJsonObject result;
            auto issue = explorer->organize(request, result);
            if (!invalid && !issue.isEmpty())
                qFatal("%s", qPrintable(issue));
            CHECK(issue.isEmpty() != invalid);
        };
        auto rename = [&](bool keyboard, bool apply)
        {
            QTimer::singleShot(40, &w, [apply]
                               {
                auto *menu=qobject_cast<QMenu*>(QApplication::activePopupWidget());
                CHECK(menu);
                for(auto *action:menu->actions())CHECK(action->text()!="Move to group…");
                for(auto *action:menu->actions())if(action->text()=="Rename…"){
                    menu->setActiveAction(action);
                    QTest::keyClick(menu,Qt::Key_Return);return;
                }
                qFatal("Missing rename"); });
            if (keyboard)
                QTest::keyClick(tree, Qt::Key_F10, Qt::ShiftModifier);
            else
            {
                auto pos = tree->visualItemRect(level(second)).center();
                QContextMenuEvent ctx(QContextMenuEvent::Mouse, pos, tree->viewport()->mapToGlobal(pos));
                QApplication::sendEvent(tree->viewport(), &ctx);
            }
            submitDraft("Lookout", apply);
        };
        CHECK(tree->currentItem() == level(first));
        rename(false, false);
        CHECK(level(second)->text(0) != "Lookout");
        rename(true, true);
        CHECK(level(second)->text(0) == "Lookout" && relativeProjectScene(w.project, w.file) == first);
        organize({{"operation", "addGroup"}, {"name", "Chapter 1"}});
        organize({{"operation", "addGroup"}, {"name", "Harbor"}, {"parent", "Chapter 1"}});
        organize({{"operation", "move"}, {"group", "Chapter 1"}, {"parent", "Chapter 1/Harbor"}}, true);
        organize({{"operation", "move"}, {"room", first}, {"parent", "Chapter 1/Harbor"}});
        organize({{"operation", "move"}, {"room", second}, {"parent", "Chapter 1"}});
        CHECK(level(first)->parent()->text(0) == "Harbor");
        organize({{"operation", "removeGroup"}, {"group", "Chapter 1"}});
        CHECK(level(first)->parent()->parent()->text(0) == "Levels");
        organize({{"operation", "undo"}});
        CHECK(level(first)->parent()->parent()->text(0) == "Chapter 1");
        w.select(0);
        w.preview->zoomBy(1.3);
        auto frame = w.preview->framing();
        tree->setCurrentItem(level(second));
        tree->setFocus();
#ifdef Q_OS_MACOS
        // macOS item views use Return for editing. Exercise the documented double-click.
        tree->scrollToItem(level(second));
        const auto destination = tree->visualItemRect(level(second)).center();
        QTest::mouseClick(tree->viewport(), Qt::LeftButton, {}, destination);
        QTest::mouseDClick(tree->viewport(), Qt::LeftButton, {}, destination);
#else
        QTest::keyClick(tree, Qt::Key_Return);
#endif
        QTest::qWait(70);
        CHECK(relativeProjectScene(w.project, w.file) == second && tabs->count() == 2);
        CHECK(w.scene.objectIndex(original) < 0);
        w.beforeEdit("Test level");
        w.scene.spawn += QPointF(.25, 0);
        CHECK(tabs->tabText(1).contains("●"));
        QTimer::singleShot(45, &w, []
                           {
            auto *box=qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
            CHECK(box);box->button(QMessageBox::Cancel)->click(); });
        QTest::mouseClick(tabs, Qt::LeftButton, {}, tabs->tabRect(0).center());
        CHECK(tabs->currentIndex() == 1 && relativeProjectScene(w.project, w.file) == second && w.isWindowModified());
        w.history.undo();
        CHECK(!w.isWindowModified());
        QTest::mouseClick(tabs, Qt::LeftButton, {}, tabs->tabRect(0).center());
        QTest::qWait(100);
        CHECK(w.selected == 0 && w.scene.objects[w.selected].id == original);
        auto p = tabs->tabRect(1).center();
        QTimer::singleShot(45, &w, []
                           {
            auto *menu=qobject_cast<QMenu*>(QApplication::activePopupWidget());
            CHECK(menu && menu->actions().first()->text()=="Open level");
            menu->close(); });
        QTest::mouseClick(tabs, Qt::RightButton, {}, p);
        QContextMenuEvent ctx(QContextMenuEvent::Mouse, p, tabs->mapToGlobal(p));
        QApplication::sendEvent(tabs, &ctx);
        CHECK(relativeProjectScene(w.project, w.file) == first && tabs->currentIndex() == 0);
        CHECK(w.preview->view().eye == frame.pose.eye && w.preview->framing().distance == frame.distance);
        auto *search = explorer->findChild<QLineEdit *>("ProjectSearch");
        search->setText("Lookout");
        CHECK(level(first)->isHidden() && !level(second)->isHidden());
        search->clear();
        CHECK(w.roomsDock->width() < w.width() * 2 / 5);
        w.select(-2);
        QTest::qWait(100);
        if (!output.isEmpty())
        {
            CHECK(w.grab().save(QDir(output).filePath("project-explorer.png")));
            CHECK(w.roomsDock->grab().save(QDir(output).filePath("project-browser.png")));
        }
        w.resize(665, 700);
        QTest::qWait(80);
        CHECK(explorer->strip->isVisible() && tabs->isVisible() && explorer->toggle->isVisible());
        if (!output.isEmpty())
            CHECK(w.grab().save(QDir(output).filePath("project-narrow.png")));
        w.toolsForRibbon.browser->trigger();
        CHECK(w.roomsDock->isHidden() && !explorer->toggle->isChecked());
        // The set belongs to this trigger. A draft can be scrubbed and cancelled
        // without changing either level or the shared timeline.
        auto beforeCut = serialize(w.scene, w.library);
        for (bool apply : {false, true})
        {
            w.cutscenePanel->open();
            QTest::qWait(90);
            auto *dock = w.cutscenePanel;
            auto *location = dock->findChild<QComboBox *>("CutsceneSet");
            auto *insert = dock->findChild<QPushButton *>("InsertKeyframe");
            auto *playhead = dock->findChild<QSlider *>("SequenceTime");
            CHECK(location && location->isVisible() && insert && insert->isVisible() && playhead);
            CHECK(location->currentIndex() == 0 && location->findData(second) > 0);
            QTest::keyClick(location, Qt::Key_Down);
            QTest::qWait(60);
            CHECK(location->currentData() == second);
            playhead->setValue(750);
            insert->click();
            auto draft = [&]
            { return w.nodeEditor->cuts->state()["sequence"].toObject(); };
            CHECK(draft()["setRoom"] == second && w.nodeEditor->cuts->state()["issue"].toString().isEmpty());
            const auto poses = draft()["sources"].toObject().begin().value().toObject()["frames"].toArray();
            CHECK(poses.size() == 3 && poses.last().toArray()[0] == 750);
            auto once = draft();
            insert->click();
            CHECK(draft() == once);
            if (!output.isEmpty())
                CHECK(dock->grab().save(QDir(output).filePath("cutscene-set.png")));
            dock->findChild<QDialogButtonBox *>()->button(apply ? QDialogButtonBox::Apply : QDialogButtonBox::Cancel)->click();
            QTest::qWait(70);
            CHECK(!dock->isVisible() && !w.nodeEditor->cuts->pending());
            if (!apply)
                CHECK(serialize(w.scene, w.library) == beforeCut);
        }
        logic::Graph graph;
        for (auto *child : w.nodeEditor->findChildren<QWidget *>())
            if (auto *canvas = dynamic_cast<studio_nodes::Canvas *>(child); canvas && !canvas->eventTools)
                graph = canvas->graph;
        CHECK(!graph.isEmpty());
        CHECK(graph.last().op == "cutscene" && cutscene::read(graph.last().value)["setRoom"] == second);
        const int sourceIndex = graph.size() - 1;
        logic::Node trigger{logic::Trigger, "enter", "0,0,1,1"};
        graph.append(trigger);
        auto action = graph[sourceIndex];
        action.id = QUuid::createUuid();
        action.input = graph.size() - 1;
        action.value = studio_nodes::defaultValue("cutscene");
        graph.append(action);
        CHECK(logic::shareValue(graph, graph.size() - 1, sourceIndex).isEmpty());
        auto seq = cutscene::read(graph.last().value);
        CHECK(!seq.contains("setRoom"));
        seq["name"] = "Shared";
        CHECK(cutscene::update(w.scene, graph, graph.size() - 1, seq).isEmpty());
        CHECK(cutscene::read(graph[sourceIndex].value)["name"] == "Shared" && cutscene::read(graph[sourceIndex].value)["setRoom"] == second);
        QJsonArray rows;
        CHECK(logic::compile(graph, GameKind::Room, rows).isEmpty());
        CHECK(logic::encode(logic::sceneGraph(logic::encode(graph), rows, GameKind::Room)) == logic::encode(graph));
        CHECK(logic::fromRules(rows).last().value == graph.last().value);
        w.setDocument(starterScene(), {}, {});
        w.newProject(false, Starter::Tiles, root.filePath("Tiles"));
        CHECK(tabs->count() == 1 && w.tileWorkspace);
        explorer->toggle->click();
        QTest::qWait(80);
        CHECK(w.roomsDock->isVisible() && tree->topLevelItemCount() > 0);
        w.setDocument(starterScene(), {}, {});
        CHECK(explorer->strip->isVisible() && tabs->count() == 1 && create->isVisible() && props() == 5);
    }

    static void nodeCode()
    {
        using namespace logic;
        Scene scene;
        Library library;
        scene.rules = {QJsonArray{"start", "always", "", "add", "coins=1"},
                       QJsonArray{"pickup", "always", "", "add", "coins=2"}};
        std::unique_ptr<NodeEditor> host(NodeEditor::create(scene, library));
        host->setLiveUpdates(false);
        host->commit = [&](const QJsonArray &rows, const QJsonArray &layout, const std::optional<ArenaRules> &)
        {
            scene.rules = rows;
            scene.nodeLayout = layout;
        };
        host->resize(840, 416);
        host->show();
        host->showSceneRules();
        QTest::qWait(40);
        studio_nodes::Canvas *canvas = nullptr;
        for (auto *w : host->findChildren<QWidget *>())
            if (auto *c = dynamic_cast<studio_nodes::Canvas *>(w); c && c->isVisible())
                canvas = c;
        CHECK(canvas && canvas->graph.size() == 6);
        auto &graph = canvas->graph;
        const auto initial = encode(graph);
        auto *panel = host->findChild<QWidget *>("NodeCodePanel");
        auto *editor = host->findChild<QPlainTextEdit *>("NodeCodeSource");
        auto *scope = host->findChild<QComboBox *>("CodeScope");
        CHECK(panel && editor && scope);
        auto click = [&](const QString &text)
        {
            for (auto *b : panel->findChildren<QPushButton *>())
                if (b->text() == text && b->isVisible() && b->isEnabled())
                {
                    b->click();
                    QTest::qWait(20);
                    return;
                }
            qFatal("Missing code command %s", qPrintable(text));
        };
        auto open = [&](bool keyboard)
        {
            canvas->frameAll();
            canvas->selected = {keyboard ? 5 : 0};
            canvas->refresh();
            canvas->restore(studio_nodes::Canvas::Camera{1, graph[5].pos + QPointF(85, 30)});
            QTimer::singleShot(30, host.get(), [&]
                               {
                auto *pie=host->findChild<QWidget*>("CanvasPie");
                CHECK(pie && pie->isVisible());
                for(auto *b:pie->findChildren<QPushButton*>())if(b->text()=="Edit Code"){b->click();return;}
                qFatal("Missing Edit Code"); });
            if (keyboard)
                QTest::keyClick(canvas, Qt::Key_F10, Qt::ShiftModifier);
            else
                QTest::mouseClick(canvas, Qt::RightButton, {}, canvas->rect().center() - QPoint(0, 16));
            QTest::qWait(20);
            CHECK(panel->isVisible() && canvas->current() == 5 && scope->currentIndex() == 0);
        };
        auto *branches = panel->findChild<QListWidget *>("CodeBranches");
        auto *search = panel->findChild<QLineEdit *>("CodeSearch");
        auto *tabs = panel->findChild<QTabBar *>("CodePanes");
        CHECK(branches && search && tabs && panel->findChild<QListWidget *>("CodeChoices"));
        canvas->restore(studio_nodes::Canvas::Camera{1, graph[2].pos + QPointF(130, 103)});
        QTest::mouseClick(canvas, Qt::LeftButton, {}, canvas->rect().center());
        QTest::qWait(20);
        CHECK(panel->isVisible() && canvas->current() == 2 && !tabs->isVisible());
        host->resize(345, 470);
        QTest::qWait(20);
        CHECK(tabs->isVisible() && editor->isVisible());
        auto *applyCode = panel->findChild<QPushButton *>("ApplyCode");
        auto *cancelCode = panel->findChild<QPushButton *>("CancelCode");
        auto *from = panel->findChild<QLabel *>("CodeOrigin");
        CHECK(from && from->accessibleName().contains("#1 ") && applyCode && cancelCode);
        const auto position = applyCode->pos();
        for (int page : {0, 2, 1})
        {
            tabs->setCurrentIndex(page);
            QTest::qWait(15);
            CHECK(applyCode->isVisible() && cancelCode->isVisible() && applyCode->pos() == position);
            CHECK(cancelCode->geometry().right() < applyCode->x() && panel->rect().contains(applyCode->geometry()));
        }
        QTest::keyClick(editor, Qt::Key_Space, Qt::ControlModifier);
        CHECK(search->isVisible() && search->hasFocus());
        search->setText("player.health");
        QTest::keyClick(search, Qt::Key_Return);
        CHECK(editor->isVisible() && editor->textCursor().selectedText() == "pass");
        QTest::keyClick(editor, Qt::Key_Space, Qt::ControlModifier);
        search->setText("message(");
        QTest::keyClick(search, Qt::Key_Return);
        const QString inserted = "coins += 1\nif player.health < 25:\n    message(\"Ready!\")";
        CHECK(editor->toPlainText() == inserted);
        click("Check");
        CHECK(encode(graph) == initial);
        tabs->setCurrentIndex(0);
        branches->setCurrentRow(0, QItemSelectionModel::ClearAndSelect);
        branches->setFocus();
        QTest::keyClick(branches, Qt::Key_Return);
        CHECK(editor->toPlainText() == "start()" && host->codePending());
        CHECK(from->accessibleName().contains("Next draft"));
        QTest::keyClick(editor, Qt::Key_Left, Qt::AltModifier);
        CHECK(editor->toPlainText() == inserted && host->codePending());
        tabs->setCurrentIndex(0);
        branches->setCurrentRow(0, QItemSelectionModel::ClearAndSelect);
        branches->setFocus();
        QTest::keyClick(branches, Qt::Key_Return);
        editor->setPlainText("pickup()");
        const auto recovery = host->draftData();
        CHECK(recovery["nodeCode"].toObject()["others"].toArray().size() == 1);
        click("Cancel");
        CHECK(canvas->current() == 2 && editor->toPlainText() == inserted);
        click("Cancel");
        host->restoreDraft(recovery);
        CHECK(editor->toPlainText() == "pickup()");
        click("Cancel");
        CHECK(editor->toPlainText() == inserted);
        click("Cancel");
        CHECK(!host->codePending() && encode(graph) == initial);
        host->resize(840, 416);
        QTest::qWait(20);
        open(false);
        CHECK(!host->pending() && editor->toPlainText() == "coins += 2");
        auto *context = host->findChild<QLabel *>("NodeRulePreview");
        CHECK(context && context->text().contains(caption("pickup")) && context->text().contains("coins=2"));
        scope->setCurrentIndex(1);
        CHECK(editor->toPlainText() == "add(value)" && !host->pending());
        scope->setCurrentIndex(0);
        CHECK(editor->toPlainText() == "coins += 2");
        for (auto node : {Node{Action, "message", "Welcome here \\ next"}, Node{Action, "set", "coins=-2"},
                          Node{Action, "chime"}, Node{Action, "code"}})
        {
            auto example = graph;
            example[2] = node;
            example[2].input = 1;
            const auto code = studio_nodes::nodeSource(node);
            CHECK(!code.contains("(value)"));
            QJsonArray before, after;
            CHECK(compile(example, GameKind::Room, before).isEmpty());
            CHECK(node_code::change(example, 2, false, code, GameKind::Room).isEmpty());
            CHECK(compile(example, GameKind::Room, after).isEmpty() && before == after);
        }
        editor->setPlainText("import os");
        click("Apply Code");
        CHECK(panel->isVisible() && host->codePending() && encode(graph) == initial);
        click("Cancel");
        CHECK(!host->pending());
        open(true);
        const QString body = "if player.health < 25:\n    coins += 50\nelse:\n    coins += 10";
        editor->setPlainText(body);
        click("Check");
        CHECK(encode(graph) == initial && !scope->isEnabled());
        host->locateNode(2);
        host->openNodeEditor(2, true);
        CHECK(canvas->current() == 5 && editor->toPlainText() == body);
        click("Check");
        host->hide();
        host->show();
        host->showSettings();
        host->showSceneRules();
        QTest::qWait(25);
        CHECK(editor->isVisible() && editor->toPlainText() == body && host->codePending());
        const auto capture = qEnvironmentVariable("STUDIO_TOOL_CAPTURE");
        if (!capture.isEmpty())
            CHECK(host->grab().save(QDir(capture).filePath("node-code.png")));
        click("Apply Code");
        CHECK(graph[5].code == body && graph[2].code.isEmpty() && !panel->isVisible());
        host->openNodeEditor(2, true);
        scope->setCurrentIndex(1);
        editor->setPlainText("coins += 3");
        click("Apply Code");
        CHECK(graph.source(graph[2]) == "coins += 3" && graph.source(graph[5]) == body);
        CHECK(host->apply());
        host->reload();
        CHECK(graph.size() == 6 && graph.source(graph[2]) == "coins += 3" && graph.source(graph[5]) == body);
        CHECK(graph[2].id == decode(initial)[2].id);
        for (int hp : {18, 70})
        {
            PlayState state;
            state.hp = hp;
            QString msg, end;
            QSet<QString> items;
            RuleContext ctx{items, msg, end};
            CHECK(ctx.run(scene.rules, "start", state));
            CHECK(ctx.run(scene.rules, "pickup", state));
            CHECK(state.counters["coins"] == (hp < 25 ? 53 : 13));
        }
        open(true);
        click("Reset");
        click("Apply Code");
        CHECK(graph[5].code.isEmpty() && graph.source(graph[5]) == "coins += 3");
        canvas->history(true);
        CHECK(graph[5].code == body);
        auto future = graph;
        future.append(Node{Action, "add", "coins=6", {}, 1});
        CHECK(future.source(future.last()) == "coins += 3");
        CHECK(node_code::change(future, 0, false, "pickup()", GameKind::Room).isEmpty());
        CHECK(node_code::change(future, 1, false, "player.health < 25", GameKind::Room).isEmpty());
        QJsonArray rows;
        CHECK(compile(future, GameKind::Room, rows).isEmpty());
        CHECK(rows[0].toArray()[0] == "pickup" && rows[0].toArray()[1] == "healthBelow");
        host->openNodeEditor(5, true);
        editor->setPlainText("coins += 8");
        graph[5].note = "Changed";
        click("Apply Code");
        CHECK(panel->isVisible() && graph[5].code == body);
        click("Cancel");
    }

    static void chooseAction(QString name)
    {
        auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
        CHECK(menu);
        auto *search = menu->findChild<QLineEdit *>();
        CHECK(search && search->placeholderText() == "Search actions");
        search->setText(name);
        QTest::keyClick(search, Qt::Key_Return);
        QTest::qWait(20);
    }

    static void appendAction()
    {
        using namespace logic;
        Scene scene;
        Library library;
        scene.rules.append(QJsonArray{"start", "chance", "50", "message", "Yes", "message", "No"});
        std::unique_ptr<NodeEditor> host(NodeEditor::create(scene, library));
        host->setLiveUpdates(false);
        host->resize(345, 470);
        host->show();
        host->showSceneRules();
        QTest::qWait(40);
        studio_nodes::Canvas *canvas = nullptr;
        for (auto *w : host->findChildren<QWidget *>())
            if (auto *c = dynamic_cast<studio_nodes::Canvas *>(w); c && c->isVisible())
                canvas = c;
        CHECK(canvas);
        auto &graph = canvas->graph;
        graph[3].code = "coins += 2";
        const auto initial = encode(graph);
        host->locateNode(3);
        canvas->setFocus();
        QTest::qWait(30);
        QToolButton *append = nullptr;
        for (auto *button : host->findChildren<QToolButton *>())
            if (button->text() == "Add Action" && button->isVisible() && !button->visibleRegion().isEmpty())
                append = button;
        CHECK(append && append->isEnabled());
        canvas->selected = {0, 1, 2, 3};
        canvas->refresh();
        CHECK(!append->isEnabled());
        host->locateNode(3);
        append->click();
        CHECK(QApplication::activePopupWidget());
        QTest::keyClick(QApplication::activePopupWidget(), Qt::Key_Escape);
        CHECK(!QApplication::activePopupWidget() && encode(graph) == initial);
        canvas->setFocus();
        QTest::keyClick(canvas, Qt::Key_Return, Qt::ShiftModifier);
        chooseAction("Play chime");
        auto checkBranch = [&](int side)
        {
            QJsonArray rows;
            CHECK(compile(graph, GameKind::Room, rows).isEmpty());
            CHECK(graph[side].op == "call" && graph[side].code.isEmpty());
            CHECK(graph.last().op == "chime" && graph.last().input >= 0);
            CHECK(graph[graph.last().input].value == graph[side].value);
            CHECK(rows.first().toArray()[1] == "chance" && rows.first().toArray()[5] == "call");
            canvas->history(true);
            CHECK(encode(graph) == initial);
        };
        checkBranch(3);
        host->locateNode(2);
        for (auto *a : host->sceneCommands)
            if (a->text() == "Add Connected") a->trigger();
        chooseAction("Play chime");
        checkBranch(2);
        host->locateNode(3);
        canvas->insertBlock(Action, "chime");
        checkBranch(3);
        const int undoSize = canvas->undo.size(), redoSize = canvas->redo.size();
        host->openNodeEditor(3, true);
        auto *panel = host->findChild<QWidget *>("NodeCodePanel");
        auto *apply = panel->findChild<QPushButton *>("ApplyCode");
        auto *remove = panel->findChild<QPushButton *>("RemoveCodeNode");
        auto *branches = host->findChild<QListWidget *>("CodeBranches");
        host->findChild<QTabBar *>("CodePanes")->setCurrentIndex(0);
        CHECK(branches && branches->isVisible());
        auto *last = branches->item(branches->count() - 1);
        CHECK(last && last->data(Qt::UserRole).toInt() == 3 && last->data(Qt::UserRole + 1).toBool());
        host->activateWindow();
        QTest::qWait(30);
        branches->setCurrentItem(last);
        branches->setFocus();
        QTest::keyClick(branches, Qt::Key_Return);
        chooseAction("Play chime");
        auto *editor = host->findChild<QPlainTextEdit *>("NodeCodeSource");
        CHECK(editor->isVisible() && editor->toPlainText() == "chime()");
        host->activateWindow();
        QTest::qWait(30);
        QTest::keyClick(editor, Qt::Key_Escape);
        CHECK(!editor->isVisible() && !host->codePending() && encode(graph) == initial);
        CHECK(canvas->undo.size() == undoSize && canvas->redo.size() == redoSize);
        auto stage = [&] {
            host->openNodeEditor(3, true);
            host->findChild<QTabBar *>("CodePanes")->setCurrentIndex(0);
            QTest::qWait(20);
            auto *add = branches->item(branches->count() - 1);
            branches->scrollToItem(add);
            QTest::mouseClick(branches->viewport(), Qt::LeftButton, {}, branches->visualItemRect(add).center());
            chooseAction("Play chime");
            CHECK(editor->isVisible() && editor->toPlainText() == "chime()");
            CHECK(host->codePending() && apply->isEnabled() && encode(graph) == initial);
        };
        stage();
        const auto draft = host->draftData();
        CHECK(draft["graph"].toArray() == initial);
        host->reload();
        host->restoreDraft(draft);
        CHECK(host->codePending() && editor->toPlainText() == "chime()" && encode(graph) == initial);
        apply->click();
        CHECK(!editor->isVisible() && graph.last().code.isEmpty());
        checkBranch(3);
        stage();
        host->findChild<QTabBar *>("CodePanes")->setCurrentIndex(0);
        CHECK(remove->isVisible() && remove->isEnabled());
        remove->click();
        CHECK(!host->codePending() && encode(graph) == initial && !apply->isEnabled());
        host->activateWindow();
        QTest::qWait(30);
        QTest::keyClick(editor, Qt::Key_Escape);
        host->resize(1024, 540);
        host->openNodeEditor(2, true);
        QTest::qWait(30);
        CHECK(remove->isVisible() && branches->isVisible());
        auto selectCard = [&](int row, Qt::KeyboardModifiers modifiers) {
            branches->scrollToItem(branches->item(row));
            const auto center = branches->visualItemRect(branches->item(row)).center();
            QTest::mouseClick(branches->viewport(), Qt::LeftButton, modifiers, center);
        };
        selectCard(4, Qt::ControlModifier);
        CHECK(remove->text() == "Remove 2 Nodes" && !host->codePending());
        selectCard(4, Qt::ControlModifier);
        CHECK(remove->text() == "Remove Node" && branches->selectedItems().size() == 1);
        selectCard(2, {});
        selectCard(4, Qt::ShiftModifier);
        CHECK(remove->text() == "Remove 2 Nodes" && branches->selectedItems().size() == 2);
        auto *all = panel->findChild<QPushButton *>("SelectAllCodeNodes");
        CHECK(all && all->isVisible());
        all->click();
        CHECK(remove->text() == "Remove 4 Nodes");
        selectCard(2, {});
        branches->setFocus();
        QTest::keyClick(branches, Qt::Key_A, Qt::ControlModifier);
        CHECK(remove->text() == "Remove 4 Nodes");
        remove->click();
        CHECK(encode(graph) == initial && host->codePending());
        QTest::keyClick(editor, Qt::Key_Escape);
        CHECK(encode(graph) == initial && !host->codePending());
        host->openNodeEditor(2, true);
        selectCard(4, Qt::ControlModifier);
        branches->customContextMenuRequested(branches->visualItemRect(branches->item(2)).center());
        auto *batch = qobject_cast<QMenu *>(QApplication::activePopupWidget());
        CHECK(batch && batch->actions().last()->text() == "Remove 2 Nodes");
        batch->close();
        batch->actions().last()->trigger();
        CHECK(encode(graph) == initial && host->codePending());
        apply->click();
        CHECK(graph.isEmpty());
        canvas->history(true);
        CHECK(encode(graph) == initial);
        host->openNodeEditor(2, true);
        auto openRemove = [&] {
            auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
            CHECK(menu);
            for (auto *action : menu->actions())
                if (action->text() == "Remove Node") {
                    menu->close();
                    action->trigger();
                    return;
                }
            qFatal("Missing Remove Node");
        };
        CHECK(canvas->current() == 2);
        const auto point = branches->visualItemRect(branches->item(4)).center();
        QContextMenuEvent ctx(QContextMenuEvent::Mouse, point, branches->viewport()->mapToGlobal(point));
        QApplication::sendEvent(branches->viewport(), &ctx);
        openRemove();
        CHECK(host->codePending() && encode(graph) == initial);
        apply->click();
        CHECK(graph.size() == 3 && graph[2].value == "Yes");
        canvas->history(true);
        CHECK(encode(graph) == initial);
        host->openNodeEditor(2, true);
        host->activateWindow();
        QTest::qWait(30);
        branches->setCurrentRow(4, QItemSelectionModel::ClearAndSelect);
        branches->setFocus();
        QTest::keyClick(branches, Qt::Key_F10, Qt::ShiftModifier);
        CHECK(QApplication::activePopupWidget());
        QTest::keyClick(QApplication::activePopupWidget(), Qt::Key_Escape);
        CHECK(!host->codePending() && encode(graph) == initial);
        host->activateWindow();
        QTest::qWait(30);
        branches->setFocus();
        QTest::keyClick(branches, Qt::Key_Delete);
        CHECK(host->codePending() && encode(graph) == initial);
        apply->click();
        CHECK(graph.size() == 3 && graph[2].value == "Yes");
        canvas->history(true);
        CHECK(encode(graph) == initial);
        host->openNodeEditor(3, true);
        remove->click();
        CHECK(host->codePending() && encode(graph) == initial);
        graph[0].note = "Different target";
        apply->click();
        CHECK(editor->isVisible() && graph.size() == 4 && graph[0].note == "Different target");
        QTest::keyClick(editor, Qt::Key_Escape);
        graph[0].note.clear();
        host->locateNode(2);
        append->click();
        graph[2].note = "Changed";
        chooseAction("Play chime");
        CHECK(graph.size() == 4 && graph[2].note == "Changed");

        scene.rules = {};
        scene.rules.append(QJsonArray{"start", "always", "", "message", "Welcome"});
        host->reload();
        int published = 0;
        host->publishRules = [&](const QJsonArray &rows, const QJsonArray &layout) {
            ++published;
            scene.rules = rows;
            scene.nodeLayout = layout;
        };
        host->setLiveUpdates(true);
        host->openNodeEditor(2, true);
        const auto liveGraph = encode(graph);
        auto *add = branches->item(branches->count() - 1);
        QTest::mouseClick(branches->viewport(), Qt::LeftButton, {}, branches->visualItemRect(add).center());
        chooseAction("Play chime");
        editor->setPlainText("invalid code");
        apply->click();
        CHECK(host->codePending() && published == 0 && encode(graph) == liveGraph);
        auto cancel = [&] {
            for (auto *b : panel->findChildren<QPushButton *>())
                if (b->text() == "Cancel" && b->isVisible()) { b->click(); return; }
            qFatal("Missing Cancel");
        };
        cancel();
        CHECK(!host->codePending() && published == 0 && encode(graph) == liveGraph);
        host->openNodeEditor(2, true);
        remove->click();
        CHECK(host->codePending() && published == 0 && encode(graph) == liveGraph);
        cancel();
        CHECK(!host->codePending() && published == 0 && encode(graph) == liveGraph);
        host->openNodeEditor(2, true);
        remove->click();
        apply->click();
        CHECK(published == 1 && scene.rules.isEmpty() && graph.isEmpty() && !host->pending());
    }

    static void catalogAccess(Editor &host, studio_nodes::Canvas *canvas)
    {
        using namespace logic;
        for (auto starter : {Starter::Tiles, Starter::Arena, Starter::Exploration})
        {
            auto room = starterWorld(starter).rooms.first();
            if (starter == Starter::Exploration)
            {
                room.objects[6].instanceName = "Twin";
                room.objects[7].instanceName = "Twin";
            }
            host.setDocument(room, {}, {});
            const auto kind = starter == Starter::Tiles ? GameKind::Tiles : starter == Starter::Arena ? GameKind::Arena
                                                                                                      : GameKind::Room;
            CHECK(canvas->catalog.kind == kind);
            if (kind == GameKind::Room)
            {
                const auto before = serialize(host.scene, host.library);
                host.select(6);
                host.nodeEditor->inspectObjects({room.objects[6].id, room.objects[7].id});
                auto *targets = qobject_cast<QMenu *>(QApplication::activePopupWidget());
                CHECK(targets && targets->actions().size() == 2);
                CHECK(targets->actions()[0]->text().contains("Twin  #7"));
                CHECK(targets->actions()[1]->text().contains("Twin  #8"));
                targets->actions()[1]->trigger();
                targets->close();
                CHECK(host.selected == 7 && serialize(host.scene, host.library) == before);
            }
            const RuleVocabulary runtime(kind);
            auto *library = canvas->library;
            const auto menus = host.nodeEditor->addNodeMenu->actions();
            for (auto type : {Trigger, Condition, Action, Else})
            {
                const auto expected = type == Trigger ? runtime.triggers : type == Condition ? runtime.tests
                                                                                             : runtime.actions;
                QMenu *menu = nullptr;
                for (auto *a : menus)
                    if (a->text() == studio_nodes::titles[type])
                        menu = a->menu();
                CHECK(menu);
                QStringList actual;
                for (auto *a : menu->actions())
                    if (!a->menu() && !a->isSeparator())
                    {
                        auto op = a->data().toString();
                        CHECK(!op.isEmpty() && a->text() == caption(op));
                        actual << op;
                    }
                if (actual != expected)
                    qFatal("Menu %d in kind %d has %lld operations, expected %lld",
                           int(type), int(kind), static_cast<long long>(actual.size()), static_cast<long long>(expected.size()));
                CHECK(QSet<QString>(actual.begin(), actual.end()).size() == actual.size());
                if (type == Else)
                    continue; // The library has one entry for both action exits.
                for (const auto &op : expected)
                {
                    library->search->setText(caption(op));
                    bool found = false;
                    for (auto *item : library->list->findItems(caption(op), Qt::MatchRecursive | Qt::MatchExactly))
                    {
                        auto *entry = library->entry(item);
                        if (entry && entry->block == type && entry->op == op && entry->available)
                            found = true;
                    }
                    if (!found)
                        qFatal("Missing library operation %s", qPrintable(op));
                }
            }
            library->search->setText("Player enters range");
            CHECK(bool(library->current()) == (kind == GameKind::Room));
            library->search->clear();
        }
    }

    static void wireTargets()
    {
        using namespace logic;
        studio_nodes::Canvas c;
        c.resize(750, 330);
        c.changed = [] {};
        c.report = [](QString) {};
        c.graph = {{Trigger, "start", {}, {40, 44}}, {Condition, "always", {}, {290, 44}, 0}, {Action, "sound", "Coin|80|784,1047", {540, 44}, 1}, {Trigger, "pickup", {}, {40, 200}}, {Condition, "always", {}, {290, 200}, 3}, {Action, "sound", "Bell|90|523,784", {540, 200}, 4}};
        c.refresh();
        c.show();
        QTest::qWait(25);
        c.restore(studio_nodes::Canvas::Camera{1, c.rect().center()});
        using studio_nodes::WireOptions;
        auto initial = WireOptions(c.graph, 1, c.catalog);
        CHECK(!initial.add.contains(Else) && initial.addOperations[Action].contains("stream"));
        CHECK(!initial.addOperations[Action].contains("return") && !initial.addOperations[Action].contains("allow"));
        auto other = WireOptions(c.graph, 4, c.catalog);
        CHECK(!other.addOperations[Action].contains("attach") && !other.addOperations[Action].contains("remember"));
        auto branch = c.graph;
        branch[4].op = "once";
        branch[2].op = "budget";
        CHECK(!WireOptions(branch, 4, c.catalog).add.contains(Condition));
        CHECK(WireOptions(branch, 4, c.catalog).add.contains(Else));
        CHECK(!WireOptions(branch, 4, c.catalog).outputs.contains(2));
        CHECK(WireOptions(branch, 2, c.catalog).inputOperations[Trigger] == QStringList{"start"});
        CHECK(!WireOptions(branch, 3, c.catalog).outputs.contains(1));
        CHECK(WireOptions(branch, 1, c.catalog).inputOperations[Trigger] == QStringList{"start"});
        CHECK(!initial.add.contains(Condition));
        CHECK(!WireOptions(branch, 2, c.catalog).inputOperations.contains(Condition));
        CHECK(!studio_nodes::stepActions(branch, 1, 100, c.catalog).contains("budget"));
        branch[0].op = "function";
        branch[0].value = "reward|amount:int|int";
        CHECK(WireOptions(branch, 1, c.catalog).addOperations[Action].contains("return"));
        branch[2].op = "return";
        CHECK(!WireOptions(branch, 3, c.catalog).outputs.contains(1));
        CHECK(WireOptions(branch, 1, c.catalog).inputOperations[Trigger] == QStringList{"function"});
        auto chain = c.graph;
        chain[4].input = 1;
        CHECK(!studio_nodes::WireOptions(chain, 4, c.catalog).outputs.contains(1));
        CHECK(!studio_nodes::WireOptions(chain, 1, c.catalog).inputs.contains(4));
        chain.push_back({Else, "message", "No", {}, 1});
        auto options = studio_nodes::WireOptions(chain, 1, c.catalog);
        CHECK(!options.add.contains(Action) && !options.add.contains(Else) && !options.outputs.contains(5));
        auto drag = [&](QPoint a, QPoint b)
        {
            QTest::mousePress(&c, Qt::LeftButton, {}, a);
            QMouseEvent move(QEvent::MouseMove, QPointF(b), QPointF(c.mapToGlobal(b)), Qt::NoButton, Qt::LeftButton, {});
            QApplication::sendEvent(&c, &move);
        };
        auto drop = [&](QPoint p)
        {QTest::mouseRelease(&c,Qt::LeftButton,{},p);QTest::qWait(25); };
        auto highlighted = [&](QPoint p)
        {
            const auto view = c.grab().toImage();
            return view.pixelColor(p * view.devicePixelRatio()) == QColor("#83f3c1");
        };
        const QPoint output(456, 98), target(540, 254), blank(480, 160);
        drag(output, target);
        CHECK(highlighted(QPoint(544, 102)) && !highlighted(QPoint(294, 258)) && !highlighted(QPoint(44, 258)));
        const auto capture = qEnvironmentVariable("STUDIO_TOOL_CAPTURE");
        if (!capture.isEmpty())
            CHECK(c.grab().save(QDir(capture).filePath("wire-targets.png")));
        drop(target);
        CHECK(c.graph[5].input == 1);
        c.history(true);
        CHECK(c.graph[5].input == 4);
        for (auto point : {QPoint(40, 254), QPoint(456, 254), c.valueSocket(5).toPoint()})
        {
            drag(output, point);
            drop(point);
            CHECK(c.undo.isEmpty() && !QApplication::activePopupWidget());
        }
        drag(output, target);
        QTest::keyClick(&c, Qt::Key_Escape);
        drop(target);
        CHECK(c.undo.isEmpty() && c.graph[5].input == 4);
        auto open = [&](QPoint p)
        {
            drag(p, blank);
            drop(blank);
            auto *menu = QApplication::activePopupWidget();
            CHECK(menu && menu->findChild<QListWidget *>());
            auto *search = menu->findChild<QLineEdit *>();
            CHECK(search && search->hasFocus());
            return search;
        };
        auto *search = open(output);
        auto *list = QApplication::activePopupWidget()->findChild<QListWidget *>();
        QTest::keyClick(search, Qt::Key_Down);
        CHECK(list->currentRow() == 1);
        QTest::keyClick(search, Qt::Key_Escape);
        QTest::qWait(25);
        CHECK(!QApplication::activePopupWidget() && c.undo.isEmpty());
        search = open(output);
        search->setText(caption("message"));
        QTest::keyClick(search, Qt::Key_Return);
        QTest::qWait(25);
        CHECK(c.graph.size() == 7 && c.graph.last().op == "message" && c.graph.last().input == 1);
        c.history(true);
        c.restore(studio_nodes::Canvas::Camera{1, c.rect().center()});
        const auto first = c.valueSocket(2).toPoint(), second = c.valueSocket(5).toPoint();
        drag(first, second);
        CHECK(highlighted(second + QPoint(0, 6)));
        drop(second);
        CHECK(!c.graph[2].sharedValue.isNull() && c.graph[2].sharedValue == c.graph[5].sharedValue);
        c.history(true);
        search = open(first);
        list = QApplication::activePopupWidget()->findChild<QListWidget *>();
        CHECK(list->item(0)->text().contains("#2") && list->item(0)->text().contains("Bell"));
        QTest::mouseClick(list->viewport(), Qt::LeftButton, {}, list->visualItemRect(list->item(0)).center());
        QTest::qWait(25);
        CHECK(c.graph.size() == 6 && c.graph[5].value == c.graph[2].value && c.graph[5].input == 4);
        c.history(true);
        search = open(first);
        search->setText("Add " + caption("sound"));
        QTest::keyClick(search, Qt::Key_Return);
        QTest::qWait(25);
        CHECK(c.graph.size() == 7 && c.graph.last().op == "sound" && c.graph.last().input == 1);
        CHECK(!c.graph[2].sharedValue.isNull() && c.graph[2].sharedValue == c.graph.last().sharedValue);
        c.history(true);
        CHECK(c.graph.size() == 6 && c.graph[2].sharedValue.isNull());
    }

    static void integratedTools(const QDir &root)
    {
        loadEditorAppearance();
        nodeCode();
        appendAction();
        wireTargets();
        const auto output = qEnvironmentVariable("STUDIO_TOOL_CAPTURE");
        Editor host;
        host.resize(1360, 960);
        host.show();
        auto capture = [&](QString name, QWidget *widget = nullptr)
        {
            if (output.isEmpty())
                return;
            QTest::qWait(70);
            CHECK((widget ? widget : &host)->grab().save(QDir(output).filePath(name + ".png")));
        };
        auto launch = [&](QString label)
        {
            for (auto *action : host.findChildren<QAction *>())
                if (action->text() == label && action->isEnabled())
                {
                    action->trigger();
                    return;
                }
            qFatal("Missing tool %s", qPrintable(label));
        };
        auto sample = [&](QString file)
        {
            Scene scene;
            auto path = QFileInfo(QFINDTESTDATA("../examples/Switchyard.picoscene")).dir().filePath(file + ".picoscene");
            CHECK(readSceneFile(path, host.library, scene).isEmpty());
            host.setDocument(scene, root.filePath(file + ".picoscene"), {});
            host.ribbon->tabs->setCurrentIndex(SceneRibbon::Gameplay);
            QTest::qWait(45);
        };
        auto *designer = host.nodeEditor->interfaceDesigner();
        auto *layers = designer->findChild<QListWidget *>("InterfaceLayers");
        auto *use = designer->findChild<QPushButton *>("Main");
        auto *cancel = designer->findChild<QPushButton *>("CancelLayers");
        auto *x = designer->findChild<QSpinBox *>("LayerX");
        auto *title = designer->findChild<QLineEdit *>("PanelTitle");
        auto *type = designer->findChild<QComboBox *>("LayerType");
        auto *add = designer->findChild<QPushButton *>("AddLayer");
        auto *design = host.nodeEditor->findChild<QPushButton *>("DesignNode");
        CHECK(layers && use && cancel && x && title && type && add && design);
        studio_nodes::Canvas *canvas = nullptr;
        for (auto *w : host.nodeEditor->findChildren<QWidget *>())
            if (auto *c = dynamic_cast<studio_nodes::Canvas *>(w); c && !c->eventTools)
                canvas = c;
        CHECK(canvas);
        auto select = [&](QString op)
        {
            host.nodePanel->open();
            for (int i = 0; i < canvas->graph.size(); ++i)
                if (canvas->graph[i].op == op)
                {
                    host.nodeEditor->locateNode(i);
                    design->click();
                    QTest::qWait(40);
                    return;
                }
            qFatal("Missing node %s", qPrintable(op));
        };
        auto cutsceneButton = [&]
        {
            host.ribbon->tabs->setCurrentIndex(SceneRibbon::Gameplay);
            QTest::qWait(55);
            for (auto *b : host.ribbon->findChildren<QToolButton *>())
                if (b->isVisible() && b->text() == "Cutscene Editor")
                {
                    CHECK(b->isEnabled() && b->isCheckable() && !b->icon().isNull());
                    CHECK(b->accessibleName() == b->text() && !b->toolTip().isEmpty());
                    b->click();
                    QTest::qWait(70);
                    CHECK(b->isChecked() == host.cutscenePanel->isVisible());
                    return;
                }
            qFatal("Missing cutscene ribbon command");
        };
        auto timeline = [&]
        {
            CHECK(!QApplication::activeModalWidget());
            CHECK(host.cutscenePanel->isVisible() && host.cutscenePanel->toggleAction()->isChecked());
            auto *editor = host.cutscenePanel->findChild<QWidget *>("CutsceneEditor");
            CHECK(editor && editor->isVisible() && !editor->isWindow());
            return editor;
        };
        auto finishCut = [&](bool apply)
        {
            timeline()->findChild<QDialogButtonBox *>()->button(apply ? QDialogButtonBox::Apply : QDialogButtonBox::Cancel)->click();
            QTest::qWait(50);
            CHECK(!host.cutscenePanel->toggleAction()->isChecked());
        };
        catalogAccess(host, canvas);
        // A cutscene edits a draft in isolation, including its camera preview.
        {
            Scene tower;
            CHECK(readSceneFile(QFINDTESTDATA("../examples/Beacon Run - Harbor/scenes/Tower.picoscene"), host.library, tower).isEmpty());
            const auto key = tower.objects[1].id.toString(QUuid::WithoutBraces);
            const auto sequence = QString(R"({"name":"Tower","duration":1500,"frames":[[0,"camera",0,0,1.4,0,1],[1500,"camera",1,0,2,0,1],[0,"%1",0,0,0,0,1],[1500,"%1",0,0,1,0,1],[750,"sound","Bell|120|880"],[750,"message","Beacon lit"]]})").arg(key);
            tower.rules = {QJsonArray{"start", "always", "", "cutscene", sequence},
                           QJsonArray{"signal:TowerDone", "always", "", "add", "done=1"}};
            CHECK(validateRules(tower.rules, GameKind::Room).isEmpty() && tower.checkTargets().isEmpty());
            host.setDocument(tower, root.filePath("Tower.picoscene"), {});
            host.nodePanel->open();
            QTest::qWait(60);
            int index = -1;
            for (int i = 0; i < canvas->graph.size(); ++i)
                if (canvas->graph[i].op == "cutscene")
                    index = i;
            CHECK(index >= 0);
            const auto original = logic::encode(canvas->graph);
            for (bool commit : {false, true})
            {
                canvas->selected = {commit ? index : 0};
                canvas->refresh();
                canvas->restore(studio_nodes::Canvas::Camera{.85, canvas->graph[index].pos + QPointF(-90, 38)});
                QTimer::singleShot(50, &host, [&]
                                   {
                    auto *pie=host.findChild<QWidget*>("CanvasPie");
                    CHECK(pie && pie->isVisible());
                    for(auto *b:pie->findChildren<QPushButton*>()) if(b->text()=="Edit cutscene") {
                        b->click();return;
                    }
                    qFatal("Missing cutscene shortcut"); });
                if (commit)
                    QTest::keyClick(canvas, Qt::Key_F10, Qt::ShiftModifier);
                else
                    QTest::mouseClick(canvas, Qt::RightButton, {}, canvas->rect().center() + QPoint(130, -20));
                QTest::qWait(70);
                auto *dialog = timeline();
                auto *name = dialog->findChild<QLineEdit *>("SequenceName");
                CHECK(name && name->text() == "Tower");
                auto *scrub = dialog->findChild<QSlider *>("SequenceTime");
                scrub->setValue(750);
                auto *strip = dialog->findChild<QAbstractScrollArea *>("ClipTimeline");
                auto *path = dialog->findChild<QWidget *>("CameraPath");
                CHECK(strip && path && path->isVisible());
                // At high DPI the first paint can follow the dialog's show event.
                CHECK(QTest::qWaitFor([path]
                                      { return path->property("projectedKeys").toList().size() == 2; }, 1500));
                auto points = path->property("projectedKeys").toList();
                auto point = points.last().toPoint();
                CHECK(path->rect().contains(point));
                if (!commit)
                {
                    // Release the pie gesture before exercising single-button drags.
                    QTest::mouseRelease(path, Qt::RightButton, {}, point);
                    checkOrbit(host, dynamic_cast<Preview *>(path), [](auto f) { return f.pose.heading; });
                    capture("cutscene", dialog);
                    QListWidget *bin = nullptr;
                    for (auto *list : dialog->findChildren<QListWidget *>())
                        if (list->accessibleName() == "Clip library")
                            bin = list;
                    CHECK(bin && bin->currentItem());
                    QMimeData clip;
                    clip.setData("application/x-studio-cutscene-source", bin->currentItem()->data(Qt::UserRole).toString().toUtf8());
                    auto *area = strip->viewport();
                    const auto previous = area->grab().toImage();
#if QT_VERSION >= QT_VERSION_CHECK(6, 12, 0)
                    const QPointF gutter(5, 10), time(126, 10);
#else
                    const QPoint gutter(5, 10), time(126, 10);
#endif
                    QDragEnterEvent enter(gutter, Qt::CopyAction, &clip, Qt::LeftButton, {});
                    QApplication::sendEvent(area, &enter);
                    CHECK(enter.isAccepted() && showsGuide(area, canvas_feedback::blocked));
                    QDragMoveEvent move(time, Qt::CopyAction, &clip, Qt::LeftButton, {});
                    QApplication::sendEvent(area, &move);
                    CHECK(move.isAccepted() && showsGuide(area, canvas_feedback::target));
                    QDragLeaveEvent leave;
                    QApplication::sendEvent(area, &leave);
                    CHECK(area->grab().toImage() == previous && scrub->value() == 750);
                    QTest::mouseClick(path, Qt::LeftButton, {}, point);
                    CHECK(scrub->value() == 1500);
                    QTimer::singleShot(40, dialog, []
                                       {
                        auto *menu=qobject_cast<QMenu*>(QApplication::activePopupWidget());
                        CHECK(menu && menu->actions().first()->text()=="Edit key…");
                        menu->setActiveAction(menu->actions().first());
                        QTest::keyClick(menu,Qt::Key_Return); });
                    QTest::keyClick(strip, Qt::Key_F10, Qt::ShiftModifier);
                    auto *panel = visibleTool("ClipProperties");
                    auto *keys = panel->findChild<QTableWidget *>("SequenceFrames");
                    CHECK(keys && keys->rowCount() == 2 && keys->currentRow() == 1);
                    keys->item(1, 2)->setText("7");
                    panel->reject();
                    host.resize(720, 720);
                    QTest::qWait(50);
                    capture("cutscene-narrow", dialog);
                    host.resize(1360, 960);
                    QTest::qWait(70);
                    QTimer::singleShot(40, dialog, []
                                       {
                        auto *menu=qobject_cast<QMenu*>(QApplication::activePopupWidget());
                        CHECK(menu && menu->actions().first()->text()=="Edit key…");
                        QTest::keyClick(menu,Qt::Key_Escape); });
                    QTest::keyClick(strip, Qt::Key_Menu);
                    auto *view = strip->viewport();
                    const QPoint other(160, 84);
                    QTimer::singleShot(40, dialog, []
                                       {
                        auto *menu=qobject_cast<QMenu*>(QApplication::activePopupWidget());
                        CHECK(menu && menu->actions().first()->text()=="Edit clip…");
                        QTest::keyClick(menu,Qt::Key_Escape); });
                    QContextMenuEvent ctx(QContextMenuEvent::Mouse, other, view->mapToGlobal(other));
                    QApplication::sendEvent(view, &ctx);
                    CHECK(scrub->value() == 1500);
                    QTimer::singleShot(40, dialog, []
                                       { choosePopup("Insert keyframe here"); });
                    QApplication::sendEvent(view, &ctx);
                    CHECK(scrub->value() > 0 && scrub->value() < 750);
                    CHECK(dialog->findChild<QPushButton *>("InsertKeyframe"));
                    QTest::keySequence(strip, QKeySequence::Undo);
                    QTest::keySequence(strip, QKeySequence("Ctrl+D"));
                    CHECK(scrub->maximum() == 3000);
                    QTest::keySequence(strip, QKeySequence::Undo);
                    CHECK(scrub->maximum() == 1500);
                }
                else
                {
                    QTest::mousePress(path, Qt::LeftButton, {}, point);
                    QTest::mouseMove(path, point + QPoint(28, 16), 20);
                    QTest::mouseRelease(path, Qt::LeftButton, {}, point + QPoint(28, 16));
                    CHECK(scrub->value() == 1500);
                }
                name->setText("Arrival");
                finishCut(commit);
                CHECK(host.nodePanel->isVisible());
                CHECK(canvas->graph.at(index).value.contains(commit ? "Arrival" : "Tower"));
                CHECK(host.scene.objects[1].height == tower.objects[1].height);
                if (commit)
                {
                    auto result = cutscene::read(canvas->graph.at(index).value);
                    CHECK(result["clips"].toArray().size() == 4);
                    bool moved = false;
                    for (auto f : result["frames"].toArray())
                    {
                        auto r = f.toArray();
                        if (r[1] == "camera" && r[0] == 1500)
                            moved = r[2] != 1 || r[3] != 0;
                    }
                    CHECK(moved);
                    QTest::keySequence(canvas, QKeySequence::Undo);
                }
                CHECK(logic::encode(canvas->graph) == original);
            }
            // Duplicate names are disambiguated by node. A visible selection
            // bypasses the picker, and a new scene stays untouched until Apply.
            tower.rules.append(QJsonArray{"pickup", "always", "", "cutscene", sequence});
            host.setDocument(tower, root.filePath("Two.picoscene"), {});
            host.nodePanel->open();
            host.nodeEditor->showSceneRules();
            canvas->selected = {0};
            canvas->refresh();
            const auto both = logic::encode(canvas->graph);
            const int last = canvas->graph.size() - 1;
            auto acceptCut = [&](QString label)
            {
                timeline()->findChild<QLineEdit *>("SequenceName")->setText(label);
                CHECK(host.nodeEditor->cuts->pending() == (label != "Intro"));
                finishCut(true);
            };
            cutsceneButton();
            auto *picker = host.cutscenePanel->findChild<QComboBox *>("CutsceneChoices");
            CHECK(picker && picker->count() == 2);
            CHECK(picker->itemText(1).endsWith(QString("node %1").arg(last + 1)));
            picker->setCurrentIndex(1);
            for (auto *b : picker->parentWidget()->findChildren<QPushButton *>())
                if (b->text() == "Open")
                    b->click();
            QTest::qWait(70);
            acceptCut("Second");
            CHECK(canvas->graph[last].value.contains("Second") && canvas->graph[index].value == sequence);
            canvas->history(true);
            CHECK(logic::encode(canvas->graph) == both);
            canvas->selected = {index};
            canvas->refresh();
            cutsceneButton();
            acceptCut("Selected");
            CHECK(canvas->graph[index].value.contains("Selected") && canvas->graph[last].value == sequence);
            canvas->history(true);
            canvas->selected = {index};
            canvas->refresh();
            cutsceneButton();
            timeline()->findChild<QLineEdit *>("SequenceName")->setText("Pending");
            host.nodePanel->open();
            canvas->graph[0].note = "New graph edit";
            canvas->refresh();
            cutsceneButton();
            timeline()->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Apply)->click();
            CHECK(host.nodeEditor->cuts->pending() && host.cutscenePanel->isVisible());
            CHECK(canvas->graph[0].note == "New graph edit" && canvas->graph[index].value == sequence);
            finishCut(false);
            host.nodePanel->toggleAction()->setChecked(false);
            tower.rules = {};
            host.setDocument(tower, root.filePath("Empty.picoscene"), {});
            const auto empty = logic::encode(canvas->graph);
            cutsceneButton();
            CHECK(timeline()->windowTitle().contains("Game starts"));
            CHECK(!host.nodeEditor->cuts->pending());
            auto *name = timeline()->findChild<QLineEdit *>("SequenceName");
            name->setText("KeepDraft");
            CHECK(host.nodeEditor->cuts->pending() && host.isWindowModified());
            for (auto side : {"Dock Right", "Dock Bottom"})
            {
                for (auto *a : host.cutscenePanel->findChildren<QAction *>())
                    if (a->text() == side)
                    {
                        a->trigger();
                        break;
                    }
                QTest::qWait(70);
                auto *dock = qobject_cast<QDockWidget *>(host.cutscenePanel->parentWidget());
                CHECK(dock && dock->isVisible());
                CHECK(host.dockWidgetArea(dock) == (QString(side) == "Dock Right" ? Qt::RightDockWidgetArea : Qt::BottomDockWidgetArea));
                CHECK(timeline()->findChild<QLineEdit *>("SequenceName") == name && name->text() == "KeepDraft");
                if (QString(side) == "Dock Right")
                    capture("cutscene-right", host.cutscenePanel);
            }
            QTest::keyClick(timeline()->findChild<QWidget *>("ClipTimeline"), Qt::Key_Space);
            CHECK(host.nodeEditor->cuts->state()["playing"].toBool());
            cutsceneButton();
            CHECK(!host.cutscenePanel->isVisible() && !host.nodeEditor->cuts->state()["playing"].toBool());
            CHECK(!host.applyNodes(false, "Play Scene"));
            CHECK(timeline()->findChild<QLineEdit *>("SequenceName")->text() == "KeepDraft");
            host.audioPanel->open();
            CHECK(!host.cutscenePanel->toggleAction()->isChecked());
            cutsceneButton();
            CHECK(!host.audioPanel->isVisible() && timeline()->findChild<QLineEdit *>("SequenceName") == name);
            finishCut(false);
            CHECK(!host.nodeEditor->cuts->pending());
            CHECK(logic::encode(canvas->graph) == empty && !host.nodePanel->isVisible() && canvas->undo.isEmpty());
            cutsceneButton();
            acceptCut("Intro");
            CHECK(canvas->graph.last().op == "cutscene" && host.nodeEditor->sceneRulesVisible());
            QJsonArray rows;
            CHECK(logic::compile(canvas->graph, GameKind::Room, rows).isEmpty() && rows.last().toArray()[0] == "start");
            canvas->history(true);
            CHECK(logic::encode(canvas->graph) == empty);
            host.nodePanel->hide();
        }
        struct CutExample
        {
            QString name, image;
            int duration, at;
        };
        for (const auto &example : QList<CutExample>{
                 {"Star Courier", "star-courier", 4400, 2900},
                 {"Boot Tax", "boot-tax", 13500, 2000},
                 {"Sun Key", "sun-key", 4100, 2750}})
        {
            sample(example.name);
            const auto prior = serialize(host.scene, host.library);
            if (example.name == "Boot Tax")
                select("cutscene");
            else
                cutsceneButton();
            auto *editor = timeline();
            auto *scrub = editor->findChild<QSlider *>("SequenceTime");
            CHECK(scrub && scrub->maximum() == example.duration);
            scrub->setValue(example.at);
            capture(example.image, host.cutscenePanel);
            if (example.name == "Sun Key")
            {
                capture("cutscene-dock");
                host.resize(665, 700);
                QTest::qWait(75);
                capture("cutscene-min", host.cutscenePanel);
                host.resize(1360, 960);
            }
            finishCut(false);
            CHECK(serialize(host.scene, host.library) == prior);
            host.nodePanel->hide();
        }
        if (QCoreApplication::arguments().contains("--cutscenes"))
            return;
        host.newProject(false, Starter::Exploration, root.filePath("Beacon Run"));
        host.ribbon->tabs->setCurrentIndex(SceneRibbon::Gameplay);
        QTest::qWait(70);
        studio_nodes::Canvas *events = nullptr;
        for (auto *w : host.nodeEditor->findChildren<QWidget *>())
            if (auto *c = dynamic_cast<studio_nodes::Canvas *>(w); c && c->eventTools)
                events = c;
        CHECK(events && !host.nodePanel->isVisible());
        const auto saved = serialize(host.scene, host.library);
        auto clickRow = [&](int row)
        {
            auto *list = host.list;
            list->scrollToItem(list->item(row));
            QTest::qWait(30);
            QTest::mouseClick(list->viewport(), Qt::LeftButton, {}, list->visualItemRect(list->item(row)).center());
            QTest::qWait(50);
            CHECK(host.selected == row - 1);
        };
        clickRow(5);
        CHECK(!host.nodePanel->isVisible());
        host.changeSelection({6, 7}, SelectOperation::Replace);
        CHECK(!host.nodePanel->isVisible());
        clickRow(7);
        CHECK(events->isVisible() && events->graph.first().op == "touch");
        if (!output.isEmpty())
        {
            host.nodeEditor->expandGraph->setChecked(true);
            QTest::qWait(70);
        }
        capture("object-nodes");
        if (!output.isEmpty())
        {
            for (int i = 0; i < events->graph.size(); ++i)
                if (events->graph[i].op == "give")
                    events->selected = {i};
            QTimer::singleShot(0, events, [&]
                               {
                auto *pie=events->window()->findChild<QWidget*>("CanvasPie");
                CHECK(pie);
                CHECK(events->window()->grab(pie->geometry().adjusted(-75,-15,75,15).intersected(events->window()->rect())).save(QDir(output).filePath("object-node-pie.png")));
                QTest::keyClick(pie,Qt::Key_Escape); });
            QContextMenuEvent menu(QContextMenuEvent::Keyboard, QPoint(), events->mapToGlobal(QPoint()));
            QApplication::sendEvent(events, &menu);
        }
        QTest::keyClick(host.list, Qt::Key_Down);
        CHECK(host.selected == 7 && events->isVisible() && events->graph.first().op == "prompt");
        capture("door-nodes");
        {
            auto *add = host.nodeEditor->findChild<QPushButton *>("AddObjectTrigger");
            CHECK(add && add->isVisible() && add->isEnabled());
            auto tool = [&]
            {
                QTest::qWait(35);
                for (auto *w : host.findChildren<QDialog *>("ObjectTriggerEditor"))
                    if (w->isVisible())
                        return w;
                return static_cast<QDialog *>(nullptr);
            };
            auto *selector = host.nodeEditor->findChild<QComboBox *>("ObjectTriggerSelector");
            CHECK(selector && selector->findData("watch:hold") >= 0);
            selector->setCurrentIndex(selector->findData("watch:hold"));
            selector->activated(selector->currentIndex());
            auto *form = tool();
            CHECK(form && form->findChild<QComboBox *>("ObjectTriggerKind")->currentData() == "hold");
            CHECK(selector->currentText() == "Interact");
            auto *action = form->findChild<QComboBox *>("TriggerAction");
            const auto actions = canvas->catalog.actionsFor("watch");
            CHECK(action && action->count() == actions.size());
            for (int i = 0; i < actions.size(); ++i)
                CHECK(action->itemData(i) == actions[i]);
            action->setCurrentIndex(action->findData("sound"));
            auto *values = form->findChild<QComboBox *>("TriggerChoices");
            CHECK(values && values->isVisible() && values->currentText() == "Coin" && values->findText("Meadow") == -1);
            CHECK(!form->findChild<QLineEdit *>("TriggerValue")->isVisible());
            capture("trigger-action", form->parentWidget()->parentWidget());
            form->reject();
            auto *ed = host.nodeEditor;
            ed->setLiveUpdates(false);
            ed->showLibrary();
            auto *library = canvas->library;
            const auto draft = logic::encode(canvas->graph);
            const auto undoCount = canvas->undo.size();
            auto *choices = ed->addNodeMenu->actions().first()->menu()->actions().first()->menu();
            CHECK(choices && choices->actions().size() == 9);
            QMap<QString, QAction *> entries;
            for (auto *group : choices->actions())
                for (auto *a : group->menu()->actions())
                    entries[a->data().toString()] = a;
            CHECK(entries.size() == 26);
            auto *props = host.propertiesPanel->findChild<QComboBox *>("PropertyTrigger");
            host.inspectorPanel->open();
            QTest::qWait(50);
            CHECK(props);
            for (const auto &d : prop_trigger::catalog())
            {
                CHECK(selector->findData("watch:" + d.key) >= 0);
                CHECK(props->findData("watch:" + d.key) >= 0);
            }
            host.select(-2);
            entries["enter"]->trigger();
            form = tool();
            CHECK(form);
            auto *target = form->findChild<QComboBox *>("ObjectTriggerTarget");
            CHECK(target && target->currentIndex() == -1 && target->isEnabled());
            form->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Apply)->click();
            CHECK(form->isVisible() && logic::encode(canvas->graph) == draft);
            form->reject();
            host.select(7);
            ed->showLibrary();
            for (const auto &d : prop_trigger::catalog())
            {
                CHECK(entries.contains(d.key) && entries[d.key]->text() == d.label);
                library->search->setText(d.label);
                bool found = false;
                for (auto *item : library->list->findItems(d.label, Qt::MatchRecursive | Qt::MatchExactly))
                {
                    const auto *entry = library->entry(item);
                    if (entry && entry->triggerKind == d.key)
                        found = true;
                }
                CHECK(found);
            }
            entries["seen"]->trigger();
            form = tool();
            CHECK(form && form->findChild<QComboBox *>("ObjectTriggerKind")->currentData() == "seen");
            const auto owner = host.scene.objects[7].id.toString(QUuid::WithoutBraces);
            CHECK(form->findChild<QComboBox *>("ObjectTriggerTarget")->currentData() == owner);
            form->reject();
            CHECK(logic::encode(canvas->graph) == draft && canvas->undo.size() == undoCount && !ed->pending());
            library->search->setText("Player enters range");
            capture("trigger-library", ed);
            QTest::keyClick(library->search, Qt::Key_Return);
            form = tool();
            CHECK(form && form->findChild<QComboBox *>("ObjectTriggerKind")->currentData() == "enter");
            form->findChild<QLineEdit *>("TriggerValue")->setText("Welcome");
            form->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Apply)->click();
            CHECK(ed->pending() && canvas->graph.size() == draft.size() + 3);
            CHECK(canvas->graph[draft.size()].value.startsWith(owner + "|enter|"));
            capture("trigger-rule", ed);
            canvas->history(true);
            CHECK(logic::encode(canvas->graph) == draft && !ed->pending());
            CHECK(serialize(host.scene, host.library) == saved);
            library->search->clear();
            host.openNodes();
            QTest::qWait(50);
            add->click();
            form = tool();
            CHECK(form);
            auto *kind = form->findChild<QComboBox *>("ObjectTriggerKind");
            CHECK(kind && kind->count() == 26);
            kind->setCurrentIndex(kind->findData("collision"));
            auto *buttons = form->findChild<QDialogButtonBox *>();
            buttons->button(QDialogButtonBox::Apply)->click();
            CHECK(form->isVisible() && serialize(host.scene, host.library) == saved);
            kind->setCurrentIndex(kind->findData("enter"));
            form->findChild<QLineEdit *>("TriggerValue")->setText("Welcome");
            buttons->button(QDialogButtonBox::Apply)->click();
            QTest::qWait(70);
            CHECK(!host.scene.rules.isEmpty() && events->isVisible());
            CHECK(host.scene.rules.last().toArray()[0].toString().startsWith("watch:" + host.scene.objects[7].id.toString(QUuid::WithoutBraces) + "|enter|"));
            int trigger = -1;
            for (int i = 0; i < events->graph.size(); ++i)
                if (events->graph[i].op == "watch")
                    trigger = i;
            CHECK(trigger > 0);
            const auto prior = serialize(host.scene, host.library);
            {
                auto level = host.scene;
                const auto door = level.objects[7].position;
                Preview player(level, host.library);
                player.resize(360, 270);
                player.rebuild(level);
                CHECK(!player.setMode(Preview::Playing));
                auto cross = [&](double distance)
                {
                    auto pose = player.framing();
                    pose.pose.eye = door + QPointF(distance, 0);
                    player.restoreFraming(pose);
                    QTest::qWait(110);
                };
                cross(4);
                player.liveState()->recent.clear();
                for (int visit = 1; visit <= 2; ++visit)
                {
                    cross(2.8);
                    cross(2.9);
                    cross(4);
                    CHECK(player.liveState()->recent.filter("Welcome").size() == visit);
                }
                player.setMode(Preview::Editing);
            }
            host.select(6);
            ed->locateNode(0);
            QTest::qWait(70);
            CHECK(canvas->isVisible() && canvas->graph[0].op == "watch");
            auto pie = [&](QString label)
            {
                QTimer::singleShot(0, canvas, [canvas, label]
                                   {
                    auto *menu=canvas->window()->findChild<QWidget*>("CanvasPie");
                    CHECK(menu);
                    for(auto *b:menu->findChildren<QPushButton*>())if(b->text()==label){b->click();return;}
                    qFatal("Missing pie action %s",qPrintable(label)); });
                QTest::keyClick(canvas, Qt::Key_F10, Qt::ShiftModifier);
                QTest::qWait(40);
            };
            pie("Add Trigger");
            form = tool();
            CHECK(form && form->findChild<QComboBox *>("ObjectTriggerTarget")->currentData() == owner);
            form->reject();
            pie("Properties");
            CHECK(host.selected == 7 && host.propertiesPanel->isVisible());
            CHECK(serialize(host.scene, host.library) == prior);
            host.openNodes();
            QTest::qWait(50);
            for (bool keyboard : {false, true})
            {
                events->selected = {keyboard ? trigger : 0};
                const auto scale = 100. / (events->world({100, 0}).x() - events->world({0, 0}).x());
                auto hit = ((events->graph[trigger].pos + QPointF(30, 14) - events->world({})) * scale).toPoint();
                QTimer::singleShot(0, events, [events]
                                   {
                    auto *pie=events->window()->findChild<QWidget*>("CanvasPie");
                    CHECK(pie);
                    for(auto *b:pie->findChildren<QPushButton*>())if(b->text().startsWith("Edit object trigger")){b->click();return;}
                    CHECK(false); });
                if (keyboard)
                    QTest::keyClick(events, Qt::Key_F10, Qt::ShiftModifier);
                else
                    QTest::mouseClick(events, Qt::RightButton, {}, hit);
                form = tool();
                CHECK(form);
                capture("object-triggers", form->parentWidget()->parentWidget());
                kind = form->findChild<QComboBox *>("ObjectTriggerKind");
                CHECK(kind && kind->currentData() == "enter");
                kind->setCurrentIndex(kind->findData("leave"));
                form->findChild<QDialogButtonBox *>()->button(keyboard ? QDialogButtonBox::Apply : QDialogButtonBox::Cancel)->click();
                if (!keyboard)
                    CHECK(serialize(host.scene, host.library) == prior);
            }
            CHECK(host.scene.rules.last().toArray()[0].toString().contains("|leave|"));
            host.history.undo();
            CHECK(serialize(host.scene, host.library) == prior);
            host.select(7);
            host.openNodes();
            QTest::qWait(40);
            events->selected = {trigger};
            events->refresh();
            auto *remove = host.nodeEditor->findChild<QPushButton *>("RemoveObjectNode");
            CHECK(remove->text() == "Remove Trigger" && remove->isEnabled());
            for (bool cancel : {true, false})
            {
                QTimer::singleShot(0, &host, [cancel]
                                   {
                    auto *review=qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
                    CHECK(review);
                    review->button(cancel?QMessageBox::Cancel:QMessageBox::Yes)->click(); });
                remove->click();
                if (cancel)
                    CHECK(serialize(host.scene, host.library) == prior);
            }
            CHECK(host.scene.rules.isEmpty());
            host.history.undo();
            CHECK(serialize(host.scene, host.library) == prior);
            host.history.undo();
            CHECK(serialize(host.scene, host.library) == saved);
            host.select(7);
            host.openNodes();
            QTest::qWait(40);
        }

        // Both removal entry points must change the denied message only.
        for (bool viaMenu : {true, false})
        {
            int denied = -1;
            for (int i = 0; i < events->graph.size(); ++i)
                if (events->graph[i].op == "Otherwise")
                    denied = i;
            CHECK(denied >= 0);
            events->selected = {denied};
            if (viaMenu)
            {
                events->eventTools->menu(denied, events->mapToGlobal(QPoint(50, 50)));
                auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
                CHECK(menu && menu->actions().first()->text() == "Remove action");
                menu->actions().first()->trigger();
                menu->hide();
            }
            else
                events->erase();
            CHECK(host.scene.objects[7].event.otherwise.isEmpty());
            CHECK(host.scene.objects[7].event.required == "Brass Key");
            host.history.undo();
            CHECK(serialize(host.scene, host.library) == saved);
            host.select(7);
            host.openNodes();
            QTest::qWait(35);
        }
        auto *nodes = host.nodePanel->toggleAction();
        nodes->setChecked(false);
        host.refreshList();
        CHECK(!nodes->isChecked());
        clickRow(8);
        CHECK(events->isVisible() && events->graph.first().op == "prompt");
        nodes->setChecked(false);
        host.preview->editingGesture(true);
        host.preview->select(6);
        CHECK(!nodes->isChecked());
        host.preview->editingGesture(false);
        CHECK(events->isVisible() && events->graph.first().op == "touch");
        CHECK(!host.nodeEditor->pending() && serialize(host.scene, host.library) == saved);
        auto *success = events->parentWidget()->findChild<QToolButton *>("Outcome_success");
        CHECK(success && success->isVisible());
        const auto audioEditor = host.nodeEditor->editAudio;
        audio_studio::ApplyTrack applyFx;
        host.nodeEditor->editAudio = [&](audio_studio::Clip clip, audio_studio::ApplyTrack apply)
        {
            CHECK(clip.effect);
            applyFx = apply;
        };
        success->click();
        CHECK(QApplication::activePopupWidget() && QApplication::activePopupWidget()->findChild<QLineEdit *>());
        QTest::keyClick(QApplication::activePopupWidget(), Qt::Key_Escape);
        CHECK(!host.nodeEditor->pending() && events->isVisible());
        success->menu()->popup(success->mapToGlobal(QPoint()));
        auto *sound = success->menu()->actions().at(1);
        CHECK(sound->text() == "Play sound");
        sound->trigger();
        success->menu()->hide();
        auto *clips = host.nodeEditor->findChild<QComboBox *>("NodeValueChoices");
        CHECK(!applyFx && host.nodeEditor->pending() && canvas->isVisible());
        CHECK(canvas->current() >= 0 && canvas->graph[canvas->current()].op == "sound");
        CHECK(clips && clips->isVisible() && clips->currentText() == "Coin" && clips->findText("Meadow") < 0);
        const auto created = logic::encode(canvas->graph);
        clips->showPopup();
        QTest::keyClick(clips->view(), Qt::Key_Escape);
        CHECK(logic::encode(canvas->graph) == created && !applyFx);
        // Add Step uses the same insertion path, including timed one-shot music.
        QPushButton *addStep = nullptr;
        for (auto *b : host.nodeEditor->findChildren<QPushButton *>())
            if (b->text() == "Add Delayed Step…")
                addStep = b;
        CHECK(addStep && addStep->isEnabled());
        addStep->click();
        CHECK(!QApplication::activeModalWidget() && host.toolShelf->currentIndex() >= 0);
        auto *stepTab = host.toolShelf->form(host.toolShelf->currentIndex());
        auto *delay = stepTab->findChild<QSpinBox *>("NodeStepDelay");
        CHECK(delay);
        delay->setValue(200);
        host.nodeEditor->gridSpacing->trigger();
        auto *gridTab = host.toolShelf->form(host.toolShelf->currentIndex());
        auto *spacing = gridTab->findChild<QSpinBox *>("NodeGridUnits");
        CHECK(spacing && spacing->minimum() == 4 && spacing->maximum() == 128);
        const int originalGrid = host.nodeEditor->nodeGrid;
        spacing->setValue(24);
        host.toolShelf->panel->toggleAction()->setChecked(false);
        host.nodeEditor->gridSpacing->trigger();
        CHECK(gridTab == host.toolShelf->form(host.toolShelf->currentIndex()) && spacing->value() == 24);
        CHECK(host.nodeEditor->nodeGrid == originalGrid);
        host.nodeEditor->setNodeGrid(40);
        gridTab->findChild<QDialogButtonBox *>()->accepted();
        CHECK(host.nodeEditor->nodeGrid == 40 && !gridTab->isHidden());
        gridTab->reject();
        host.nodeEditor->setNodeGrid(originalGrid);
        addStep->click();
        CHECK(stepTab == host.toolShelf->form(host.toolShelf->currentIndex()) && delay->value() == 200);
        CHECK(logic::encode(canvas->graph) == created);
        stepTab->findChild<QDialogButtonBox *>()->accepted();
        chooseAction("Play music once");
        CHECK(!applyFx && canvas->current() >= 0 && canvas->graph[canvas->current()].op == "musicOnce");
        CHECK(clips->isVisible() && clips->currentText() == "Meadow" && clips->findText("Coin") < 0);
        canvas->history(true);
        CHECK(logic::encode(canvas->graph) == created);
        host.nodeEditor->locateNode(canvas->graph.size() - 1);
        QString effect;
        for (const auto &c : audio_studio::factoryClips())
            if (c.effect)
            {
                effect = c.value;
                break;
            }
        CHECK(clips->findData(effect) >= 0 && clips->currentData() != effect);
        clips->activated(clips->findData(effect));
        CHECK(!applyFx && canvas->graph.last().value == effect);
        CHECK(host.nodeEditor->pending() && host.nodeEditor->apply());
        CHECK(host.scene.rules.last().toArray().at(0) == "success:" + host.scene.objects[6].id.toString(QUuid::WithoutBraces));
        CHECK(host.scene.rules.last().toArray().at(4) == effect);
        host.nodeEditor->target(6, "Key", host.project, true);
        QTest::qWait(40);
        int linked = -1;
        for (int i = 0; i < events->graph.size(); ++i)
            if (events->graph[i].op == "sound")
                linked = i;
        CHECK(linked > 0);
        events->selected = {0};
        const auto scale = 100. / (events->world({100, 0}).x() - events->world({0, 0}).x());
        auto hit = ((events->graph[linked].pos + QPointF(30, 14) - events->world({})) * scale).toPoint();
        applyFx = {};
        QTimer::singleShot(0, events, [events]
                           {
            auto *pie=events->window()->findChild<QWidget*>("CanvasPie");
            CHECK(pie);
            for(auto *b:pie->findChildren<QPushButton*>())if(b->text()=="Open Audio Studio"){b->click();return;}
            CHECK(false); });
        QTest::mouseClick(events, Qt::RightButton, {}, hit);
        CHECK(applyFx && canvas->graph[canvas->current()].value == effect);
        CHECK(!host.nodeEditor->pending());
        host.nodeEditor->editAudio = audioEditor;
        host.history.undo();
        CHECK(serialize(host.scene, host.library) == saved);
        // A prop may have Contact rules and no interaction record.
        host.select(4);
        host.openNodes();
        auto *contact = events->parentWidget()->findChild<QToolButton *>("Outcome_contact");
        CHECK(contact && contact->isEnabled() && host.scene.objects[4].event.trigger.isEmpty());
        host.nodeEditor->editAudio = [&](audio_studio::Clip clip, audio_studio::ApplyTrack apply)
        {
            CHECK(clip.effect);
            applyFx = apply;
        };
        applyFx = {};
        contact->menu()->popup(contact->mapToGlobal(QPoint()));
        contact->menu()->actions().at(1)->trigger();
        contact->menu()->hide();
        CHECK(!applyFx && clips->isVisible() && clips->currentText() == "Coin");
        clips->activated(clips->findData(effect));
        CHECK(!applyFx && host.nodeEditor->apply());
        host.nodeEditor->editAudio = audioEditor;
        host.openNodes();
        QTest::qWait(60);
        CHECK(events->isVisible() && events->graph.size() == 2);
        CHECK(events->graph[0].op == "Contact +" && events->graph[1].op == "sound");
        CHECK(host.scene.objects[4].event.trigger.isEmpty());
        CHECK(events->hasField(0) && !events->operationBox(0).intersects(studio_nodes::valueBox));
        capture("contact-only", host.nodeEditor);
        auto local = (events->graph[0].pos + studio_nodes::valueBox.center() - events->world({})) *
                     (100. / (events->world({100, 0}).x() - events->world({}).x()));
        QTest::mouseClick(events, Qt::LeftButton, {}, local.toPoint());
        auto *contactMenu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
        CHECK(contactMenu && contactMenu->actions().at(1)->text() == "Play sound");
        contactMenu->close();
        auto preset = studio_nodes::objectPresets().first();
        const auto beforeReplace = serialize(host.scene, host.library);
        auto *removeLinked = host.nodeEditor->findChild<QPushButton *>("RemoveObjectNode");
        events->selected = {1};
        events->refresh();
        CHECK(removeLinked && removeLinked->isVisible() && removeLinked->isEnabled());
        removeLinked->click();
        CHECK(host.scene.rules.isEmpty() && events->graph.isEmpty());
        host.history.undo();
        CHECK(serialize(host.scene, host.library) == beforeReplace);
        host.select(4);
        host.openNodes();
        QTest::qWait(50);
        for (bool accept : {false, true})
        {
            QTimer::singleShot(0, &host, [accept]
                               {
                auto *ask=qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
                CHECK(ask && ask->text().startsWith("Replace this prop’s event and its linked rules?"));
                ask->button(accept?QMessageBox::Ok:QMessageBox::Cancel)->click(); });
            CHECK(host.nodeEditor->applyObjectPreset(preset) == accept);
            if (!accept)
                CHECK(serialize(host.scene, host.library) == beforeReplace);
        }
        CHECK(!host.scene.objects[4].event.trigger.isEmpty() && host.scene.rules.isEmpty());
        host.history.undo();
        CHECK(serialize(host.scene, host.library) == beforeReplace);
        host.history.undo();
        CHECK(serialize(host.scene, host.library) == saved);
        nodes->setChecked(false);
        if (!output.isEmpty())
            host.nodeEditor->expandGraph->setChecked(false);
        sample("Round Trip");
        host.layoutView->select(0);
        CHECK(canvas->isVisible() && canvas->current() >= 0 && canvas->graph[canvas->current()].op == "route");
        const auto first = host.scene.objects[0].id.toString(QUuid::WithoutBraces);
        const auto second = host.scene.objects[1].id.toString(QUuid::WithoutBraces);
        canvas->append(logic::fromRules(QJsonArray{QJsonValue(QJsonArray{"collision:" + first + "|" + second, "always", "", "message", "Hit"})}));
        const auto draft = logic::encode(canvas->graph);
        nodes->setChecked(false);
        host.layoutView->select(1);
        CHECK(canvas->isVisible() && canvas->current() >= 0 && canvas->graph[canvas->current()].op == "collision");
        CHECK(host.nodeEditor->pending() && logic::encode(canvas->graph) == draft);
        host.nodeEditor->reload();
        nodes->setChecked(false);
        sample("Switchyard");
        host.designerPanel->toggleAction()->trigger();
        QTest::qWait(70);
        CHECK(designer->isVisible() && designer->window() == &host && !QApplication::activeModalWidget());
        CHECK(layers->count() == 2 && host.previewDock->isVisible());
        layers->setCurrentRow(0);
        layers->customContextMenuRequested(layers->visualItemRect(layers->item(1)).center());
        choosePopup("Edit layer properties");
        CHECK(layers->currentRow() == 1 && !host.nodeEditor->designerPending());
        CHECK(designer->findChild<QLineEdit *>("LayerLabel")->hasFocus());
        capture("design-hud");
        const auto before = logic::encode(canvas->graph);
        x->setValue(100);
        const auto layerDraft = host.nodeEditor->draftData();
        CHECK(layerDraft.contains("designer") && host.isWindowModified());
        host.nodeEditor->prepareDesigner(true);
        CHECK(!host.nodeEditor->designerPending());
        host.nodeEditor->restoreDraft(layerDraft);
        CHECK(host.nodeEditor->draftData() == layerDraft && logic::encode(canvas->graph) == before);
        host.audioPanel->open();
        CHECK(!designer->isVisible());
        host.designerPanel->open();
        CHECK(x->value() == 100);
        cancel->click();
        CHECK(logic::encode(canvas->graph) == before && host.nodeEditor->isVisible());
        select("hud");
        CHECK(x->value() == 8 && designer->isVisible());
        type->setCurrentText("Menu");
        auto *trigger = designer->findChild<QComboBox *>("LayerTrigger");
        trigger->setCurrentText("Interact");
        add->click();
        title->setText("Harbor");
        auto *buttons = designer->findChild<QTableWidget *>("LayerButtons");
        buttons->item(0, 0)->setText("Return to the pier");
        buttons->item(1, 0)->setText("Show cargo");
        buttons->item(1, 1)->setText("bag");
        type->setCurrentText("Inventory");
        trigger->setCurrentText("Signal received");
        designer->findChild<QLineEdit *>("LayerSignal")->setText("bag");
        add->click();
        title->setText("Cargo");
        layers->setCurrentRow(2);
        CHECK(title->text() == "Harbor");
        if (!output.isEmpty())
            host.designerPanel->restoreDockExtent({1360, 420});
        capture("ui-designer");
        title->clear();
        use->click();
        CHECK(designer->isVisible() && logic::encode(canvas->graph) == before);
        title->setText("Harbor");
        use->click();
        CHECK(host.nodeEditor->isVisible() && host.nodeEditor->pending());
        CHECK(canvas->graph[canvas->current()].value.contains("Show cargo=bag"));
        CHECK(host.nodeEditor->apply());
        sample("Sky Ferry");
        host.nodePanel->open();
        host.nodeEditor->showSceneRules();
        QTest::qWait(50);
        auto *search = host.nodeEditor->findChild<QLineEdit *>("RuleSearch");
        auto *tree = host.nodeEditor->findChild<QTreeWidget *>("RuleExplorer");
        auto *back = host.nodeEditor->findChild<QToolButton *>("RuleBack");
        auto *forward = host.nodeEditor->findChild<QToolButton *>("RuleForward");
        auto *overview = host.nodeEditor->findChild<QToolButton *>("RuleOverview");
        QTabBar *objectTabs = nullptr;
        for (auto *tabs : host.nodeEditor->findChildren<QTabBar *>())
            if (tabs->accessibleName() == "Rule objects")
                objectTabs = tabs;
        CHECK(search && tree && back && forward && overview && objectTabs);
        const auto ferry = logic::encode(canvas->graph);
        CHECK(ferry.size() == 111 && canvas->visibleNodes.size() == 3 && tree->topLevelItemCount() == 11);
        CHECK(tree->topLevelItem(0)->childCount() == 18 && !back->isEnabled());
        auto findRule = [&](QString text)
        {
            search->setText(text);
            CHECK(tree->topLevelItemCount() == 1 && tree->topLevelItem(0)->childCount() > 0);
            QTest::keyClick(search, Qt::Key_Return);
        };
        canvas->setFocus();
        QTest::keyClick(canvas, Qt::Key_F, Qt::ControlModifier);
        CHECK(search->hasFocus());
        findRule("self.calls");
        CHECK(canvas->graph[canvas->current()].op == "add");
        findRule("signal shop");
        CHECK(canvas->graph[canvas->current()].op == "panel");
        findRule("reward give key");
        const auto reward = canvas->current();
        CHECK(reward == 95 && canvas->graph[reward].op == "give" && canvas->visibleNodes.size() == 3);
        search->setText("key");
        QTest::keyClick(search, Qt::Key_F3);
        CHECK(canvas->current() != reward);
        QTest::keyClick(search, Qt::Key_F3, Qt::ShiftModifier);
        CHECK(canvas->current() == reward && logic::encode(canvas->graph) == ferry && !host.nodeEditor->pending());
        search->clear();
        canvas->focusNode(reward);
        const auto view = canvas->camera();
        CHECK(view);
        overview->click();
        CHECK(overview->isChecked() && canvas->visibleNodes.isEmpty());
        back->click();
        CHECK(canvas->current() == reward && canvas->camera() && canvas->camera()->center == view->center &&
              canvas->camera()->scale == view->scale);
        forward->click();
        CHECK(canvas->visibleNodes.isEmpty() && canvas->miniature());
        const auto origin = canvas->world({});
        const auto units = canvas->world({1, 0}).x() - origin.x();
        const auto visible = QRectF(origin, canvas->world({double(canvas->width()), double(canvas->height())}));
        CHECK(visible.contains(studio_nodes::bounds(canvas->graph)));
        auto point = (canvas->graph.last().pos + QPointF(83, 45) - origin) / units;
        QTest::mouseClick(canvas, Qt::LeftButton, {}, point.toPoint());
        CHECK(canvas->current() == ferry.size() - 1 && canvas->visibleNodes.size() == 3);
        host.layoutView->select(2);
        CHECK(objectTabs->tabData(objectTabs->currentIndex()).toUuid() == host.scene.objects[2].id);
        CHECK(tree->topLevelItemCount() == 3 && tree->topLevelItem(2)->childCount() == 5);
        findRule("#32");
        CHECK(canvas->current() == reward);
        host.nodeEditor->openNodeEditor(reward, true);
        auto *sourceLabel = host.nodeEditor->findChild<QLabel *>("CodeOrigin");
        CHECK(sourceLabel && sourceLabel->accessibleName().contains("brass-key #3") &&
              sourceLabel->accessibleName().contains("#32 Give item"));
        host.nodeEditor->findChild<QPushButton *>("CodeBack")->click();
        CHECK(canvas->isVisible() && canvas->current() == reward && search->text() == "#32");
        host.nodeEditor->locateNode(98);
        back->click();
        CHECK(canvas->current() == reward && search->text() == "#32" && objectTabs->currentIndex() == 3);
        canvas->frame();
        search->clear();
        QTest::qWait(40);
        capture("rule-explorer");
        capture("prop-rules", host.nodeEditor);
        auto *hide = tree->topLevelItem(2)->child(2);
        tree->scrollToItem(hide, QAbstractItemView::PositionAtCenter);
        QTest::mouseClick(tree->viewport(), Qt::LeftButton, {}, tree->visualItemRect(hide).center());
        CHECK(canvas->current() == 98 && canvas->graph[98].op == "hide");
        objectTabs->setCurrentIndex(0);
        CHECK(tree->topLevelItemCount() == 11);
        objectTabs->setCurrentIndex(3);
        CHECK(canvas->current() == 98);
        back->click();
        back->click();
        back->click();
        CHECK(canvas->current() == reward);
        canvas->setFocus();
        QTest::keyClick(canvas, Qt::Key_A, Qt::ControlModifier);
        CHECK(canvas->selected == canvas->visibleNodes && canvas->selected.size() == 3);
        QTest::keyClick(canvas, Qt::Key_Home);
        CHECK(canvas->visibleNodes.isEmpty() && objectTabs->currentIndex() == 0);
        CHECK(logic::encode(canvas->graph) == ferry && !host.nodeEditor->pending());
        findRule("#32");
        canvas->checkpoint();
        canvas->graph[reward].input = -1;
        canvas->refresh();
        CHECK(canvas->shown(reward) && canvas->shown(reward - 1));
        canvas->history(true);
        CHECK(logic::encode(canvas->graph) == ferry && !host.nodeEditor->pending());
        search->clear();
        select("panel");
        CHECK(title->text() == "Ferry stop");
        capture("ferry-panel");
        cancel->click();
        select("machine");
        auto *states = tool(host, "State machine");
        capture("ferry-states", host.toolShelf->panel);
        capture("node-tools");
        launch("Undo history…");
        CHECK(host.toolShelf->count() == 2 && !states->isVisible());
        auto *visibility = host.toolShelf->panel->toggleAction();
        visibility->trigger();
        CHECK(!host.toolShelf->isVisible());
        visibility->trigger();
        tool(host, "Undo history")->reject();
        CHECK(states->isVisible());
        states->reject();
        launch("Pie Menu Editor…");
        auto *pie = tool(host, "Pie Menu Editor");
        capture("pie-editor", host.toolShelf->panel);
        pie->reject();
        host.nodePanel->toggleAction()->setChecked(false);
        host.showBudget();
        tool(host, "Resource budget");
        host.editTransform(0);
        auto *transform = tool(host, "Edit transform · " + host.library.value(host.scene.objects[0].asset).name);
        const auto position = host.scene.objects[0].position;
        host.select(1);
        transform->findChild<QDoubleSpinBox *>()->setValue(12);
        transform->accept();
        CHECK(host.scene.objects[0].position == position);
        sample("Gem Audio");
        CHECK(host.toolShelf->count() == 0);
        // A right-click on a previously unselected preset and Shift+F10
        // must resolve the same entry without inserting an independent copy.
        {
            host.nodePanel->open();
            host.nodeEditor->showLibrary();
            auto *tree=host.nodeEditor->findChild<QTreeWidget *>("PresetTree");
            CHECK(tree);
            auto entries=tree->findItems("Platform controls",Qt::MatchRecursive|Qt::MatchExactly);
            CHECK(!entries.isEmpty());
            auto *entry=entries.first();
            entry->parent()->setExpanded(true);
            tree->setCurrentItem(entry->parent());
            tree->scrollToItem(entry);
            tree->setFocus();
            QTest::qWait(100);
            const auto prior=host.nodeEditor->shareMovement;
            QString selectedKey;
            host.nodeEditor->shareMovement=[&](QString key,int index){CHECK(index==-1);selectedKey=key;};
            for(bool keyboard:{false,true}) {
                selectedKey.clear();
                tree->setFocus();
                if(keyboard)QTest::keyClick(tree,Qt::Key_F10,Qt::ShiftModifier);
                else {
                    auto point=tree->visualItemRect(entry).center();
                    QContextMenuEvent ctx(QContextMenuEvent::Mouse,point,tree->viewport()->mapToGlobal(point));
                    QApplication::sendEvent(tree->viewport(),&ctx);
                }
                QTest::qWait(50);
                auto *menu=qobject_cast<QMenu *>(QApplication::activePopupWidget());
                CHECK(menu && tree->currentItem()==entry);
                auto *action=menu->actions().first();
                CHECK(action->text()=="Insert linked movement…");
                menu->hide();
                action->trigger();
                CHECK(selectedKey=="scene/builtin/Platform controls" && !host.nodeEditor->pending());
                QTest::qWait(60);
            }
            host.nodeEditor->shareMovement=prior;
            host.nodePanel->toggleAction()->setChecked(false);
        }
        host.designerPanel->open();
        CHECK(type->findText("Menu") < 0 && layers->count() == 0);
        add->click();
        CHECK(layers->count() == 1);
        auto *removeLayer = designer->findChild<QPushButton *>("RemoveLayer");
        CHECK(removeLayer && removeLayer->isEnabled());
        removeLayer->click();
        CHECK(layers->count() == 0);
        add->click();
        layers->setFocus();
        QTest::keyClick(layers, Qt::Key_Delete);
        CHECK(layers->count() == 0);
        cancel->click();
        host.nodePanel->toggleAction()->setChecked(false);
        launch("Game and sprites…");
        auto *sprites = tool(host, "Game and sprites");
        for (auto *box : sprites->findChildren<QComboBox *>())
            if (box->findText("Tile 7") >= 0)
                box->setCurrentText("Tile 7");
        sprites->findChild<QSpinBox *>()->setValue(36);
        capture("tileset", host.toolShelf->panel);
        capture("tile-tools");
        auto *goal = sprites->findChild<QComboBox *>("TileGoal");
        auto *objective = sprites->findChild<QLineEdit *>("TileObjective");
        CHECK(goal && objective && goal->currentData() == "collectAll" && !objective->isVisible());
        goal->setCurrentIndex(goal->findData("rules"));
        CHECK(objective->isVisible() && objective->maxLength() == 28);
        objective->setText("Reach the exit");
        sprites->reject();
        CHECK(host.scene.tiles->rows.first().size() == 12 && !host.scene.tiles->rulesGoal && host.scene.tiles->objective.isEmpty());
        launch("Game and sprites…");
        sprites = tool(host, "Game and sprites");
        sprites->findChild<QComboBox *>("TileGoal")->setCurrentText("Rules");
        sprites->findChild<QLineEdit *>("TileObjective")->setText("Reach the exit");
        sprites->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Ok)->click();
        CHECK(host.scene.tiles->rulesGoal && host.scene.tiles->goalText() == "Reach the exit");
        host.history.undo();
        CHECK(!host.scene.tiles->rulesGoal && host.scene.tiles->objective.isEmpty());
        host.ribbon->tabs->setCurrentIndex(SceneRibbon::Design);
        QTest::qWait(90);
        capture("gem-trail-editor");
        auto *actors = host.findChild<QToolButton *>("TileActors");
        CHECK(actors && actors->menu());
        actors->menu()->aboutToShow();
        actors->menu()->actions().first()->trigger();
        auto *create = tool(host, "New actor");
        create->findChild<QLineEdit *>("ActorName")->setText("Scout");
        create->findChild<QSpinBox *>("ActorX")->setValue(5);
        create->findChild<QComboBox *>("ActorBehavior")->setCurrentIndex(3);
        create->findChild<QSpinBox *>("ActorDamage")->setValue(20);
        create->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Ok)->click();
        CHECK(host.scene.tiles->actors.size() == 1 && host.scene.tiles->actors.first().behavior == "chase");
        host.history.undo();
        CHECK(host.scene.tiles->actors.isEmpty());
        const auto beforeSprite = host.scene.tiles->frames;
        launch("Game and sprites…");
        sprites = tool(host, "Game and sprites");
        auto *grid = sprites->findChild<QWidget *>("SpritePixels");
        CHECK(grid && beforeSprite[0][0] == '0' && beforeSprite[2][0] == '0');
        QTest::mouseClick(grid, Qt::LeftButton, Qt::NoModifier, QPoint(10, 10));
        for (auto *box : sprites->findChildren<QComboBox *>())
            if (box->findText("Tile 7") >= 0)
                box->setCurrentIndex(2);
        QTest::mouseClick(grid, Qt::LeftButton, Qt::NoModifier, QPoint(10, 10));
        sprites->accept();
        CHECK(host.scene.tiles->frames[0][0] == '2' && host.scene.tiles->frames[2][0] == '2');
        host.history.undo();
        CHECK(host.scene.tiles->frames == beforeSprite);
        sample("Exit Run");
        host.ribbon->tabs->setCurrentIndex(SceneRibbon::Design);
        launch("Game and sprites…");
        sprites = tool(host, "Game and sprites");
        CHECK(sprites->findChild<QComboBox *>("TileGoal")->currentData() == "rules");
        CHECK(sprites->findChild<QLineEdit *>("TileObjective")->text() == "Take the key to the gate");
        capture("tile-goal");
        sprites->reject();
        host.togglePlayAction->trigger();
        auto *exitBoard = host.tileWorkspace->inputTarget();
        QTest::keyClick(exitBoard, Qt::Key_Return);
        for (auto key : {Qt::Key_Right, Qt::Key_Right, Qt::Key_Down, Qt::Key_Down, Qt::Key_Up, Qt::Key_Up})
            QTest::keyClick(exitBoard, key);
        CHECK(host.tileWorkspace->flowState()["bag"].toObject()["Key"] == 1);
        for (int i = 0; i < 7; ++i)
            QTest::keyClick(exitBoard, Qt::Key_Right);
        CHECK(host.tileWorkspace->inspectPlay().contains("Finished"));
        host.stop->click();
        sample("Gate Patrol");
        host.ribbon->tabs->setCurrentIndex(SceneRibbon::Design);
        host.tileWorkspace->actors(0);
        auto *patrol = tool(host, "Edit actor · Scout");
        auto *points = patrol->findChild<QLineEdit *>("ActorRoute");
        CHECK(points && points->text() == "7,1;4,2");
        capture("patrol-route");
        points->setText("3,1");
        patrol->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Ok)->click();
        CHECK(patrol->isVisible() && host.scene.tiles->actors.first().route.first() == QPoint(7, 1));
        points->setText("6,2;4,2");
        patrol->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Ok)->click();
        CHECK(host.scene.tiles->actors.first().route.first() == QPoint(6, 2));
        sample("Target Practice");
        host.nodePanel->open();
        host.nodeEditor->showSettings();
        if (!output.isEmpty())
        {
            SettingsNodes view(host.scene);
            CHECK(view.reload({}).isEmpty());
            view.resize(1000, 380);
            view.show();
            capture("arena-nodes", &view);
        }
        host.nodePanel->toggleAction()->setChecked(false);
        sample("Market Day");
        host.ribbon->tabs->setCurrentIndex(SceneRibbon::Design);
        CHECK(host.scene.tiles->actorAt({2, 1}) == 0 && host.scene.tiles->actorAt({1, 2}) == 1);
        capture("market-actors");
        if (!output.isEmpty())
        {
            for (const auto &name : QStringList{"Market Day", "Cloud Run"})
            {
                const bool market = name == "Market Day";
                if (!market)
                {
                    sample(name);
                    host.ribbon->tabs->setCurrentIndex(SceneRibbon::Design);
                    capture("cloud-map");
                }
                host.togglePlayAction->trigger();
                QTest::qWait(70);
                auto *board = host.tileWorkspace->inputTarget();
                QTest::keyClick(board, Qt::Key_Return);
                if (market)
                    QTest::keyClick(board, Qt::Key_Right);
                else
                    QTest::qWait(1400);
                capture(market ? "market-dialogue" : "cloud-play");
                host.stop->click();
            }
        }
        sample("Gem Patrol");
        host.ribbon->tabs->setCurrentIndex(SceneRibbon::Design);
        QTest::qWait(80);
        auto *board = host.tileWorkspace->findChild<QWidget *>("TileBoard");
        CHECK(board && host.scene.tiles->actors.size() == 3);
        const auto actorCamera=host.tileWorkspace->mapView({})["camera"].toObject();
        auto pickedOrigin=actorCamera["origin"].toArray();
        auto pickedActor=host.scene.tiles->actors.first();
        const int cellWidth=actorCamera["cell"].toInt();
        QTest::mouseClick(board,Qt::LeftButton,{},QPoint(pickedOrigin[0].toInt(),pickedOrigin[1].toInt())+pickedActor.position*cellWidth+QPoint(cellWidth/2,cellWidth/2));
        CHECK(host.tileWorkspace->brushState()["actor"]==pickedActor.name);
        CHECK(host.findChild<QToolButton*>("TileActors")->isChecked());
        launch("Wall");
        const int unit = qMin((board->width() - 24) / 12, (board->height() - 48) / 10);
        const QPoint boardOrigin((board->width() - 12 * unit) / 2, (board->height() - 10 * unit + 16) / 2);
        const auto initialMap = host.scene.tiles->json();
        const auto start = boardOrigin + host.scene.tiles->start() * unit + QPoint(unit / 2, unit / 2);
        QTest::mousePress(board, Qt::RightButton, {}, start);
        CHECK(showsGuide(board, canvas_feedback::blocked));
        QTest::mouseRelease(board, Qt::RightButton, {}, start);
        CHECK(host.scene.tiles->json() == initialMap);
        const auto corner = boardOrigin + QPoint(unit / 2, unit / 2);
        CHECK(host.scene.tiles->rows[0][0] == '#');
        {
            auto camera = [&] { return host.tileWorkspace->mapView({})["camera"].toObject(); };
            auto origin = [&] {
                const auto p = camera()["origin"].toArray();
                return QPoint(p[0].toInt(), p[1].toInt());
            };
            auto wheelAt = [&](QPoint pos) {
                QWheelEvent event(pos, board->mapToGlobal(pos), {}, QPoint(0, 120), Qt::NoButton, {}, Qt::NoScrollPhase, false);
                QApplication::sendEvent(board, &event);
            };
            const auto fit = camera();
            const int history = host.history.index();
            CHECK(origin() == boardOrigin && fit["cell"] == unit);
            wheelAt(corner);
            const int enlarged = camera()["cell"].toInt();
            CHECK(enlarged > unit);
            CHECK((origin() + QPoint(enlarged/2, enlarged/2) - corner).manhattanLength() <= 2);
            const auto zoomed = origin();
            const QPoint drag(68, 51);
            QTest::mousePress(board, Qt::MiddleButton, {}, corner);
            QTest::mouseMove(board, corner + drag);
            QTest::mouseRelease(board, Qt::MiddleButton, {}, corner + drag);
            CHECK(origin() == zoomed + drag);
            QTest::keyClick(board, Qt::Key_Right);
            CHECK(origin() == zoomed + drag - QPoint(64, 0));
            CHECK(host.history.index() == history && host.scene.tiles->json() == initialMap);
            const auto moved = camera();
            const QPoint target = origin() + QPoint(enlarged/2, enlarged/2);
            QTest::mousePress(board, Qt::RightButton, {}, target);
            wheelAt(target);
            QTest::mouseRelease(board, Qt::RightButton, {}, target);
            CHECK(host.scene.tiles->rows[0][0] == '.' && camera() == moved);
            host.history.undo();
            CHECK(host.scene.tiles->json() == initialMap && camera() == moved);
            QTest::keyClick(board, Qt::Key_Home);
            CHECK(camera() == fit);
            QTest::keyClick(board, Qt::Key_Plus);
            CHECK(camera()["cell"].toInt() > unit);
            QTest::keyClick(board, Qt::Key_Minus);
            CHECK(camera()["cell"] == unit);
            QTest::keyClick(board, Qt::Key_Home);
        }
        auto stroke = [&](bool cancel)
        {
            QTest::mousePress(board, Qt::RightButton, {}, corner);
            CHECK(showsGuide(board, canvas_feedback::target));
            QTest::mouseMove(board, corner + QPoint(2 * unit, 0));
            CHECK(host.scene.tiles->json() == initialMap);
            if (cancel)
                QTest::keyClick(board, Qt::Key_Escape);
            QTest::mouseRelease(board, Qt::RightButton, {}, corner + QPoint(2 * unit, 0));
        };
        stroke(true);
        CHECK(host.scene.tiles->json() == initialMap);
        stroke(false);
        CHECK(host.scene.tiles->rows[0].startsWith("...") && showsGuide(board, canvas_feedback::selected));
        host.history.undo();
        CHECK(host.scene.tiles->json() == initialMap);
        host.history.redo();
        CHECK(host.scene.tiles->rows[0].startsWith("..."));
        host.history.undo();
        board = host.tileWorkspace->findChild<QWidget *>("TileBoard");
        QTest::mouseClick(board, Qt::RightButton, Qt::ShiftModifier, boardOrigin + QPoint(5 * unit + unit / 2, unit + unit / 2));
        auto *editActor = tool(host, "Edit actor · Scout");
        capture("tile-actors");
        editActor->findChild<QSpinBox *>("ActorDamage")->setValue(80);
        editActor->reject();
        CHECK(host.scene.tiles->actors.first().damage == 20);
        auto *actorMenu = host.findChild<QToolButton *>("TileActors")->menu();
        actorMenu->aboutToShow();
        CHECK(actorMenu->actions().at(2)->text() == "Edit Guide…");
        actorMenu->actions().at(2)->trigger();
        auto *guide = tool(host, "Edit actor · Guide");
        guide->findChild<QSpinBox *>("ActorX")->setValue(2);
        guide->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Ok)->click();
        CHECK(host.scene.tiles->actors.at(1).position == QPoint(2, 3) && host.scene.tiles->actors.first().position == QPoint(5, 1));
        host.history.undo();
        CHECK(host.scene.tiles->actors.at(1).position == QPoint(1, 3));
        sample("Gem Audio");
        for (auto &preset : studio_nodes::scenePresets(GameKind::Tiles))
            if (preset.name == "Objective complete")
                host.nodeEditor->insertPreset(preset);
        auto *configuration = tool(host, "Configure · Objective complete");
        for (auto *field : configuration->findChildren<QLineEdit *>())
        {
            if (field->text() == "Objective complete!")
                field->setText("Two gems collected!");
            else if (field->text() == "1")
                field->setText("2");
        }
        for (auto *box : configuration->findChildren<QSpinBox *>())
            box->setValue(2);
        capture("configure-preset", host.toolShelf->panel);
        host.toolShelf->clearTools();
        for (auto *spin : host.playInspector->findChildren<QSpinBox *>())
            if (spin->accessibleName() == "Breakpoint")
                spin->setValue(22);
        CHECK(host.debugger.breakpoint == 22);
        PlayState state;
        state.counters["points"] = 30;
        QTimer::singleShot(100, &host, [&]
                           {
            auto *paused=host.findChild<QWidget*>("PausedInspector");
            CHECK(paused && paused->isVisible() && !QApplication::activeModalWidget());
            capture("breakpoint",host.playInspector);
            for(auto *b:paused->findChildren<QPushButton*>()) if(b->text()=="Clear breakpoint") {b->click();return;}
            CHECK(false); });
        host.debugger.stop(state, 22, "Calculate variable · points");
        CHECK(!host.debugger.breakpoint);
        host.playInspector->toggleAction()->setChecked(false);
        if (output.isEmpty())
            return;
        // Capture worked guide examples from the actual dock and sample projects.
        host.nodePanel->open();
        host.newProject(false, Starter::Exploration, root.filePath("Branch sample"));
        host.nodeEditor->showSceneRules();
        auto branch = logic::fromRules(QJsonArray{QJsonValue(QJsonArray{"pickup", "lacks", "Coin", "message", "Ready!"})});
        branch.append({logic::Action, "chime", {}, QPointF(444, 115), 1});
        canvas->append(branch);
        host.nodeEditor->locateNode(1);
        capture("node-branch", host.nodeEditor);
        host.nodeEditor->reload();
        host.setDocument(starterWorld(Starter::Tiles).rooms.first(), {}, {});
        for (const auto &preset : studio_nodes::scenePresets(GameKind::Tiles))
            if (preset.name == "Objective complete")
            {
                auto part = logic::decode(preset.data.toArray());
                for (auto &node : part)
                {
                    if (node.op == "score")
                        node.value = "2";
                    if (node.op == "message")
                        node.value = "Two gems collected!";
                }
                canvas->append(part, preset.name);
            }
        host.nodeEditor->locateNode(2);
        CHECK(canvas->visibleNodes.size() == 4);
        capture("score-preset", host.nodeEditor);
        host.nodeEditor->reload();
        canvas->append(logic::fromRules(QJsonArray{QJsonValue(QJsonArray{"start", "always", "", "message", "Welcome back!"})}), "Welcome");
        canvas->append(logic::fromRules(QJsonArray{QJsonValue(QJsonArray{"pickup", "score", "2", "finish", "Two gems found"})}), "Two gems");
        host.nodeEditor->locateNode(4);
        capture("node-editor", host.nodeEditor);
        host.nodeEditor->reload();
        sample("Beat the Clock");
        host.nodeEditor->locateNode(canvas->graph.size() - 1);
        capture("clock-nodes", host.nodeEditor);
        host.nodePanel->toggleAction()->setChecked(false);
        sample("Round Trip");
        select("route");
        tool(host, "Edit waypoints");
        host.nodePanel->toggleAction()->setChecked(false);
        capture("waypoints", host.toolShelf->panel);
        host.toolShelf->clearTools();
        host.select(0);
        host.objectNodes->click();
        for (auto *b : host.nodeEditor->findChildren<QPushButton *>())
            if (b->text() == "Start from…")
                b->click();
        auto *presets = tool(host, "Object presets");
        for (auto *tree : presets->findChildren<QTreeWidget *>())
        {
            auto items = tree->findItems("Quest giver", Qt::MatchRecursive | Qt::MatchContains);
            if (!items.isEmpty())
                tree->setCurrentItem(items.first());
        }
        host.nodePanel->toggleAction()->setChecked(false);
        capture("object-presets", host.toolShelf->panel);
        host.toolShelf->clearTools();
        host.setDocument(starterScene(), {}, {});
        for (int i = 0; i < 3; i++)
            CHECK(host.placeAsset("crate", {float(i * 2), 0, 1}));
        host.selection = {0, 1, 2};
        host.arrange(arrangement::Command::Transform);
        auto *group = tool(host, "Transform Group");
        auto spins = group->findChildren<QDoubleSpinBox *>();
        CHECK(spins.size() == 4);
        spins[1]->setValue(90);
        spins[3]->setValue(1.25);
        capture("transform-group", host.toolShelf->panel);
        spins[1]->setValue(0);
        spins[2]->setValue(45);
        spins[3]->setValue(1);
        capture("tilt-group", host.toolShelf->panel);
        group->reject();
        auto inspect = [&](QString scene, QString file)
        {
            sample(scene);
            host.playInspector->restore({{"visible", true}, {"placed", true}, {"size", QSize(480, 760)}});
            host.togglePlayAction->trigger();
            QTest::qWait(70);
            if (host.tileWorkspace)
            {
                auto *board = QApplication::focusWidget();
                CHECK(board);
                QTest::keyClick(board, Qt::Key_Return);
                for (int i = 0; i < 3; i++)
                    QTest::keyClick(board, Qt::Key_Right);
            }
            else if (scene == "Timed Gate" || scene == "Switchyard")
                QTest::keyClick(host.playView(), Qt::Key_E);
            QTest::qWait(430);
            capture(file, host.playInspector);
            host.stop->click();
            host.playInspector->toggleAction()->setChecked(false);
        };
        inspect("Switchyard", "yard-watch");
        inspect("Sky Ferry", "ferry-profile");
        inspect("Beat the Clock", "clock-inspector");
        inspect("Timed Gate", "play-inspector");
        sample("Cloud Run");
        {
            auto *panel = host.playInspector;
            panel->restore({{"visible", true}, {"placed", true}, {"size", QSize(340, 620)}});
            auto button = [panel](QString op) {
                return panel->findChild<QToolButton *>("Route_" + op);
            };
            auto *tiles = host.tileWorkspace;
            QTest::qWait(270);
            CHECK(button("record") && button("record")->isVisible() && button("record")->isEnabled());
            QTest::keyClick(button("record"), Qt::Key_Space);
            CHECK(tiles->routeActive());
            QTest::keyPress(tiles->inputTarget(), Qt::Key_Up);
            QTest::qWait(255);
            QTest::keyRelease(tiles->inputTarget(), Qt::Key_Up);
            QTest::qWait(110);
            panel->toggleAction()->setChecked(false);
            CHECK(tiles->paused());
            const int frozenMs = tiles->routeStatus()["elapsedMs"].toInt();
            QTest::qWait(75);
            CHECK(tiles->routeStatus()["elapsedMs"].toInt() == frozenMs);
            panel->open();
            host.togglePlayAction->trigger();
            QTest::qWait(110);
            button("stop")->click();
            CHECK(!tiles->routeActive());
            QTest::qWait(255);
            button("replay")->click();
            CHECK(tiles->routeReplaying());
            for(int i=0; i<100 && tiles->routeActive(); ++i) QTest::qWait(20);
            CHECK(tiles->routeStatus()["result"] == "Matched");
            QTest::qWait(255);
            button("clear")->click();
            CHECK(tiles->routeStatus()["durationMs"] == 0);
            QTest::qWait(250);
            button("restore")->click();
            CHECK(tiles->routeStatus()["durationMs"].toInt()>0);
            panel->toggleAction()->setChecked(false);
        }
        sample("Timed Gate");
        const auto &objects = host.scene.objects;
        for (int i = 0; i < objects.size(); ++i)
            if (!objects[i].event.openTarget.isNull())
            {
                editOpenTarget(&host, objects[i].event, host.scene, host.library, i, [](QUuid, int) {});
                tool(host, "Open target");
                capture("open-target", host.toolShelf->panel);
                host.toolShelf->clearTools();
                break;
            }
        host.newProject(false, Starter::Exploration, root.filePath("BeaconRun"));
        launch("Project Browser…");
        QTest::qWait(80);
        CHECK(host.roomsDock->isVisible());
        host.roomsDock->hide();
        host.buildApp(Editor::BuildTarget::Check);
        tool(host, "Build Output");
        capture("check-build", host.toolShelf->panel);
        host.toolShelf->clearTools();
        host.nodePanel->open();
        host.nodeEditor->showFlow();
        auto *flowPanel = host.nodeEditor->flowEditor;
        for (auto *b : flowPanel->findChildren<QPushButton *>())
            if (b->text() == "Title Menu Setup" && b->isVisible())
                b->click();
        CHECK(flowPanel->draft());
        for (auto v : *flowPanel->draft())
        {
            auto n = v.toObject();
            if (n["kind"] != "splash" && n["kind"] != "menu")
                continue;
            if (n["kind"] == "splash")
                n["art"] = flow::encodePicture(QImage(":/packaging/studio.png"));
            flow::editScreen(&host, n, gameDisplays[0], [](QJsonObject) {});
            capture(n["kind"] == "menu" ? "flow-menu-editor" : "flow-logo", host.toolShelf->panel);
            host.toolShelf->clearTools();
        }
        host.nodePanel->toggleAction()->setChecked(false);
        CHECK(QFile::remove(QFileInfo(host.project).dir().filePath("scenes/second.picoscene")));
        host.buildApp(Editor::BuildTarget::Check);
        CHECK(host.buildLog.contains("second.picoscene"));
        capture("package-error", host.toolShelf->panel);
        host.toolShelf->clearTools();
        author::Document doc;
        author::primitive(doc.mesh, "Box", 1, {}, 0xffff);
        doc.texture = QImage(64, 64, QImage::Format_ARGB32);
        doc.texture.fill(Qt::red);
        const auto asset = doc.compile("Painted Box", false);
        host.library.insert(asset.key(), asset);
        Scene room;
        room.objects.append(Object{asset.key(), {3, 3}});
        host.setDocument(room, {}, {});
        host.buildApp(Editor::BuildTarget::Check);
        CHECK(host.buildLog.contains("Painted Box"));
        capture("texture-build", host.toolShelf->panel);
    }

    static int checkRecordedFile(QWidget *editor, const QString &path)
    {
        for (auto *b : editor->findChildren<QPushButton *>())
            if (b->text() == "Export MIDI…")
            {
                choose(path);
                b->click();
                break;
            }
        QFile file(path);
        CHECK(file.open(QIODevice::ReadOnly));
        studio_midi::Song song;
        CHECK(song.read(file.readAll()).isEmpty() && song.tracks == 2);
        int pairs = 0, strikes = 0;
        for (const auto &event : song.events)
            if (event.track == 1 && (event.data[0] & 240) == 144 && event.data[2])
                ++strikes;
        for (const auto &n : song.notes())
            if (n.track == 1)
            {
                CHECK(n.end > n.start);
                ++pairs;
            }
        CHECK(pairs > 0 && pairs == strikes);
        return pairs;
    }

    // Only the explicit --midi-input test opens a real port. No MIDI output.
    static int keyboard(const QDir &root, const QString &port)
    {
        Editor host;
        host.resize(1200, 750);
        host.show();
        host.setDocument(starterWorld(Starter::Tiles).rooms.first(), root.filePath("Keyboard.picoscene"), {});
        host.audioPanel->open();
        host.audio->editSequence(false);
        QTest::qWait(100);
        auto *d = host.audio->findChild<QWidget *>("MidiStudio");
        CHECK(d && d->isVisible());
        auto *input = d->findChild<QComboBox *>("MidiInput");
        auto *record = d->findChild<QPushButton *>("MidiRecord");
        auto *rec = d->findChild<QLabel *>("MidiTakeStatus");
        int index = input->findText(port);
        if (index < 1)
        {
            fprintf(stderr, "Requested input unavailable.\n");
            return 2;
        }
        input->setCurrentIndex(index);
        input->activated(index);
        CHECK(input->currentIndex() == index && studio_midi::ports()["preferredInput"].toString() == port);
        d->findChild<QPushButton *>("MidiBack")->click();
        host.audio->editSequence(false);
        QTest::qWait(80);
        CHECK(input->currentText() == port);
        record->click();
        CHECK(rec->isVisible());
        fprintf(stderr, "Restored input, ready for keyboard input.\n");
        QElapsedTimer wait;
        wait.start();
        while (wait.elapsed() < 90000 && rec->text().endsWith(" 0 notes"))
            QTest::qWait(30);
        bool received = !rec->text().endsWith(" 0 notes");
        if (received)
            QTest::qWait(3500);
        record->click();
        fprintf(stderr, "%s\n", qPrintable(d->findChild<QLabel *>("MidiMonitor")->text()));
        input->setCurrentIndex(0);
        input->activated(0);
        if (!received)
            return 3;
        const int notes = checkRecordedFile(d, root.filePath("take.mid"));
        fprintf(stderr, "Reopened temporary MIDI export with %d complete notes in track 2.\n", notes);
        return 0;
    }

    static void midiOriginals(const QDir &root)
    {
        // Running status on a controller and note release makes the bytes
        // different from a fresh serialization even before quantization.
        const auto input = QByteArray::fromHex("4d546864000000060000000101e04d54726b00000013"
                                               "00b20735000b401e923c4081483c0000ff2f00");
        const auto path = root.filePath("Pulse.mid");
        CHECK(writeBytesToFile(path, input).isEmpty());
        const auto archive = root.filePath("Pulse.zip");
        QString clips[2];
        QJsonObject arrangements[2];
        auto current = [](Editor &host)
        {
            QTest::qWait(40);
            for (auto *w : host.audio->findChildren<QWidget *>("MidiStudio"))
                if (w->isVisible())
                    return dynamic_cast<studio_midi::Editor *>(w);
            return static_cast<studio_midi::Editor *>(nullptr);
        };
        {
            Editor host;
            host.resize(1200, 750);
            host.show();
            host.newProject(false, Starter::Tiles, root.filePath("Pulse"));
            host.audioPanel->open();
            for (bool fx : {false, true})
            {
                host.audio->openMidi(path, fx);
                auto *page = current(host);
                CHECK(page && host.audio->effectTab() == fx);
                auto *original = page->findChild<QPushButton *>("MidiExportOriginal");
                CHECK(original && original->isEnabled());
                const auto before = page->source();
                CHECK(before["song"].toObject()["version"] == 1);
                page->findChild<QSpinBox *>("MidiGrid")->setValue(120);
                for (auto *b : page->findChildren<QPushButton *>())
                    if (b->text() == "Quantize")
                        b->click();
                const auto edited = page->source();
                CHECK(edited != before);
                QTest::keySequence(page, QKeySequence::Undo);
                CHECK(page->source() == before);
                QTest::keySequence(page, QKeySequence::Redo);
                CHECK(page->source() == edited);
                page->findChild<QTabWidget *>("MidiPages")->setCurrentIndex(3);
                QTimer::singleShot(40, []
                                   {auto *d=qobject_cast<QFileDialog*>(QApplication::activeModalWidget());CHECK(d);d->reject(); });
                original->click();
                CHECK(page->hasEdits() && page->source() == edited);
                page->findChild<QPushButton *>("MidiPublish")->click();
                CHECK(!host.isWindowModified());
                for (const auto &row : host.scene.tiles->rules)
                {
                    const auto value = row.toArray().at(4).toString();
                    if (value.startsWith("Pulse|") && host.audio->sourceFor(value, fx) == edited)
                        clips[fx] = value;
                }
                CHECK(!clips[fx].isEmpty());
                arrangements[fx] = edited;
            }
            CHECK(GamePackage::archiveProject(archive, host.project, projectScenes(host.project)).isEmpty());
        }
        CHECK(QFile::remove(path));
        const QDir copy(root.filePath("PulseCopy"));
        const auto files = unzip(archive);
        for (auto it = files.cbegin(); it != files.cend(); ++it)
        {
            const auto dest = copy.filePath(it.key());
            CHECK(root.mkpath(QFileInfo(dest).absolutePath()));
            CHECK(writeBytesToFile(dest, it.value()).isEmpty());
        }
        Editor reopened;
        reopened.resize(920, 720);
        reopened.show();
        reopened.openDocument(copy.filePath("Pulse.picoproject"));
        reopened.audioPanel->open();
        for (bool fx : {false, true})
        {
            reopened.audio->openTrack({clips[fx], fx});
            reopened.audio->editSequence(false);
            auto *page = current(reopened);
            CHECK(page && page->source() == arrangements[fx]);
            page->findChild<QTabWidget *>("MidiPages")->setCurrentIndex(3);
            QTest::qWait(40);
            auto *original = page->findChild<QPushButton *>("MidiExportOriginal");
            CHECK(original->isVisible() && original->isEnabled() && page->rect().contains(original->mapTo(page, original->rect().bottomRight())));
            const auto folder = qEnvironmentVariable("STUDIO_AUDIO_CAPTURE");
            if (!fx && !folder.isEmpty())
                CHECK(page->grab().save(QDir(folder).filePath("midi-original.png")));
            QFile out(root.filePath(fx ? "fx-original.mid" : "music-original.mid"));
            choose(out.fileName());
            original->click();
            CHECK(out.open(QIODevice::ReadOnly) && out.readAll() == input);
        }
    }

    static void songTimeline(const QDir &root)
    {
        const QString clip = "Test|T1|500123:1:5|0,1,1,1,1,2|441:480;330:1920;660:480";
        score::Sequence sequence;
        CHECK(sequence.parse(clip).isEmpty() && sequence.loopStart == 480 && sequence.loopEnd == 8160);
        PlayState state;
        state.music = clip;
        int beats = 0, bars = 0, ended = 0;
        auto fire = [&](QString type)
        {
            if (type == "musicBeat")
                ++beats;
            if (type == "musicBar")
                ++bars;
            if (type == "musicEnd")
                ++ended;
        };
        for (int i = 1; i <= 161; ++i)
        {
            int due = (i * 500123 + 999) / 1000;
            state.advance(due - state.musicTime - 1, fire);
            CHECK(beats == i - 1);
            state.advance(1, fire);
            CHECK(beats == i && bars == i / 4 && !ended);
        }
        state.musicOnce = true;
        state.musicTime = 0;
        for (int i = 0; i < 18; ++i)
            state.advance(500, fire);
        CHECK(!ended);
        state.advance(3, fire);
        CHECK(ended == 1 && state.music.isEmpty());
        CHECK(TrackPlayer::render("Tie|T1|500123:0:2|0,1|441:1920;-441:480", 22050, 1) ==
              TrackPlayer::render("Hold|T1|500123:0:1|0|441:2400", 22050, 1));

        Editor host;
        host.resize(1200, 820);
        host.show();
        host.newProject(false, Starter::Tiles, root.filePath("SongTest"));
        host.audioPanel->open();
        auto *d = host.audio;
        d->openTrack({"Pulse|125|441,0,441,0", false});
        auto open = [&]
        {
            d->findChild<QAbstractButton *>("ArrangeClip")->click();
            QTest::qWait(50);
            auto *page = d->findChild<QWidget *>("SongTimeline");
            CHECK(page && page->isVisible());
            return page;
        };
        QWidget *page = open();
        auto press = [&](QString name)
        {
            for (auto *b : page->findChildren<QPushButton *>())
                if (b->text() == name)
                {
                    b->click();
                    return;
                }
            qFatal("Missing action %s", qPrintable(name));
        };
        auto field = [&](QString name) -> QSpinBox *
        {
            for (auto *b : page->findChildren<QSpinBox *>())
                if (b->accessibleName() == name)
                    return b;
            qFatal("Missing field");
        };
        press("Cancel");
        CHECK(!host.isWindowModified());
        page = open();
        auto *patterns = page->findChild<QListWidget *>("SongPatterns");
        auto *order = page->findChild<QListWidget *>("SongOrder");
        auto *notes = page->findChild<QListWidget *>("SongEvents");
        CHECK(notes->item(0)->text().contains("441 Hz"));
        press("Duplicate");
        submitDraft("Verse");
        bool countedUnused = false;
        for (auto *label : page->findChildren<QLabel *>())
            if (label->text().startsWith("8 / 256 events"))
                countedUnused = true;
        CHECK(countedUnused);
        press("Place");
        CHECK(patterns->count() == 2 && order->count() == 2);
        // Keep the entire pattern draft and its history across both tabs.
        d->selectTab(true);
        d->editArrangement();
        CHECK(d->arrangementActive() && !page->isVisible());
        d->selectTab(false);
        d->editArrangement();
        CHECK(page->isVisible() && order->count() == 2);
        press("Undo");
        CHECK(order->count() == 1 && patterns->count() == 2);
        press("Redo");
        CHECK(order->count() == 2);
        order->setCurrentRow(1);
        notes->selectAll();
        press("Repeat selection");
        CHECK(notes->count() == 8);
        press("Undo");
        CHECK(notes->count() == 4);
        field("Semitones")->setValue(4);
        notes->setCurrentRow(0);
        press("Arpeggio");
        CHECK(notes->count() == 6 && notes->item(0)->text().contains("40 ticks"));
        press("Undo");
        CHECK(notes->count() == 4);
        field("Snap ticks")->setValue(160);
        notes->selectAll();
        press("Quantize selection");
        CHECK(notes->item(0)->text().contains("160 ticks"));
        press("Undo");
        CHECK(notes->item(0)->text().contains("120 ticks"));
        press("Redo");
        press("Place");
        field("Loop")->setValue(2);
        press("Set loop");
        CHECK(order->item(0)->text().contains("Intro") && order->item(2)->text().contains("Loop"));
        auto pt = order->visualItemRect(order->item(0)).center();
        order->customContextMenuRequested(pt);
        QTest::qWait(30);
        auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
        CHECK(menu && order->currentRow() == 0 && patterns->currentRow() == 0);
        menu->close();
        host.activateWindow();
        order->setFocus();
        QTest::qWait(70);
        CHECK(order->hasFocus());
        QTest::keyClick(order, Qt::Key_F10, Qt::ShiftModifier);
        menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
        CHECK(menu);
        menu->close();
        order->setCurrentRow(1);
        press("Remove use");
        CHECK(order->count() == 2);
        press("Undo");
        CHECK(order->count() == 3);
        press("Remove pattern");
        CHECK(patterns->count() == 2);
        const auto output = qEnvironmentVariable("STUDIO_AUDIO_CAPTURE");
        order->setCurrentRow(2);
        press("Play here");
        press("Stop");
        QTest::qWait(40);
        if (!output.isEmpty())
            CHECK(page->grab().save(QDir(output).filePath("song-timeline.png")));
        page->findChild<QPushButton *>("PublishArrangement")->click();
        QString saved;
        for (auto row : host.scene.tiles->rules)
            if (row.toArray().at(3) == "music")
                saved = row.toArray().at(4).toString();
        CHECK(score::timed(saved) && !host.isWindowModified());
        CHECK(sequence.parse(saved).isEmpty() && sequence.first == 1 && sequence.end == 3);
        Editor copy;
        copy.resize(950, 720);
        copy.show();
        copy.openDocument(host.project);
        copy.audioPanel->open();
        copy.audio->openTrack({saved, false});
        QTest::qWait(50);
        CHECK(copy.audio->findChild<QListWidget *>("SongPatterns")->item(1)->text() == "Verse");
        auto *workspace = copy.audio;
        const QString tail = "Tail|T1|500000:0:1|0,1|0:480;330:480";
        workspace->openTrack({tail, false});
        QTest::qWait(40);
        auto active = [&](QString id) -> QPushButton *
        {
            for (auto *button : workspace->findChildren<QPushButton *>(id))
                if (button->isVisible())
                    return button;
            qFatal("Missing visible action %s", qPrintable(id));
        };
        CHECK(!active("PublishArrangement")->isEnabled());
        bool onePass = false;
        for (auto *button : workspace->findChildren<QPushButton *>())
            if (button->isVisible() && button->text() == "Play once && save")
                onePass = button->isEnabled();
        CHECK(onePass);
        QString applied;
        auto update = [&](QString clip)
        {applied=clip;return true; };
        workspace->back = [] {};
        workspace->saveScene = []
        { return true; };
        workspace->editNode({tail, false, "once", true}, update);
        QTest::qWait(40);
        CHECK(active("PublishArrangement")->isEnabled());
        workspace->finishNode();
        workspace->editNode({"Rhythm|T1|500000:0:1|0|441:480,660:480", false, "loop"}, update);
        QTest::qWait(40);
        for (auto *widget : workspace->findChildren<QWidget *>("SongTimeline"))
            if (widget->isVisible())
                page = widget;
        field("µs/beat")->setValue(567890);
        press("Set tempo");
        workspace->selectTab(false);
        CHECK(page->isVisible() && field("µs/beat")->value() == 567890);
        workspace->editSequence(false);
        QTest::qWait(40);
        CHECK(workspace->midiActive());
        workspace->findChild<QTabWidget *>("MidiPages")->setCurrentIndex(4);
        active("MidiUse")->click();
        QTest::qWait(40);
        CHECK(!workspace->midiActive() && !workspace->arrangementActive());
        CHECK(applied.isEmpty());
        active("PublishClip")->click();
        CHECK(applied.startsWith("Rhythm|") && !score::timed(applied));
        CHECK(!workspace->sourceFor(applied, false)["song"].toObject().isEmpty());
    }

    static void audioStudio(const QDir &root)
    {
        const QString saved = "36:0 · Digital Keyboard", moved = "38:0 · Digital Keyboard";
        CHECK(studio_midi::rtMidiReady({{"backend", "RtMidi"}, {"inputs", QJsonArray{}}, {"outputs", QJsonArray{}}}));
        CHECK(!studio_midi::rtMidiReady({{"backend", "RtMidi unavailable"}}));
        CHECK(!studio_midi::rtMidiReady({{"backend", "No live backend in this build"}}));
        CHECK(!studio_midi::rtMidiReady({}));
        CHECK(studio_midi::resolveInput({saved, moved}, saved) == saved);
        CHECK(studio_midi::resolveInput({moved}, saved) == moved);
        CHECK(studio_midi::resolveInput({"36:0 · Another keyboard"}, saved) == "virtual");
        CHECK(studio_midi::resolveInput({"40:0 · Digital Keyboard", moved}, saved) == "virtual");
        CHECK(studio_midi::rememberInput({saved}, moved).size() > 0);
        CHECK(studio_midi::rememberInput({saved}, saved).isEmpty());
        CHECK(studio_midi::ports()["preferredInput"] == saved);
        CHECK(studio_midi::rememberInput({}, "virtual").isEmpty());
        loadEditorAppearance();
        const auto output = qEnvironmentVariable("STUDIO_AUDIO_CAPTURE");
        auto capture = [&](QWidget *w, QString file)
        {
            if (!output.isEmpty())
                CHECK(w->grab().save(QDir(output).filePath(file + ".png")));
        };
        Editor host;
        host.resize(1200, 750);
        host.show();
        auto scene = starterWorld(Starter::Tiles).rooms.first();
        scene.tiles->sound = false;
        const auto path = root.filePath("Gem Trail.picoscene");
        host.setDocument(scene, path, {});
        host.ribbon->tabs->setCurrentIndex(SceneRibbon::Gameplay);
        QTest::qWait(70);
        auto *open = host.audioPanel->toggleAction();
        CHECK(open->isEnabled() && !open->isChecked());
        capture(&host, "audio-ribbon");
        auto *d = host.audio;
        auto wheel = [](QWidget *grid, QPoint pos, int delta, Qt::KeyboardModifiers mods = {})
        {
            QWheelEvent event(pos, grid->mapToGlobal(pos), {}, QPoint(0, delta), Qt::NoButton, mods, Qt::NoScrollPhase, false);
            QApplication::sendEvent(grid, &event);
            CHECK(event.isAccepted());
        };
        auto compose = [&](bool fx)
        {
            open->trigger();
            QTest::qWait(60);
            CHECK(!QApplication::activeModalWidget() && d->isVisible() && d->window() == &host);
            CHECK(host.tileWorkspace->isVisible() && !host.nodeEditor->isVisible());
            auto *dock = host.findChild<QDockWidget *>("Dock_AudioPanel");
            CHECK(dock && dock->isVisible() && host.dockWidgetArea(dock) == Qt::BottomDockWidgetArea);
            auto press = [d](const char *id)
            {
                auto *b = d->findChild<QAbstractButton *>(id);
                CHECK(b && b->isEnabled());
                b->click();
            };
            auto *grid = d->findChild<QWidget *>("PianoRoll");
            auto *hz = d->findChild<QSpinBox *>("Frequency");
            CHECK(grid && hz);
            auto *tabs = d->findChild<QTabBar *>("CommandTabs");
            CHECK(tabs && tabs->count() == 2);
            if (fx)
                QTest::mouseClick(tabs, Qt::LeftButton, {}, tabs->tabRect(1).center());
            CHECK(tabs->currentIndex() == int(fx));
            CHECK(d->findChild<QSpinBox *>("BPM")->isVisible() != fx);
            CHECK(d->findChild<QPushButton *>("TestFX")->isVisible() != fx);
            QTest::qWait(35);
            capture(&host, fx ? "audio-fx" : "audio-studio");
            const int pitch = hz->value();
            if (!fx)
            {
                const double w = (grid->width() - 65) / 16.;
                const int rows = qBound(12, (grid->height() - 23) / 15, 17);
                const double h = double(grid->height() - 23) / rows;
                const int y = grid->height() - qRound((1.5 + (rows - 12) / 2) * h);
                auto edge = [&](int step)
                { return QPoint(65 + qRound(step * w) - 4, y); };
                auto value = [&](int step)
                {
                    QTest::mouseClick(grid, Qt::LeftButton, {}, QPoint(65 + qRound((step + .5) * w), 10));
                    return hz->value();
                };
                CHECK(value(1) == 0);
                wheel(grid, grid->rect().center(), 60);
                CHECK(value(0) == pitch);
                wheel(grid, grid->rect().center(), 60);
                CHECK(value(0) == 0);
                wheel(grid, grid->rect().center(), 120, Qt::ShiftModifier);
                CHECK(value(0) == pitch);
                QTest::keyClick(grid, Qt::Key_Home);
                QTest::mousePress(grid, Qt::LeftButton, {}, edge(1));
                QTest::mouseRelease(grid, Qt::LeftButton, {}, edge(2));
                CHECK(value(1) == pitch);
                QTest::mousePress(grid, Qt::LeftButton, {}, edge(2));
                QTest::mouseRelease(grid, Qt::LeftButton, {}, edge(1));
                CHECK(value(1) == 0);
                press("UndoClip");
                CHECK(value(1) == pitch);
                press("UndoClip");
                CHECK(value(1) == 0 && value(0) == pitch);
            }
            press("ClearClip");
            CHECK(!hz->value());
            QTest::mouseClick(grid, Qt::LeftButton, {}, QPoint(75, grid->height() / 2));
            CHECK(hz->value() >= 40);
            QTest::keyClick(grid, Qt::Key_Delete);
            CHECK(!hz->value());
            grid->setFocus();
            QTest::keySequence(grid, QKeySequence::Undo);
            CHECK(hz->value());
            press("UndoClip");
            CHECK(!hz->value());
            press("UndoClip");
            CHECK(hz->value() == pitch);
            if (!fx)
            {
                press("play");
                QTest::qWait(45);
                press("TestFX");
                QTest::qWait(755);
                press("StopClip");
                press("SaveTrack");
                auto *bpm = d->findChild<QSpinBox *>("BPM");
                auto *ms = d->findChild<QSpinBox *>("StepMs");
                CHECK(bpm && ms);
                bpm->setValue(100);
                CHECK(ms->value() == 150);
                press("UndoClip");
                CHECK(ms->value() == 125);
                QTest::keyClick(grid, Qt::Key_Right, Qt::ShiftModifier);
                QTest::keySequence(grid, QKeySequence::Copy);
                QTest::keyClick(grid, Qt::Key_Right);
                QTest::keySequence(grid, QKeySequence::Paste);
                CHECK(hz->value() == 0);
                press("UndoClip");
            }
            press("Main");
            CHECK(host.nodeEditor->isVisible() && !d->isVisible());
            CHECK(host.nodeEditor->apply());
        };
        compose(false);
        compose(true);
        CHECK(host.save(false));
        Scene loaded;
        CHECK(readSceneFile(path, host.library, loaded).isEmpty());
        const auto rules = loaded.tiles->rules;
        CHECK(rules.size() == 2);
        const auto music = rules[0].toArray(), effect = rules[1].toArray();
        CHECK(music[0] == "start" && music[3] == "music" && music[4].toString().startsWith("Firefly|125|262,"));
        CHECK(effect[0] == "pickup" && effect[3] == "sound" && effect[4].toString().startsWith("Crystal|60|392,"));
        host.togglePlayAction->trigger();
        QTest::qWait(50);
        auto *board = QApplication::focusWidget();
        CHECK(board);
        QTest::keyClick(board, Qt::Key_Return);
        auto *state = host.tileWorkspace->liveState();
        CHECK(state && state->music == music[4].toString());
        for (int i = 0; i < 3; i++)
            QTest::keyClick(board, Qt::Key_Right);
        CHECK(state->effect == effect[4].toString() && state->effectSerial == 1);
        CHECK(host.tileWorkspace->inspectPlay().contains("Score 1"));
        PlayState traced = *state;
        host.stop->click();
        const auto wave = audio_studio::wav(music[4].toString());
        CHECK(wave.startsWith("RIFF") && wave.size() == 44 + 22050 * 4);
        CHECK(audio_studio::wav("invalid").isEmpty());
        // A node edit has a separate working copy and returns to the graph.
        host.nodePanel->open();
        host.nodeEditor->showSceneRules();
        studio_nodes::Canvas *canvas = nullptr;
        for (auto *w : host.nodeEditor->findChildren<QWidget *>())
            if (auto *c = dynamic_cast<studio_nodes::Canvas *>(w); c && !c->eventTools)
                canvas = c;
        CHECK(canvas);
        int index = 0;
        while (index < canvas->graph.size() && canvas->graph[index].op != "music")
            ++index;
        CHECK(index < canvas->graph.size());
        host.nodeEditor->setLiveUpdates(false);
        host.nodeEditor->showLibrary();
        auto *tree = canvas->library->list;
        auto coin = tree->findItems("Coin", Qt::MatchExactly | Qt::MatchRecursive);
        CHECK(!coin.isEmpty());
        auto *clip = canvas->library->entry(coin.last());
        CHECK(clip && clip->clip());
        const auto initial = canvas->graph;
        const auto originalSize = host.size();
        host.resize(1200, 950);
        QTest::qWait(50);
        for (auto *dock : host.findChildren<QDockWidget *>())
            if (host.nodePanel->ownsDock(dock))
                host.resizeDocks({dock}, {510}, Qt::Vertical);
        QTest::qWait(70);
        auto &g = canvas->graph;
        int fx = 0;
        while (fx < g.size() && g[fx].op != "sound")
            ++fx;
        CHECK(fx < g.size());
        canvas->frameAll();
        CHECK(canvas->shown(index) && canvas->shown(fx));
        host.nodeEditor->trace(0, &traced);
        CHECK(canvas->live.value(index) == "Looping" && canvas->live.value(fx) == QString::number(traced.effectLeft) + " ms left");
        traced.musicPaused = true;
        traced.effectLeft = 0;
        host.nodeEditor->trace(0, &traced);
        CHECK(canvas->live.value(index) == "Paused" && canvas->live.value(fx) == "Idle");
        host.nodeEditor->trace(0);
        CHECK(canvas->live.isEmpty());
        const auto camera = studio_nodes::Canvas::Camera{.75, g[fx].pos + QPointF(-112, 68)};
        canvas->restore(camera);
        auto pixel = [&](QPointF world)
        { return canvas->rect().center() + ((world - camera.center) * camera.scale).toPoint(); };
        auto *choice = host.nodeEditor->findChild<QComboBox *>("NodeValueChoices");
        auto *advanced = host.nodeEditor->findChild<QCheckBox *>("AdvancedNodeValue");
        CHECK(choice && advanced);
        canvas->selected = {index};
        canvas->refresh();
        CHECK(choice->isVisible() && choice->currentText() == "Firefly" && !advanced->isChecked());
        CHECK(choice->findText("Coin") < 0 && choice->findText("Meadow") >= 0);
        QLineEdit *raw = nullptr;
        for (auto *line : host.nodeEditor->findChildren<QLineEdit *>())
            if (line->accessibleName() == "Value" && line->text() == g[index].value)
                raw = line;
        CHECK(raw && !raw->isVisible());
        advanced->click();
        CHECK(raw->isVisible());
        advanced->click();
        CHECK(!raw->isVisible());
        QTest::qWait(40);
        capture(&host, "named-clips");
        auto *removeNode = host.nodeEditor->findChild<QPushButton *>("RemoveNode");
        CHECK(removeNode && removeNode->isEnabled());
        QTest::keyClick(canvas, Qt::Key_X, Qt::ControlModifier);
        CHECK(logic::encode(g) == logic::encode(initial));
        removeNode->click();
        QJsonArray left;
        CHECK(logic::compile(g, canvas->catalog.kind, left).isEmpty() && left.size() == 1);
        CHECK(left.first().toArray().at(3) == "sound");
        canvas->history(true);
        CHECK(logic::encode(g) == logic::encode(initial));
        canvas->selected = {index};
        canvas->refresh();
        canvas->restore(camera);
        choice->setFocus();
        QTest::keyClick(choice, Qt::Key_F10, Qt::ShiftModifier);
        auto *choiceMenu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
        CHECK(choiceMenu && choiceMenu->actions().first()->text() == "Open Audio Studio");
        QTest::keyClick(choiceMenu, Qt::Key_Escape);
        CHECK(logic::encode(g) == logic::encode(initial));
        choice->customContextMenuRequested(choice->rect().center());
        choiceMenu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
        CHECK(choiceMenu);
        QTest::mouseClick(choiceMenu, Qt::LeftButton, {}, choiceMenu->actionGeometry(choiceMenu->actions().first()).center());
        CHECK(d->isVisible() && d->findChild<QLineEdit *>("TrackName")->text() == "Firefly");
        d->findChild<QPushButton *>("CancelNode")->click();
        CHECK(logic::encode(g) == logic::encode(initial));
        canvas->frameAll();
        canvas->restore(camera);
        const auto fxPoint = pixel(g[fx].pos + studio_nodes::valueBox.center());
        QTest::mouseClick(canvas, Qt::LeftButton, {}, fxPoint);
        auto *clipMenu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
        CHECK(clipMenu && canvas->current() == fx && choice->currentText() == "Crystal");
        CHECK(choice->findText("Coin") >= 0 && choice->findText("Firefly") < 0);
        QTest::keyClick(clipMenu, Qt::Key_Escape);
        CHECK(logic::encode(g) == logic::encode(initial));
        QTest::mouseClick(canvas, Qt::LeftButton, {}, fxPoint);
        clipMenu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
        CHECK(clipMenu);
        auto *find = clipMenu->findChild<QLineEdit *>();
        CHECK(find);
        find->setText("Coin");
        QTest::keyClick(find, Qt::Key_Return);
        CHECK(g[fx].value.startsWith("Coin|") && g[index].value == initial[index].value);
        canvas->history(true);
        CHECK(logic::encode(g) == logic::encode(initial));
        canvas->selected = {index};
        canvas->refresh();
        choice->setCurrentIndex(choice->findText("Meadow"));
        choice->activated(choice->currentIndex());
        CHECK(g[index].value.startsWith("Meadow|") && g[fx].value == initial[fx].value);
        canvas->history(true);
        CHECK(logic::encode(g) == logic::encode(initial));
        // Undo focuses one rule. The drag tests below deliberately span two rules.
        canvas->frameAll();
        canvas->restore(camera);
        auto drop = [&](QPoint pos, bool isFX)
        {
            audio_studio::ClipDrag data({"Coin|80|784,1047", isFX});
#if QT_VERSION >= QT_VERSION_CHECK(6, 12, 0)
            QDragEnterEvent enter(QPointF(pos), Qt::CopyAction, &data, Qt::LeftButton, {});
#else
            QDragEnterEvent enter(pos, Qt::CopyAction, &data, Qt::LeftButton, {});
#endif
            QApplication::sendEvent(canvas, &enter);
            CHECK(enter.isAccepted());
#if QT_VERSION >= QT_VERSION_CHECK(6, 12, 0)
            QDragMoveEvent move(QPointF(pos), Qt::CopyAction, &data, Qt::LeftButton, {});
#else
            QDragMoveEvent move(pos, Qt::CopyAction, &data, Qt::LeftButton, {});
#endif
            QApplication::sendEvent(canvas, &move);
            CHECK(showsGuide(canvas, move.isAccepted() ? canvas_feedback::target : canvas_feedback::blocked));
            QDropEvent e(pos, Qt::CopyAction, &data, Qt::LeftButton, {});
            QApplication::sendEvent(canvas, &e);
            CHECK(move.isAccepted() == e.isAccepted());
            return e.isAccepted();
        };
        auto center = [&](int i)
        { return pixel(g[i].pos + QPointF(83, 45)); };
        CHECK(!drop(center(index), true) && logic::encode(g) == logic::encode(initial));
        CHECK(drop(center(g[fx].input), true));
        const int added = g.size() - 1;
        CHECK(g.size() == initial.size() + 1 && g.last().op == "sound" && g.last().input == g[fx].input);
        canvas->restore(camera);
        auto start = pixel(canvas->valueSocket(fx));
        CHECK(canvas->rect().contains(start) && canvas->rect().contains(center(added)));
        QTest::mousePress(canvas, Qt::LeftButton, {}, start);
        QTest::mouseRelease(canvas, Qt::LeftButton, {}, center(index));
        CHECK(g[fx].sharedValue.isNull());
        QTest::mousePress(canvas, Qt::LeftButton, {}, start);
        QTest::mouseRelease(canvas, Qt::LeftButton, {}, center(added));
        CHECK(!g[fx].sharedValue.isNull() && g[added].sharedValue == g[fx].sharedValue && g[added].value == g[fx].value);
        canvas->restore(camera);
        QTest::qWait(40);
        canvas->restore(studio_nodes::Canvas::Camera{.94, g[fx].pos + QPointF(-120, 105)});
        capture(&host, "shared-fx");
        canvas->restore(camera);
        CHECK(drop(center(added), true) && g[fx].value.startsWith("Coin|"));
        canvas->restore(camera);
        QTest::mouseClick(canvas, Qt::RightButton, {}, pixel(canvas->valueSocket(added)));
        CHECK(g[added].sharedValue.isNull());
        canvas->history(true);
        CHECK(!g[added].sharedValue.isNull());
        host.nodeEditor->reload();
        CHECK(logic::encode(g) == logic::encode(initial));
        host.resize(originalSize);
        QTest::qWait(60);
        canvas->selected = {index};
        canvas->refresh();
        auto *design = host.nodeEditor->findChild<QPushButton *>("DesignNode");
        CHECK(design && design->text() == "Audio Studio…");
        canvas->openBranch(index);
        canvas->selected = {index - 1};
        canvas->refresh();
        QTest::qWait(50);
        auto chooseStudio = [&]
        {
            auto *pie = host.findChild<QWidget *>("CanvasPie");
            CHECK(pie && pie->isVisible());
            for (auto *b : pie->findChildren<QPushButton *>())
                if (b->text() == "Open Audio Studio")
                {
                    if (!QFileInfo::exists(QDir(output).filePath("node-audio-menu.png")))
                        capture(&host, "node-audio-menu");
                    b->click();
                    return;
                }
            qFatal("Missing direct audio editor");
        };
        QTimer::singleShot(50, &host, chooseStudio);
        canvas->restore(studio_nodes::Canvas::Camera{.85, canvas->graph[index].pos + QPointF(-90, 38)});
        QTest::mouseClick(canvas, Qt::RightButton, {}, canvas->rect().center() + QPoint(130, -20));
        QTest::qWait(50);
        auto *name = d->findChild<QLineEdit *>("TrackName");
        auto *use = d->findChild<QPushButton *>("Main");
        CHECK(d->isVisible() && name->text() == "Firefly" && use->text() == "Use track");
        d->findChild<QAbstractButton *>("MidiEditor")->click();
        QTest::qWait(70);
        {
            auto *dialog = d->findChild<QWidget *>("MidiStudio");
            CHECK(dialog && dialog->isVisible() && !dialog->isWindow() && !QApplication::activeModalWidget());
            auto *record = dialog->findChild<QPushButton *>("MidiRecord");
            auto *tracks = dialog->findChild<QComboBox *>("MidiTrack");
            CHECK(record && tracks && tracks->count() == 2);
            capture(&host, "midi-studio");
            capture(dialog, "midi-content");
            auto *timeline = dialog->findChild<QWidget *>("MidiTimeline");
            auto *base = dialog->findChild<QSpinBox *>("MidiBase");
            auto *events = dialog->findChild<QTableWidget *>("MidiEvents");
            CHECK(timeline && base && events);
            const int tick = dialog->findChild<QSpinBox *>("MidiGrid")->value();
            const int visibleRows = qBound(8, (timeline->height() - 18) / 11, 16);
            const int noteHeight = qRound(double(timeline->height() - 18) / visibleRows);
            const double cell = (timeline->width() - 42) / 32.;
            const int cy = 18 + qRound((base->value() + visibleRows - 1 - 60 + .5) * (timeline->height() - 18) / visibleRows);
            auto drag = [&](QPoint start, QPoint delta, Qt::MouseButton button = Qt::LeftButton)
            {
                QTest::mousePress(timeline, button, {}, start);
                QTest::mouseMove(timeline, start + delta);
                QTest::mouseRelease(timeline, button, {}, start + delta);
            };
            auto at = [&](int n)
            { return QPoint(42 + qRound(n * cell) - 4, cy); };
            auto release = [&]
            {
                for (int i = 0; i < events->rowCount(); ++i)
                    if (events->item(i, 4)->text().startsWith("80 3c"))
                        return events->item(i, 1)->text().toInt();
                return -1;
            };
            CHECK(release() == tick);
            drag(at(1), {qRound(cell), 0});
            CHECK(release() == 2 * tick);
            drag(at(2), {-qRound(cell), 0});
            CHECK(release() == tick);
            drag({42 + qRound(cell / 2), cy}, {qRound(cell), -noteHeight});
            CHECK(release() > tick);
            CHECK(!events->findItems("90 3d 64", Qt::MatchExactly).isEmpty());
            QTest::keySequence(timeline, QKeySequence::Undo);
            CHECK(release() == tick);
            QTest::mousePress(timeline, Qt::LeftButton, {}, at(1));
            QTest::mouseMove(timeline, at(2));
            QTest::keyClick(timeline, Qt::Key_Escape);
            QTest::mouseRelease(timeline, Qt::LeftButton, {}, at(2));
            CHECK(release() == tick && dialog->isVisible());
            const int low = base->value();
            wheel(timeline, at(1), 120, Qt::AltModifier);
            CHECK(base->value() == low + 2);
            wheel(timeline, at(1), -120, Qt::AltModifier);
            wheel(timeline, at(1), 480);
            CHECK(base->value() == low);
            drag(at(2), {qRound(2 * cell), 0});
            CHECK(release() == 2 * tick);
            QTest::keySequence(timeline, QKeySequence::Undo);
            QTest::keyClick(timeline, Qt::Key_Home);
            CHECK(release() == tick);
            QContextMenuEvent noteMenu(QContextMenuEvent::Mouse, at(1), timeline->mapToGlobal(at(1)));
            QApplication::sendEvent(timeline, &noteMenu);
            auto editRelease = [&](bool apply)
            {
                auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
                CHECK(menu && menu->actions().size() == 3 && menu->actions()[1]->text() == "Edit note end…");
                CHECK(menu->actions().last()->text() == "Delete Note");
                menu->hide();
                menu->actions()[1]->trigger();
                QTest::qWait(50);
                {
                    auto *editor = visibleTool("MidiEvent");
                    CHECK(editor && editor->windowTitle() == "Edit MIDI event");
                    auto spins = editor->findChildren<QSpinBox *>();
                    CHECK(spins.size() == 2 && spins.last()->value() == tick);
                    spins.last()->setValue(tick + 1);
                    editor->findChild<QDialogButtonBox *>()->button(apply ? QDialogButtonBox::Apply : QDialogButtonBox::Cancel)->click();
                }
            };
            editRelease(false);
            CHECK(release() == tick);
            timeline->setFocus();
            QTest::keyClick(timeline, Qt::Key_F10, Qt::ShiftModifier);
            editRelease(true);
            CHECK(release() == tick + 1);
            QTest::keySequence(timeline, QKeySequence::Undo);
            CHECK(release() == tick);
            const int countBefore = events->rowCount();
            QTest::qWait(70);
            // The Tools tab can change the width of the piano roll. Recompute
            // the first note hit position after returning to the canvas.
            const int visible = qBound(8, (timeline->height() - 18) / 11, 16);
            const QPoint hit(42 + qRound((timeline->width() - 42) / 64.),
                             18 + qRound((base->value() + visible - 1 - 60 + .5) * (timeline->height() - 18) / visible));
            QContextMenuEvent removeAt(QContextMenuEvent::Mouse, hit, timeline->mapToGlobal(hit));
            QApplication::sendEvent(timeline, &removeAt);
            auto *removeMenu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
            CHECK(removeMenu);
            removeMenu->hide();
            removeMenu->actions().last()->trigger();
            // Firefly repeats this pitch later. Only the first pair is gone.
            CHECK(events->rowCount() == countBefore - 2);
            CHECK(release() != tick);
            QTest::keySequence(timeline, QKeySequence::Undo);
            CHECK(release() == tick);
            drag(at(3), {-qRound(cell), noteHeight}, Qt::MiddleButton);
            CHECK(base->value() == low + 1 && release() == tick);
            drag(at(2), {qRound(cell), -noteHeight}, Qt::MiddleButton);
            CHECK(base->value() == low);
            QTest::keySequence(timeline, QKeySequence::Undo);
            CHECK(release() == tick * 2);
            QTest::keySequence(timeline, QKeySequence::Undo);
            CHECK(release() == tick);
            const auto priorSize = host.size();
            host.resize(680, 720);
            QTest::qWait(50);
            capture(&host, "midi-narrow");
            host.resize(priorSize);
            QTest::qWait(40);
            auto *pages = dialog->findChild<QTabWidget *>("MidiPages");
            CHECK(pages && pages->count() == 6);
            pages->setCurrentIndex(1);
            QTest::qWait(30);
            const int count = events->rowCount();
            for (bool apply : {false, true})
            {
                dialog->findChild<QPushButton *>("MidiDrums")->click();
                QTest::qWait(50);
                {
                    auto *grid = visibleTool("DrumGrid");
                    CHECK(grid && grid->objectName() == "DrumGrid");
                    auto *cells = grid->findChild<QTableWidget *>("DrumSteps");
                    cells->setCurrentCell(0, 0);
                    QTest::keyClick(cells, Qt::Key_Space);
                    CHECK(cells->item(0, 0)->checkState() == Qt::Checked);
                    capture(grid, "drum-grid");
                    grid->findChild<QDialogButtonBox *>()->button(apply ? QDialogButtonBox::Apply : QDialogButtonBox::Cancel)->click();
                }
                CHECK(events->rowCount() == count + (apply ? 2 : 0));
            }
            QTest::keySequence(timeline, QKeySequence::Undo);
            CHECK(events->rowCount() == count);
            dialog->findChild<QPushButton *>("MidiRange")->click();
            auto *range = visibleTool("NoteRange");
            range->findChild<QSpinBox *>("transpose")->setValue(3);
            QTest::keySequence(timeline, QKeySequence::Redo);
            CHECK(events->rowCount() == count + 2);
            range->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Apply)->click();
            CHECK(range->isVisible() && events->rowCount() == count + 2);
            range->reject();
            QTest::keySequence(timeline, QKeySequence::Undo);
            CHECK(events->rowCount() == count);
            dialog->findChild<QPushButton *>("MidiLane")->click();
            QTest::qWait(50);
            {
                auto *lane = visibleTool("ControllerLane");
                CHECK(lane && lane->objectName() == "ControllerLane");
                lane->findChild<QComboBox *>("LaneControl")->setCurrentIndex(12);
                lane->findChild<QSpinBox *>("LaneFrom")->setValue(12);
                lane->findChild<QSpinBox *>("LaneTo")->setValue(120);
                capture(lane, "controller-lane");
                lane->findChild<QPushButton *>("LaneApply")->click();
            }
            CHECK(events->rowCount() == count + 9);
            int point = -1;
            for (int j = 0; j < events->rowCount(); ++j)
                if (events->item(j, 3)->text().endsWith("CC 11 = 120"))
                    point = j;
            CHECK(point >= 0);
            events->setCurrentCell(0, 0);
            events->scrollToItem(events->item(point, 3));
            events->customContextMenuRequested(events->visualItemRect(events->item(point, 3)).center());
            auto *popup = qobject_cast<QMenu *>(QApplication::activePopupWidget());
            CHECK(popup && events->currentRow() == point && popup->actions().last()->text() == "Open controller lane…");
            popup->hide();
            popup->actions().last()->trigger();
            QTest::qWait(50);
            {
                auto *lane = visibleTool("ControllerLane");
                CHECK(lane && lane->objectName() == "ControllerLane");
                CHECK(lane->findChild<QComboBox *>("LaneControl")->currentData().toInt() == 11);
                CHECK(lane->findChild<QSpinBox *>("LaneFrom")->value() == 120);
                lane->findChild<QSpinBox *>("LaneFrom")->setValue(77);
                lane->reject();
            }
            CHECK(events->item(point, 3)->text().endsWith("CC 11 = 120"));
            for (auto *b : dialog->findChildren<QPushButton *>())
                if (b->text() == "Undo")
                {
                    b->click();
                    break;
                }
            CHECK(events->rowCount() == count);
            pages->setCurrentIndex(0);
            auto *rec = dialog->findChild<QLabel *>("MidiTakeStatus");
            auto *monitor = dialog->findChild<QLabel *>("MidiMonitor");
            CHECK(rec && !rec->isVisible());
            record->click();
            CHECK(rec->isVisible() && rec->text().endsWith("0 notes"));
            record->click();
            CHECK(tracks->count() == 2 && monitor->text().startsWith("No MIDI events"));
            record->click();
            QTest::qWait(140);
            for (auto *key : dialog->findChildren<QPushButton *>())
                if (key->text() == "C4")
                {
                    QTest::mousePress(key, Qt::LeftButton);
                    CHECK(monitor->text().contains("velocity 100") && key->property("held").toBool());
                    CHECK(rec->text().endsWith("1 note"));
                    auto start = rec->text();
                    auto before = timeline->grab().toImage();
                    QTest::qWait(330);
                    CHECK(rec->text() != start && before != timeline->grab().toImage());
                    capture(&host, "midi-recording");
                    QTest::mouseRelease(key, Qt::LeftButton);
                    CHECK(!key->property("held").toBool());
                }
            record->click();
            CHECK(!rec->isVisible() && monitor->text().contains("2 events"));
            CHECK(tracks->count() == 3 && tracks->currentIndex() == 2);
            CHECK(events->rowCount() == 2 && events->item(0, 0)->text() == "2");
            CHECK(checkRecordedFile(dialog, root.filePath("recorded.mid")) == 1);
            host.audioPanel->toggleAction()->setChecked(false);
            QTest::qWait(30);
            host.audioPanel->open();
            QTest::qWait(35);
            CHECK(dialog->isVisible() && tracks->count() == 3);
            QTest::keySequence(timeline, QKeySequence::Undo);
            CHECK(tracks->count() == 2);
            QTest::keySequence(timeline, QKeySequence::Redo);
            CHECK(tracks->count() == 3);
            auto *learn = dialog->findChild<QComboBox *>("MidiLearn");
            CHECK(learn);
            learn->setCurrentIndex(3);
            for (auto *key : dialog->findChildren<QPushButton *>())
                if (key->text() == "D4")
                {
                    key->click();
                    CHECK(learn->currentIndex() == 0 && record->text() == "Record");
                    key->click();
                    CHECK(record->text() == "End take");
                    key->click();
                    CHECK(record->text() == "Record");
                }
            learn->activated(5);
            auto buttonByText = [&](QString label) -> QAbstractButton *
            {
                for (auto *b : dialog->findChildren<QAbstractButton *>())
                    if (b->text() == label)
                        return b;
                qFatal("Missing recorder command");
            };
            auto *clock = buttonByText("Record clock");
            clock->click();
            record->click();
            CHECK(rec->text().contains("Waiting for clock"));
            buttonByText("C4")->click();
            record->click();
            CHECK(tracks->count() == 3 && monitor->text().startsWith("No MIDI events"));
            clock->click();
            auto *first = buttonByText("First note");
            first->click();
            record->click();
            CHECK(rec->text().contains("Waiting for note"));
            buttonByText("C4")->click();
            record->click();
            CHECK(tracks->count() == 4 && events->rowCount() == 2);
            CHECK(events->item(0, 1)->text() == "0" && events->item(1, 1)->text().toInt() > 0);
            buttonByText("Quantize")->click();
            CHECK(events->item(1, 1)->text().toInt() >= tick);
            pages->setCurrentIndex(5);
            QTest::qWait(35);
            capture(&host, "midi-options");
            auto *mode = dialog->findChild<QComboBox *>("MidiMode");
            mode->setCurrentIndex(1);
            record->click();
            buttonByText("C4")->click();
            record->click();
            CHECK(tracks->count() == 4 && events->rowCount() == 4);
            mode->setCurrentIndex(2);
            record->click();
            buttonByText("C4")->click();
            record->click();
            CHECK(tracks->count() == 4 && events->rowCount() == 2);
            pages->setCurrentIndex(0);
            const int recorded = tracks->count();
            dialog->findChild<QPushButton *>("MidiBack")->click();
            CHECK(!dialog->isVisible() && !d->midiActive());
            name->setText("Renamed");
            d->editSequence(false);
            CHECK(dialog->isVisible() && tracks->count() == recorded);
            dialog->findChild<QPushButton *>("MidiBack")->click();
            name->setText("Firefly");
            d->editSequence(false);
            pages->setCurrentIndex(4);
            for (bool discard : {false, true})
            {
                QTimer::singleShot(40, dialog, [discard]
                                   {
                    auto *ask=qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
                    CHECK(ask && ask->defaultButton()==ask->button(QMessageBox::Cancel));
                    ask->button(discard?QMessageBox::Discard:QMessageBox::Cancel)->click(); });
                dialog->findChild<QPushButton *>("MidiCancel")->click();
                CHECK(d->midiActive() != discard);
            }
            CHECK(!d->midiActive() && name->text() == "Firefly");
            QTest::qWait(15);
            d->editSequence(false);
            auto *fresh = d->findChild<QWidget *>("MidiStudio");
            CHECK(fresh && fresh->isVisible() && fresh->findChild<QComboBox *>("MidiTrack")->count() == 2);
            fresh->findChild<QPushButton *>("MidiRecover")->click();
            CHECK(fresh->findChild<QComboBox *>("MidiTrack")->count() == recorded);
            QTest::keySequence(fresh, QKeySequence::Undo);
            CHECK(fresh->findChild<QComboBox *>("MidiTrack")->count() == 2);
            fresh->findChild<QPushButton *>("MidiUse")->click();
            CHECK(!d->midiActive());
        }
        CHECK(name->text() == "Firefly");
        auto *list = d->findChild<QListWidget *>("TrackLibrary");
        auto chooseMeadow = [list]
        { list->itemClicked(list->findItems("Meadow", Qt::MatchExactly).first()); };
        chooseMeadow();
        QTest::qWait(45);
        capture(&host, "track-manager");
        d->findChild<QPushButton *>("CancelNode")->click();
        CHECK(canvas->graph[index].value == music[4].toString() && host.nodeEditor->isVisible());
        canvas->setFocus();
        QTimer::singleShot(50, &host, chooseStudio);
        QTest::keyClick(canvas, Qt::Key_Menu);
        chooseMeadow();
        use->click();
        const QString old = "Meadow|180|392,494,587,0,494,440,392,0";
        CHECK(canvas->graph[index].value == old && host.nodeEditor->isVisible());
        design->click();
        CHECK(name->text() == "Meadow");
        canvas->graph[index].value = music[4].toString();
        use->click();
        CHECK(d->isVisible() && canvas->graph[index].value == music[4].toString());
        d->findChild<QPushButton *>("CancelNode")->click();
        open->trigger();
        auto *tabs = d->findChild<QTabBar *>("CommandTabs");
        CHECK(tabs->currentIndex() == 1 && name->text() == "Crystal");
        tabs->setCurrentIndex(0);
        CHECK(name->text() == "Firefly");
        auto *ms = d->findChild<QSpinBox *>("StepMs");
        ms->setValue(170);
        open->trigger();
        CHECK(!d->isVisible());
        open->trigger();
        CHECK(ms->value() == 170);
        // Exercise the same palette path as Editor Settings in the isolated test profile.
        host.resize(1100, 720);
        for (QString theme : {"Graphite", "Forest", "Parchment", "Mist"})
        {
            editor_themes::preview(theme);
            CHECK(d->styleSheet().isEmpty());
            auto *grid = d->findChild<QWidget *>("PianoRoll");
            CHECK(grid && grid->palette().highlight() == qApp->palette().highlight());
            for (int i = 0; i < 2; ++i)
            {
                tabs->setCurrentIndex(i);
                QTest::qWait(25);
                capture(&host, theme + (i ? "-fx" : "-music"));
                if (!QTest::qWaitFor([&]{return host.height() == 720 && d->width() <= 1100;}, 1000))
                    qFatal("Audio layout at 1100x720: host %dx%d, audio %dx%d, minimum %dx%d",
                           host.width(),host.height(),d->width(),d->height(),host.minimumWidth(),host.minimumHeight());
                CHECK(d->visibleRegion().contains(use->mapTo(d, use->rect().bottomRight())));
                CHECK(grid->width() > d->width() / 2);
            }
        }
        loadEditorAppearance();
        host.resize(1320, 880);
        host.setDocument(starterWorld(Starter::Arena).rooms.first(), {}, {});
        QTest::qWait(70);
        CHECK(d->isVisible() && use->text() == "Add on hit" && host.previewDock->isVisible());
        capture(&host, "arena-audio");
        tabs->setCurrentIndex(0);
        CHECK(ms->value() == 125 && !d->findChild<QPushButton *>("UndoClip")->isEnabled());
        d->findChild<QPushButton *>("NewClip")->click();
        CHECK(!use->isEnabled() && !d->findChild<QPushButton *>("PublishClip")->isEnabled());
        d->findChild<QPushButton *>("UndoClip")->click();
        CHECK(use->isEnabled());
        // Row shortcuts must target Meadow even when Firefly is selected.
        const auto meadow = list->findItems("Meadow", Qt::MatchExactly).first();
        list->scrollToItem(meadow);
        list->customContextMenuRequested(list->visualItemRect(meadow).center());
        auto *audioMenu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
        CHECK(audioMenu && list->currentItem() == meadow && name->text() == "Firefly");
        choosePopup("Preview");
        CHECK(name->text() == "Firefly" && !d->findChild<QPushButton *>("UndoClip")->isEnabled());
        d->stop();
        list->setFocus();
        QTest::keyClick(list, Qt::Key_F10, Qt::ShiftModifier);
        audioMenu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
        CHECK(audioMenu);
        auto *openMidi = audioMenu->actions().at(1);
        CHECK(openMidi->text() == "Open MIDI editor");
        QTest::mouseClick(audioMenu, Qt::LeftButton, {}, audioMenu->actionGeometry(openMidi).center());
        CHECK(d->midiActive() && name->text() == "Meadow");
        CHECK(d->findChild<QSpinBox *>("MidiGrid")->value() == 180);
        d->findChild<QPushButton *>("MidiBack")->click();
        auto *grid = d->findChild<QWidget *>("PianoRoll");
        grid->setFocus();
        QTest::keyClick(grid, Qt::Key_Escape);
        CHECK(!d->isVisible());

        // Open a library clip from a different selected row, without inserting a rule.
        host.nodePanel->open();
        host.nodeEditor->showLibrary();
        canvas->library->search->setText("Coin");
        QTest::qWait(70);
        coin = tree->findItems("Coin", Qt::MatchExactly | Qt::MatchRecursive);
        CHECK(!coin.isEmpty());
        auto *item = coin.last();
        tree->setCurrentItem(item->parent());
        tree->scrollToItem(item);
        const auto beforeOpen = logic::encode(g);
        const auto point = tree->visualItemRect(item).center();
        CHECK(tree->itemAt(point) == item);
        tree->customContextMenuRequested(point);
        auto *popup = qobject_cast<QMenu *>(QApplication::activePopupWidget());
        CHECK(popup && tree->currentItem() == item);
        auto *openClip = popup->actions().first();
        CHECK(openClip->text() == "Open Audio Studio");
        QTest::mouseClick(popup, Qt::LeftButton, {}, popup->actionGeometry(openClip).center());
        CHECK(d->isVisible() && tabs->currentIndex() == 1 && name->text() == "Coin");
        CHECK(logic::encode(g) == beforeOpen);
        QString error;
        auto app = buildPicoCalcApp(loaded, host.library, error);
        CHECK(error.isEmpty() && !app.isEmpty());
        if (!output.isEmpty())
        {
            CHECK(writeBytesToFile(QDir(output).filePath("GemAudio.py"), app).isEmpty());
            CHECK(writeBytesToFile(QDir(output).filePath("Firefly.wav"), wave).isEmpty());
            CHECK(writeBytesToFile(QDir(output).filePath("Crystal.wav"), audio_studio::wav(effect[4].toString())).isEmpty());
            QFile sample(path);
            CHECK(sample.open(QIODevice::ReadOnly));
            CHECK(writeBytesToFile(QDir(output).filePath("Gem Audio.picoscene"), sample.readAll()).isEmpty());
        }
    }

    static void displays(const QDir &root)
    {
        const auto dir = qEnvironmentVariable("STUDIO_BOARD_CAPTURE");
        auto capture = [&](QWidget *widget, const QString &name)
        {
            if (!dir.isEmpty())
                CHECK(widget->grab().save(QDir(dir).filePath(name + ".png")));
        };
        auto sample = [&](const QString &name, const QByteArray &app)
        {
            if (!dir.isEmpty())
                CHECK(writeBytesToFile(QDir(dir).filePath(name + ".py"), app).isEmpty());
        };
        Editor host;
        host.resize(1200, 750);
        host.show();
        host.newProject(false, Starter::Exploration, root.filePath("BeaconRun"));
        const auto manifest = host.project;
        CHECK(GameTarget::read({}).display.id == 3 && !GameTarget::read({}).automatic);
        CHECK(GameTarget::read(projectInfo(manifest)).automatic);
        auto select = [&](int id, int previewId, bool save)
        {
            for (auto *action : host.findChildren<QAction *>())
                if (action->text() == "Project Settings…")
                    action->trigger();
            auto *dialog = tool(host, "Project Settings");
            auto *box = dialog->findChild<QComboBox *>("TargetBoard");
            auto *preview = dialog->findChild<QComboBox *>("PreviewBoard");
            CHECK(box && preview && box->count() == 23 && preview->count() == 23);
            box->setCurrentIndex(box->findData(id));
            CHECK(preview->isVisible() == (id < 0));
            if (id < 0)
                preview->setCurrentIndex(preview->findData(previewId));
            QTest::qWait(30);
            if (id < 0 && previewId == 9)
                capture(host.toolShelf->panel, "board-settings");
            if (id == 12)
                capture(host.toolShelf->panel, "board-fixed");
            auto *buttons = dialog->findChild<QDialogButtonBox *>();
            buttons->button(save ? QDialogButtonBox::Save : QDialogButtonBox::Cancel)->click();
        };
        select(-1, 9, true);
        select(12, 0, false);
        const auto initial = projectInfo(manifest);
        auto *manager = [&]
        {
            for (auto *action : host.findChildren<QAction *>())
                if (action->text() == "Input Manager…")
                    action->trigger();
            return tool(host, "Input Manager");
        }();
        auto click = [&](QString text)
        {
            for (auto *b : manager->findChildren<QPushButton *>())
                if (b->text() == text)
                {
                    b->click();
                    return;
                }
            CHECK(false);
        };
        auto add = [&](QString action)
        {
            manager->findChild<QLineEdit *>("InputName")->setText(action);
            click("Add Action");
        };
        auto key = [&](QString group, QString name)
        {
            auto *box = manager->findChild<QComboBox *>(group + "Picker");
            CHECK(box && box->findText(name) >= 0);
            box->setCurrentText(name);
            manager->findChild<QPushButton *>(group + "AddKey")->click();
        };
        auto *table = manager->findChild<QTreeWidget *>("InputActions");
        auto *profile = manager->findChild<QComboBox *>("InputBoard");
        auto *apply = manager->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Apply);
        add("Jump");
        key("Desktop", "Space");
        key("Desktop", "J");
        key("Device", "Enter");
        add("Inventory");
        key("Desktop", "J");
        CHECK(!apply->isEnabled() && manager->findChild<QLabel *>("InputStatus")->text().contains("Jump"));
        click("Undo");
        key("Desktop", "I");
        key("Device", "I");
        CHECK(table->currentItem()->text(0) == "Inventory" && apply->isEnabled());
        table->customContextMenuRequested(table->visualItemRect(table->topLevelItem(1)).center());
        auto *popup = qobject_cast<QMenu *>(QApplication::activePopupWidget());
        CHECK(popup && table->currentItem()->text(0) == "Jump");
        popup->hide();
        popup->actions().at(1)->trigger();
        profile->setCurrentIndex(profile->findData("3"));
        manager->findChild<QPushButton *>("DeviceRemoveKey")->click();
        key("Device", "J");
        CHECK(table->currentItem()->text(2) == "J");
        table->window()->activateWindow();
        table->setFocus();
        QTest::qWait(55);
        QTest::keyClick(table, Qt::Key_F10, Qt::ShiftModifier);
        popup = qobject_cast<QMenu *>(QApplication::activePopupWidget());
        CHECK(popup && popup->actions().last()->text() == "Remove Action");
        popup->hide();
        popup->actions().last()->trigger();
        CHECK(table->topLevelItemCount() == 1);
        click("Undo");
        CHECK(table->topLevelItemCount() == 2 && initial == projectInfo(manifest));
        host.editInputs("Jump");
        CHECK(tool(host, "Input Manager") == manager && table->currentItem()->text(0) == "Jump");
        capture(manager, "input-manager");
        CHECK(apply->isEnabled());
        apply->click();
        auto mappings = projectInfo(manifest).value("inputs").toObject();
        CHECK(game_input::resolve(mappings, "3").value(16) == "Jump");
        const QJsonObject old{{"Jump", QJsonObject{{"desktop", QJsonArray{"Backspace"}},
                                                   {"device", QJsonArray{"Backspace"}},
                                                   {"3", QJsonArray{"Backspace"}}}}};
        const auto migrated = game_input::readSettings({{"inputs", old}})["inputs"].toObject();
        CHECK(game_input::validate(migrated).isEmpty() && !game_input::validate(old).isEmpty());
        CHECK(game_input::resolve(migrated, "3").value(73) == "Jump");
        CHECK(game_input::resolve(migrated, "device").value(73) == "Jump");
        CHECK(game_input::resolve(migrated, "desktop").value(Qt::Key_Backspace) == "Jump");
        const QJsonObject repeated{{"Jump", QJsonObject{{"device", QJsonArray{"J", "J"}}}}};
        CHECK(game_input::validate(repeated).contains("listed twice"));
        const QJsonObject conflict{{"Jump", QJsonObject{{"device", QJsonArray{"J"}}}},
                                   {"Talk", QJsonObject{{"3", QJsonArray{"J"}}}}};
        CHECK(game_input::validate(conflict).contains("both Jump and Talk"));
        CHECK(game_input::resolve(mappings, "9").value(4) == "Jump");
        CHECK(game_input::resolve(mappings, "3").value(15) == "Inventory");
        host.editInputs("Inventory");
        manager = tool(host, "Input Manager");
        click("Remove Action");
        manager->reject();
        CHECK(projectInfo(manifest).value("inputs") == mappings);
        host.nodePanel->open();
        host.nodeEditor->showSceneRules();
        studio_nodes::Canvas *canvas = nullptr;
        for (auto *w : host.nodeEditor->findChildren<QWidget *>())
            if (auto *c = dynamic_cast<studio_nodes::Canvas *>(w); c && !c->eventTools)
                canvas = c;
        CHECK(canvas);
        canvas->graph = logic::fromRules(QJsonArray{QJsonValue(QJsonArray{"pressed:Jump", "always", "", "message", "Jump!"})});
        canvas->selected = {0};
        canvas->refresh();
        auto *choices = host.nodeEditor->findChild<QComboBox *>("NodeValueChoices");
        CHECK(choices && choices->currentText() == "Jump" && choices->findData("Inventory") >= 0);
        const auto graph = logic::encode(canvas->graph);
        choices->customContextMenuRequested(choices->rect().center());
        popup = qobject_cast<QMenu *>(QApplication::activePopupWidget());
        CHECK(popup && popup->actions().first()->text() == "Open Input Manager");
        popup->hide();
        popup->actions().first()->trigger();
        manager = tool(host, "Input Manager");
        CHECK(manager->findChild<QTreeWidget *>("InputActions")->currentItem()->text(0) == "Jump");
        manager->reject();
        CHECK(logic::encode(canvas->graph) == graph);
        host.nodeEditor->reload();
        host.nodePanel->hide();
        host.openDocument(manifest);
        host.changeMode(Preview::Playing);
        auto *view = host.playView();
        CHECK(view->isPlaying() && view->world.target.automatic);
        CHECK(view->world.target.display.size() == QSize(240, 135));
        QTest::keyPress(view, Qt::Key_J);
        QTest::keyPress(view, Qt::Key_Space);
        CHECK(view->liveState()->controls.active() == QStringList{"Jump"});
        QTest::keyRelease(view, Qt::Key_J);
        CHECK(view->liveState()->controls.active() == QStringList{"Jump"});
        QTest::keyRelease(view, Qt::Key_Space);
        CHECK(view->liveState()->controls.active().isEmpty());
        QEvent deactivate(QEvent::WindowDeactivate);
        QTest::keyPress(view, Qt::Key_J);
        QTest::keyPress(view, Qt::Key_Space);
        QApplication::sendEvent(view, &deactivate);
        CHECK(view->liveState()->controls.active().isEmpty());
        QTest::keyRelease(view, Qt::Key_J);
        QTest::keyRelease(view, Qt::Key_Space);
        QTest::qWait(65);
        capture(view, "board-play");
        QString error;
        auto room = buildPicoCalcApp(view->world, host.library, error);
        CHECK(error.isEmpty() && room.contains("TARGET_SIZE = None"));
        CHECK(room.contains("16:'Jump'") && room.contains("4:'Jump'"));
        CHECK(room.contains("def _keyboard_event(vm)") && room.contains("def _key_frame(vm, event)"));
        sample("AutoRoom", room);
        host.changeMode(Preview::Editing);
        select(9, 0, true);
        CHECK(GameTarget::read(projectInfo(manifest)).display.id == 9);
        host.openDocument(manifest);
        const auto zip = root.filePath("BeaconRun.zip");
        choose(zip);
        host.buildApp(Editor::BuildTarget::Package);
        const auto files = unzip(zip);
        CHECK(files["README.txt"].contains("Cardputer"));
        CHECK(files["README.txt"].contains("Jump (PicoCalc (Pico 2 W))  J"));
        const auto base = QStringLiteral("picoware/apps/games/Game_BeaconRun");
        CHECK(files[base + ".dat"].contains("#@start "));
        CHECK(files[base + ".mpy"].startsWith("M\x06") || files[base + ".py"].contains("TARGET_SIZE = (240, 135)"));
        CHECK(!files[base + ".py"].contains("#@start ") && !files[base + ".mpy"].contains("#@start "));
        CHECK(host.buildLog.contains("Cardputer"));
        QTest::qWait(45);
        host.buildText->moveCursor(QTextCursor::End);
        capture(host.toolShelf->panel, "board-package");
        host.buildWindow->reject();
        host.buildApp(Editor::BuildTarget::Check);
        QTest::qWait(45);
        host.buildText->moveCursor(QTextCursor::End);
        capture(host.toolShelf->panel, "board-check");
        host.buildWindow->reject();
        host.newProject(false, Starter::Tiles, root.filePath("GemTrail"));
#ifdef Q_OS_UNIX
        // Exercise the real prompts, including Cancel. Only the test double
        // can be selected. check_install.py separately runs the SD transaction.
        const auto remote = root.filePath("mpremote");
        CHECK(writeBytesToFile(remote, R"SH(#!/bin/sh
if [ "$2" = list ]; then
    echo "/dev/example TEST123 2e8a:0005 PicoCalc"
elif [ "$3" = soft-reset ]; then
    if grep -q "^LEGACY_APPROVED = ''" "$7"; then
        printf 'STUDIO_LEGACY %064d\n' 1
    elif grep -q "^APPROVED = ''" "$7"; then
        printf 'STUDIO_CONFLICT %064d\n' 2
    else
        sed -n "s/^EXPECTED = '\(.*\)'/STUDIO_VERIFIED \1/p" "$7"
    fi
fi
)SH")
                  .isEmpty());
        CHECK(QFile::setPermissions(remote, QFile::ReadOwner | QFile::ExeOwner));
        const auto path = qgetenv("PATH");
        qputenv("PATH", root.path().toUtf8() + ":" + path);
        CHECK(GamePackage::findTool("mpremote") == remote);
        for (bool cancel : {true, false})
        {
            int prompts = 0;
            QTimer answer;
            QObject::connect(&answer, &QTimer::timeout, &host, [&]
                             {
                auto *box=qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
                if(!box) return;
                CHECK(box->defaultButton()==box->button(QMessageBox::Cancel));
                const bool legacy=++prompts==1;
                CHECK(prompts<=2 && box->text().contains("Game_GemTrail.dat"));
                capture(box,legacy?"usb-move":"usb-replace");
                if(!legacy && cancel) box->reject();
                else for(auto *button:box->buttons()) if(box->buttonRole(button)==QMessageBox::AcceptRole) {
                    button->click();
                    break;
                } });
            answer.start(50);
            host.buildApp(Editor::BuildTarget::Device);
            answer.stop();
            CHECK(prompts == 2);
            CHECK(host.buildLog.contains("Installed and verified") != cancel);
        }
        qputenv("PATH", path);
        QTest::qWait(45);
        host.buildText->moveCursor(QTextCursor::End);
        capture(host.toolShelf->panel, "usb-install");
        host.buildWindow->reject();
#endif
        select(-1, 12, true);
        auto tileSettings = projectInfo(host.project);
        tileSettings["inputs"] = mappings;
        CHECK(host.updateManifest(host.project, "game", tileSettings));
        host.togglePlayAction->trigger();
        CHECK(host.tileWorkspace && host.tileWorkspace->screen().display.monochrome());
        QTest::qWait(40);
        capture(host.tileWorkspace, "board-tiles");
        auto *board = host.tileWorkspace->inputTarget();
        QTest::keyClick(board, Qt::Key_Return);
        QTest::keyPress(board, Qt::Key_I);
        CHECK(host.tileWorkspace->liveState() && host.tileWorkspace->liveState()->controls.active() == QStringList{"Inventory"});
        QApplication::sendEvent(board, &deactivate);
        CHECK(host.tileWorkspace->liveState()->controls.active().isEmpty());
        QTest::keyRelease(board, Qt::Key_I);
        CHECK(host.tileWorkspace->liveState()->controls.active().isEmpty());
        host.stop->click();
        auto tiles = starterWorld(Starter::Tiles);
        tiles.flow = flow::defaults(tiles);
        tiles.flow["start"] = QJsonObject{{"kind", "start"}, {"to", QJsonArray{"n2"}}};
        tiles.flow["n2"] = QJsonObject{{"kind", "menu"}, {"title", "Gem Trail"}, {"art", flow::encodePicture(QImage(":/packaging/studio.png"))}, {"choices", QJsonArray{"Play", "Exit"}}, {"to", QJsonArray{"n1", "n3"}}};
        tiles.flow["n3"] = QJsonObject{{"kind", "exit"}, {"to", QJsonArray{}}};
        CHECK(flow::validate(tiles.flow).isEmpty());
        tiles.target = GameTarget::read(projectInfo(host.project));
        const auto app = buildPicoCalcApp(tiles, host.library, error);
        CHECK(error.isEmpty() && app.contains("TARGET_BOARD = -1"));
        CHECK(app.indexOf("def _keyboard_event(vm)") > app.indexOf("_level_run(vm,key)"));
        sample("AutoTiles", app);
        tiles.target.display = gameDisplays[0];
        CHECK(buildPicoCalcApp(tiles, host.library, error) == app);
        tiles.target = GameTarget::read({{"board", "auto"}, {"grayLevels", 4}});
        CHECK(tiles.target.display.levels == 4);
        sample("GrayTiles", buildPicoCalcApp(tiles, host.library, error));
        for (const auto &board : gameDisplays)
        {
            if (board.id == 22)
                continue;
            tiles.target = {false, board};
            const auto fixed = buildPicoCalcApp(tiles, host.library, error);
            CHECK(error.isEmpty() && fixed.count("#@img ") == (qMin(board.width, board.height) + 3) / 4);
            CHECK(fixed.contains("TARGET_BOARD = " + QByteArray::number(board.id) + "\n"));
            sample("Fixed" + QString::number(board.id), fixed);
        }
    }

    static void editorSettings()
    {
        loadEditorAppearance();
        Editor w;
        w.resize(1220, 780);
        w.show();
        Scene sample;
        CHECK(readSceneFile(QFINDTESTDATA("../examples/Gem Audio.picoscene"), w.library, sample).isEmpty());
        w.setDocument(sample, {}, {});
        const auto before = serialize(w.scene, w.library);
        auto settings = w.editorSettings();
        auto read = [&]
        { return settings.inspect()["settings"].toObject(); };
        const auto initial = read();
        auto *action = w.findChild<QAction *>("EditorSettingsAction");
        CHECK(action);
        const auto out = qEnvironmentVariable("SETTINGS_SHOTS");
        auto open = [&](auto test)
        {
            action->trigger();
            QTest::qWait(110);
            test(visibleTool("EditorSettings"));
        };
        open([&](QDialog *d)
             {
            auto *nav=d->findChild<QListWidget*>("SettingsNav");
            auto *themes=d->findChild<QListWidget*>("Themes");
            auto *search=d->findChild<QLineEdit*>("FindSettings");
            auto *buttons=d->findChild<QDialogButtonBox*>();
            auto *apply=buttons->button(QDialogButtonBox::Apply);
            CHECK(nav && nav->count()==7 && themes && search && !apply->isEnabled());
            auto shot=[&](QString name) {
                QTest::qWait(55);
                if(!out.isEmpty())CHECK(d->grab().save(QDir(out).filePath(name+".png")));
            };
            shot("settings-harbor");
            themes->setCurrentRow(4);
            CHECK(editorTheme()==initial["theme"].toString() && apply->isEnabled());
            shot("appearance");
            themes->setCurrentRow(0);
            for(auto name:{"settings-workspace","settings-display","settings-nodes","settings-audio","settings-midi","settings-blender"}) {
                nav->setCurrentRow(nav->currentRow()+1);shot(name);
            }
            w.resize(760,620);
            QTest::qWait(55);
            CHECK(d->width()<=610 && d->isVisible());
            themes->setFocus();
            w.toolShelf->panel->toggleAction()->setChecked(false);
            CHECK(!d->isVisible());
            action->trigger();
            CHECK(visibleTool("EditorSettings")==d && themes->hasFocus());
            QTest::keyClick(d,Qt::Key_F,Qt::ControlModifier);
            CHECK(search->hasFocus());
            QTest::keyClicks(search,"velocity");
            CHECK(nav->currentRow()==5);
            shot("settings-small");
            QTest::keyClick(search,Qt::Key_Return);
            auto *velocity=d->findChild<QSpinBox*>("midiVelocity");
            CHECK(d->isVisible() && velocity->hasFocus());
            QTest::keyClick(velocity,Qt::Key_Escape);
            CHECK(d->isVisible() && search->text().isEmpty());
            auto find=[&](QString text,QString key) {
                search->setFocus();search->setText(text);
                QTest::qWait(55);
                auto *field=d->findChild<QWidget*>(key);
                CHECK(field && field->isVisible() && !field->visibleRegion().isEmpty());
                QTest::keyClick(search,Qt::Key_Return);
                CHECK(field->hasFocus());
            };
            find("midi grid","midiGrid");
            find("sound chip","fxChip");
            find("live updates","liveNodes");
            find("chord","midiVoice");
            shot("settings-search");
            search->clear();
            nav->setFocus();
            QTest::keyClick(nav,Qt::Key_Tab);
            CHECK(d->findChild<QComboBox*>("midiGrid")->hasFocus());
            auto *ports=d->findChild<QPushButton*>("RefreshMidiPorts");
            ports->click();
            auto report=d->findChild<QLabel*>("MidiDiagnostics")->text();
            CHECK(report.contains("Inputs") && report.contains("Outputs"));
            CHECK(!apply->isEnabled());
            nav->setCurrentRow(0);themes->setFocus();
            QTest::keyClick(themes,Qt::Key_End);
            QTest::qWait(80);
            CHECK(themes->viewport()->visibleRegion().contains(themes->visualItemRect(themes->currentItem()).center()));
            CHECK(nav->item(0)->text().contains("•"));
            d->findChild<QToolButton*>("Reset_theme")->click();
            CHECK(!apply->isEnabled() && !nav->item(0)->text().contains("•"));
            nav->setCurrentRow(3);
            QTest::qWait(35);
            auto *snap=d->findChild<QCheckBox*>("snapLayers");
            auto *row=snap->parentWidget()->parentWidget();
            QTest::mouseClick(row,Qt::LeftButton,Qt::NoModifier,QPoint(16,16));
            CHECK(snap->isChecked() && apply->isEnabled() && nav->item(3)->text().contains("•"));
            d->findChild<QToolButton*>("Reset_snapLayers")->click();
            CHECK(!snap->isChecked() && !apply->isEnabled());
            nav->setCurrentRow(1);
            auto customize=[&](QString name,QString title) {
                auto checkTool=[&] {
                    auto *editor=name=="EditKeys"?d->findChild<QDialog*>("ShortcutEditor"):tool(w,title);
                    CHECK(editor && editor->windowTitle()==title);
                    if(name=="EditKeys") {
                        auto *filter=editor->findChild<QLineEdit*>();
                        filter->setText("Editor Settings");
                        auto *capture=editor->findChild<QKeySequenceEdit*>();
                        auto click=[&](QString text) {
                            for(auto *b:editor->findChildren<QPushButton*>())if(b->text()==text){b->click();return;}
                            CHECK(false);
                        };
                        const auto saved=action->shortcut();
                        capture->setKeySequence(QKeySequence("Ctrl+Alt+Shift+7"));
                        click("Assign");
                        CHECK(action->shortcut()==QKeySequence("Ctrl+Alt+Shift+7"));
                        click("Reset");
                        CHECK(action->shortcut()==saved);
                    }
                    editor->reject();
                };
                d->findChild<QPushButton*>(name)->click();
                checkTool();
                CHECK(!QApplication::activeModalWidget() && d->isVisible() && !apply->isEnabled());
            };
            customize("RibbonGroups","Customize ribbon");
            customize("PieEditor","Pie Menu Editor");
            customize("EditKeys","Keyboard shortcuts");
            search->setText("unmatched phrase");
            CHECK(nav->currentRow()==-1);
            search->clear();
            themes->setCurrentRow(1);
            d->findChild<QCheckBox*>("liveNodes")->setChecked(true);
            d->findChild<QComboBox*>("musicChip")->setCurrentIndex(1);
            buttons->button(QDialogButtonBox::Cancel)->click(); });
        CHECK(read() == initial && editorTheme() == initial["theme"].toString());
        open([&](QDialog *d)
             {
            auto select=[&](QString name,QString id){
                auto *combo=d->findChild<QComboBox*>(name);
                CHECK(combo && combo->findData(id)>=0);
                combo->setCurrentIndex(combo->findData(id));
            };
            auto *buttons=d->findChild<QDialogButtonBox*>();
            auto *apply=buttons->button(QDialogButtonBox::Apply);
            auto *path=d->findChild<QLineEdit*>("blenderPath");
            select("musicChip","nes");select("fxChip","dmg");
            select("ribbonMode","Compact");select("midiGrid","1/8");select("midiVoice","arp");
            d->findChild<QSpinBox*>("midiVelocity")->setValue(87);
            for(auto key:{"previewEdits","monitorKeys","snapLayers","autoCheck","liveNodes"})
                d->findChild<QCheckBox*>(key)->click();
            path->setText("/missing/blender");
            apply->click();
            CHECK(read()==initial && apply->isEnabled());
            path->clear();apply->click();
            CHECK(!apply->isEnabled() && read()["midiVelocity"]==87 && read()["musicChip"]=="nes");
            CHECK(w.preferenceFlags["liveNodes"]->isChecked() && w.nodeEditor->snapLayers->isChecked());
            d->findChild<QListWidget*>("SettingsNav")->setCurrentRow(5);
            for(auto *a:d->findChildren<QAction*>())if(a->text()=="Reset this page")a->trigger();
            CHECK(d->findChild<QSpinBox*>("midiVelocity")->value()==100);
            CHECK(d->findChild<QComboBox*>("musicChip")->currentData()=="nes");
            buttons->button(QDialogButtonBox::Cancel)->click(); });
        CHECK(read()["midiVelocity"] == 87 && w.ribbon->state()["mode"].toInt() == SceneRibbon::Compact);
        auto *chip = w.audio->findChild<QComboBox *>("AudioChip");
        w.audio->selectTab(false);
        CHECK(chip->currentData() == "nes");
        w.audio->selectTab(true);
        CHECK(chip->currentData() == "dmg");
        // A saved arrangement restores its chosen reduction. New drafts take the user's defaults.
        w.audio->editSequence(false);
        CHECK(w.audio->findChild<QComboBox *>("MidiVoice")->currentData() == "high");
        w.audio->findChild<QPushButton *>("MidiBack")->click();
        w.audio->findChild<QPushButton *>("NewClip")->click();
        w.audio->editSequence(false);
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        {
            auto *m = w.audio->findChild<QWidget *>("MidiStudio");
            CHECK(m && w.audio->midiActive() && !QApplication::activeModalWidget());
            CHECK(m->findChild<QComboBox *>("MidiVoice")->currentData() == "arp");
            CHECK(m->findChild<QSpinBox *>("MidiGrid")->value() == 120);
            CHECK(m->findChild<QSpinBox *>("MidiVelocity")->value() == 87);
            m->findChild<QPushButton *>("MidiBack")->click();
        }
        {
            Editor again;
            CHECK(again.editorSettings().inspect()["settings"] == read());
            CHECK(again.audio->findChild<QComboBox *>("AudioChip")->currentData() == "nes");
        }
        open([&](QDialog *d)
             {
            for(auto *a:d->findChildren<QAction*>())if(a->text()=="Restore Defaults")a->trigger();
            d->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok)->click(); });
        CHECK(read() == settings.inspect()["defaults"].toObject());
#ifdef Q_OS_LINUX
        // Block just the isolated test profile, then make it writable and retry.
        QSettings prefs("PicoGameEngine", "SceneStudio");
        prefs.sync();
        const auto file = prefs.fileName();
        CHECK(file.startsWith(qEnvironmentVariable("XDG_CONFIG_HOME") + "/"));
        CHECK(QFile::rename(file, file + ".saved") && QDir().mkdir(file));
        open([&](QDialog *d)
             {
            auto *buttons=d->findChild<QDialogButtonBox*>();
            auto *apply=buttons->button(QDialogButtonBox::Apply);
            d->findChild<QSpinBox*>("midiVelocity")->setValue(85);
            d->findChild<QCheckBox*>("snapLayers")->click();
            buttons->button(QDialogButtonBox::Ok)->click();
            CHECK(d->isVisible() && apply->isEnabled() && !w.nodeEditor->snapLayers->isChecked());
            CHECK(d->findChild<QLabel*>("SettingsStatus")->text().contains("Could not save"));
            CHECK(QDir().rmdir(file) && QFile::rename(file+".saved",file));
            apply->click();
            CHECK(!apply->isEnabled() && read()["midiVelocity"]==85 && w.nodeEditor->snapLayers->isChecked());
            d->reject(); });
#endif
        CHECK(serialize(w.scene, w.library) == before);
    }

    static void sceneRibbon()
    {
        using R = SceneRibbon;
        QSettings prefs("PicoGameEngine", "SceneStudio");
        Editor w;
        w.setDocument(starterScene(), {}, {});
        auto *r = w.ribbon;
        w.resize(1540, 900);
        w.show();
        auto settle = []
        { QTest::qWait(46); };
        auto button = [&](QString label) -> QAbstractButton *
        {
            for (auto *b : r->findChildren<QAbstractButton *>())
                if (b->isVisible() && b->text() == label)
                    return b;
            return nullptr;
        };
        auto capture = [&](QString name, QWidget *widget)
        {
            auto path = qEnvironmentVariable("STUDIO_TEST_SCREENSHOTS");
            if (!path.isEmpty())
                CHECK(widget->grab().save(QDir(path).filePath(name + ".png")));
        };
        auto checkIcons = [&]
        {
            for (auto *b : r->findChildren<QAbstractButton *>())
            {
                if (!b->isVisible() || b->text().isEmpty() || b->window() != w.window())
                    continue;
                if (b->icon().isNull())
                    qFatal("Missing ribbon icon for %s", qPrintable(b->text()));
                CHECK(!b->icon().pixmap(16, 16).isNull());
            }
        };
        auto tab = [&](R::Tab i)
        {
            r->tabs->setCurrentIndex(i);
            settle();
            CHECK(r->tabs->currentIndex() == i);
            capture("ribbon-" + r->tabs->tabText(i), r);
            checkIcons();
            if (r->tabs->isVisible())
                for (int t = 0; t < r->tabs->count(); ++t)
                    if (r->tabs->isTabVisible(t))
                        CHECK(r->tabs->rect().contains(r->tabs->tabRect(t)));
        };
        settle();
        CHECK(button("Add Asset") && w.play->isVisible());
        w.libraryPanel->toggleAction()->setChecked(false);
        settle();
        auto *addAsset = button("Add Asset");
        CHECK(!addAsset->isChecked());
        QTest::mouseClick(addAsset, Qt::LeftButton);
        settle();
        CHECK(addAsset->isChecked() && w.libraryPanel->isVisible());
        capture("ribbon-assets-open", &w);
        QTest::mouseClick(addAsset, Qt::LeftButton);
        settle();
        CHECK(!addAsset->isChecked() && !w.libraryPanel->isVisible());
        w.openLibrary();
        settle();
        CHECK(addAsset->isChecked());
        w.libraryPanel->toggleAction()->setChecked(false);
        settle();
        CHECK(!addAsset->isChecked());
        r->problems->click();
        settle();
        CHECK(w.problems->isVisible() && r->problems->isChecked() && w.health->isChecked());
        w.health->click();
        settle();
        CHECK(!w.problems->isVisible() && !r->problems->isChecked());
        const int full = r->height();
        w.changeSelection({0, 1}, SelectOperation::Replace);
        settle();
        auto *space = button("Space X");
        CHECK(space && !space->isEnabled() && space->toolTip().contains("three free props"));
        w.changeSelection({0, 1, 2}, SelectOperation::Replace);
        settle();
        CHECK(space->isEnabled() && button("Align Z"));
        button("Align Z")->click();
        space->click();
        settle();
        const auto &objects = w.scene.objects;
        CHECK(objects[0].position.y() == objects[1].position.y() && objects[1].position.y() == objects[2].position.y());
        QList<double> xs;
        for (int i : {0, 1, 2})
            xs << objects[i].position.x();
        std::sort(xs.begin(), xs.end());
        CHECK(qAbs(xs[1] * 2 - xs[0] - xs[2]) < 0.001);
        capture("ribbon-arrange", r);
        checkIcons();
        tab(R::View);
        tab(R::Insert);
        auto *gallery = qobject_cast<QToolButton *>(button("Gallery ▾"));
        CHECK(gallery && gallery->menu());
        int count = w.scene.objects.size();
        gallery->menu()->popup(w.mapToGlobal(QPoint(100, 180)));
        settle();
        auto *items = gallery->menu()->findChild<QListWidget *>();
        CHECK(items && items->count() && !items->item(0)->icon().isNull());
        items->itemClicked(items->item(0));
        settle();
        CHECK(w.scene.objects.size() == count + 1 && r->tabs->currentIndex() == R::Design);
        // Editing a different gallery item must never place a second model.
        for (bool apply : {false, true})
        {
            tab(R::Insert);
            gallery->menu()->popup(w.mapToGlobal(QPoint(100, 180)));
            settle();
            auto *list = gallery->menu()->findChild<QListWidget *>("RibbonGallery");
            CHECK(list && list->count() > 1);
            QListWidgetItem *crate = nullptr;
            for (int i = 0; i < list->count(); ++i)
                if (list->item(i)->data(Qt::UserRole) == "crate")
                    crate = list->item(i);
            CHECK(crate);
            list->setCurrentRow(list->row(crate) == 0 ? 1 : 0);
            list->scrollToItem(crate);
            list->setFocus();
            settle();
            auto pos = list->visualItemRect(crate).center();
            if (apply)
            {
                list->setCurrentItem(crate);
                QTest::keyClick(list, Qt::Key_F10, Qt::ShiftModifier);
            }
            else
            {
                QTest::mouseClick(list->viewport(), Qt::RightButton, {}, pos);
                CHECK(w.scene.objects.size() == count + 1 && gallery->menu()->isVisible());
                QContextMenuEvent right(QContextMenuEvent::Mouse, pos, list->viewport()->mapToGlobal(pos));
                QApplication::sendEvent(list->viewport(), &right);
            }
            settle();
            auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
            CHECK(menu && menu != gallery->menu() && menu->actions().first()->text() == "Edit Asset…");
            QTimer::singleShot(60, &w, [&]
                               {
                auto *editor=static_cast<author::Workspace*>(w.findChild<QWidget*>("AssetWorkspace"));
                CHECK(editor && editor->initialKey=="crate");
                if(!apply)editor->leave();
                else {editor->name->setText("Ribbon crate");editor->libraryAction->trigger();} });
            QTest::mouseClick(menu, Qt::LeftButton, {}, menu->actionGeometry(menu->actions().first()).center());
            settle();
            CHECK(w.scene.objects.size() == count + 1);
            CHECK(std::any_of(w.library.cbegin(), w.library.cend(), [](const auto &a)
                              { return a.name == "Ribbon crate"; }) == apply);
        }
        tab(R::City);
        CHECK(button("Add road segment…"));
        tab(R::Terrain);
        CHECK(button("Generate") && !button("Sculpt")->isEnabled());
        tab(R::Build);
        CHECK(button("Check Game"));
        w.budgetIndicator->click();
        settle();
        CHECK(w.toolsForRibbon.budget->isChecked() && w.budgetIndicator->isChecked());
        const int toolCount = w.toolShelf->count();
        w.toolsForRibbon.budget->trigger();
        settle();
        CHECK(!w.toolShelf->isVisible() && !w.budgetIndicator->isChecked());
        w.budgetIndicator->click();
        settle();
        CHECK(w.toolShelf->count() == toolCount && w.toolShelf->isVisible());
        w.toolsForRibbon.output->trigger();
        settle();
        CHECK(w.toolsForRibbon.output->isChecked() && !w.budgetIndicator->isChecked());
        w.toolShelf->clearTools();
        settle();
        CHECK(!w.toolsForRibbon.output->isChecked());
        tab(R::Gameplay);
        CHECK(button("Cutscene Editor") && r->configure({{"pins", QStringList{"Gameplay › Cutscene Editor"}}}, true).isEmpty());
        CHECK(button("Game Flow") && !button("Game Flow")->isEnabled());
        CHECK(button("Music") && button("Sound FX") && button("Tracker…") && button("MIDI…"));
        auto *audioTabs = w.audio->findChild<QTabBar *>("CommandTabs");
        button("Sound FX")->click();
        settle();
        CHECK(w.audio->isVisible() && audioTabs->currentIndex() == 1);
        CHECK(button("Sound FX")->isChecked() && !button("Music")->isChecked());
        button("Sound FX")->click();
        settle();
        CHECK(!w.audio->isVisible() && !button("Sound FX")->isChecked());
        button("Sound FX")->click();
        settle();
        button("Music")->click();
        settle();
        CHECK(audioTabs->currentIndex() == 0);
        CHECK(button("Music")->isChecked() && !button("Sound FX")->isChecked());
        CHECK(button("Arrange…"));
        button("Arrange…")->click();
        settle();
        CHECK(button("Arrange…")->isChecked() && !button("Music")->isChecked() && w.audio->arrangementActive());
        button("Arrange…")->click();
        settle();
        CHECK(!w.audio->isVisible() && !button("Arrange…")->isChecked());
        button("Arrange…")->click();
        settle();
        CHECK(w.audio->isVisible() && button("Arrange…")->isChecked());
        button("Music")->click();
        settle();
        CHECK(button("Music")->isChecked() && !button("Arrange…")->isChecked());
        audioTabs->setCurrentIndex(1);
        settle();
        CHECK(!button("Music")->isChecked() && button("Sound FX")->isChecked());
        audioTabs->setCurrentIndex(0);
        settle();
        auto *midi = w.audio->findChild<QPushButton *>("MidiEditor");
        auto *tracker = w.audio->findChild<QPushButton *>("TrackerImport");
        for (int width : {1024, 825, 665})
        {
            w.resize(width, 720);
            settle();
            for (auto *b : {midi, tracker})
                CHECK(b && b->isVisible() && !b->icon().isNull() && !b->toolTip().isEmpty());
            if (width == 1024)
                capture("audio-compact", w.audio);
        }
        w.resize(1540, 790);
        settle();
        CHECK(button("HUD") && button("Panels"));
        button("Panels")->click();
        settle();
        auto *type = w.nodeEditor->interfaceDesigner()->findChild<QComboBox *>("LayerType");
        CHECK(type && type->currentData() == "menu" && !w.nodeEditor->designerPending());
        CHECK(button("Panels")->isChecked() && !button("Music")->isChecked());
        button("HUD")->click();
        settle();
        CHECK(type->currentData() == "hud" && !w.nodeEditor->designerPending());
        CHECK(!button("Panels")->isChecked() && button("HUD")->isChecked());
        button("HUD")->click();
        settle();
        CHECK(!w.designerPanel->isVisible() && !button("HUD")->isChecked());
        auto *presets = qobject_cast<QToolButton *>(button("Presets ▾"));
        CHECK(presets && presets->menu());
        presets->menu()->popup(w.mapToGlobal(QPoint(100, 190)));
        settle();
        auto *entries = presets->menu()->findChild<QListWidget *>();
        CHECK(entries && entries->count() && !entries->item(0)->icon().isNull());
        capture("ribbon-presets", entries);
        presets->menu()->close();
        button("Node Editor")->click();
        w.nodeEditor->showSceneRules();
        settle();
        capture("ribbon-rules", r);
        checkIcons();
        CHECK(button("Add Node") && button("Subgraphs"));
        CHECK(qobject_cast<QToolButton *>(button("Add Node"))->menu() == w.nodeEditor->addNodeMenu);
        CHECK(qobject_cast<QToolButton *>(button("Subgraphs"))->menu() == w.nodeEditor->subgraphsMenu);
        CHECK(button("Add Rule"));
        button("Add Rule")->click();
        settle();
        CHECK(button("Add Action") && button("Add Action")->isEnabled());
        button("Add Action")->click();
        CHECK(QApplication::activePopupWidget());
        QTest::keyClick(QApplication::activePopupWidget(), Qt::Key_Escape);
        CHECK(button("Duplicate Nodes") && button("Duplicate Nodes")->isEnabled());
        CHECK(button("Arrange Nodes") && button("Arrange Nodes")->isEnabled());
        button("Arrange Nodes")->click();
        settle();
        w.nodePanel->toggleAction()->setChecked(false);
        settle();
        tab(R::Design);
        w.select(0);
        settle();
        CHECK(button("Object Nodes") && !button("Align X"));
        button("Object Nodes")->click();
        settle();
        CHECK(button("Object Nodes")->isChecked() && w.nodePanel->isVisible());
        button("Object Nodes")->click();
        settle();
        CHECK(!button("Object Nodes")->isChecked() && !w.nodePanel->isVisible());
        const auto wide = r->state();
        CHECK(r->configure({{"pins", QStringList{"View › Asset Library"}}}, false).isEmpty());
        settle();
        auto *libraryPin = button("Asset Library");
        // Saving the gallery edit above revealed the library before we pinned it.
        CHECK(libraryPin && libraryPin->isChecked() && button("Add Asset")->isChecked());
        libraryPin->click();
        settle();
        CHECK(!button("Add Asset")->isChecked() && !w.libraryPanel->isVisible());
        button("Add Asset")->click();
        settle();
        CHECK(libraryPin->isChecked() && w.libraryPanel->isVisible());
        libraryPin->click();
        settle();
        CHECK(!libraryPin->isChecked() && !w.libraryPanel->isVisible());
        r->restore(wide);
        settle();
        CHECK(r->configure({{"pins", QStringList{"Gameplay › Subgraphs", "Gameplay › Add Action"}}}, true).isEmpty());
        CHECK(r->state() == wide);
        CHECK(!r->configure({{"pins", QStringList{"Missing command"}}}, false).isEmpty());
        CHECK(r->state() == wide);
        CHECK(r->configure({{"pins", QStringList{"Gameplay › Subgraphs"}}}, false).isEmpty());
        settle();
        auto *pinned = qobject_cast<QToolButton *>(button("Subgraphs"));
        CHECK(pinned && pinned->menu() == w.nodeEditor->subgraphsMenu && pinned->defaultAction());
        bool pinOpened = false;
        QTimer::singleShot(80, &w, [&]
                           {
            CHECK(pinned->menu()->isVisible());
            CHECK(w.nodeEditor->sceneRulesVisible());
            pinOpened=true;
            pinned->menu()->close(); });
        QTest::mouseClick(pinned, Qt::LeftButton);
        // Allow both asynchronous popups and a nested Qt menu event loop.
        if (!pinOpened)
            QTest::qWait(120);
        CHECK(pinOpened);
        w.nodePanel->toggleAction()->setChecked(false);
        settle();
        r->restore(wide);
        settle();
        auto custom = wide;
        custom["pins"] = QStringList{"Project › Game Flow"};
        custom["hidden"] = QStringList{"0/Create"};
        custom["mode"] = int(R::Compact);
        r->restore(custom);
        settle();
        CHECK(!button("Add Asset") && button("More…") && button("Game Flow"));
        CHECK(r->height() < full);
        r->persist();
        {
            Editor reopened;
            CHECK(reopened.ribbon->state() == custom);
        }
        r->restore(wide);
        r->persist();
        settle();
        CHECK(button("Add Asset") && !button("Game Flow"));
        r->setMode(R::Compact);
        settle();
        w.resize(825, 680);
        settle();
        CHECK(button("More…") && w.play->isVisible() && r->modeButton->isVisible());
        auto *overflow = qobject_cast<QToolButton *>(button("More…"))->menu();
        overflow->aboutToShow();
        CHECK(!overflow->actions().isEmpty());
        capture("ribbon-compact", r);
        if (!r->tabs->isVisible())
            CHECK(button("Design ▾"));
        r->tabs->setCurrentIndex(R::Gameplay);
        settle();
        CHECK(button("Node Editor") && button("Cutscene Editor") && button("Audio Studio") && button("UI Designer"));
        capture("ribbon-gameplay-compact", r);
        w.resize(665, 670);
        settle();
        CHECK(button("Node Editor") && button("Cutscene Editor") && button("Audio Studio"));
        r->tabs->setCurrentIndex(R::Design);
        settle();
        for (auto *b : {w.play, r->modeButton, r->search, r->problems})
            CHECK(r->rect().contains(QRect(b->mapTo(r, QPoint()), b->size())));
        w.resize(1540, 790);
        settle();
        CHECK(r->tabs->isVisible());
        const int compact = r->height();
        r->setMode(R::Collapsed);
        settle();
        CHECK(!button("Add Asset") && w.play->isVisible() && r->height() < compact);
        QTest::mouseClick(r->tabs, Qt::LeftButton, {}, r->tabs->tabRect(0).center());
        settle();
        CHECK(button("Add Asset"));
        QTest::mouseClick(r->tabs, Qt::LeftButton, {}, r->tabs->tabRect(0).center());
        settle();
        CHECK(!button("Add Asset"));
        r->setMode(R::Expanded);
        settle();
        w.activateWindow();
        settle();
        QTest::keyClick(&w, Qt::Key_F10);
        QTest::keyClick(&w, Qt::Key_5);
        settle();
        CHECK(r->tabs->currentIndex() == R::Gameplay);
        QTest::keyClick(&w, Qt::Key_A);
        settle();
        CHECK(w.nodeEditor->isVisible());
        w.nodePanel->toggleAction()->setChecked(false);
        settle();
        w.nodeEditor->reload();
        w.setDocument(starterWorld(Starter::Tiles).rooms.first(), {}, {});
        settle();
        CHECK(button("Floor") && !r->tabs->isTabVisible(R::Terrain));
        capture("ribbon-tiles", r);
        checkIcons();
        QTest::keyClick(&w, Qt::Key_F10);
        QTest::keyClick(&w, Qt::Key_1);
        settle();
        capture("ribbon-tile-keys", r);
        QTest::keyClick(&w, Qt::Key_A);
        settle();
        CHECK(button("Floor") && button("Floor")->isChecked());
        for (int width : {825, 665})
        {
            w.resize(width, 690);
            settle();
            capture("ribbon-tile-" + QString::number(width), r);
            CHECK(button("Pit") && button("Actors") && button("Display") && button("Game and sprites…"));
        }
        if (!r->tabs->isVisible())
        {
            w.activateWindow();
            settle();
            QTest::keyClick(&w, Qt::Key_F10);
            QTimer::singleShot(40, &w, [&]
                               {
                auto *menu=qobject_cast<QMenu*>(QApplication::activePopupWidget());
                CHECK(menu && menu->actions().first()->text()=="Tile Map");
                QTest::mouseClick(menu,Qt::LeftButton,{},menu->actionGeometry(menu->actions().first()).center()); });
            QTest::keyClick(&w, Qt::Key_T);
            w.activateWindow();
            CHECK(QTest::qWaitFor([&]{return w.isActiveWindow() && !QApplication::activePopupWidget();}, 1000));
            settle();
            QTest::keyClick(&w, Qt::Key_B);
            settle();
            CHECK(button("Wall")->isChecked());
        }
        w.resize(1540, 790);
        settle();
        tab(R::Gameplay);
        CHECK(!button("Game Settings") && button("Node Editor"));
        CHECK(!button("Panels") && button("Actors") && button("Game and sprites…"));
        Scene patrol;
        CHECK(readSceneFile(QFINDTESTDATA("../examples/Gem Patrol.picoscene"), w.library, patrol).isEmpty());
        CHECK(patrol.tiles && !patrol.tiles->actors.isEmpty());
        auto rows = QJsonArray{QJsonValue(QJsonArray{"signal:Scout", "always", "", "message", "Hello"})};
        CHECK(logic::inspectGraph(rows, patrol).isEmpty());
        patrol.tiles->actors.clear();
        CHECK(logic::inspectGraph(rows, patrol).size() == 1);
        w.setDocument(starterScene(), {}, {});
        settle();
        CHECK(r->tabs->isTabVisible(R::Insert) && button("Add Asset"));
        prefs.remove("ribbon");
        prefs.remove("commands/pins");
    }

    // Send through the window so Qt hit-tests the actual divider or grip.
    static void dragDivider(Editor &w, CanvasPanel *panel, int delta, bool edgeGrip = false)
    {
        dragDivider(w, qobject_cast<QDockWidget *>(panel->parentWidget()), delta, edgeGrip);
    }

    static void dragDivider(Editor &w, QDockWidget *dock, int delta, bool edgeGrip = false)
    {
        CHECK(dock && dock->isVisible());
        const auto area = w.dockWidgetArea(dock);
        const auto r = dock->geometry();
        const int gap = edgeGrip ? 0 : w.style()->pixelMetric(QStyle::PM_DockWidgetSeparatorExtent, nullptr, &w) / 2;
        QPoint start = r.center(), offset;
        if (area == Qt::BottomDockWidgetArea)
        {
            start.setY(r.top() - gap);
            offset.setY(-delta);
        }
        if (area == Qt::TopDockWidgetArea)
        {
            start.setY(r.bottom() + gap);
            offset.setY(delta);
        }
        if (area == Qt::LeftDockWidgetArea)
        {
            start.setX(r.right() + gap);
            offset.setX(delta);
        }
        if (area == Qt::RightDockWidgetArea)
        {
            start.setX(r.left() - gap);
            offset.setX(-delta);
        }
        if (edgeGrip)
        {
            auto *grip = dock->findChild<QWidget *>("DockGrip");
            CHECK(grip && w.childAt(start) == grip);
        }
        else
            CHECK(!w.childAt(start));
        QTest::mouseMove(w.windowHandle(), start);
        QTest::mousePress(w.windowHandle(), Qt::LeftButton, {}, start);
        QTest::mouseMove(w.windowHandle(), start + offset / 2);
        QTest::qWait(20);
        QTest::mouseMove(w.windowHandle(), start + offset);
        QTest::qWait(20);
        QTest::mouseRelease(w.windowHandle(), Qt::LeftButton, {}, start + offset);
        QTest::qWait(45);
        int change = offset.y() ? dock->height() - r.height() : dock->width() - r.width();
        if (qAbs(change - delta) > 2)
            qFatal("%s on edge %d moved %d instead of %d", qPrintable(dock->objectName()), int(area), change, delta);
    }

    static void dockGroups(const QDir &root)
    {
        loadEditorAppearance();
        // Qt keeps removed docks in the serialized splitter tree. Repeated
        // grouping must not leave one more placeholder or widget per cycle.
        {
            QMainWindow host;
            host.setCentralWidget(new QWidget);
            auto *panel = new CanvasPanel(&host,"Tools","Tools",new QLineEdit,CanvasPanel::Position::Browser);
            auto *native = new QDockWidget("Gallery",&host);
            native->setObjectName("Gallery");
            native->setWidget(new QWidget);
            dock_groups::install(&host,native);
            host.addDockWidget(Qt::LeftDockWidgetArea,native);
            qsizetype bytes=0;
            for (int i=0;i<32;++i) {
                CHECK(!dock_groups::command(&host,{{"panel","Gallery"},{"dock","group"},{"target","Tools"}}).contains("error"));
                QPointer<QDockWidget> group=dock_groups::groupOf(panel);
                CHECK(group);
                native->setWindowTitle(QString("Variations %1").arg(i));
                CHECK(group->windowTitle()==native->windowTitle());
                CHECK(!dock_groups::command(&host,{{"panel","Gallery"},{"dock","dock"},{"edge","left"}}).contains("error"));
                QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);
                CHECK(!group && !dock_groups::groupOf(panel));
                if (i==2) bytes=host.saveState(1).size();
                if (i>2) CHECK(host.saveState(1).size()==bytes);
            }
        }
        Editor w;
        w.resize(1320,800);
        w.show();
        w.newProject(false, Starter::Exploration, root.filePath("Tab test"));
        auto *objects=w.panels.first();
        auto *props=w.inspectorPanel;
        auto *assets=w.libraryPanel;
        auto *field=w.assetBrowser->findChild<QLineEdit *>();
        auto command=[&](QString op,QWidget *panel,QWidget *other=nullptr,QString edge={}) {
            QJsonObject args{{"dock",op},{"panel",panel->objectName()}};
            if (other) args["target"]=other->objectName();
            if (!edge.isEmpty()) args["edge"]=edge;
            auto reply=dock_groups::command(&w,args);
            if (reply.contains("error")) qFatal("%s: %s",qPrintable(op),qPrintable(reply["error"].toString()));
            QTest::qWait(25);
        };
        auto drag=[&](QWidget *handle,QPoint from,QPoint to,bool cancel=false) {
            QTest::mousePress(handle,Qt::LeftButton,{},from);
            QTest::mouseMove(handle,handle->mapFromGlobal(to));
            QTest::qWait(25);
            auto *guide=w.findChild<QWidget *>("DockGuide");
            CHECK(guide && guide->isVisible());
            if (cancel) QTest::keyClick(handle,Qt::Key_Escape);
            QTest::mouseRelease(handle,Qt::LeftButton,{},handle->mapFromGlobal(to));
            QTest::qWait(35);
        };
        auto title=[](CanvasPanel *p) {return p->findChild<QLabel *>("PanelHandle");};
        auto tabs=[&] {return w.findChild<QTabBar *>("DockTabs");};
        command("dock",objects,nullptr,"left");
        assets->open();
        QTest::qWait(50);
        auto center=objects->mapToGlobal(objects->rect().center());
        drag(title(assets),{12,10},center,true);
        CHECK(!dock_groups::groupOf(assets));
        drag(title(assets),{12,10},center);
        CHECK(tabs() && tabs()->count()==2 && tabs()->currentIndex()==1);
        CHECK(assets->isVisible() && !objects->isVisible());
        auto *group=w.findChild<QDockWidget *>("PanelGroup0");
        CHECK(group);
        dragDivider(w,group,48);
        dragDivider(w,group,-48);
        bool menuShown=false;
        QTimer::singleShot(50,&w,[&] {
            auto *menu=qobject_cast<QMenu *>(QApplication::activePopupWidget());
            CHECK(menu);
            for (auto *a:menu->actions()) if (a->text()=="Separate panel") menuShown=true;
            QTest::keyClick(menu,Qt::Key_Escape);
        });
        QTest::keyClick(tabs(),Qt::Key_F10,Qt::ShiftModifier);
        CHECK(menuShown && assets->isVisible());
        field->setText("crate");
        field->setFocus();
        QTest::mouseClick(tabs(),Qt::LeftButton,{},tabs()->tabRect(0).center());
        CHECK(objects->isVisible() && !assets->isVisible() && !w.toolsForRibbon.add->isChecked());
        w.toolsForRibbon.add->trigger();
        CHECK(assets->isVisible() && field->text()=="crate" && w.toolsForRibbon.add->isChecked());
        w.toolsForRibbon.add->trigger();
        CHECK(objects->isVisible() && !assets->isVisible());
        assets->open();
        CHECK(assets->isVisible());
        drag(tabs(),tabs()->tabRect(1).center(),tabs()->mapToGlobal(tabs()->tabRect(0).center()));
        CHECK(tabs()->tabText(0)==assets->windowTitle());
        props->open();
        command("group",props,assets);
        CHECK(tabs()->count()==3 && props->isVisible());
        command("collapse",props);
        CHECK(!props->isVisible());
        command("expand",props);
        CHECK(props->isVisible());
        command("detachGroup",props);
        CHECK(props->window()!=&w);
        command("dockGroup",props,nullptr,"left");
        CHECK(props->window()==&w);
        command("group",w.terrainPanel,props);
        CHECK(w.terrainPanel->isVisible() && !props->isVisible());
        objects->open();
        CHECK(!w.terrainPanel->isVisible() && objects->isVisible());
        w.terrainPanel->toggleViewAction()->setEnabled(false);
        CHECK(!tabs()->isTabVisible(3));
        w.terrainPanel->toggleViewAction()->setEnabled(true);
        CHECK(tabs()->isTabVisible(3));
        w.terrainPanel->toggleViewAction()->trigger();
        CHECK(w.terrainPanel->isVisible() && !objects->isVisible());
        command("dock",w.terrainPanel,nullptr,"right");
        w.terrainPanel->hide();
        objects->open();
        CHECK(w.useLayout("Dock test",true).isEmpty());
        w.defaultLayoutAction->trigger();
        QTest::qWait(40);
        CHECK(!dock_groups::groupOf(objects));
        CHECK(w.useLayout("Dock test",false).isEmpty());
        QTest::qWait(40);
        CHECK(tabs() && tabs()->count()==3 && tabs()->tabText(0)==assets->windowTitle());
        CHECK(objects->isVisible() && !props->isVisible());
        w.resize(900,650);
        QTest::qWait(60);
        tabs()->setFocus();
        QTest::keyClick(tabs(),Qt::Key_Left);
        CHECK(assets->isVisible() && field->text()=="crate");
        CHECK(w.previewDock->width()>250 && w.previewDock->isVisible());
        w.resize(1390,830);
        QTest::qWait(80);
        drag(tabs(),tabs()->tabRect(0).center(),w.previewDock->mapToGlobal(w.previewDock->rect().center()));
        CHECK(!dock_groups::groupOf(assets) && assets->isCanvasOverlay() && field->text()=="crate");
        auto *shown=objects->isVisible()?objects:props;
        drag(title(assets),{10,10},shown->mapToGlobal(QPoint(shown->width()/2,shown->height()-40)));
        CHECK(!dock_groups::groupOf(assets) && !assets->isCanvasOverlay());
        command("group",assets,objects);
        command("separate",props);
        command("dock",props,nullptr,"right");
        objects->open();
        QTest::qWait(100);
        auto dir=qEnvironmentVariable("STUDIO_TEST_SCREENSHOTS");
        if (!dir.isEmpty()) CHECK(w.grab().save(QDir(dir).filePath("grouped-panels.png")));
        command("split",props,objects,"right");
        CHECK(props->isVisible() && objects->isVisible());
        command("separate",assets);
        CHECK(!dock_groups::groupOf(objects));
        w.defaultLayoutAction->trigger();
        command("dock",w.nodePanel,nullptr,"bottom");
        command("group",w.audioPanel,w.nodePanel);
        w.nodePanel->open();
        auto *graphGroup=dock_groups::groupOf(w.nodePanel);
        CHECK(graphGroup && graphGroup->isVisible());
        w.resizeDocks({graphGroup},{240},Qt::Vertical);
        QTest::qWait(50);
        auto normalHeight=graphGroup->height();
        w.nodeEditor->expandGraph->trigger();
        QTest::qWait(50);
        CHECK(graphGroup->height()>normalHeight);
        w.nodeEditor->expandGraph->trigger();
        QTest::qWait(50);
        CHECK(qAbs(graphGroup->height()-normalHeight)<4);
        w.defaultLayoutAction->trigger();
        command("group",assets,objects);
        command("group",w.terrainPanel,props);
        auto *grip=props->parentWidget()->parentWidget()->findChild<QLabel *>("GroupHandle");
        CHECK(grip);
        drag(grip,grip->rect().center(),assets->mapToGlobal(assets->rect().center()));
        CHECK(dock_groups::save(&w).size()==1 && tabs()->count()==4);
        w.terrainPanel->show();
        command("collapse",assets);
        CHECK(w.close());
        Editor reopened;
        reopened.show();
        QTest::qWait(100);
        auto groups=dock_groups::save(&reopened);
        CHECK(groups.size()==1 && groups.first().toMap()["collapsed"].toBool());
        CHECK(dock_groups::groupOf(reopened.terrainPanel));
        reopened.libraryPanel->open();
        CHECK(reopened.libraryPanel->isVisible() && !reopened.terrainPanel->isVisible());
        reopened.defaultLayoutAction->trigger();
    }

    static void dockDividers(const QDir &root)
    {
        // Measuring a canvas must not replace the host's custom menu widget.
        {
            QMainWindow host;
            QPointer<QWidget> menu = new QLabel("Workspace");
            host.setMenuWidget(menu);
            auto *panel = new CanvasPanel(&host, "Tools", "Panel", new QWidget, CanvasPanel::Position::Inspector);
            panel->open();
            panel->fitToCanvas();
            QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
            CHECK(menu && host.menuWidget() == menu);
        }
        loadEditorAppearance();
        Editor w;
        w.resize(1320, 700);
        w.show();
        w.nodePanel->open();
        QTest::qWait(80);
        dragDivider(w, w.nodePanel, -90, true);
        dragDivider(w, w.nodePanel, 90, true);
        w.nodePanel->toggleAction()->setChecked(false);
        w.resize(1430, 1050);
        w.newProject(false, Starter::Exploration, root.filePath("Beacon Run"));
        w.ribbon->tabs->setCurrentIndex(SceneRibbon::Gameplay);
        QTest::qWait(80);
        auto roundTrip = [&](CanvasPanel *panel)
        {
            panel->open();
            QTest::qWait(60);
            dragDivider(w, panel, 90);
            dragDivider(w, panel, -90);
            dragDivider(w, panel, 45, true);
            dragDivider(w, panel, -45, true);
        };
        roundTrip(w.nodePanel);
        const auto output = qEnvironmentVariable("STUDIO_TEST_SCREENSHOTS");
        if (!output.isEmpty())
        {
            for (auto *child : w.nodeEditor->findChildren<QWidget *>())
            {
                auto *canvas = dynamic_cast<studio_nodes::Canvas *>(child);
                if (!canvas || canvas->eventTools)
                    continue;
                canvas->append(studio_nodes::fromRules(QJsonArray{QJsonValue(QJsonArray{"start", "always", "", "message", "Look for the key"})}), "Welcome");
                w.nodeEditor->locateNode(canvas->graph.size() - 1);
                canvas->frame();
                break;
            }
            QTest::qWait(100);
            CHECK(w.grab().save(QDir(output).filePath("node-dock.png")));
            w.nodeEditor->reload();
        }
        w.showBudget();
        roundTrip(w.toolShelf->panel);
        roundTrip(w.nodePanel);
        w.toolShelf->clearTools();
        roundTrip(w.audioPanel);
        roundTrip(w.designerPanel);
        roundTrip(w.nodePanel);
        const int nodeHeight = w.nodePanel->height();
        w.setDocument(starterWorld(Starter::Tiles).rooms.first(), {}, {});
        roundTrip(w.nodePanel);
        CHECK(qAbs(w.nodePanel->height() - nodeHeight) <= 2);
        w.setDocument(starterScene(), {}, {});
        roundTrip(w.nodePanel);
        for (auto command : {"Dock Top", "Dock Right"})
        {
            for (auto *a : w.nodePanel->findChildren<QAction *>())
                if (a->text() == command)
                {
                    a->trigger();
                    break;
                }
            roundTrip(w.nodePanel);
            const auto edge = QString(command) == "Dock Top" ? Qt::TopDockWidgetArea : Qt::RightDockWidgetArea;
            CHECK(w.dockWidgetArea(qobject_cast<QDockWidget *>(w.nodePanel->parentWidget())) == edge);
        }
    }

    static void pies(const QDir &root)
    {
        loadEditorAppearance();
        using C = PieCommand;
        using P = PieContext;
        QWidget host;
        host.resize(640, 480);
        host.show();
        QTest::qWait(30);
        // Route real mouse presses through every default and optional position.
        // Stand-in actions keep destructive commands away from project data.
        for (int k = 0; k < int(P::Count); ++k)
        {
            const auto context = P(k);
            const auto &def = pieDefinition(context);
            CHECK(loadPie(context) == def.defaults);
            QHash<C, QAction *> actions;
            C fired = C::Count;
            for (auto cmd : def.available)
            {
                CHECK(!actions.contains(cmd) && !pieHint(context, cmd).isEmpty());
                auto *action = new QAction(pieLabel(context, cmd), &host);
                QObject::connect(action, &QAction::triggered, &host, [&, cmd]
                                 { fired = cmd; });
                actions.insert(cmd, action);
            }
            auto checkLayout = [&](const QList<C> &layout)
            {
                CHECK(layout.size() >= 2 && layout.size() <= 8);
                savePie(context, layout);
                CHECK(loadPie(context) == layout);
                for (int i = 0; i < layout.size(); ++i)
                {
                    fired = C::Count;
                    QTimer::singleShot(0, &host, [&, i]
                                       {
                        auto *wheel=host.findChild<QWidget*>("CanvasPie");
                        CHECK(wheel);
                        auto slices=wheel->findChildren<QPushButton*>();
                        CHECK(slices.size()==layout.size());
                        CHECK(slices[i]->text()==pieLabel(context,layout[i]));
                        const auto point=pieLabelRect(wheel->rect(),i,layout.size()).center().toPoint();
                        QTest::mouseClick(wheel,Qt::LeftButton,{},point); });
                    showPieMenu(&host, host.mapToGlobal(host.rect().center()), context, actions);
                    CHECK(fired == layout[i]);
                }
            };
            checkLayout(def.defaults);
            auto extra = def.available.mid(def.defaults.size());
            if (!extra.isEmpty())
            {
                extra.append(def.defaults.first());
                checkLayout(extra);
            }
            savePie(context, def.defaults);
        }
        host.hide();

        Editor w;
        w.resize(1350, 900);
        w.show();
        {
            // Drive the same grid edit and Undo used by city.place through the actual road form.
            auto road = author::generate(author::generators().first().defaults()).compile("road-flat-straight", false);
            w.library.insert(road.key(), road);
            Scene layout;
            Object item;
            item.asset = road.key();
            item.instanceName = "Main";
            item.tags = "street";
            item.layer = "Roads";
            applyCityPlacement(item, {pico_studio::GridKind::Road, 0, 0, 0, 1});
            layout.objects.append(item);
            w.setDocument(layout, {}, {});
            w.cityDialog(Editor::CityTool::Road, 0);
            auto *form = tool(w, "Road segment");
            auto fields = form->findChildren<QSpinBox *>();
            CHECK(fields.size() == 2);
            fields.first()->setValue(2);
            auto *buttons = form->findChild<QDialogButtonBox *>();
            CHECK(buttons && buttons->button(QDialogButtonBox::Ok));
            buttons->button(QDialogButtonBox::Ok)->click();
            const auto placed = w.scene.objects.first();
            CHECK(placed.id == item.id && placed.placement && placed.placement->col == 2 && placed.instanceName == "Main" &&
                  placed.tags == "street" && placed.layer == "Roads");
            w.history.undo();
            CHECK(w.scene.objects.first().id == item.id && w.scene.objects.first().placement->col == 0);
            QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
            w.cityDialog(Editor::CityTool::Road, 0);
            form = tool(w, "Road segment");
            w.scene.objects.first().instanceName = "Renamed";
            form->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Ok)->click();
            bool warning = false;
            for (auto *label : form->findChildren<QLabel *>())
                if (label->text().contains("Reopen Edit grid placement") && label->isVisibleTo(form)) warning = true;
            CHECK(warning && w.scene.objects.first().instanceName == "Renamed");
            form->reject();
        }
        w.newProject(false, Starter::Exploration, root.filePath("Wheels"));
        QTest::qWait(70);
        auto choose = [](QWidget *view, QString label, QStringList disabled = QStringList{})
        {
            QTimer::singleShot(0, view, [view, label, disabled]
                               {
                auto *pie=view->window()->findChild<QWidget*>("CanvasPie");
                CHECK(pie);
                auto buttons=pie->findChildren<QPushButton*>();
                QAbstractButton *target=nullptr;
                auto missing=disabled;
                for(auto *b:buttons) {
                    if(b->text()==label)target=b;
                    if(missing.removeOne(b->text()))CHECK(!b->isEnabled());
                }
                CHECK(missing.isEmpty());
                if(label.isEmpty())QTest::keyClick(pie,Qt::Key_Escape);
                else { CHECK(target && target->isEnabled()); target->click(); } });
        };
        auto keyboard = [](QWidget *view)
        {
            QContextMenuEvent menu(QContextMenuEvent::Keyboard, QPoint(), view->mapToGlobal(QPoint()));
            QApplication::sendEvent(view, &menu);
        };
        const auto center = w.preview->mapToGlobal(w.preview->rect().center());
        int prop = 0;
        while (prop < w.scene.objects.size() && w.scene.objects[prop].asset != "crate")
            ++prop;
        CHECK(prop < w.scene.objects.size());
        w.scene.objects[prop].placement = pico_studio::CityPlacement{pico_studio::GridKind::Road, 0, 0, 0};
        choose(w.preview, "Placement");
        w.showPie(prop, center, w.preview);
        tool(w, "Road segment")->reject();
        w.scene.objects[prop].placement.reset();
        w.changeSelection({prop, prop == 0 ? 1 : 0}, SelectOperation::Replace);
        choose(w.preview, "Transform Group…", {"Distribute"});
        w.showPie(prop, center, w.preview);
        tool(w, "Transform Group")->reject();
        w.select(prop);
        w.scene.objects[prop].event.trigger = "touch";
        w.scene.objects[prop].event.required.clear();
        choose(w.preview, "Nodes");
        w.showPie(prop, center, w.preview);
        studio_nodes::Canvas *events = nullptr, *rules = nullptr;
        for (auto *child : w.nodeEditor->findChildren<QWidget *>())
            if (auto *c = dynamic_cast<studio_nodes::Canvas *>(child))
                (c->eventTools ? events : rules) = c;
        CHECK(events && rules && events->isVisible());
        savePie(P::ObjectNode, {C::Edit, C::Delete, C::FrameObject});
        events->selected = {1};
        CHECK(events->graph.size() > 1 && events->graph[1].op == "always");
        choose(events, {}, {"Delete"});
        keyboard(events);
        events->selected = {0};
        choose(events, "Frame Object");
        keyboard(events);
        choose(w.preview, "Scene Nodes");
        w.showPie(-2, center, w.preview);
        CHECK(rules->isVisible());
        choose(rules, "Node Library");
        rules->selected.clear();
        keyboard(rules);
        CHECK(rules->library && rules->library->isVisible());

        const int before = rules->graph.size();
        choose(rules, "Add Rule");
        keyboard(rules);
        CHECK(rules->graph.size() == before + 3);
        rules->selected = {before};
        choose(rules, "Duplicate");
        keyboard(rules);
        CHECK(rules->graph.size() == before + 4);
        rules->history(true);
        rules->history(true);

        auto *flow = w.nodeEditor->flowEditor;
        w.nodeEditor->showFlow();
        QTest::qWait(60);
        // Overlapping nodes must keep the keyboard target, even under another label.
        flow->restoreDraft({{"start", QJsonObject{{"kind", "start"}, {"to", QJsonArray{"a"}}}},
                            {"a", QJsonObject{{"kind", "level"}, {"scene", "scenes/main.picoscene"}, {"to", QJsonArray{"", ""}}}},
                            {"z", QJsonObject{{"kind", "exit"}}}});
        auto *graph = flow->findChild<QWidget *>("GameFlowCanvas");
        CHECK(graph && graph->isVisible());
        const auto original = flow->document();
        auto *receiver = dynamic_cast<audio_studio::ClipTarget *>(graph);
        CHECK(receiver);
        audio_studio::Clip sound{"Coin|80|784,1047", true};
        receiver->previewClip(&sound);
        CHECK(showsGuide(graph, canvas_feedback::target));
        receiver->previewClip(nullptr);
        CHECK(!showsGuide(graph, canvas_feedback::target) && flow->document() == original);
        choose(graph, "Scenes");
        QTest::mouseClick(graph, Qt::RightButton, {}, QPoint(2, 2));
        CHECK(flow->findChild<QTabWidget *>()->currentIndex() == 1);
        flow->locate("z", -1, {});
        choose(graph, "Inspector", {"Connect"});
        keyboard(graph);
        flow->locate("start", -1, {});
        choose(graph, "Inspector", {"Delete"});
        keyboard(graph);
        QString level;
        flow->openLevel = [&](QString path)
        { level = path; };
        flow->locate("a", -1, {});
        choose(graph, "Open Level");
        keyboard(graph);
        CHECK(level == "scenes/main.picoscene");

        // A clip editor callback must stay bound to the exact screen, even after selection changes.
        QStringList effects;
        for (auto c : audio_studio::factoryClips())
            if (c.effect)
                effects << c.value;
        CHECK(effects.size() >= 2);
        audio_studio::ApplyTrack applyClip;
        flow->editAudio = [&](audio_studio::Clip clip, audio_studio::ApplyTrack apply)
        {
            CHECK(clip.effect && clip.value == effects.first());
            applyClip = apply;
        };
        QMenu *flowAdd = nullptr;
        for (auto *b : flow->findChildren<QToolButton *>())
            if (b->text() == "Add Node")
                flowAdd = b->menu();
        QPushButton *flowUndo = nullptr;
        for (auto *b : flow->findChildren<QPushButton *>())
            if (b->text() == "Undo")
                flowUndo = b;
        CHECK(flowAdd && flowUndo);
        const auto beforeAudio = flow->document();
        for (QString kind : {"music", "sound"})
        {
            flowAdd->aboutToShow();
            for (auto *a : flowAdd->actions())
                if (a->text() == flow::name(kind))
                {
                    a->trigger();
                    break;
                }
            const auto draft = flow->document();
            CHECK(!applyClip && draft.size() == beforeAudio.size() + 1);
            auto *tracks = flow->findChild<QComboBox *>("FlowClipChoices");
            CHECK(tracks && tracks->isVisible() && tracks->count() > 1);
            CHECK(tracks->currentText() == (kind == "music" ? "Meadow" : "Coin"));
            CHECK(tracks->findText(kind == "music" ? "Coin" : "Meadow") < 0);
            const auto node = draft["n1"].toObject();
            CHECK(node["kind"] == kind && node["clip"] == tracks->currentData().toString());
            tracks->showPopup();
            QTest::keyClick(tracks->view(), Qt::Key_Escape);
            CHECK(flow->document() == draft && !applyClip);
            tracks->setCurrentIndex((tracks->currentIndex() + 1) % tracks->count());
            const auto selected = tracks->currentData().toString();
            tracks->activated(tracks->currentIndex());
            CHECK(!applyClip && flow->document()["n1"].toObject()["clip"] == selected);
            flowUndo->click();
            CHECK(flow->document() == draft);
            flowUndo->click();
            CHECK(flow->document() == beforeAudio);
        }
        flow->restoreDraft({{"start", QJsonObject{{"kind", "start"}, {"to", QJsonArray{"n1"}}}},
                            {"n1", QJsonObject{{"kind", "sound"}, {"clip", effects.first()}, {"to", QJsonArray{"n2"}}, {"x", 240}}},
                            {"n2", QJsonObject{{"kind", "exit"}, {"x", 480}}}});
        flow->locate("n1", -1, {});
        const auto unedited = flow->document();
        choose(graph, "Open Audio Studio");
        keyboard(graph);
        CHECK(applyClip && flow->document() == unedited);
        flow->locate("n2", -1, {});
        CHECK(applyClip(effects.last()) && flow->document()["n1"].toObject()["clip"] == effects.last());
        CHECK(flow->document()["n2"] == unedited["n2"]);
        flow->editAudio = {};

        struct Screen
        {
            QString kind, command, title;
        };
        for (const auto &screen : {Screen{"splash", "Edit Logo", "Logo Editor"},
                                   Screen{"menu", "Edit Menu", "Main Menu Editor"},
                                   Screen{"over", "Edit Game Over", "Game Over Editor"},
                                   Screen{"fade", "Edit Transition", "Transition Editor"},
                                   Screen{"credits", "Edit Credits", "Credits Editor"}})
        {
            flow->restoreDraft({{"start", QJsonObject{{"kind", "start"}, {"to", QJsonArray{"screen"}}}},
                                {"screen", QJsonObject{{"kind", screen.kind}, {"choices", QJsonArray{"Continue"}}, {"to", QJsonArray{"start"}}, {"ms", 1500}, {"x", 300}}}});
            flow->locate("screen", -1, {});
            choose(graph, screen.command);
            keyboard(graph);
            tool(w, screen.title)->reject();
        }
        flow->openLevel = {};
        author::Workspace asset(&w, w.library, "crate", -1);
        asset.setGeometry(w.rect());
        asset.show();
        QTest::qWait(70);
        CHECK(asset.mode() == author::ModelMode && !asset.state.doc.mesh.isEmpty());
        checkOrbit(w, asset.canvas, [](auto f) { return f.yaw; });
        asset.state.pick.items.clear();
        asset.updateUi();
        CHECK(asset.meshActions.size() == author::meshOperationNames().size());
        CHECK(asset.meshActions.contains("Repair Mesh"));
        for (auto *action : asset.meshActions)
            CHECK(!action->icon().isNull() && !action->toolTip().isEmpty());
        choose(asset.canvas, "", {"Duplicate", "Delete", "Extrude", "Inset", "Bevel"});
        keyboard(asset.canvas);
        asset.state.pick = {author::Triangles, {0}};
        asset.updateUi();
        const int beforeMesh = asset.state.doc.mesh.size();
        asset.resize(920, 680);
        QTest::qWait(70);
        for (auto tool : {"Extrude", "Inset", "Bevel"})
        {
            bool shown = false;
            for (auto *button : asset.meshRibbon->findChildren<QToolButton *>())
                if (button->defaultAction() == asset.meshActions[tool] && button->isVisible())
                    shown = true;
            CHECK(shown);
        }
        choose(asset.canvas, "Extrude");
        QTest::keyClick(asset.canvas, Qt::Key_F10, Qt::ShiftModifier);
        CHECK(asset.shape && asset.shapeBar->isVisible() && asset.shape->mesh.size() == beforeMesh + 6);
        CHECK(asset.state.doc.mesh.size() == beforeMesh && asset.past.isEmpty());
        asset.shapeAmount->setValue(.125);
        asset.tabs->setCurrentIndex(author::TextureMode);
        CHECK(asset.shape && !asset.shapeBar->isVisible());
        asset.tabs->setCurrentIndex(author::ModelMode);
        CHECK(asset.shapeBar->isVisible() && asset.shapeAmount->value() == .125);
        asset.operation->setCurrentText("Decimate");
        CHECK(!asset.showingShape() && asset.amount->value() == 50 && asset.shapeAmount->value() == .125);
        asset.applyShape->click();
        CHECK(asset.showingShape() && asset.amount->value() == .125 && asset.operation->currentText() == "Extrude");
        asset.toolsPanel->toggleAction()->trigger();
        asset.toolsPanel->toggleAction()->trigger();
        CHECK(asset.shape && !asset.libraryAction->isEnabled());
        QTest::keyClick(asset.canvas, Qt::Key_Escape);
        CHECK(!asset.shape && asset.state.doc.mesh.size() == beforeMesh && asset.past.isEmpty());
        CHECK(asset.amount->value() == .1);
        auto dragShape = [&](int dy)
        {
            QTest::qWait(35);
            auto center = asset.canvas->rect().center();
            QTest::mousePress(asset.canvas, Qt::LeftButton, {}, center);
            QTest::mouseMove(asset.canvas, center - QPoint(0, dy / 2));
            CHECK(asset.state.doc.mesh.size() == beforeMesh && asset.shape && asset.past.isEmpty());
            QTest::mouseRelease(asset.canvas, Qt::LeftButton, {}, center - QPoint(0, dy));
        };
        QTest::keyClick(asset.canvas, Qt::Key_E);
        dragShape(16);
        CHECK(!asset.shape && asset.state.doc.mesh.size() == beforeMesh + 6 && asset.past.size() == 1);
        asset.history(false);
        CHECK(asset.state.doc.mesh.size() == beforeMesh);
        asset.history(true);
        CHECK(asset.state.doc.mesh.size() == beforeMesh + 6);
        asset.history(false);
        asset.amount->setValue(.05);
        QTest::keyClick(asset.canvas, Qt::Key_I);
        asset.shapeAmount->setValue(10.);
        CHECK(!asset.applyShape->isEnabled() && asset.state.doc.mesh.size() == beforeMesh);
        asset.shapeAmount->setValue(.05);
        asset.tools->button(1)->click();
        CHECK(asset.shape && !asset.showingShape());
        asset.applyShape->click();
        CHECK(asset.showingShape());
        QTest::keyClick(asset.canvas, Qt::Key_Return);
        CHECK(!asset.shape && asset.state.doc.mesh.size() == beforeMesh + 6);
        asset.history(false);
        QTest::keyClick(asset.canvas, Qt::Key_E);
        QTest::keyClick(asset.canvas, Qt::Key_2);
        CHECK(!asset.shape && asset.state.doc.mesh.size() == beforeMesh && asset.state.pick.mode == author::Edges);
        asset.state.pick.select(asset.state.doc.mesh, 0, 0, false);
        asset.updateUi();
        choose(asset.canvas, "Bevel");
        keyboard(asset.canvas);
        CHECK(asset.shape && asset.shape->mesh.size() == beforeMesh + 8 && author::inspectMesh(asset.shape->mesh).closed());
        dragShape(5);
        CHECK(!asset.shape && asset.state.doc.mesh.size() == beforeMesh + 8 && author::inspectMesh(asset.state.doc.mesh).closed());
        asset.history(false);
        QTest::keyClick(asset.canvas, Qt::Key_1);
        choose(asset.canvas, "", {"Merge", "Make face", "Delete faces"});
        keyboard(asset.canvas);
        QTest::keyClick(asset.canvas, Qt::Key_4);
        asset.state.pick.select(asset.state.doc.mesh, 0, 0, false);
        asset.updateUi();
        asset.meshActions["Subdivide"]->trigger();
        CHECK(asset.state.doc.mesh.size() > beforeMesh);
        asset.history(false);
        QTest::keyClick(asset.canvas, Qt::Key_A, Qt::ControlModifier);
        CHECK(!asset.state.pick.items.isEmpty());
        asset.state.isolation = asset.state.pick.faces(asset.state.doc.mesh);
        choose(asset.canvas, "Rotate", {"Duplicate", "Delete", "Extrude"});
        QTest::keyClick(asset.canvas, Qt::Key_Menu);
        CHECK(asset.canvas->gizmo.currentTool() == TransformTool::Rotate);
        savePie(P::AssetFaces, {C::Frame, C::Quad, C::Select, C::Remove});
        choose(asset.canvas, "Select all");
        keyboard(asset.canvas);
        asset.hide();

        w.setDocument(starterWorld(Starter::Tiles).rooms.first(), {}, {});
        savePie(P::Brushes, {C::Wall, C::Sprites});
        auto *board = w.tileWorkspace->layout()->itemAt(0)->widget();
        choose(board, "Game and sprites…");
        keyboard(board);
        tool(w, "Game and sprites")->reject();
    }

    static void properties(const QDir &root)
    {
        Editor w;
        w.resize(1540, 1020);
        w.show();
        QTest::qWait(100);
        w.problems->show();
        w.problems->raise();
        w.scanProblems();
        QTest::qWait(50);
        auto *problems = w.problemList;
        CHECK(problems->currentItem() && problems->currentItem()->text(0) == "Hint");
        problems->setFocus();
        QTest::keyClick(problems, Qt::Key_Menu);
        auto *hint = qobject_cast<QMenu *>(QApplication::activePopupWidget());
        CHECK(hint && hint->actions().size() == 1);
        choosePopup("Copy details");
        CHECK(QApplication::clipboard()->text().contains("F5"));
        w.blocked("Install", "Test failure", [] {});
        problems->setFocus();
        QTest::keyClick(problems, Qt::Key_F10, Qt::ShiftModifier);
        choosePopup("Dismiss last failure");
        CHECK(w.lastFailure.isEmpty() && !w.retryCommand);
        w.problems->hide();
        w.newProject(false, Starter::Exploration, root.filePath("Beacon Run"));
        auto dock = [](CanvasPanel *panel, QString command)
        {
            panel->open();
            for (auto *action : panel->findChildren<QAction *>())
                if (action->text() == command)
                {
                    action->trigger();
                    return qobject_cast<QDockWidget *>(panel->parentWidget());
                }
            qFatal("Missing panel action");
        };
        auto *ins = dock(w.inspectorPanel, "Dock Right");
        auto *items = dock(w.panels.first(), "Dock Left");
        auto *nodes = dock(w.nodePanel, "Dock Bottom");
        CHECK(ins && nodes && items);
        auto *panel = w.propertiesPanel;
        auto button = [&](QString label) -> QAbstractButton *
        {
            for (auto *b : panel->findChildren<QAbstractButton *>())
                if (b->text() == label || b->accessibleName() == label)
                    return b;
            qFatal("Missing property button %s", qPrintable(label));
        };
        auto input = [&](QString id, QString value)
        {
            auto *field = panel->findChild<QLineEdit *>(id);
            CHECK(field && field->isEnabled());
            field->setText(value);
            field->setModified(true);
            field->editingFinished();
            QTest::qWait(40);
        };
        auto choose = [&](QString id, QString value)
        {
            auto *combo = panel->findChild<QComboBox *>("Property" + id);
            CHECK(combo && combo->isEnabled() && combo->findData(value) >= 0);
            combo->setCurrentIndex(combo->findData(value));
            combo->activated(combo->currentIndex());
            QTest::qWait(50);
        };
        auto capture = [&](QString key, QWidget *widget)
        {
            QTest::qWait(120);
            auto dir = qEnvironmentVariable("PROPERTY_SHOTS");
            if (!dir.isEmpty())
                CHECK(widget->grab().save(QDir(dir).filePath(key + ".png")));
        };
        int door = -1, crate = -1;
        for (int i = 0; i < w.scene.objects.size(); ++i)
        {
            if (w.scene.objects[i].asset == "wooden-door")
                door = i;
            if (w.scene.objects[i].asset == "crate")
                crate = i;
        }
        CHECK(door >= 0 && crate >= 0);
        w.select(door);
        QTest::qWait(80);
        auto *list = w.list;
        list->scrollToTop();
        list->customContextMenuRequested(list->visualItemRect(list->item(0)).center());
        choosePopup("Object Properties");
        CHECK(w.selected == -1);
        w.select(crate);
        QTest::qWait(70);
        list->setFocus();
        CHECK(list->hasFocus() && list->currentRow() == crate + 1);
        QTest::keyClick(list, Qt::Key_F10, Qt::ShiftModifier);
        const auto count = w.scene.objects.size();
        choosePopup("Duplicate object");
        CHECK(w.scene.objects.size() == count + 1 && w.scene.objects.last().asset == "crate");
        w.history.undo();
        CHECK(w.scene.objects.size() == count);
        QTest::qWait(50);
        list->scrollToItem(list->item(crate + 1));
        list->customContextMenuRequested(list->visualItemRect(list->item(crate + 1)).center());
        QTimer::singleShot(25, &w, []
                           {
            auto *box=qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
            CHECK(box);box->reject(); });
        choosePopup("Remove object…");
        CHECK(w.scene.objects.size() == count);
        QApplication::clipboard()->setText("no number");
        QTimer::singleShot(20, &w, []
                           {
            auto *m=qobject_cast<QMenu*>(QApplication::activePopupWidget());
            CHECK(m && m->actions()[1]->text()=="Paste value" && !m->actions()[1]->isEnabled());
            m->close(); });
        w.x->customContextMenuRequested(QPoint(2, 2));
        int target = -1;
        for (int i = 0; i < count; ++i)
            if (worldDoor(w.scene, i) && w.scene.objects[i].event.trigger.isEmpty())
            {
                target = i;
                break;
            }
        CHECK(target >= 0);
        for (bool apply : {false, true})
        {
            w.select(target);
            w.openWorldMap();
            auto *form = tool(w, "World map");
            auto *map = form->findChild<QScrollArea *>()->widget();
            auto combos = form->findChildren<QComboBox *>();
            auto *dest = combos[0]->itemText(0) == "Stay here" ? combos[0] : combos[1];
            CHECK(dest->currentIndex() == 0 && dest->count() == 2);
            QPoint card(300, 65);
            QTest::mouseClick(map, Qt::RightButton, {}, card);
            CHECK(dest->currentIndex() == 0);
            QContextMenuEvent context(QContextMenuEvent::Mouse, card, map->mapToGlobal(card));
            QApplication::sendEvent(map, &context);
            CHECK(dest->currentIndex() == 0);
            choosePopup("Set destination · " + dest->itemText(1));
            CHECK(dest->currentIndex() == 1 && w.scene.objects[target].event.trigger.isEmpty());
            if (!apply)
                form->reject();
            else
            {
                form->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Ok)->click();
                CHECK(!w.scene.objects[target].event.destination.isEmpty());
                w.history.undo();
            }
            CHECK(w.scene.objects[target].event.trigger.isEmpty());
        }
        w.select(door);
        QTest::qWait(160);
        w.resizeDocks({items, w.previewDock, ins}, {245, 934, 361}, Qt::Horizontal);
        w.resizeDocks({nodes, w.previewDock}, {315, 540}, Qt::Vertical);
        input("InstanceName", "Vault entrance");
        CHECK(w.list->item(door + 1)->text().contains("Vault entrance"));
        CHECK(panel->findChild<QLineEdit *>("PropertyRequired")->text() == "Brass Key");
        auto propertiesPie = [&](int index, SelectionView *view)
        {
            if (view == w.preview)
            {
                w.preview->frameItems({index});
                QTest::qWait(80);
            }
            QTimer::singleShot(0, &w, [&w]
                               {
                auto *pie=w.findChild<QWidget*>("CanvasPie");
                CHECK(pie);
                for(auto *slice:pie->findChildren<QPushButton*>()) {
                    if(slice->text()!="Properties")continue;
                    CHECK(slice->isEnabled());
                    QTest::mouseClick(slice,Qt::LeftButton);
                    return;
                }
                qFatal("Missing Properties slice"); });
            // Exercise the 3D pick and release handler before the pie event loop.
            if (view == w.preview)
                QTest::mouseClick(view, Qt::RightButton, {}, view->rect().center());
            else
                w.showPie(index, view->mapToGlobal(view->rect().center()), view);
            QTest::qWait(70);
            CHECK(panel->isVisible() && w.selected == index);
            CHECK(w.inspectorPanel->windowTitle() == "Object Properties");
        };
        auto *searchBox = panel->findChild<QLineEdit *>("PropertySearch");
        button("Transform")->setChecked(true);
        searchBox->setText("Transform");
        w.inspectorPanel->toggleAction()->setChecked(false);
        propertiesPie(crate, w.preview);
        CHECK(searchBox->text().isEmpty() && !w.x->isVisible());
        CHECK(button("Identity")->isVisible() && button("Audio")->isVisible());
        CHECK(!button("Transform")->isChecked() && !button("Interaction")->isChecked());
        capture("pie-properties", ins);
        button("Transform")->click();
        CHECK(w.x->isVisible());
        propertiesPie(crate, w.layoutView);
        CHECK(!w.x->isVisible());
        propertiesPie(-1, w.layoutView);
        CHECK(w.x->isVisible() && !button("Identity")->isVisible());
        propertiesPie(door, w.preview);
        CHECK(panel->findChild<QLineEdit *>("InstanceName")->text() == "Vault entrance");
        w.inspectorPanel->toggleAction()->setChecked(false);
        w.inspectorPanel->open();
        QTest::qWait(60);
        CHECK(button("Transform")->isChecked() && button("Interaction")->isChecked());
        button("Transform")->setChecked(false);
        w.frame3DSelection->trigger();
        capture("object-properties", &w);
        capture("door-properties", ins);
        searchBox->setText("Trigger");
        capture("interaction-properties", ins);
        searchBox->clear();
        {
            const auto before = serialize(w.scene, w.library);
            auto *remove = panel->findChild<QPushButton *>("PropertyRemoveTrigger");
            CHECK(remove && !remove->isEnabled());
            for (bool apply : {false, true})
            {
                choose("Trigger", "watch:enter");
                auto *form = tool(w, "Add Trigger");
                auto *target = form->findChild<QComboBox *>("ObjectTriggerTarget");
                CHECK(!target->isEnabled() && QUuid(target->currentData().toString()) == w.scene.objects[door].id);
                form->findChild<QLineEdit *>("TriggerValue")->setText("Welcome");
                form->findChild<QDialogButtonBox *>()->button(apply ? QDialogButtonBox::Apply : QDialogButtonBox::Cancel)->click();
                QTest::qWait(60);
                if (!apply)
                    CHECK(serialize(w.scene, w.library) == before);
            }
            CHECK(remove->isEnabled() && w.scene.rules.last().toArray()[4] == "Welcome");
            CHECK(w.scene.objects[door].event.required == "Brass Key");
            const auto withTrigger = serialize(w.scene, w.library);
            for (bool cancel : {true, false})
            {
                remove->menu()->popup(remove->mapToGlobal(QPoint()));
                CHECK(remove->menu()->actions().size() == 1);
                auto *entry = remove->menu()->actions().first();
                CHECK(entry->text().contains("Player enters range"));
                QTimer::singleShot(0, &w, [cancel]
                                   {
                    auto *review=qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
                    CHECK(review && review->text().contains("Show message"));
                    review->button(cancel?QMessageBox::Cancel:QMessageBox::Yes)->click(); });
                remove->menu()->hide();
                entry->trigger();
                QTest::qWait(60);
                if (cancel)
                    CHECK(serialize(w.scene, w.library) == withTrigger);
            }
            CHECK(w.scene.rules.isEmpty());
            w.history.undo();
            CHECK(serialize(w.scene, w.library) == withTrigger);
            w.history.undo();
            CHECK(serialize(w.scene, w.library) == before);
        }
        w.select(crate);
        QTest::qWait(60);
        input("PropertyTags", "loot, kitchen");
        input("PropertyLayer", "Pickups");
        auto *link = panel->findChild<QCheckBox *>("PropertyLinkScale");
        CHECK(link);
        link->click();
        w.scale[0]->setValue(1.5);
        CHECK(w.scene.objects[crate].scale[1] == 1.5 && w.scene.objects[crate].scale[2] == 1.5);
        w.history.undo();
        QTest::qWait(40);
        CHECK(w.scene.objects[crate].scale[0] == 1);
        for (auto *a : panel->findChildren<QAction *>())
            if (a->text() == "Collectible")
                a->trigger();
        QTest::qWait(40);
        CHECK(w.scene.objects[crate].event.trigger == "touch" && w.scene.objects[crate].event.sound);
        input("PropertyGive", "Silver Coin");
        CHECK(w.scene.objects[crate].event.give == "Silver Coin");
        button("Object Nodes")->click();
        CHECK(w.nodePanel->isVisible());
        choose("Blocking", "passable");
        button("Fit box to model")->click();
        QTest::qWait(50);
        choose("Shape", "sensor");
        auto *search = panel->findChild<QLineEdit *>("PropertySearch");
        search->setText("collision");
        CHECK(button("Collision")->isVisible() && !button("Transform")->isVisible());
        panel->findChild<QCheckBox *>("PropertyShowBox")->click();
        capture("collision-properties", ins);
        CHECK(w.layoutView->inspectorBox && w.layoutView->inspectorBox->kind == "sensor");
        search->clear();
        choose("Motion", "patrol");
        auto *speed = panel->findChild<QDoubleSpinBox *>("MotionField2");
        CHECK(speed);
        speed->setValue(2.5);
        QTest::qWait(90);
        const auto id = properties::key(w.scene.objects[crate]);
        CHECK(properties::binding(w.scene.rules, id, {"patrol"}).value == "3,0,2.5");
        CHECK(w.nodeEditor->ruleForProp(w.scene.objects[crate].id) >= 0);
        QJsonArray rows;
        CHECK(logic::compile(logic::decode(w.scene.nodeLayout), GameKind::Room, rows).isEmpty() && rows == w.scene.rules);
        w.history.undo();
        QTest::qWait(40);
        CHECK(properties::binding(w.scene.rules, id, {"patrol"}).value == "3,0,1");
        w.history.redo();
        QTest::qWait(40);
        choose("Motion", "");
        CHECK(properties::binding(w.scene.rules, id, {"patrol"}).index < 0 && w.scene.rules.size() == rows.size() - 1);
        CHECK(w.save(false));
        Scene saved;
        CHECK(readSceneFile(w.file, w.library, saved).isEmpty());
        CHECK(saved.objects[door].instanceName == "Vault entrance" && saved.objects[crate].layer == "Pickups" &&
              saved.objects[crate].tags == "loot, kitchen" && saved.objects[crate].event.give == "Silver Coin");
        CHECK(saved.rules == w.scene.rules && saved.nodeLayout == w.scene.nodeLayout);
        w.buildApp(Editor::BuildTarget::Check);
        CHECK(w.buildLog.contains("Build check passed"));
        w.buildWindow->reject();
        w.select(-1);
        QTest::qWait(60);
        CHECK(!button("Interaction")->isVisible() && !w.layoutView->inspectorBox);
        w.changeSelection({crate, door}, SelectOperation::Replace);
        QTest::qWait(50);
        CHECK(button("Identity")->isVisible() && !button("Interaction")->isVisible());
        input("PropertyLayer", "Test group");
        CHECK(w.scene.objects[crate].layer == "Test group" && w.scene.objects[door].layer == "Test group");
        w.history.undo();
        button("Transform")->setChecked(true);
        search->setText("Transform");
        w.nodePanel->toggleAction()->setChecked(false);
        capture("group-transform", ins);
        search->clear();
        w.select(crate);
        QTest::qWait(60);
        link->click();
        w.rotationX->setValue(45);
        w.scale[2]->setValue(2);
        w.nodePanel->toggleAction()->setChecked(false);
        w.changeView(1);
        w.gizmoButtons.at(2)->click();
        QTest::qWait(50);
        w.frameMapSelection->trigger();
        search->setText("scale");
        capture("scale-tilted", &w);
        search->clear();
        choose("Motion", "guard");
        search->setText("guard");
        capture("motion-properties", ins);
        search->clear();
        choose("Motion", "");
        for (auto *a : panel->findChildren<QAction *>())
            if (a->text() == "State machine")
                a->trigger();
        QTest::qWait(60);
        choose("InitialState", "active");
        CHECK(properties::binding(w.scene.rules, id, {"machine"}).value.startsWith("active;"));
        button("Interaction FX…")->click();
        QTest::qWait(100);
        auto *use = w.audio->findChild<QPushButton *>("Main");
        CHECK(w.audioPanel->isVisible() && use && use->text() == "Use track");
        use->click();
        QTest::qWait(100);
        CHECK(properties::binding(w.scene.rules, id, {"sound"}, "object:" + id).index >= 0);
        choose("Trigger", "");
        CHECK(w.scene.objects[crate].event.trigger == "touch");
        w.select(door);
        QTest::qWait(60);
        CHECK(panel->findChild<QLineEdit *>("PropertyRequired")->text() == "Brass Key");
        CHECK(!panel->findChild<QComboBox *>("PropertyTrigger")->currentData().toString().isEmpty());
        auto existing = w.scene.rules;
        auto conflict = properties::binding(QJsonArray{QJsonArray{"start", "always", "", "follow", id + "|2"},
                                                       QJsonArray{"start", "always", "", "patrol", id + "|1,1,1"}},
                                            id, properties::motions);
        CHECK(conflict.ambiguous);
        QJsonArray edited, layout;
        CHECK(!properties::patch(w.scene, conflict, {}, edited, layout).isEmpty() && existing == w.scene.rules);

        // A legacy interaction must survive a checkbox edit in the other editor.
        Scene sample = w.scene;
        sample.rules = {};
        sample.nodeLayout = {};
        for (auto &o : sample.objects)
            o.event = {};
        sample.objects[door].position = sample.spawn + QPointF(8, 0);
        const auto longKey = QString(39, 'K');
        auto &pickup = sample.objects[crate].event;
        pickup.trigger = "interact";
        pickup.id = "pickup";
        pickup.give = longKey;
        pickup.prompt = QString(40, 'P');
        pickup.message = QString(95, 'M');
        pickup.otherwise = QString(90, 'F');
        auto &gate = sample.objects[door].event;
        gate.trigger = "interact";
        gate.id = "gate";
        gate.required = longKey;
        w.setDocument(sample, root.filePath("legacy.picoscene"), {});
        w.select(crate);
        w.inspectorPanel->open();
        QTest::qWait(80);
        CHECK(panel->findChild<QLineEdit *>("PropertyGive")->text() == longKey);
        button("Object Nodes")->click();
        QTest::qWait(70);
        for (auto *cb : w.nodeEditor->findChildren<QCheckBox *>())
            if (cb->text() == "Run once" && cb->isVisible())
            {
                cb->click();
                break;
            }
        auto expected = pickup;
        expected.once = true;
        CHECK(w.scene.objects[crate].event.json() == expected.json());
        CHECK(w.save(false));
        CHECK(readSceneFile(w.file, w.library, saved).isEmpty());
        CHECK(saved.objects[crate].event.json() == expected.json() && saved.objects[door].event.required == longKey);
        CHECK(!w.removeComponent(crate, "interaction", true).isEmpty());
        w.select(-1);
        QTest::qWait(40);
        w.x->setValue(sample.objects[door].position.x());
        CHECK(w.scene.spawn == sample.spawn && playerStartError(w.scene, w.library).isEmpty());
        CHECK(panel->findChild<QLabel *>("PropertyNotice")->text().contains("overlaps"));

        const auto child = properties::key(sample.objects[door]);
        const auto cut = QString(R"({"name":"Lift","duration":1500,"frames":[[0,"camera",0,0,1.4,0,1],[1500,"camera",1,0,2,0,1],[0,"%1",0,0,0,0,1],[1500,"%1",0,0,1,0,1]]})").arg(id);
        for (QString op : {"attach", "cutscene"})
        {
            auto room = sample;
            room.objects[crate].event = {};
            room.objects[door].event = {};
            room.rules = {QJsonArray{"start", "always", "", "stream", "12"},
                          QJsonArray{"start", "always", "", op, op == "attach" ? child + "|" + id : cut}};
            CHECK(validateRules(room.rules, GameKind::Room).isEmpty() && room.checkTargets().isEmpty());
            w.setDocument(room, root.filePath("references.picoscene"), {});
            w.select(crate);
            w.inspectorPanel->open();
            search->clear();
            QTest::qWait(70);
            CHECK(w.nodeEditor->ruleForProp(QUuid(id)) >= 0);
            button("Behaviour")->setChecked(true);
            button("Performance")->setChecked(true);
            QStringList labels;
            for (auto *l : panel->findChildren<QLabel *>())
                if (l->isVisible())
                    labels << l->text();
            CHECK(labels.join(" ").contains("Rule 2") && labels.join(" ").contains("Resident · gameplay reference"));
            CHECK(!SceneryPlan(room).pages(room.objects[crate], w.library.value("crate")));
        }
        // Verify direct editing and removal from a saved graph with shared FX.
        const QString fx = "LongSoundEffect|95|660,880,1320";
        sample.rules = {QJsonArray{"object:" + id, "always", "", "sound", fx},
                        QJsonArray{"contact:" + id, "always", "", "sound", fx},
                        QJsonArray{"start", "always", "", "machine", id + "|idle;idle,use,active,-,0;active,use,idle,-,0"},
                        QJsonArray{"start", "always", "", "guard", id + "|" + actorDefault("guard")}};
        auto graph = logic::fromRules(sample.rules);
        CHECK(logic::shareValue(graph, 2, 5).isEmpty());
        sample.nodeLayout = logic::encode(graph);
        CHECK(validateRules(sample.rules, GameKind::Room).isEmpty());
        w.setDocument(sample, root.filePath("components.picoscene"), {});
        w.select(door);
        w.inspectorPanel->open();
        QTest::qWait(50);
        list->scrollToItem(list->item(crate + 1));
        list->customContextMenuRequested(list->visualItemRect(list->item(crate + 1)).center());
        choosePopup("Object Properties");
        QTest::qWait(60);
        CHECK(w.selected == crate);
        for (QString term : {"Success FX", "Denied FX", "Contact FX", "state machine", "Object Nodes", "Asset Editor", "Field of view", "Rotation X"})
        {
            search->setText(term);
            bool found = false;
            for (auto *b : panel->findChildren<QToolButton *>("PropertySection"))
                found |= b->isVisible();
            CHECK(found);
        }
        CHECK(panel->findChild<QDoubleSpinBox *>("MotionField3")->maximum() == 20);
        CHECK(panel->findChild<QDoubleSpinBox *>("MotionField1")->minimum() == 1);
        search->setText("state machine");
        auto *state = panel->findChild<QComboBox *>("PropertyInitialState");
        w.activateWindow();
        QTest::qWait(60);
        state->setFocus();
        QTest::qWait(30);
        CHECK(state->isVisible() && state->hasFocus());
        QTest::keyClick(state, Qt::Key_F10, Qt::ShiftModifier);
        auto *popup = qobject_cast<QMenu *>(QApplication::activePopupWidget());
        CHECK(popup);
        QString editState;
        for (auto *a : popup->actions())
            if (a->text().startsWith("Edit states"))
                editState = a->text();
        CHECK(!editState.isEmpty());
        choosePopup(editState);
        tool(w, "State machine")->reject();
        QTest::qWait(60);
        CHECK(w.scene.rules == sample.rules && !w.nodeEditor->pending());
        button("Edit state machine")->click();
        auto *form = tool(w, "State machine");
        form->findChild<QLineEdit *>()->setText("active");
        form->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Ok)->click();
        CHECK(w.nodeEditor->apply());
        CHECK(properties::binding(w.scene.rules, id, {"machine"}).value.startsWith("active;"));
        w.history.undo();
        QTest::qWait(60);
        CHECK(w.scene.rules == sample.rules);
        auto *removeComponent = panel->findChild<QPushButton *>("RemoveComponent");
        CHECK(removeComponent && removeComponent->isVisible());
        for (bool apply : {false, true})
        {
            removeComponent->menu()->popup(removeComponent->mapToGlobal(QPoint()));
            QTimer::singleShot(30, &w, [apply]
                               {
                auto *box=qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
                CHECK(box);box->button(apply?QMessageBox::Yes:QMessageBox::Cancel)->click(); });
            choosePopup("Remove State machine…");
            QTest::qWait(60);
            CHECK((properties::binding(w.scene.rules, id, {"machine"}).index < 0) == apply);
        }
        w.history.undo();
        QTest::qWait(70);
        CHECK(w.scene.nodeLayout == sample.nodeLayout);
        w.nodePanel->toggleAction()->setChecked(false);
        w.resize(900, 650);
        w.resizeDocks({ins}, {238}, Qt::Horizontal);
        search->setText("Audio");
        QTest::qWait(80);
        auto *fxButton = button("Interaction FX…");
        CHECK(fxButton->width() >= fxButton->minimumSizeHint().width() && fxButton->toolTip().contains("Shared with"));
        CHECK(w.inspectorPanel->findChild<QScrollArea *>()->horizontalScrollBar()->maximum() == 0);
        capture("property-audio", ins);
        fxButton->click();
        QTest::qWait(70);
        auto *track = w.audio->findChild<QLineEdit *>("TrackName");
        CHECK(track && track->text() == "LongSoundEffect");
        track->selectAll();
        QTest::keyClicks(track, "Changed");
        fxButton->click();
        QTest::qWait(60);
        CHECK(track->text() == "Changed");
        for (bool apply : {false, true})
        {
            QTimer::singleShot(30, &w, [apply]
                               {
                auto *box=qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
                CHECK(box && box->text().startsWith("Also update these linked sounds?"));
                box->button(apply?QMessageBox::Yes:QMessageBox::Cancel)->click(); });
            use->click();
            QTest::qWait(80);
            for (int i : {0, 1})
                CHECK(w.scene.rules[i].toArray()[4].toString().startsWith(apply ? "Changed|" : "LongSoundEffect|"));
        }
        w.history.undo();
        QTest::qWait(50);
        CHECK(w.scene.rules == sample.rules && w.scene.nodeLayout == sample.nodeLayout);
        // Inspect a different target from the open list without assigning it.
        search->setText("Open target");
        w.activateWindow();
        QTest::qWait(80);
        auto *targets = panel->findChild<QComboBox *>("PropertyTarget");
        const int row = targets->findData(child);
        CHECK(row > 0 && targets->currentIndex() == 0);
        const auto history = w.history.index();
        for (bool inspect : {false, true})
        {
            targets->showPopup();
            QTest::qWait(50);
            auto *view = targets->view();
            const auto idx = targets->model()->index(row, 0);
            view->scrollTo(idx);
            const auto point = view->visualRect(idx).center();
            if (inspect)
            {
                QContextMenuEvent rightClick(QContextMenuEvent::Mouse, point, view->viewport()->mapToGlobal(point));
                QApplication::sendEvent(view->viewport(), &rightClick);
            }
            else
            {
                view->setCurrentIndex(idx);
                view->setFocus();
                QTest::keyClick(view, Qt::Key_Menu);
            }
            auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
            CHECK(menu && menu->actions().first()->text().contains("Vault entrance"));
            if (inspect)
                choosePopup(menu->actions().first()->text());
            else
            {
                QTest::keyClick(menu, Qt::Key_Escape);
                targets->hidePopup();
            }
            QTest::qWait(60);
            CHECK(w.selected == (inspect ? door : crate) && w.history.index() == history && w.scene.objects[crate].event.openTarget.isNull());
        }
        // A cloned room can have the same object UUID before the queued refresh.
        w.select(door);
        QTest::qWait(60);
        auto *oldName = panel->findChild<QLineEdit *>("InstanceName");
        oldName->setText("Previous room draft");
        oldName->setModified(true);
        panel->schedule();
        w.scene.objects[door].instanceName = "Other room";
        w.resetScene();
        w.select(door);
        oldName->editingFinished();
        QTest::qWait(60);
        CHECK(w.scene.objects[door].instanceName == "Other room");
        CHECK(oldName->text() == "Other room" && !oldName->isModified());
        CHECK(w.history.index() == 0);
    }

    static void workflow(const QDir &root)
    {
        Editor w;
        w.resize(1320, 875);
        w.show();
        QTest::qWait(100);
        auto open = [&]
        {
            w.dashboardAction->trigger();
            QTest::qWait(90);
            CHECK(w.dashboardView && w.dashboardView->isVisible());
            CHECK(!QApplication::activeModalWidget());
        };
        auto capture = [&](QString name)
        {
            const auto dir = qEnvironmentVariable("DASH_CAPTURE");
            if (!dir.isEmpty())
                CHECK(w.grab().save(QDir(dir).filePath(name + ".png")));
        };
        auto button = [&](QString name) -> QAbstractButton *
        {
            for (auto *b : w.dashboardView->findChildren<QAbstractButton *>())
                if (b->isVisible() && (b->accessibleName() == name || b->text() == name))
                    return b;
            qFatal("Missing dashboard action %s", qPrintable(name));
        };
        auto click = [&](QString name)
        {
            auto *b = button(name);
            CHECK(b->isEnabled());
            QTest::mouseClick(b, Qt::LeftButton);
            QTest::qWait(80);
        };
        open();
        QPointer<QComboBox> picker;
        for(auto *choice:w.dashboardView->findChildren<QComboBox*>())
            if(choice->accessibleName()=="Workflow stage")picker=choice;
        CHECK(picker && !picker->isVisible());
        capture("dashboard-start");
        CHECK(button("New Game…") && button("Examples…"));
        click("Back to editor");
        CHECK(!picker);
        w.newProject(false, Starter::Exploration, root.filePath("Beacon Run"));
        w.select(-1);
        QTest::qWait(100);
        const auto initial = w.saveState(1);
        open();
        capture("project-dashboard");
        CHECK(button("Levels and player start")->accessibleDescription().contains("2 of 2"));
        CHECK(button("Victory condition")->accessibleDescription().contains("Finish"));
        for (auto name : {"Project", "Assets", "World", "Gameplay", "Interface", "Test", "Publish"})
            click(name);
        capture("dashboard-publish");
        click("Overview");
        w.activateWindow();
        QTest::qWait(50);
        QTest::keyClick(w.dashboardView, Qt::Key_Escape);
        QTest::qWait(70);
        CHECK((!w.dashboardView || !w.dashboardView->isVisible()) && w.saveState(1) == initial);
        CHECK(w.budgetIndicator->text().contains("KiB"));
        open();
        w.resize(960, 720);
        QTest::qWait(120);
        capture("dashboard-medium");
        w.resize(640, 720);
        QTest::qWait(120);
        capture("dashboard-small");
        w.resize(1320, 875);
        QTest::qWait(90);
        click("Compatibility check");
        CHECK(w.buildLog.contains("Build check passed"));
        CHECK(!w.dashboardView || !w.dashboardView->isVisible());
        w.buildWindow->reject();
        QTest::qWait(80);
        open();
        CHECK(button("Compatibility check")->accessibleDescription().contains("Passed"));
        capture("dashboard-checked");
        auto zip = root.filePath("BeaconRun.zip");
        click("Publish");
        choose(zip);
        click("Save, check and package…");
        CHECK(w.checkRevision == w.revision && w.packageRevision == w.revision);
        CHECK(w.buildLog.contains("Package ready") && QFileInfo(zip).isFile());
        w.buildWindow->reject();
        QTest::qWait(70);
        open();
        CHECK(button("Player package")->accessibleDescription() == "BeaconRun.zip");
        click("Music and sound");
        CHECK(w.audioPanel->isVisible());
        w.audioPanel->toggleAction()->setChecked(false);
        w.beforeEdit("Move player");
        w.scene.spawn += QPointF(.1, 0);
        w.edit(true);
        open();
        CHECK(!button("Compatibility check")->accessibleDescription().contains("Passed"));
        CHECK(!button("Player package")->accessibleDescription().contains(".zip"));
        click("Save");
        CHECK(!w.isWindowModified());
        open();
        click("World");
        click("Duplicate level…");
        {
            auto *dialog = tool(w, "Duplicate level");
            dialog->findChild<QLineEdit *>("LevelName")->setText("Cave");
            dialog->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Ok)->click();
        }
        CHECK(w.file.endsWith("/scenes/Cave.picoscene"));
        open();
        click("World");
        click("New level…");
        {
            auto *dialog = tool(w, "New level");
            dialog->findChild<QLineEdit *>("LevelName")->setText("Pier");
            dialog->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Ok)->click();
        }
        CHECK(w.file.endsWith("/scenes/Pier.picoscene"));
        w.newProject(false, Starter::Tiles, root.filePath("Gem Trail"));
        QTest::qWait(150);
        open();
        capture("dashboard-tiles");
        click("Assets");
        click("Game and sprites…");
        CHECK(w.toolShelf->panel->isVisible());
    }

    static void otherDocks()
    {
        auto prefs = workspaceSettings();
        for (auto tool : {&Editor::audioPanel, &Editor::designerPanel, &Editor::helpPanel, &Editor::playInspector})
        {
            {
                Editor w;
                w.resize(1610, 1080);
                w.show();
                (w.*tool)->open();
                QTest::qWait(100);
                CHECK(w.close());
            }
            {
                Editor w;
                w.show();
                QTest::qWait(100);
                auto *panel = w.*tool;
                dragDivider(w, panel, 50, true);
                dragDivider(w, panel, -50);
                panel->toggleAction()->setChecked(false);
                QTest::qWait(60);
                panel->open();
                QTest::qWait(80);
                dragDivider(w, panel, 50);
                dragDivider(w, panel, -50, true);
            }
            prefs.remove("canvas");
            prefs.remove("panels");
        }
        {
            Editor w;
            w.resize(1610, 1080);
            w.show();
            w.showBudget();
            QTest::qWait(100);
            CHECK(w.close());
        }
        Editor w;
        w.show();
        w.showBudget();
        QTest::qWait(100);
        dragDivider(w, w.toolShelf->panel, 45, true);
        dragDivider(w, w.toolShelf->panel, -45);
        w.toolShelf->clearTools();
        for (auto *dock : {w.roomsDock, w.problems, static_cast<QDockWidget *>(w.terrainPanel)})
        {
            dock->show();
            QTest::qWait(100);
            dragDivider(w, dock, 45);
            dragDivider(w, dock, -45);
            dock->hide();
        }
    }

    static void dockRestart()
    {
        auto prefs = workspaceSettings();
        CHECK(QFileInfo(prefs.fileName()).dir().absolutePath() ==
              QDir(qEnvironmentVariable("XDG_CONFIG_HOME")).filePath("PicoGameEngine"));
        // Tests run with an isolated settings directory. Exercise real closeEvent
        // and constructor serialization, including the native Qt splitter state.
        const QSize desktop(2110, 1398);
        using Layout = QMap<QString, QRect>;
        auto layout = [](Editor &w)
        {
            Layout result;
            for (auto *dock : w.findChildren<QDockWidget *>(QString(), Qt::FindDirectChildrenOnly))
                if (dock->isVisible() && !dock->isFloating())
                    result[dock->objectName()] = dock->geometry();
            return result;
        };
        auto dock = [](CanvasPanel *panel, QString command)
        {
            panel->open();
            for (auto *action : panel->findChildren<QAction *>())
                if (action->text() == command)
                {
                    action->trigger();
                    auto *parent = qobject_cast<QDockWidget *>(panel->parentWidget());
                    CHECK(parent);
                    return parent;
                }
            qFatal("Missing panel action %s", qPrintable(command));
        };
        Layout saved;
        {
            Editor w;
            w.resize(desktop);
            w.show();
            QTest::qWait(50);
            const bool quad = w.quad->isChecked(), map = w.mapDock->isHidden();
            const auto ribbon = w.ribbon->state();
            const QString name = "Restart test";
            CHECK(w.useLayout(name, true).isEmpty());
            auto titleIcons = [&] {
                QList<qint64> keys;
                for (auto *dock : {w.mapDock, w.previewDock})
                    for (auto *button : dock->findChildren<QAbstractButton *>(QString(), Qt::FindDirectChildrenOnly))
                        keys.append(button->icon().cacheKey());
                return keys;
            };
            const auto icons = titleIcons();
            CHECK(w.useLayout(name, false).isEmpty() && titleIcons() == icons);
            w.quad->setChecked(!quad);
            CHECK(w.useLayout(name, false).isEmpty());
            CHECK(w.quad->isChecked() == quad && w.mapDock->isHidden() == map);
            QSettings layouts("PicoGameEngine", "SceneStudio");
            const auto prefix = "workspaces/" + studio_commands::key(name) + "/";
            layouts.setValue(prefix + "state", QByteArray("broken"));
            layouts.setValue(prefix + "quad", !quad);
            CHECK(!w.useLayout(name, false).isEmpty());
            CHECK(w.quad->isChecked() == quad && w.mapDock->isHidden() == map && w.ribbon->state() == ribbon);
            CHECK(!w.useLayout("Unavailable", false).isEmpty());
            CHECK(w.useLayout(name, true).isEmpty());
            auto *objects = dock(w.panels.first(), "Dock Left");
            auto *library = dock(w.libraryPanel, "Dock Left");
            auto *inspector = dock(w.inspectorPanel, "Dock Right");
            auto *nodes = dock(w.nodePanel, "Dock Bottom");
            QTest::qWait(250);
            w.resizeDocks({library, w.previewDock, inspector}, {323, 1413, 362}, Qt::Horizontal);
            w.resizeDocks({nodes, w.previewDock}, {437, 822}, Qt::Vertical);
            w.resizeDocks({objects, library}, {299, 509}, Qt::Vertical);
            QTest::qWait(250);
            saved = layout(w);
            if (saved.size() != 5 || library->width() <= 300 || nodes->height() <= 390)
                qWarning() << "Initial dock layout" << w.size() << saved;
            CHECK(saved.size() == 5 && library->width() > 300 && nodes->height() > 390);
            CHECK(w.close());
        }
        {
            Editor w;
            w.show();
            QTest::qWait(80);
            if (w.size() != desktop || layout(w) != saved)
                qWarning() << "Restarted dock layout" << w.size() << layout(w) << "expected" << saved;
            CHECK(w.size() == desktop && layout(w) == saved);
            dragDivider(w, w.nodePanel, -90, true);
            dragDivider(w, w.nodePanel, 90);
            CHECK(layout(w).value("Dock_NodeEditor") == saved.value("Dock_NodeEditor"));
            // Stacked side docks can round their split by a pixel during a drag.
            saved = layout(w);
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
            CHECK(layout(w) == saved);
            dragDivider(w, w.nodePanel, -90);
            dragDivider(w, w.nodePanel, 90, true);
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
            auto *nodes = qobject_cast<QDockWidget *>(w.nodePanel->parentWidget());
            CHECK(nodes && nodes->height() == saved.value("Dock_NodeEditor").height());
            CHECK(nodes->maximumHeight() > nodes->height() && nodes->minimumHeight() < nodes->height());
            dragDivider(w, w.nodePanel, -90, true);
            dragDivider(w, w.nodePanel, 90, true);
            for (auto *panel : {w.panels.first(), w.libraryPanel, w.inspectorPanel})
            {
                dragDivider(w, panel, 40, true);
                dragDivider(w, panel, -40);
                panel->toggleAction()->setChecked(false);
                QTest::qWait(60);
                panel->open();
                QTest::qWait(80);
                dragDivider(w, panel, 40);
                dragDivider(w, panel, -40, true);
            }
        }
        prefs.remove("canvas");
        prefs.remove("panels");
        const auto screenshots = qEnvironmentVariable("STUDIO_TEST_SCREENSHOTS");
        if (!screenshots.isEmpty())
        {
            Editor w;
            QTemporaryDir project;
            CHECK(project.isValid());
            w.newProject(false, Starter::Exploration, QDir(project.path()).filePath("Beacon Run"));
            w.resize(1540, 930);
            w.show();
            auto capture = [&](QString name, QWidget *widget)
            {
                QTest::qWait(175);
                CHECK(widget->grab().save(QDir(screenshots).filePath(name + ".png")));
            };
            w.select(-1);
            capture("canvas-workspace", &w);
            w.ribbon->tabs->setCurrentIndex(SceneRibbon::Gameplay);
            capture("gameplay-toolbar", w.ribbon);
            w.ribbon->tabs->setCurrentIndex(SceneRibbon::Design);
            w.helpPanel->open();
            capture("help-docked", &w);
            w.helpPanel->toggleAction()->setChecked(false);
            w.resize(1050, 770);
            w.changeView(2);
            w.openLibrary();
            capture("compact-split", &w);
            w.changeView(0);
            w.resize(1540, 930);
            w.assetBrowser->findAsset("house");
            capture("library", &w);
            w.inspectorPanel->open();
            w.assetBrowser->findChild<QLineEdit *>()->setText("crate");
            w.select(2);
            capture("floating-panels", &w);
            w.assetBrowser->findChild<QLineEdit *>()->clear();
            auto *library = dock(w.libraryPanel, "Dock Left");
            auto *inspector = dock(w.inspectorPanel, "Dock Right");
            QTest::qWait(250);
            w.resizeDocks({library, w.previewDock, inspector}, {308, 930, 290}, Qt::Horizontal);
            QTest::qWait(250);
            CHECK(w.grab().save(QDir(screenshots).filePath("docked-panels.png")));
            QTimer::singleShot(100, &w, [&]
                               {
                auto *workspace=dynamic_cast<author::Workspace*>(w.findChild<QWidget*>("AssetWorkspace"));
                CHECK(workspace);
                capture("asset-tools",workspace);
                workspace->leave(); });
            w.openAsset("crate");
        }
    }

    static void behaviorReuse(Editor &host)
    {
        Scene room;
        CHECK(readSceneFile(QFINDTESTDATA("../examples/Timed Gate.picoscene"), host.library, room).isEmpty());
        room.objects[2].instanceName = room.objects[3].instanceName = "Gate";
        auto id = [&](int i)
        { return room.objects[i].id.toString(QUuid::WithoutBraces); };
        room.rules = {
            QJsonArray{"collision:" + id(2) + "|" + id(3), "always", "", "add", "hits=1"},
            QJsonArray{"contact:" + id(4), "always", "", "emit", "shared"},
            QJsonArray{"start", "always", "", "emit", "shared"},
            QJsonArray{"signal:shared", "always", "", "call", "bonus"},
            QJsonArray{"function:bonus", "always", "", "add", "prize=3"}};
        auto graph = logic::sceneGraph({}, room.rules, GameKind::Room);
        graph[2].note = "Keep the hit counter";
        room.nodeLayout = logic::encode(graph);
        auto stale = room.rules;
        stale[0] = QJsonArray{"collision:" + id(2) + "|" + id(3), "always", "", "add", "hits=2"};
        auto rebound = logic::sceneGraph(room.nodeLayout, stale, GameKind::Room);
        CHECK(rebound[2].value == "hits=2" && rebound[2].note == graph[2].note && rebound[2].id == graph[2].id);
        host.setDocument(room, {}, {});
        host.select(2);
        host.openNodes();
        studio_nodes::Canvas *collisionCanvas = nullptr;
        for (auto *w : host.nodeEditor->findChildren<QWidget *>())
            if (auto *c = dynamic_cast<studio_nodes::Canvas *>(w); c && c->eventTools)
                collisionCanvas = c;
        CHECK(collisionCanvas && collisionCanvas->graph.size() == 2);
        CHECK(collisionCanvas->graph.first().op == "collision" && collisionCanvas->graph.first().value == "Gate #3 / Gate #4");
        CHECK(!collisionCanvas->outcome(0));
        collisionCanvas->eventTools->menu(0, QPoint());
        CHECK(host.nodeEditor->page() == NodeEditor::Page::Rules);
        host.refreshList({2, 3});
        QJsonObject plan;
        CHECK(host.duplicateSelection(false, &plan) == room.objects.size() && host.scene.rules == room.rules);
        CHECK(plan["added"].toArray().size() == 1);
        QAction *preview = nullptr;
        for (auto *action : host.findChildren<QAction *>())
            if (action->text() == "Preview Duplicate…")
                preview = action;
        CHECK(preview && preview->isEnabled());
        for (bool accept : {false, true})
        {
            QTimer::singleShot(0, &host, [accept]
                               {
                auto *box=qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
                CHECK(box && box->text().contains("Existing props and rules stay in place."));
                CHECK(box->detailedText().contains("(copy)") && box->detailedText().contains("hits=1"));
                box->button(accept?QMessageBox::Ok:QMessageBox::Cancel)->click(); });
            preview->trigger();
            if (!accept)
                CHECK(serialize(host.scene) == serialize(room));
        }
        CHECK(host.scene.rules.size() == 6);
        for (int i = 9; i <= 10; ++i)
            CHECK(host.scene.rules.last().toArray()[0].toString().contains(
                host.scene.objects[i].id.toString(QUuid::WithoutBraces)));
        CHECK(logic::decode(host.scene.nodeLayout).last().note == graph[2].note);
        host.history.undo();
        CHECK(serialize(host.scene) == serialize(room));
        host.select(2);
        host.refreshList({2, 4});
        CHECK(host.copyBehavior(2, true, &plan).isEmpty() && host.scene.rules == room.rules);
        CHECK(plan["removed"].toArray().size() == 1 && plan["shared"].toArray().size() == 2);
        CHECK(host.copyBehavior(2, false).isEmpty() && host.copyBehavior(2, false).isEmpty());
        CHECK(host.scene.rules.size() == 5 && host.scene.rules.last().toArray()[0] == "collision:" + id(4) + "|" + id(3));
        CHECK(host.scene.rules.contains(room.rules[3]) && host.scene.rules.contains(room.rules[4]));
        Scene part;
        CHECK(makePrefab(room, {2, 3}, part).isEmpty());
        room.nodeLayout = {};
        const auto ids = logic::sceneGraph({}, room.rules, GameKind::Room);
        QSet<int> added;
        for (int i = 0; i < 10; ++i)
            CHECK(insertPrefab(room, part, {double(i), 1}, added).isEmpty());
        CHECK(room.rules.size() == 15 && room.checkTargets().isEmpty());
        graph = logic::decode(room.nodeLayout);
        for (int i = 0; i < ids.size(); ++i)
            CHECK(ids[i].id == graph[i].id);
        host.setDocument(Scene{}, {}, {});
    }

    static void liveNodes(Editor &host)
    {
        host.setDocument(starterScene(), {}, {});
        host.nodePanel->open();
        host.nodeEditor->showSceneRules();
        QTest::qWait(50);
        auto *feedback = host.nodeEditor->findChild<QLabel *>("NodeFeedback");
        QAction *live = nullptr;
        for (auto *action : host.findChildren<QAction *>())
            if (action->text() == "Live node updates")
                live = action;
        studio_nodes::Canvas *canvas = nullptr;
        for (auto *widget : host.nodeEditor->findChildren<QWidget *>())
            if (auto *c = dynamic_cast<studio_nodes::Canvas *>(widget); c && !c->eventTools)
                canvas = c;
        CHECK(canvas && feedback && live && !live->isChecked());
        const QJsonArray rows{QJsonValue(QJsonArray{"signal:ping", "always", "", "add", "coins=1"})};
        canvas->append(studio_nodes::fromRules(rows));
        CHECK(host.nodeEditor->pending() && host.scene.rules.isEmpty());
        live->trigger();
        CHECK(host.scene.rules == rows && !host.nodeEditor->pending() && host.isWindowModified());
        host.history.undo();
        CHECK(host.scene.rules.isEmpty() && canvas->graph.isEmpty());
        host.history.redo();
        CHECK(host.scene.rules == rows && !canvas->graph.isEmpty());
        host.play->click();
        CHECK(host.playView()->isPlaying());
        auto *state = host.playView()->liveState();
        state->room.cues << "ping";
        QTest::qWait(120);
        CHECK(state->counters.value("coins") == 1);
        canvas->checkpoint();
        canvas->graph.last().value = "coins=3";
        canvas->refresh();
        CHECK(host.playView()->isPlaying() && !host.nodeEditor->pending());
        state->room.cues << "ping";
        QTest::qWait(120);
        CHECK(state->counters.value("coins") == 4);
        const auto valid = host.scene.rules;
        canvas->checkpoint();
        canvas->graph.last().input = -1;
        canvas->refresh();
        CHECK(host.nodeEditor->pending() && host.scene.rules == valid && feedback->isVisible());
        CHECK(feedback->text().contains("Connect the red input"));
        state->room.cues << "ping";
        QTest::qWait(120);
        CHECK(state->counters.value("coins") == 7);
        host.stop->click();
        host.play->click();
        CHECK(!host.playView()->isPlaying() && canvas->current() == canvas->graph.size() - 1);
        host.buildLog = "Build check passed";
        host.buildApp(Editor::BuildTarget::Check);
        CHECK(host.buildLog.contains("did not run") && !host.buildLog.contains("passed"));
        host.buildWindow->reject();
        const auto screenshots = qEnvironmentVariable("STUDIO_TEST_SCREENSHOTS");
        if (!screenshots.isEmpty())
        {
            host.nodeEditor->showSceneRules();
            QTest::qWait(90);
            CHECK(host.nodeEditor->grab().save(QDir(screenshots).filePath("live-nodes.png")));
        }
        host.scanProblems();
        CHECK(host.problems->isVisible() && host.issues.size() >= 2 && host.retryButton->isVisible());
        const auto edits = host.nodeEditor->draftData();
        CHECK(edits.contains("graph"));
        {
            SceneRecovery saved;
            CHECK(saved.snapshot({}, {}, serialize(host.scene, host.library), edits));
        }
        auto records = SceneRecovery::available();
        CHECK(records.size() == 1);
        SceneRecovery reader;
        QString file, project, error;
        Scene restored;
        Library library = host.library;
        QJsonObject draft;
        CHECK(reader.claim(records.first(), file, project, library, restored, error, &draft));
        CHECK(draft == edits && restored.rules == valid);
        reader.clear();
        // Exercise the same restoration path that a reopened editor uses.
        {
            Editor recovered;
            recovered.setDocument(restored, {}, {});
            recovered.nodeEditor->restoreDraft(draft);
            CHECK(recovered.nodeEditor->pending() && recovered.nodeEditor->draftData() == draft);
            recovered.scanProblems();
            CHECK(recovered.issues.size() >= 2 && recovered.scene.rules == valid);
        }
        host.locateIssue(host.issues.first());
        CHECK(canvas->current() == canvas->graph.size() - 1);
        if (!screenshots.isEmpty())
        {
            QTest::qWait(100);
            CHECK(host.problems->grab().save(QDir(screenshots).filePath("problems.png")));
        }
        canvas->history(true);
        CHECK(!host.nodeEditor->pending() && host.scene.rules == valid && host.nodeEditor->blockingIssue().isEmpty());
        live->trigger();
        CHECK(!feedback->isVisible());
        host.scanProblems();
        // The fixture sends ping from the test harness, so its unused-handler warning remains.
        CHECK(std::all_of(host.issues.cbegin(), host.issues.cend(), [](const auto &i)
                          { return i.warning; }));
        host.retryButton->click();
        CHECK(host.buildLog.contains("Build check passed") && host.buildReports.size() >= 2);
        host.buildWindow->reject();
        host.problems->hide();
    }

    static void workflows(Editor &host, const QDir &sandbox)
    {
        host.setDocument(starterScene(), {}, {});
        auto action = [&](QString name) -> QAction *
        {
            for (auto *a : host.findChildren<QAction *>())
                if (a->text() == name)
                    return a;
            qFatal("Missing action %s", qPrintable(name));
        };
        auto *debug = action("Debug Scene");
        CHECK(debug->shortcut() == QKeySequence(Qt::Key_F7));
        CHECK(action("World Map…")->shortcut() == QKeySequence("Ctrl+Shift+M"));
        CHECK(action("Play Game")->shortcut() == QKeySequence(Qt::Key_F9));
        CHECK(action("Check Game Compatibility")->shortcut() == QKeySequence(Qt::Key_F8));
        CHECK(action("Package and Reveal")->shortcut() == QKeySequence("Ctrl+Shift+F8"));
        CHECK(!studio_commands::conflict(&host, debug, QKeySequence(Qt::Key_F9)).isEmpty());
        host.roomsDock->show();
        debug->trigger();
        CHECK(host.preview->isPlaying());
        host.focusGame->trigger();
        CHECK(host.roomsDock->isHidden());
        host.stop->click();
        CHECK(!host.roomsDock->isHidden() && !host.focusGame->isChecked());
        host.roomsDock->hide();
        host.playInspector->toggleAction()->setChecked(false);
        action("Command palette…")->trigger();
        QTest::qWait(60);
        {
            auto *d = visibleTool("CommandPalette");
            auto *input = d->findChild<QLineEdit *>();
            CHECK(input);
            input->setText("project");
            auto *results = d->findChild<QListWidget *>();
            CHECK(results && results->count() > 1);
            const auto dir = qEnvironmentVariable("STUDIO_TEST_SCREENSHOTS");
            if (!dir.isEmpty())
                CHECK(d->grab().save(QDir(dir).filePath("commands.png")));
            action("Command palette…")->trigger();
            CHECK(visibleTool("CommandPalette") == d && input->text() == "project");
            d->reject();
        }
        action("Save layout…")->trigger();
        auto *save = tool(host, "Save layout");
        save->findChild<QComboBox *>()->setEditText("Studio test");
        save->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Apply)->click();
        CHECK(!save->isVisible());
        host.roomsDock->show();
        action("Restore layout…")->trigger();
        auto *restore = tool(host, "Restore layout");
        restore->findChild<QComboBox *>()->setCurrentText("Studio test");
        restore->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Apply)->click();
        CHECK(host.roomsDock->isHidden());
        host.startGame->trigger();
        QTest::qWait(60);
        {
            auto *form = host.toolShelf->form(host.toolShelf->currentIndex());
            auto *presets = form->findChild<QListWidget *>();
            CHECK(!QApplication::activeModalWidget() && presets && presets->count() == 4);
            CHECK(presets->item(0)->text() == "3D Scene" && presets->item(1)->text() == "2D Tile Map");
            CHECK(presets->item(2)->text() == "2D Point and Click Adventure");
            form->findChild<QLineEdit *>("ProjectLocation")->setText(sandbox.path());
            auto *field = form->findChild<QLineEdit *>("ProjectName");
            field->setText("../bad");
            for (auto *button : form->findChildren<QPushButton *>())
                if (button->text() == "Create Project")
                    CHECK(!button->isEnabled());
            field->setText("Cancelled");
            form->reject();
            CHECK(!QFileInfo::exists(sandbox.filePath("Cancelled")));
        }
        host.exampleGames->trigger();
        QTest::qWait(60);
        {
            auto *form = host.toolShelf->form(host.toolShelf->currentIndex());
            auto *games = form->findChild<QListWidget *>();
            CHECK(!QApplication::activeModalWidget() && games && games->count() == 20 && games->findItems("Beat Foundry", Qt::MatchExactly).size() == 1);
            const auto midnight = games->findItems("Neon Harbor - Midnight Run", Qt::MatchExactly);
            CHECK(midnight.size() == 1 && !midnight.first()->icon().isNull());
            games->setCurrentItem(midnight.first());
            CHECK(form->findChild<QLineEdit *>("ProjectName")->text() == "MidnightRun");
            const auto harbor = games->findItems("Neon Harbor", Qt::MatchExactly);
            CHECK(harbor.size() == 1 && !harbor.first()->icon().isNull());
            games->setCurrentItem(harbor.first());
            CHECK(form->findChild<QLineEdit *>("ProjectName")->text() == "Neon Harbor");
            CHECK(!form->findChild<QComboBox *>("TargetBoard")->isVisible());
            const auto honey = games->findItems("Honeybound", Qt::MatchExactly);
            CHECK(honey.size() == 1 && !honey.first()->icon().isNull());
            games->setCurrentItem(honey.first());
            CHECK(form->findChild<QLineEdit *>("ProjectName")->text() == "Honeybound");
            CHECK(!form->findChild<QComboBox *>("TargetBoard")->isVisible());
            const auto village = games->findItems("Medieval Village", Qt::MatchExactly);
            CHECK(village.size() == 1 && !village.first()->icon().isNull());
            const auto rebuilt = games->findItems("King Rebuilt", Qt::MatchExactly);
            CHECK(rebuilt.size() == 1 && !rebuilt.first()->icon().isNull());
            games->setCurrentItem(rebuilt.first());
            CHECK(form->findChild<QLineEdit *>("ProjectName")->text() == "King Rebuilt");
            CHECK(!form->findChild<QComboBox *>("TargetBoard")->isVisible());
            CHECK(games->findItems("A Slightly Dead King", Qt::MatchExactly).size() == 1);
            CHECK(games->findItems("Moon Vault", Qt::MatchExactly).size() == 1);
            CHECK(games->findItems("Candlelight", Qt::MatchExactly).size() == 1);
            const auto exploration = games->findItems("Beacon Run", Qt::MatchExactly);
            CHECK(exploration.size() == 1);
            games->setCurrentItem(exploration.first());
            form->findChild<QLineEdit *>("ProjectLocation")->setText(sandbox.path());
            form->findChild<QLineEdit *>("ProjectName")->setText("Quick Start");
            form->findChild<QLineEdit *>("ProjectAuthor")->setText("Harbor Studio");
            form->findChild<QLineEdit *>("ProjectVersion")->setText("1.0");
            auto *target = form->findChild<QComboBox *>("TargetBoard");
            CHECK(target && target->currentData().toInt() == -1 && target->findData(22) < 0);
            target->setCurrentIndex(target->findData(3));
            QPushButton *quick = nullptr;
            for (auto *button : form->findChildren<QPushButton *>())
                if (button->text() == "Create and Play")
                    quick = button;
            CHECK(quick && quick->isVisible() && quick->isEnabled() && !quick->icon().isNull());
            const auto dir = qEnvironmentVariable("STUDIO_TEST_SCREENSHOTS");
            if (!dir.isEmpty())
                CHECK(host.grab().save(QDir(dir).filePath("create-play.png")));
            quick->click();
        }
        CHECK(host.preview->isPlaying() && projectScenes(host.project).size() >= 2);
        auto info = projectInfo(host.project);
        CHECK(info["title"] == "Quick Start" && info["author"] == "Harbor Studio" && info["version"] == "1.0");
        CHECK(!GameTarget::read(info).automatic && GameTarget::read(info).display.id == 3);
        host.stop->click();
        auto rooms = projectScenes(host.project);
        rooms.removeAll(relativeProjectScene(host.project, host.file));
        auto path = rooms.first();
        host.openRoom(path);
        CHECK(relativeProjectScene(host.project, host.file) == path);
        auto draft = QJsonObject{{"start", QJsonObject{{"kind", "start"}, {"to", QJsonArray{""}}}}};
        host.nodeEditor->flowEditor->restoreDraft(draft);
        CHECK(host.nodeEditor->draftData()["flow"].toObject() == draft);
        host.scanProblems();
        CHECK(!host.issues.isEmpty());
        host.setDocument(starterScene(), {}, {});
        CHECK(!host.nodeEditor->pending());
        ObjectEvent pickup;
        pickup.trigger = "touch";
        pickup.id = "initial";
        pickup.give = "Coin";
        host.scene.objects[0].event = pickup;
        host.select(0);
        host.changeSelection({0, 1, 2}, SelectOperation::Replace);
        const auto initial = serialize(host.scene, host.library);
        QTimer::singleShot(50, &host, []
                           {
            auto *ask=qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
            CHECK(ask && ask->text().startsWith("Replace the behavior on "));
            ask->button(QMessageBox::Ok)->click(); });
        host.batchProps();
        CHECK(host.scene.objects[1].event.give == "Coin" && host.scene.objects[2].event.give == "Coin");
        CHECK(!host.scene.objects[1].event.id.isEmpty() && host.scene.objects[1].event.id != host.scene.objects[2].event.id);
        host.history.undo();
        CHECK(serialize(host.scene, host.library) == initial);
        QJsonObject graph{
            {"start", QJsonObject{{"kind", "start"}, {"to", QJsonArray{"a"}}}},
            {"a", QJsonObject{{"kind", "fade"}, {"to", QJsonArray{"b"}}}},
            {"b", QJsonObject{{"kind", "fade"}, {"to", QJsonArray{"a"}}}},
            {"c", QJsonObject{{"kind", "splash"}, {"to", QJsonArray{""}}}}};
        auto issues = studio_checks::projectIssues({}, {}, host.scene, host.library, &graph);
        CHECK(issues.size() >= 3);
        CHECK(std::any_of(issues.begin(), issues.end(), [](auto i)
                          { return i.cycle.size() == 2; }));
        PlayState state;
        QSet<QString> items;
        QString message, ending;
        RuleContext ctx{items, message, ending};
        ctx.run(QJsonArray{QJsonValue(QJsonArray{"start", "count", "Key=2", "finish", "done"})}, "start", state);
        CHECK(ending.isEmpty() && state.executionLog.first().contains("Key=2 · actual 0"));
        for (int i = 0; i < 130; ++i)
            state.record(QString::number(i));
        CHECK(state.executionLog.size() == 120 && state.executionLog.first() == "129");
        state.slot = "test";
        CHECK(state.readSlot("missing").isEmpty() && state.slotError.contains("No save"));
        CHECK(!state.writeSlot("big", QJsonObject{{"field", QString(66000, 'x')}}) && state.slotError.contains("64 KiB"));
        CHECK(state.writeSlot("test", QJsonObject{{"key", 1}}) && state.slotError.isEmpty());
        CHECK(state.readSlot("test")["key"] == 1);
        const auto root = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + "/play-saves";
        QFile damaged(root + "/" + QCryptographicHash::hash("test", QCryptographicHash::Sha256).toHex() + "-test.json");
        CHECK(damaged.open(QIODevice::WriteOnly));
        damaged.write("{");
        damaged.close();
        CHECK(state.readSlot("test").isEmpty() && state.slotError.contains("Corrupt"));
    }

    static void logging(Editor &host)
    {
        QFile log(StudioLog::path());
        CHECK(log.open(QIODevice::ReadWrite) && log.readAll().contains("started on"));
        CHECK(log.resize(1024 * 1024));
        log.close();
        qWarning("Diagnostic rotation test");
        CHECK(QFile::exists(StudioLog::path() + ".1"));
        for (auto *action : host.findChildren<QAction *>())
        {
            if (action->text() != "View Log…")
                continue;
            action->trigger();
            auto *dialog = tool(host, "Studio Log");
            auto *text = dialog->findChild<QPlainTextEdit *>();
            CHECK(text && text->isReadOnly() && text->toPlainText().contains("Diagnostic rotation test"));
            qInfo("Diagnostic refresh test");
            for (auto *b : dialog->findChildren<QPushButton *>())
                if (b->text() == "Refresh")
                    b->click();
            CHECK(text->toPlainText().contains("Diagnostic refresh test"));
            dialog->accept();
            return;
        }
        qFatal("Missing View Log command");
    }

    static void textures(Editor &host, const QDir &root)
    {
        Library library;
        author::Workspace w(&host, library, {}, -1);
        w.setGeometry(host.rect());
        w.show();
        bool foundNew = false;
        for (auto *b : w.findChildren<QAbstractButton *>())
            if (b->text() == "New")
            {
                CHECK(studio_hints::describe(b, {}).contains("empty"));
                foundNew = true;
            }
        CHECK(foundNew);
        w.selection->setCurrentIndex(author::Islands);
        w.tabs->setCurrentIndex(author::TextureMode);
        CHECK(w.currentPick().mode == author::Triangles && w.currentPick().items.isEmpty());
        auto click = [&](const QString &label)
        {
            for (auto *b : w.findChildren<QPushButton *>())
                if (b->text() == label || b->accessibleName() == label)
                {
                    b->click();
                    return;
                }
            qFatal("Missing command %s", qPrintable(label));
        };
        auto &doc = w.state.doc;
        CHECK(doc.mesh.isEmpty() && !w.state.generating());
        w.startGenerator();
        CHECK(doc.mesh.isEmpty() && w.state.generating());
        w.regenerate(author::generators().first().defaults());
        w.tabs->setCurrentIndex(author::TextureMode);
        const auto recipe = doc.generator;
        CHECK(!recipe.isEmpty() && doc.mapped);
        const auto originalUVs = doc.compile("Tree", false).uv;
        const auto generatedRevision = w.revision;
        w.wholeUV->setChecked(true);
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
        for (auto command : {"Project UVs", "Apply UV transform", "Check UVs"})
        {
            click(command);
            CHECK(w.status->text().contains("Create a mesh") && !doc.mapped && w.revision == emptyRevision);
        }
        w.load(nullptr);
        author::primitive(doc.mesh, "Box", 1, {}, 0xffff);
        w.state.pick.all(doc.mesh);
        w.tabs->setCurrentIndex(author::TextureMode);
        click("Apply UV transform");
        CHECK(!doc.mapped && w.revision == 0);
        click("Project UVs");
        CHECK(!doc.mapped && w.revision == 0);
        w.wholeUV->setChecked(true);
        click("Project UVs");
        CHECK(doc.mapped && w.revision == 1);
        w.undo->trigger();
        CHECK(!doc.mapped && w.redo->isEnabled());
        click("Apply UV transform");
        click("Clear face tint");
        CHECK(!doc.mapped && w.redo->isEnabled());
        w.redo->trigger();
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

        w.chooseColor(qRgb(6, 168, 141));
        click("New Texture");
        CHECK(doc.compile("Mapped", false).uv == flat.uv);
        CHECK(doc.texture == author::readTexture(author::textureBytes(doc.texture)));
        const auto unpainted = doc.texture;
        w.inspector->toggleAction()->setChecked(false);
        w.toolsPanel->restore({{"visible", true}, {"placed", true}, {"size", QSize(325, 752)}, {"anchor", QPointF(.37, .65)}});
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
        const auto point = [canvas](int x, int y)
        {
            const auto &r = canvas->pixels;
            return (r.topLeft() + QPointF((x + .5) * r.width() / 64, (y + .5) * r.height() / 64)).toPoint();
        };
        w.chooseColor(qRgb(255, 0, 0));
        for (QString tool : {"Line", "Rectangle", "Pencil", "Brush"})
        {
            for (auto *action : w.brush->actions())
                if (action->text() == tool)
                    action->trigger();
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
        CHECK(doc.texture.size() == QSize(128, 128) && w.textureSize->currentData().toSize() == doc.texture.size());
        w.undo->trigger();
        CHECK(w.textureSize->currentData().toSize() == QSize(64, 64));
        w.redo->trigger();
        CHECK(w.textureSize->currentData().toSize() == QSize(128, 128));
        auto asset = doc.compile("Square", false);
        path = root.filePath("Square.sprite3d");
        CHECK(author::exportAsset(asset, path, true).isEmpty());
        CHECK(importAssets({path, path + ".uv", path + ".rgb565"}, library, errors) == QStringList{asset.key()});
        CHECK(errors.isEmpty() && library[asset.key()].textureHeight() == 128);
        Sprite3D sprite;
        CHECK(sprite.fromPath(path.toUtf8().constData()));
        CHECK(applyMaterial(sprite, asset));
        const uint16_t *data = nullptr;
        uint16_t width = 0, height = 0;
        CHECK(sprite.getTexture(data, width, height) && width == 128 && height == 128);
        Scene scene;
        scene.objects.append(Object{asset.key(), {0, 0}});
        CHECK(generateHeader(scene, library, "Square").contains(".rgb565\", 128, 128)"));
        QFile corrupted(path + ".uv");
        CHECK(corrupted.open(QIODevice::ReadWrite) && corrupted.write("x", 1) == 1);
        corrupted.close();
        CHECK(importAssets({path}, library, errors).isEmpty() && !errors.isEmpty());

        w.uvScale->setValue(100);
        for (int i = 0; i < 3; ++i)
            click("Apply UV transform");
        const auto before = doc.compile("Square", false).uv;
        click("Apply UV transform");
        CHECK(w.status->text().contains("cancelled") && doc.compile("Square", false).uv == before);
        doc.texture = QImage(64, 64, QImage::Format_ARGB32);
        doc.texture.fill(Qt::red);
        for (int y = 0; y < 64; ++y)
            doc.texture.setPixel(32, y, qRgb(0, 255, 0));
        auto &v = doc.mesh[0].v;
        v[0].uv = {.502f, .2f};
        v[1].uv = {.507f, .2f};
        v[2].uv = {.505f, .8f};
        author::colorsFromTexture(doc.mesh, doc.texture);
        CHECK(doc.mesh[0].color == 0x07e0);
        v[1].uv = v[0].uv;
        CHECK(author::checkUVs(doc.mesh).contains("collapsed"));
    }

    static void billboards(const QDir &root)
    {
        author::Document doc;
        auto &sheet = doc.sheet;
        sheet.frames.fill(QImage(128, 128, QImage::Format_ARGB32), 8);
        sheet.views = 4;
        sheet.facing = -90;
        sheet.fps = 60;
        for (auto &frame : sheet.frames)
            frame.fill(Qt::transparent);
        bool rejected = false;
        try
        {
            doc.compile("Invisible", true);
        }
        catch (const QString &error)
        {
            rejected = error.contains("transparent");
        }
        CHECK(rejected);
        sheet.frames[0].setPixel(1, 1, qRgb(0, 0, 0)); // black is opaque, blank poses are intentional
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
        animated.advanceTime(1.f / 30);
        CHECK(animated.frameFor(0, 0) != first);
        animated.advanceTime(1.f / 30);
        CHECK(animated.frameFor(0, 0) == first);

        Library library;
        PlayWorld world;
        world.entry = "Hall";
        for (int i = 0; i < 10; ++i)
        {
            board.name = QString("Board %1").arg(i);
            const auto key = board.key();
            library.insert(key, board);
            world.rooms[world.entry].objects.append(Object{key, {2., double(i)}});
        }
        CHECK(largeRoomWarning(world, library).contains("180 KiB"));
        for (auto &object : world.rooms[world.entry].objects)
            object.asset = library.firstKey();
        CHECK(largeRoomWarning(world, library).isEmpty()); // share at most four views
    }

    static void replaceModel(Editor &w)
    {
        w.select(-2);
        CHECK(!w.editBlender->isEnabled());
        CHECK(w.placeAsset("crate", {3, 0, 2}));
        CHECK(w.editBlender->isEnabled() && !w.editBlender->icon().isNull());
        const int index = w.selected;
        const auto before = serialize(w.scene, w.library);
        QTimer::singleShot(40, [&]
                           {
            auto *editor = static_cast<author::Workspace *>(w.findChild<QWidget*>("AssetWorkspace"));
            CHECK(editor);
            CHECK(editor->libraryAction->text() == "Save to Library and Return to Scene");
            CHECK(editor->libraryAction->shortcut() == QKeySequence("Ctrl+Shift+S"));
            CHECK(editor->undo->shortcuts() == QKeySequence::keyBindings(QKeySequence::Undo));
            CHECK(editor->redo->shortcuts() == QKeySequence::keyBindings(QKeySequence::Redo));
            auto *tabs = editor->tabs;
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
            CHECK(!editor->savedKey.isEmpty()); });
        w.openAsset("crate", index);
        const auto key = w.scene.objects[index].asset;
        CHECK(!w.library.value(key).billboard.isEmpty());
        CHECK(!w.editBlender->isEnabled());
        w.history.undo();
        CHECK(serialize(w.scene, w.library) == before);
        w.history.redo();
        CHECK(w.scene.objects[index].asset == key);
        w.history.undo();
        w.history.undo();
    }

    static void proceduralAssets(Editor &host, const QDir &root)
    {
        using namespace author;
        for (const auto &g : generators())
        {
            auto recipe = g.defaults();
            const auto asset = generate(recipe).compile(g.name, false);
            CHECK(asset.key() == generate(recipe).compile(g.name, false).key());
            if (recipe["version"] == 2)
            {
                auto legacy = recipe;
                legacy["version"] = 1;
                for (auto key : {"locks", "ranges", "palette"})
                    legacy.remove(key);
                CHECK(generate(legacy).compile(g.name, false).mesh == asset.mesh);
                CHECK(editableRecipe(legacy) == recipe);
            }
            auto styled = styledRecipe(recipe, 1);
            CHECK(generate(styled).compile(g.name, false).mesh != asset.mesh);
            CHECK(generatorFor(styledRecipe(recipe, 8, styleColors(4))));
            auto constrained = recipe;
            auto locked = g.name == "Custom" ? QString("finish") : g.fields.first().key;
            constrained["locks"] = QJsonArray{"seed", locked};
            const QString limit = g.name == "Custom" ? "scale" : locked == "width" ? "height"
                                                                                   : "width";
            constrained["ranges"] = QJsonObject{{limit, QJsonArray{2., 3.}}};
            auto choices = variations(constrained, "all", 12, 72);
            CHECK(choices.size() == 12 && variations(constrained, "all", 12, 72) == choices);
            for (auto v : choices)
            {
                CHECK(v["seed"] == 42 && v[locked] == recipe[locked]);
                CHECK(v[limit].toDouble() >= 2 && v[limit].toDouble() <= 3);
                CHECK(Document::fromAsset(generate(v).compile(g.name, false)).generator == v);
            }
            auto finishes = variations(recipe, "materials", 24, 50);
            CHECK(!finishes.isEmpty() && finishes.size() < 5);
            for (const auto &v : finishes)
            {
                auto from = generate(recipe).mesh, to = generate(v).mesh;
                CHECK(from.size() == to.size());
                for (int i = 0; i < from.size(); ++i)
                    for (int j = 0; j < 3; ++j)
                        CHECK(from[i].v[j].p == to[i].v[j].p);
            }
            constrained["ranges"] = QJsonObject{{limit, QJsonArray{5, 2}}};
            CHECK(!generatorFor(constrained));
            CHECK(asset.mesh != generate(g.defaults(314)).compile(g.name, false).mesh);
            CHECK(asset.uv.size() == asset.faces.size() * 24);
            CHECK(Document::fromAsset(asset).generator == recipe);
            Library imported;
            QStringList errors;
            auto path = root.filePath(g.name + ".sprite3d");
            CHECK(exportAsset(asset, path, true).isEmpty());
            CHECK(importAssets({path}, imported, errors) == QStringList{asset.key()} && errors.isEmpty());
            for (bool maximum : {false, true})
            {
                for (const auto &p : g.fields)
                    recipe[p.key] = maximum ? p.maximum : p.minimum;
                recipe["uv"] = false;
                const auto doc = generate(recipe);
                CHECK(doc.compile(g.name, false).uv.isEmpty());
                float bottom = 1e6;
                for (const auto &face : doc.mesh)
                {
                    CHECK(!face.normal().isNull());
                    for (auto v : face.v)
                        bottom = qMin(bottom, v.p.y());
                }
                CHECK(qAbs(bottom) < .0001f);
            }
            recipe[g.fields.first().key] = 100000;
            CHECK(!generatorFor(recipe));
        }
        auto source = generators().first().defaults(17);
        source["uv"] = false;
        source["locks"] = QJsonArray{"seed"};
        auto graph = graphEdit(source, {{"op","create"}});
        CHECK(graph["locks"] == source["locks"] && generate(graph).compile("Tree", false).uv.isEmpty());
        graph = graphEdit(graph, {{"op","add"},{"source","Group"},{"values",QJsonObject{{"copies",3}}}});
        graph = graphEdit(graph, {{"op","edit"},{"index",1},{"values",QJsonObject{{"parent",2},{"copies",2}}}});
        const auto repeated = generate(graph).compile("Trees", false);
        CHECK(repeated.faces.size() == 6 * generate(source).mesh.size());
        CHECK(generate(Document::fromAsset(repeated).generator).compile("Trees", false).pack() == repeated.pack());
        // openAsset queues startGenerator after constructing the workspace.
        // On slower runners a timer started before construction can fire first.
        auto runGenerator = [&host](auto exercise) {
            QTimer::singleShot(0, &host, [&host, exercise] {
                auto *w = static_cast<Workspace *>(host.findChild<QWidget *>("AssetWorkspace"));
                CHECK(w && QTest::qWaitFor([&] { return w->state.generating(); }, 2000));
                exercise(w);
            });
            host.openAsset({}, -1, Editor::AssetTool::Generate);
        };
        runGenerator([&](Workspace *w) {
            CHECK(w->state.doc.mesh.isEmpty());
            auto *kind = w->findChild<QListWidget *>("GeneratorKind");
            auto choose = [kind](const QString &type) {
                kind->itemClicked(kind->findItems(type, Qt::MatchStartsWith).first());
            };
            CHECK(kind && kind->isVisible() && kind->currentRow()==-1);
            CHECK(!w->findChild<QAction *>("GenerateBatch")->isEnabled());
            choose("Tree");
            auto original=w->state.doc.generator;
            QTest::keyClick(w->canvas,Qt::Key_A,Qt::ControlModifier);
            QTest::keyClick(w->canvas,Qt::Key_Delete);
            CHECK(w->state.doc.mesh.isEmpty() && w->state.generating() && kind->isVisible());
            w->toolsPanel->toggleAction()->trigger();
            CHECK(!kind->isVisible());
            w->toolsPanel->toggleAction()->trigger();
            CHECK(kind->isVisible() && w->state.doc.generator.isEmpty());
            w->history(false);
            CHECK(w->state.doc.generator==original);
            w->history(true);
            CHECK(w->state.doc.mesh.isEmpty() && w->state.generating());
            choose("Tree");
            auto *seed = w->findChild<QDoubleSpinBox *>("GeneratorSeed");
            CHECK(kind && seed && kind->currentRow() == 0 && seed->value() == 42);
            auto *advanced=w->findChild<QCheckBox *>("GeneratorAdvanced");
            auto *height=w->findChild<QSlider *>("heightSlider");
            auto *exact=w->findChild<QDoubleSpinBox *>("height");
            CHECK(advanced && height && exact && !advanced->isChecked() && exact->isHidden());
            CHECK(height->minimum()==50 && height->maximum()==5000 && height->value()==400);
            const auto draft=w->state.doc.generator;
            const auto steps=w->past.size();
            height->setSliderDown(true);
            height->setValue(512);
            CHECK(w->state.doc.generator["height"]==5.12 && exact->value()==5.12);
            height->setValue(627);
            height->setSliderDown(false);
            CHECK(w->past.size()==steps+1 && w->state.doc.generator["height"]==6.27);
            w->history(false);
            CHECK(height->value()==400 && w->state.doc.generator==draft);
            w->history(true);
            CHECK(height->value()==627);
            advanced->click();
            CHECK(!exact->isHidden() && exact->value()==6.27 && w->past.size()==steps+1);
            exact->setValue(2.75);
            advanced->click();
            CHECK(exact->isHidden() && height->value()==275 && w->state.doc.generator["height"]==2.75);
            QTest::keyClick(height,Qt::Key_Right);
            CHECK(height->value()==276 && exact->value()==2.76);
            auto at=height->rect().center();
            QTest::mousePress(height,Qt::LeftButton,Qt::ShiftModifier,at);
            QTest::mouseMove(height,at+QPoint(5,0));
            QTest::mouseMove(height,at+QPoint(10,0));
            QTest::mouseRelease(height,Qt::LeftButton,Qt::ShiftModifier,at+QPoint(10,0));
            CHECK(height->value()==286 && exact->value()==2.86);
            w->history(false);
            CHECK(height->value()==276);
            auto *limit=w->findChild<QCheckBox *>("Limit_height");
            auto *lo=w->findChild<QSlider *>("heightMinimumSlider");
            auto *hi=w->findChild<QSlider *>("heightMaximumSlider");
            CHECK(limit && lo && hi && !lo->isEnabled());
            limit->click();
            hi->setValue(450);
            lo->setValue(500);
            CHECK(lo->value()==450 && w->state.doc.generator["ranges"].toObject()["height"].toArray().at(0)==4.5);
            limit->click();
            CHECK(!lo->isEnabled() && w->state.doc.generator["ranges"].toObject().isEmpty());
            auto *batchAdvanced=w->findChild<QCheckBox *>("BatchAdvanced");
            auto *batchSeed=w->findChild<QSlider *>("BatchSeedSlider");
            auto *batchBox=w->findChild<QDoubleSpinBox *>("BatchSeed");
            CHECK(batchAdvanced && batchSeed && batchBox && batchBox->isHidden());
            batchSeed->setValue(999999);
            batchAdvanced->click();
            CHECK(!batchBox->isHidden() && batchBox->value()==999999);
            batchBox->setValue(42);
            CHECK(batchSeed->value()==42);
            batchAdvanced->click();
            seed->setValue(17);
            CHECK(w->findChild<QSlider *>("GeneratorSeedSlider")->value()==17);
            choose("Building");
            CHECK(w->name->text() == "Building 17");
            w->name->setText("Town hall");
            auto *floors = w->findChild<QDoubleSpinBox *>("floors");
            floors->setValue(4);
            CHECK(w->state.doc.generator["floors"] == 4);
            w->history(false);
            CHECK(floors->value() == 2 && w->name->text() == "Town hall");
            w->history(true);
            CHECK(floors->value() == 4);
            auto *styles=w->findChild<QComboBox *>("GeneratorStyle");
            styles->activated(1);
            CHECK(w->state.doc.generator["style"]==1);
            w->findChild<QAction *>("BuildGeneratorGraph")->trigger();
            CHECK(w->state.doc.generator["kind"]=="Custom");
            auto *source=w->findChild<QComboBox *>("NewComponent");
            source->setCurrentText("Lantern");
            w->findChild<QPushButton *>("AddComponent")->click();
            CHECK(w->state.doc.generator["nodes"].toArray().size()==2);
            auto *offset=w->findChild<QSlider *>("Component_xSlider");
            CHECK(offset && offset->minimum()==-5000);
            offset->setValue(-250);
            CHECK(fieldValue(w->state.doc.generator,"part2.x")==-2.5);
            auto *componentAdvanced=w->findChild<QCheckBox *>("ComponentAdvanced");
            componentAdvanced->click();
            auto *componentBox=w->findChild<QDoubleSpinBox *>("Component_x");
            CHECK(!componentBox->isHidden() && componentBox->value()==-2.5);
            componentBox->setValue(2.5);
            componentAdvanced->click();
            CHECK(componentBox->isHidden() && offset->value()==250);
            w->findChild<QCheckBox *>("Expose_x")->click();
            CHECK(fieldValue(w->state.doc.generator,"part2.x")==2.5);
            auto *exposed=w->findChild<QDoubleSpinBox *>("part2.x");
            CHECK(exposed && exposed->value()==2.5);
            auto *exposedSlider=w->findChild<QSlider *>("part2.xSlider");
            CHECK(exposedSlider && exposedSlider->value()==250);
            exposedSlider->setValue(175);
            CHECK(exposed->value()==1.75 && offset->value()==175);
            CHECK(fieldValue(w->state.doc.generator,"part2.x")==1.75);
            auto assembly=w->state.doc.generator;
            CHECK(Document::fromAsset(generate(assembly).compile("Manor",false)).generator==assembly);
            w->findChild<QPushButton *>("RemoveComponent")->click();
            CHECK(w->state.doc.generator["nodes"].toArray().size()==1);
            w->history(false);
            CHECK(w->state.doc.generator==assembly);
            choose("Building");
            CHECK(w->state.doc.generator["style"]==1 && floors->value()==4);
            auto *presets = w->findChild<QMenu *>("GeneratorPresets");
            presets->aboutToShow();
            presets->actions().first()->trigger();
            submitDraft("Arcade");
            choose("Rock");
            choose("Building");
            CHECK(floors->value() == 4);
            choose("Rock");
            presets->aboutToShow();
            CHECK(presets->actions().last()->text().contains("Arcade"));
            presets->actions().last()->trigger();
            CHECK(floors->value() == 4 && kind->currentRow() == 2 && seed->value() == 17);
            w->findChild<QToolButton *>("Lock_floors")->click();
            w->findChild<QToolButton *>("Lock_seed")->click();
            w->findChild<QAction *>("GenerateBatch")->trigger();
            auto *gallery = w->findChild<QListWidget *>("VariationList");
            CHECK(gallery && gallery->count() == 7);
            gallery->itemClicked(gallery->item(2));
            CHECK(floors->value() == 4 && seed->value() == 17);
            auto chosen = w->state.doc.generator;
            choose("Tree");
            CHECK(gallery->count() == 1);
            choose("Building");
            CHECK(gallery->count() == 7 && chosen == w->state.doc.generator);
            w->findChild<QAction *>("BakeGenerator")->trigger();
            CHECK(w->state.doc.generator.isEmpty());
            w->history(false);
            CHECK(w->state.doc.generator["floors"] == 4 && kind->isVisible());
            w->saveAsset();
        });
        auto key = host.assets->currentKey();
        CHECK(host.assets->currentName() == "Town hall" && host.assets->categories.get(key) == "Buildings");
        const auto stored = readLibrary().value(key);
        CHECK(Document::fromAsset(stored).generator["seed"] == 17);
        const auto initialCount = host.scene.objects.size();
        QJsonObject sample;
        runGenerator([&](Workspace *w) {
            w->findChild<QAction *>("GenerateBatch")->trigger();
            auto *list = w->findChild<QListWidget *>("VariationList");
            list->itemClicked(list->item(3));
            sample = w->state.doc.generator;
            CHECK(!sample.isEmpty() && w->placeGenerated);
            w->findChild<QAction *>("PlaceGenerated")->trigger();
        });
        CHECK(host.scene.objects.size() == initialCount + 1);
        CHECK(Document::fromAsset(host.library.value(host.scene.objects.last().asset)).generator == sample);
        host.history.undo();
        CHECK(host.scene.objects.size() == initialCount);
        runGenerator([&](Workspace *w) {
            CHECK(w->state.doc.generator == sample && w->findChild<QListWidget *>("VariationList")->count()==7);
            w->leave();
        });
        // The offscreen Qt platform has no native drag loop. Deliver the actual
        // generated MIME payload to the visible scene while the editor is hidden.
        if (QGuiApplication::platformName() == "offscreen")
        {
            auto preview = host.assets->previewDrag;
            bool cancel = true, delivered = false;
            host.assets->previewDrag = [&](const QString &key)
            {
                preview(key);
                if (key.isEmpty())
                    return;
                CHECK(!host.findChild<QWidget *>("AssetWorkspace")->isVisible());
                auto *view = host.preview;
                CHECK(view->isVisible());
                auto *drag = host.findChildren<QDrag *>(QString(), Qt::FindDirectChildrenOnly).last();
                auto *data = drag->mimeData();
                CHECK(data->hasImage() && data->data(sceneAssetMime) == key.toUtf8());
#if QT_VERSION >= QT_VERSION_CHECK(6, 12, 0)
                QPointF point(view->width() / 2, view->height() * 3 / 4);
#else
                QPoint point(view->width() / 2, view->height() * 3 / 4);
#endif
                QDragEnterEvent enter(point, Qt::CopyAction, data, Qt::LeftButton, {});
                QApplication::sendEvent(view, &enter);
                QDragMoveEvent move(point, Qt::CopyAction, data, Qt::LeftButton, {});
                QApplication::sendEvent(view, &move);
                CHECK(enter.isAccepted() && move.isAccepted());
                if (cancel)
                {
                    QDragLeaveEvent leave;
                    QApplication::sendEvent(view, &leave);
                }
                else
                {
                    QDropEvent finish(point, Qt::CopyAction, data, Qt::LeftButton, {});
                    QApplication::sendEvent(view, &finish);
                    delivered = finish.isAccepted();
                }
            };
            runGenerator([&](Workspace *w) {
                auto card = w->findChild<QListWidget *>("VariationList")->item(1)->data(Qt::UserRole).toJsonObject();
                auto before = host.library.keys();
                w->placeRecipe(card,true);
                CHECK(w->isVisible() && host.scene.objects.size()==initialCount && host.library.keys()==before);
                cancel = false;
                w->placeRecipe(card,true);
            });
            host.assets->previewDrag = preview;
            CHECK(delivered && host.scene.objects.size() == initialCount + 1);
            host.history.undo();
        }
        host.generatorSession = {};
        Workspace reopened(&host, host.library, key, -1);
        CHECK(reopened.state.doc.generator["floors"] == 4);
        auto output = [&](QString label)
        {
            for (auto *action : reopened.generatorRibbon->findChildren<QAction *>())
                if (action->property("commandName") == label)
                {
                    CHECK(action->isEnabled());
                    action->trigger();
                    return;
                }
            qFatal("Missing generator command");
        };
        auto building = reopened.state.doc.generator;
        output("Copy Recipe");
        auto guard = std::find_if(generators().cbegin(), generators().cend(),
                                  [](const auto &g)
                                  { return g.name == "Guard"; })
                         ->defaults();
        reopened.regenerate(guard);
        CHECK(lastRecipe() == guard);
        output("Paste Recipe");
        CHECK(reopened.state.doc.generator == building);
        reopened.history(false);
        CHECK(reopened.state.doc.generator == guard);
        output("Walking Billboard");
        CHECK(reopened.mode() == BillboardMode && reopened.state.doc.sheet.count() == 2);
        CHECK(reopened.state.doc.sheet.frames.size() == 16 && reopened.state.doc.generator == guard);
        reopened.history(false);
        CHECK(reopened.mode() == ModelMode && reopened.state.doc.sheet.count() == 0);
        reopened.history(true);
        CHECK(reopened.mode() == BillboardMode && reopened.state.doc.sheet.bytes() == 4632);
        reopened.history(false);
        reopened.history(false);
        CHECK(reopened.state.doc.generator == building);
        rememberRecipe(guard);
        output("Recover Recipe");
        CHECK(reopened.state.doc.generator == guard);
        reopened.history(false);
        reopened.change([&]
                        { reopened.state.doc.mesh.last().color = 0; });
        CHECK(reopened.state.doc.generator.isEmpty() && host.library.value(key).key() == stored.key());
    }

    static void libraryMenu(Editor &host)
    {
        host.refreshAssets("house");
        host.openLibrary();
        auto *list = host.assets;
        auto *viewport = list->viewport();
        auto *crate = list->findItems("crate\n", Qt::MatchStartsWith).first();
        list->scrollToItem(crate);
        QTest::qWait(50);
        auto action = [](const QString &label)
        {
            auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
            CHECK(menu && menu->objectName() == "AssetMenu");
            for (auto *a : menu->actions())
                if (a->text() == label)
                    return a;
            qFatal("Missing library action");
        };
        auto activate = [&](const QString &name)
        {
            auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
            auto *a = action(name);
            CHECK(a->isEnabled());
            menu->setActiveAction(a);
            QTest::keyClick(menu, Qt::Key_Return);
        };
        const int before = host.scene.objects.size();
        QTimer::singleShot(40, [&]
                           {
            CHECK(list->currentKey()=="crate");
            CHECK(action("Create 2D animation…")->isEnabled());
            auto path=qEnvironmentVariable("STUDIO_TEST_SCREENSHOTS");
            if(!path.isEmpty())CHECK(QApplication::activePopupWidget()->grab().save(QDir(path).filePath("library-menu.png")));
            activate("Create 2D animation…"); });
        auto target = list->visualItemRect(crate).center();
        QContextMenuEvent right(QContextMenuEvent::Mouse, target, viewport->mapToGlobal(target));
        QApplication::sendEvent(viewport, &right);
        CHECK(host.scene.objects.size() == before);
        CHECK(!QApplication::activeModalWidget());
        auto *shelf = host.spriteShelf;
        CHECK(shelf->count() == 1);
        auto *source = shelf->form(0);
        bool exact = false;
        for (auto *box : source->findChildren<QComboBox *>())
            if (box->accessibleName() == "3D asset")
                exact = box->currentData() == "crate";
        CHECK(exact);
        auto *launcher = host.findChild<QAction *>("SpriteAnimator");
        CHECK(launcher->isChecked());
        launcher->trigger();
        CHECK(!shelf->panel->toggleAction()->isChecked());
        launcher->trigger();
        CHECK(shelf->count() == 1 && shelf->form(0) == source);
        source->reject();
        CHECK(!launcher->isChecked());
        QTimer::singleShot(40, [&]
                           {
            CHECK(list->currentKey() == "crate");
            CHECK(!action("Delete from Library…")->isEnabled() && !action("Rename in Library…")->isEnabled());
            CHECK(action("Generate Asset…")->isEnabled());
            CHECK(action("Edit in Blender…")->isEnabled() && action("Add to scene")->isEnabled());
            activate("Duplicate…"); });
        const auto pos = list->visualItemRect(crate).center();
        QContextMenuEvent rightClick(QContextMenuEvent::Mouse, pos, viewport->mapToGlobal(pos));
        QApplication::sendEvent(viewport, &rightClick);
        submitDraft("Menu crate");
        CHECK(list->currentName() == "Menu crate");
        const auto key = list->currentKey();
        CHECK(readLibrary().contains(key) && list->categories.get(key) == "Props");
        CHECK(bundledAsset(exitBeaconAsset().key()));
        QTest::keyClick(list, Qt::Key_F2);
        submitDraft("Library crate");
        CHECK(list->currentName() == "Library crate" && list->currentKey() == key);
        QTimer::singleShot(40, [&]
                           { activate("Asset Details…"); });
        QTest::keyClick(list, Qt::Key_F10, Qt::ShiftModifier);
        auto *details = tool(host, "Asset Details");
        bool named = false;
        for (auto *label : details->findChildren<QLabel *>())
            named |= label->text().contains("Library crate");
        CHECK(named);
        details->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Close)->click();
        CHECK(!host.toolShelf->count());
        QTimer::singleShot(40, [&]
                           { activate("Add to Favorites"); });
        QTest::keyClick(list, Qt::Key_F10, Qt::ShiftModifier);
        CHECK(list->favorite());
        CHECK(host.placeAsset(key, {1, 0, 1}));
        const auto snapshot = serialize(host.scene, host.library);
        auto confirm = [](bool erase)
        {
            QTimer::singleShot(40, [erase]
                               {
                auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
                CHECK(box && box->text().contains("Library crate"));
                CHECK(box->defaultButton() == box->button(QMessageBox::Cancel));
                if (!erase) QTest::keyClick(box, Qt::Key_Return);
                else for (auto *button : box->buttons())
                    if (box->buttonRole(button) == QMessageBox::DestructiveRole) { button->click(); return; } });
        };
        confirm(false);
        QTest::keyClick(list, Qt::Key_Delete);
        CHECK(readLibrary().contains(key) && list->favorite() && list->currentKey() == key);
        QTimer::singleShot(40, [&]
                           {
            CHECK(action("Select in Scene (1)")->isEnabled());
            confirm(true);
            activate("Delete from Library…"); });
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

    static void assetCommands(Editor &host)
    {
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
        for (auto query : {"Moving crate", "no match xyz", ""})
        {
            search->setText(query);
            // Filtering relays out the command row and then the scroll area's viewport.
            CHECK(scroll);
            QTest::qWait(30);
            const bool fits = QTest::qWaitFor([scroll]
                                              { return !scroll->horizontalScrollBar()->isVisible() && !scroll->verticalScrollBar()->isVisible(); }, 1000);
            if (!fits)
                qWarning() << "Asset Library overflow" << query << host.libraryPanel->size()
                           << scroll->size() << scroll->widget()->minimumSizeHint()
                           << scroll->horizontalScrollBar()->maximum() << scroll->verticalScrollBar()->maximum();
            CHECK(fits);
            CHECK(host.addToScene->isVisible() && !host.addToScene->visibleRegion().isEmpty());
        }
        CHECK(!scroll->isAncestorOf(host.addToScene));
        host.refreshAssets(animated.key());
        auto *edit = host.libraryPanel->findChild<QPushButton *>("LibraryBlender");
        CHECK(edit && !edit->isEnabled() && !edit->icon().isNull());
        CHECK(host.placeAsset(animated.key(), {1, 0, 1}));
        CHECK(!host.editBlender->isEnabled() && host.editBlender->toolTip() == edit->toolTip());
        author::Workspace draft(&host, host.library, animated.key(), host.selected);
        CHECK(!draft.blenderAction->isEnabled() && draft.blenderAction->toolTip() == edit->toolTip());
        draft.tabs->setCurrentIndex(author::AnimationMode);
        QPushButton *local = nullptr, *external = nullptr;
        for (auto *button : draft.findChildren<QPushButton *>())
        {
            if (button->text() == "Bake in Studio")
                local = button;
            if (button->text() == "Bake in Blender…")
                external = button;
        }
        CHECK(local && external && local->parentWidget() == external->parentWidget() && external->isEnabled());
        host.history.undo();
        host.library.remove(animated.key());
        host.refreshAssets("crate");
        CHECK(edit->isEnabled());
        host.libraryPanel->hide();
        host.resize(1280, 720);
    }

    static void cancelBlenderEdit(Editor &host)
    {
        QSettings settings("PicoGameEngine", "SceneStudio");
        settings.setValue(Blender::setting, QCoreApplication::applicationFilePath());
        for (auto mode : {"exit", "stale", "send"}) {
            qputenv("STUDIO_TEST_BRIDGE", mode);
            author::Workspace draft(&host, host.library, "crate", 0);
            bool current = true;
            draft.targetCurrent = [&] { return current; };
            if (QByteArray(mode) == "send")
                draft.state.doc = author::generate(author::generators().first().defaults(17));
            const auto before = draft.state.doc.compile("Draft", false).pack();
            QTimer watchdog;
            watchdog.setSingleShot(true);
            QObject::connect(&watchdog, &QTimer::timeout, &draft, [&] {
                if (draft.cancelBlender) draft.cancelBlender->click();
            });
            watchdog.start(6000);
            QString issue;
            if (QByteArray(mode) == "stale")
                QTimer::singleShot(50, &draft, [&] { current = false; });
            if (QByteArray(mode) == "send") {
                draft.editInBlender();
                CHECK(draft.past.size() == 1 && draft.state.doc.generator.isEmpty());
                CHECK(draft.state.doc.compile("Draft", false).pack()["mesh"] == before["mesh"]);
                draft.history(false);
            } else {
                try { draft.waitForBlender(); }
                catch (const QString &error) { issue = error; }
            }
            qunsetenv("STUDIO_TEST_BRIDGE");
            CHECK(watchdog.isActive() && !draft.cancelBlender && !draft.findChild<QDockWidget *>("BlenderExchange"));
            CHECK(draft.state.doc.compile("Draft", false).pack() == before && draft.past.isEmpty());
            if (QByteArray(mode) == "exit") CHECK(issue.contains("exited before sending"));
            else if (QByteArray(mode) == "stale") CHECK(issue.contains("target changed"));
        }
        host.resize(900, 650);
        QTimer::singleShot(50, [&]
                           {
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
            w->leave(); });
        host.openAsset("crate");
        host.resize(1280, 720);
        settings.remove(Blender::setting);
    }

    static void gameFlow(Editor &host, const QDir &root)
    {
        host.newProject(false, Starter::Exploration, root.filePath("Flow"));
        auto *panel = host.nodeEditor->flowEditor;
        host.nodePanel->open();
        host.nodeEditor->showFlow();
        QTest::qWait(35);
        auto click = [panel](const QString &text)
        {
            for (auto *b : panel->findChildren<QPushButton *>())
                if (b->isVisible() && b->text() == text)
                {
                    b->click();
                    return;
                }
            qFatal("Missing Game Flow control %s", qPrintable(text));
        };
        CHECK(!panel->pending());
        click("Title Menu Setup");
        CHECK(panel->pending() && host.isWindowModified());
        auto *canvas = panel->findChild<QWidget *>("GameFlowCanvas");
        CHECK(canvas);
        QTimer::singleShot(30, [&]
                           {
            auto *pie=host.findChild<QWidget*>("CanvasPie");
            CHECK(pie);
            auto *first=pie->findChildren<QPushButton*>().first();
            CHECK(first->text()=="Edit Menu");
            first->click(); });
        QContextMenuEvent menu(QContextMenuEvent::Keyboard, QPoint(), canvas->mapToGlobal(QPoint()));
        QApplication::sendEvent(canvas, &menu);
        QTest::keyClick(tool(host, "Main Menu Editor"), Qt::Key_Escape);
        click("Undo");
        CHECK(!panel->pending());
        click("Redo");
        auto beforeBranch = panel->document();
        // Undo from a selector, then redo with the graph focused.
        for (auto it = beforeBranch.begin(); it != beforeBranch.end(); ++it)
            if (it.value().toObject()["kind"] == "menu")
                panel->locate(it.key(), -1, {});
        auto *resume = panel->findChild<QComboBox *>("FlowResume");
        CHECK(resume && resume->isVisible() && resume->currentIndex() == 0);
        resume->setFocus();
        QTest::keyClick(resume, Qt::Key_Down);
        CHECK(resume->currentIndex() == 1);
        QTest::keyClick(resume, Qt::Key_Z, Qt::ControlModifier);
        CHECK(panel->document() == beforeBranch);
        QTest::keyClick(canvas, Qt::Key_Z, Qt::ControlModifier | Qt::ShiftModifier);
        CHECK(panel->document() != beforeBranch);
        click("Undo");
        CHECK(panel->document() == beforeBranch);
        for (auto *bar : panel->findChildren<QToolButton *>())
            if (bar->text() == "Add Node")
            {
                auto *popup = bar->menu();
                popup->aboutToShow();
                for (auto *action : popup->actions())
                    if (action->text() == "Branch")
                        action->trigger();
            }
        CHECK(panel->document().size() == beforeBranch.size() + 1);
        QTest::qWait(50);
        auto *test = panel->findChild<QComboBox *>("FlowBranchTest");
        CHECK(test && test->currentData().toString() == "has" && test->findData("equals") >= 0);
        const auto output = qEnvironmentVariable("STUDIO_FLOW_CAPTURE");
        if (!output.isEmpty())
        {
            host.resize(1280, 1000);
            QTest::qWait(55);
            for (auto *dock : host.findChildren<QDockWidget *>())
                if (host.nodePanel->ownsDock(dock))
                    host.resizeDocks({dock}, {525}, Qt::Vertical);
            QTest::qWait(75);
            click("Frame All");
            CHECK(panel->grab().save(QDir(output).filePath("flow-branch.png")));
        }
        click("Undo");
        CHECK(panel->document() == beforeBranch);
        host.nodeEditor->setLiveUpdates(true);
        QTest::qWait(250);
        CHECK(host.nodeEditor->blockingIssue().isEmpty());
        const auto original = host.scene.spawn;
        host.scene.spawn = host.scene.objects.first().position;
        click("Check");
        CHECK(host.nodeEditor->blockingIssue().contains("overlaps"));
        host.scene.spawn = original;
        click("Check");
        CHECK(host.nodeEditor->blockingIssue().isEmpty());
        host.nodeEditor->setLiveUpdates(false);
        QFile manifest(host.project);
        CHECK(manifest.open(QIODevice::ReadOnly));
        const auto saved = manifest.readAll();
        manifest.close();
        QTimer::singleShot(100, []
                           {
            auto *dialog=qobject_cast<QDialog*>(QApplication::activeModalWidget());
            CHECK(dialog && dialog->windowTitle()=="Play Game");
            dialog->reject(); });
        host.playGame();
        CHECK(panel->pending() && manifest.open(QIODevice::ReadOnly) && saved == manifest.readAll());
        manifest.close();
        host.buildApp(Editor::BuildTarget::Check);
        CHECK(host.buildLog.contains("Build check passed") && host.buildLog.contains("Game Flow"));
        host.buildWindow->reject();
        CHECK(panel->pending() && manifest.open(QIODevice::ReadOnly) && saved == manifest.readAll());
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
        Library library = host.library;
        PlayWorld world;
        CHECK(flow::load(host.project, host.file, host.scene, library, world).isEmpty());
        CHECK(world.flow.size() == 7 && world.rooms.size() == 2);
        QString error;
        auto bytes = buildPicoCalcApp(world, library, error);
        CHECK(error.isEmpty() && bytes.contains("FLOW, LEVELS, TILES"));
        auto package = root.filePath("Flow.zip");
        const auto deployment = buildGame(world, library, error);
        CHECK(error.isEmpty() && deployment.data.contains("#@flow ") && !deployment.module.contains("#@flow "));
        CHECK(GamePackage::write(package, "Game_Flow", deployment, false, false, {}, true).isEmpty());
        auto contents = unzip(package);
        CHECK(contents.value("picoware/apps/games/Game_Flow" + deployment.extension) == deployment.module);
        CHECK(contents.value("picoware/apps/games/Game_Flow.dat") == deployment.data);
        CHECK(contents.value("README.txt").contains("menu item"));
        // Prompt changes in the player must leave room offsets byte-accurate.
        auto marker = QByteArray("ENTRY, HUD, ROOMS, HAS_CHIME = json.loads(a2b_base64(b'");
        auto pos = bytes.indexOf(marker) + marker.size();
        auto settings = QJsonDocument::fromJson(QByteArray::fromBase64(bytes.mid(pos, bytes.indexOf('\'', pos) - pos))).array();
        for (auto key : world.rooms.keys())
            CHECK(bytes.mid(settings.at(2).toObject()[key].toInt(), 8) == "#@start ");
        auto graph = world.flow;
        auto logoId = flow::destination(graph["start"].toObject(), 0);
        auto logo = graph[logoId].toObject();
        const auto untouched = logo;
        flow::editScreen(&host, logo, gameDisplays[0], [&](QJsonObject n)
                         { logo = n; });
        auto *logoEditor = tool(host, "Logo Editor");
        auto *art = logoEditor->findChild<QWidget *>("ScreenArtwork");
        CHECK(art);
        QTest::mouseClick(art, Qt::LeftButton);
        QTest::keyClick(logoEditor, Qt::Key_Escape);
        CHECK(logo == untouched && !host.toolShelf->count());
        auto menuId = flow::destination(logo, 0);
        CHECK(graph[menuId].toObject()["kind"] == "menu");
        logo["to"] = QJsonArray{logoId};
        graph[logoId] = logo;
        CHECK(flow::validate(graph).contains("loop"));
        logo["to"] = QJsonArray{"missing"};
        graph[logoId] = logo;
        CHECK(!flow::validate(graph).isEmpty());
        QTimer::singleShot(60, []
                           {
            auto *dialog=QApplication::activeModalWidget();
            CHECK(dialog && dialog->objectName()=="GameFlowPlayer");
            QTest::keyClick(dialog,Qt::Key_Return); // Skip the logo.
            QTest::keyClick(dialog,Qt::Key_Up);     // Wrap to Quit.
            QTest::keyClick(dialog,Qt::Key_Return);
            CHECK(!dialog->isVisible()); });
        host.playGame();
        host.nodePanel->toggleAction()->setChecked(false);

        auto tiles = starterWorld(Starter::Tiles);
        tiles.flow = flow::defaults(tiles);
        auto start = tiles.flow["start"].toObject();
        start["to"] = QJsonArray{"n2"};
        tiles.flow["start"] = start;
        logo["to"] = QJsonArray{"n1"};
        logo["art"] = flow::encodePicture(QImage(":/packaging/studio.png"));
        tiles.flow["n2"] = logo;
        CHECK(flow::validate(tiles.flow).isEmpty());
        CHECK(flow::picture(logo).size() == QSize(320, 320));
        const auto game = buildPicoCalcApp(tiles, library, error);
        CHECK(error.isEmpty() && game.count("#@img ") == 80 && game.count("#@flow ") == 4);
        QSet<QString> items;
        QString message, ending;
        RuleContext ctx{items, message, ending};
        QJsonArray rows{QJsonValue(QJsonArray{"step", "always", "", "fail", "Try again"})};
        CHECK(validateRules(rows, GameKind::Tiles).isEmpty());
        PlayState state;
        ctx.run(rows, "step", state);
        CHECK(ctx.failed && ending == "Try again");
    }

    static void textureExport()
    {
        author::Document doc;
        author::primitive(doc.mesh, "Box", 1, {}, 0xffff);
        doc.texture = QImage(64, 64, QImage::Format_ARGB32);
        doc.texture.fill(Qt::red);
        for (int y = 0; y < 64; ++y)
            for (int x = 32; x < 64; ++x)
                doc.texture.setPixel(x, y, qRgb(0, 255, 0));
        for (int i = 0; i < doc.mesh.size(); ++i)
        {
            const float u = (i % 2) * .5f;
            doc.mesh[i].v[0].uv = {u, 0};
            doc.mesh[i].v[1].uv = {u + .45f, 0};
            doc.mesh[i].v[2].uv = {u, 1};
        }
        doc.mesh[2].color = 0x07ff;
        const auto asset = doc.compile("Painted Box", false);
        Library library{{asset.key(), asset}};
        Scene room;
        room.objects.append(Object{asset.key(), {0, 0}});
        room.objects.append(Object{asset.key(), {0, 3}});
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
            for (auto &obj : level.objects)
                obj.asset = flat.key();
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

    static void terrainEdits()
    {
        Terrain t;
        t.cells=32;
        t.generate();
        // Compare dirty chunks with a full rebuild, including shared corners.
        for (auto brush : {Terrain::Raise, Terrain::Lower, Terrain::Smooth, Terrain::Flatten, Terrain::Paint, Terrain::Stamp}) {
            Terrain next=t;
            CHECK(next.sculpt({0,0},brush,4,1,7,5));
            CHECK(next.chunks.at(0).constData()==t.chunks.at(0).constData());
            auto mesh=next.packed();
            next.rebuild();
            CHECK(next.packed()==mesh);
        }
        Object surface{"terrain",{42,0},45};
        surface.terrain=std::make_shared<Terrain>(t);
        Object road{"road"};
        applyCityPlacement(road,{pico_studio::GridKind::Road,0,0,1,1});
        Scene room;
        room.objects={surface,road};
        QJsonArray affected;
        CHECK(gradePlacement(room,1,2,affected).isEmpty() && affected.size()==1);
        CHECK(room.objects.at(0).terrain->height({20,20})==t.height({20,20}));
        CHECK(room.ground({42,0})==0);
        auto unchanged=room.objects.at(0).terrain;
        affected={};
        CHECK(gradePlacement(room,1,2,affected).isEmpty() && affected.isEmpty());
        CHECK(room.objects.at(0).terrain==unchanged);
        room.objects[0]=surface;
        room.objects[0].editor->locked=true;
        CHECK(!gradePlacement(room,1,2,affected).isEmpty() && room.objects.at(0).terrain==surface.terrain);
        room.objects[0].editor->locked=false;
        for (auto kind : {pico_studio::GridKind::Road,pico_studio::GridKind::Lot}) {
            applyCityPlacement(room.objects[1],{kind,0,0,1,kind==pico_studio::GridKind::Road?4:1});
            room.objects[0].position=room.objects.at(1).position;
            room.objects[0].scale={2,1,1.5};
            room.objects[0].terrain=surface.terrain;
            CHECK(gradePlacement(room,1,2,affected).isEmpty());
            CHECK(room.objects.at(0).terrain->height({0,0})==0);
            CHECK(room.objects.at(0).terrain->height({24,24})==t.height({24,24}));
        }

        Editor host;
        host.resize(900,650);
        host.setDocument(Scene{}, {}, {});
        host.show();
        host.showTerrain();
        auto *panel=host.terrainPanel;
        panel->add(t);
        auto *tabs=panel->editorTabs();
        auto *seed=tabs->widget(0)->findChild<QSpinBox*>("TerrainSeed");
        CHECK(seed);
        seed->setValue(7654);
        panel->hide();
        host.showTerrain();
        CHECK(seed->value()==7654);
        CHECK(host.placeAsset("crate",{1,0,0}));
        CHECK(seed->value()==7654);
        panel->snap(true);
        CHECK(host.scene.objects.at(1).rotationX || host.scene.objects.at(1).rotationZ);
        host.undo->trigger();
        CHECK(!host.scene.objects.at(1).rotationX && !host.scene.objects.at(1).rotationZ);
        host.select(0);
        panel->add(t);
        CHECK(seed->value()==t.seed);
        host.select(0);
        CHECK(seed->value()==7654);
        for (bool bake : {false,true}) {
            if (bake) {
                tabs->setCurrentIndex(1);
                for (auto *button : panel->findChildren<QPushButton*>())
                    if (button->text()=="Bake Chunk to Library…") button->click();
            } else panel->promptSave();
            auto *form=visibleTool("DraftInput");
            const auto count=host.library.size();
            t.seed++;
            t.generate();
            panel->replace(t,false,true);
            form->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Apply)->click();
            CHECK(form->isVisible() && host.library.size()==count);
            submitDraft("Cancelled",false);
        }
        tabs->setCurrentIndex(0);
        panel->promptSave();
        submitDraft("Terrain from current grid");
        CHECK(host.library.value(host.scene.objects.at(0).asset).terrain->seed==t.seed);
        host.undo->trigger();
        CHECK(host.scene.objects.at(0).asset=="terrain");
        // An invalid mesh must not shift later entity slots or start Play.
        Scene bad;
        bad.objects={{"crate"},{"empty"},{"crate"}};
        host.library.insert("empty",Asset{"empty"});
        Preview view(bad,host.library);
        view.resetScene();
        CHECK(view.previewError.contains("#2"));
        CHECK(view.setMode(Preview::Playing).has_value() && !view.isPlaying());
        bad.objects.removeAt(1);
        view.rebuild(bad);
        CHECK(view.previewError.isEmpty());
    }

    static void terrainWorkflow()
    {
        Terrain t;
        for (int i = 0; i < Terrain::presets().size(); ++i)
        {
            t.preset = i;
            t.generate();
            auto prior = t.heights;
            t.generate();
            CHECK(prior == t.heights && t.chunks.size() == 4);
        }
        t.cells = 32;
        t.generate();
        CHECK(t.heights.size() * 2 == 2178 && t.chunks.size() == 16);
        CHECK(t.sculpt({0, 0}, Terrain::Raise, 5, 2, 0, 0));
        CHECK(t.sculpt({0, 0}, Terrain::Paint, 5, 0, 0, 3));
        CHECK(t.height({0, 0}) == 2 && t.height({-32, 0}) == 0);
        auto hit = t.intersect({0, 20, 0}, {0, -1, 0}, .1f);
        CHECK(hit && qAbs(hit->y() - 2) < .0001);
        for (const auto &chunk : t.chunks)
        {
            CHECK(chunk.size() == 128);
            for (const auto &f : chunk)
            {
                QVector3D p;
                for (int k : {0, 3, 6})
                    p += QVector3D(f.v[k], f.v[k + 1], f.v[k + 2]) / 3;
                CHECK(qAbs(p.y() - t.height({p.x(), p.z()})) < .0001);
            }
        }
        Scene sample, restored;
        Object surface{"terrain"};
        surface.terrain = std::make_shared<Terrain>(t);
        sample.objects.append(surface);
        Library library;
        QString error;
        auto bytes = serialize(sample);
        CHECK(deserialize(bytes, library, restored, error) && serialize(restored) == bytes);
        auto app = buildPicoCalcApp(restored, library, error);
        CHECK(app.count("\n#@terrain ") == 1 && app.count("\n#@land ") == 16 && !app.contains("\n#@mesh "));
        auto header = generateHeader(sample, library, "Island");
        CHECK(header.contains("terrainHeight(") && header.count("level->markRoad(") == 16);
        auto invalid = QJsonDocument::fromJson(bytes).object();
        auto item = invalid["objects"].toArray().first().toObject();
        auto land = item["terrain"].toObject();
        land["heights"] = QJsonArray{2, 3};
        item["terrain"] = land;
        invalid["objects"] = QJsonArray{item};
        CHECK(!deserialize(QJsonDocument(invalid).toJson(), library, restored, error));
        CHECK(serialize(restored) == bytes);

        auto legacy = QJsonDocument::fromJson(bytes).object();
        legacy["version"] = 9;
        legacy["terrain"] = t.json();
        legacy["objects"] = QJsonArray{};
        CHECK(deserialize(QJsonDocument(legacy).toJson(), library, restored, error));
        // A legacy grid acquires its own persistent ID when promoted to an object.
        CHECK(restored.objects.size() == 1 && !restored.objects.first().id.isNull());
        sample.objects.first().id = restored.objects.first().id;
        const auto upgraded = serialize(restored, library);
        CHECK(upgraded == serialize(sample));
        CHECK(deserialize(upgraded, library, restored, error) && restored.objects.first().id == sample.objects.first().id);

        Editor host;
        host.resize(1200, 760);
        host.show();
        host.scene = Scene{};
        host.resetScene();
        auto *panel = host.terrainPanel;
        panel->show();
        panel->add(t);
        CHECK(host.placeAsset("crate", {0, 0, 0}));
        CHECK(host.scene.objects.last().height == 2);
        host.moveSelection(1, {4, 0}, 2, false);
        CHECK(host.scene.objects.last().height == t.height({4, 0}));
        host.refreshAssets("tree");
        panel->scatter(false, 9, 6, 0, 16, 45);
        CHECK(host.scene.objects.size() == 8);
        auto saved = serialize(host.scene, host.library);
        host.undo->trigger();
        CHECK(host.scene.objects.size() == 2);
        panel->scatter(false, 9, 6, 0, 16, 45);
        CHECK(serialize(host.scene, host.library) == saved);
        panel->bake(0, 0, "Terrain section");
        CHECK(host.library.value(host.assets->currentKey()).faces.size() == 128);
        host.select(0);
        panel->saveAsset("Painted hill");
        const auto key = host.assets->currentKey();
        CHECK(readLibrary().value(key).terrain && host.assets->categories.get(key) == "Terrain");
        CHECK(!host.editBlender->isEnabled() && !host.rotationX->isEnabled() && host.angle->isEnabled());
        host.scene = Scene{};
        host.resetScene();
        CHECK(host.placeAsset(key, {-32, 0, 0}));
        CHECK(host.duplicateSelection(false) == 1);
        host.moveSelection(1, {32, 0}, 0, false);
        CHECK(host.scene.ground({-32, 0}) == 2 && host.scene.ground({32, 0}) == 2);
        CHECK(host.scene.ground({0, 0}) == 0);
        CHECK(playerStartError(host.scene, host.library).isEmpty());
        auto copies = buildPicoCalcApp(host.scene, host.library, error);
        CHECK(copies.count("\n#@terrain ") == 2 && copies.count("\n#@grid ") == 1 && copies.count("\n#@land ") == 16);
        auto changed = t;
        CHECK(changed.sculpt({4, 0}, Terrain::Raise, 2, 3, 0, 0));
        panel->replace(changed, true, false);
        CHECK(host.scene.objects[0].terrain->heights == t.heights);
        CHECK(host.library.value(key).terrain->heights == t.heights);
        CHECK(host.scene.objects[1].terrain->heights == changed.heights);
        host.undo->trigger();
        CHECK(host.scene.objects[1].terrain->heights == t.heights);
        host.redo->trigger();
        host.angle->setValue(90);
        host.scale[0]->setValue(2);
        host.scale[1]->setValue(1.5);
        host.y->setValue(1);
        CHECK(qAbs(host.scene.ground({32, 8}) - (1 + changed.height({4, 0}) * 1.5)) < .001);
        auto point = host.scene.intersectGround({32, 24, 8}, {0, -1, 0}, .01);
        CHECK(point && qAbs(point->y() - host.scene.ground({32, 8})) < .001);
        auto placed = serialize(host.scene, host.library);
        Library clean;
        CHECK(deserialize(placed, clean, restored, error));
        CHECK(clean.value(key).terrain && serialize(restored, clean) == placed);
        CHECK(restored.objects[1].terrain->paint == t.paint && restored.ground({32, 8}) == host.scene.ground({32, 8}));
        CHECK(buildPicoCalcApp(restored, clean, error).count("\n#@grid ") == 2);
        CHECK(generateHeader(restored, clean, "Ranges").count("level->markRoad(") == 32);
    }

    static void timedGate(Editor &host)
    {
        const auto path = QFINDTESTDATA("../examples/Timed Gate.picoscene");
        Scene room;
        QString error;
        CHECK(!path.isEmpty() && readSceneFile(path, host.library, room).isEmpty());
        auto &ev = room.objects[0].event;
        CHECK(room.objectIndex(ev.openTarget) == 1 && ev.openSeconds == 5);
        auto invalid = ev.json();
        invalid["openSeconds"] = 0;
        ObjectEvent draft;
        CHECK(!ObjectEvent::read(invalid, draft));
        room.objects.swapItemsAt(1, 2);
        CHECK(room.objectIndex(ev.openTarget) == 2);
        Scene restored;
        CHECK(deserialize(serialize(room), host.library, restored, error));
        CHECK(restored.objects[0].event.openTarget == restored.objects[2].id);
        auto app = buildPicoCalcApp(restored, host.library, error);
        CHECK(error.isEmpty() && app.contains("\"openTarget\":2") && !app.contains(ev.openTarget.toByteArray(QUuid::WithoutBraces)));
        restored.objects.removeAt(2);
        CHECK(buildPicoCalcApp(restored, host.library, error).isEmpty() && error.contains("Open target"));
        host.setDocument(room, {}, {});
        host.select(0);
        host.refreshList({0, 2});
        CHECK(host.duplicateSelection(false) == room.objects.size());
        CHECK(host.scene.objects.last().id != ev.openTarget);
        CHECK(host.scene.objects[room.objects.size()].event.openTarget == host.scene.objects.last().id);
        host.history.undo();
        CHECK(serialize(host.scene) == serialize(room));

        // Edit the target through the prop's node, then exercise the live game.
        host.select(0);
        host.openNodes();
        QTest::qWait(40);
        studio_nodes::Canvas *property = nullptr;
        for (auto *widget : host.nodeEditor->findChildren<QWidget *>())
        {
            auto *canvas = dynamic_cast<studio_nodes::Canvas *>(widget);
            if (canvas && canvas->isVisible() && canvas->eventTools)
                property = canvas;
        }
        CHECK(property);
        int target = -1;
        for (int i = 0; i < property->graph.size(); ++i)
            if (property->graph[i].op == "open")
                target = i;
        CHECK(target >= 0);
        property->eventTools->menu(target, property->mapToGlobal(QPoint(50, 50)));
        auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
        CHECK(menu);
        menu->close();
        for (auto *action : menu->actions())
            if (action->text() == "Open target…")
            {
                action->trigger();
                break;
            }
        auto *picker = tool(host, "Open target");
        CHECK(picker->findChild<QComboBox *>("openTarget")->currentText().contains("#3"));
        picker->findChild<QSpinBox *>()->setValue(1);
        picker->accept();
        host.nodePanel->toggleAction()->setChecked(false);
        CHECK(host.scene.objects[0].event.openSeconds == 1);
        host.changeMode(Preview::Playing);
        auto *view = host.playView();
        QTest::keyClick(view, Qt::Key_E);
        CHECK(view->inspectPlay().contains("uses = 1") && view->inspectPlay().contains("Open   wooden-door #3"));
        host.changeMode(Preview::Paused);
        const auto paused = view->inspectPlay();
        QTest::qWait(1050);
        CHECK(paused == view->inspectPlay());
        host.changeMode(Preview::Playing);
        QTest::keyClick(view, Qt::Key_E);
        CHECK(view->inspectPlay().contains("uses = 2"));
        CHECK(QTest::qWaitFor([&]
                              { return !view->inspectPlay().contains("Open   wooden-door"); }, 2000));
        host.changeMode(Preview::Editing);
        host.changeMode(Preview::Playing);
        CHECK(!view->inspectPlay().contains("uses ="));
        host.changeMode(Preview::Editing);
        host.history.undo();
        CHECK(serialize(host.scene) == serialize(room));
    }

    static void streamedEdits(Editor &host)
    {
        {
            Scene edge;
            edge.objects = {{"crate", {416, -419}}, {"crate", {419, -417}}};
            host.setDocument(edge, {}, {});
            host.refreshList({-1, 0, 1, 2});
            CHECK(host.selection.size() == 2 && host.selection.contains(host.selected));
            host.moveSelection(0, {420, -420}, 0, false);
            CHECK(host.scene.objects[0].position == QPointF(417, -420));
            CHECK(host.scene.objects[1].position == QPointF(420, -418));
            Scene saved;
            QString issue;
            CHECK(deserialize(serialize(host.scene, host.library), host.library, saved, issue));
            CHECK(saved.objects[1].position == host.scene.objects[1].position);
            host.history.undo();
            CHECK(serialize(host.scene) == serialize(edge));
        }
        Scene room;
        room.spawn = {0, 0};
        room.objects = {{"crate", {84, 0}}, {"crate", {3, 0}}};
        host.setDocument(room, {}, {});
        host.nodePanel->open();
        host.nodeEditor->showSceneRules();
        host.nodeEditor->setLiveUpdates(false);
        QJsonArray rows;
        rows.append(QJsonArray{"start", "always", "", "stream", "12"});
        for (auto *w : host.nodeEditor->findChildren<QWidget *>())
            if (auto *canvas = dynamic_cast<studio_nodes::Canvas *>(w); canvas && !canvas->eventTools)
            {
                canvas->append(studio_nodes::fromRules(rows));
                break;
            }
        CHECK(host.nodeEditor->pending() && host.scene.rules.isEmpty());
        QTimer unexpectedDialog;
        QObject::connect(&unexpectedDialog, &QTimer::timeout, []
                         { CHECK(!qobject_cast<QFileDialog *>(QApplication::activeModalWidget())); });
        unexpectedDialog.start(50);
        host.exportHeader();
        unexpectedDialog.stop();
        CHECK(host.lastFailure.contains("graph draft") && host.nodeEditor->pending() && host.scene.rules.isEmpty());
        CHECK(host.nodeEditor->apply() && host.scene.rules == rows);
        const auto before = host.lastOutput;
        QTimer::singleShot(40, []
                           {
            auto *dialog=qobject_cast<QFileDialog*>(QApplication::activeModalWidget());
            CHECK(dialog);
            dialog->reject(); });
        host.exportHeader();
        CHECK(host.lastFailure.isEmpty() && !host.retryCommand && host.lastOutput == before && host.scene.rules == rows);
        QTemporaryDir target;
        CHECK(target.isValid());
        choose(target.filePath("AfterApply.hpp"));
        host.exportHeader();
        CHECK(QFileInfo::exists(target.filePath("AfterApply.hpp")) && host.buildLog.contains("radius 12"));
        host.buildWindow->reject();
        host.problems->hide();

        host.changeMode(Preview::Playing);
        auto *view = host.playView();
        const auto *actors = view->liveActors();
        CHECK(actors && actors->scenery.size() == 2);
        auto checkPosition = [&](double x)
        {
            CHECK(host.scene.objects.at(1).position.x() == x && actors->scenery.at(1).position.x() == x);
            CHECK(actors->level.objects.size() == 1 && actors->level.objects.first().position.x() == x);
        };
        host.select(1);
        host.moveSelection(1, {4, 0}, 0, false);
        checkPosition(4);
        host.undo->trigger();
        checkPosition(3);
        host.redo->trigger();
        checkPosition(4);
        host.moveSelection(1, {50, 0}, 0, false);
        CHECK(actors->level.objects.isEmpty());
        host.undo->trigger();
        checkPosition(4);
        host.redo->trigger();
        CHECK(actors->level.objects.isEmpty());
        host.changeMode(Preview::Paused);
        host.select(0);
        host.moveSelection(0, {0, 0}, 0, false);
        CHECK(actors->level.objectIndex(room.objects.first().id) == 0);
        const auto blocker = view->setMode(Preview::Playing);
        CHECK(blocker && *blocker == 0 && view->isPaused());
        host.undo->trigger();
        CHECK(actors->level.objects.isEmpty());
        host.changeMode(Preview::Playing);
        CHECK(view->isPlaying() && actors->level.objects.isEmpty());
        host.changeMode(Preview::Editing);
    }

    static void streamedProfile(Editor &host)
    {
        PlayState state;
        state.music = "Short|100|330,440";
        state.effect = "Ping|100|250";
        state.effectLeft = 100;
        QStringList fired;
        auto event = [&](const QString &type)
        { fired << type; };
        for (int i = 0; i < 16; ++i)
            state.advance(100, event);
        CHECK(fired.count("musicBeat") == 4 && fired.count("musicBar") == 1 && fired.count("fxEnd") == 1);
        state.musicPaused = true;
        state.advance(400, event);
        CHECK(fired.count("musicBeat") == 4);
        state.musicPaused = false;
        state.musicOnce = true;
        state.musicTime = 0;
        state.advance(200, event);
        CHECK(state.music.isEmpty() && fired.last() == "musicEnd");
        QSet<QString> bag;
        QString message, ending;
        auto play = [&](QString op, QString arg, QString trigger = "start")
        {
            QJsonArray rows{QJsonArray{trigger, "always", "", op, arg},
                            QJsonArray{"fxSkipped", "always", "", "add", "skipped=1"},
                            QJsonArray{"fxInterrupted", "always", "", "add", "interrupted=1"}};
            CHECK(validateRules(rows, GameKind::Room).isEmpty());
            RuleContext ctx{bag, message, ending};
            CHECK(ctx.run(rows, trigger, state));
        };
        play("music", "One|100|330,440");
        play("fadeIn", "400");
        play("musicMarker", "2");
        play("queueMusic", "Two|100|660");
        play("keepMusic", "on");
        state.advance(200, event);
        CHECK(state.musicGain == 50);
        state.leaveRoom();
        play("music", "One|100|330,440");
        CHECK(state.musicTime == 200 && state.musicGain == 50);
        play("pauseMusic", {});
        state.advance(800, event);
        CHECK(state.musicTime == 200 && state.musicGain == 50);
        play("resumeMusic", {});
        state.advance(600, event);
        CHECK(fired.count("musicCue") == 1 && state.musicGain == 100);
        state.advance(800, event);
        CHECK(state.music.startsWith("Two|") && state.musicTime == 0 && state.queuedMusic.isEmpty());
        play("fadeOut", "200");
        state.advance(100, event);
        CHECK(state.musicGain == 50);
        state.advance(100, event);
        CHECK(state.music.isEmpty());
        play("musicOnce", "Intro|100|330");
        play("queueMusic", "Next|120|440");
        state.advance(100, event);
        CHECK(state.music == "Next|120|440" && !state.musicOnce);
        play("keepMusic", "off");
        state.leaveRoom();
        CHECK(state.music.isEmpty());
        play("fxPriority", "5");
        play("fxCooldown", "500");
        play("sound", "Coin|200|880");
        play("sound", "Step|100|110");
        CHECK(state.effect == "Coin|200|880" && state.counters["skipped"] == 1);
        play("fxPriority", "6");
        play("sound", "Door|100|220");
        CHECK(state.counters["interrupted"] == 1 && state.effectPriority == 6);
        play("fxPriority", "6");
        play("fxRepeat", "ignore");
        play("sound", "Door|100|220");
        state.advance(200, event);
        play("sound", "Coin|200|880");
        CHECK(state.counters["skipped"] == 3 && !state.effectLeft);
        state.advance(300, event);
        play("sound", "Coin|200|880");
        CHECK(state.effectLeft == 200 && !state.effectPriority);
        CHECK(!validateRules({QJsonValue(QJsonArray{"start", "always", "", "fxPriority", "256"})}, GameKind::Room).isEmpty());

        Scene room;
        QString error;
        CHECK(readSceneFile(QFINDTESTDATA("../examples/Switchyard.picoscene"), host.library, room).isEmpty());
        auto crate = room.objects.first();
        crate.event = {};
        room = {};
        room.spawn = {0, 0};
        for (int x = -12; x <= 12; ++x)
            for (int z = -12; z <= 12; ++z)
            {
                crate.id = QUuid::createUuid();
                crate.position = QPointF(x * 4 + 2, z * 4 + 2);
                room.objects.append(crate);
            }
        room.rules = {QJsonArray{"start", "always", "", "stream", "7"}, QJsonArray{"start", "always", "", "budget", "15,48"},
                      QJsonArray{"start", "always", "", "profile", "on"}, QJsonArray{"start", "always", "", "every", "beat=250"},
                      QJsonArray{"timer:beat", "always", "", "add", "beats=1"}};
        const auto app = buildPicoCalcApp(room, host.library, error);
        CHECK(error.isEmpty() && app.count("#@page ") == 625);
        const auto start = app.indexOf("#@start ");
        CHECK(start >= 0);
        auto header = QJsonDocument::fromJson(app.mid(start + 8, app.indexOf('\n', start) - start - 8)).array();
        CHECK(header.size() == 5 && header.last().toInt() == room.objects.size());

        // Reassemble only the compressed code literals. No scene values may
        // enter the executable blocks, and functions must stay intact.
        const QByteArray prefix = "exec(_unpack(b'";
        QByteArray decoded;
        for (const auto &line : app.split('\n'))
        {
            if (!line.startsWith(prefix))
                continue;
            const auto end = line.indexOf('\'', prefix.size());
            CHECK(end > prefix.size());
            const auto block = qUncompress(QByteArray::fromBase64(line.mid(prefix.size(), end - prefix.size())));
            CHECK(!block.isEmpty() && block.size() <= 8192);
            CHECK(block.startsWith("#") || block.startsWith("def "));
            decoded += block;
        }
        QFile slot(":/scene/save_slot.py");
        CHECK(slot.open(QIODevice::ReadOnly));
        QFile logic(":/scene/gameplay.py"), actors(":/scene/actors.py");
        CHECK(logic.open(QIODevice::ReadOnly) && actors.open(QIODevice::ReadOnly));
        QFile profile(":/scene/frame_profile.py");
        CHECK(profile.open(QIODevice::ReadOnly));
        CHECK(decoded == slot.readAll() + "\n" + logic.readAll() + actors.readAll() + profile.readAll());
        CHECK(decoded.contains("class _Profile") && !decoded.contains("class _RoomTools"));
        QTemporaryDir target;
        CHECK(target.isValid());
        host.setDocument(room, {}, {});
        const auto snapshot = serialize(host.scene, host.library);
        choose(target.filePath("Blocks.hpp"));
        host.exportHeader();
        CHECK(QFileInfo::exists(target.filePath("Blocks.hpp")));
        CHECK(host.buildLog.contains("12 active · 625 placed") && host.buildLog.contains("radius 7"));
        CHECK(serialize(host.scene, host.library) == snapshot);
        host.buildWindow->reject();
    }

    static void roomTools(Editor &host)
    {
        Scene ferry;
        QString error, notice, ending;
        CHECK(readSceneFile(QFINDTESTDATA("../examples/Sky Ferry.picoscene"), host.library, ferry).isEmpty());
        CHECK(ferry.checkTargets().isEmpty());
        QJsonArray rows;
        CHECK(logic::compile(logic::decode(logic::encode(logic::fromRules(ferry.rules))), GameKind::Room, rows).isEmpty());
        CHECK(rows == ferry.rules);
        auto app = buildPicoCalcApp(ferry, host.library, error);
        QFile tools(":/scene/room_tools.py");
        CHECK(tools.open(QIODevice::ReadOnly));
        CHECK(error.isEmpty() && app.contains(qCompress(tools.readAll(), 9).toBase64()) && app.contains("#@actor "));
        const auto key = ferry.objects[2].id, post = ferry.objects[3].id;
        auto id = [](QUuid prop)
        { return prop.toString(QUuid::WithoutBraces); };
        auto invalid = [&](QString action, QString value)
        {
            const QJsonArray rule{"start", "always", "", action, value};
            return !validateRules(QJsonArray{QJsonValue(rule)}, GameKind::Room).isEmpty();
        };
        CHECK(invalid("attach", id(key) + "|" + id(key)));
        CHECK(!invalid("attach", id(key) + "|" + id(post)));
        CHECK(invalid("lob", id(key) + "|1,2"));
        CHECK(!invalid("lob", id(key) + "|" + actorDefault("lob")));
        {
            auto shot = ferry;
            shot.rules = {QJsonArray{"start", "always", "", "attach", id(post) + "|" + id(key)},
                          QJsonArray{"start", "always", "", "lob", id(key) + "|Lane*100,300,0,100,1000,60,Lane==Ball,hit,miss"}};
            CHECK(shot.checkTargets().isEmpty());
            auto g = logic::sceneGraph({}, shot.rules, GameKind::Room);
            QJsonArray compiled;
            CHECK(logic::compile(logic::sceneGraph(logic::encode(g), shot.rules, GameKind::Room), GameKind::Room, compiled).isEmpty());
            CHECK(compiled == shot.rules);
            ActorRoom actors;
            CHECK(actors.start(shot, host.library));
            PlayState state;
            state.counters["Lane"] = 2;
            QSet<QString> bag;
            RuleContext ctx{bag, notice, ending};
            CHECK(ctx.run(shot.rules, "start", state));
            for (auto cmd : ctx.commands)
                actors.command(cmd.first, cmd.second, state);
            actors.advance(.3, {});
            CHECK(qAbs(actors.level.objects[3].height - shot.objects[3].height - 1) < .001);
            actors.advance(.7, {});
            CHECK(actors.cues == QStringList{"?Lane==Ball~hit~miss"});
            CHECK(actors.level.objects[3].position == shot.objects[3].position + QPointF(2, 3));
        }
        CHECK(invalid("box", id(key) + "|1,256,1,1,1,0,sensor"));
        CHECK(invalid("machine", id(key) + "|idle;idle,use,open,-,0;idle,use,closed,-,0"));
        CHECK(invalid("body", "18,0,10,5") && invalid("particles", "rain,65,0,1,1"));
        CHECK(invalid("rig", "fixed,1,5,50") && invalid("panel", "menu|Title|0|0|-"));
        PlayState state;
        QSet<QString> bag;
        auto run = [&](QString name, QUuid target = QUuid{})
        {
            RuleContext ctx{bag, notice, ending};
            ctx.source = ctx.instance = target;
            return ctx.run(rows, name, state);
        };
        auto calls = [&](QUuid prop)
        { return state.counters.value("@" + id(prop) + ".calls"); };
        auto &room = state.room;
        CHECK(run("start") && room.gravity == 18 && room.avatar == ferry.objects[0].id);
        CHECK(room.boxes[key].kind == "sensor" && !room.boxes[key].meets(room.boxes[post]));
        CHECK(calls(key) == 1 && calls(post) == 1 && state.profiler.enabled);
        CHECK(run("timer:follow") && room.remaining == 650);
        room.tick(650);
        CHECK(room.view({{4, 0}, 1, 0}).eye == QPointF(1, 0));
        CHECK(run("pressed:jump") && !room.grounded && room.vertical == 7);
        CHECK(calls(post) == 2 && calls(key) == 1 && room.machines[post].state == "lit");
        room.tick(950);
        CHECK(room.effect.isEmpty());
        auto snapshot = state.snapshot(bag);
        CHECK(run("contact:" + id(key), key) && bag.contains("Key") && calls(key) == 2);
        CHECK(run("contact:" + id(key), key) && calls(key) == 2 && room.machines[key].state == "collected");
        CHECK(state.restore(snapshot, bag) && calls(key) == 1 && !bag.contains("Key"));
        CHECK(room.boxes[key].kind == "sensor" && room.machines[key].state == "waiting" && state.profiler.enabled);
        run("pressed:menu");
        CHECK(room.panel.startsWith("menu|"));
        room.choose(Qt::Key_Up, 0);
        CHECK(room.selected == 3);
        room.choose(Qt::Key_Down, 0);
        CHECK(room.choose(Qt::Key_Return, 0) == "signal:shop" && room.panel.isEmpty());

        // Repeated prefabs must not cross-trigger events, functions or panels.
        ferry.rules.append(QJsonArray{"function:reward", "always", "", "panel", "menu|Prize|0|0|-|Open=bag"});
        Scene part, placed;
        QSet<int> added;
        CHECK(makePrefab(ferry, {2}, part).isEmpty());
        CHECK(insertPrefab(placed, part, {1, 0}, added).isEmpty());
        CHECK(insertPrefab(placed, part, {3, 0}, added).isEmpty());
        CHECK(placed.checkTargets().isEmpty() && validateRules(placed.rules, GameKind::Room).isEmpty());
        rows = placed.rules;
        state = {};
        bag.clear();
        const auto first = placed.objects[0].id, second = placed.objects[1].id;
        CHECK(run("start") && calls(first) == 1 && calls(second) == 1);
        run("contact:" + id(first), first);
        CHECK(room.machines[first].state == "collected" && room.machines[second].state == "waiting");
        CHECK(calls(first) == 2 && calls(second) == 1 && state.hidden.contains(first) && !state.hidden.contains(second));
        const auto openBag = room.choose(Qt::Key_Return, bag.size());
        CHECK(openBag.startsWith("signal:bag_"));
        run(openBag);
        CHECK(room.panel.startsWith("inventory|"));
    }

    static void mechanics(Editor &host)
    {
        Scene patrol;
        CHECK(readSceneFile(QFINDTESTDATA("../examples/Gate Patrol.picoscene"), host.library, patrol).isEmpty());
        auto &map = *patrol.tiles;
        map.advanceActors({2, 1});
        CHECK(map.actors.first().position == QPoint(4, 2));
        map.advanceActors({2, 2});
        CHECK(map.advanceActors({3, 2}) == 0 && map.actors.first().returning);
        const auto contact = map.actorState();
        for (int i = 0; i < 5; ++i)
            map.advanceActors({1, 1});
        CHECK(map.actors.first().waypoint == 1 && !map.actors.first().returning);
        const auto returned = map.actorState();
        CHECK(map.restoreActors(contact) && map.actors.first().returning);
        CHECK(map.restoreActors(returned) && map.actors.first().waypoint == 1);
        CHECK(!map.restoreActors({QJsonValue(QJsonArray{4, 1, 1, 0, 9, false})}) && map.actorState() == returned);
        Scene cloud, trip;
        QString error;
        CHECK(readSceneFile(QFINDTESTDATA("../examples/Cloud Run.picoscene"), host.library, cloud).isEmpty());
        CHECK(readSceneFile(QFINDTESTDATA("../examples/Round Trip.picoscene"), host.library, trip).isEmpty());
        auto &tiles = *cloud.tiles;
        TileGame copy;
        CHECK(TileGame::read(tiles.json(), copy) && copy.json() == tiles.json());
        CHECK(copy.playError().isEmpty() && copy.blocked({10, 7}) && !copy.blocked({9, 7}));
        copy.resizeMap(64, 64);
        CHECK(copy.cell(0, 63, 63) == '.' && copy.blocked({10, 7}));
        CHECK(TileGame::read(copy.json(), copy));
        QJsonArray rows;
        CHECK(logic::compile(logic::fromRules(tiles.rules), GameKind::Tiles, rows).isEmpty() && rows == tiles.rules);
        CHECK(!buildPicoCalcApp(cloud, host.library, error).isEmpty() && error.isEmpty());
        CHECK(buildPicoCalcApp(trip, host.library, error).contains("#@obstacle ") && error.isEmpty());
        QSet<QString> bag;
        QString notice, ending;
        PlayState state;
        auto event = [&](QString name)
        {
            RuleContext ctx{bag, notice, ending};
            return ctx.run(rows, name, state);
        };
        CHECK(event("start") && state.motion.physics && state.motion.zoom == 120);
        PlayState swarm;
        auto &motion = swarm.motion;
        motion.command("flight", "2,6,6,3,-2,-2,400", {});
        QPoint pilot(1,8);
        const QJsonArray zones{QJsonArray{"enter:2,6,2,1","","","message","Wing"},
                               QJsonArray{"leave:2,6,2,1","","","message","Left"},
                               QJsonArray{"enter:0,8,11,1","","","message","Floor"}};
        CHECK(swarm.zoneEvents(zones,{1,5}).isEmpty());
        motion.tick(200,pilot,[](QPoint){return false;},[](QPoint){return true;});
        CHECK(motion.flight.displacement()==QPointF(-1,-1));
        CHECK(swarm.zoneEvents(zones,{1,5})==QStringList{"enter:2,6,2,1"});
        TileMotion resumed;
        resumed.restore(motion.save());
        CHECK(resumed.flight.phase==200 && resumed.flight.displacement()==QPointF(-1,-1));
        motion.tick(200,pilot,[](QPoint){return false;},[](QPoint){return true;});
        CHECK(swarm.zoneEvents(zones,{1,5})==QStringList{"leave:2,6,2,1"});
        CHECK(swarm.zoneEvents(zones,{1,8})==QStringList{"enter:0,8,11,1"});
        motion.command("flight", "2,6,6,3,0,0,500", {});
        CHECK(motion.flight.displacement()==QPointF(-2,-2));
        TileCamera camera;
        const QSize mapSize(40,20),window(11,10);
        camera.advance({5,8},mapSize,window,0);
        camera.advance({5.25,5},mapSize,window,50);
        CHECK(camera.position==QPointF(0,3));
        camera.advance({6,6},mapSize,window,50);
        const auto first=camera.position;
        CHECK(first.x()>0 && first.x()<.7 && first.y()==3);
        camera.advance({4,8},mapSize,window,50);
        CHECK(camera.position==first);
        camera.advance({39,19},mapSize,window,50);
        CHECK(camera.position==QPointF(29,10));
        CHECK(state.controls.press(Qt::Key_Right) == "east" && event("held:east"));
        CHECK(state.motion.animation() == "run");
        CHECK(state.controls.release(Qt::Key_Right) == "east" && event("released:east"));
        CHECK(state.counters["stops"] == 1);
        CHECK(event("pressed:wave") && state.motion.animation() == "interact");
        state.motion.poseTime = 0;
        CHECK(event("pressed:wave") && !state.motion.poseTime);
        state.advance(1200, event);
        CHECK(state.motion.follow && event("pressed:wave") && state.motion.poseTime == 500);
        CHECK(event("pickup") && event("pickup") && state.counters["points"] == 20 && notice == "Halfway!");
        auto snapshot = state.snapshot(bag);
        PlayState reloaded;
        CHECK(reloaded.restore(snapshot, bag) && reloaded.controls.press(Qt::Key_Up) == "leap");
        CHECK(reloaded.motion.animation() == "interact");
        QPoint pos(9, 7);
        auto tick = [&](int ms)
        {
            state.motion.tick(ms, pos, [&](QPoint p)
                              { return tiles.blocked(p); }, [&](QPoint p)
                              {pos=p;return true; });
        };
        tick(180);
        CHECK(pos == QPoint(9, 7) && state.motion.grounded);
        CHECK(event("pressed:leap"));
        tick(150);
        CHECK(pos.y() < 7 && !state.motion.grounded);
        for (int i = 0; i < 9; ++i)
        {
            event("held:east");
            tick(100);
        }
        CHECK(pos.x() > 10 && pos.y() == 7);
        for (auto arg : QStringList{"x=(1+", "x=run()", "x=a.b", "x=3 3", "x=1.5", "x=1234567"})
        {
            QJsonArray invalid{QJsonValue(QJsonArray{"start", "always", "", "calc", arg})};
            CHECK(!validateRules(invalid, GameKind::Tiles).isEmpty());
        }
        rows = QJsonArray{QJsonArray{"start", "always", "", "call", "total"},
                          QJsonArray{"start", "compare", "local.n == -3", "add", "passed=1"},
                          QJsonArray{"function:total", "always", "", "calc", "local.n=(-5*2+1)/2+1"}};
        CHECK(validateRules(rows, GameKind::Room).isEmpty());
        CHECK(event("start") && state.counters["passed"] == 1);
        PlayDebugger debug;
        debug.breakpoint = 3;
        QList<int> hit;
        debug.inspect = [&](PlayState &live, int index, const QString &)
        {
            hit << index;
            if (index == 3)
            {
                debug.step = true;
                live.counters["passed"] = 10;
            }
        };
        RuleContext ctx{bag, notice, ending};
        ctx.beforeAction = [&](int index, const QString &line)
        { debug.stop(state, index, line); };
        CHECK(ctx.run(rows, "start", state));
        CHECK(hit == QList<int>({3, 2}) && state.counters["passed"] == 11);
        ActorRoom room;
        CHECK(room.start(trip, host.library) && room.obstacles.size() == 2);
        room.command("route", trip.rules[0].toArray()[4].toString(), state);
        for (int i = 0; i < 75; i++)
        {
            room.advance(.05, trip.spawn);
            for (auto &box : room.obstacles)
                CHECK(!box.contains(room.level.objects[0].position));
        }
        CHECK(room.level.objects[0].position.x() < -2.9);
        ActorRoom again;
        CHECK(again.start(trip, host.library) && again.restore(room.save()));
        CHECK(again.motion.first().waypoint == 1);
        again.command("navigate", trip.rules[2].toArray()[4].toString(), state);
        for (int i = 0; i < 25; i++)
            again.advance(.05, trip.spawn);
        CHECK(QLineF(trip.spawn, again.level.objects[0].position).length() < .46);
    }

    static void dynamicNodes(Editor &host)
    {
        Scene yard;
        QString error;
        CHECK(readSceneFile(QFINDTESTDATA("../examples/Switchyard.picoscene"), host.library, yard).isEmpty());
        CHECK(yard.checkTargets().isEmpty());
        QJsonArray rows;
        CHECK(logic::compile(logic::decode(logic::encode(logic::fromRules(yard.rules))), GameKind::Room, rows).isEmpty());
        CHECK(rows == yard.rules);
        const auto app = buildPicoCalcApp(yard, host.library, error);
        CHECK(error.isEmpty() && app.contains("#@page ") && app.contains("#@actor ") && app.contains("collision:9|1"));
        QFile optionalTools(":/scene/room_tools.py");
        CHECK(optionalTools.open(QIODevice::ReadOnly));
        CHECK(!app.contains(qCompress(optionalTools.readAll(), 9).toBase64()));
        Scene part, placed;
        CHECK(!makePrefab(yard, {0}, part).isEmpty());
        CHECK(makePrefab(yard, {0, 8}, part).isEmpty() && part.objects.size() == 2);
        QSet<int> added;
        CHECK(insertPrefab(placed, part, {2, 0}, added).isEmpty() && added.size() == 2);
        CHECK(insertPrefab(placed, part, {4, 0}, added).isEmpty() && placed.checkTargets().isEmpty());
        CHECK(placed.objects[0].id != placed.objects[2].id && placed.objects[0].event.id != placed.objects[2].event.id);
        CHECK(placed.rules[2].toArray()[0].toString().contains(placed.objects[0].id.toString(QUuid::WithoutBraces)));
        CHECK(placed.rules[part.rules.size() + 2].toArray()[0].toString().contains(placed.objects[2].id.toString(QUuid::WithoutBraces)));
        ActorRoom room;
        CHECK(room.start(yard, host.library) && room.stream(yard.spawn));
        CHECK(room.level.objects.size() < yard.objects.size());
        const auto active = room.level.objects.size();
        CHECK(room.stream({2, 0}) && room.level.objects.size() > active);
        PlayState state;
        auto id = yard.objects[9].id;
        auto command = [&](QString op, QString arg = QString())
        {
            return room.command(op, id.toString(QUuid::WithoutBraces) + "|" + arg, state);
        };
        auto position = [&]
        { return room.level.objects[room.level.objectIndex(id)].position; };
        const auto initial = position();
        command("patrol", "0,4.6,1.2");
        room.advance(.5, {});
        CHECK(qAbs(position().y() - initial.y() - .6) < .00001);
        command("idle");
        auto still = position();
        room.advance(.5, {});
        CHECK(position() == still);
        for (auto op : {"follow", "chase", "flee", "wander"})
        {
            const auto prior = position();
            command(op, QString(op) == "follow" ? "1" : "10,1");
            room.advance(.2, {4, 0});
            CHECK(position() != prior);
        }
        CHECK(command("duplicate", "1,0") && room.prototypes.size() == 1);
        CHECK(command("spawn", "3,2") && room.prototypes.size() == 2);
        auto snapshot = room.save();
        command("destroy");
        CHECK(room.destroyed.contains(id));
        ActorRoom restored;
        CHECK(restored.start(yard, host.library) && restored.restore(snapshot));
        CHECK(restored.prototypes.size() == 2 && restored.motion.contains(id));
        CHECK(yard.objects[9].position == initial);
        QSet<QString> bag;
        QString message, ending;
        RuleContext ctx{bag, message, ending};
        rows = {QJsonArray{"start", "always", "", "health", "10"}, QJsonArray{"start", "always", "", "hurtPlayer", "4"},
                QJsonArray{"hurt", "healthBelow", "8", "recover", "2"}, QJsonArray{"healed", "always", "", "setFlag", "alive"},
                QJsonArray{"pickup", "always", "", "hurtPlayer", "20"}, QJsonArray{"death", "always", "", "fail", "Down"}};
        CHECK(ctx.run(rows, "start", state) && state.hp == 8 && state.flags.contains("alive") && state.traceRow == 4);
        CHECK(!ctx.run(rows, "pickup", state) && state.hp == 0 && ending == "Down" && ctx.failed);
        for (auto bad : QJsonArray{QJsonArray{"start", "always", "", "budget", "0,1"},
                                   QJsonArray{"start", "always", "", "hud", "bad|bar|HP|500|0"},
                                   QJsonArray{"start", "always", "", "sound", "Tune|100|10000"},
                                   QJsonArray{"start", "always", "", "patrol", id.toString(QUuid::WithoutBraces) + "|2,3,-1"},
                                   QJsonArray{"start", "always", "", "stream", "3"}})
            CHECK(!validateRules(QJsonArray{bad}, GameKind::Room).isEmpty());
    }

    static void gameplayNodes(Editor &host)
    {
        Scene room, shop;
        QString error, message, ending;
        CHECK(readSceneFile(QFINDTESTDATA("../examples/Twin Locks.picoscene"), host.library, room).isEmpty());
        CHECK(readSceneFile(QFINDTESTDATA("../examples/Market Day.picoscene"), host.library, shop).isEmpty());
        QJsonArray rows;
        CHECK(logic::compile(logic::fromRules(shop.tiles->rules), GameKind::Tiles, rows).isEmpty());
        CHECK(rows == shop.tiles->rules);
        CHECK(logic::compile(logic::fromRules(room.rules), GameKind::Room, rows).isEmpty());
        CHECK(rows == room.rules);
        room.objects.swapItemsAt(1, 2);
        auto app = buildPicoCalcApp(room, host.library, error);
        CHECK(error.isEmpty() && app.contains("\"object:0\"") && app.contains("\"hide\",2"));
        QSet<QString> items;
        PlayState state;
        RuleContext ctx{items, message, ending};
        const auto source = room.rules[1].toArray()[0].toString();
        CHECK(ctx.run(rows, "start", state));
        CHECK(!ctx.run(rows, source, state) && state.flags.contains("ready") && state.hidden.isEmpty());
        CHECK(ctx.run(rows, source, state));
        const auto door = room.objects[2].id;
        CHECK(state.hidden.contains(door) && !state.solidity.value(door, true));
        CHECK(state.disabled.contains(room.objects[0].id));
        room.objects.removeAt(2);
        CHECK(buildPicoCalcApp(room, host.library, error).isEmpty() && error.contains("missing target"));

        state = {};
        items.clear();
        rows = shop.tiles->rules;
        ctx.run(rows, "start", state);
        CHECK(state.request == "checkpoint" && state.quantity(items, "Coin") == 3);
        state.request.clear();
        const auto entered = state.zoneEvents(rows, {2, 1});
        CHECK(entered.size() == 1 && state.zoneEvents(rows, {2, 1}).isEmpty());
        ctx.run(rows, entered.first(), state);
        CHECK(state.dialogue.size() == 4 && state.flags.contains("local.market"));
        ctx.run(rows, state.answer(), state);
        CHECK(state.request == "save" && state.slot == "market" && state.quantity(items, "Coin") == 1);
        CHECK(items.contains("Apple") && items.contains("Pass") && state.flags.contains("paid"));
        state.timers["bell"] = {200, 1000};
        const auto snapshot = state.snapshot(items);
        CHECK(state.zoneEvents(rows, {3, 1}) == QStringList{"leave:2,1,1,1"});
        state.leaveRoom();
        CHECK(!state.flags.contains("local.market") && state.flags.contains("paid") && state.timers.isEmpty());
        CHECK(state.restore(snapshot, items) && state.timers.value("bell").remaining == 200);
        CHECK(state.zoneEvents(rows, {2, 1}).isEmpty() && state.flags.contains("local.market"));
        CHECK(!ctx.run(QJsonArray{QJsonValue(QJsonArray{"step", "always", "", "trade", "Coin=2|Pass=2"})}, "step", state));
        CHECK(state.quantity(items, "Pass") == 1 && state.quantity(items, "Coin") == 1);
        CHECK(!ctx.run(QJsonArray{QJsonValue(QJsonArray{"signal:loop", "always", "", "emit", "loop"})}, "signal:loop", state));
        for (auto bad : QJsonArray{QJsonArray{"enter:1,2,-1,1", "always", "", "checkpoint", ""},
                                   QJsonArray{"start", "chance", "101", "loot", "Coin|Pass"},
                                   QJsonArray{"start", "always", "", "ask", "shop|Buy?|Yes"},
                                   QJsonArray{"start", "always", "", "load", "../bad"},
                                   QJsonArray{"start", "always", "", "consume", "Key=0"}})
            CHECK(!validateRules(QJsonArray{bad}, GameKind::Room).isEmpty());
    }

    static void timerRules()
    {
        {
            QSet<QString> bag;
            QString message, ending;
            PlayState state, restored;
            RuleContext ctx{bag, message, ending};
            const QJsonArray rows{QJsonArray{"start", "always", "", "after", "tick=100"},
                                  QJsonArray{"timer:tick", "always", "", "add", "self.score=1"}};
            const QList<QUuid> owners{QUuid::createUuid(), QUuid::createUuid()};
            for (auto id : owners)
            {
                ctx.instance = id;
                CHECK(ctx.run(rows, "start", state));
            }
            CHECK(state.timers.size() == 2 && restored.restore(state.snapshot(bag), bag));
            restored.advance(100, [](QString)
                             { CHECK(false); }, [&](QString event, QUuid id)
                             {
                ctx.instance=id;
                CHECK(ctx.run(rows,event,restored)); });
            CHECK(restored.timers.isEmpty() && restored.counters.size() == 2);
            for (auto id : owners)
                CHECK(restored.counters.value("@" + id.toString(QUuid::WithoutBraces) + ".score") == 1);
        }
        QJsonArray rows{
            QJsonArray{"start", "always", "", "every", "beat=100"},
            QJsonArray{"start", "always", "", "after", "bell=300"},
            QJsonArray{"timer:beat", "running", "bell", "add", "ticks=1", "cancel", "beat"},
            QJsonArray{"timer:bell", "chain", QJsonArray{QJsonArray{"AND", "has", "Blue Key"}, QJsonArray{"OR", "equals", "ticks=3"}, QJsonArray{"AND NOT", "running", "bell"}}, "add", "ticks=1", "fail", "Unexpected"},
            QJsonArray{"pickup", "chain", QJsonArray{QJsonArray{"AND", "has", "Key"}, QJsonArray{"AND", "lacks", "Lock"}, QJsonArray{"OR", "has", "Pass"}}, "finish", "Clear", "message", "Locked"}};
        QJsonArray compiled;
        auto graph = logic::decode(logic::encode(logic::fromRules(rows)));
        CHECK(logic::compile(graph, GameKind::Room, compiled).isEmpty() && compiled == rows);
        const auto group = logic::selectedRules(graph, {15});
        CHECK(logic::compile(group, GameKind::Room, compiled).isEmpty() && compiled.size() == 1 && compiled[0] == rows[3]);
        auto cycle = graph;
        cycle[11].input = 12;
        CHECK(!logic::compile(cycle, GameKind::Room, compiled).isEmpty());
        graph.append(graph.last());
        CHECK(!logic::compile(graph, GameKind::Room, compiled).isEmpty());
        for (const auto &bad : QJsonArray{QJsonArray{"AND", "score", "1"}, QJsonArray{"AND", "always", ""},
                                          QJsonArray{"AND", "running", "2x"}, QJsonArray{"BAD", "has", "Key"}})
        {
            QJsonArray invalid{QJsonValue(QJsonArray{"start", "chain", QJsonArray{bad}, "give", "Key"})};
            CHECK(!validateRules(invalid, GameKind::Room).isEmpty());
        }
        for (auto bad : {"a=0", "a=-1", "3=5", "a=3600001", "a=1=1"})
        {
            QJsonArray invalid{QJsonValue(QJsonArray{"start", "always", "", "after", bad})};
            CHECK(!validateRules(invalid, GameKind::Tiles).isEmpty());
        }
        QSet<QString> items{"Lock", "Key"};
        QString message, ending;
        PlayState state;
        RuleContext ctx{items, message, ending};
        auto fire = [&](const QString &event)
        { ctx.run(rows, event, state); };
        fire("start");
        state.advance(99, fire);
        CHECK(state.counters.isEmpty());
        state.advance(101, fire); // Missed intervals coalesce into one event.
        CHECK(state.counters.value("ticks") == 1 && state.timers["beat"].remaining == 100);
        state = {};
        fire("start");
        for (int i = 0; i < 4; i++)
            state.advance(100, fire);
        CHECK(state.timers.isEmpty() && state.counters.value("ticks") == 4 && ending.isEmpty());
        fire("pickup");
        CHECK(message == "Locked" && ending.isEmpty());
        items.insert("Pass");
        fire("pickup");
        CHECK(ending == "Clear");
        state.timers = {{"a", {10, 0}}, {"b", {10, 0}}, {"c", {10, 0}}};
        QStringList fired;
        state.advance(10, [&](const QString &event)
                      {
            fired<<event;
            state.timers.remove("b");
            state.timers["c"]={10,0}; });
        CHECK(fired == QStringList{"timer:a"} && state.timers["c"].remaining == 10);
    }

    static void counterRules()
    {
        QJsonArray rows{
            QJsonArray{"step", "below", "coins=1", "set", "coins=2"},
            QJsonArray{"step", "equals", "coins=2", "add", "coins=-1"},
            QJsonArray{"step", "atleast", "coins=1", "finish", "Done"}};
        QJsonArray compiled;
        CHECK(logic::compile(logic::fromRules(rows), GameKind::Tiles, compiled).isEmpty() && compiled == rows);
        QSet<QString> items;
        QString message, ending;
        PlayState state;
        RuleContext ctx{items, message, ending};
        ctx.run(rows, "step", state);
        CHECK(ending == "Done" && state.counters.value("coins") == 1);
        for (auto bad : {"coins", "coins=3.5", "2coins=1", "coins=1000000", "coins=1=3"})
        {
            QJsonArray invalid{QJsonValue(QJsonArray{"start", "always", "", "add", bad})};
            CHECK(!validateRules(invalid, GameKind::Room).isEmpty());
        }
    }

    static void run(const QDir &root)
    {
        sceneRibbon();
        dockRestart();
        counterRules();
        timerRules();
        {
            Editor host;
            host.resize(1200, 760);
            host.show();
            liveNodes(host);
            behaviorReuse(host);
            workflows(host, root);
            streamedEdits(host);
            streamedProfile(host);
            roomTools(host);
            mechanics(host);
            dynamicNodes(host);
            gameplayNodes(host);
            timedGate(host);
            host.setDocument(starterWorld(Starter::Arena).rooms.first(), {}, {});
            host.nodePanel->open();
            host.nodeEditor->showSettings();
            auto *settings = dynamic_cast<SettingsNodes *>(host.nodeEditor->findChild<QGraphicsView *>("SettingsNodes"));
            CHECK(settings && settings->isVisible());
            for (auto *item : settings->scene()->items())
            {
                auto *proxy = dynamic_cast<QGraphicsProxyWidget *>(item);
                if (!proxy)
                    continue;
                if (auto *spin = proxy->widget()->findChild<QSpinBox *>())
                {
                    if (spin->accessibleName() == "Enemy HP")
                        spin->setValue(4);
                    if (spin->accessibleName() == "Fire cooldown (ms)")
                        spin->setValue(125);
                    if (spin->accessibleName() == "Magazine")
                        spin->setValue(6);
                    if (spin->accessibleName() == "Shot damage")
                        spin->setValue(3);
                    if (spin->accessibleName() == "Reload (ms)")
                        spin->setValue(450);
                }
                if (auto *box = proxy->widget()->findChild<QComboBox *>())
                    if (box->isEditable())
                        box->setEditText("Pass");
            }
            const auto draft = host.nodeEditor->draftData();
            CHECK(draft.contains("settings"));
            {
                SceneRecovery snapshot;
                CHECK(snapshot.snapshot({}, {}, serialize(host.scene, host.library), draft));
            }
            const auto snapshots = SceneRecovery::available();
            CHECK(snapshots.size() == 1);
            SceneRecovery recovered;
            Scene restored;
            QString file, project, error;
            QJsonObject pending;
            CHECK(recovered.claim(snapshots.first(), file, project, host.library, restored, error, &pending));
            CHECK(pending == draft);
            recovered.clear();
            host.setDocument(restored, {}, {});
            CHECK(!host.nodeEditor->pending());
            host.nodeEditor->restoreDraft(pending);
            CHECK(host.nodeEditor->draftData() == draft && host.scene.hud.item != "Pass");
            CHECK(host.nodeEditor->pending() && host.nodeEditor->apply());
            CHECK(host.scene.arena->cooldown == 125 && host.scene.arena->magazine == 6 &&
                  host.scene.arena->damage == 3 && host.scene.arena->reload == 450);
            CHECK(host.scene.arena->enemyHP == 4 && host.scene.hud.item == "Pass" && !host.nodeEditor->pending());
        }
        textureExport();
        terrainWorkflow();
        terrainEdits();
        Editor w;
        w.setDocument(starterScene(), {}, {});
        w.resize(1280, 720);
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
            auto *groups = catalog.findChild<QComboBox *>("assetCategory");
            auto *assign = catalog.findChild<QPushButton *>("setCategory");
            groups->setCurrentText("Uncategorized");
            CHECK(catalog.assets->currentKey() == key);
            auto set = [&](const QString &text)
            {
                assign->click();
                submitDraft(text);
            };
            set("Garden props");
            CHECK(groups->currentText() == "Garden props");
            AssetCatalog reopened;
            reopened.refresh(items);
            auto *search = reopened.findChild<QLineEdit *>();
            search->setText("garden test");
            CHECK(reopened.assets->currentKey() == key);
            reopened.findChild<QComboBox *>("assetCategory")->setCurrentText("Buildings");
            CHECK(!reopened.assets->currentItem());
            search->clear();
            CHECK(reopened.assets->currentKey() == "house");
            set("Uncategorized");
            reopened.syncPreferences();
            CHECK(reopened.assets->categories.get(key).isEmpty());
            CHECK(groups->findText("Garden props") == -1);
        }
        for (const auto &suffix : {QString("picoscene"), QString("hpp"), QString("sprite3d"), QString("png")})
        {
            QFile original(root.filePath("existing." + suffix));
            CHECK(original.open(QIODevice::NewOnly | QIODevice::WriteOnly));
            original.write("keep");
            original.close();
            for (auto path : {root.filePath("existing"), original.fileName()})
            {
                int prompts = 0;
                choose(path, &prompts);
                if (suffix == "picoscene")
                    CHECK(!w.save(true));
                else if (suffix == "hpp")
                    w.exportHeader();
                else
                    CHECK(chooseSavePath(&w, "Test", {}, "File (*." + suffix + ")").isEmpty());
                CHECK(prompts == 1);
                CHECK(original.open(QIODevice::ReadOnly) && original.readAll() == "keep");
                original.close();
            }
        }
        choose(root.filePath("math.py"));
        w.buildApp();
        CHECK(w.buildLog.contains("picoware/apps/games/Game_math.py"));
        CHECK(QFileInfo::exists(root.filePath("Game_math.py")) && !QFileInfo::exists(root.filePath("math.py")));
        w.buildWindow->reject();
        int prompts = 0;
        choose(root.filePath("math"), &prompts);
        CHECK(chooseSavePath(&w, "Test", {}, "SD (*.py)", true).isEmpty() && prompts == 1);
        CHECK(GamePackage::appName("Moon Run") == "Game_Moon_Run_3120cbde00");
        auto large = starterWorld(Starter::Room);
        auto &objects = large.rooms[large.entry].objects;
        const auto example = objects.first();
        while (objects.size() < 1024)
            objects.append(example);
        CHECK(!largeRoomWarning(large, w.library).isEmpty());
        gameFlow(w, root);
        for (auto starter : {Starter::Room, Starter::KeyDoor, Starter::Tiles, Starter::Exploration, Starter::Maze,
                             Starter::Escape, Starter::Dungeon, Starter::Quest, Starter::Mystery, Starter::Arena})
        {
            const auto folder = root.filePath("Sample " + QString::number(int(starter)));
            w.newProject(false, starter, folder);
            CHECK(w.project.startsWith(folder + "/"));
            const auto manifest = w.project;
            const auto expected = serialize(w.scene, w.library);
            CHECK(w.save(false));
            w.openDocument(manifest);
            CHECK(serialize(w.scene, w.library) == expected);
            w.togglePlayAction->trigger();
            QTest::qWait(40);
            CHECK(w.stop->isEnabled() && (w.tileWorkspace || w.playView()->isPlaying()));
            w.stop->click();
            w.buildApp(Editor::BuildTarget::Check);
            CHECK(w.buildLog.contains("Build check passed"));
            const QDir screenshots(qEnvironmentVariable("STUDIO_TEST_SCREENSHOTS"));
            const bool capture = qEnvironmentVariableIsSet("STUDIO_TEST_SCREENSHOTS");
            if (starter == Starter::Exploration)
            {
                CHECK(w.buildLog.contains("Estimated startup peak"));
                if (capture)
                {
                    QTest::qWait(70);
                    CHECK(w.toolShelf->panel->grab().save(screenshots.filePath("check-build.png")));
                }
                w.buildWindow->reject();
                for (auto action : w.findChildren<QAction *>())
                    if (action->text() == "First game walkthrough…")
                        action->trigger();
                auto *tour = w.findChild<QDialog *>("FirstGameTour");
                CHECK(tour && tour->isVisible());
                auto *progress = tour->findChild<QProgressBar *>();
                CHECK(progress && progress->value() == 1);
                for (int i = 1; i < 6; ++i)
                {
                    for (auto *b : tour->findChildren<QPushButton *>())
                        if (b->text() == "Next")
                        {
                            b->click();
                            break;
                        }
                    CHECK(progress->value() == i + 1);
                    if (i == 3 && capture)
                    {
                        QTest::qWait(340);
                        CHECK(tour->grab().save(screenshots.filePath("first-game.png")));
                    }
                }
                tour->close();
                CHECK(serialize(w.scene, w.library) == expected);
            }
            if (w.buildWindow)
                w.buildWindow->reject();
            auto library = readLibrary();
            PlayWorld world;
            Scene entry;
            QString path, error;
            CHECK(projectOpeningScene(manifest, path).isEmpty());
            CHECK(readSceneFile(path, library, entry).isEmpty());
            CHECK(loadPlayWorld(manifest, path, entry, path, entry, library, world).isEmpty());
            auto bytes = buildPicoCalcApp(world, library, error);
            CHECK(error.isEmpty() && bytes.contains("def start("));
            const auto deployed = buildGame(world, library, error);
            CHECK(error.isEmpty() && !deployed.module.isEmpty() && !deployed.data.isEmpty());
            CHECK(GamePackage::write(folder + ".zip", "Game_Test", deployed, bool(entry.tiles), bool(entry.arena),
                                     {{"author", "Sample Author"}})
                      .isEmpty());
            const auto game = unzip(folder + ".zip");
            CHECK(game.value("README.txt").contains("Sample Author"));
            CHECK(game.value("README.txt").contains("Applications > Games"));
            CHECK(!game.contains("picoware/apps/Game_Test.py"));
            CHECK(game.value("picoware/apps/games/Game_Test" + deployed.extension) == deployed.module);
            CHECK(game.value("picoware/apps/games/Game_Test.dat") == deployed.data);
            const auto scenes = projectScenes(manifest);
            CHECK(scenes.size() == world.rooms.size());
            CHECK(GamePackage::archiveProject(folder + "-source.zip", manifest, scenes).isEmpty());
            const auto source = unzip(folder + "-source.zip");
            CHECK(source.contains("studio-checksums.json") && source.size() == scenes.size() + 2 + project_assets::sources(QDir(folder)).size());
            auto archived = source.value(world.entry);
            CHECK(project_assets::Store(QDir(folder)).decodeScene(archived).isEmpty());
            CHECK(QJsonDocument::fromJson(archived) == QJsonDocument::fromJson(expected));
            if (starter == Starter::Exploration)
            {
                {
                    SceneRecovery active;
                    CHECK(active.snapshot(path, manifest, expected));
                    CHECK(SceneRecovery::available().isEmpty());
                }
                CHECK(SceneRecovery::available().size() == 1);
                w.welcome(true);
                auto *welcome = visibleTool("Welcome");
                if (const auto dir = qEnvironmentVariable("SETTINGS_SHOTS"); !dir.isEmpty())
                    CHECK(welcome->grab().save(QDir(dir).filePath("welcome.png")));
                auto press = [welcome](QString text)
                {
                    for (auto *b : welcome->findChildren<QPushButton *>())
                        if (b->isVisible() && b->text() == text && b->isEnabled())
                        {
                            b->setFocus();
                            QTest::keyClick(b, Qt::Key_Space);
                            return;
                        }
                    qFatal("Missing Welcome button %s", qPrintable(text));
                };
                press("Preview recovery");
                CHECK(!w.recovered);
                press("Cancel");
                CHECK(!w.recovered && SceneRecovery::available().size() == 1);
                press("Preview recovery");
                press("Recover scene");
                CHECK(w.isWindowModified() && w.recovered && serialize(w.scene, w.library) == expected);
                choose(root.filePath("recovered"));
                CHECK(w.save(false) && w.file.endsWith("recovered.picoscene"));
                CHECK(SceneRecovery::available().isEmpty());
            }
        }
        auto *reader = createHelpReader(&w);
        reader->show();
        auto *search = reader->findChild<QLineEdit *>();
        auto *topics = reader->findChild<QListWidget *>();
        CHECK(topics->count() >= 28);
        for (auto term : {"Sprite Animator", "onion skin", "sprite.compose", "Input Manager", "deviceKeys", "Input released", "Export Original MIDI", "includeOriginal", "Arrange full take", "audio.arrange", "mpy-cross", "brew install mpremote", "dataDigest", "indexForId", "streamRadius", "Stream scenery in a C++ game", "PicoTennis", "Lob projectile", "Test Installed Game", "Review Unused Assets", "Share Scene Rules", "Example games", "Skyline.xm", "Firefly.mid", "Controller lane", "Gem Patrol", "tiles.actor", "midi.lane", "midi.live", "graph.draft", "studio.recovery", "Route result", "tiles.edit", "hud.edit", "studio.log", "city.place", "studio.pie", "build.install", "asset.generate", "object.event", "terrain.sculpt", "studio.settings", "prefab.update", "project.dashboard", "project.create_level", "world.update", "play.project", "Copy node ID", "Audio reward", "graph.set_arguments", "studio.coverage", "Split branches", "Signal or timeout", "graph.place_clip", "MIDI", "tracker", "Share input", "VGM", "Open Audio Studio", "MCP", "Subgraphs", "Shield Practice", "Interaction denied", "Wait Then", "Collect N", "Object Properties", "Open Object Properties from the pie menu", "Add components", "Link scale axes", "Fit box to model", "Project Assets", "Upgrade Project", "Project tracks", "Rule Explorer", "object tabs", "Use layers", "Tools dock", "Audio Studio", "piano roll", "Sound FX", "music loop", "pickup sound", "Target board", "Preview board", "Customize ribbon", "key tips", "Space X", "divider between them", "Resize the Node Editor", "Command palette", "Debug Scene", "Package and Reveal", "Create and Play", "Solo selected layer", "Live node updates", "Preview a draft Game Flow", "Build did not run", "Guard patrol", "Graph diagnostics", "Typed reward", "UI Designer", "First game walkthrough", "Estimated startup peak", "Beacon Run", "World Map", "Advance quest", "Remember room", "Watch for player", "Edit collision box", "Camera timeline", "Insert Linked Prefab", "Sky Ferry", "Run prop function", "Collision box", "State machine", "Performance profiler", "Design panel", "Cloud Run", "Round Trip", "Edit waypoints", "Bind control", "Input cooldown", "Calculate variable", "Camera pan", "Animation state", "Breakpoint", "Switchyard", "Track manager", "Design HUD", "Stream scenery", "Props collide", "Save Prop Prefab", "Pick in view", "Trade items", "Answer chosen", "Set checkpoint", "Market Day", "Random item", "Game Settings", "HUD item indicator", "AND NOT", "Timer expires", "Repeat timer", "Beat the Clock", "Open target", "Play Inspector", "Set counter", "Game Flow", "Title Menu Setup", "Fail level", "Back Up and Install", "Applications → Games", "Logo Editor", "Edit Logo", "Game Flow canvas", "Project Browser", "Recover scene", "Check Game Compatibility", "Archive Project", "Customize pie menus", "Hover help", "Scene node reference", "Play sound", "Project Dashboard", "Duplicate level", "Save, check and package",
                          "Set category", "Blender executable", "Send to Studio", "Cancel a Blender edit", "Bake in Blender",
                          "Save to Library and Return to Scene", "compact library", "Quad View", "Review bake",
                          "Delete from Library", "Rename in Library", "Select in Scene",
                          "Generate Asset", "Procedural Generator", "Bake to Mesh", "Window bays",
                          "Terrain Editor", "Save Terrain to Library", "Regenerate Active Terrain", "Bake Chunk to Library", "Crater stamp", "Scatter Assets",
                          "Check UVs", "Bake Texture Atlas", "Textures baked to face colors", "View Log", "Open Log Folder", "Close after send"})
        {
            search->setText(term);
            search->returnPressed();
            CHECK(topics->currentItem() && !topics->currentItem()->isHidden());
        }
    }
};

int main(int argc, char **argv)
{
    // The bridge tests launch this binary as a disposable Blender stand-in.
    if (argc > 1 && QByteArray(argv[1]) == "--factory-startup") {
        const auto mode = qgetenv("STUDIO_TEST_BRIDGE");
        if (mode.isEmpty()) return 0;
        const auto dir = QFileInfo(QString::fromLocal8Bit(argv[argc-1])).absoluteDir();
        CHECK(QFile(dir.filePath("opened")).open(QIODevice::WriteOnly));
        QThread::msleep(350);
        if (mode == "exit") return 1;
        CHECK(QFile::copy(dir.filePath("draft.sprite3d"), dir.filePath("edited.sprite3d")));
        if (dir.exists("draft.sprite3d.uv"))
            CHECK(QFile::copy(dir.filePath("draft.sprite3d.uv"), dir.filePath("edited.uv")));
        CHECK(QFile(dir.filePath("ready")).open(QIODevice::WriteOnly));
        return 0;
    }
    // Match the canonical project paths returned by the editor even when TMPDIR is a symlink.
    QTemporaryDir tmp(QDir(QDir::temp().canonicalPath()).filePath("studio-tests-XXXXXX"));
    CHECK(tmp.isValid());
    qputenv("XDG_CONFIG_HOME", tmp.path().toUtf8());
    qputenv("XDG_DATA_HOME", tmp.path().toUtf8());
    QApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
    prepareWidgetTests();
    QApplication app(argc, argv);
    setTestFont(app);
    app.setApplicationName("SceneStudioTest-" + QFileInfo(tmp.path()).fileName());
    QSettings::setPath(QSettings::NativeFormat, QSettings::UserScope, tmp.path());
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, tmp.path());
    StudioLog::start(tmp.path());
    if (app.arguments().size() == 3 && app.arguments().at(1) == "--midi-input")
        return StudioTest::keyboard(QDir(tmp.path()), app.arguments().at(2));
    if (app.arguments().contains("--terrain")) {
        StudioTest::terrainWorkflow();
        StudioTest::terrainEdits();
        return 0;
    }
    if (app.arguments().contains("--settings"))
        StudioTest::editorSettings();
    else if (app.arguments().contains("--rhythm"))
        StudioTest::rhythmEditor(QDir(tmp.path()));
    else if (app.arguments().contains("--tile-library"))
        StudioTest::tileLibrary(QDir(tmp.path()));
    else if (app.arguments().contains("--explorer"))
        StudioTest::projectExplorer(QDir(tmp.path()));
    else if (app.arguments().contains("--ribbon"))
        StudioTest::sceneRibbon();
    else if (app.arguments().contains("--pies"))
        StudioTest::pies(QDir(tmp.path()));
    else if (app.arguments().contains("--dashboard"))
        StudioTest::workflow(QDir(tmp.path()));
    else if (app.arguments().contains("--groups"))
        StudioTest::dockGroups(QDir(tmp.path()));
    else if (app.arguments().contains("--docks"))
    {
        StudioTest::dockDividers(QDir(tmp.path()));
        StudioTest::otherDocks();
    }
    else if (app.arguments().contains("--properties"))
        StudioTest::properties(QDir(tmp.path()));
    else if (app.arguments().contains("--recovery"))
        StudioTest::recoveryWorkflow(QDir(tmp.path()));
    else if (app.arguments().contains("--assets"))
        StudioTest::projectAssets(QDir(tmp.path()));
    else if (app.arguments().contains("--mechanics"))
        StudioTest::mechanics(QDir(tmp.path()));
    else if (app.arguments().contains("--hints"))
        StudioTest::hoverHelp(QDir(tmp.path()));
    else if (app.arguments().contains("--tools") || app.arguments().contains("--cutscenes"))
        StudioTest::integratedTools(QDir(tmp.path()));
    else if (app.arguments().contains("--audio"))
    {
        StudioTest::audioStudio(QDir(tmp.path()));
        StudioTest::midiOriginals(QDir(tmp.path()));
        StudioTest::songTimeline(QDir(tmp.path()));
    }
    else if (app.arguments().contains("--boards"))
        StudioTest::displays(QDir(tmp.path()));
    else
        StudioTest::run(QDir(tmp.path()));
}
