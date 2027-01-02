#pragma once
#include "gameplay.hpp"
#include "cutscene.hpp"
#include <QHash>
#include <QJsonObject>
#include <QJsonDocument>
#include <QPointF>
#include <QVector>
#include <cmath>

namespace logic
{
    enum Type
    {
        Trigger,
        Condition,
        Action,
        Else
    };

    struct Node
    {
        Type type;
        QString op, value;
        QPointF pos;
        int input = -1;
        int group = 0;
        QString name;
        QString join = "AND";
        QUuid sharedValue;              // Editor only. Compile shared inputs to ordinary rule operands.
        QUuid id = QUuid::createUuid(); // Scene-local identity, independent of execution order.
        QString note;
        QString code; // Local override. Shared definitions belong to the level graph.
        QString definitionKey() const { return QString::number(type == Else ? Action : type) + ":" + op; }
        bool takesValue() const
        {
            return namedTrigger(op) || op == "prompt" || (type != Trigger && needsValue(op));
        }
    };

    // One incoming wire per node. A trigger or condition can feed several actions.
    // Action order in this list, independent of geometry, is the runtime rule order.
    struct Graph : QVector<Node>
    {
        using QVector<Node>::QVector;
        QMap<QString, QString> definitions;
        QString source(const Node &n) const
        {
            return !n.code.isEmpty() || definitions.isEmpty() ? n.code : definitions.value(n.definitionKey());
        }
        void clear()
        {
            QVector<Node>::clear();
            definitions.clear();
        }
    };
    namespace node_code
    {
        QString original(const Node &node);
        QString change(Graph &graph, int index, bool shared, const QString &source, GameKind kind);
        QString compile(const Graph &graph, GameKind kind, QJsonArray &rows, int *problem);
    }

    inline bool accepts(Type from, Type to)
    {
        return (from == Trigger && (to == Condition || to == Action)) ||
               (from == Condition && (to == Condition || to == Action || to == Else));
    }

    inline QString requiredTrigger(const QString &op)
    {
        if (op == "attach" || op == "remember" || op == "stream" || op == "budget")
            return "start";
        if (op == "return")
            return "function";
        if (op == "allow")
            return "object";
        return {};
    }
    inline bool allowedOnOutcome(const QString &op, const QString &outcome)
    {
        const auto required = requiredTrigger(op);
        return outcome.isEmpty() || required.isEmpty() || required == outcome;
    }
    inline bool musicClip(const QString &op) { return op == "music" || op == "queueMusic" || op == "musicOnce"; }
    inline bool effectClip(const QString &op) { return op == "sound" || op == "soundIdle"; }
    inline QString audioFamily(const QString &op)
    {
        if (musicClip(op) || op == "stopMusic" || op == "resumeMusic" || op == "pauseMusic")
            return "Music";
        if (effectClip(op) || op == "stopSound" || op == "chime")
            return "Sound FX";
        return {};
    }

    inline bool movementParameter(const Node &node)
    {
        const auto &op = node.op;
        return node.type == Action && node.sharedValue.isNull() && !node.value.startsWith("arg.") &&
               (op == "jump" || op == "gravity" || op == "friction" || op == "velocity" || op == "acceleration");
    }

    inline QString designerLabel(const Node &node)
    {
        if (movementParameter(node))
            return "Share movement…";
        if (node.op == "watch")
            return "Edit object trigger…";
        const auto &op = node.op;
        if (!clip_arg::kind(op).isEmpty() && node.value.startsWith("arg."))
            return "Choose caller…";
        static const QHash<QString, QString> labels{
            {"pressed", "Open Input Manager"}, {"held", "Open Input Manager"}, {"released", "Open Input Manager"}, {"hud", "Open UI Designer"}, {"panel", "Open UI Designer"}, {"function", "Function parameters"}, {"call", "Call arguments"}, {"invoke", "Edit function"}, {"box", "Collision box"}, {"lob", "Edit lob"}, {"timeline", "Edit timeline"}, {"flight", "Edit flight…"}, {"cameraPath", "Edit timeline"}, {"cutscene", "Edit cutscene"}, {"route", "Edit waypoints"}, {"guard", "Guard patrol"}, {"machine", "Edit states"}};
        return musicClip(op) || effectClip(op) ? QString("Open Audio Studio") : labels.value(op);
    }

    // Shared inputs are typed and local to one scene. Sharing never merges
    // execution flow, so a change in canvas position cannot reorder actions.
    inline QString valueType(const QString &op)
    {
        if (op == "cutscene")
            return "Cutscene";
        if (musicClip(op))
            return "Music";
        if (effectClip(op))
            return "Sound FX";
        if (op == "flag" || op == "setFlag" || op == "clearFlag")
            return "Flag";
        if (op == "health" || op == "healthBelow" || op == "recover" || op == "hurtPlayer" ||
            op == "score" || op == "shield" || op == "heal")
            return "Integer";
        if (interactionTrigger(op) || op == "contact" || (objectAction(op) && !actorAction(op)))
            return "Object";
        if (op == "has" || op == "lacks" || op == "give" || op == "take")
            return "Item";
        if (op == "signal" || op == "emit")
            return "Signal";
        return {};
    }
    // The editor and play.inspect report the same runtime values. Compare
    // complete clips because two different arrangements can share a name.
    inline QString liveValue(const Node &n, const PlayState &s, const QUuid &owner = {})
    {
        const auto &op = n.op;
        if ((musicClip(op) || effectClip(op)) && n.value.startsWith("arg."))
            return n.value;
        if (musicClip(op))
        {
            if (op == "queueMusic" && !s.queuedMusic.isEmpty() && n.value == s.queuedMusic)
                return "Queued";
            if (s.music.isEmpty() || s.music != n.value)
                return "Idle";
            if (s.musicPaused)
                return "Paused";
            return s.musicOnce ? "Playing once" : "Looping";
        }
        if (effectClip(op))
        {
            if (s.effectLeft <= 0 || s.effect != n.value)
                return "Idle";
            return QString::number(s.effectLeft) + " ms left";
        }
        if (op == "musicPlaying")
            return !s.music.isEmpty() && !s.musicPaused ? "Yes" : "No";
        if (op == "fxPlaying")
            return s.effectLeft > 0 ? "Yes" : "No";
        if (op == "flag" || op == "setFlag" || op == "clearFlag")
            return s.flags.contains(n.value) ? "Set" : "Clear";
        if (op == "timer" || op == "after" || op == "every" || op == "cancel" || op == "running" || op == "cooldown")
        {
            auto it = s.timers.constFind(s.activeTimer(n.value.section('=', 0, 0), owner));
            if (it == s.timers.cend())
                return "Stopped";
            return QString::number(it->remaining) + " ms left";
        }
        QString key;
        if (op == "set" || op == "add" || op == "calc" || op == "equals" || op == "below" || op == "atleast")
            key = n.value.section('=', 0, 0);
        if (op == "call")
            key = n.value.section('|', 2);
        if (op == "once")
            key = n.value;
        if (key.isEmpty())
            return {};
        const auto display = key.left(12);
        if (key.startsWith("self.") && !owner.isNull())
            key = "@" + owner.toString(QUuid::WithoutBraces) + "." + key.mid(5);
        if (!s.counters.contains(key))
            return {};
        return display + " = " + QString::number(s.counters.value(key));
    }
    inline bool compatibleValue(const Node &a, const Node &b)
    {
        auto type = valueType(a.op);
        return !type.isEmpty() && type == valueType(b.op);
    }
    // Playback location belongs to the action. The timeline is shared.
    inline QString linkedValue(const Node &target, const QString &value)
    {
        if (target.op != "cutscene")
            return value;
        auto sequence = cutscene::read(value);
        sequence["setRoom"] = cutscene::read(target.value).value("setRoom");
        return cutscene::write(sequence);
    }
    inline void assignValue(Graph &g, int index, QString value)
    {
        const auto id = g[index].sharedValue;
        if (id.isNull())
            g[index].value = value;
        else
            for (int i = 0; i < g.size(); ++i)
                if (g[i].sharedValue == id)
                    g[i].value = i == index ? value : linkedValue(g[i], value);
    }
    inline QString shareValue(Graph &g, int target, int source)
    {
        if (target < 0 || target >= g.size() || source < -1 || source >= g.size() || source == target)
            return "Choose two different nodes.";
        if (source < 0)
        {
            auto &node = g[target];
            if (node.op == "cutscene" && !node.sharedValue.isNull())
            {
                // Detaching the timeline must also stop its source keys propagating.
                auto data = cutscene::read(node.value);
                const auto prior = data["sources"].toObject();
                if (!prior.isEmpty())
                {
                    QJsonObject library;
                    QMap<QString, QString> ids;
                    for (auto it = prior.begin(); it != prior.end(); ++it)
                    {
                        const auto id = QUuid::createUuid().toString(QUuid::WithoutBraces);
                        ids[it.key()] = id;
                        library[id] = it.value();
                    }
                    auto clips = data["clips"].toArray();
                    for (int i = 0; i < clips.size(); ++i)
                    {
                        auto clip = clips.at(i).toObject();
                        clip["source"] = ids.value(clip["source"].toString());
                        clips[i] = clip;
                    }
                    data["sources"] = library;
                    data["clips"] = clips;
                    node.value = cutscene::write(data);
                }
            }
            node.sharedValue = {};
            return {};
        }
        auto &from = g[source];
        if (!compatibleValue(from, g[target]))
            return "Choose a matching value type.";
        if (from.value.isEmpty())
            return "Set the source value before sharing it.";
        if (from.sharedValue.isNull())
            from.sharedValue = QUuid::createUuid();
        g[target].sharedValue = from.sharedValue;
        g[target].value = linkedValue(g[target], from.value);
        return {};
    }
    inline void isolateValues(Graph &part)
    {
        QHash<QUuid, QUuid> replacements;
        for (auto &n : part)
        {
            n.id = QUuid::createUuid();
            if (n.sharedValue.isNull())
                continue;
            auto &id = replacements[n.sharedValue];
            if (id.isNull())
                id = QUuid::createUuid();
            n.sharedValue = id;
        }
    }

    inline QString caption(const QString &op)
    {
        static const QHash<QString, QString> labels{
            {"musicCue", "Music marker reached"},
            {"fxInterrupted", "Sound FX interrupted"},
            {"fxSkipped", "Sound FX skipped"},
            {"queueMusic", "Queue music"},
            {"musicMarker", "Set music marker"},
            {"fadeIn", "Fade music in"},
            {"fadeOut", "Fade music out"},
            {"keepMusic", "Keep music across rooms"},
            {"fxPriority", "Sound FX priority"},
            {"fxCooldown", "Sound FX cooldown"},
            {"fxRepeat", "Sound FX repeat"},
            {"musicEnd", "Music finished"},
            {"fxEnd", "Sound FX finished"},
            {"musicBeat", "Music beat"},
            {"musicBar", "Music bar"},
            {"musicPlaying", "Music playing"},
            {"fxPlaying", "Sound FX playing"},
            {"musicOnce", "Play music once"},
            {"pauseMusic", "Pause music"},
            {"resumeMusic", "Resume music"},
            {"stopSound", "Stop sound FX"},
            {"soundIdle", "Play if quiet"},
            {"fire", "Fire weapon"},
            {"reload", "Reload weapon"},
            {"miss", "Shot missed"},
            {"rivalHit", "Hit named rival"},
            {"rivalOut", "Defeat named rival"},
            {"strike", "Damage enemy"},
            {"trackQuest", "Track quest"},
            {"revisit", "Room revisited"},
            {"remember", "Remember room"},
            {"guard", "Watch for player"},
            {"quest", "Advance quest"},
            {"stage", "Quest stage is"},
            {"lob", "Lob projectile"},
            {"attach", "Attach prop"},
            {"timeline", "Animate prop"},
            {"cameraPath", "Camera timeline"},
            {"cutscene", "Play cutscene"},
            {"machine", "State machine"},
            {"notify", "Send state event"},
            {"invoke", "Run prop function"},
            {"inState", "Prop state is"},
            {"box", "Collision box"},
            {"body", "Player physics"},
            {"leap", "Jump in 3D"},
            {"avatar", "Player model"},
            {"rig", "3D camera"},
            {"particles", "Particles"},
            {"panel", "Open panel"},
            {"lowPower", "Low power mode"},
            {"setSetting", "Set game setting"},
            {"getSetting", "Read game setting"},
            {"deleteSetting", "Reset game setting"},
            {"deleteSave", "Delete save"},
            {"profile", "Performance profiler"},
            {"return", "Return value"},
            {"function", "Function entry"},
            {"call", "Call function"},
            {"cooldown", "Cooldown ready"},
            {"bind", "Bind control"},
            {"pressed", "Input pressed"},
            {"held", "Input held"},
            {"released", "Input released"},
            {"compare", "Compare expressions"},
            {"calc", "Calculate variable"},
            {"gravity", "Set gravity"},
            {"jump", "Jump"},
            {"retryPost", "Place checkpoint post"},
            {"travelPercent", "Ground and patrol speed"},
            {"stomp", "Enable enemy stomps"},
            {"stun", "Stun nearby enemies"},
            {"projectile", "Fire projectile"},
            {"velocity", "Set velocity"},
            {"acceleration", "Set acceleration"},
            {"friction", "Set friction"},
            {"cameraFollow", "Camera follow"},
            {"zoom", "Camera zoom"},
            {"parallax", "Background scroll and rain"},
            {"shake", "Camera shake"},
            {"flight", "Fly formation"},
            {"pan", "Camera pan"},
            {"animation", "Animation state"},
            {"pose", "Play state"},
            {"navigate", "Find path to player"},
            {"route", "Waypoint patrol"},
            {"move", "Move prop"},
            {"rotate", "Rotate prop"},
            {"patrol", "Patrol"},
            {"follow", "Follow player"},
            {"wander", "Wander"},
            {"chase", "Chase player"},
            {"flee", "Flee player"},
            {"idle", "Idle"},
            {"spawn", "Spawn prop"},
            {"duplicate", "Duplicate prop"},
            {"destroy", "Destroy prop"},
            {"watch", "Object trigger"},
            {"contact", "Player contact"},
            {"collision", "Props collide"},
            {"stream", "Stream scenery"},
            {"budget", "Device budget"},
            {"health", "Set max health"},
            {"hurtPlayer", "Damage player"},
            {"recover", "Heal player"},
            {"healthBelow", "Health below"},
            {"death", "Player dies"},
            {"hurt", "Player hurt"},
            {"healed", "Player healed"},
            {"hud", "HUD element"},
            {"clearHud", "Remove HUD element"},
            {"sound", "Play sound"},
            {"music", "Loop music"},
            {"stopMusic", "Stop music"},
            {"success", "Interaction succeeded"},
            {"denied", "Interaction denied"},
            {"once", "Do Once"},
            {"object", "Object event"},
            {"enter", "Enter zone"},
            {"leave", "Leave zone"},
            {"show", "Show prop"},
            {"hide", "Hide prop"},
            {"toggleVisible", "Toggle visibility"},
            {"solid", "Collision on"},
            {"passable", "Collision off"},
            {"toggleSolid", "Toggle collision"},
            {"enable", "Interaction on"},
            {"disable", "Interaction off"},
            {"toggleEnabled", "Toggle interaction"},
            {"allow", "Allow event"},
            {"flag", "Flag set"},
            {"setFlag", "Set flag"},
            {"clearFlag", "Clear flag"},
            {"signal", "Signal received"},
            {"emit", "Send signal"},
            {"count", "Item count ≥"},
            {"grant", "Give quantity"},
            {"consume", "Use quantity"},
            {"trade", "Trade items"},
            {"ask", "Ask question"},
            {"choice", "Answer chosen"},
            {"checkpoint", "Set checkpoint"},
            {"respawn", "Respawn"},
            {"save", "Save game"},
            {"load", "Load game"},
            {"seed", "Random seed"},
            {"chance", "Chance (%)"},
            {"loot", "Random item"},
            {"timer", "Timer expires"},
            {"after", "Start timer"},
            {"every", "Repeat timer"},
            {"cancel", "Cancel timer"},
            {"running", "Timer running"},
            {"set", "Set counter"},
            {"add", "Add to counter"},
            {"equals", "Counter equals"},
            {"atleast", "Counter at least"},
            {"below", "Counter below"},
            {"open", "Open target"},
            {"code", "Custom Code"},
            {"go", "Go to scene"},
            {"empty", "Add action"},
            {"prompt", "Interact"},
            {"start", "Game starts"},
            {"pickup", "Item picked up"},
            {"step", "Player steps"},
            {"touch", "Touch object"},
            {"interact", "Interact"},
            {"hit", "Hit rival"},
            {"out", "Rival out"},
            {"damage", "Take damage"},
            {"always", "Always"},
            {"has", "Has item"},
            {"lacks", "Missing item"},
            {"score", "Score equals"},
            {"shield", "Shield equals"},
            {"message", "Show message"},
            {"give", "Give item"},
            {"take", "Take item"},
            {"chime", "Play chime"},
            {"finish", "End game"},
            {"fail", "Fail level"},
            {"heal", "Restore shield"}};
        return labels.value(op, op);
    }

    inline QString compileNative(const Graph &graph, GameKind kind, QJsonArray &rows, int *problemNode, const QJsonArray &helpers = {})
    {
        rows = {};
        QSet<int> used;
        QHash<int, int> alternatives, actions;
        QHash<QUuid, int> bindings;
        QSet<QUuid> ids;
        for (int i = 0; i < graph.size(); ++i)
        {
            if (problemNode)
                *problemNode = i;
            const auto &node = graph[i];
            if (node.id.isNull() || ids.contains(node.id))
                return "Each node needs its own ID.";
            ids.insert(node.id);
            if (!node.sharedValue.isNull())
            {
                const auto &prior = graph[bindings.value(node.sharedValue, i)];
                const auto type = valueType(node.op);
                if (type.isEmpty() || type != valueType(prior.op) || (node.value != prior.value && linkedValue(node, node.value) != linkedValue(node, prior.value)))
                    return "Shared inputs must have the same type and value. Make the input unique or reconnect it.";
                bindings.insert(node.sharedValue, i);
            }
            if (node.type == Trigger)
                continue;
            if (node.input < 0 || node.input >= graph.size() || !accepts(graph[node.input].type, node.type))
                return QString("Connect the red input on %1.").arg(caption(node.op));
            used.insert(node.input);
            if (node.type == Action)
                ++actions[node.input];
            if (node.type == Else)
            {
                if (alternatives.contains(node.input))
                    return "Connect only one Else per condition.";
                alternatives.insert(node.input, i);
            }
        }
        // Every condition has exactly one validated parent. Mark each path once,
        // including disconnected cycles which no action would otherwise visit.
        QVector<int> visited(graph.size(), -1);
        for (int i = 0; i < graph.size(); ++i)
        {
            for (int n = i; graph[n].type == Condition; n = graph[n].input)
            {
                if (visited[n] == i)
                {
                    if (problemNode)
                        *problemNode = n;
                    return "Disconnect the loop between conditions.";
                }
                if (visited[n] >= 0)
                    break;
                visited[n] = i;
            }
        }
        QHash<int, QPair<int, QJsonArray>> paths;
        for (int i = 0; i < graph.size(); ++i)
        {
            if (problemNode)
                *problemNode = i;
            const auto &node = graph[i];
            if (node.type == Else)
            {
                if (actions.value(node.input) != 1)
                    return "Else needs one Action on the same condition.";
                continue;
            }
            if (node.type != Action)
            {
                if (!used.contains(i))
                    return QString("Connect the red output on %1 or remove it.").arg(caption(node.op));
                continue;
            }
            int root = node.input;
            QJsonArray chain;
            auto path = paths.constFind(root);
            if (path != paths.cend())
            {
                root = path->first;
                chain = path->second;
            }
            else if (graph[root].type == Condition)
            {
                QList<int> tests;
                while (graph[root].type == Condition)
                {
                    tests.prepend(root);
                    root = graph[root].input;
                }
                for (int index : tests)
                {
                    const auto &test = graph[index];
                    chain.append(QJsonArray{test.join, test.op, test.value});
                }
                if (actions.value(node.input) > 1)
                    paths.insert(node.input, {root, chain});
            }
            const auto &trigger = graph[root];
            QString event = trigger.op;
            if (namedTrigger(event))
                event += ":" + trigger.value;
            QJsonArray row{event, "always", "", node.op, node.value};
            if (chain.size() == 1 && graph[node.input].join == "AND")
            {
                row[1] = graph[node.input].op;
                row[2] = graph[node.input].value;
            }
            else if (!chain.isEmpty())
            {
                row[1] = "chain";
                row[2] = chain;
            }
            if (alternatives.contains(node.input))
            {
                if (actions.value(node.input) != 1)
                    return "Connect exactly one Action and one Else to this condition.";
                const auto &other = graph[alternatives.value(node.input)];
                row.append(other.op);
                row.append(other.value);
            }
            rows.append(row);
        }
        if (problemNode)
            *problemNode = -1;
        for (const auto &row : helpers)
            rows.append(row);
        return validateRules(rows, kind);
    }

    inline QString compile(const Graph &graph, GameKind kind, QJsonArray &rows, int *problemNode = nullptr)
    {
        for (const auto &node : graph)
            if (!graph.source(node).isEmpty())
                return node_code::compile(graph, kind, rows, problemNode);
        return compileNative(graph, kind, rows, problemNode);
    }

    inline Graph fromRules(const QJsonArray &rows)
    {
        Graph graph;
        int y = 0;
        for (const auto &row : rows)
        {
            const QJsonArray r = row.toArray();
            const int start = graph.size();
            const auto when = r[0].toString();
            graph << Node{Trigger, when.section(':', 0, 0), when.section(':', 1), QPointF(0, y)};
            const auto chain = r[1] == "chain" ? r[2].toArray() : QJsonArray{QJsonValue(QJsonArray{"AND", r[1], r[2]})};
            int parent = start, x = 222;
            for (const auto &part : chain)
            {
                const auto test = part.toArray();
                graph << Node{Condition, test[1].toString(), test[2].toString(), QPointF(x, y), parent};
                graph.last().join = test[0].toString();
                ++parent;
                x += 222;
            }
            graph << Node{Action, r[3].toString(), r[4].toString(), QPointF(x, y), parent};
            if (r.size() == 7)
            {
                graph << Node{Else, r[5].toString(), r[6].toString(), QPointF(x, y + 110), parent};
                y += 110;
            }
            y += 132;
        }
        return graph;
    }

    // Empty space creates a self-contained rule. A trigger or condition
    // supplies the execution input. A clip of the same family is replaced in place.
    inline QPointF nextClipPosition(const Graph &graph)
    {
        double y = 0;
        for (const auto &n : graph)
            y = qMax(y, n.pos.y() + 164);
        return {444, y};
    }
    // Only simple unconditional rules have a unique destination for the Studio shortcut.
    inline QString clipDestination(const Graph &graph, const QString &trigger, bool fx, int &target)
    {
        target = -1;
        for (int i = 0; i < graph.size(); ++i)
        {
            const auto &n = graph[i];
            if (n.type != Action || n.op == "queueMusic" || !(fx ? effectClip(n.op) : musicClip(n.op)))
                continue;
            int parent = n.input;
            if (parent < 0 || parent >= graph.size())
                continue;
            if (graph[parent].type == Condition && graph[parent].op == "always")
                parent = graph[parent].input;
            if (parent < 0 || parent >= graph.size())
                continue;
            const auto &t = graph[parent];
            if (t.type != Trigger || t.op != trigger.section(':', 0, 0) || t.value != trigger.section(':', 1))
                continue;
            if (target >= 0 || !n.sharedValue.isNull() || n.value.startsWith("arg."))
                return "Multiple or shared clips. Open the intended node in Audio Studio.";
            target = i;
        }
        return {};
    }
    inline QString clipTargetIssue(const Graph &graph, int target, const QString &op)
    {
        if (target < -1 || target >= graph.size())
            return "Unknown clip destination.";
        if (target < 0)
            return {};
        if (graph[target].type >= Action)
        {
            if (valueType(op) != valueType(graph[target].op))
                return "Choose a clip of the same type, a trigger, a condition or empty space.";
        }
        else
            for (const auto &n : graph)
                if (n.input == target && n.type == Else)
                    return "Open a branch to add another action to this condition.";
        return {};
    }

    inline QString placeClip(Graph &graph, GameKind kind, const QString &value, bool fx, int &target, QPointF position,
                             QString trigger = {}, bool once = false)
    {
        const QString op = fx ? "sound" : once ? "musicOnce"
                                               : "music";
        const auto targetIssue = clipTargetIssue(graph, target, op);
        if (!targetIssue.isEmpty())
            return targetIssue;
        if (trigger.isNull())
            trigger = fx ? (kind == GameKind::Arena ? "hit" : "pickup") : "start";
        const QJsonArray rows{QJsonValue(QJsonArray{trigger, "always", "", op, value})};
        auto issue = validateRules(rows, kind);
        if (!issue.isEmpty())
            return issue;
        if (target >= 0 && graph[target].type >= Action)
        {
            assignValue(graph, target, value);
            return {};
        }
        Graph part;
        if (target < 0)
        {
            part = fromRules(rows);
            const auto shift = position - part.last().pos;
            for (auto &n : part)
            {
                n.pos += shift;
                if (n.input >= 0)
                    n.input += graph.size();
            }
        }
        else
        {
            position = graph[target].pos + QPointF(222, 0);
            part.append(Node{Action, op, value, position, target});
        }
        bool overlap;
        do
        {
            overlap = false;
            for (const auto &n : std::as_const(part))
                for (const auto &old : std::as_const(graph))
                    if (std::abs(n.pos.x() - old.pos.x()) < 180 && std::abs(n.pos.y() - old.pos.y()) < 104)
                        overlap = true;
            if (overlap)
                for (auto &n : part)
                    n.pos.ry() += 118;
        } while (overlap);
        graph += part;
        target = graph.size() - 1;
        return {};
    }

    inline QString setClip(Graph &graph, GameKind kind, const QString &clip, bool fx, const QString &trigger,
                           bool once, bool replace, int &dest)
    {
        dest = -1;
        if (replace || (!fx && trigger == "start"))
        {
            auto issue = clipDestination(graph, trigger, fx, dest);
            if (!issue.isEmpty())
                return issue;
            if (dest >= 0 && !replace)
                return "Music already starts here. Use replace=true or edit its node.";
        }
        if (dest >= 0 && !fx)
            graph[dest].op = once ? "musicOnce" : "music";
        return placeClip(graph, kind, clip, fx, dest, nextClipPosition(graph), trigger, once);
    }

    inline QJsonArray encode(const Graph &graph)
    {
        QJsonArray nodes;
        auto definitions = graph.definitions;
        for (const auto &n : graph)
        {
            QJsonArray row{int(n.type), n.op, n.value, n.pos.x(), n.pos.y(), n.input, n.group, n.name};
            row.append(n.join);
            row.append(n.sharedValue.isNull() ? QString() : n.sharedValue.toString(QUuid::WithoutBraces));
            row.append(n.id.toString(QUuid::WithoutBraces));
            const auto definition = definitions.isEmpty() ? QString() : definitions.take(n.definitionKey());
            if (!n.note.isEmpty() || !n.code.isEmpty() || !definition.isEmpty())
                row.append(n.note);
            if (!n.code.isEmpty() || !definition.isEmpty())
                row.append(QJsonArray{n.code, definition});
            nodes.append(row);
        }
        return nodes;
    }

    // Normalize the optional metadata introduced after the first eight layout
    // columns. Older rows still need repeatable identities across UI and MCP reads.
    inline bool readLayoutMetadata(Node &node, const QJsonArray &r, int ordinal)
    {
        if (r.size() >= 9)
            node.join = r[8].toString();
        if (r.size() == 10 || (r.size() >= 11 && r[9] != QString("")))
        {
            node.sharedValue = QUuid(r[9].toString());
            if (node.sharedValue.isNull())
                return false;
        }
        if (r.size() >= 12)
        {
            if (!r[11].isString() || r[11].toString().size() > 240)
                return false;
            node.note = r[11].toString();
        }
        if (r.size() >= 11)
            node.id = QUuid(r[10].toString());
        else
            node.id = QUuid::createUuidV5(QUuid(), QByteArray::number(ordinal) + QJsonDocument(r).toJson(QJsonDocument::Compact));
        return !node.id.isNull();
    }

    // Layouts and local presets can come from older editors. Never execute them
    // directly or let a stale layout replace a scene's actual rules.
    inline Graph decode(const QJsonArray &nodes, bool allowDisconnected = false)
    {
        Graph graph;
        QSet<QUuid> seen;
        for (const auto &value : nodes)
        {
            const auto r = value.toArray();
            int type = r[0].toInt(-1), input = r[5].toInt(-2), group = r[6].toInt(-1);
            if ((r.size() < 8 || r.size() > 13) || type < Trigger || type > Else || !r[1].isString() || !r[2].isString() ||
                !r[3].isDouble() || !r[4].isDouble() || std::abs(r[3].toDouble()) > 1e7 ||
                std::abs(r[4].toDouble()) > 1e7 || group < 0 || group > nodes.size() || !r[7].isString() ||
                (type == Trigger ? input != -1 : input < (allowDisconnected ? -1 : 0) || input >= nodes.size()))
                return {};
            graph << Node{Type(type), r[1].toString(), r[2].toString(), {r[3].toDouble(), r[4].toDouble()}, input, group, r[7].toString()};
            if (!readLayoutMetadata(graph.last(), r, graph.size()))
                return {};
            if (r.size() == 13)
            {
                const auto code = r[12].toArray();
                if (code.size() != 2 || !code[0].isString() || !code[1].isString() ||
                    code[0].toString().size() > 4096 || code[1].toString().size() > 4096)
                    return {};
                graph.last().code = code[0].toString();
                const auto key = graph.last().definitionKey(), body = code[1].toString();
                if (!body.isEmpty())
                {
                    if (graph.definitions.contains(key) && graph.definitions.value(key) != body)
                        return {};
                    graph.definitions[key] = body;
                }
            }
            const auto id = graph.last().id;
            if (seen.contains(id))
                return {};
            seen.insert(id);
        }
        return graph;
    }

    // Reindex links when removing, extracting or reordering nodes.
    inline Graph subset(const Graph &graph, const QList<int> &order)
    {
        QHash<int, int> indices, groups;
        for (int i = 0; i < order.size(); ++i)
            indices.insert(order[i], i);
        Graph result;
        for (int index : order)
        {
            auto n = graph[index];
            if (!graph.definitions.isEmpty() && graph.definitions.contains(n.definitionKey()))
                result.definitions.insert(n.definitionKey(), graph.definitions.value(n.definitionKey()));
            n.input = indices.value(n.input, -1);
            if (n.group)
            {
                if (!groups.contains(n.group))
                    groups.insert(n.group, groups.size() + 1);
                n.group = groups.value(n.group);
            }
            result << n;
        }
        return result;
    }

    struct RulePaths
    {
        QList<int> actions;
        QMultiHash<int, int> alternatives;
        explicit RulePaths(const Graph &graph)
        {
            for (int i = 0; i < graph.size(); ++i)
                if (graph[i].type == Action)
                    actions.append(i);
                else if (graph[i].type == Else)
                    alternatives.insert(graph[i].input, i);
        }
        QList<int> path(const Graph &graph, int action) const
        {
            auto result = alternatives.values(graph[action].input);
            for (int i = action; i >= 0 && i < graph.size() && !result.contains(i); i = graph[i].input)
                result.append(i);
            return result;
        }
    };

    // Rule order follows Action nodes, including when several actions share a wire.
    inline Graph ruleSubset(const Graph &graph, const QSet<int> &rows)
    {
        QSet<int> actions;
        int row = 0;
        for (int i = 0; i < graph.size(); ++i)
            if (graph[i].type == Action && rows.contains(row++))
                actions.insert(i);
        if (actions.isEmpty())
            return {};
        QSet<int> keep = actions, parents;
        for (int i : actions)
        {
            parents.insert(graph[i].input);
            for (int p = graph[i].input; p >= 0 && !keep.contains(p); p = graph[p].input)
                keep.insert(p);
        }
        QList<int> order;
        for (int i = 0; i < graph.size(); ++i)
            if (keep.contains(i) || (graph[i].type == Else && parents.contains(graph[i].input)))
                order << i;
        return subset(graph, order);
    }

    // Rewrite only operands on a compiled layout. This preserves shared wires,
    // groups, coordinates and notes when an instance gets fresh prop IDs.
    inline bool rebindRows(Graph &graph, const QJsonArray &rows, GameKind kind)
    {
        int index = 0;
        QHash<int, int> alternatives;
        for (int i = 0; i < graph.size(); ++i)
            if (graph[i].type == Else)
                alternatives.insert(graph[i].input, i);
        for (auto &action : graph)
        {
            if (action.type != Action)
                continue;
            if (index >= rows.size())
                return false;
            const auto row = rows[index++].toArray();
            if (action.op != row[3].toString())
                return false;
            action.value = row[4].toString();
            if (row.size() == 7)
            {
                if (!alternatives.contains(action.input))
                    return false;
                graph[alternatives.value(action.input)].value = row[6].toString();
            }
            auto tests = row[1] == "chain" ? row[2].toArray() : QJsonArray{QJsonValue(QJsonArray{"AND", row[1], row[2]})};
            int root = action.input;
            while (graph[root].type == Condition)
            {
                if (tests.isEmpty())
                    return false;
                graph[root].value = tests.takeAt(tests.size() - 1).toArray()[2].toString();
                root = graph[root].input;
            }
            graph[root].value = row[0].toString().section(':', 1);
        }
        QJsonArray check;
        return compile(graph, kind, check).isEmpty() && check == rows;
    }

    inline Graph sceneGraph(const QJsonArray &layout, const QJsonArray &rows, GameKind kind)
    {
        auto graph = decode(layout);
        QJsonArray check;
        const bool valid = compile(graph, kind, check).isEmpty();
        if (valid && check == rows)
            return graph;
        auto key = [](QJsonValue v)
        { return QJsonDocument(v.toArray()).toJson(QJsonDocument::Compact); };
        QHash<QByteArray, QList<int>> matches;
        if (valid)
            for (int i = 0; i < check.size(); ++i)
                matches[key(check[i])].append(i);
        // Keep an edited operand's annotation only if the corresponding operation
        // and trigger still match. Never promote a stale rule into the scene.
        if (valid && check.size() == rows.size())
        {
            bool compatible = true;
            for (int i = 0; i < rows.size(); ++i)
            {
                if (check[i] == rows[i])
                    continue;
                if (check[i].toArray()[0] != rows[i].toArray()[0] || matches.contains(key(rows[i])))
                {
                    compatible = false;
                    break;
                }
            }
            if (compatible)
            {
                auto amended = graph;
                if (rebindRows(amended, rows, kind))
                    return amended;
            }
        }
        auto rebuilt = fromRules(rows);
        const auto ns = QUuid::createUuidV5(QUuid(), QJsonDocument(rows).toJson(QJsonDocument::Compact));
        for (int i = 0; i < rebuilt.size(); ++i)
            rebuilt[i].id = QUuid::createUuidV5(ns, QByteArray::number(i));
        if (!valid || graph.isEmpty())
            return rebuilt;
        // Reclaim metadata in occurrence order, including repeated identical rules.
        const RulePaths paths(graph);
        QSet<QUuid> used;
        int offset = 0;
        for (const auto &row : rows)
        {
            auto &old = matches[key(row)];
            const auto r = row.toArray();
            const int size = 2 + (r[1] == "chain" ? r[2].toArray().size() : 1) + (r.size() == 7);
            if (!old.isEmpty() && old.first() < paths.actions.size())
            {
                auto prior = paths.path(graph, paths.actions[old.takeFirst()]);
                std::sort(prior.begin(), prior.end());
                for (int j = 0; j < size; ++j)
                {
                    auto &n = rebuilt[offset + j];
                    for (int index : prior)
                        if (const auto &p = graph.at(index); p.type == n.type && p.op == n.op && p.value == n.value && !used.contains(p.id))
                        {
                            n.pos = p.pos;
                            n.note = p.note;
                            n.id = p.id;
                            n.sharedValue = p.sharedValue;
                            used.insert(p.id);
                            break;
                        }
                }
            }
            offset += size;
        }
        return rebuilt;
    }

    inline int nextAction(const Graph &graph, int i, int step)
    {
        if (i < 0 || i >= graph.size() || graph[i].type != Action || (step != -1 && step != 1))
            return -1;
        for (i += step; i >= 0 && i < graph.size(); i += step)
            if (graph[i].type == Action)
                return i;
        return -1;
    }
    inline void swapActions(Graph &graph, int a, int b)
    {
        QList<int> order;
        for (int i = 0; i < graph.size(); ++i)
            order << i;
        order.swapItemsAt(a, b);
        graph = subset(graph, order);
    }

    inline Graph selectedRules(const Graph &graph, const QSet<int> &selected)
    {
        QSet<int> keep;
        const RulePaths paths(graph);
        for (int action : paths.actions)
        {
            const auto path = paths.path(graph, action);
            if (selected.isEmpty() || std::any_of(path.cbegin(), path.cend(), [&](int i) { return selected.contains(i); }))
                for (int i : path)
                    keep.insert(i);
        }
        QList<int> order;
        for (int i = 0; i < graph.size(); ++i)
            if (keep.contains(i))
                order << i;
        return subset(graph, order);
    }
}
