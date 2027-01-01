#include "appearance.hpp"
#include "play_collision.hpp"
#include "tile_workspace.hpp"
#include <QVBoxLayout>
#include "viewport.hpp"
#include "prefabs.hpp"
#include "world_editor.hpp"
#include "play_budget.hpp"
#include "game_package.hpp"
#include "graph_checks.hpp"
#include "interface_designer.hpp"
#include "function_design.hpp"
#include "route_editor.hpp"
#include "node_editor.hpp"
#include "rule_explorer.hpp"
#include "object_nodes.hpp"
#include "first_game.hpp"
#include "adventure_design.hpp"
#include <QApplication>
#include <QTemporaryDir>
#include <QScrollArea>
#include <QTest>
#include <QFile>
#include <QDir>
#include <QJsonDocument>

#define CHECK(condition)                                            \
    do                                                              \
    {                                                               \
        if (!(condition))                                           \
        {                                                           \
            fprintf(stderr, "Line %d: %s\n", __LINE__, #condition); \
            std::exit(1);                                           \
        }                                                           \
    } while (false)

#include "gameplay_replay.hpp"

static void exportTest(const PlayWorld &world, const Library &library, QString output, QString name)
{
    QString error;
    auto bytes = buildPicoCalcApp(world, library, error);
    if (bytes.isEmpty())
        qFatal("%s", qPrintable(error));
    // Plain rooms with no optional tools need bounded imports too.
    if (name == "LoadProbe")
    {
        CHECK(bytes.count("exec(_unpack(b'") > 2);
        CHECK(!bytes.contains("def _dispatch(") && !bytes.contains("def _advance_actors("));
    }
    if (!output.isEmpty())
    {
        QFile f(QDir(output).filePath(name + ".py"));
        CHECK(f.open(QIODevice::WriteOnly) && f.write(bytes) == bytes.size());
    }
}

// The next build target compiles these exports as a host game would.
static void exportHeaders(const QDir &output, const QString &models)
{
    auto assets = readLibrary();
    QString error;
    auto write = [&](const QString &name, const Scene &room)
    {
        HeaderStats stats;
        auto bytes = generateHeader(room, assets, name, &stats);
        QFile file(output.filePath(name + ".hpp"));
        CHECK(!bytes.isEmpty() && file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size());
        CHECK(writeMaterials(output.path(), room, assets, error));
        fprintf(stderr, "%s: %s\n", qPrintable(name), qPrintable(stats.summary()));
        return stats;
    };
    Scene mixed;
    mixed.spawn = {0, 0};
    mixed.objects = {{"crate", {84, 0}}, {"crate", {3, 0}}, {"crate", {200, 0}}, {exitBeaconAsset().key(), {300, 0}}, {"terrain", {320, 320}}};
    auto surface = std::make_shared<Terrain>();
    surface->generate();
    mixed.objects.last().terrain = surface;
    mixed.objects[0].id = QUuid("11111111-2222-3333-4444-555555555555");
    mixed.rules = {QJsonArray{"start", "always", "", "stream", "12"},
                   QJsonArray{"start", "always", "", "show", mixed.objects[2].id.toString(QUuid::WithoutBraces)}};
    Scene restored;
    CHECK(deserialize(serialize(mixed, assets), assets, restored, error));
    CHECK(restored.objects.first().id == mixed.objects.first().id);
    CHECK(write("Blocks", restored).active == 4);
    restored.rules = {};
    CHECK(write("Eager", restored).active == 5);

    QStringList names = {"house", "shop", "office", "warehouse", "garage", "road-flat-straight", "road-flat-bend", "road-flat-hill"};
    if (models.isEmpty())
    {
        // Use the real city layout without requiring an external model library.
        for (const auto &name : names)
        {
            Asset asset = assets.value("crate");
            asset.name = name;
            asset.mesh = "fixture";
            if (asset.roadSurface())
                asset.faces = {{{-3, 0, -42, 3, 0, -42, 3, 4, 42}, 0x7888}, {{-3, 0, -42, 3, 4, 42, -3, 4, 42}, 0x7888}};
            assets.insert("fixture-" + name, asset);
        }
    }
    else
    {
        QStringList paths, errors;
        for (auto name : names)
            paths << QDir(models).filePath(name + (name == "road-flat-hill" ? "-0" : "") + ".sprite3d");
        importAssets(paths, assets, errors, nullptr, false);
        CHECK(errors.isEmpty());
    }
    Scene city;
    CHECK(generateCityWorld(city, assets).isEmpty());
    using pico_studio::GridKind;
    CHECK(validateCity(city).isEmpty());
    auto duplicate = city;
    duplicate.objects.append(city.objects.first());
    CHECK(validateCity(duplicate).contains("occupied"));
    duplicate.objects.last().placement->col = 6;
    CHECK(!validateCity(duplicate).isEmpty());
    for (int axis : {0, 1})
    {
        const pico_studio::CityPlacement hill{GridKind::Road, 4 + (axis == 0), 4 + (axis == 1), axis, 4};
        const pico_studio::CityPlacement lot{GridKind::Lot, 4, 4, 19};
        Scene edge;
        int last;
        CHECK(placeCity(edge, assets, hill, false, -1, last).isEmpty());
        CHECK(placeCity(edge, assets, lot, false, -1, last).contains("overlaps"));
        CHECK(last == -1 && edge.objects.size() == 1);
        CHECK(placeCity(edge, assets, hill, false, -1, last).contains("occupied"));
        edge.objects.clear();
        CHECK(placeCity(edge, assets, lot, false, -1, last).isEmpty());
        CHECK(placeCity(edge, assets, hill, false, -1, last).contains("overlaps"));
        auto &object = edge.objects.first();
        object.editor->locked = true;
        const auto corner = object.position;
        CHECK(!placeCity(edge, assets, {GridKind::Lot, -5, -5, 0}, false, 0, last).isEmpty());
        CHECK(last == -1 && edge.objects.first().position == corner);
        object.editor->locked = false;
        CHECK(placeCity(edge, assets, {GridKind::Lot, -5, -5, 0}, false, 0, last).isEmpty());
        // Synthetic meshes live in the fixture library. Persist the grid references only.
        CHECK(deserialize(serialize(edge), assets, restored, error));
        CHECK(restored.objects.first().position == edge.objects.first().position);
        CHECK(restored.objects.first().scale == edge.objects.first().scale);
        CHECK(restored.objects.first().angle == edge.objects.first().angle);
    }
    city.rules.append(QJsonArray{"start", "always", "", "stream", "24"});
    const auto stats = write("City", city);
    ActorRoom desktop;
    CHECK(desktop.start(city, assets) && desktop.stream(city.spawn));
    CHECK(stats.placed == 1939 && stats.active == desktop.level.objects.size() && stats.active < 30);
}

int main(int argc, char **argv)
{
    QTemporaryDir tmp;
    CHECK(tmp.isValid());
    qputenv("XDG_DATA_HOME", tmp.path().toUtf8());
    qputenv("XDG_CONFIG_HOME", tmp.path().toUtf8());
    if (argc >= 3 && QByteArray(argv[1]) == "--headers")
    {
        QCoreApplication app(argc, argv);
        exportHeaders(app.arguments()[2], app.arguments().value(3));
        return 0;
    }
    QApplication app(argc, argv);
    loadEditorAppearance();
    if (argc == 3 && app.arguments()[1] == "--replay")
    {
        GameplayReplay::run(QDir(app.arguments()[2]));
        return 0;
    }
    // A damaged checkpoint must leave the live inventory and journal intact.
    {
        PlayState state;
        QSet<QString> bag{"Key"};
        state.objectives["quest"] = "Find the door";
        const auto saved = state.snapshot(bag);
        CHECK(state.restore(saved, bag));
        for (auto field : {"bag", "counters", "keys", "objectives", "timers"})
        {
            auto broken = saved;
            broken[field] = QJsonObject{{"Key", 1.5}};
            CHECK(!state.restore(broken, bag));
            CHECK(state.snapshot(bag) == saved);
        }
    }
    {
        auto game = TileGame::starter();
        game.initArt();
        game.layers[0] = QStringList(10, QString(12, '.'));
        game.layers[0][9] = "123456781234";
        game.layers[1] = QStringList(10, QString(12, '.'));
        game.layers[1][9][7] = '8';
        game.layers[2] = QStringList(10, QString(12, '.'));
        game.rows[9][6] = '.';
        game.layers[2][9][6] = '#';
        game.actors.append(TileActor{"Walker", {5, 8}, "ground"});
        game.actors.append(TileActor{"Flyer", {5, 7}, "horizontal"});
        const auto initial = game.json();
        QStringList changes;
        CHECK(game.editPit({{"operation","paint"},{"x",6},{"y",9},{"width",2}}, changes).isEmpty());
        CHECK(game.groundRange({5,8}).second == 5 && !game.supported({6,9}));
        CHECK(game.cell(2,6,9)=='.' && game.cell(1,7,9)=='.' && game.rows[9][7]=='.');
        CHECK(game.rules.size()==1 && !game.pitRuleIssue({}).isEmpty());
        TileGame loaded;
        CHECK(TileGame::read(game.json(),loaded) && loaded.json()==game.json());
        const auto valid = loaded.actorState();
        auto unsupported = valid;
        unsupported[0] = QJsonArray{6,8,1,0};
        CHECK(!loaded.restoreActors(unsupported) && loaded.actorState()==valid);
        loaded.advanceActors({1,1});
        CHECK(loaded.actors[0].position == QPoint(4,8) && loaded.actors[1].position == QPoint(6,7));
        CHECK(loaded.restoreActors(valid));
        CHECK(loaded.editPit({{"operation","move"},{"x",7},{"y",9},{"toX",7},{"toY",9}}, changes).isEmpty());
        CHECK(loaded.supported({6,8}) && loaded.groundRange({5,8}).second == 6);
        CHECK(loaded.rules[0].toArray()[0]=="enter:7,9,2,1");
        CHECK(loaded.editPit({{"operation","erase"},{"x",8},{"y",9}}, changes).isEmpty());
        CHECK(loaded.json()==initial);
    }
    {
        auto game = TileGame::starter();
        game.resizeMap(64, 64);
        game.initArt();
        game.layers[0] = QStringList(64, QString(64, '8'));
        game.sound = false;
        QWidget toolbar;
        new QVBoxLayout(&toolbar);
        int edits = 0;
        TileCommands commands(&toolbar);
        TileWorkspace workspace(game, [&]{ ++edits; }, nullptr, commands);
        workspace.resize(640, 640);
        workspace.show();
        QApplication::processEvents();
        auto *board = workspace.inputTarget();
        CHECK(workspace.selectBrush({{"slot",1}})["active"].toBool());
        QTest::mousePress(board, Qt::LeftButton, {}, board->rect().center());
        game.resizeMap(32, 32);
        workspace.refresh();
        QTest::mouseRelease(board, Qt::LeftButton, {}, board->rect().center());
        CHECK(edits == 0 && game.rows.size() == 32);
        game.layers[0].detach();
        for (int i = 0; i < 10; ++i) {
            workspace.togglePlay();
            QTest::keyClick(board, Qt::Key_Return);
            CHECK(workspace.liveState() && !game.layers[0].isDetached());
            workspace.liveState()->counters["previous"] = 1;
            workspace.stop();
            CHECK(!workspace.liveState() && game.layers[0].isDetached());
            CHECK(workspace.flowState()["counters"].toObject().isEmpty());
        }
    }
    // A ground shadow used to request 989 contiguous bytes during inflate.
    // Check actual exported payloads, including a partial final batch.
    QVector<PlayFace> faces;
    for (int i = 0; i < 26; ++i)
        faces.append({{QVector3D(i, 1, 0), QVector3D(i, 1, 1), QVector3D(i + 1, 1, 0)}, 0xffff, 0});
    QByteArray records;
    QTextStream packed(&records, QIODevice::WriteOnly);
    writePlayGeometry(packed, faces, true);
    packed.flush();
    int shadows = 0, visible = 0, batches = 0;
    for (const auto &line : records.split('\n'))
        if (line.startsWith("#@batch "))
        {
            const auto batch = QJsonDocument::fromJson(line.mid(8)).array();
            const auto data = qUncompress(QByteArray::fromBase64(batch[2].toString().toLatin1()));
            CHECK(!data.isEmpty() && data.size() <= 456 && data.size() % 38 == 0);
            (batch[1].toInt() == 0 ? shadows : visible) += data.size() / 38;
            ++batches;
        }
    CHECK(shadows == 26 && visible == 26 && batches == 6);
    CHECK(playGeometryCost(faces, true).batches == batches);
    const bool budgets = argc == 3 && QByteArray(argv[1]) == "--budgets";
    QString output = argc == 2 ? QString::fromLocal8Bit(argv[1]) : QString();
    auto assets = readLibrary();
    QString project = QFINDTESTDATA("../examples/Beacon Run - Harbor/Beacon Run - Harbor.picoproject");
    QString file, error;
    CHECK(projectOpeningScene(project, file).isEmpty());
    Scene blocked;
    blocked.spawn = {0, 0};
    blocked.objects = {{"crate", {0, 0}}};
    const auto target = blocked.objects.first().id.toString(QUuid::WithoutBraces);
    CHECK(!playerStartError(blocked, assets).isEmpty());
    blocked.rules.append(QJsonArray{"start", "always", "", "passable", target});
    CHECK(playerStartError(blocked, assets).isEmpty());
    blocked.rules.append(QJsonArray{"start", "always", "", "solid", target});
    CHECK(!playerStartError(blocked, assets).isEmpty());
    blocked.rules = {};
    blocked.rules.append(QJsonArray{"start", "always", "", "toggleSolid", target});
    CHECK(playerStartError(blocked, assets).isEmpty());
    blocked.objects.first().event.trigger = "touch";
    CHECK(!playerStartError(blocked, assets).isEmpty());
    blocked.objects.first().asset = "absent";
    CHECK(playerStartError(blocked, assets).contains("Missing asset"));
    Scene harbor;
    CHECK(readSceneFile(file, assets, harbor).isEmpty());
    PlayWorld world;
    error = loadPlayWorld(project, file, harbor, file, harbor, assets, world);
    if (!error.isEmpty())
        qFatal("%s", qPrintable(error));
    CHECK(world.rooms.size() == 3);
    for (const auto &room : world.rooms)
    {
        QJsonArray rows;
        CHECK(logic::compile(logic::decode(logic::encode(logic::fromRules(room.rules))), GameKind::Room, rows).isEmpty());
        CHECK(rows == room.rules);
        CHECK(!resourceBudget(room, assets).isEmpty());
    }
    exportTest(world, assets, output, "Beacon");
    auto patch = world;
    patch.rooms[world.entry].objects[0].event.prompt = "Depart";
    CHECK(saveSchema(patch, assets) == saveSchema(world, assets));
    exportTest(patch, assets, output, "BeaconPatch");
    patch.rooms[world.entry].objects.swapItemsAt(0, 1);
    CHECK(saveSchema(patch, assets) != saveSchema(world, assets));

    Scene stress;
    for (int i = 0; i < 12; ++i)
    {
        auto timer = "tick" + QString::number(i);
        stress.rules.append(QJsonArray{"start", "always", "", "every", timer + "=500"});
        for (int j = 0; j < 10; ++j)
            stress.rules.append(QJsonArray{"timer:" + timer, "always", "", "add", timer + "=1"});
    }
    stress.rules.append(QJsonArray{"start", "always", "", "bind", "store=Down"});
    stress.rules.append(QJsonArray{"pressed:store", "always", "", "save", "probe"});
    stress.rules.append(QJsonArray{"start", "always", "", "bind", "recall=Left"});
    stress.rules.append(QJsonArray{"pressed:recall", "always", "", "load", "probe"});
    CHECK(validateRules(stress.rules, GameKind::Room).isEmpty());
    exportTest({"main", {{"main", stress}}}, assets, output, "LoadProbe");

    QJsonArray typed{
        QJsonArray{"start", "always", "", "call", "reward|5,2|points"},
        QJsonArray{"function:reward|amount:int,bonus:bool|int", "always", "", "return", "arg.amount*(1+arg.bonus)"},
        QJsonArray{"start", "always", "", "call", "hasPoints|points|rich"},
        QJsonArray{"function:hasPoints|n:int|bool", "always", "", "return", "arg.n"}};
    CHECK(validateRules(typed, GameKind::Room).isEmpty());
    auto malformed = typed;
    malformed[0] = QJsonArray{"start", "always", "", "call", "reward|1|points"};
    CHECK(!validateRules(malformed, GameKind::Room).isEmpty());
    malformed = typed;
    malformed[1] = QJsonArray{"function:reward|amount:int,bonus:bool|int", "always", "", "return", "arg.unknown"};
    CHECK(!validateRules(malformed, GameKind::Room).isEmpty());
    PlayState calc;
    QSet<QString> bag;
    QString notice, ending;
    RuleContext ctx{bag, notice, ending};
    CHECK(ctx.run(typed, "start", calc) && calc.counters.value("points") == 10 && calc.counters.value("rich") == 1);
    CHECK(logic::inspectGraph(typed, harbor).isEmpty());
    {
        const QJsonArray ask{
            QJsonArray{"start", "always", "", "call", "prompt"},
            QJsonArray{"start", "always", "", "add", "skipped=1"},
            QJsonArray{"function:prompt", "always", "", "emit", "done"},
            QJsonArray{"function:prompt", "always", "", "ask", "shop|Go?|Yes|No"},
            QJsonArray{"signal:done", "always", "", "add", "seen=1"},
            QJsonArray{"choice:shop=1", "always", "", "add", "answered=1"}};
        RuleContext context{bag, notice, ending};
        CHECK(!context.run(ask, "start", calc));
        CHECK(calc.functionSignatures.isEmpty() && calc.counters.value("seen") == 1);
        CHECK(!calc.counters.contains("skipped") && !calc.dialogue.isEmpty());
        CHECK(context.run(ask, calc.answer(), calc) && calc.counters.value("answered") == 1);
        CHECK(calc.counters.value("seen") == 1);
        CHECK(!validateRules(QJsonArray{QJsonValue(QJsonArray{"start", "always", "", "allow", ""})}, GameKind::Room).isEmpty());
        QJsonArray delay{QJsonArray{"start", "cooldown", "gate=500", "add", "hit=1"},
                         QJsonArray{"timer:gate", "always", "", "add", "bonus=1"}};
        CHECK(logic::inspectGraph(delay, harbor).isEmpty());
        QJsonArray chain{QJsonArray{"AND", "flag", "ready"}, QJsonArray{"AND", "cooldown", "gate=500"}};
        delay[0] = QJsonArray{"start", "chain", chain, "add", "hit=1"};
        CHECK(logic::inspectGraph(delay, harbor).isEmpty());
        chain[1] = QJsonArray{"AND NOT", "cooldown", "gate=500"};
        delay[0] = QJsonArray{"start", "chain", chain, "add", "hit=1"};
        CHECK(!logic::inspectGraph(delay, harbor).isEmpty());
        CHECK(logic::subgraphs::groupRules(logic::fromRules(delay), {0}).size() == 4);
        const auto cycles = logic::cyclicHandlers({{"entry", {"a"}}, {"a", {"b"}}, {"b", {"a", "end"}}, {"self", {"self"}}});
        CHECK(cycles == QSet<QString>({"a", "b", "self"}));
    }
    {
        using namespace logic;
        Scene scene;
        Object prop;
        prop.asset = "tree";
        scene.objects.append(prop);
        const auto id = prop.id.toString(QUuid::WithoutBraces);
        for (bool chained : {false, true})
        {
            QJsonArray rows{QJsonArray{"contact:" + id, "cooldown", "gate=500", "add", "hit=1"},
                            QJsonArray{"timer:gate", "always", "", "add", "bonus=1"}};
            if (chained)
                rows[0] = QJsonArray{"contact:" + id, "chain", QJsonArray{QJsonArray{"AND", "flag", "ready"},
                                                                           QJsonArray{"AND", "cooldown", "gate=500"}}, "add", "hit=1"};
            scene.rules = rows;
            for (const auto &layout : {QJsonArray{}, encode(fromRules(rows))})
            {
                scene.nodeLayout = layout;
                auto g = sceneGraph(layout, rows, GameKind::Room);
                CHECK(studio_nodes::RuleIndex(g, scene).branch(g.size() - 1).props.contains(prop.id));
                auto group = subgraphs::groupRules(g, {0});
                CHECK(group.size() == g.size());
                QJsonArray ownedLayout;
                CHECK(ownedRules(scene, {prop.id}, true, &ownedLayout) == rows);
                auto names = callbackNames(rows);
                Graph instance;
                CHECK(appendInstance(instance, rows, ownedLayout, {}, names, GameKind::Room).isEmpty());
                CHECK(instance[chained ? 2 : 1].value == "gate_2=500" && instance[instance.size() - 3].value == "gate_2");
                studio_nodes::appendGroup(g, group, "Bonus");
                QJsonArray both;
                CHECK(compile(g, GameKind::Room, both).isEmpty() && both.size() == 4);
                PlayState state;
                state.flags.insert("ready");
                RuleContext run{bag, notice, ending};
                run.instance = prop.id;
                run.run(both, "contact:" + id, state);
                CHECK(state.timers.size() == 2);
                state.advance(500, [](QString) {}, [&](QString event, QUuid owner) {
                    RuleContext callback{bag, notice, ending};
                    callback.instance = owner;
                    callback.run(both, event, state);
                });
                CHECK(state.counters["bonus"] == 2 && state.counters["hit"] == 2);
            }
        }
        QSet<QString> reserved;
        const auto instance = instanceRules({QJsonArray{"signal:gate", "cooldown", "gate=500", "message", "gate"},
                                             QJsonArray{"timer:gate", "always", "", "add", "bonus=1"}}, {}, reserved);
        CHECK(instance[0].toArray()[0] == "signal:gate" && instance[0].toArray()[2] == "gate_2=500");
        CHECK(instance[0].toArray()[4] == "gate" && instance[1].toArray()[0] == "timer:gate_2");
        for (auto event : QStringList{"signal:go", "watch:" + id + "|signal|go|0|0|0|0|0"})
        {
            const QJsonArray rows{QJsonArray{"contact:" + id, "always", "", "message", "go"},
                                  QJsonArray{event, "always", "", "add", "bonus=1"}};
            auto g = fromRules(rows);
            g[2].code = "message(\"go\")\nemit(\"go\")";
            auto part = subgraphs::groupRules(g, {2});
            CHECK(part.size() == 6);
            studio_nodes::appendGroup(g, part, "Signal");
            CHECK(g[8].code == "message(\"go\")\nemit(\"go_2\")");
            CHECK(g[9].value.contains("go_2"));
            QJsonArray compiled;
            CHECK(compile(g, GameKind::Room, compiled).isEmpty());
        }
        for (auto op : QStringList{"quest", "strike"})
        {
            const auto arg = op == "quest" ? QString("courier|0|1|Done|Token") : id + "|1,1,Token,-";
            scene.rules = {QJsonArray{"start", "always", "", op, arg}, QJsonArray{"start", "has", "Token", "add", "got=1"}};
            CHECK(itemWarning(scene, scene.rules, true).isEmpty());
            auto g = fromRules(scene.rules);
            g[4].value = "Elsewhere";
            const auto choices = studio_nodes::valueChoices(g, 4, "", &scene, false);
            CHECK(std::any_of(choices.begin(), choices.end(), [](const auto &option) { return option.value == "Token"; }));
        }
    }
    const QJsonArray audioCalls{
        QJsonArray{"pickup", "always", "", "call", "rewardAudio|music@Loop@125@262.0.330.392,fx@Coin@80@784.1047|local.played"},
        QJsonArray{"function:rewardAudio|theme:music,jingle:fx|bool", "always", "", "music", "arg.theme"},
        QJsonArray{"function:rewardAudio|theme:music,jingle:fx|bool", "always", "", "call", "ring|arg.jingle|local.rang"},
        QJsonArray{"function:rewardAudio|theme:music,jingle:fx|bool", "always", "", "return", "1"},
        QJsonArray{"function:ring|cue:fx|int", "always", "", "sound", "arg.cue"},
        QJsonArray{"function:ring|cue:fx|int", "always", "", "return", "2"}};
    CHECK(validateRules(audioCalls, GameKind::Room).isEmpty());
    PlayState sounds;
    CHECK(ctx.run(audioCalls, "pickup", sounds));
    CHECK(sounds.music == "Loop|125|262,0,330,392" && sounds.effect == "Coin|80|784,1047");
    CHECK(sounds.counters.value("local.rang") == 2 && sounds.counters.value("local.played") == 1);
    auto wrong = audioCalls;
    wrong[1] = QJsonArray{"function:rewardAudio|theme:music,jingle:fx|bool", "always", "", "music", "arg.jingle"};
    CHECK(!validateRules(wrong, GameKind::Room).isEmpty());
    wrong = audioCalls;
    wrong[2] = QJsonArray{"function:rewardAudio|theme:music,jingle:fx|bool", "always", "", "call", "ring|arg.theme|local.rang"};
    CHECK(!validateRules(wrong, GameKind::Room).isEmpty());
    const QJsonArray bad{
        QJsonArray{"start", "always", "", "call", "absent"},
        QJsonArray{"function:loop", "always", "", "call", "loop"},
        QJsonArray{"start", "always", "", "set", "n=1"},
        QJsonArray{"start", "always", "", "set", "n=2"},
        QJsonArray{"start", "always", "", "finish", "Done"},
        QJsonArray{"start", "always", "", "message", "Too late"}};
    CHECK(logic::inspectGraph(bad, harbor).size() == 5);

    // Test road extents at an intersection with a small synthetic ramp.
    auto streetAssets = assets;
    Asset ramp;
    ramp.name = "road-flat-hill";
    ramp.faces = {{{-3, 0, -42, 3, 0, -42, 3, 4, 42}, 0x7888}, {{-3, 0, -42, 3, 4, 42, -3, 4, 42}, 0x7888}};
    streetAssets.insert(ramp.name, ramp);
    Scene street;
    street.rules = typed;
    street.rules.append(QJsonArray{"start", "always", "", "stream", "12"});
    for (int z = 0; z < 3; ++z)
    {
        Object segment;
        segment.asset = ramp.name;
        applyCityPlacement(segment, {pico_studio::GridKind::Road, 0, z, 0, 4});
        street.objects << segment;
    }
    qint64 peak = 0;
    CHECK(resourceBudget(street, streetAssets, &peak).join(" ").contains("1 of 3 pages active") && peak > 0);
    ActorRoom roads;
    CHECK(roads.start(street, streetAssets) && roads.stream({0, 0}) && roads.level.objects.size() == 1);
    CHECK(roads.stream({0, 84}) && roads.level.objects.size() == 2);
    CHECK(roads.stream({0, 210}) && roads.level.objects.size() == 1);
    // Add ten lots in each of 100 blocks. The centers stay clear of the
    // road tests. Only the local lot and shared geometry should be resident.
    for (int col = -5; col < 5; ++col)
        for (int row = -5; row < 5; ++row)
            for (int slot = 0; slot < 10; ++slot)
            {
                Object lot;
                lot.asset = "crate";
                applyCityPlacement(lot, {pico_studio::GridKind::Lot, col, row, slot, 1});
                street.objects.append(lot);
            }
    ActorRoom blocks;
    CHECK(blocks.start(street, streetAssets) && blocks.stream({0, 0}) && blocks.level.objects.size() == 1);
    CHECK(blocks.stream(street.objects[3].position) && blocks.level.objectIndex(street.objects[3].id) >= 0);
    CHECK(blocks.stream({0, 0}) && blocks.level.objectIndex(street.objects[3].id) < 0);
    exportTest({"main", {{"main", street}}}, streetAssets, output, "RoadProbe");

    if (budgets)
    {
        QDir folder(app.arguments()[2]);
        CHECK(folder.exists() && folder.isEmpty());
        auto package = [&](QString name, const PlayWorld &w, const Library &lib)
        {
            QString issue;
            auto game = buildGame(w, lib, issue);
            if (!issue.isEmpty())
                qFatal("%s", qPrintable(issue));
            CHECK(game.extension == ".mpy");
            auto path = folder.filePath(name + "-PicoCalc.zip");
            CHECK(GamePackage::write(path, name, game, w.rooms[w.entry].tiles.has_value()).isEmpty());
            fprintf(stderr, "%s %lld bytes\n", qPrintable(name), static_cast<long long>(game.size()));
        };
        auto gem = starterWorld(Starter::Tiles);
        gem.rooms[gem.entry].tiles->sound = false;
        package("GemTrail", gem, assets);
        package("Beacon", world, assets);
        package("LoadProbe", {"main", {{"main", stress}}}, assets);
        Scene sensors;
        sensors.objects = {{"crate", {0, 0}}};
        const auto id = sensors.objects[0].id.toString(QUuid::WithoutBraces);
        sensors.rules.append(QJsonArray{"start", "always", "", "rotate", id + "|0"});
        sensors.rules.append(QJsonArray{"watch:" + id + "|enter||200|0|0|0|0", "always", "", "add", "hit0=1"});
        CHECK(validateRules(sensors.rules, GameKind::Room).isEmpty() && sensors.checkTargets().isEmpty());
        package("Sensors", {"main", {{"main", sensors}}}, assets);
        package("RoadProbe", {"main", {{"main", street}}}, streetAssets);
        return 0;
    }

    // Live slot zero is authored object one. Pick it, edit it and reopen.
    {
        Scene room;
        room.spawn = {0, 0};
        room.objects = {{"crate", {84, 0}}, {"crate", {3, 0}}};
        room.objects[1].height = .9;
        room.rules.append(QJsonArray{"start", "always", "", "stream", "12"});
        Preview view(room, assets);
        view.resize(320, 320);
        view.show();
        view.resetScene();
        view.world = {"main", {{"main", room}}};
        CHECK(!view.setMode(Preview::Playing));
        int hit = -1;
        view.select = [&](int i)
        { hit = i; };
        QTest::mouseClick(&view, Qt::LeftButton, Qt::NoModifier, QPoint(160, 160));
        CHECK(hit == 1);
        room.objects[hit].position.setX(4);
        view.updateObjects({hit});
        CHECK(view.liveActors()->level.objects.first().position.x() == 4);
        view.setMode(Preview::Editing);
        Scene reopened;
        CHECK(deserialize(serialize(room, assets), assets, reopened, error));
        ActorRoom trip;
        CHECK(trip.start(reopened, assets) && trip.stream({0, 0}) && trip.stream({84, 0}));
        CHECK(trip.level.objects.first().id == room.objects.first().id);
        CHECK(trip.stream({0, 0}) && trip.level.objects.first().id == room.objects[hit].id);
        CHECK(trip.level.objects.first().position.x() == 4);

        // A scenery edit must not rewind a moving actor or lose its spawned copy.
        auto id = room.objects.first().id.toString(QUuid::WithoutBraces);
        room.rules.append(QJsonArray{"start", "always", "", "patrol", id + "|0,4,1"});
        ActorRoom live;
        PlayState state;
        CHECK(live.start(room, assets) && live.stream(room.spawn));
        live.command("patrol", id + "|0,4,1", state);
        live.advance(1, room.spawn);
        CHECK(live.command("duplicate", id + "|2,0", state));
        const auto copy = live.level.objects.at(1).id;
        room.objects[1].position.setX(50);
        live.rebuildObjects(room, assets, room.spawn);
        CHECK(live.level.objects.size() == 2 && live.level.objects.first().position == QPointF(84, 1));
        CHECK(live.level.objects.at(1).id == copy && live.level.objects.at(1).position == QPointF(86, 1));
    }

    auto copy = harbor;
    copy.objects[3].scale[0] = 1.7;
    copy.objects[4].angle = 75;
    CHECK(updateLinked(copy, 3, false) == 2);
    CHECK(copy.objects[4].scale[0] == 1.7 && copy.objects[4].angle == 75);
    if (!deserialize(serialize(copy, assets), assets, copy, error))
    {
        fprintf(stderr, "%s\n", qPrintable(error));
        return 1;
    }
    CHECK(updateLinked(copy, 4, true) == 1 && copy.objects[4].angle == 0);
    CHECK(copy.objects[4].scale[0] == 1.7 && copy.objects[4].position == harbor.objects[4].position);
    CHECK(copy.objects[0].prefab.isEmpty());
    const auto lookout = world.rooms.value("scenes/Lookout.picoscene");
    const auto tower = world.rooms.value("scenes/Tower.picoscene");
    Scene templateRoom, instances;
    CHECK(makePrefab(tower, {1}, templateRoom).isEmpty());
    QSet<int> added;
    for (int repeat = 0; repeat < 2; ++repeat)
        CHECK(insertPrefab(instances, templateRoom, {double(repeat) * 3, 0}, added, true).isEmpty());
    CHECK(validateRules(instances.rules, GameKind::Room).isEmpty());
    QSet<QString> cues;
    for (auto r : instances.rules)
        if (r.toArray()[3] == "timeline")
        {
            auto name = r.toArray()[4].toString().section(';', 1, 1).section(',', 6, 6);
            CHECK(name != "lit" && !cues.contains(name));
            cues.insert(name);
            CHECK(std::any_of(instances.rules.cbegin(), instances.rules.cend(), [&](auto v)
                              { return v.toArray()[0] == "signal:" + name && v.toArray()[3] == "sound"; }));
        }
    CHECK(cues.size() == 2);
    PlayState state;
    ActorRoom actors;
    CHECK(actors.start(lookout, assets));
    const auto id = lookout.objects[2].id.toString(QUuid::WithoutBraces);
    {
        ActorRoom copies;
        PlayState life;
        const QJsonArray machine{QJsonArray{"start", "always", "", "machine", id + "|idle;idle,use,active,missing,0"},
                                 QJsonArray{"start", "always", "", "notify", id + "|use"}};
        const auto issues = logic::inspectGraph(machine, lookout);
        CHECK(issues.size() == 1 && issues.first().message == "Missing handler for function:missing");
        PlayState transition;
        RuleContext notify{bag, notice, ending};
        CHECK(notify.run(machine, "start", transition));
        CHECK(transition.executionLog.contains(issues.first().message));
        CHECK(copies.start(lookout, assets));
        CHECK(copies.command("duplicate", id + "|1,0", life));
        life.timers["global"] = {100, 100};
        for (int n = 0; n < 100; ++n)
        {
            const auto prior = copies.prototypes.firstKey();
            const auto prefix = PlayState::timerKey({}, prior);
            life.timers[prefix + "pulse"] = {100, 100};
            life.counters[prefix + "$hp"] = 0;
            life.room.machines[prior] = {"idle;idle,use,active,-,0", "active", 1};
            copies.command("destroy", prior.toString() + "|", life);
            CHECK(life.timers.size() == 1 && life.timers.contains("global"));
            CHECK(copies.command("duplicate", prior.toString() + "|1,0", life));
            const auto next = copies.prototypes.firstKey();
            CHECK(next != prior && copies.prototypes.value(next) == QUuid(id));
            CHECK(life.room.machines.size() == 1 && life.room.machines.value(next).state == "idle");
            CHECK(life.counters.isEmpty() && copies.prototypes.size() == 1);
        }
        for (int n = 0; n < ActorRoom::pendingLimit; ++n)
            CHECK(copies.enqueue(QString::number(n), QUuid(id)));
        CHECK(!copies.enqueue("extra", QUuid(id)) && copies.pendingOverflow);
        auto saved = copies.save();
        auto pending = saved["pending"].toArray();
        pending.append(QJsonArray{"extra", id});
        saved["pending"] = pending;
        ActorRoom restored;
        CHECK(restored.start(lookout, assets) && restored.restore(saved));
        CHECK(restored.pendingOverflow && restored.pending == copies.pending);
    }
    actors.command("guard", id + "|5,90,90,1,seen,lost", state);
    actors.advance(.2, {3, -6});
    CHECK(actors.cues.isEmpty());
    actors.obstacles = {{2, -2, 2, 1}};
    actors.advance(.2, {3, 0});
    CHECK(actors.cues.isEmpty());
    actors.obstacles.clear();
    actors.advance(.2, {3, 0});
    CHECK(actors.cues == QStringList{"seen"});
    actors.advance(.25, {3, -7});
    CHECK(actors.cues.last() == "lost" && actors.level.objects[2].position == lookout.objects[2].position);
    const auto config = id + "|5,90,90,1,seen,lost,1;3,-3;4,-3";
    actors.command("guard", config, state);
    actors.advance(.2, {3, 0});
    auto beforeLoss = actors.level.objects[2].position;
    actors.advance(.2, {3, -7});
    CHECK(actors.level.objects[2].position.y() > beforeLoss.y());
    ActorRoom patrol;
    CHECK(patrol.start(lookout, assets) && patrol.restore(actors.save()));
    CHECK(patrol.motion.value(QUuid(id)).route.size() == 2);
    patrol.obstacles.clear();
    for (int j = 0; j < 20; ++j)
        patrol.advance(.25, {3, -20});
    CHECK(patrol.motion.value(QUuid(id)).phase == 0 && patrol.level.objects[2].position.y() <= -2.9);
    ActorRoom animated;
    CHECK(animated.start(tower, assets));
    const auto track = tower.rules[6].toArray()[4].toString();
    animated.command("timeline", track, state);
    animated.advance(.75, {});
    CHECK(animated.cues == QStringList{"lit"} && animated.level.objects[1].scale[0] == 1.6);
    ActorRoom resumed;
    CHECK(resumed.start(tower, assets) && resumed.restore(animated.save()));
    resumed.advance(.75, {});
    CHECK(resumed.cues.isEmpty() && resumed.level.objects[1].angle == 360);
    CHECK(!resumed.renderDirty.isEmpty() && !resumed.changed.isEmpty());
    resumed.renderDirty.clear();
    resumed.command("move", resumed.level.objects.at(0).id.toString() + "|1,0", state);
    CHECK(resumed.renderDirty.size() == 1 && resumed.changed.size() >= 2);
    RoomTools cameraTrack;
    cameraTrack.startCamera("0,0,0,0,0,1,-;500,1,0,1,45,1,mid;1000,2,0,2,90,1,end");
    cameraTrack.tick(500);
    CHECK(cameraTrack.cues == QStringList{"mid"} && cameraTrack.view({}).eye.x() == 1);
    RoomTools reloaded;
    reloaded.load(cameraTrack.save());
    reloaded.tick(500);
    CHECK(reloaded.cues == QStringList{"end"} && reloaded.view({}).eye.x() == 2);
    CHECK(!validateRules(QJsonArray{QJsonValue(QJsonArray{"start", "always", "", "guard", id + "|1,361,0,1,a,b"})}, GameKind::Room).isEmpty());
    CHECK(!validateRules(QJsonArray{QJsonValue(QJsonArray{"start", "always", "", "cameraPath", "0,0,0,0,0,1,-;0,1,0,0,0,1,-"})}, GameKind::Room).isEmpty());
    CHECK(!validateRules(QJsonArray{QJsonValue(QJsonArray{"start", "always", "", "quest", "q|1|1|Loop|Coin"})}, GameKind::Room).isEmpty());

    QMainWindow tools;
    auto *shelf = new ToolShelf(&tools);
    tools.resize(1000, 620);
    tools.show();
    auto capture = [&](QString name)
    {
        QTest::qWait(50);
        CHECK(!QApplication::activeModalWidget() && shelf->count() == 1);
        auto d = shelf->form(0);
        CHECK(d->isVisible() && d->window() == &tools);
        if (!output.isEmpty())
            CHECK(shelf->panel->grab().save(QDir(output).filePath(name + ".png")));
        if (name == "world-map")
        {
            auto map = d->findChild<QScrollArea *>()->widget();
            auto destinations = d->findChildren<QComboBox *>().last();
            QTest::mouseClick(map, Qt::LeftButton, Qt::NoModifier, QPoint(575, 65));
            CHECK(destinations->currentData() == "scenes/Tower.picoscene");
            QTest::mouseClick(map, Qt::LeftButton, Qt::NoModifier, QPoint(338, 65));
            CHECK(destinations->currentData() == "scenes/Lookout.picoscene");
        }
        if (name == "keyframes")
        {
            auto scrub = d->findChild<QSlider *>();
            scrub->setValue(750);
            bool hit = false;
            for (auto label : d->findChildren<QLabel *>())
                hit |= label->text().contains("Scale 1.60");
            CHECK(hit);
        }
        auto buttons = d->findChild<QDialogButtonBox *>();
        CHECK(buttons);
        buttons->button(QDialogButtonBox::Ok)->click();
        CHECK(!shelf->count());
    };
    auto reward = logic::fromRules(typed);
    QString value;
    auto readValue = [&](QString text)
    { value = text; };
    studio_nodes::functionDialog(&tools, reward, 3, readValue);
    capture("parameters");
    CHECK(value == reward[3].value);
    studio_nodes::functionDialog(&tools, reward, 2, readValue);
    capture("arguments");
    CHECK(value == reward[2].value);
    const auto audioGraph = logic::fromRules(audioCalls);
    studio_nodes::functionDialog(&tools, audioGraph, 3, readValue);
    capture("audio-parameters");
    CHECK(value == audioGraph[3].value);
    studio_nodes::functionDialog(&tools, audioGraph, 2, readValue);
    auto *theme = shelf->form(0)->findChild<QComboBox *>("ArgumentType1");
    auto *effect = shelf->form(0)->findChild<QComboBox *>("ArgumentType2");
    CHECK(theme && effect && theme->currentText() == "Loop" && effect->currentText() == "Coin");
    CHECK(theme->currentData() == "music@Loop@125@262.0.330.392" && effect->currentData() == "fx@Coin@80@784.1047");
    for (int i = 0; i < effect->count(); ++i)
        CHECK(effect->itemData(i).toString().startsWith("fx@"));
    const int jump = effect->findData("fx@Jump@45@196.247.330.440.587.784.1047.1319");
    CHECK(jump >= 0);
    effect->setCurrentIndex(jump);
    capture("audio-arguments");
    CHECK(value.startsWith("rewardAudio|music@Loop@125@262.0.330.392,fx@Jump@45@"));
    {
        logic::Graph graph;
        for (const auto &preset : studio_nodes::scenePresets(GameKind::Tiles))
            if (preset.name == "Item reward")
                graph = logic::decode(preset.data.toArray());
        CHECK(graph.size() > 5);
        studio_nodes::functionDialog(&tools, graph, 2, readValue);
        auto *item = shelf->form(0)->findChild<QComboBox *>("ArgumentType1");
        CHECK(item && item->isEditable() && item->currentText() == "Coin");
        item->setEditText("Gold token");
        capture("item-arguments");
        CHECK(value == "pickupReward|item@Gold token,2,fx@Coin@80@784.1047|local.reward");
        studio_nodes::functionDialog(&tools, graph, 5, readValue);
        item = shelf->form(0)->findChild<QComboBox *>("ArgumentType1");
        CHECK(item && item->currentData() == "arg.item");
        capture("item-forwarding");
        CHECK(value == graph.at(5).value);
    }
    studio_nodes::editRoute(&tools, lookout, config, true, readValue);
    capture("guard-patrol");
    CHECK(value == config);
    auto layers = logic::fromRules(QJsonArray{
        QJsonArray{"start", "always", "", "hud", "life|bar|HP|8|8"},
        QJsonArray{"start", "always", "", "hud", "score|counter|points|216|8"},
        QJsonArray{"interact", "always", "", "panel", "menu|Harbor|28|51|-|Return to the pier=-|Show cargo=bag"},
        QJsonArray{"signal:bag", "always", "", "panel", "inventory|Cargo|28|51|-"}});
    int selected = 8;
    studio_nodes::Canvas layerCanvas;
    layerCanvas.changed = [] {};
    layerCanvas.report = [](QString) {};
    layerCanvas.graph = layers;
    layerCanvas.selected = {selected};
    studio_nodes::InterfaceDesigner designer(layerCanvas, nullptr);
    bool finished = false;
    designer.done = [&]
    { finished = true; };
    designer.begin(GameKind::Room);
    designer.findChild<QSpinBox *>("LayerX")->setValue(24);
    designer.findChild<QPushButton *>("Main")->click();
    CHECK(finished);
    layers = layerCanvas.graph;
    CHECK(layers[selected].value.startsWith("menu|Harbor|24|51"));
    QJsonArray layoutRows;
    CHECK(logic::compile(layers, GameKind::Room, layoutRows).isEmpty());
    CHECK(logic::inspectGraph(layoutRows, harbor).isEmpty());
    Scene demo;
    demo.rules = typed;
    std::unique_ptr<NodeEditor> editor(NodeEditor::create(demo, assets));
    editor->resize(1040, 480);
    editor->reload();
    editor->showSceneRules();
    editor->show();
    QTest::qWait(70);
    int paused = 0;
    editor->setBreakpoint = [&](int row)
    { paused = row; };
    auto actionCanvas = static_cast<studio_nodes::Canvas *>(nullptr);
    for (auto *child : editor->findChildren<QWidget *>())
        if (auto *c = dynamic_cast<studio_nodes::Canvas *>(child); c && c->toggleBreakpoint)
            actionCanvas = c;
    CHECK(actionCanvas);
    actionCanvas->frame();
    CHECK(actionCanvas->graph.size() == 12);
    auto hit = actionCanvas->graph[2].pos + QPointF(105, 14);
    auto origin = actionCanvas->world({});
    auto point = ((hit - origin) / (actionCanvas->world({1, 0}).x() - origin.x())).toPoint();
    QTest::mouseClick(actionCanvas, Qt::LeftButton, Qt::NoModifier, point);
    CHECK(paused == 1);
    editor->trace(1, &calc, paused);
    CHECK(actionCanvas->executing.contains(2) && actionCanvas->live[2].contains("10"));
    if (!output.isEmpty())
        CHECK(editor->grab().save(QDir(output).filePath("typed-reward.png")));
    QTest::mouseClick(actionCanvas, Qt::LeftButton, Qt::NoModifier, point);
    CHECK(!paused);
    editor->hide();
    bool saved = false;
    editWorld(&tools, project, file, harbor, assets, 0, [&](Scene result)
              {harbor=std::move(result);saved=true; });
    capture("world-map");
    CHECK(saved);
    auto box = lookout.rules[5].toArray()[4].toString();
    studio_nodes::boxDialog(&tools, lookout, assets, box, readValue);
    capture("box-view");
    CHECK(value == box);
    studio_nodes::timelineDialog(&tools, "timeline", track, readValue);
    capture("keyframes");
    CHECK(value == track);
    tools.hide();

    Preview preview(harbor, assets);
    preview.resize(560, 480);
    preview.show();
    preview.resetScene();
    {
        const auto initial = preview.framing();
        const auto pos = preview.rect().center();
        int menus = 0;
        preview.assetMenu = [&](int, QPoint) { ++menus; };
        auto dragView = [&](Qt::KeyboardModifiers mods, Qt::MouseButton button = Qt::MiddleButton) {
            preview.restoreFraming(initial);
            QTest::mousePress(&preview,button,mods,pos);
            QTest::mouseRelease(&preview,button,mods,pos+QPoint(36,-18));
            return preview.framing();
        };
        const auto orbit = dragView({});
        CHECK(orbit.pose.heading != initial.pose.heading && orbit.distance == initial.distance);
        CHECK(dragView({},Qt::RightButton).pose.eye == orbit.pose.eye && menus == 0);
        const auto look = dragView(Qt::AltModifier,Qt::RightButton);
        CHECK(look.pose.eye == initial.pose.eye && look.pose.heading != initial.pose.heading);
        QTest::mouseClick(&preview,Qt::RightButton,{},pos);
        CHECK(menus == 1);
        preview.assetMenu = {};
        const auto pan = dragView(Qt::ShiftModifier);
        CHECK(pan.pose.heading == initial.pose.heading && pan.pose.eye != initial.pose.eye);
        CHECK(dragView(Qt::ControlModifier).distance < initial.distance);
        const auto dolly = dragView(Qt::ControlModifier|Qt::ShiftModifier);
        CHECK(dolly.distance == initial.distance && dolly.pose.eye != initial.pose.eye);
        QWheelEvent wheel(pos,preview.mapToGlobal(pos),{},{0,120},Qt::NoButton,{},Qt::NoScrollPhase,false);
        QApplication::sendEvent(&preview,&wheel);
        CHECK(preview.framing().distance < initial.distance);
        preview.restoreFraming(initial);
    }
    preview.world = world;
    CHECK(!preview.setMode(Preview::Playing));
    auto key = [&](Qt::Key k)
    { QTest::keyClick(&preview, k); };
    auto stage = [&]
    { return preview.liveState()->counters.value("$beacon"); };
    CHECK(stage() == 1);
    key(Qt::Key_E);
    CHECK(preview.currentRoom.endsWith("Lookout.picoscene"));
    QTest::keyPress(&preview, Qt::Key_Up);
    CHECK(QTest::qWaitFor([&]
                          { return preview.view().eye.x() > 3.25; }, 5000));
    QTest::keyRelease(&preview, Qt::Key_Up);
    CHECK(stage() == 2 && preview.liveState()->hidden.contains(lookout.objects[1].id));
    key(Qt::Key_Down);
    key(Qt::Key_Return);
    CHECK(preview.inspectPlay().contains("Game saved"));
    preview.setMode(Preview::Editing);
    harbor.objects[0].event.prompt = "Depart";
    preview.world = world;
    preview.world.rooms[world.entry] = harbor;
    CHECK(!preview.setMode(Preview::Playing));
    key(Qt::Key_Down);
    key(Qt::Key_Down);
    key(Qt::Key_Return);
    CHECK(stage() == 2 && preview.liveState()->hidden.contains(lookout.objects[1].id));
    key(Qt::Key_E);
    CHECK(stage() == 3);
    CHECK(QTest::qWaitFor([&]
                          { return preview.liveState()->room.cameraKeys.isEmpty(); }, 3500));
    key(Qt::Key_E);
    CHECK(stage() == 4 && preview.currentRoom == world.entry);
    key(Qt::Key_E);
    CHECK(preview.inspectPlay().contains("You restored the light"));
    preview.setMode(Preview::Editing);
}
