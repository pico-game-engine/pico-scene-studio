#include "flight_editor.hpp"
#include "tile_projectile.hpp"
#include "cutscene_timeline.hpp"
#include "sprite_studio.hpp"
#include "saved_items.hpp"
#pragma once
#include "mcp.hpp"
#include "prop_trigger_editor.hpp"
#include "editor_mcp_project.hpp"
#include "editor_mcp_design.hpp"
#include "editor_mcp_terrain.hpp"
#include "editor_mcp_assets.hpp"
#include "node_navigation.hpp"
#include "editor_mcp_workspace.hpp"
#include "editor_mcp_layers.hpp"
#include "editor_mcp_city.hpp"
#include <QCryptographicHash>
#include "subgraphs.hpp"
#include "node_choices.hpp"
#include "node_wires.hpp"
#include "node_code_panel.hpp"
#include "midi.hpp"
#include <QBuffer>
#include <QPlainTextEdit>

namespace studio_mcp
{
    using Object = QJsonObject;
    using Array = QJsonArray;

    inline Array diagnostics(const QList<studio_checks::Issue> &issues)
    {
        Array result;
        for (const auto &i : issues)
            result.append(Object{{"location", i.location}, {"message", i.message}, {"warning", i.warning}, {"index", i.index}, {"id", i.id}, {"path", i.path}});
        return result;
    }

    inline const QStringList types{"trigger", "condition", "action", "else"};
    inline Object nodeInfo(const logic::Node &n, int index)
    {
        return {{"index", index}, {"nodeId", n.id.toString(QUuid::WithoutBraces)}, {"type", types[n.type]}, {"op", n.op}, {"caption", logic::caption(n.op)}, {"input", n.input}, {"value", n.value}, {"join", n.join}, {"group", n.group}, {"name", n.name}, {"x", n.pos.x()}, {"y", n.pos.y()}, {"family", logic::audioFamily(n.op)}, {"valueType", logic::valueType(n.op)}, {"sharedValue", n.sharedValue.isNull() ? QString() : n.sharedValue.toString(QUuid::WithoutBraces)}};
    }

    inline Array graphNodes(const logic::Graph &graph)
    {
        Array result;
        int row = 0;
        for (int i = 0; i < graph.size(); ++i)
        {
            const auto &n = graph[i];
            auto info = nodeInfo(n, i);
            Array objects;
            for (const auto &id : studio_nodes::inspectTargets(graph, i))
                objects.append(id.toString(QUuid::WithoutBraces));
            if (!objects.isEmpty())
                info["objectIds"] = objects;
            info["note"] = n.note;
            info["code"] = n.code;
            info["levelCode"] = graph.definitions.value(n.definitionKey());
            info["builtInCode"] = logic::node_code::original(n);
            if (n.op == "watch")
                info["trigger"] = prop_trigger::Spec::read(n.value).json();
            if (n.op == "projectile") info["projectile"]=tile_projectile::fields(n.value);
            if (n.op == "flight") info["flight"]=flight_editor::fields(n.value);
            if (n.op == "after") info["delayMs"]=n.value.section('=',1).toInt();
            if (n.op == "cutscene")
                info["sequence"] = cutscene::read(n.value);
            if (n.type == logic::Action)
                info["rule"] = ++row;
            info["editor"] = logic::designerLabel(n);
            info["owner"] = logic::subgraphs::owner(graph, i);
            if (n.input >= 0 && n.input < graph.size())
                info["inputId"] = graph[n.input].id.toString(QUuid::WithoutBraces);
            if (n.op == "call" || n.op == "function")
            {
                const int def = n.op == "function" ? i : logic::subgraphs::entry(graph, logic::subgraphs::name(n));
                if (def >= 0)
                {
                    const auto spec = graph[def].value;
                    const auto params = spec.section('|', 1, 1).split(',', Qt::SkipEmptyParts);
                    const auto values = n.value.section('|', 1, 1).split(',');
                    Object signature, arguments;
                    for (int j = 0; j < params.size(); ++j)
                    {
                        auto key = params[j].section(':', 0, 0), kind = params[j].section(':', 1);
                        signature[key] = kind;
                        auto arg = values.value(j);
                        if (kind == "item" && arg.startsWith("item@"))
                            arguments[key] = Object{{"item", arg.mid(5)}};
                        else if (clip_arg::type(kind) && arg.contains('@'))
                            arguments[key] = Object{{"family", kind == "music" ? "Music" : "Sound FX"}, {"clip", clip_arg::unpack(arg)}};
                        else
                            arguments[key] = arg;
                    }
                    info["parameters"] = signature;
                    info["returnType"] = spec.section('|', 2);
                    if (n.op == "call")
                    {
                        info["arguments"] = arguments;
                        info["resultCounter"] = n.value.section('|', 2);
                    }
                }
            }
            Array inputs, outputs;
            for (int t = 0; t < types.size(); ++t)
            {
                if (logic::accepts(logic::Type(t), n.type))
                    inputs.append(types[t]);
                if (logic::accepts(n.type, logic::Type(t)))
                    outputs.append(types[t]);
            }
            info["executionFrom"] = inputs;
            info["executionTo"] = outputs;
            result.append(info);
        }
        return result;
    }

    inline QString readGraph(const Array &nodes, logic::Graph &graph, const Scene &scene, bool append = false)
    {
        if (nodes.size() > 4096 - (append ? graph.size() : 0))
            return "Too many nodes.";
        Array layout = append ? logic::encode(graph) : Array{};
        // A client using the original value field can round-trip graph.list
        // without knowing about the extra flight and timer fields.
        QHash<QUuid, QString> originals;
        if (!append) {
            for (const auto &node : logic::decode(scene.nodeLayout))
                if (node.op == "flight" || node.op == "projectile" || node.op == "after") originals.insert(node.id, node.value);
        }
        for (auto item : nodes)
        {
            auto n = item.toObject();
            int type = types.indexOf(n["type"].toString());
            if (type < 0 || !n["op"].isString())
                return "Invalid node type or operation.";
            for (auto key : {"x", "y"})
                if (n.contains(key) && !n.value(key).isDouble())
                    return QString("Expected a number for %1.").arg(key);
            for (auto key : {"input", "group"})
                if (n.contains(key) && (!n.value(key).isDouble() || n.value(key).toDouble() != n.value(key).toInt()))
                    return QString("Expected an integer for %1.").arg(key);
            for (auto key : {"value", "name", "join", "sharedValue", "note"})
                if (n.contains(key) && !n.value(key).isString())
                    return QString("Expected text for %1.").arg(key);
            if (n.contains("join") && !QStringList{"AND", "OR", "AND NOT", "OR NOT"}.contains(n.value("join").toString()))
                return "Invalid condition join.";
            if(n.contains("projectile")) {
                if(n["op"]!="projectile")return "Choose Fire projectile.";
                auto value=n["value"].toString();
                const auto old=originals.value(QUuid(n.value("nodeId").toString()));
                if(old.isEmpty() || old==value || n["projectile"]!=tile_projectile::fields(old)) {
                    if(auto issue=tile_projectile::patch(value,n["projectile"]);!issue.isEmpty())return issue;
                    n["value"]=value;
                }
            }
            if (n.contains("flight") || n.contains("delayMs"))
            {
                auto value = n["value"].toString();
                const auto old = originals.value(QUuid(n.value("nodeId").toString()));
                const bool rawEdit = !old.isEmpty() && n.contains("value") && value != old &&
                    (n["op"] == "flight" ? n["flight"] == flight_editor::fields(old)
                                         : n["delayMs"] == old.section('=', 1).toInt());
                if (auto issue = flight_editor::patch(n["op"].toString(), value, n); !issue.isEmpty())
                    return issue;
                if (!rawEdit) n["value"] = value;
            }
            if (n.contains("sequence"))
            {
                if (n["op"] != "cutscene" || !n["sequence"].isObject())
                    return "Use sequence on a Play cutscene node.";
                auto sequence = n["sequence"].toObject();
                auto issue = cutscene::prepare(scene, sequence);
                if (!issue.isEmpty())
                    return issue;
                n["value"] = cutscene::write(sequence);
            }
            Array row{type, n["op"], n.value("value").toString(), n.value("x").toDouble(type * 222),
                      n.value("y").toDouble((layout.size() / 3) * 132), n.value("input").toInt(-1),
                      n.value("group").toInt(), n.value("name").toString(), n.value("join").toString("AND")};
            row.append(n.value("sharedValue").toString());
            row.append(n.contains("nodeId") ? n.value("nodeId") : QJsonValue(QUuid::createUuid().toString(QUuid::WithoutBraces)));
            if (n.contains("code") || n.contains("levelCode"))
            {
                if ((n.contains("code") && !n["code"].isString()) || (n.contains("levelCode") && !n["levelCode"].isString()))
                    return "Node code must be text.";
                row.append(n.value("note").toString());
                row.append(Array{n.value("code").toString(), n.value("levelCode").toString()});
            }
            else if (n.contains("note"))
                row.append(n["note"]);
            layout.append(row);
        }
        graph = logic::decode(layout);
        if (graph.size() != layout.size())
            return "Invalid connection, node layout or duplicate node ID.";
        for (int i = 0; i < nodes.size(); ++i)
        {
            const auto id = nodes[i].toObject().value("inputId");
            if (id.isUndefined())
                continue;
            const int parent = graph.at(graph.size() - nodes.size() + i).input;
            if (parent < 0 || graph.at(parent).id != QUuid(id.toString()))
                return "Input ID does not match the connected node.";
        }
        return {};
    }

    // Explicit interactive mode has the same access as the person at the keyboard.
    // Widget handles never refer to a replacement widget after a dialog closes.
    inline Object controls(QWidget *editor, const QString &name, const Object &args)
    {
        static QMap<int, QPointer<QWidget>> handles;
        static int next = 0;
        QWidget *root = QApplication::activePopupWidget();
        if (!root)
            root = QApplication::activeModalWidget();
        if (!root)
            root = QApplication::activeWindow();
        if (!root)
            root = editor;
        if (name == "ui.list")
        {
            handles.clear();
            Array widgets;
            auto children = root->findChildren<QWidget *>();
            children.prepend(root);
            for (auto *w : children)
            {
                if (!w->isVisible() || w->window() != root)
                    continue;
                Object item{{"class", w->metaObject()->className()}, {"name", w->objectName()}, {"label", w->accessibleName()}, {"enabled", w->isEnabled()}};
                if (auto *b = qobject_cast<QAbstractButton *>(w))
                    item["text"] = b->text();
                else if (auto *field = qobject_cast<QLineEdit *>(w))
                {
                    if (field->echoMode() != QLineEdit::Normal)
                        continue;
                    item["text"] = field->text();
                }
                else if (auto *combo = qobject_cast<QComboBox *>(w))
                {
                    Array values;
                    for (int i = 0; i < combo->count(); ++i)
                        values.append(combo->itemText(i));
                    item["items"] = values;
                }
                else if (auto *list = qobject_cast<QAbstractItemView *>(w))
                {
                    if (!list->model())
                        continue;
                    Array rows;
                    for (int i = 0; i < list->model()->rowCount(); ++i)
                        rows.append(list->model()->index(i, 0).data().toString());
                    item["items"] = rows;
                }
                else if (w != root && !qobject_cast<QAbstractSpinBox *>(w) && w->objectName().isEmpty() && !w->acceptDrops() && w->focusPolicy() == Qt::NoFocus)
                    continue;
                const auto corner = w->mapTo(root, QPoint());
                item["x"] = corner.x();
                item["y"] = corner.y();
                item["width"] = w->width();
                item["height"] = w->height();
                handles[++next] = w;
                item["id"] = next;
                widgets.append(item);
            }
            return {{"window", root->windowTitle()}, {"controls", widgets}};
        }
        auto *w = handles.value(args["id"].toInt()).data();
        if (!w || w->window() != root || !w->isEnabled() || !w->isVisible())
            return error("Refresh ui.list.");
        if (name == "ui.key")
        {
            auto seq = QKeySequence::fromString(args["key"].toString(), QKeySequence::PortableText);
            if (seq.count() != 1 || seq[0].key() == Qt::Key_unknown)
                return error("Choose a single key combination.");
            for (auto type : {QEvent::KeyPress, QEvent::KeyRelease})
                QApplication::postEvent(w, new QKeyEvent(type, seq[0].key(), seq[0].keyboardModifiers()));
            return {{"queued", true}};
        }
        if (name == "ui.pointer")
        {
            QPoint a(args["x"].toInt(), args["y"].toInt());
            QPoint b(args["endX"].toInt(a.x()), args["endY"].toInt(a.y()));
            if (!w->rect().contains(a) || !w->rect().contains(b))
                return error("Use points inside the control.");
            auto button = args["right"].toBool() ? Qt::RightButton : Qt::LeftButton;
            auto mods = args["shift"].toBool() ? Qt::ShiftModifier : Qt::NoModifier;
            QWidget *target = w->childAt(a);
            if (!target)
                target = w;
            auto send = [&](QEvent::Type type, QPoint pt)
            {
                auto global = w->mapToGlobal(pt);
                QApplication::postEvent(target, new QMouseEvent(type, target->mapFromGlobal(global), global,
                                                                type == QEvent::MouseMove ? Qt::NoButton : button, type == QEvent::MouseButtonRelease ? Qt::NoButton : button, mods));
            };
            send(QEvent::MouseButtonPress, a);
            if (a != b)
                for (int i = 1; i <= 16; ++i)
                    send(QEvent::MouseMove, a + (b - a) * i / 16);
            send(QEvent::MouseButtonRelease, b);
            return {{"queued", true}};
        }
        int row = args["row"].toInt(-1);
        if (auto *b = qobject_cast<QAbstractButton *>(w))
            QTimer::singleShot(0, b, &QAbstractButton::click);
        else if (auto *s = qobject_cast<QSpinBox *>(w); s && args.contains("number"))
            s->setValue(args["number"].toInt());
        else if (auto *s = qobject_cast<QDoubleSpinBox *>(w); s && args.contains("number"))
            s->setValue(args["number"].toDouble());
        else if (auto *f = qobject_cast<QLineEdit *>(w); f && args.contains("text") && !f->isReadOnly())
        {
            f->selectAll();
            f->insert(args["text"].toString());
            f->editingFinished();
        }
        else if (auto *c = qobject_cast<QComboBox *>(w); c && row >= 0 && row < c->count())
        {
            c->setCurrentIndex(row);
            c->activated(row);
        }
        else if (auto *list = qobject_cast<QAbstractItemView *>(w); list && list->model() && row >= 0 && row < list->model()->rowCount())
        {
            auto index = list->model()->index(row, 0);
            list->setCurrentIndex(index);
            list->activated(index);
        }
        else
            return error("Supply an appropriate row, text or number.");
        return {{"accepted", true}};
    }
}

QJsonObject Editor::tool(const QString &name, const QJsonObject &args, const QString &root)
{
    using namespace studio_mcp;
    using Obj = QJsonObject;
    using Arr = QJsonArray;
    auto target = studio_mcp::path(root, args["path"].toString());
    auto *adventureDebug = kingWorkspace ? kingWorkspace->debugger : nullptr;
    bool testing = adventureDebug && adventureDebug->active() && !projectPlayer;
    auto status = [&]() -> Obj
    {
        return {{"workspace", root}, {"revision", revision}, {"scene", file}, {"project", project}, {"pending", nodeEditor->pending()}, {"designerPending", nodeEditor->designerPending()}, {"cutscenePending", nodeEditor->cuts->pending()}, {"modified", isWindowModified()}, {"recovered", recovered}, {"selection", selected}, {"canUndo", history.canUndo()}, {"canRedo", history.canRedo()}, {"playing", testing || stop->isEnabled() || bool(projectPlayer)}, {"playingProject", bool(projectPlayer)}};
    };
    auto debugStatus = [&]() -> Obj
    {
        return {{"breakpoint", debugger.breakpoint}, {"paused", debugger.paused}, {"row", breakRow}, {"description", breakDescription}, {"pending", debugDispatch}, {"lastError", debugError}};
    };
    if (name == "studio.status")
    {
        auto result = status();
        if (args["includeDrafts"].toBool())
            result["drafts"] = nodeEditor->draftData();
        return result;
    }
    // An open dialog or a paused rule must never prevent stopping a live device.
    if (name == "midi.live" && liveMidi && liveMidi->active() &&
        QStringList{"status", "stop", "panic", "cancel", "close"}.contains(args["operation"].toString()))
        return liveMidi->command(args, mcpDevice);
    // A suspended interpreter still owns references into the current level.
    if ((debugger.paused || debugDispatch) && name != "play.inspect" && name != "play.breakpoint" &&
        name != "studio.capture" && !(debugger.paused && name == "play.set_counter"))
        return error("Wait for the pending command or resume the breakpoint with play.breakpoint.");
    if (name.startsWith("ui."))
        return controls(this, name, args);
    if (name == "studio.capture")
    {
        if (!target.endsWith(".png", Qt::CaseInsensitive))
            return error("Choose a new PNG file.");
        QBuffer bytes;
        bytes.open(QIODevice::WriteOnly);
        auto *window = QApplication::activeModalWidget();
        const auto scope = args["target"].toString("editor");
        if (scope == "game")
        {
            if (!testing && !projectPlayer && !stop->isEnabled() && !debugger.paused)
                return error("Start Play first.");
            window = testing ? adventureDebug->screen() : projectPlayer ? flow::inputTarget(projectPlayer)
                                                      : tileWorkspace   ? tileWorkspace->inputTarget()
                                                                        : static_cast<QWidget *>(playView());
            if (!window)
                return error("No active game view.");
        }
        else if (scope != "editor")
            return error("Choose editor or game.");
        if (!(window ? window : this)->grab().save(&bytes, "PNG"))
            return error("Could not capture the view.");
        return writeNew(target, bytes.data());
    }
    const bool playerCommand = projectPlayer && (name == "play.inspect" || name == "play.stop" || name == "play.input");
    auto *modal = QApplication::activeModalWidget();
    if ((projectPlayer && !playerCommand) || (modal && modal != projectPlayer) || QApplication::activePopupWidget())
        return error("Finish the current dialog first.");
    if (name == "sprite.drafts" || name == "sprite.shortcuts")
    {
        if (!mcpLocal)
            return error("Sprite drafts and personal shortcuts require --mcp-ui.");
        Obj result;
        auto issue = name == "sprite.drafts" ? sprites::draftCommand(args, result) : sprites::shortcutCommand(args, result);
        if (!issue.isEmpty())
            return error(issue);
        return result;
    }
    if (name == "sprite.compose")
    {
        Obj result;
        auto issue = sprites::compose(library, args, result);
        if (!issue.isEmpty())
            return error(issue);
        if (args.contains("path"))
        {
            bool document = target.endsWith(".picosprite", Qt::CaseInsensitive);
            if ((!document && !target.endsWith(".png", Qt::CaseInsensitive)) || QFileInfo::exists(target))
                return error("Choose a new PNG or .picosprite file.");
            if (!args["preview"].toBool())
            {
                if (!args["confirm"].toBool())
                    return error("Use confirm=true to save the sprite.");
                auto saved = writeNew(target, document ? QJsonDocument(result["document"].toObject()).toJson(QJsonDocument::Compact) : QByteArray::fromBase64(result["sheet"].toString().toLatin1()));
                if (saved.contains("error"))
                    return saved;
                result["path"] = target;
            }
        }
        result["revision"] = revision;
        return result;
    }
    if (name == "adventure.king" && args["operation"] == "debug")
    {
        if (!adventureDebug)
            return error("Open an adventure room to debug.");
        if (args["action"].toString("inspect") != "inspect" && args["revision"].toInt(-1) != revision)
            return error("Inspect the current room and supply its revision.");
        auto result = adventureDebug->command(args);
        result["revision"] = revision;
        return result;
    }
    if (adventureDebug && !projectPlayer)
    {
        Obj request;
        if (name == "play.breakpoint")
        {
            const auto operation = args["operation"].toString(args.contains("row") ? "set" : "inspect");
            if (operation == "set")
            {
                if (args["revision"].toInt(-1) != revision || args["row"].toInt(-1) < 0)
                    return error("Supply the current revision and a node number, or zero to clear.");
                request = {{"action", "configure"}, {"breakpoint", args["row"].toInt() - 1}, {"preview", args["preview"]}};
            }
            else if (args.contains("preview") || args.contains("row"))
                return error("Only set accepts a row and preview.");
            else if (operation == "clear")
                request = {{"action", "configure"}, {"breakpoint", -1}};
            else if (operation == "inspect" || operation == "step" || operation == "resume")
                request["action"] = operation;
            else
                return error("Use set, inspect, clear, step or resume.");
            auto result = adventureDebug->command(request);
            if (!result.contains("error"))
                result["breakpoint"] = result["breakpoint"].toInt() + 1;
            return result;
        }
        if (name == "play.start" && args["mode"] == "debug")
            request["action"] = "start";
        else if (testing && name == "play.start" && !args.contains("mode"))
            request["action"] = "resume";
        else if (testing && (name == "play.inspect" || name == "play.input" || name == "play.pause" || name == "play.stop"))
        {
            if (name == "play.input" && args["mode"].toString("tap") != "tap")
                return error("Use a tap in adventure debugging.");
            request = {{"action", name.section('.', 1)}, {"key", args["key"]}};
        }
        if (!request.isEmpty())
        {
            auto result = adventureDebug->command(request);
            if (result.contains("error"))
                return result;
            result["breakpoint"] = result["breakpoint"].toInt() + 1;
            auto out = status();
            out["playing"] = adventureDebug->active();
            out["debug"] = result;
            return out;
        }
    }
    if (name == "adventure.king" && !kingWorkspace)
        return king::command(args, target);
    if (name == "studio.coverage" || name == "studio.commands")
    {
        QFile file(":/scene/command_coverage.json");
        if (!file.open(QIODevice::ReadOnly))
            return error("Cannot read the command inventory.");
        const auto catalog = QJsonDocument::fromJson(file.readAll()).object();
        auto mapping = catalog["commands"].toObject();
        auto operations = catalog["operations"].toObject();
        if (mapping.isEmpty() || operations.isEmpty())
            return error("Invalid command inventory.");
        const auto available = name == "studio.coverage" ? toolNames(false) : QSet<QString>{};
        QSet<QString> linked, keys;
        Obj gaps, workspaces;
        Arr commands, unreviewed, unavailable, missing, additional;
        auto count = [&](const QString &group, const QString &key)
        {
            auto totals = workspaces[group].toObject();
            totals[key] = totals[key].toInt() + 1;
            workspaces[group] = totals;
        };
        auto review = [&](Obj &entry, const QString &group)
        {
            const auto key = entry["id"].toString();
            const auto tools = entry["tools"].toArray();
            bool valid = !key.isEmpty() && !keys.contains(key) && !tools.isEmpty();
            keys.insert(key);
            for (auto value : tools)
            {
                const auto tool = value.toString();
                if (!available.contains(tool))
                {
                    missing.append(Obj{{"id", key}, {"tool", tool}});
                    valid = false;
                }
                else
                    linked.insert(tool);
            }
            count(group, "total");
            count(group, !valid ? "missing" : entry.contains("limit") ? "partial"
                                                                      : "mapped");
            return valid;
        };
        int mapped = 0, chosen = -1;
        for (int i = 0; i < commandsIndex.size(); ++i)
            if (auto *action = commandsIndex[i].data())
            {
                const auto title = action->property("commandName").toString();
                auto entry = mapping.take(title).toObject();
                const auto key = entry["id"].toString();
                if (!key.isEmpty() && key == args["commandId"].toString())
                    chosen = i;
                if (name == "studio.commands")
                {
                    commands.append(Obj{{"id", i}, {"commandId", key}, {"command", title}, {"enabled", action->isEnabled()}, {"checked", action->isChecked()}, {"visible", action->isVisible()}, {"editable", action->isVisible() && !action->property("commandPalette").toBool()}, {"shortcuts", QKeySequence::listToString(action->shortcuts())}, {"defaults", action->property("factoryKeys").toString()}});
                    continue;
                }
                const auto group = title.section(" › ", 0, 0);
                const auto optional = entry.value("optional").toString();
                if (!optional.isEmpty() && !available.contains(optional))
                {
                    unavailable.append(title);
                    entry["tools"] = Arr{};
                    entry["enabled"] = false;
                    count(group, "total");
                    count(group, "unavailable");
                }
                else
                {
                    if (!review(entry, group))
                    {
                        unreviewed.append(title);
                        gaps[group] = gaps[group].toInt() + 1;
                    }
                    else
                        ++mapped;
                    entry["enabled"] = action->isEnabled();
                }
                entry["command"] = title;
                entry["commandId"] = key;
                commands.append(entry);
            }
        if (name == "studio.coverage")
        {
            for (auto it = operations.begin(); it != operations.end(); ++it)
            {
                auto entry = it.value().toObject();
                entry["id"] = it.key();
                if (!review(entry, entry["workspace"].toString()))
                    unreviewed.append(it.key());
                additional.append(entry);
            }
            auto remaining = (available - linked).values();
            remaining.sort();
#ifdef Q_OS_MACOS
            // GPU rendering is CPU-only on macOS, so this action is omitted.
            mapping.remove("Options › 3D Renderer › GPU (OpenGL)");
#endif
            return {{"version", 2}, {"commands", commands}, {"mapped", mapped}, {"gaps", gaps}, {"unreviewed", unreviewed}, {"unavailable", unavailable}, {"stale", Arr::fromStringList(mapping.keys())}, {"unknownTools", missing}, {"operations", additional}, {"workspaces", workspaces}, {"unmappedTools", Arr::fromStringList(remaining)}};
        }
        if (args.contains("commandId") && (chosen < 0 || (args.contains("id") && args["id"].toInt() != chosen)))
            return error("Unknown or conflicting command ID.");
        if (chosen >= 0 || args.contains("shortcut") || args.contains("reset") || args.contains("id"))
        {
            if (chosen < 0)
                chosen = args["id"].toInt(-1);
            auto *a = commandsIndex.value(chosen).data();
            if (!a || !a->isVisible() || a->property("commandPalette").toBool())
                return error("Choose a visible, editable command.");
            const bool reset = args["reset"].toBool(), preview = args["preview"].toBool();
            if ((reset && args.contains("shortcut")) || (!reset && !args["shortcut"].isString()))
                return error("Supply a shortcut or reset=true.");
            auto text = args["shortcut"].toString();
            auto seq = QKeySequence::fromString(text, QKeySequence::PortableText);
            if (!reset && !text.isEmpty() && (seq.isEmpty() || seq.toString().compare(text, Qt::CaseInsensitive) != 0))
                return error("Supply a portable key sequence such as Ctrl+Shift+K.");
            if (!preview && !args["confirm"].toBool())
                return error("Shortcut changes require confirm=true.");
            QList<QKeySequence> keys;
            auto issue = studio_commands::bind(this, a, seq, reset, preview, keys);
            if (!issue.isEmpty())
                return error(issue);
            return {{"id", chosen}, {"shortcuts", QKeySequence::listToString(keys)}, {"preview", preview}};
        }
        return {{"commands", commands}};
    }
    if (name == "studio.command")
    {
        auto *action = commandsIndex.value(args["id"].toInt()).data();
        if (!action || !action->isEnabled())
            return error("Unknown or unavailable command.");
        QTimer::singleShot(0, action, &QAction::trigger);
        return {{"queued", true}};
    }
    if (args.contains("revision") && args["revision"].toInt() != revision)
        return error("Stale revision. Inspect the scene again.");
    if (args.contains("path") && target.isEmpty())
        return error("Choose a path inside the workspace.");
    if (name == "build.checkpoint")
        return reviewCheckpoint(args,root);
    if (name == "graph.list" && args["project"].toBool())
    {
        if (project.isEmpty() || args["search"].toString().trimmed().isEmpty())
            return error("Choose a project and supply a search term.");
        auto result = nodeEditor->projectNodes(args["search"].toString());
        result["revision"] = revision;
        return result;
    }
    if (name == "graph.open_editor" && (args.contains("direction") || (args.contains("preview") && !args["editCode"].toBool())))
    {
        if (args.contains("nodeId") || args.contains("editCode") || !args.contains("direction"))
            return error("For graph selection supply index and direction only.");
        const bool preview = args["preview"].toBool();
        if (nodeEditor->codePending() || nodeEditor->cuts->pending())
            return error("Finish the code or cutscene edit first.");
        auto result = nodeEditor->selectLinked(args["index"].toInt(-1), args["direction"].toString(), preview);
        if (!preview && !result.contains("error"))
            nodePanel->open();
        result["revision"] = revision;
        return result;
    }
    if (kingWorkspace)
    {
        if (name == "graph.open_editor")
        {
            if (args.contains("nodeId") || args["editCode"].toBool())
                return error("Adventure steps use an index from graph.list and have no code editor.");
            const int index = args["index"].toInt(-1);
            const auto rows = king::graph(scene.adventure, kingWorkspace->rooms())["nodes"].toArray();
            if (index < 0 || index >= rows.size())
                return error("No such adventure step.");
            QTimer::singleShot(0, kingWorkspace, [this, index, expected = revision]
                               {
                if(revision!=expected)return;
                openNodes();
                nodeEditor->openNodeEditor(index); });
            return {{"queued", true}};
        }
        if (name == "graph.list" || name == "graph.add_step" || name == "graph.update_node" || name == "graph.remove")
        {
            QString issue;
            auto rooms = king::roomList(project, issue);
            auto draft = scene.adventure;
            if (name != "graph.list")
            {
                if (args["revision"].toInt(-1) != revision)
                    return error("Inspect graph.list for the current revision.");
                auto input = args;
                if (name == "graph.remove")
                {
                    auto indices = args["indices"].toArray();
                    if (indices.size() != 1)
                        return error("Select a single adventure step by index.");
                    input["index"] = indices.at(0);
                }
                if (issue.isEmpty() && name == "graph.update_node" &&
                    (args.contains("grid") || args.contains("indices") || args.contains("x") || args.contains("y")))
                {
                    QVector<QPointF> positions;
                    for (QJsonValue row : king::graph(draft, rooms)["nodes"].toArray())
                        positions.append({row["x"].toDouble(), row["y"].toDouble()});
                    QMap<int, QPointF> moves;
                    issue = studio_nodes::planMove(args, args["index"].toInt(-1), positions, moves);
                    for (auto it = moves.begin(); issue.isEmpty() && it != moves.end(); ++it)
                        issue = king::changeNode(draft, rooms, name, {{"index", it.key()}, {"x", it->x()}, {"y", it->y()}});
                }
                else if (issue.isEmpty())
                    issue = king::changeNode(draft, rooms, name, input);
                if (issue.isEmpty())
                    issue = editAdventure(draft, args["preview"].toBool());
            }
            if (!issue.isEmpty())
                return error(issue);
            auto result = king::graph(draft, rooms);
            if (args.contains("search"))
                result["matches"] = studio_nodes::searchAdventure(scene, result["nodes"].toArray(), args["search"].toString());
            result["revision"] = revision;
            return result;
        }
        if (name == "adventure.king" && (args["operation"] == "cinematics" || args["operation"] == "editCinematics"))
        {
            bool edit = args["operation"] == "editCinematics", preview = args["preview"].toBool();
            if (edit && !preview && (args["revision"].toInt(-1) != revision || !args["confirm"].toBool()))
                return error("Inspect cinematics and supply the current revision and confirm=true.");
            if (edit && !preview && nodeEditor->cuts->pending())
                return error("Apply or cancel the open cutscene draft first.");
            QJsonObject result, draft = scene.adventure;
            auto issue = king::cinema::command(project, draft, args, result);
            if (issue.isEmpty() && edit)
                issue = editAdventure(draft, preview);
            if (!issue.isEmpty())
                return error(issue);
            result["revision"] = revision;
            result["applied"] = edit && !preview;
            return result;
        }
        if (name == "adventure.king" && args["operation"] == "dialogue")
        {
            QJsonObject result;
            auto issue = king::dialogue::catalog(project, scene.adventure, args, result);
            if (!issue.isEmpty())
                return error(issue);
            result["revision"] = revision;
            return result;
        }
        if (name == "adventure.king" && (args["operation"] == "motion" || args["operation"] == "editMotion"))
        {
            bool change = args["operation"] == "editMotion", preview = args["preview"].toBool();
            auto draft = scene.adventure;
            if (change)
            {
                if (!args["motion"].isObject())
                    return error("Supply motion settings.");
                if (!preview && (!args["confirm"].toBool() || args["revision"].toInt(-1) != revision))
                    return error("Provide current revision and confirm=true to change motion.");
                if (args["motion"].toObject().isEmpty())
                    draft.remove("motion");
                else
                    draft["motion"] = args["motion"];
                auto issue = editAdventure(draft, preview);
                if (!issue.isEmpty())
                    return error(issue);
            }
            return {{"actors", king::motionCatalog(draft, king::illustrated(project, draft))}, {"motion", draft.value("motion").toObject()}, {"revision", revision}, {"applied", change && !preview}};
        }
        if (name == "adventure.king" && (args["operation"] == "font" || args["operation"] == "editFont" || args["operation"] == "removeFont"))
        {
            bool change = args["operation"] != "font", preview = args["preview"].toBool();
            if (change && !preview && (!args["confirm"].toBool() || args["revision"].toInt(-1) != revision))
                return error("Provide current revision and confirm=true to change project lettering.");
            auto draft = scene.adventure;
            QJsonObject result;
            auto issue = king::fontCommand(project, draft, args, result);
            if (issue.isEmpty() && change)
                issue = editAdventure(draft, preview);
            if (!issue.isEmpty())
                return error(issue);
            result["revision"] = revision;
            result["applied"] = change && !preview;
            return result;
        }
        if (name == "adventure.king" && (args["operation"] == "sprite" || args["operation"] == "editSprite"))
        {
            bool change = args["operation"] == "editSprite", preview = args["preview"].toBool();
            if (change && !preview && (!args["confirm"].toBool() || args["revision"].toInt(-1) != revision))
                return error("Provide current revision and confirm=true to edit a sprite.");
            auto draft = scene.adventure;
            QJsonObject result;
            auto issue = sprites::adventure(project, draft, args, result, library);
            if (issue.isEmpty() && change)
                issue = editAdventure(draft, preview);
            if (!issue.isEmpty())
                return error(issue);
            result["revision"] = revision;
            result["applied"] = change && !preview;
            return result;
        }
        if (name == "adventure.king" && (args["operation"] == "background" || args["operation"] == "importSprite"))
        {
            bool preview = args["preview"].toBool();
            if (!preview && (!args["confirm"].toBool() || !args.contains("revision")))
                return error("Provide revision and confirm=true to import a background.");
            auto draft = scene.adventure;
            bool sprite = args["operation"] == "importSprite";
            auto issue = king::importBackground(project, target, draft, preview, sprite);
            if (sprite && issue.isEmpty())
                return {{"source", draft["source"]}, {"preview", preview}, {"revision", revision}};
            if (issue.isEmpty() && !preview)
                issue = editAdventure(draft);
            if (!issue.isEmpty())
                return error(issue);
            return {{"room", draft}, {"revision", revision}, {"applied", !preview}};
        }
        if (name == "adventure.king" && (args["operation"] == "story" || args["operation"] == "editStory" ||
                                         args["operation"] == "removeStory"))
        {
            const bool change = args["operation"] != "story", preview = args["preview"].toBool();
            if (change && !preview && (!args["confirm"].toBool() || !args.contains("revision")))
                return error("Provide revision and confirm=true to change the opening story.");
            if (args.contains("path") && target.isEmpty())
                return error("Choose artwork inside the workspace.");
            QJsonObject result, draft = scene.adventure;
            auto issue = king::storyCommand(project, draft, args, target, result);
            if (issue.isEmpty() && change && !preview)
                issue = editAdventure(draft);
            if (!issue.isEmpty())
                return error(issue);
            result["revision"] = revision;
            result["applied"] = change && !preview;
            return result;
        }
        if (name == "adventure.king" && args["operation"] == "editRoom")
        {
            bool preview = args["preview"].toBool();
            if (!preview && (!args["confirm"].toBool() || !args.contains("revision")))
                return error("Provide the revision and confirm=true to edit this room.");
            auto draft = args["room"].toObject();
            auto issue = editAdventure(draft, preview);
            if (!issue.isEmpty())
                return error(issue);
            return {{"room", draft}, {"revision", revision}, {"applied", !preview}};
        }
        if (name == "adventure.king" || ((name == "build.package" || name == "build.check") && !king::usesFlow(project) && !nodeEditor->flowEditor->draft()))
        {
            auto request = args;
            if (name == "build.package" && args["preview"].toBool())
                request["operation"]="check";
            else if (name == "build.package")
            {
                if (!target.endsWith(".zip", Qt::CaseInsensitive))
                    return error("Choose a new ZIP path.");
                request["operation"] = "build";
                request["confirm"] = true;
            }
            if (name == "build.check")
                request["operation"] = "check";
            auto result = king::projectCommand(project, scene.adventure, request, target);
            result["revision"] = revision;
            if (request["operation"] == "inspect")
                result["canUndo"] = history.canUndo();
            if (request["operation"] == "check" || request["operation"] == "build")
                if (name=="build.package" && args["preview"].toBool())result["written"]=false;
                else adventureBuildResult(result, request["operation"] == "check", target);
            return result;
        }
        if (name == "play.start")
            return error("Use mode debug for this adventure room, play.project for Game Flow or adventure.king play for a single room.");
        if (name.startsWith("graph.") || name.startsWith("tiles.") || name.startsWith("world.") ||
            name.startsWith("terrain.") || name.startsWith("city.") ||
            name == "prefab.insert" || name.startsWith("hud.") ||
            (name.startsWith("scene.") && !QStringList{"scene.open", "scene.new", "scene.save", "scene.copy", "scene.inspect", "scene.objects"}.contains(name)) ||
            (name.startsWith("build.") && !QStringList{"build.output", "build.check", "build.package"}.contains(name)))
            return error("Use adventure.king to inspect, edit, play or package this project.");
    }
    if (name == "midi.live")
    {
        if (!liveMidi)
            liveMidi = studio_midi::liveSession();
        return liveMidi->command(args, mcpDevice);
    }
    if (name == "studio.saved_items")
    {
        if (!mcpLocal)
            return error("Personal libraries require --mcp-ui.");
        const auto kind = args["kind"].toString(), item = args["remove"].toString();
        if (kind == "generator")
        {
            if (args.contains("favorite"))
            {
                if (!args["preview"].toBool() && !args["confirm"].toBool())
                    return error("Preview or confirm favorites.");
                if (!args["enabled"].isBool())
                    return error("Set enabled to true or false.");
                auto issue = author::favoriteGenerator(args["favorite"].toString(), args["enabled"].toBool(), args["preview"].toBool());
                if (!issue.isEmpty())
                    return error(issue);
            }
            return {{"items", Arr::fromStringList(author::generatorFavorites())}, {"recovery", author::lastRecipe()}};
        }
        if (kind != "preset" && kind != "track" && kind != "take")
            return error("Choose preset, track or take.");
        const auto manifest = project_assets::projectId(project).isEmpty() ? QString() : project;
        const bool preview = args["preview"].toBool();
        if (args.contains("read") || args.contains("save"))
        {
            if (kind != "preset" || args.contains("remove") || (args.contains("read") && args.contains("save")))
                return error("Choose one generator preset operation.");
            if (args.contains("read"))
            {
                auto recipe = Obj::fromVariantMap(author::generatorPresets().value(args["read"].toString()).toMap());
                if (!author::generatorFor(recipe))
                    return error("Unknown or unsupported preset.");
                return {{"recipe", recipe}};
            }
            if (!preview && !args["confirm"].toBool())
                return error("Preview or confirm saving.");
            auto issue = author::saveGeneratorPreset(args["save"].toString(), args["recipe"].toObject(),
                                                     args["replace"].toBool(), preview);
            if (!issue.isEmpty())
                return error(issue);
        }
        if (args.contains("remove"))
        {
            if (!preview && !args["confirm"].toBool())
                return error("Preview or confirm removal.");
            if (kind == "take" && audio->recordingTake())
                return error("Stop recording first.");
            auto issue = saved_items::forget(kind, item, preview, manifest);
            if (!issue.isEmpty())
                return error(issue);
            if (!preview)
                audio->reloadLibrary();
        }
        return {{"items", Arr::fromStringList(saved_items::names(kind, manifest))}, {"preview", preview}};
    }
    if (name == "studio.quit" && liveMidi && liveMidi->active())
        return error("Close midi.live before quitting.");
    if (name == "audio.note")
        return audio_studio::noteEdit(args);
    if (name == "audio.preview")
    {
        const auto clip = args["clip"].toString(), family = args["family"].toString();
        if ((family != "music" && family != "fx") || !audio_studio::audible(clip))
            return error("Supply an audible game clip and family music or fx.");
        if (audio->recordingTake())
            return error("Finish the recording first.");
        audio->previewClip({clip, family == "fx"});
        return {{"clip", clip}, {"family", family}, {"status", TrackPlayer::status()}, {"revision", revision}};
    }
    if (name == "midi.render" && args.contains("clip"))
    {
        const auto clip = args["clip"].toString();
        if (args.contains("song") || args.contains("track") || args.contains("channel") || args.contains("chip") ||
            !target.endsWith(".wav", Qt::CaseInsensitive) || !audio_studio::audible(clip))
            return error("For Game preview supply an audible clip and a new WAV path only.");
        const auto data = audio_studio::wav(clip, args["startTick"].toInt());
        if (data.isEmpty())
            return error("Choose a cursor tick inside an arrangement.");
        return writeNew(target, data);
    }
    if (name == "audio.arrange" || name == "tracker.read" || name == "audio.chips" || name.startsWith("midi."))
        return studio_midi::tool(name, args, target);
    if (name == "studio.problems" || name == "build.check")
    {
        for (auto action : commandsIndex)
            if (action && action->property("repeatTool").toString() == name)
            {
                repeatCommand = action;
                break;
            }
    }
    if (name == "studio.problems")
    {
        scanProblems();
        if (args.contains("dismissFailure"))
        {
            if (lastFailure.isEmpty() || args["dismissFailure"].toString() != lastFailure)
                return error("Check the current lastFailure before dismissing it.");
            dismissFailure();
        }
        return {{"issues", diagnostics(issues)}, {"lastFailure", lastFailure}};
    }
    auto objects = [&](const auto &list)
    {
        Arr props;
        for (int i = 0; i < list.size(); ++i)
        {
            const auto &o = list[i];
            props.append(Obj{{"id", o.id.toString(QUuid::WithoutBraces)}, {"asset", o.asset}, {"name", o.instanceName}, {"x", o.position.x()}, {"y", o.height}, {"z", o.position.y()}, {"pitch", o.rotationX}, {"yaw", o.angle}, {"roll", o.rotationZ}, {"scale", Arr{o.scale[0], o.scale[1], o.scale[2]}}, {"prefabOverrides", prefabOverrides(o)}, {"prefabSource", o.prefab.value("source").toString()}, {"hidden", o.editor->hidden}, {"locked", o.editor->locked}, {"grid", bool(o.placement)}, {"selected", selection.contains(i)}, {"active", i == selected}});
        }
        return Obj{{"revision", revision}, {"objects", props}};
    };
    if (name == "build.output")
        return {{"report", buildLog}, {"path", lastOutput}, {"revision", revision}};
    if (name == "project.dashboard")
    {
        const auto model = dashboardModel(false);
        Obj counts;
        for (const auto &[label, value] : model.counts)
            counts[label] = value.toInt();
        Arr pages;
        const QStringList states{"action", "done", "pending", "optional", "included", "attention"};
        for (const auto &page : model.pages)
        {
            Arr tasks;
            for (const auto &task : page.tasks)
                tasks.append(Obj{{"name", task.name}, {"detail", task.detail}, {"state", states.value(task.state)}});
            pages.append(Obj{{"name", page.name}, {"description", page.description}, {"tasks", tasks}});
        }
        return {{"title", model.title}, {"subtitle", model.subtitle}, {"mapSize", model.mapSize}, {"scene", model.scene}, {"screen", model.screen}, {"target", model.target}, {"saveState", model.saveState}, {"counts", counts}, {"pages", pages}, {"revision", revision}};
    }
    if (name == "scene.objects")
        return objects(scene.objects);
    if (name == "scene.inspect")
        return {{"revision", revision}, {"document", QJsonDocument::fromJson(serialize(scene, library)).object()}};
    if (name == "studio.history")
    {
        Arr entries;
        for (int i = 0; i < history.count(); ++i)
            entries.append(history.text(i));
        return {{"entries", entries}, {"position", history.index()}, {"clean", history.cleanIndex()}, {"revision", revision}};
    }
    if (name == "asset.list" || name == "asset.inspect" || name == "asset.generators")
        return assetTool(name, args);
    if (name == "terrain.inspect")
        return terrainTool(name, args);
    if (name == "object.inspect" || (name == "studio.settings" && !args.contains("settings")))
        return designTool(name, args);
    if (name == "project.inspect" || name == "project.boards" || name == "project.asset_read" ||
        name == "world.inspect" || name == "build.budget")
        return projectTool(name, args, root);
    const auto kind = scene.tiles ? GameKind::Tiles : scene.arena ? GameKind::Arena
                                                                  : GameKind::Room;
    auto rows = scene.tiles ? scene.tiles->rules : scene.rules;
    auto currentGraph = [&]
    { return logic::sceneGraph(scene.nodeLayout, rows, kind); };
    if (name == "play.breakpoint")
    {
        const auto op = args["operation"].toString(args.contains("row") ? "set" : "inspect");
        if (op != "set" && (args.contains("preview") || args.contains("row")))
            return error("Only set accepts a row and preview.");
        if (op == "inspect")
            return debugStatus();
        if (op == "set")
        {
            int row = args["row"].toInt(-1);
            if (!args.contains("revision") || row < 0 || row > rows.size() || (row && nodeEditor->pending()) || debugger.paused || debugDispatch)
                return error("Use the current revision and an applied rule number, or 0 to clear, outside a breakpoint.");
            if (!args["preview"].toBool())
            {
                nodeEditor->setBreakpoint(row);
                debugger.step = false;
                debugError.clear();
            }
            auto result = debugStatus();
            result["requested"] = row;
            return result;
        }
        if (!breakCommand || (op != "step" && op != "resume" && op != "clear"))
            return error("Use step, resume or clear at a breakpoint.");
        breakCommand(op);
        return {{"queued", true}};
    }
    if (name == "play.inspect")
    {
        if (projectPlayer)
        {
            auto result = status();
            result["game"] = flow::sessionInfo(projectPlayer);
            return result;
        }
        auto *s = tileWorkspace ? tileWorkspace->liveState(true) : playView()->liveState();
        Obj data = status();
        data["debug"] = debugStatus();
        if (breakState)
            s = breakState;
        if (tileWorkspace)
        {
            data["actors"] = tileWorkspace->actorPositions();
            data["tile"] = tileWorkspace->playStatus();
            if(scene.tiles && scene.tiles->beatmap.isEmpty())
                data["route"]=tileWorkspace->routeStatus(args["includeRoute"].toBool());
        }
        data["report"] = tileWorkspace ? tileWorkspace->inspectPlay() : playView()->inspectPlay();
        if (!tileWorkspace && playView()->liveActors())
        {
            const auto &room = *playView()->liveActors();
            data["active"] = room.level.objects.size() - room.destroyed.size();
            data["placed"] = room.fixed + room.scenery.size() - room.prototypes.size();
            data["streamRadius"] = room.radius;
        }
        if (s)
        {
            data["music"] = s->music;
            data["effect"] = s->effect;
            data["musicSerial"] = s->musicSerial;
            data["effectSerial"] = s->effectSerial;
            data["queuedMusic"] = s->queuedMusic;
            data["musicGain"] = s->musicGain;
            data["musicMarkerBeats"] = s->markerBeats;
            data["effectDecision"] = s->effectDecision;
            data["effectPriority"] = s->effectPriority;
            data["roomMusic"] = s->roomMusic;
            data["effectRemainingMs"] = s->effectLeft;
            data["musicPaused"] = s->musicPaused;
            data["musicOnce"] = s->musicOnce;
            if (!s->room.cut.isEmpty())
                data["cutscene"] = Obj{{"name", s->room.cut.value("name")},
                                       {"setRoom", s->room.cut.value("setRoom").toString()},
                                       {"timeMs", s->room.cutTime}};
            data["trace"] = Arr::fromStringList(s->executionLog);
            data["traceRow"] = s->traceRow;
            data["traceElse"] = s->traceElse;
            const auto graph = currentGraph();
            Arr values;
            for (int i = 0; i < graph.size(); ++i)
            {
                const auto label = logic::liveValue(graph[i], *s, selected >= 0 && selected < scene.objects.size() ? scene.objects[selected].id : QUuid());
                if (!label.isEmpty())
                    values.append(Obj{{"index", i}, {"nodeId", graph[i].id.toString(QUuid::WithoutBraces)}, {"label", label}});
            }
            data["liveValues"] = values;
            data["state"] = tileWorkspace ? tileWorkspace->flowState() : playView()->flowState();
            if (!tileWorkspace && playView()->isPlaying())
            {
                auto pose = playView()->view();
                data["playerPose"] = Arr{pose.eye.x(), pose.eye.y(), pose.heading};
            }
        }
        return data;
    }
    // Allow the inspector toggle during a route without enabling unrelated edits.
    if (name == "studio.panels" && tileWorkspace && tileWorkspace->routeActive() &&
        args["panel"] == "inspector" && args.size() == 2 && (args.contains("open") || args.contains("toggle")))
        return workspaceTool(name, args, root);
    if (name == "play.route")
    {
        if (!args.contains("revision")) return error("Supply the current scene revision.");
        if (args["operation"]=="saveProject" || args["operation"]=="loadProject" || args["operation"]=="fromRecording") {
            QJsonObject result;
            const auto recording=tileWorkspace?tileWorkspace->routeStatus(true).value("recording").toObject():QJsonObject();
            const auto issue=project_route::document(project,root,recording,args,result);
            if(!issue.isEmpty())return error(issue);
            return result;
        }
        const auto issue=playRoute(args["operation"].toString(),args["name"].toString(),args["preview"].toBool(),root);
        if (!issue.isEmpty())return error(issue);
        return tileWorkspace->routeStatus();
    }
    if (name == "play.set_counter")
    {
        if (!breakState && (!stop->isEnabled() || !(tileWorkspace ? tileWorkspace->paused() : playView()->isPaused())))
            return error("Pause Play before editing a counter.");
        auto *state = tileWorkspace ? tileWorkspace->liveState() : playView()->liveState();
        if (breakState)
            state = breakState;
        if (!state)
            return error("No active game.");
        auto issue = state->setDebugCounter(args["name"].toString(), args["value"].toInt());
        if (!issue.isEmpty())
            return error(issue);
        return tool("play.inspect", {}, root);
    }
    if (name == "play.stop")
    {
        if (projectPlayer)
            projectPlayer->reject();
        else if (stop->isEnabled())
            stop->click();
        return status();
    }
    // Run potentially blocking game events outside the stdio poll callback.
    // The inspector's nested event loop can then service inspect/step/resume.
    auto dispatchPlay = [this](std::function<void()> run)
    {
        if (projectPlayer || (!debugger.breakpoint && !debugger.step))
        {
            run();
            return false;
        }
        debugError.clear();
        debugDispatch = true;
        QTimer::singleShot(0, this, [this, run]
                           {
            run();
            debugDispatch=false; });
        return true;
    };
    if (name == "play.input")
    {
        if (!projectPlayer && !stop->isEnabled())
            return error("Start Play first.");
        if(tileWorkspace && tileWorkspace->routeReplaying())return error("Stop Replay before sending live input.");
        auto key = args["key"].toString();
        if (key == "Enter")
            key = "Return";
        const auto code = game_input::keys(true).value(key, -1);
        const auto seq = code >= 0 ? QKeySequence(code) : QKeySequence::fromString(key, QKeySequence::PortableText);
        if (seq.count() != 1 || seq[0].keyboardModifiers() != Qt::NoModifier || seq[0].key() == Qt::Key_unknown)
            return error("Use a single game key.");
        auto mode = args["mode"].toString("tap");
        if (!QStringList{"press", "release", "tap"}.contains(mode))
            return error("Invalid mode.");
        QPointer<QWidget> receiver = projectPlayer ? flow::inputTarget(projectPlayer) : tileWorkspace ? tileWorkspace->inputTarget()
                                                                                                      : static_cast<QWidget *>(playView());
        if (dispatchPlay([this, mode, seq, receiver, playerCommand]
                         {
            for(auto event:{QEvent::KeyPress,QEvent::KeyRelease}) {
                if((event==QEvent::KeyPress && mode=="release") || (event==QEvent::KeyRelease && mode=="press")) continue;
                QKeyEvent e(event,seq[0].key(),Qt::NoModifier);
                if(!receiver || (playerCommand && !projectPlayer)) break;
                QApplication::sendEvent(receiver,&e);
            } }))
            return {{"queued", true}};
        return tool("play.inspect", {}, root);
    }
    if (name == "studio.log" || name == "studio.walkthrough" || name == "studio.about" || name == "studio.help")
        return workspaceTool(name, args, root);
    if (name == "graph.draft")
    {
        if (stop->isEnabled())
            return error("Stop Play first.");
        const auto op = args["operation"].toString();
        if (op != "apply" && op != "discard")
            return error("Choose apply or discard.");
        const auto draft = nodeEditor->draftData();
        if (!draft.contains("graph"))
            return error("No pending scene graph.");
        const auto bytes = QJsonDocument(Arr{op, revision, draft["graph"]}).toJson(QJsonDocument::Compact);
        const auto digest = QString::fromLatin1(QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex());
        const bool confirm = args["confirm"].toBool();
        if (confirm && (!args.contains("revision") || args["digest"].toString() != digest))
            return error("Preview this operation on the current draft first.");
        Arr rows;
        const auto issue = nodeEditor->resolveGraphDraft(op == "discard", !confirm, rows);
        if (!issue.isEmpty())
            return error(issue);
        auto result = status();
        result["operation"] = op;
        result["confirmed"] = confirm;
        result["rules"] = rows;
        result["draft"] = draft["graph"];
        if (!confirm)
            result["digest"] = digest;
        return result;
    }
    if (name == "studio.recovery")
    {
        const auto copies = SceneRecovery::available(root, project);
        const bool confirm = args["confirm"].toBool();
        if (!args.contains("path"))
        {
            if (confirm || args.contains("digest"))
                return error("Choose a recovery path.");
            return {{"snapshots", Arr::fromStringList(copies)}, {"revision", revision}};
        }
        if (!copies.contains(target))
            return error("Choose an unlocked snapshot in this workspace.");
        if (confirm && (isWindowModified() || !history.isClean() || nodeEditor->pending() ||
                        nodeEditor->designerPending() || stop->isEnabled() || toolShelf->count()))
            return error("Stop Play, close tools and save current edits before recovery.");
        Obj report;
        if (confirm && (!args.contains("revision") || args["digest"].toString().isEmpty()))
            return error("Preview this recovery copy again before restoring.");
        const auto issue = reviewRecovery(target, root, confirm ? args : Obj{}, report);
        if (!issue.isEmpty())
            return error(issue);
        if (!confirm)
            return report;
        return status();
    }
    // Camera motion leaves the current graph and any editor drafts intact.
    if (name == "studio.view" && !args.contains("view") && !stop->isEnabled())
        return designTool(name, args);
    if (const auto issue = graphDraftIssue(); !issue.isEmpty())
        return error(issue);
    if (name == "play.focus")
    {
        if (args["enabled"].toBool() && (tileWorkspace || !preview->isPlaying()))
            return error("Start Play in the main 3D view first.");
        focusGame->setChecked(args["enabled"].toBool());
        return {{"enabled", focusGame->isChecked()}};
    }
    if (nodeEditor->codePending() && name != "graph.list" && name != "graph.presets" && name != "graph.check")
        return error("Apply Code or Cancel the node code draft first.");
    if (nodeEditor->cuts->pending() && (name == "play.start" || name == "scene.save" || name == "graph.open_editor" ||
                                        name == "studio.undo" || name == "studio.redo" || name == "project.open_level" || name == "project.create_level"))
        return error("Apply or Cancel the cutscene draft first.");
    if (name == "play.start" && !tileWorkspace && !playView()->previewError.isEmpty())
        return error(playView()->previewError);
    if (name == "play.start" && scene.tiles && !stop->isEnabled())
    {
        // Return map errors to the client before a toolbar action can open a modal dialog.
        const auto issue = scene.tiles->playError();
        if (!issue.isEmpty())
            return error(issue);
    }
    if (name == "play.start" && args["mode"].toString("scene") != "scene")
    {
        const auto mode = args["mode"].toString();
        auto *action = mode == "debug" ? toolsForRibbon.debug : mode == "separate" ? windowPlayAction
                                                                                   : nullptr;
        if (!action || !action->isEnabled() || stop->isEnabled())
            return error("Stop Play and choose scene, debug or separate.");
        if (dispatchPlay([this, action]
                         {
            action->trigger();
            if(!stop->isEnabled()) debugError="Play could not start. Check studio.problems."; }))
            return {{"queued", true}};
        if (!stop->isEnabled())
            return error("Play could not start. Check studio.problems.");
        return tool("play.inspect", {}, root);
    }
    if (name == "play.start" || name == "play.pause")
    {
        const bool paused = tileWorkspace ? tileWorkspace->paused() : playView()->isPaused();
        if (name == "play.start" ? (!stop->isEnabled() || paused) : (stop->isEnabled() && !paused))
            if (dispatchPlay([this]
                             {
                togglePlayAction->trigger();
                if(!stop->isEnabled()) debugError="Play could not start. Check studio.problems."; }))
                return {{"queued", true}};
        if (!stop->isEnabled())
            return error("Play could not start. Check studio.problems.");
        return tool("play.inspect", {}, root);
    }
    if (stop->isEnabled())
        return error("Stop Play before editing.");
    if (nodeEditor->designerPending() && (name == "scene.save" || name == "scene.new" || name == "scene.open" || name == "studio.undo" ||
                                          name == "studio.redo" || (name == "city.full" && !args["preview"].toBool()) || name == "project.open" ||
                                          name == "project.create" || name == "project.upgrade" || name == "project.from_scene" ||
                                          name == "project.open_level" || name == "project.create_level"))
        return error("Use layers or Cancel in UI Designer first.");
    if (name.startsWith("city."))
        return cityMcp(name, args, root);
    if(name=="tiles.actor" && args["operation"]!="batch" &&
       (args.contains("batch") || args.contains("digest") || args.contains("confirm") || !args["actor"].isObject()))
        return error("Supply an actor, or choose operation batch to edit saved levels.");
    if ((name=="tiles.actor" && args["operation"]=="batch") ||
        (name=="project.share_rules" && args.contains("operation"))) {
        if(project.isEmpty() || path(root,project).isEmpty())return error("Open a workspace project.");
        if(name=="project.share_rules" && args["operation"]=="batch")return error("Use tiles.actor for batches.");
        Obj reply;
        const auto issue=tileProjectCommand(args,reply);
        if(!issue.isEmpty())return error(issue);
        reply["revision"]=revision;
        return reply;
    }
    if (name.startsWith("tiles."))
        return tilesTool(name, args);
    if (name == "studio.welcome" || name == "studio.repeat" || name == "studio.quit" || name == "studio.layout" ||
        name == "studio.panels" || name == "studio.pie" || name == "build.header" || name == "build.profile")
        return workspaceTool(name, args, root);
    if (!args["preview"].toBool() && (name == "scene.new" || name == "scene.open" || name == "project.open" ||
                                      name == "project.create" || name == "project.from_scene" || name == "project.upgrade" ||
                                      name == "project.open_level" || name == "project.create_level" || name == "project.set_opening"))
        if (auto *tab = pendingRoomTool())
            return error("Apply or cancel " + tab->windowTitle() + " before switching rooms.");
    if (name == "scene.new")
    {
        if (isWindowModified())
            return error("Save edits before opening a new scene.");
        setDocument(Scene{}, {}, {});
        return status();
    }
    if (name.startsWith("terrain."))
        return terrainTool(name, args);
    if (name.startsWith("asset."))
        return assetTool(name, args);
    if (name.startsWith("object.") || name == "scene.player" || name == "studio.settings" || name == "studio.view")
        return designTool(name, args);
    if (name == "scene.remove")
    {
        const bool preview = args["preview"].toBool();
        const int count = selection.size();
        auto issue = removeProps(preview);
        if (!issue.isEmpty())
            return error(issue);
        return {{"count", count}, {"preview", preview}, {"revision", revision}, {"remaining", scene.objects.size()}};
    }
    if (name == "project.remove_level")
    {
        const bool preview = args["preview"].toBool();
        if (path(root, project).isEmpty() || (!preview && !args["confirm"].toBool()))
            return error("Open a workspace project and preview before setting confirm=true.");
        Obj result;
        auto issue = removeLevel(args["room"].toString(), preview, result);
        if (!issue.isEmpty())
            return error(issue);
        result["revision"] = revision;
        return result;
    }
    if (name == "scene.duplicate")
    {
        Obj plan;
        const bool preview = args["preview"].toBool();
        if (scene.tiles || selection.isEmpty() || duplicateSelection(false, preview ? &plan : nullptr) < 0)
            return error("Select duplicable free props with valid logic and apply pending edits first.");
        if (preview)
            return plan;
        return objects(scene.objects);
    }
    if (name == "project.organize" || name == "project.settings" || name == "world.update" || name == "game.settings" || name == "play.project")
        return projectTool(name, args, root);
    if (name == "audio.shared")
    {
        if (project.isEmpty() || path(root, project).isEmpty())
            return error("Open a workspace project.");
        Obj reply;
        const auto issue = clipCommand(args, reply);
        if (!issue.isEmpty())
            return error(issue);
        reply["revision"] = revision;
        return reply;
    }
    if (name == "project.share_rules")
    {
        if (project.isEmpty() || path(root, project).isEmpty())
            return error("Open a workspace project.");
        Obj result;
        const auto issue = shareGraph(args, result);
        if (!issue.isEmpty())
            return error(issue);
        result["revision"] = revision;
        return result;
    }
    if (name == "project.asset")
    {
        auto source = path(root, args.contains("manifest") ? args["manifest"].toString() : project);
        if (!source.endsWith(".picoproject", Qt::CaseInsensitive))
            return error("Choose a workspace project.");
        if (args["operation"] == "inspect")
        {
            if (project_assets::projectId(source).isEmpty())
                return error("Choose a shared asset project.");
            QList<project_assets::Entry> records;
            auto issue = project_assets::Store(QFileInfo(source).absoluteDir()).inspect(projectScenes(source), records);
            if (!issue.isEmpty())
                return error(issue);
            Arr data;
            for (const auto &r : records)
                data.append(Obj{{"id", r.id}, {"path", r.path}, {"kind", r.kind}, {"name", r.name}, {"issue", r.issue}, {"duplicate", r.duplicate}, {"parents", Arr::fromStringList(r.parents)}, {"uses", Arr::fromStringList(r.uses)}});
            return {{"assets", data}, {"revision", revision}};
        }
        auto request = args;
        request["path"] = target;
        Obj result;
        auto issue = manageAsset(source, request, result);
        if (!issue.isEmpty())
            return error(issue);
        result["revision"] = revision;
        return result;
    }
    if (name.startsWith("flow."))
    {
        if (project.isEmpty() || path(root, project).isEmpty())
            return error("Open a workspace project first.");
        auto *editor = nodeEditor->flowEditor;
        if (name == "flow.inspect")
        {
            auto graph = editor->document();
            Obj ports;
            for (auto it = graph.begin(); it != graph.end(); ++it)
                ports[it.key()] = Arr::fromStringList(flow::outputs(it.value().toObject()));
            Obj options;
            for(auto it=flow::storageNodes().cbegin();it!=flow::storageNodes().cend();++it)
                options[it.key()]=it.value();
            return {{"settingsAndSaves",options},{"graph", graph}, {"ports", ports}, {"levels", editor->levels}, {"revision", revision}};
        }
        auto graph = args["graph"].toObject();
        if (name == "flow.edit")
        {
            if (!args.contains("graph"))
                graph = editor->document();
            Obj result;
            auto request = args;
            if (args["operation"] == "paint" && args.contains("texture"))
            {
                const auto art = flow::encodePicture(editor->assetImage(args["texture"].toString()));
                if (art.isEmpty())
                    return error("Choose a billboard or a textured model.");
                request["art"] = art;
            }
            auto issue = flow::edit(graph, request, result);
            if (!issue.isEmpty())
                return error(issue);
            if (args.contains("saveAs"))
            {
                if (!result.contains("group") || project_assets::projectId(project).isEmpty())
                    return error("Save a screen group in a shared asset project.");
                if (!args["confirm"].toBool())
                    return error("Set confirm=true to save this group.");
                issue = project_assets::Store(QFileInfo(project).absoluteDir()).save("screenGroup", args["saveAs"].toString().trimmed(), result["group"]);
                if (!issue.isEmpty())
                    return error(issue);
                ++revision;
            }
            result["graph"] = graph;
            result["revision"] = revision;
            result["validation"] = flow::validate(graph);
            return result;
        }
        auto issue = flow::validate(graph);
        if (issue.isEmpty())
            issue = editor->check(graph, false);
        if (!issue.isEmpty())
            return error(issue);
        if (name == "flow.check")
            return {{"valid", true}, {"revision", revision}};
        if (!args["overwrite"].toBool())
            return error("Saving Game Flow requires overwrite=true.");
        issue = writeManifest(project, "flow", graph);
        if (!issue.isEmpty())
            return error(issue);
        editor->reset(project);
        return status();
    }
    if (name == "studio.undo" || name == "studio.redo")
    {
        if (name == "studio.undo" ? !history.canUndo() : !history.canRedo())
            return error("No history entry available for "+name);
        if(auto issue=stepHistory(name=="studio.undo");!issue.isEmpty())return error(issue);
        if (designerPanel->isVisible())
            nodeEditor->prepareDesigner();
        return status();
    }
    const bool level = name == "project.create_level" || name == "project.open_level" || name == "project.set_opening";
    if (name == "scene.open" || name == "project.open" || name == "project.create" ||
        name == "project.from_scene" || name == "project.upgrade" || level)
    {
        const bool fromCurrent = name == "project.from_scene" && project.isEmpty() && !nodeEditor->pending() &&
                                 !nodeEditor->cuts->pending() && !recovered;
        if (isWindowModified() && !fromCurrent)
            return error("Save or undo edits before switching documents.");
        QString manifest, source = target;
        if (level || name == "project.upgrade")
        {
            if (path(root, project).isEmpty())
                return error("Open a workspace project first.");
        }
        if (level)
        {
            manifest = project;
            auto room = args["room"].toString();
            const auto rooms = projectScenes(project);
            if (name == "project.create_level")
            {
                if (path(root, file).isEmpty() || !rooms.contains(relativeProjectScene(project, file)))
                    return error("Open a saved project level first.");
                const bool preview = args["preview"].toBool();
                auto issue = writeLevel(args["name"].toString().trimmed(), args["duplicate"].toBool(), room, preview, args["sourceRoom"].toString(), args["parent"].toString(), args["kind"].toString());
                if (!issue.isEmpty())
                    return error(issue);
                if (preview)
                    return {{"room", room}, {"revision", revision}};
            }
            else if (!rooms.contains(room))
                return error("Choose a room from project.inspect.");
            source = QFileInfo(project).absoluteDir().filePath(room);
        }
        else if (name == "project.from_scene" || name == "project.upgrade")
        {
            QString issue;
            if (name == "project.upgrade")
                issue = project_assets::upgrade(project, target, library, manifest);
            else
            {
                PlayWorld world;
                auto assets = library;
                issue = currentWorld(world, assets);
                if (issue.isEmpty())
                    issue = createProject(target, world, assets, manifest);
            }
            if (!issue.isEmpty())
                return error(issue);
        }
        else if (name == "project.create")
        {
            if (int(args.contains("preset")) + int(args.contains("example")) + int(args.contains("starter")) != 1)
                return error("Choose one project preset or example.");
            const auto key = args.contains("preset") ? "preset" : args.contains("example") ? "example"
                                                                                           : "starter";
            const auto id = args[key].toString();
            const bool preset = args.contains("preset") || (args.contains("starter") && isGamePreset(id));
            auto issue = createGame({preset ? ProjectCatalog::Presets : ProjectCatalog::Examples, id, target, {}}, library, manifest);
            if (!issue.isEmpty())
                return error(issue);
        }
        else if (name == "project.open")
            manifest = target;
        if (!level && !manifest.isEmpty())
        {
            if (!manifest.endsWith(".picoproject", Qt::CaseInsensitive))
                return error("Expected .picoproject");
            auto issue = project_assets::recoverPublish(manifest);
            if (issue.isEmpty()) issue = projectOpeningScene(manifest, source);
            if (!issue.isEmpty())
                return error(issue);
        }
        if (!source.endsWith(".picoscene", Qt::CaseInsensitive) || path(root, source).isEmpty())
            return error("Expected a workspace scene.");
        Scene incoming;
        auto assets = library;
        QString owner;
        auto issue = readSceneFile(source, assets, incoming, &owner);
        if (!issue.isEmpty())
            return error(issue);
        if (!manifest.isEmpty() && !owner.isEmpty() && QFileInfo(owner) != QFileInfo(manifest))
            return error("Level belongs to a different project.");
        if (manifest.isEmpty())
            manifest = owner;
        if (name == "project.set_opening")
        {
            const auto room = relativeProjectScene(project, source);
            issue = king::openingIssue(project, room);
            if (!issue.isEmpty())
                return error(issue);
            if (args["preview"].toBool())
                return {{"openingRoom", room}, {"revision", revision}};
            if (!args["overwrite"].toBool())
                return error("Changing the opening scene requires overwrite=true.");
            issue = writeManifest(project, "openingScene", room);
            if (!issue.isEmpty())
                return error(issue);
            if (QFileInfo(file) == QFileInfo(source))
            {
                nodeEditor->flowEditor->reset(project);
                updateRooms();
                return status();
            }
        }
        if (!manifest.isEmpty() && path(root, manifest).isEmpty())
            return error("Project lies outside the workspace.");
        library = std::move(assets);
        refreshAssets();
        setDocument(std::move(incoming), source, manifest);
        return status();
    }
    if (name == "scene.copy" || (name == "scene.save" && args.contains("path")))
    {
        if (!target.endsWith(".picoscene"))
            return error("Expected .picoscene");
        if (name == "scene.save" && !recovered && (!file.isEmpty() || !project.isEmpty()))
            return error("Use scene.copy for a separate copy.");
        const auto bytes = serialize(scene, library);
        if (bytes.size() > 32 * 1024 * 1024)
            return error("The embedded scene exceeds 32 MiB.");
        auto result = writeNew(target, bytes);
        if (name == "scene.copy" || result.contains("error"))
            return result;
        finishSave(target);
        return status();
    }
    if (name == "scene.save")
    {
        if (recovered)
            return error("Save the recovered scene to a new path.");
        if (file.isEmpty() || path(root, file).isEmpty() || !args["overwrite"].toBool())
            return error("Use scene.copy or confirm overwrite.");
        QString failure;
        if (!save(false,&failure))
            return error(failure.isEmpty() ? "Save failed. Check pending editor drafts." : failure);
        return status();
    }
    if (name == "scene.select")
    {
        int i = scene.objectIndex(QUuid(args["id"].toString()));
        if (i < 0 || !scene.objects[i].selectable())
            return error("Unknown or unavailable prop.");
        QSet<int> hits{i};
        for (auto id : args["also"].toArray())
        {
            int other = scene.objectIndex(QUuid(id.toString()));
            if (other < 0 || !scene.objects[other].selectable())
                return error("Unknown or unavailable prop.");
            hits.insert(other);
        }
        selection = hits;
        showSelection(i, true);
        return status();
    }
    if (name == "prefab.save" || name == "prefab.insert")
    {
        if (!target.endsWith(".picoprefab", Qt::CaseInsensitive))
            return error("Choose a .picoprefab file.");
        if (name == "prefab.save")
        {
            Scene part;
            const auto issue = makePrefab(scene, selection, part);
            if (!issue.isEmpty())
                return error(issue);
            return writeNew(target, serialize(part, library));
        }
        Scene next = scene;
        auto assets = library;
        QSet<int> added;
        auto issue = preparePrefab(target, args["linked"].toBool(), next, assets, added);
        if (!issue.isEmpty())
            return error(issue);
        if (args["preview"].toBool())
        {
            auto proposed = objects(next.objects)["objects"].toArray();
            Arr inserted;
            for (int i = scene.objects.size(); i < next.objects.size(); ++i)
                inserted.append(proposed.at(i));
            return {{"inserted", inserted}, {"revision", revision}};
        }
        applyPrefab(std::move(next), std::move(assets), added);
        return objects(scene.objects);
    }
    if (name == "prefab.update")
    {
        const auto operation = args["operation"].toString();
        Scene draft = scene;
        int count = 0;
        auto issue = prepareLinked(draft, operation, count, args["property"].toString(), target);
        if (!issue.isEmpty())
            return error(issue);
        Arr ids, changes;
        for (int i = 0; i < draft.objects.size(); ++i)
        {
            const auto &o = scene.objects[i];
            if ((operation == "revert" || operation == "unlink") && i != selected)
                continue;
            if (o.prefab.value("source") != scene.objects[selected].prefab.value("source"))
                continue;
            auto id = o.id.toString(QUuid::WithoutBraces);
            ids.append(id);
            changes.append(Obj{{"id", id}, {"overrides", prefabOverrides(o)}, {"after", prefabOverrides(draft.objects[i])}, {"properties", inheritedProps(draft.objects[i], QUuid(draft.objects[i].prefab["source"].toString()))}});
        }
        if (!args["preview"].toBool())
        {
            if (!args["confirm"].toBool())
                return error("Review affected props in preview and set confirm=true.");
            applyLinked(std::move(draft));
        }
        return {{"affected", ids}, {"changes", changes}, {"count", count}, {"revision", revision}};
    }
    if (name == "scene.visibility")
    {
        const QMap<QString, Visibility> options{{"hide", Visibility::Hide}, {"lock", Visibility::Lock}, {"showAll", Visibility::ShowAll}, {"isolate", Visibility::Isolate}, {"unlockAll", Visibility::UnlockAll}};
        auto it = options.constFind(args["operation"].toString());
        if (scene.tiles || it == options.cend())
            return error("Choose a valid 3D visibility operation.");
        if (selection.isEmpty() && *it != Visibility::UnlockAll && *it != Visibility::ShowAll)
            return error("Select objects first.");
        setVisibility(*it);
        return objects(scene.objects);
    }
    if (name == "scene.arrange")
    {
        using C = arrangement::Command;
        const QMap<QString, C> options{{"alignX", C::AlignX}, {"alignY", C::AlignY}, {"alignZ", C::AlignZ}, {"distributeX", C::DistributeX}, {"distributeY", C::DistributeY}, {"distributeZ", C::DistributeZ}, {"transform", C::Transform}};
        auto it = options.constFind(args["operation"].toString());
        if (scene.tiles || it == options.cend())
            return error("Choose a valid 3D arrangement.");
        if (selection.size() < (arrangement::distributes(*it) ? 3 : 2) || !selection.contains(selected) || !allFreeProps())
            return error("Select at least two free props, or three for distribution.");
        auto draft = scene.objects;
        if (*it == C::Transform)
        {
            double pitch = args["pitch"].toDouble(), yaw = args["yaw"].toDouble(), roll = args["roll"].toDouble(), factor = args["factor"].toDouble(1);
            if (std::abs(pitch) > 360 || std::abs(yaw) > 360 || std::abs(roll) > 360 || factor < .01 || factor > 80)
                return error("Use angles within 360 degrees and a scale factor between 0.01 and 80.");
            if (pitch || roll)
                for (int i : selection)
                    if (draft[i].terrain || !library.value(draft[i].asset).billboard.isEmpty())
                        return error("This group only supports yaw.");
            auto issue = arrangement::transform(draft, selection, pitch, yaw, roll, factor);
            if (!issue.isEmpty())
                return error(issue);
        }
        else
            arrangement::lineUp(draft, selection.values(), selected, *it);
        for (int i : selection)
            if (draft[i].terrain && (draft[i].height < 0 || draft[i].height > terrainBaseLimit))
                return error("Terrain base height must stay between 0 and 16.");
        if (args["preview"].toBool())
            return objects(draft);
        auto issue = applyArrangement(*it, std::move(draft));
        if (!issue.isEmpty())
            return error(issue);
        return objects(scene.objects);
    }
    if (name == "scene.place")
    {
        const double x = args["x"].toDouble(), z = args["z"].toDouble();
        if (scene.tiles || std::abs(x) > worldRadius || std::abs(z) > worldRadius ||
            !placeAsset(args["asset"].toString(), QVector3D(x, 0, z)))
            return error("Cannot place that asset here.");
        return status();
    }
    if (name == "scene.apply")
    {
        auto bytes = QJsonDocument(args["document"].toObject()).toJson(QJsonDocument::Compact);
        Scene replacement;
        Library assets = library;
        QString issue;
        if (!deserialize(bytes, assets, replacement, issue))
            return error(issue);
        if (bool(scene.tiles) != bool(replacement.tiles) || bool(scene.arena) != bool(replacement.arena))
            return error("Use a project starter to change game type.");
        if (args["preview"].toBool())
            return {{"valid", true}, {"revision", revision}};
        beforeEdit("MCP scene edit");
        for (auto &o : replacement.objects)
        {
            int old = scene.objectIndex(o.id);
            if (old >= 0)
                o.editor = scene.objects[old].editor;
        }
        library = std::move(assets);
        scene = std::move(replacement);
        selected = -2;
        selection.clear();
        terrainPanel->sync();
        nodeEditor->reload();
        refreshAssets();
        if (tileWorkspace)
            tileWorkspace->refresh();
        else
        {
            edit(true);
            refreshList();
        }
        return status();
    }
    if (name == "project.archive")
    {
        if (args.contains("destination"))
        {
            const auto destination = path(root, args["destination"].toString());
            const bool confirm = args["confirm"].toBool();
            if (destination.isEmpty() || args.contains("recovered") || (confirm && args["preview"].toBool()) ||
                confirm != args.contains("digest"))
                return error("Preview a ZIP and new workspace folder, then confirm with the digest.");
            Obj report;
            const auto issue = project_assets::restoreArchive(target, destination, library, args["digest"].toString(), confirm, report);
            if (!issue.isEmpty())
                return error(issue);
            return report;
        }
        if (args.contains("confirm") || args.contains("digest"))
            return error("Choose a destination for archive recovery.");
        const bool include = args["recovered"].toBool(), preview = args["preview"].toBool();
        if (include && !args.contains("revision"))
            return error("Inspect studio.status for the current revision.");
        if (path(root, project).isEmpty() || !target.endsWith(".zip") || QFileInfo::exists(target))
            return error("Open a workspace project and choose a new ZIP.");
        const auto files = projectScenes(project);
        auto issue = writeProjectArchive(target, files, include, preview);
        if (!issue.isEmpty())
            return error(issue);
        return {{"path", target}, {"revision", revision}, {"rooms", Arr::fromStringList(files)}, {"recoveredRoom", include ? relativeProjectScene(project, file) : QString()}, {"written", !preview}};
    }
    if (name == "build.devices")
    {
        if (!mcpDevice)
            return error("Device access requires --mcp-device.");
        QString issue;
        const auto ports = picoCalcPorts(issue);
        if (!issue.isEmpty())
            return error(issue);
        return {{"ports", Arr::fromStringList(ports)}};
    }
    if (name.startsWith("build."))
    {
        auto assets = library;
        PlayWorld world;
        const bool check = name == "build.check";
        if (check)
            checkRevision = -1;
        lastOutput.clear();
        QStringList report{"Target   " + GameTarget::read(projectInfo(project)).label()};
        auto failed = [&](const QString &issue)
        {
            report << "Build failed" << issue;
            buildLog = report.join('\n');
            return error(issue);
        };
        auto issue = project.isEmpty() ? loadPlayWorld({}, file, scene, file, scene, assets, world) : flow::load(project, file, scene, assets, world, nodeEditor->flowEditor->draft());
        if (!issue.isEmpty())
            return failed(issue);
        report << buildRooms(world, assets);
        if (!project.isEmpty() && !world.rooms.contains(relativeProjectScene(project, file)))
            report << "The current scene is unreachable from the opening scene and will be omitted.";
        const auto warning = largeRoomWarning(world, assets);
        if (!warning.isEmpty())
        {
            if (check || !args["allowLarge"].toBool())
                return failed("Device memory warning\n" + warning);
            report << "Device memory warning" << warning;
        }
        QStringList baked;
        const auto game = buildGame(world, assets, issue, &baked, name == "build.app");
        if (!issue.isEmpty() || game.module.isEmpty())
            return failed(issue.isEmpty() ? "Empty game" : issue);
        const auto app=project.isEmpty()?GamePackage::projectApp(file,{}):projectInfo(project)["appId"].toString();
        if(!GamePackage::validAppId(app))return failed("Invalid app ID. Check Project Settings.");
        if(name!="build.app")report<<game.paths(app);
        report << game.budget;
        if (!baked.isEmpty())
            report << "Textures baked to face colors" << baked;
        report << QString("SD app size   %1 bytes").arg(game.size());
        if (check)
        {
            checkRevision = revision;
            report << "Build check passed" << "Device heap and frame time require testing on hardware.";
            buildLog = report.join('\n');
            return {{"appId",app},{"savePath",game.details(app)["savePath"]},{"sdPath",game.details(app)["sdPath"]},
                    {"dataPath",game.details(app)["dataPath"]},{"checkpointSchema",game.checkpointSchema},
                    {"runtime", Arr::fromStringList(game.budget)}, {"compiled", game.extension == ".mpy"}, {"moduleBytes", game.module.size()}, {"dataBytes", game.data.size()}, {"bytes", game.size()}, {"rooms", world.rooms.size()}, {"entry", world.entry}, {"includedRooms", Arr::fromStringList(world.rooms.keys())}, {"cutsceneSets", Arr::fromStringList(world.sets.keys())}};
        }
        auto base = QFileInfo(project.isEmpty() ? file : project).completeBaseName();
        if (base.isEmpty())
            base = "Untitled";
        if (name == "build.install" || name == "build.play")
        {
            if (!world.target.automatic && world.target.display.id != 3)
                return failed("Select a PicoCalc target first.");
            auto result = game.details(app);
            const auto digest = result["digest"].toString();
            result["installed"] = false;
            result["deviceAccess"] = mcpDevice;
            if (name == "build.play")
            {
                result.remove("installed");
                if (args.contains("route") || args.contains("target") || args.contains("routeDigest") || args.contains("trace"))
                {
                    if (args["target"].toString()=="device" && args["confirm"].toBool() && !mcpDevice)
                        return failed("Device routes require --mcp-device.");
                    const auto problem=project_route::run(this,world,assets,game,app,args,result);
                    if (!problem.isEmpty())return failed(problem);
                    buildLog=result["summary"].toString();
                    return result;
                }
                if (args["confirm"].toBool() && (!mcpDevice || args["port"].toString().isEmpty()))
                    return failed("Device Play requires --mcp-device and a port.");
                const auto problem = testInstalledGame(this, app, game, args, result);
                if (!problem.isEmpty())
                    return failed(problem);
                report << (result["launched"].toBool() ? QString::fromUtf8(QJsonDocument(result["stats"].toObject()).toJson()) : "Device Play preview");
                buildLog = report.join('\n');
                return result;
            }
            if (args["confirm"].toBool())
            {
                const auto port = args["port"].toString();
                if (!mcpDevice || port.isEmpty() || args["digest"].toString() != digest)
                    return failed("Installation requires --mcp-device, port and the current preview digest.");
                InstallRequest request{port, args["approved"].toString(), args["legacyApproved"].toString()};
                const auto installed = installOnPicoCalc(this, app, game, &request);
                if (installed.cancelled || !installed.error.isEmpty())
                {
                    auto failure = failed(installed.cancelled ? "Install cancelled." : installed.error);
                    if (!installed.conflict.isEmpty())
                        failure["conflict"] = installed.conflict;
                    if (!installed.legacy.isEmpty())
                        failure["legacy"] = installed.legacy;
                    return failure;
                }
                report << "Verified on " + installed.device;
                result["installed"] = true;
                result["verified"] = true;
            }
            else
                report << "Install preview";
            buildLog = report.join('\n');
            return result;
        }
        if (name == "build.package" && args.contains("profile"))
        {
            const auto profiles = workspaceTool("build.profile", {}, root)["profiles"].toObject();
            const auto folder = profiles.value(args["profile"].toString()).toString();
            if (args.contains("path") || folder.isEmpty())
                return failed("Choose either a workspace profile or a path.");
            target = studio_mcp::path(root, QDir(folder).filePath(base + ".zip"));
        }
        Obj output;
        if (name == "build.app")
        {
            if (!target.endsWith(".py"))
                return failed("Expected .py");
            auto result = writeNew(target, game.module);
            if (result.contains("error"))
                return failed(result["error"].toString());
            report << "App built";
        }
        else
        {
            if(args["preview"].toBool()) {
                auto preview=game.details(app);
                preview["written"]=false;
                preview["path"]=target;
                buildLog=report.join('\n');
                return preview;
            }
            if (!target.endsWith(".zip") || QFileInfo::exists(target))
                return failed("Choose a new ZIP.");
            const auto &opening = world.rooms.constFind(world.entry).value();
            output = game.details(app);
            output["written"]=true;
            issue = GamePackage::write(target, app, game,
                                       opening.tiles.has_value(), opening.arena.has_value(), packageInfo(project, world), !world.flow.isEmpty());
            if (!issue.isEmpty())
                return failed(issue);
            packageRevision = revision;
            packagePath = target;
            report << "Package ready";
        }
        lastOutput = target;
        report << target;
        buildLog = report.join('\n');
        output["path"] = target;
        output["bytes"] = QFileInfo(target).size();
        return output;
    }
    if (name == "graph.update_node" && (args.contains("cue") || args.contains("dialogue")))
        return error("Edit dialogue and motion cues in an adventure room.");
    if (name == "graph.update_node" && (args.contains("flight") || args.contains("delayMs"))) {
        for(const auto &key:args.keys())
            if(!QStringList{"index","nodeId","revision","flight","delayMs","flightPreview","preview"}.contains(key))
                return error("Edit flight or delayMs separately from other node fields.");
    }
    const bool replacing = (name == "graph.apply" || name == "graph.check") && args.contains("nodes");
    auto graph = replacing ? logic::Graph{} : currentGraph();
    auto previewFlight = [&](Obj &result) -> QString {
        if (!args.contains("flightPreview"))return {};
        if (!scene.tiles || !args["flightPreview"].isObject())return "Choose a tile level and a flightPreview object.";
        Obj frame;
        auto issue=flight_editor::sample(*scene.tiles,graph,rows,args["flightPreview"].toObject(),frame);
        result["flightPreview"]=frame;
        return issue;
    };
    if (name == "graph.list")
    {
        const studio_nodes::Catalog kit(kind);
        const auto &v = kit.vocabulary;
        auto nodes = graphNodes(graph);
        Arr catalog;
        for (const auto &p : studio_nodes::blocks(kind))
        {
            if (!p.triggerKind.isEmpty())
                continue; // Nested variants share one runtime operation.
            const logic::Node n{logic::Type(p.block), p.op};
            Obj block{{"type", types.at(p.block)}, {"op", p.op}, {"label", p.name}, {"hint", p.description}, {"category", p.category}, {"family", logic::audioFamily(p.op)}, {"takesValue", n.takesValue()}};
            if (p.op == "watch")
            {
                block["choices"] = studio_nodes::triggerChoices();
                block["firstActions"] = Arr::fromStringList(kit.actionsFor("watch"));
            }
            else if (n.takesValue())
                block["default"] = studio_nodes::defaultValue(p.op);
            if (p.block == logic::Action && kind == GameKind::Room)
            {
                Arr outcomes;
                for (auto op : {"object", "success", "denied", "contact"})
                    if (logic::allowedOnOutcome(p.op, op))
                        outcomes.append(op);
                block["outcomes"] = outcomes;
            }
            catalog.append(block);
        }
        Obj result{{"objectTriggers", kind == GameKind::Room ? studio_nodes::triggerChoices() : Arr{}}, {"catalog", catalog}, {"revision", revision}, {"nodes", nodes}, {"rules", rows}, {"triggers", Arr::fromStringList(v.triggers)}, {"conditions", Arr::fromStringList(v.tests)}, {"actions", Arr::fromStringList(v.actions)}};
        if (auto issue=previewFlight(result);!issue.isEmpty())return error(issue);
        if (args.contains("search"))
            result["matches"] = studio_nodes::searchRules(scene, graph, args["search"].toString());
        return result;
    }
    if (name == "graph.presets" && !args.contains("nodeId") && !args.contains("index"))
    {
        Arr presets;
        auto entries = studio_nodes::sceneLibrary(kind, project);
        for (const auto &p : entries)
            if (p.available)
            {
                Obj item{{"key", p.key()}, {"name", p.name}, {"category", p.category}, {"description", p.description}};
                if (p.clip())
                {
                    auto n = logic::decode(p.data.toArray()).last();
                    item["clip"] = n.value;
                    item["family"] = logic::valueType(n.op);
                }
                presets.append(item);
            }
        Arr behaviors;
        if (kind != GameKind::Tiles)
            for (const auto &p : studio_nodes::behaviorLibrary(project))
                if (p.available)
                    behaviors.append(Obj{{"key", p.key()}, {"name", p.name}, {"category", p.category}, {"description", p.description}, {"requiresDestination", p.destination}});
        return {{"presets", presets}, {"behaviors", behaviors}, {"revision", revision}};
    }
    Obj details;
    auto resolve = [&](const QString &field)
    {
        const auto id = QUuid(args[field].toString());
        for (int i = 0; i < graph.size(); ++i)
            if (graph.at(i).id == id)
                return i;
        return -1;
    };
    int targetIndex = args["index"].toInt(-1);
    if (args.contains("nodeId"))
    {
        const int byId = resolve("nodeId");
        if (byId < 0 || (args.contains("index") && byId != targetIndex))
            return error("Unknown or conflicting node ID.");
        targetIndex = byId;
    }
    if (name == "graph.presets")
    {
        if (targetIndex < 0 || targetIndex >= graph.size())
            return error("No such node.");
        Arr choices;
        for (const auto &entry : studio_nodes::valueChoices(graph, targetIndex, project, &scene, false))
            choices.append(Obj{{"label", entry.label}, {"value", entry.value}, {"source", entry.source}});
        const auto &n = graph[targetIndex];
        const studio_nodes::WireOptions options(graph, targetIndex, studio_nodes::Catalog(kind));
        auto ids = [&](const QSet<int> &indices)
        {
            Arr result;
            for (int i = 0; i < graph.size(); ++i)
                if (indices.contains(i))
                    result.append(graph[i].id.toString(QUuid::WithoutBraces));
            return result;
        };
        Arr add;
        for (auto type : {logic::Condition, logic::Action, logic::Else})
            if (options.add.contains(type))
                add.append(types[type]);
        Obj wires{{"inputSources", ids(options.inputs)}, {"outputTargets", ids(options.outputs)}, {"valueTargets", ids(options.values)}, {"addTypes", add}, {"linkedActions", Arr::fromStringList(options.linkedActions)}};
        auto operations = [&](const QMap<logic::Type, QStringList> &byType)
        {
            Obj result;
            for (auto it = byType.cbegin(); it != byType.cend(); ++it)
                result[types.at(it.key())] = Arr::fromStringList(it.value());
            return result;
        };
        const auto steps = n.type < logic::Action ? options.addOperations.value(logic::Action)
                                                  : studio_nodes::stepActions(graph, targetIndex, 0, studio_nodes::Catalog(kind));
        wires["stepActions"] = Arr::fromStringList(steps);
        wires["addOperations"] = operations(options.addOperations);
        wires["inputOperations"] = operations(options.inputOperations);
        if (options.inputOperations.value(logic::Trigger).contains("watch"))
            wires["objectTriggers"] = studio_nodes::triggerChoices();
        return {{"revision", revision}, {"type", studio_nodes::choiceType(n.op)}, {"current", n.value}, {"choices", choices}, {"wires", wires}};
    }
    if (name == "hud.inspect")
        return {{"revision", revision}, {"layers", inspectLayers(graph)}};
    if (name == "hud.edit")
    {
        auto issue = editLayers(graph, kind, args["layers"].toArray());
        if (!issue.isEmpty())
            return error(issue);
        details["layers"] = inspectLayers(graph);
    }
    else if (name == "graph.add_step")
    {
        int added = -1;
        const QUuid id(args["objectId"].toString());
        if (args.contains("objectId") && (id.isNull() || scene.objectIndex(id) < 0))
            return error("Choose a valid prop.");
        if (id.isNull() && args.contains("outcome"))
            return error("An outcome needs an objectId.");
        const auto op = args["op"].toString();
        QString issue;
        if (op == "watch" && args.contains("trigger"))
        {
            if (id.isNull() || targetIndex < 0 || targetIndex >= graph.size() || args.contains("value") ||
                args.contains("outcome") || args.contains("delayMs") || args.contains("shareValue"))
                return error("Choose an existing input, objectId and trigger.");
            added = graph.size();
            issue = studio_nodes::wireTrigger(graph, scene, targetIndex, id, args["trigger"].toObject(),
                                              graph[targetIndex].pos - QPointF(222, 0));
            if (issue.isEmpty())
                details["triggerId"] = graph[added].id.toString(QUuid::WithoutBraces);
        }
        else if (args.contains("trigger"))
        {
            if (id.isNull() || args.contains("outcome") || args.contains("delayMs") || args.contains("shareValue") ||
                args.contains("index") || args.contains("nodeId"))
                return error("Choose an objectId and a separate trigger.");
            const int root = graph.size();
            issue = studio_nodes::setTrigger(graph, scene, -1, id, args["trigger"].toObject(), op, args["value"].toString());
            if (issue.isEmpty())
            {
                added = graph.size() - 1;
                details["triggerId"] = graph[root].id.toString(QUuid::WithoutBraces);
            }
        }
        else if (args["shareValue"].toBool())
        {
            if (args.contains("value") || args.contains("delayMs") || args.contains("objectId"))
                return error("A linked action uses its source value and branch.");
            issue = studio_nodes::addLinkedAction(graph, targetIndex, studio_nodes::Catalog(kind), op, added);
        }
        else
        {
            if (targetIndex >= 0 && !studio_nodes::stepActions(graph, targetIndex, args["delayMs"].toInt(), studio_nodes::Catalog(kind)).contains(op))
                return error("Choose an action available for this step.");
            const auto value = studio_nodes::branchStepValue(graph, targetIndex, op, id, args["value"].toString());
            issue = logic::subgraphs::addStep(graph, targetIndex, op, value, args.value("delayMs").toInt(0),
                                              added, id, args["outcome"].toString("success"));
        }
        if (!issue.isEmpty())
            return error(issue);
        details["index"] = added;
    }
    else if (name == "graph.route_result")
    {
        logic::subgraphs::ResultRoute route{args["wrapper"].toString(), args["success"].toString(),
                                            args["denied"].toString(), args["fallback"].toString(), args["cases"].toArray()};
        if (args.contains("cases") ? route.cases.isEmpty() || args.contains("success") || args.contains("denied")
                                   : args.contains("fallback"))
            return error("Use either success and denied or a nonempty cases array and optional fallback.");
        auto issue = logic::subgraphs::routeResult(graph, targetIndex, kind, route);
        if (!issue.isEmpty())
            return error(issue);
        details = {{"wrapper", route.wrapper}, {"index", targetIndex}};
        if (route.cases.isEmpty())
        {
            details["success"] = route.success;
            details["denied"] = route.denied;
        }
        else
        {
            details["cases"] = route.cases;
            details["fallback"] = route.fallback;
        }
    }
    else if (name == "graph.set_parameters")
    {
        if (targetIndex < 0 || targetIndex >= graph.size() || graph.at(targetIndex).op != "function")
            return error("Select a Function entry by nodeId or index.");
        const auto &entry = graph.at(targetIndex);
        QString signature = logic::subgraphs::name(entry);
        QStringList params;
        for (auto value : args["parameters"].toArray())
        {
            auto item = value.toObject();
            auto key = item["name"].toString(), type = item["type"].toString();
            if (!QRegularExpression("^[A-Za-z_][A-Za-z_0-9]{0,19}$").match(key).hasMatch() ||
                (!clip_arg::type(type) && type != "int" && type != "bool" && type != "item"))
                return error("Check the parameter name and type.");
            params << key + ":" + type;
        }
        auto result = args["returnType"].toString(entry.value.section('|', 2));
        if (result.isEmpty())
            result = "int";
        if (!params.isEmpty())
            signature += "|" + params.join(',') + "|" + result;
        auto issue = logic::subgraphs::setSignature(graph, targetIndex, signature);
        if (!issue.isEmpty())
            return error(issue);
        details["index"] = targetIndex;
    }
    else if (name == "graph.set_arguments")
    {
        if (targetIndex < 0 || targetIndex >= graph.size() || graph.at(targetIndex).op != "call")
            return error("Select a Call function node by nodeId or index.");
        auto &call = graph[targetIndex];
        auto fn = logic::subgraphs::name(call);
        int def = logic::subgraphs::entry(graph, fn);
        if (def < 0 || !graph[def].value.contains('|'))
            return error("Select a typed call.");
        auto incoming = args["arguments"].toObject();
        auto values = call.value.section('|', 1, 1).split(',');
        const auto params = graph[def].value.section('|', 1, 1).split(',');
        if (params.size() != values.size())
            return error("Check the function signature.");
        for (int j = 0; j < params.size(); ++j)
        {
            const auto key = params[j].section(':', 0, 0), kind = params[j].section(':', 1);
            if (!incoming.contains(key))
                continue;
            const auto arg = incoming.take(key);
            if (kind == "item" && arg.isObject())
            {
                const auto item = arg.toObject()["item"].toString();
                if (item.isEmpty() || item.contains(',') || item.contains('|'))
                    return error("Choose an item name.");
                values[j] = "item@" + item;
            }
            else if (clip_arg::type(kind) && arg.isObject())
            {
                auto obj = arg.toObject();
                if (obj["family"] != (kind == "music" ? "Music" : "Sound FX") || !obj["clip"].isString())
                    return error("Expected a matching family and clip for " + key);
                const auto clip = obj["clip"].toString();
                if (clip.contains('@') || clip.contains('.') || !clip.contains('|'))
                    return error("Invalid clip.");
                values[j] = clip_arg::literal(kind, clip);
            }
            else if (arg.isString() && !arg.toString().contains(QRegularExpression("[@|,]")))
                values[j] = arg.toString();
            else if (arg.isDouble() && arg.toDouble() == arg.toInt())
                values[j] = QString::number(arg.toInt());
            else if (arg.isBool() && kind == "bool")
                values[j] = arg.toBool() ? "1" : "0";
            else
                return error("Use a clip object, integer or expression for " + key);
        }
        if (!incoming.isEmpty())
            return error("Unknown parameter " + incoming.keys().first());
        call.value = fn + "|" + values.join(',') + "|" + args["resultCounter"].toString(call.value.section('|', 2));
        details["index"] = targetIndex;
    }
    else if (name == "graph.insert_preset")
    {
        auto presets = studio_nodes::sceneLibrary(kind, project);
        auto it = std::find_if(presets.cbegin(), presets.cend(), [&](const auto &p)
                               { return p.available && p.key() == args["key"].toString(); });
        if (it == presets.cend())
            return error("Unknown preset. See graph.presets.");
        auto part = logic::decode(it->data.toArray());
        if (part.isEmpty())
            return error("Cannot read the preset.");
        const int base = graph.size();
        studio_nodes::appendGroup(graph, std::move(part), it->name, {}, kind);
        details["firstIndex"] = base;
    }
    else if (name == "graph.place_clip")
    {
        auto family = args["family"].toString();
        if (family != "Music" && family != "Sound FX")
            return error("Use Music or Sound FX.");
        int target = targetIndex;
        QPointF point(args["x"].toDouble(444), args["y"].toDouble());
        if (std::abs(point.x()) > 9999000 || std::abs(point.y()) > 9000000)
            return error("Position outside graph.");
        auto issue = logic::placeClip(graph, kind, args["clip"].toString(), family == "Sound FX", target, point);
        if (!issue.isEmpty())
            return error(issue);
        details["index"] = target;
    }
    else if (name == "graph.append")
    {
        auto issue = readGraph(args["nodes"].toArray(), graph, scene, true);
        if (!issue.isEmpty())
            return error(issue);
    }
    else if (name == "graph.reorder")
    {
        auto direction = args["direction"].toString();
        const int a = targetIndex;
        const int b = logic::nextAction(graph, a, direction == "earlier" ? -1 : direction == "later" ? 1
                                                                                                     : 0);
        if (b < 0)
            return error("Choose an action with an earlier or later neighbor.");
        logic::swapActions(graph, a, b);
        details["index"] = b;
    }
    else if (name == "graph.split_branches")
    {
        QString yes, no;
        auto issue = logic::subgraphs::splitBranches(graph, targetIndex, yes, no);
        if (!issue.isEmpty())
            return error(issue);
        details["onTrue"] = yes;
        details["onFalse"] = no;
    }
    else if (name == "graph.extract" || name == "graph.remove" || name == "graph.duplicate" || name == "graph.rename" || name == "graph.save_group")
    {
        const QString fn = args["name"].toString();
        if ((name == "graph.extract" || name == "graph.rename") && (!QRegularExpression("^[A-Za-z_][A-Za-z0-9_]{0,19}$").match(fn).hasMatch() || logic::subgraphs::reserved(graph).contains(fn)))
            return error("Use a new valid subgraph name.");
        QSet<int> indices;
        if (args.contains("nodeIds") && args.contains("indices"))
            return error("Choose nodeIds or indices.");
        if (args.contains("nodeIds"))
        {
            QHash<QUuid, int> ids;
            for (int i = 0; i < graph.size(); ++i)
                ids.insert(graph.at(i).id, i);
            for (auto v : args["nodeIds"].toArray())
            {
                int i = ids.value(QUuid(v.toString()), -1);
                if (i < 0)
                    return error("Unknown node ID.");
                indices.insert(i);
            }
        }
        for (auto v : args["indices"].toArray())
        {
            int i = v.toInt(-1);
            if (i < 0 || i >= graph.size())
                return error("Invalid node index.");
            indices.insert(i);
        }
        if (name != "graph.rename" && indices.isEmpty())
            return error("Choose nodes by nodeIds or indices.");
        if (name == "graph.save_group")
        {
            if (project_assets::projectId(project).isEmpty() || path(root, project).isEmpty())
                return error("Open a workspace project with shared assets first.");
            if (fn.isEmpty() || fn != fn.trimmed() || fn.size() > 48 || studio_nodes::builtinName(fn, false))
                return error("Choose a unique group name of up to 48 characters.");
            project_assets::Store store(QFileInfo(project).absoluteDir());
            if (args["preview"].toBool())
            {
                const auto issue = store.checkGroupName(fn);
                if (!issue.isEmpty())
                    return error(issue);
            }
            const auto part = logic::subgraphs::groupRules(graph, indices, kind);
            if (part.isEmpty())
                return error("Select a connected rule to save.");
            auto issue = logic::compile(part, kind, rows);
            if (!issue.isEmpty())
                return error(issue);
            if (!args["preview"].toBool())
            {
                if (!args["confirm"].toBool())
                    return error("Set confirm=true to save this group.");
                issue = store.save("group", fn, logic::encode(part));
                if (!issue.isEmpty())
                    return error(issue);
                ++revision;
                nodeEditor->refreshLibrary();
            }
            return {{"key", "scene/project/" + fn}, {"nodes", graphNodes(part)}, {"rules", rows}, {"revision", revision}};
        }
        if (name == "graph.extract")
        {
            auto issue = logic::subgraphs::extractionIssue(graph, indices);
            if (!issue.isEmpty())
                return error(issue);
            int call;
            graph = logic::subgraphs::extract(graph, indices, fn, call);
            details["index"] = call;
        }
        else if (name == "graph.remove")
        {
            auto issue = studio_nodes::removalPlan(graph, indices, args["scope"].toString("node"));
            if (!issue.isEmpty())
                return error(issue);
            QJsonArray removed;
            for (int i = 0; i < graph.size(); ++i)
                if (indices.contains(i))
                    removed.append(graph[i].id.toString(QUuid::WithoutBraces));
            details["removedNodeIds"] = removed;
            studio_nodes::removeNodes(graph, indices);
        }
        else if (name == "graph.duplicate")
        {
            details["firstIndex"] = int(graph.size());
            studio_nodes::duplicateNodes(graph, indices);
        }
        else
        {
            auto current = args["current"].toString();
            if (logic::subgraphs::entry(graph, current) < 0)
                return error("Unknown subgraph.");
            logic::subgraphs::rename(graph, current, fn);
        }
    }
    else if (name.startsWith("audio."))
    {
        const bool fx = name.startsWith("audio.fx.");
        const auto clip = args["clip"].toString();
        if (args.contains("trigger") && args["trigger"].toString().isEmpty())
            return error("Choose a trigger.");
        const bool edit = name.endsWith(".edit");
        if (edit && targetIndex >= 0)
        {
            const auto &node = graph[targetIndex];
            if (!(fx ? logic::effectClip(node.op) : logic::musicClip(node.op)) || node.value.startsWith("arg."))
                return error("Choose a literal clip in the same family.");
            if (!args.contains("clip"))
            {
                if (args.contains("source") || args.contains("saveScene"))
                    return error("Supply a clip to update.");
                return {{"revision", revision}, {"clip", node.value}, {"clipId", project_assets::linkedClip(file, node.id.toString())}, {"source", audio->sourceFor(node.value, fx)}};
            }
            if (!args.contains("revision"))
                return error("Supply nodeId and revision together.");
            logic::assignValue(graph, targetIndex, clip);
            details["index"] = targetIndex;
        }
        else
        {
            if (edit && (args.contains("revision") || args.contains("preview") || args.contains("source") || args.contains("saveScene")))
                return error("Supply nodeId and revision together.");
            if (fx && args["once"].toBool())
                return error("Use once for Music only.");
            int dest = -1;
            const auto trigger = args["trigger"].toString(fx ? (kind == GameKind::Arena ? "hit" : "pickup") : "start");
            const int before = graph.size();
            auto issue = edit ? logic::placeClip(graph, kind, clip, fx, dest, logic::nextClipPosition(graph), trigger) : logic::setClip(graph, kind, clip, fx, trigger, args["once"].toBool(), args["replace"].toBool(), dest);
            details["replaced"] = dest >= 0 && dest < before;
            if (!issue.isEmpty())
                return error(issue);
            if (edit)
            {
                audio->openTrack({clip, fx});
                audioPanel->open();
                return status();
            }
            details["index"] = dest;
        }
        if (!audio_studio::audible(clip))
            return error("Add a note before using this track.");
        if (args["saveScene"].toBool() && (recovered || path(root, file).isEmpty()))
            return error("Save to a workspace scene first.");
        if (args.contains("source") && args["source"].toObject().isEmpty())
            return error("Supply the MIDI source and conversion settings.");
    }
    else if (name == "graph.update_node" &&
             (args.contains("grid") || args.contains("indices") || args.contains("x") || args.contains("y")))
    {
        QVector<QPointF> positions;
        for (const auto &node : graph)
            positions.append(node.pos);
        QMap<int, QPointF> moves;
        auto issue = studio_nodes::planMove(args, targetIndex, positions, moves);
        if (!issue.isEmpty())
            return error(issue);
        for (auto it = moves.begin(); it != moves.end(); ++it)
            graph[it.key()].pos = it.value();
        details["index"] = targetIndex;
    }
    else if (name == "graph.update_node" && args.contains("trigger"))
    {
        if (targetIndex < 0 || targetIndex >= graph.size())
            return error("Choose an object trigger.");
        for (auto it = args.begin(); it != args.end(); ++it)
            if (!QStringList{"index", "nodeId", "revision", "trigger", "preview"}.contains(it.key()))
                return error("Change the trigger separately.");
        const auto settings = args["trigger"].toObject();
        const auto owner = settings.value("objectId").toString(graph[targetIndex].value.section('|', 0, 0));
        auto issue = studio_nodes::setTrigger(graph, scene, targetIndex, QUuid(owner), settings);
        if (!issue.isEmpty())
            return error(issue);
        details["index"] = targetIndex;
        details["trigger"] = prop_trigger::Spec::read(graph[targetIndex].value).json();
    }
    else if (name == "graph.update_node" && (args.contains("code") || args.contains("codeScope") || args.contains("resetCode")))
    {
        for (auto key : {"choice", "value", "op", "note", "stepMs", "shareFrom", "shareFromId", "input", "inputId", "sequence", "track", "insertKeyMs"})
            if (args.contains(key))
                return error("Edit code separately from other node properties.");
        const auto scope = args.value("codeScope").toString("node");
        const auto body = args["code"].toString();
        if ((scope != "node" && scope != "level") || (args["resetCode"].toBool() ? args.contains("code") : body.trimmed().isEmpty()))
            return error("Choose node or level, and supply code or resetCode=true.");
        auto issue = logic::node_code::change(graph, targetIndex, scope == "level", body, kind);
        if (!issue.isEmpty())
            return error(issue);
        details["index"] = targetIndex;
        Arr affected;
        for (const auto &n : graph)
            if (scope == "node" ? n.id == graph[targetIndex].id : n.code.isEmpty() && n.definitionKey() == graph[targetIndex].definitionKey())
                affected.append(n.id.toString(QUuid::WithoutBraces));
        details["affectedNodeIds"] = affected;
    }
    else if (name == "graph.update_node" || name == "graph.open_editor")
    {
        int i = targetIndex;
        if (i < 0 || i >= graph.size())
            return error("No such node.");
        if (name == "graph.open_editor")
        {
            if (args["editCode"].toBool() && args["preview"].toBool())
            {
                const auto &node = graph.at(i);
                const auto source = graph.source(node);
                return {{"revision", revision}, {"nodeId", node.id.toString(QUuid::WithoutBraces)},
                        {"source", source.isEmpty() ? studio_nodes::nodeSource(node) : source},
                        {"location", studio_nodes::codeLocation(graph, i)},
                        {"rulePreview", studio_nodes::rulePreview(graph, i)},
                        {"choices", studio_nodes::codeChoices(graph, i, kind)}};
            }
            QTimer::singleShot(0, this, [this, i, expected = revision, code = args["editCode"].toBool()]
                               {
                if(revision==expected && !nodeEditor->pending()) {
                    nodePanel->open();
                    nodeEditor->openNodeEditor(i,code);
                } });
            return {{"queued", true}};
        }
        auto &node = graph[i];
        if (args.contains("choice"))
        {
            for (const auto key : {"value", "op", "stepMs", "shareFrom", "shareFromId", "input", "inputId"})
                if (args.contains(key))
                    return error("Choose a named value separately from changing the operation or connection.");
            const auto options = studio_nodes::valueChoices(graph, i, project, &scene, false);
            auto match = std::find_if(options.begin(), options.end(), [&](const auto &v)
                                      { return v.label == args["choice"].toString(); });
            if (match == options.end())
                return error("Choose a matching label from graph.presets for this node.");
            studio_nodes::chooseValue(graph, i, match->value);
        }
        if (args.contains("note"))
        {
            node.note = args["note"].toString();
            if (node.note.size() > 240)
                return error("Use up to 240 characters for a node note.");
        }
        auto op = args["op"].toString(node.op);
        if (logic::valueType(node.op) != logic::valueType(op))
            node.sharedValue = {};
        node.op = op;
        if (args.contains("shareFrom") || args.contains("shareFromId"))
        {
            int from = args["shareFrom"].toInt(-1);
            if (args.contains("shareFromId"))
            {
                int id = resolve("shareFromId");
                if (id < 0 || (args.contains("shareFrom") && from != id))
                    return error("Unknown or conflicting shared node ID.");
                from = id;
            }
            auto problem = logic::shareValue(graph, i, from);
            if (!problem.isEmpty())
                return error(problem);
        }
        if (args.contains("insertKeyMs") || args.contains("track"))
        {
            if (op != "cutscene" || !args.contains("insertKeyMs") || args.contains("sequence") || args.contains("value") || args.contains("choice"))
                return error("Use insertKeyMs and an optional track on a Play cutscene node.");
            auto data = cutscene::read(node.value);
            cutscene::Timeline timeline;
            auto issue = timeline.load(data);
            int clip = -1, key = -1, duration = data["duration"].toInt();
            auto before = timeline.save(data["name"].toString(), duration);
            if (issue.isEmpty())
                issue = timeline.insertKey(scene, args["insertKeyMs"].toInt(-1), duration, args["track"].toString("camera"), clip, key);
            if (!issue.isEmpty())
                return error(issue);
            if (timeline.save(data["name"].toString(), duration) != before)
            {
                issue = cutscene::update(scene, graph, i, timeline.save(data["name"].toString(), duration));
                if (!issue.isEmpty())
                    return error(issue);
            }
            details["sequence"] = cutscene::read(node.value);
            details["clip"] = clip;
            details["key"] = key;
        }
        if (args.contains("sequence"))
        {
            if (op != "cutscene" || args.contains("value") || args.contains("choice"))
                return error("Use sequence alone on a Play cutscene node.");
            auto issue = cutscene::update(scene, graph, i, args["sequence"].toObject());
            if (!issue.isEmpty())
                return error(issue);
            details["sequence"] = cutscene::read(node.value);
        }
        if(args.contains("projectile")) {
            if(node.op!="projectile" || args.contains("value") || args.contains("choice"))
                return error("Patch projectile separately on a Fire projectile node.");
            if(auto issue=tile_projectile::patch(node.value,args["projectile"]);!issue.isEmpty())return error(issue);
            details["projectile"]=tile_projectile::fields(node.value);
        }
        if (args.contains("flight") || args.contains("delayMs")) {
            if(auto issue=flight_editor::patch(node.op,node.value,args);!issue.isEmpty())return error(issue);
            details[node.op=="flight"?"flight":"delayMs"]=node.op=="flight" ?
                QJsonValue(flight_editor::fields(node.value)) : QJsonValue(node.value.section('=',1).toInt());
        }
        node.value = args["value"].toString(node.value);
        node.input = args["input"].toInt(node.input);
        if (args.contains("inputId"))
        {
            int id = resolve("inputId");
            if (id < 0 || (args.contains("input") && node.input != id))
                return error("Unknown or conflicting input ID.");
            node.input = id;
        }
        details["index"] = i;
        if (node.input < (node.type == logic::Trigger ? -1 : 0) || node.input >= graph.size() ||
            (node.type == logic::Trigger && node.input != -1))
            return error("Invalid connection.");
        if (args.contains("stepMs"))
        {
            auto parts = node.value.split('|');
            if (parts.size() != 3 || !(logic::musicClip(node.op) || logic::effectClip(node.op)))
                return error("Expected an audio clip.");
            parts[1] = QString::number(args["stepMs"].toInt());
            node.value = parts.join('|');
        }
        logic::assignValue(graph, i, node.value);
    }
    else if (args.contains("nodes"))
    {
        auto issue = readGraph(args["nodes"].toArray(), graph, scene);
        if (!issue.isEmpty())
            return error(issue);
    }
    if (graph.size() > 4096)
        return error("Too many nodes.");
    int index = -1;
    auto issue = logic::compile(graph, kind, rows, &index);
    if (issue.isEmpty())
        issue = scene.checkTargets(rows);
    if (issue.isEmpty())
    {
        auto assets = library;
        QMap<QString, Scene> sets;
        issue = loadCutsceneSets(project, relativeProjectScene(project, file), rows, assets, sets);
    }
    if (!issue.isEmpty())
        return {{"error", issue}, {"index", index}};
    if(auto errorText=previewFlight(details);!errorText.isEmpty())return error(errorText);
    if (details.contains("index"))
        details["nodeId"] = graph[details["index"].toInt()].id.toString(QUuid::WithoutBraces);
    if (name != "graph.check")
    {
        issue = project_assets::retainClipLinks(project, file, logic::encode(graph));
        if (!issue.isEmpty())
            return error(issue);
    }
    if (name.startsWith("audio.") && args.contains("source"))
    {
        if (nodeEditor->designerPending() || (!project.isEmpty() && path(root, project).isEmpty()))
            return error("Choose a workspace project and finish UI Designer first.");
        issue = audio->storeSource(project, args["clip"].toString(), name.startsWith("audio.fx."),
                                   args["source"].toObject(), args["preview"].toBool());
        if (!issue.isEmpty())
            return error(issue);
        details["editable"] = true;
    }
    if (name == "graph.check" || args["preview"].toBool())
    {
        details["valid"] = true;
        details["revision"] = revision;
        details["issues"] = diagnostics(studio_checks::graphIssues(graph, scene, &rows));
        details["rules"] = rows;
        if (args["preview"].toBool())
            details["nodes"] = graphNodes(graph);
        return details;
    }
    if (nodeEditor->designerPending())
        return error("Use layers or Cancel in UI Designer before changing scene rules.");
    commitGameplay(rows, logic::encode(graph), scene.arena);
    if (details.value("editable").toBool() && project_assets::projectId(project).isEmpty())
        scene.audioSources[project_assets::audioKey(args["clip"].toString(), name.startsWith("audio.fx."))] = args["source"];
    nodeEditor->reload();
    if (designerPanel->isVisible())
        nodeEditor->prepareDesigner();
    QString saveIssue;
    if (name.startsWith("audio.") && args["saveScene"].toBool() && !save(false,&saveIssue))
        return error("Audio applied but unsaved. Retry Save or Undo. "+saveIssue);
    auto result = status();
    for (auto it = details.begin(); it != details.end(); ++it)
        result[it.key()] = it.value();
    return result;
}
