#include "flow_checks.hpp"
#include "flow_story.hpp"
#include "project_assets.hpp"
#include "game_flow.hpp"
#include "flow_progress.hpp"
#include "adventure_items.hpp"
#include "king.hpp"
#include "node_catalog.hpp"
#include "tile_storage.hpp"
#include "gameplay.hpp"
#include "asset_document.hpp"
#include <algorithm>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QPainter>
#include <QRegularExpression>

namespace flow
{
    const QMap<QString,QString> &storageNodes()
    {
        static const QMap<QString,QString> kinds{{"save","Save game"},{"load","Load game"},
            {"deleteSave","Delete save"},{"setSetting","Set game setting"},
            {"deleteSetting","Reset game setting"},{"settingIs","Check game setting"}};
        return kinds;
    }

    QString name(const QString &kind)
    {
        if(storageNodes().contains(kind))return storageNodes()[kind];
        static const QMap<QString, QString> names{{"start", "Game Start"}, {"splash", "Splash Screen"}, {"branch", "Branch"}, {"menu", "Main Menu"}, {"level", "Level"}, {"over", "Game Over"}, {"credits", "Credits"}, {"music", "Music"}, {"sound", "Sound FX"}, {"stopMusic", "Stop Music"}, {"fade", "Transition"}, {"exit", "Exit"}};
        return names.value(kind);
    }

    QStringList outputs(const QJsonObject &node)
    {
        const auto kind = node["kind"].toString();
        if (kind == "branch" || kind=="settingIs")
            return {"True", "False"};
        if(kind=="load")return {"No compatible save"};
        if (kind == "exit")
            return {};
        if (kind == "level")
            return {"Completed", "Failed"};
        if (kind == "menu" || kind == "over")
            return node["choices"].toVariant().toStringList();
        return {"Next"};
    }

    QString destination(const QJsonObject &node, int port)
    {
        return node["to"].toArray().at(port).toString();
    }

    QString levelId(const QJsonObject &graph, const QString &path)
    {
        for (auto it = graph.begin(); it != graph.end(); ++it)
            if (it.value().toObject()["scene"] == path && it.value().toObject()["kind"] == "level")
                return it.key();
        return {};
    }

    QJsonObject savedGraph(const QJsonObject &header)
    {
        auto graph = header["flow"].toObject();
        // Early clients wrote the timed-screen skip flag on menus. It never
        // controlled the exported menu. Normalize in memory until the next save.
        for (auto it = graph.begin(); it != graph.end(); ++it)
        {
            auto n = it.value().toObject();
            if ((n["kind"] == "menu" || n["kind"] == "over") && n["skip"].isBool())
            {
                n.remove("skip");
                it.value() = n;
            }
        }
        return graph;
    }

    QJsonObject defaults(const PlayWorld &world)
    {
        QJsonObject result;
        result["start"] = QJsonObject{{"kind", "start"}, {"x", 0}, {"y", 0}, {"to", QJsonArray{"n1"}}};
        auto paths = world.rooms.keys();
        paths.removeAll(world.entry);
        paths.prepend(world.entry);
        int i = 0;
        for (const auto &path : paths)
        {
            result["n" + QString::number(i + 1)] = QJsonObject{{"kind", "level"}, {"scene", path}, {"x", 230 * (1 + i % 3)}, {"y", 175 * (i / 3)}, {"to", QJsonArray{"", ""}}};
            ++i;
        }
        return result;
    }

    const QMap<QString, QString> &branchTests()
    {
        static const QMap<QString, QString> labels{{"equals", "Variable equals"}, {"atleast", "Variable at least"}, {"below", "Variable below"}, {"has", "Has item"}, {"lacks", "Missing item"}, {"count", "Item count at least"}, {"flag", "Flag set"}, {"stage", "Quest stage is"}};
        return labels;
    }

    bool branchResult(const QJsonObject &node, const QJsonObject &state)
    {
        const auto test = node["test"].toString(), value = node["value"].toString();
        const auto key = value.section('=', 0, 0);
        const int limit = value.section('=', 1).toInt();
        const auto bag = state["bag"].toObject();
        if (test == "has")
            return bag.contains(value);
        if (test == "lacks")
            return !bag.contains(value);
        if (test == "count")
            return bag[key].toInt() >= limit;
        if (test == "flag")
            return state["flags"].toArray().contains(value);
        if (test == "stage")
            return state["counters"].toObject()["$" + key].toInt() == limit;
        const int number = state["counters"].toObject()[key].toInt();
        return test == "equals" ? number == limit : test == "below" ? number < limit
                                                                    : number >= limit;
    }

    QString branchIssue(const QJsonObject &node)
    {
        const auto test = node["test"].toString(), value = node["value"].toString();
        if (!branchTests().contains(test) || value.startsWith("self.") ||
            !validateRules(QJsonArray{QJsonValue(QJsonArray{"start", test, value, "chime", ""})}, GameKind::Room).isEmpty())
            return "Branch needs a valid test and value such as equals and score=1 or has and Key.";
        return {};
    }

    QStringList automaticLoop(const QJsonObject &graph)
    {
        QStringList trail;
        QSet<QString> finished;
        std::function<bool(QString)> cycle = [&](QString id)
        {
            if (finished.contains(id) || !graph.contains(id))
                return false;
            if (trail.contains(id))
            {
                trail = trail.mid(trail.indexOf(id));
                return true;
            }
            const auto step = graph[id].toObject();
            const auto type = step["kind"].toString();
            if (type == "menu" || type == "over" || type == "level" || type == "exit")
                return false;
            trail.append(id);
            for (auto next : step["to"].toArray())
                if (cycle(next.toString()))
                    return true;
            trail.removeLast();
            finished.insert(id);
            return false;
        };
        if (graph.size() <= 128)
            for (auto id : graph.keys())
                if (cycle(id))
                    return trail;
        return {};
    }

    static QString fieldIssue(const QString &id, const QJsonObject &n)
    {
        static const QRegularExpression idPattern("^(start|n[0-9]{1,6})$");
        auto kind = n["kind"].toString();
        const auto label = name(kind);
        if (!idPattern.match(id).hasMatch() || label.isEmpty() || (kind == "start") != (id == "start"))
            return "Unknown Game Flow node or invalid ID.";
        if(auto issue=storyIssue(n);!issue.isEmpty())return issue;
        const bool menu = kind == "menu" || kind == "over";
        const bool timed = kind == "splash" || kind == "fade" || kind == "credits";
        if (!n["to"].isArray())
            return label + " needs an array of output IDs.";
        for (auto target : n["to"].toArray())
            if (!target.isString())
                return label + " needs text output IDs.";
        if (menu)
        {
            if (!n["choices"].isArray())
                return label + " needs button labels.";
            for (auto choice : n["choices"].toArray())
                if (!choice.isString())
                    return label + " needs text button labels.";
        }
        if ((n.contains("x") && !n["x"].isDouble()) || (n.contains("y") && !n["y"].isDouble()) ||
            qAbs(n["x"].toDouble()) > 1000000 || qAbs(n["y"].toDouble()) > 1000000)
            return label + " has invalid coordinates.";
        if (n.contains("checkpoint") && (kind != "level" || !n["checkpoint"].isBool()))
            return "Only a Level accepts a checkpoint switch.";
        if (n.contains("resume") && (kind != "menu" || n["resume"].toInt() < 1 ||
                                     n["resume"].toInt() > n["choices"].toArray().size()))
            return "Choose an existing Main Menu button for Continue.";
        if (n.contains("carry"))
        {
            static const QRegularExpression allowed(R"(\A(?:(flag|counter|quest):[A-Za-z_][A-Za-z0-9_]{0,19}|item:[^,\s:][^,\r\n:]{0,27})\z)");
            if (kind != "level" || !n["carry"].isString())
                return "Only a Level accepts a carry list.";
            QSet<QString> entries;
            for (auto entry : n["carry"].toString().split(',', Qt::SkipEmptyParts))
            {
                entry = entry.trimmed();
                if (entries.size() >= 32 || entries.contains(entry) || !allowed.match(entry).hasMatch())
                    return "Use up to 32 unique entries such as item:Key, flag:ready, counter:gold, quest:courier.";
                entries.insert(entry);
            }
        }
        if ((!menu && n.contains("choices")) || (!timed && (n.contains("ms") || n.contains("skip"))) ||
            (n.contains("skip") && !n["skip"].isBool()) || (n.contains("title") && !n["title"].isString()) ||
            (kind != "level" && n.contains("scene")) || n.contains("condition") ||
            (kind != "branch" && (n.contains("test") || (n.contains("value") && !storageNodes().contains(kind)))))
            return label + " has invalid fields. Use Branch for conditions and timed screens for duration or skip.";
        if(storageNodes().contains(kind)) {
            const auto issue=optionIssue(kind,n["value"].toString());
            if(!issue.isEmpty())return label+" · "+issue;
        }
        if (kind == "branch")
        {
            const auto issue = branchIssue(n);
            if (!issue.isEmpty())
                return issue;
        }
        if (n.contains("music") || n.contains("sound") || (n.contains("clip") && kind != "music" && kind != "sound"))
            return "Use a separate Music or Sound FX node with a clip.";
        if (kind == "music" || kind == "sound")
        {
            const auto clip = n["clip"].toString();
            const auto issue = validateRules(QJsonArray{QJsonValue(QJsonArray{"start", "always", "", kind, clip})}, GameKind::Room);
            if (!issue.isEmpty() || clip.startsWith("arg."))
                return label + " needs a valid clip. " + issue;
        }
        return {};
    }

    QList<Problem> problems(const QJsonObject &graph)
    {
        QList<Problem> issues;
        if (graph.size() > 128 || graph["start"].toObject()["kind"] != "start")
            issues.append(Problem{"start", "Use one Game Start and up to 128 nodes."});
        if (graph.size() > 128)
            return issues;
        QSet<QString> scenes;
        for (auto it = graph.begin(); it != graph.end(); ++it)
        {
            const auto n = it.value().toObject();
            const auto kind = n["kind"].toString();
            const auto label = name(kind);
            auto report = [&](QString message, int port = -1)
            {
                issues.append(Problem{it.key(), message, port});
            };
            const auto error = fieldIssue(it.key(), n);
            if (!error.isEmpty())
                report(error);
            if (kind == "level")
            {
                const auto path = n["scene"].toString();
                if (path.isEmpty())
                    report("Choose a scene for each Level.");
                else if (scenes.contains(path))
                    report("Use one Level per scene. Reconnect to the existing node for " + path);
                scenes.insert(path);
            }
            if(kind=="save" && !graph[destination(n,0)].toObject()["checkpoint"].toBool())
                report("Save game must connect directly to a Level with Save checkpoint on entry enabled.");
            const auto ports = outputs(n);
            if ((kind == "menu" || kind == "over") && (ports.isEmpty() || ports.size() > 6))
                report(label + " needs 1–6 buttons.");
            if (n["to"].toArray().size() != ports.size())
                report(label + " has invalid outputs.");
            for (int i = 0; i < ports.size(); ++i)
            {
                if (ports[i].trimmed().isEmpty() || ports[i].size() > 26 || ports[i].contains('\n'))
                    report(label + " needs a short name for each button.", i);
                const auto next = destination(n, i);
                if (kind == "level" && next.isEmpty())
                    continue;
                if (!graph.contains(next) || next == "start")
                    report(QString("%1 · %2 — connect %3.").arg(label, n["title"].toString(), ports[i]), i);
            }
            const auto lines = n["title"].toString().split('\n');
            if (lines.size() > (kind == "credits" ? 32 : 1))
                report(label + " has too many lines.");
            for (auto &line : lines)
                if (line.size() > 32)
                    { report(label + " allows 32 characters per line."); break; }
            if ((kind == "splash" || kind == "fade" || kind == "credits") &&
                (n["ms"].toInt() < 100 || n["ms"].toInt() > 60000))
                report(label + " needs a duration of 100–60000 ms.");
            if (n.contains("art") && picture(n).isNull())
                report(label + " has an invalid image.");
        }
        const auto cycle = automaticLoop(graph);
        if (!cycle.isEmpty())
            issues.append(Problem{cycle.first(), "Automatic loop through " + cycle.join(" → ") +
                                  ". Connect to a menu, level or exit.", -1, cycle});
        if (scenes.isEmpty())
            issues.append(Problem{"start", "Add a Level to the game."});
        return issues;
    }

    QString validate(const QJsonObject &graph)
    {
        const auto issues = problems(graph);
        return issues.isEmpty() ? QString() : issues.first().message;
    }

    // Validate the open ports of a reusable group against a temporary level.
    static QString validateGroup(QJsonObject nodes, const QString &entry)
    {
        if (!nodes.contains(entry) || nodes.size() > 126)
            return "Choose a group of up to 126 screens.";
        int i = 0;
        while (nodes.contains("n" + QString::number(i)))
            ++i;
        const auto level = "n" + QString::number(i);
        for (auto it = nodes.begin(); it != nodes.end(); ++it)
        {
            auto n = it.value().toObject();
            if (n["kind"] == "level" || n["kind"] == "start" || !n["to"].isArray())
                return "Invalid screen group.";
            auto links = n["to"].toArray();
            for (int p = 0; p < links.size(); ++p)
            {
                if (links[p] == "")
                    links[p] = level;
                else if (!links[p].isString() || !nodes.contains(links[p].toString()))
                    return "Invalid group connection.";
            }
            n["to"] = links;
            it.value() = n;
        }
        nodes["start"] = QJsonObject{{"kind", "start"}, {"to", QJsonArray{entry}}};
        nodes[level] = QJsonObject{{"kind", "level"}, {"scene", "target"}, {"to", QJsonArray{"", ""}}};
        return validate(nodes);
    }

    void paintStroke(QImage &image, QPoint start, QPoint end, QColor ink, int width)
    {
        QPainter painter(&image);
        painter.setPen(QPen(ink, width, Qt::SolidLine, Qt::RoundCap));
        if (start == end)
            painter.drawPoint(start);
        else
            painter.drawLine(start, end);
    }

    // A group ends at level boundaries. Its external ports stay open on insertion.
    QString edit(QJsonObject &graph, const QJsonObject &request, QJsonObject &result)
    {
        const auto op = request["operation"].toString(), id = request["id"].toString();
        auto node = graph.value(id).toObject();
        if (op == "paint")
        {
            const auto kind = node["kind"].toString();
            if (kind != "menu" && kind != "splash" && kind != "over")
                return "Select a menu, splash or game over screen.";
            if (request.contains("strokes") && !request["strokes"].isArray())
                return "Expected an array of strokes.";
            const auto strokes = request["strokes"].toArray();
            if (strokes.size() > 2048 || (strokes.isEmpty() && !request.contains("art")))
                return "Provide artwork or 1 to 2048 strokes.";
            auto image = picture(request.contains("art") ? request : node);
            if (image.isNull())
            {
                if (request.contains("art"))
                    return "Invalid artwork.";
                image = QImage(320, 320, QImage::Format_RGB32);
                image.fill(Qt::black);
            }
            for (const auto &item : strokes)
            {
                const auto v = item.toObject();
                QPoint a(v.value("x").toInt(-1), v.value("y").toInt(-1));
                QPoint b(v.value("toX").toInt(-1), v.value("toY").toInt(-1));
                if (!v.contains("toX") && !v.contains("toY"))
                    b = a;
                const int width = v.contains("width") ? v["width"].toInt() : 6;
                QColor color(v["color"].toString());
                if (!image.valid(a) || !image.valid(b) || width < 1 || width > 80 || !color.isValid())
                    return "Each stroke needs a color, coordinates within 0 to 319 and width 1 to 80.";
                paintStroke(image, a, b, color, width);
            }
            node["art"] = encodePicture(image);
            graph[id] = node;
            return {};
        }
        if (op == "insertGroup")
        {
            const auto group = request["group"].toObject(), nodes = group["nodes"].toObject();
            const auto entry = group["entry"].toString();
            const auto issue = validateGroup(nodes, entry);
            if (!issue.isEmpty())
                return issue;
            if (graph.size() + nodes.size() > 128)
                return "Choose a screen group that fits this graph.";
            QJsonObject mapping;
            int i = 0;
            for (auto key : nodes.keys())
            {
                do
                {
                    ++i;
                } while (graph.contains("n" + QString::number(i)));
                mapping[key] = "n" + QString::number(i);
            }
            auto draft = graph;
            const auto origin = nodes[entry].toObject();
            for (auto key : nodes.keys())
            {
                auto n = nodes[key].toObject();
                auto links = n["to"].toArray();
                for (int j = 0; j < links.size(); ++j)
                    links[j] = mapping.value(links.at(j).toString()).toString();
                n["to"] = links;
                for (auto axis : {"x", "y"})
                    n[axis] = request[axis].toDouble() + n[axis].toDouble() - origin[axis].toDouble();
                draft[mapping[key].toString()] = n;
            }
            graph = draft;
            result["id"] = mapping[entry];
            result["mapping"] = mapping;
        }
        else if (op == "group")
        {
            QJsonObject nodes;
            QStringList todo{id};
            while (!todo.isEmpty())
            {
                const auto key = todo.takeFirst();
                if (nodes.contains(key))
                    continue;
                auto n = graph.value(key).toObject();
                if (n.isEmpty() || !n["to"].isArray() || n["kind"] == "level" || n["kind"] == "start")
                    return "Choose a screen. Groups end before Levels.";
                auto links = n["to"].toArray();
                for (int j = 0; j < links.size(); ++j)
                {
                    const auto next = links.at(j).toString();
                    if (!links.at(j).isString())
                        return "Invalid output ID.";
                    if (next.isEmpty() || graph.value(next).toObject()["kind"] == "level")
                        links[j] = "";
                    else
                        todo << next;
                }
                n["to"] = links;
                nodes[key] = n;
            }
            const auto issue = validateGroup(nodes, id);
            if (!issue.isEmpty())
                return issue;
            result["group"] = QJsonObject{{"entry", id}, {"nodes", nodes}};
        }
        else if (op == "put")
        {
            auto updated = request["node"].toObject();
            const auto kind = updated["kind"].toString();
            if ((id != "start" && !QRegularExpression("^n[0-9]{1,6}$").match(id).hasMatch()) ||
                name(kind).isEmpty() || (id == "start") != (kind == "start") ||
                (!graph.contains(id) && graph.size() >= 128))
                return "Choose a valid node and ID.";
            if (!graph.contains(id) && (kind == "music" || kind == "sound") && !updated.contains("clip"))
                updated["clip"] = studio_nodes::defaultValue(kind);
            graph[id] = updated;
        }
        else if (node.isEmpty())
            return "Select an existing Game Flow node.";
        else if (op == "connect")
        {
            const int port = request["port"].toInt(-1);
            auto links = node["to"].toArray();
            const auto target = request["target"].toString();
            if (!request["target"].isString() || target == "start" || (!target.isEmpty() && !graph.contains(target)) ||
                port < 0 || port >= links.size())
                return "Choose an output and a valid destination.";
            links[port] = target;
            node["to"] = links;
            graph[id] = node;
        }
        else if (op == "removeButton")
        {
            auto choices = node["choices"].toArray(), links = node["to"].toArray();
            const int port = request["port"].toInt(-1);
            if (choices.size() < 2 || choices.size() != links.size() || port < 0 || port >= choices.size())
                return "Choose an existing button and keep at least one.";
            const int resume = node["resume"].toInt();
            if (resume == port + 1)
                node.remove("resume");
            else if (resume > port + 1)
                node["resume"] = resume - 1;
            choices.removeAt(port);
            links.removeAt(port);
            node["choices"] = choices;
            node["to"] = links;
            graph[id] = node;
        }
        else if (op == "remove" && id != "start")
        {
            QString replace;
            if (request["reconnect"].toBool())
            {
                auto links = node["to"].toArray();
                replace = links.at(0).toString();
                if (links.size() != 1 || replace == id || replace == "start" || !graph.contains(replace))
                    return "Reconnect requires one valid outgoing destination.";
            }
            graph.remove(id);
            for (auto it = graph.begin(); it != graph.end(); ++it)
            {
                auto n = it.value().toObject();
                auto links = n["to"].toArray();
                for (int i = 0; i < links.size(); ++i)
                    if (links[i] == id)
                        links[i] = replace;
                n["to"] = links;
                it.value() = n;
            }
        }
        else
            return "Choose put, connect, remove, removeButton, group or insertGroup. Game Start is required.";
        return {};
    }

    // Walk both kinds of links. Doors retain the scene's existing requirements and inventory.
    QString load(const QString &manifest, const QString &editedPath, const Scene &edited,
                 Library &library, PlayWorld &world, const QJsonObject *draft)
    {
        QString opening;
        auto error = projectOpeningScene(manifest, opening);
        if (!error.isEmpty())
            return error;
        QFile file(manifest);
        if (!file.open(QIODevice::ReadOnly))
            return file.errorString();
        const auto header = QJsonDocument::fromJson(file.readAll()).object();
        const bool configured = draft || header.contains("flow");
        auto graph = draft ? *draft : savedGraph(header);
        if (!draft && !graph.isEmpty() && header.contains("assetProject"))
        {
            error = project_assets::Store(QFileInfo(manifest).absoluteDir()).decodeFlow(graph);
            if (!error.isEmpty())
                return error;
        }
        auto loadRoom = [&](const QString &path, PlayWorld &rooms) -> QString
        {
            Scene first;
            if (QFileInfo(path) == QFileInfo(editedPath))
                first = edited;
            else
            {
                auto issue = readSceneFile(path, library, first);
                if (!issue.isEmpty())
                    return QFileInfo(path).fileName() + ": " + issue;
            }
            if (first.tiles)
                first.tiles->saveFile = path;
            return loadPlayWorld(manifest, path, first, editedPath, edited, library, rooms);
        };
        if (!configured)
        {
            auto issue = loadRoom(opening, world);
            if (issue.isEmpty() && !world.rooms.value(world.entry).adventure.isEmpty())
            {
                world.adventureManifest = manifest;
                world.liveAdventure = edited.adventure;
            }
            return issue;
        }
        error = validate(graph);
        if (!error.isEmpty())
            return "Game Flow: " + error;
        world = {};
        QStringList storyItems;
        QStringList todo{"start"};
        const auto dir = QFileInfo(manifest).absoluteDir();
        while (!todo.isEmpty())
        {
            auto id = todo.takeFirst();
            if (id.isEmpty() || world.flow.contains(id))
                continue;
            auto node = graph[id].toObject();
            world.flow[id] = node;
            for (auto to : node["to"].toArray())
                todo.append(to.toString());
            if (node["kind"] != "level")
                continue;
            const auto path = node["scene"].toString();
            if (world.rooms.contains(path))
                continue;
            const auto full = dir.filePath(path);
            if (relativeProjectScene(manifest, full) != path)
                return "Game Flow: missing or invalid scene " + path;
            PlayWorld rooms;
            error = loadRoom(full, rooms);
            if (!error.isEmpty())
                return error;
            if (world.entry.isEmpty())
            {
                world.entry = path;
                world.hud = rooms.hud;
                world.target = rooms.target;
            }
            auto first = rooms.rooms.value(path);
            if (!first.adventure.isEmpty())
            {
                if (world.adventureManifest.isEmpty())
                {
                    world.adventureManifest = manifest;
                    world.liveAdventure = edited.adventure;
                    auto checked = king::projectCommand(manifest, edited.adventure, {{"operation", "check"}}, {});
                    if (checked.contains("error"))
                        return checked["error"].toString();
                    if (header["game"].toObject()["king"].toBool())
                    {
                        for (auto word : king::flagNames())
                            if (king::itemToken(word))
                                storyItems.append(word);
                    }
                    else
                    {
                        auto rooms = king::roomList(manifest, error);
                        if (!error.isEmpty())
                            return error;
                        storyItems = king::projectItems(edited.adventure, rooms);
                    }
                }
                for (auto raw : node["carry"].toString().split(',', Qt::SkipEmptyParts))
                {
                    const auto token = raw.trimmed(), key = token.section(':', 1);
                    if (token.startsWith("item:"))
                    {
                        if (!storyItems.contains(key))
                            return path + ": add an adventure inventory sprite for " + key + " before importing it.";
                    }
                    else if (!token.startsWith("flag:") || key == "end" || king::itemToken(key) ||
                             (!key.startsWith("flag_") && !king::flagNames().contains(key)))
                    {
                        return path + ": adventures accept inventory items and story flags such as flag:flag_open.";
                    }
                }
            }
            world.sets.insert(rooms.sets);
            for (auto r = rooms.rooms.cbegin(); r != rooms.rooms.cend(); ++r)
            {
                if (r->tiles && !r->tiles->playError().isEmpty())
                    return r.key() + ": " + r->tiles->playError();
                world.rooms.insert(r.key(), r.value());
                todo.append(levelId(graph, r.key()));
            }
        }
        if (world.entry.isEmpty())
            return "Game Flow: connect Game Start to a playable Level.";
        // Keep progress isolated between copies, even with identical rules. Only
        // the loaded runtime graph gets this scope, never the editable document.
        if (std::any_of(world.flow.constBegin(), world.flow.constEnd(), [](QJsonValue v)
                        { return v.toObject()["checkpoint"].toBool(); }))
        {
            auto start = world.flow["start"].toObject();
            start["scope"] = header["assetProject"].toString(QFileInfo(manifest).completeBaseName());
            world.flow["start"] = start;
        }
        if (world.flow.size() != graph.size())
        {
            for (auto it = graph.begin(); it != graph.end(); ++it)
                if (!world.flow.contains(it.key()))
                {
                    auto node = it.value().toObject();
                    return "Game Flow: unreachable " + name(node["kind"].toString()) + " " + node["scene"].toString() + node["title"].toString();
                }
        }
        return {};
    }

    // Preserve the original RGB332 artwork when the project changes boards.
    QString encodePicture(const QImage &source)
    {
        if (source.isNull())
            return {};
        const auto image = source.scaled(320, 320, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        QImage square(320, 320, QImage::Format_RGB32);
        square.fill(Qt::black);
        QPainter painter(&square);
        painter.drawImage((320 - image.width()) / 2, (320 - image.height()) / 2, image);
        painter.end();
        QByteArray pixels;
        pixels.reserve(320 * 320);
        for (int y = 0; y < 320; ++y)
            for (int x = 0; x < 320; ++x)
                pixels.append(char(author::pack332(square.pixel(x, y))));
        return QString::fromLatin1(pixels.toBase64());
    }

    QImage picture(const QJsonObject &node)
    {
        const auto pixels = QByteArray::fromBase64(node["art"].toString().toLatin1(), QByteArray::AbortOnBase64DecodingErrors);
        if (pixels.size() != 320 * 320)
            return {};
        QImage image(320, 320, QImage::Format_RGB32);
        for (int y = 0; y < 320; ++y)
            for (int x = 0; x < 320; ++x)
                image.setPixel(x, y, author::unpack332(quint8(pixels[y * 320 + x])));
        return image;
    }

    void appendPlayer(QByteArray &app, QByteArray &records, const PlayWorld &world, QString &error)
    {
        if (world.flow.isEmpty())
            return;
        QFile runtime(":/scene/flow_app.py");
        if (!runtime.open(QIODevice::ReadOnly))
        {
            error = runtime.errorString();
            return;
        }
        const bool tiles = world.rooms.value(world.entry).tiles.has_value();
        const bool hasTiles = std::any_of(world.rooms.cbegin(), world.rooms.cend(), [](const Scene &s)
                                          { return s.tiles.has_value(); });
        if (hasTiles && !tiles)
        {
            // Both players share the rule interpreter. Capture its engine callbacks
            // before loading the tile definitions into the same bytecode module.
            QFile tile(":/scene/tile_app.py");
            if (!tile.open(QIODevice::ReadOnly))
            {
                error = tile.errorString();
                return;
            }
            app += R"(
def _engine_api():
    return (start, run, stop, _restart, _draw, _trigger, _game_id, _capture,
            _restore, _resume, globals().get('_start_cut'), globals().get('_step_cut'), _rt)

_room_api = _engine_api()
)";
            app += tile.readAll().replace("Center to restart", "Center to continue");
            app += "\n_engines = (_room_api, _engine_api())\n";
        }
        app += "\n" + runtime.readAll() + "\n";
        QJsonObject offsets, levels;
        auto store = [&](const QJsonObject &data)
        {
            const auto offset = records.size();
            records += "#@flow " + QJsonDocument(data).toJson(QJsonDocument::Compact).toBase64() + "\n";
            return offset;
        };
        const auto clips = hasTiles ? room_audio::writeClips(records, world) : QMap<QString, int>{};
        // A long backwards seek on a FAT SD card can stall a scrolling
        // frame. Keep extended tile banks before the large splash images.
        auto order = world.flow.keys();
        if (hasTiles)
            std::stable_partition(order.begin(), order.end(), [&](const QString &id) {
                const auto node = world.flow.value(id).toObject();
                if (node["kind"] != "level") return false;
                const auto scene = world.rooms.constFind(node["scene"].toString());
                return scene != world.rooms.cend() && scene->tiles && scene->tiles->tileCount() > TileGame::legacyTiles;
            });
        for (const auto &id : order)
        {
            auto node = world.flow.value(id).toObject();
            node.remove("x");
            node.remove("y");
            // Dispatch and file offsets come from the validated scene, never from
            // arbitrary fields of a hand-edited flow node.
            node.remove("map");
            node.remove("adventure");
            node.remove("image");
            node.remove("second");
            if (node.contains("art"))
            {
                const auto &board = world.target.display;
                const int side = world.target.automatic || node.contains("story") ? 320 : qMin(board.width, board.height);
                auto image = picture(node).scaled(side, side, Qt::IgnoreAspectRatio, Qt::FastTransformation);
                if (image.isNull())
                {
                    error = "Invalid Game Flow artwork.";
                    return;
                }
                node.remove("art");
                node["side"] = side;
                node["image"] = records.size();
                // The player streams up to four rows, including a partial final strip.
                for (int y = 0; y < side; y += 4)
                {
                    if(node.contains("story") && y==160)node["second"]=records.size();
                    QByteArray strip;
                    strip.reserve(side * 4);
                    for (int row = y; row < qMin(y + 4, side); ++row)
                        for (int x = 0; x < side; ++x)
                        {
                            const auto pixel = image.pixel(x, row);
                            strip.append(char(!world.target.automatic && board.monochrome() ? (qGray(pixel) >= 128 ? 255 : 0) : author::pack332(pixel)));
                        }
                    records += "#@img " + strip.toBase64() + "\n";
                }
            }
            if (node["kind"] == "level")
            {
                auto path = node["scene"].toString();
                levels[path] = id;
                if (!world.rooms.value(path).adventure.isEmpty())
                    node["adventure"] = world.rooms.value(path).adventure["id"];
                else if (world.rooms.value(path).tiles)
                {
                    auto map = writeTileData(records, *world.rooms.value(path).tiles, clips);
                    map["levelId"] = path;
                    node["map"] = store(map);
                }
            }
            offsets[id] = store(node);
        }
        app += "FLOW_ID = '" + progressId(world) + "'\n";
        app += "FLOW, LEVELS, TILES = json.loads(a2b_base64(b'" +
               QJsonDocument(QJsonArray{offsets, levels, tiles}).toJson(QJsonDocument::Compact).toBase64() + "'))\n";
    }
}
