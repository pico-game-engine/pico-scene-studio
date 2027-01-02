#pragma once
#include "tile_projectile.hpp"
#include "node_graph.hpp"
#include "studio_hints.hpp"

namespace studio_nodes
{
    using namespace logic;

    // The runtime owns the vocabulary. The editor adds defaults and context filters.
    // Else is a connection type using the same operations as Action.
    struct Catalog
    {
        GameKind kind;
        RuleVocabulary vocabulary;
        // Keep frequent audio shortcuts in front of the full searchable list.
        QStringList quickActions(const QString &outcome) const
        {
            const auto available = actionsFor(outcome);
            QStringList result;
            for (auto op : {"sound", "music", "musicOnce"})
                if (available.contains(op))
                    result << op;
            return result;
        }
        explicit Catalog(GameKind kind) : kind(kind), vocabulary(kind) {}
        const QStringList &operations(Type type) const
        {
            return type == Trigger ? vocabulary.triggers : type == Condition ? vocabulary.tests
                                                                             : vocabulary.actions;
        }
        QStringList actionsFor(const QString &outcome) const
        {
            QStringList result;
            for (const auto &op : vocabulary.actions)
                if (allowedOnOutcome(op, outcome))
                    result << op;
            return result;
        }
        static QString description(const QString &op) { return op + " · " + studio_hints::operation(op); }
    };

    inline bool propReference(const QString &op) { return op == "watch" || interactionTrigger(op) || op == "contact" || op == "collision" || objectAction(op); }

    inline QString valueHint(const Node &n)
    {
        static const QMap<QString, QString> examples{
            {"musicMarker", "4"},
            {"fadeIn", "500"},
            {"fadeOut", "500"},
            {"keepMusic", "on"},
            {"fxPriority", "5"},
            {"fxCooldown", "250"},
            {"fxRepeat", "ignore"},
            {"inState", "active"},
            {"body", "18,4,18,16"},
            {"leap", "7"},
            {"rig", "follow,3,0.3,800"},
            {"particles", "sparks,32,1200,160,210"},
            {"panel", "menu|Paused|28|51|-|Resume=-|Inventory=bag"},
            {"rivalHit", "Rival1"},
            {"rivalOut", "Rival1"},
            {"trackQuest", "courier"},
            {"quest", "courier|0|1|Find the parcel|-"},
            {"stage", "courier=1"},
            {"cutscene", R"({"name":"Intro","duration":1500,"frames":[[0,"camera",0,0,1.4,0,1],[1500,"camera",1,0,1.4,0,1]]})"},
            {"cameraPath", "0,-6,0,1.4,0,1,-;1500,-3,0,2,0,1,arrived"},
            {"once", "local.prize"},
            {"return", "arg.amount*(1+arg.bonus)"},
            {"lowPower","off"},
            {"setSetting","music=1"},
            {"getSetting","music"},
            {"deleteSetting","music"},
            {"deleteSave","slot1"},
            {"profile", "on"},
            {"function", "reward"},
            {"call", "reward"},
            {"cooldown", "boost=500"},
            {"bind", "leap=Up"},
            {"pressed", "leap"},
            {"held", "leap"},
            {"released", "leap"},
            {"compare", "points >= goal+2"},
            {"calc", "points=points+2*bonus"},
            {"gravity", "24"},
            {"jump", "10"},
            {"retryPost", "5,5"},
            {"travelPercent", "100"},
            {"stomp", "10"},
            {"stun", "4,2000"},
            {"projectile", tile_projectile::defaults},
            {"velocity", "5,*"},
            {"acceleration", "12,*"},
            {"friction", "15"},
            {"zoom", "150"},
            {"parallax", "45,16"},
            {"shake", "1,350"},
            {"flight", "2,6,6,3,-1,-3,500"},
            {"pan", "12,4,1500"},
            {"animation", "walk=12,160"},
            {"pose", "interact,400"}};
        if (examples.contains(n.op))
            return examples.value(n.op);
        if (n.op == "collision" || n.op == "attach")
            return "Pick two props";
        if (propReference(n.op))
            return "Pick a prop";
        if (n.op == "health")
            return "100";
        if (n.op == "healthBelow" || n.op == "recover" || n.op == "hurtPlayer")
            return "10";
        if (n.op == "stream")
            return "12";
        if (n.op == "budget")
            return "15,48";
        if (n.op == "hud")
            return "life|bar|HP|8|8";
        if (n.op == "clearHud")
            return "life";
        if (effectClip(n.op))
            return "Coin|80|784,1047";
        if (musicClip(n.op))
            return "Meadow|180|392,494,587,0,494,440,392,0";
        if (n.op == "flag" || n.op == "setFlag" || n.op == "clearFlag")
            return "ready";
        if (n.op == "signal" || n.op == "emit")
            return "unlock";
        if (n.op == "save" || n.op == "load")
            return "slot1";
        if (n.op == "ask")
            return "shop|Trade?|Yes|No";
        if (n.op == "choice")
            return "shop=1";
        if (n.op == "enter" || n.op == "leave")
            return "0,0,2,2";
        if (n.op == "chance")
            return "50";
        if (n.op == "seed")
            return "123";
        if (n.op == "loot")
            return "Coin|Key";
        if (n.op == "trade")
            return "Coin=2|Pass=1";
        if (n.op == "count" || n.op == "grant" || n.op == "consume")
            return "Coin=2";
        if (n.op == "set" || n.op == "add" || n.op == "equals" || n.op == "atleast" || n.op == "below")
            return "coins=1";
        if (n.op == "after" || n.op == "every")
            return "bell=1000";
        if (n.op == "timer" || n.op == "running" || n.op == "cancel")
            return "Timer name";
        if (n.op == "prompt")
            return "Interaction prompt";
        if (n.op == "go")
            return "Choose scene";
        if (n.op == "message" || n.op == "finish" || n.op == "fail")
            return "Message";
        if (n.op == "score" || n.op == "shield")
            return "Number (0–400)";
        if (n.op == "heal")
            return "Amount (1–50)";
        return "Item name";
    }

    inline QString defaultValue(const QString &op)
    {
        if (op == "timer" || op == "running" || op == "cancel")
            return "bell";
        if (op == "score" || op == "shield" || op == "heal")
            return "1";
        if (op == "message")
            return "Ready!";
        if (op == "fail")
            return "Game over";
        if (op == "finish")
            return "You win!";
        if (op == "watch")
            return "|enter||300|0|0|0|0";
        if (op == "collision" || op == "attach")
            return "|";
        if (!actorDefault(op).isEmpty())
            return "|" + actorDefault(op);
        if (propReference(op))
            return {};
        const auto hint = valueHint(Node{Action, op});
        return hint == "Item name" ? "Key" : hint;
    }

    inline QString stepValue(const QString &op, QUuid prop, const QString &provided = {})
    {
        if (provided.isNull())
        {
            auto value = needsValue(op) ? defaultValue(op) : QString();
            if (!prop.isNull() && objectAction(op))
                value.prepend(prop.toString(QUuid::WithoutBraces));
            return value;
        }
        if (!prop.isNull() && objectAction(op))
            return prop.toString(QUuid::WithoutBraces) + (provided.isEmpty() ? QString() : "|" + provided);
        return provided;
    }

    inline Graph starterRule()
    {
        return fromRules(QJsonArray{QJsonValue(QJsonArray{"start", "always", "", "message", defaultValue("message")})});
    }
}
