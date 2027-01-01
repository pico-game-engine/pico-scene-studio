#include "rule_items.hpp"
#include "score.hpp"
#include "studio_icons.hpp"
#include "node_presets.hpp"
#include "studio_hints.hpp"
#include "studio_tools.hpp"
#include "audio_studio.hpp"
#include "project_assets.hpp"
#include <QFileInfo>
#include <QCryptographicHash>
#include <QJsonDocument>
#include "event_dialog.hpp"
#include "node_catalog.hpp"
#include "prop_trigger.hpp"
#include "node_choices.hpp"
#include "subgraphs.hpp"
#include <QSignalBlocker>
#include "prefabs.hpp"
#include <QComboBox>
#include <QSpinBox>
#include "draft_input.hpp"
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QLineEdit>
#include <QLabel>
#include <QSignalBlocker>
#include <QTimer>
#include <QHeaderView>
#include <algorithm>
#include <QMessageBox>
#include <QSettings>
#include <QToolButton>
#include <QVBoxLayout>

namespace studio_nodes
{
    QList<Preset> objectPresets()
    {
        QList<Preset> result;
        auto add = [&](QString name, QString category, QString description, ObjectEvent event, bool destination = false)
        {
            event.id = "template";
            result.append({name, category, description, event.json(), true, destination});
        };
        auto interact = [](QString prompt, QString message)
        {
            ObjectEvent e;
            e.trigger = "interact";
            e.prompt = prompt;
            e.message = message;
            return e;
        };
        auto pickup = [](QString item, QString message)
        {
            ObjectEvent e;
            e.trigger = "touch";
            e.give = item;
            e.message = message;
            e.once = e.remove = e.sound = true;
            return e;
        };
        auto require = [](ObjectEvent e, QString item, QString hint)
        {
            e.required = item;
            e.otherwise = hint;
            return e;
        };
        const QString inventory = "Inventory", travel = "Doors & Travel", quest = "Quests & Dialogue";
        add("Pickup", inventory, "Touch the key to collect it and remove the prop.",
            pickup("Brass Key", "Picked up the brass key."));
        add("Locked door", travel, "Requires Brass Key. Set Go to scene to connect the door.",
            require(interact("Open", {}), "Brass Key", "Find the brass key."));
        auto exit = interact("Finish", "You found the exit!");
        exit.finish = exit.sound = true;
        add("Level exit", "Game Flow", "Interact to end the game.", exit);
        auto note = interact("Read", "Look behind the crate.");
        note.give = "Note";
        add("Readable note", "Interaction", "Show a message and give Note as proof for Hidden clue. Clear Give item for a message only.", note);
        add("NPC dialogue", quest, "Talk to a character to hear one line.",
            interact("Talk", "The old gate leads to the grove."));
        auto giver = require(interact("Talk", "Thank you for bringing the parcel!"), "Parcel", "Bring me the parcel from the grove.");
        giver.give = "Reward";
        giver.once = giver.sound = true;
        add("Quest giver", quest, "Ask for Parcel. Give Reward once when the player returns with it. The player keeps Parcel.", giver);
        auto chest = interact("Open", "You found the treasure!");
        chest.give = "Treasure";
        chest.once = chest.sound = true;
        add("Treasure chest", inventory, "Interact once to receive Treasure. The chest stays in the room.", chest);
        auto clue = require(interact("Inspect", "The ledger points to the cellar."), "Note", "Read the note first.");
        clue.give = "Clue";
        add("Hidden clue", quest, "Require Note before revealing the message and granting Clue.", clue);
        add("Collectible", inventory, "Collect a named item on touch. Use distinct names for distinct collectibles.",
            pickup("Coin", "Coin collected!"));
        add("Portal", travel, "Choose a project scene to visit when the player interacts.", interact("Travel", {}), true);
        add("Locked exit", travel, "Finish the game only when carrying Brass Key.",
            require(exit, "Brass Key", "Find the brass key first."));
        auto objective = require(interact("Report", "Objective complete!"), "Clue", "Find the clue first.");
        objective.once = objective.sound = true;
        add("Objective complete", "Objectives & Scoring", "Show a message and play a chime once when the player reports with Clue.", objective);
        const QString guard = "00000000-0000-4000-8000-000000000001";
        QJsonArray rows{QJsonValue(QJsonArray{"contact:" + guard, "always", "", "strike", guard + "|" + actorDefault("strike")})};
        result.append({"Contact enemy", "Combat", "Touch to deal damage. Configure health, damage, drop and defeat signal.",
                       QJsonObject{{"source", guard}, {"rules", rows}}});
        return result;
    }

    QList<Preset> clipPresets(GameKind kind, const QString &manifest)
    {
        QList<Preset> result;
        QSet<QString> keys;
        auto add = [&](audio_studio::Clip clip, const QString &source)
        {
            logic::Graph part;
            int target = -1;
            if (!logic::placeClip(part, kind, clip.value, clip.effect, target, {444, 0}).isEmpty())
                return;
            Preset preset{clip.value.section('|', 0, 0), clip.effect ? "Sound FX clips" : "Music clips",
                          source + " · " + score::description(clip.value) + " · Drag to a trigger, condition or matching clip. Right-click for Audio Studio.",
                          logic::encode(part)};
            if (keys.contains(preset.key()))
                return;
            keys.insert(preset.key());
            result.append(preset);
        };
        for (auto clip : audio_studio::factoryClips())
            add(clip, "Built-in");
        if (!manifest.isEmpty() && !project_assets::projectId(manifest).isEmpty())
        {
            project_assets::Store store(QFileInfo(manifest).absoluteDir());
            for (const auto &type : {"music", "sound"})
                for (const auto &entry : store.values(type))
                    add({entry.second.toString(), QString(type) == "sound"}, "Project");
        }
        return result;
    }

    ValueChoices valueChoices(const logic::Graph &graph, int index, const QString &manifest, const Scene *scene, bool local)
    {
        ValueChoices result;
        if (index < 0 || index >= graph.size())
            return result;
        const auto &node = graph[index];
        const auto type = choiceType(node.op);
        if (type.isEmpty())
            return result;
        if(node.op=="lowPower")return {{"Keep awake","off","Picoware"},{"Allow dimming","on","Picoware"}};
        if(node.op=="projectile") {
            if(scene && scene->tiles)for(const auto &actor:scene->tiles->actors)
                result.append({actor.name,actor.name+","+node.value.section(',',1),"Tile actors"});
            return result;
        }
        const bool audio = audioValue(node.op), fx = logic::effectClip(node.op);
        QSet<QString> seen;
        auto add = [&](QString value, const QString &source)
        {
            if (value.isEmpty() || seen.contains(value))
                return;
            if (audio && !value.startsWith("arg.") && !audio_studio::audible(value))
                return;
            seen.insert(value);
            const bool setting=type=="Setting" || type=="Setting value";
            result.append({audio ? clipName(value) : setting ? settingLabel(value) : value, value, source});
        };
        if (audio)
        {
            const auto kind = clip_arg::kind(node.op);
            const int root = logic::subgraphs::root(graph, index);
            if (root >= 0 && graph[root].op == "function")
                for (auto spec : graph[root].value.section('|', 1, 1).split(','))
                    if (spec.section(':', 1) == kind)
                        add("arg." + spec.section(':', 0, 0), "Function");
            for (const auto &n : graph)
            {
                if (choiceType(n.op) == type && !n.value.startsWith("arg."))
                    add(n.value, "Scene");
                if (n.op == "call")
                    for (auto arg : n.value.section('|', 1, 1).split(','))
                        if (arg.startsWith(kind + "@"))
                            add(clip_arg::unpack(arg), "Scene");
            }
            if (!project_assets::projectId(manifest).isEmpty())
            {
                project_assets::Store store(QFileInfo(manifest).absoluteDir());
                for (auto entry : store.values(fx ? "sound" : "music"))
                    add(entry.second.toString(), "Project");
            }
            if (local)
            {
                QSettings library("PicoGameEngine", "SceneStudio");
                library.beginGroup("gameplay/tracks");
                for (auto key : library.childKeys())
                    if (library.value("effects/" + key, false).toBool() == fx)
                        add(library.value(key).toString(), "My Tracks");
            }
            for (const auto &clip : audio_studio::factoryClips())
                if (clip.effect == fx)
                    add(clip.value, "Built-in");
        }
        else
        {
            if(type=="Setting value") {
                for(auto name:{"music","sound","lowPower"})
                    for(auto suffix:{"=0","=1"})add(QString(name)+suffix,"Built-in");
            }
            if(type=="Setting") {
                for(auto key:{"music","sound","lowPower"})add(key,"Built-in");
                for(const auto &n:graph)if(n.op=="setSetting")add(n.value.section('=',0,0),"Scene");
            }
            if (type == "Input")
                for (const auto &action : projectInfo(manifest)["inputs"].toObject().keys())
                    add(action, "Project");
            for (const auto &n : graph)
            {
                if (choiceType(n.op) == type)
                    add(n.value, "Scene");
                if ((type == "Timer" && (n.op == "after" || n.op == "every" || n.op == "cooldown")) ||
                    (type == "Input" && n.op == "bind") ||
                    (type == "Item" && (n.op == "count" || n.op == "consume" || n.op == "trade")) ||
                    (type == "Quest" && n.op == "stage"))
                    add(n.value.section('=', 0, 0), "Scene");
                if (type == "HUD" && n.op == "hud")
                    add(n.value.section('|', 0, 0), "Scene");
                if (type == "Quest" && n.op == "quest")
                    add(n.value.section('|', 0, 0), "Scene");
                if (type == "Item" && n.type >= Action)
                    ruleItems(n.op, n.value, [&](const QString &item) { add(item, "Scene"); }, true);
            }
            if (scene && type == "Item")
            {
                add(scene->hud.item, "Scene");
                for (const auto &obj : scene->objects)
                {
                    add(obj.event.required, "Scene");
                    add(obj.event.give, "Scene");
                }
            }
        }
        // The full clip is the identity. Names can coincide across projects or versions.
        QHash<QString, int> names;
        for (const auto &entry : result)
            ++names[entry.label];
        QSet<QString> labels;
        for (auto &entry : result)
        {
            if (names[entry.label] > 1)
            {
                const auto base = entry.label + " · " + entry.source + " · " + score::description(entry.value);
                entry.label = base;
                for (int i = 2; labels.contains(entry.label); ++i)
                    entry.label = base + QString(" (%1)").arg(i);
            }
            labels.insert(entry.label);
        }
        return result;
    }

    void fillChoices(QComboBox *box, const ValueChoices &choices, const QString &current)
    {
        QSignalBlocker guard(box);
        box->clear();
        box->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        box->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        box->setMinimumContentsLength(8);
        for (const auto &choice : choices)
        {
            box->addItem(choice.label, choice.value);
            box->setItemData(box->count() - 1, choice.source + " · " + choice.label, Qt::ToolTipRole);
        }
        box->setPlaceholderText("Choose…");
        box->setCurrentIndex(box->findData(current));
    }

    QList<Preset> scenePresets(GameKind kind)
    {
        using namespace logic;
        QList<Preset> result;
        auto add = [&](QString name, QString category, QString description, QJsonArray row, bool chime = false)
        {
            auto graph = fromRules(QJsonArray{QJsonValue(row)});
            if (chime)
            {
                graph[0].pos.setY(60);
                graph[1].pos.setY(60);
                graph.append(Node{Action, "chime", {}, {444, 120}, 1});
            }
            result.append({name, category, description, encode(graph)});
        };
        const QString flow = "Game Flow", score = "Objectives & Scoring", health = "Player & Health";
        auto subgraph = [&](QString label, QString hint, QJsonArray rows)
        {
            result.append({label, "Functions", hint, encode(fromRules(rows))});
        };
        auto mechanic = [&](QString label, QString hint, QJsonArray rows)
        {
            result.append({label, "Mechanics", hint, encode(fromRules(rows))});
        };
        const QString event = kind == GameKind::Arena ? "hit" : "pickup";
        const QString reward = "function:grantReward|prize:item,qty:int,jingle:fx|int";
        const QString pickup = "function:pickupReward|item:item,amount:int,fx:fx|int";
        mechanic("Item reward", "Pass an item, quantity and pickup FX. Route grantReward to 0 for denied, 1 for one item or 2 for a bonus.",
                 {QJsonArray{event, "always", "", "call", "pickupReward|item@Coin,2,fx@Coin@80@784.1047|local.reward"},
                  QJsonArray{pickup, "always", "", "call", "grantReward|arg.item,arg.amount,arg.fx|local.granted"},
                  QJsonArray{pickup, "always", "", "return", "local.granted"},
                  QJsonArray{reward, "compare", "arg.qty < 1", "return", "0"},
                  QJsonArray{reward, "compare", "arg.qty > 9999", "return", "0"},
                  QJsonArray{reward, "always", "", "grant", "arg.prize=arg.qty"},
                  QJsonArray{reward, "always", "", "sound", "arg.jingle"},
                  QJsonArray{reward, "compare", "arg.qty == 1", "return", "1", "return", "2"}});
        mechanic("Audio reward", "Pass Music and Sound FX to a function on pickup or hit. Edit each caller independently.",
                 {QJsonArray{event, "always", "", "call", "rewardAudio|music@Loop@125@262.0.330.392,fx@Coin@80@784.1047|local.played"},
                  QJsonArray{"function:rewardAudio|theme:music,jingle:fx|bool", "always", "", "music", "arg.theme"},
                  QJsonArray{"function:rewardAudio|theme:music,jingle:fx|bool", "always", "", "sound", "arg.jingle"},
                  QJsonArray{"function:rewardAudio|theme:music,jingle:fx|bool", "always", "", "return", "1"}});
        mechanic("Intro then loop", "Play the intro once. Start the loop when the last step ends.",
                 {QJsonArray{"start", "always", "", "musicOnce", "Intro|125|262,330,392,523"},
                  QJsonArray{"musicEnd", "always", "", "music", "Loop|125|262,0,392,330,262,0,330,0"}});
        mechanic("Music and pickup FX", "Loop a melody and play a separate effect on pickup or hit. Ignore overlapping effects.",
                 {QJsonArray{"start", "always", "", "music", "Loop|125|262,0,330,0,392,0,330,0"},
                  QJsonArray{event, "always", "", "soundIdle", "Spark|60|523,659,784"}});
        mechanic("Signal or timeout", "Wait three seconds for ready after pickup or hit. Cancel the timeout on success. A late signal does nothing.",
                 {QJsonArray{event, "always", "", "after", "delay=3000"},
                  QJsonArray{"signal:ready", "running", "delay", "call", "onReady"},
                  QJsonArray{"function:onReady", "always", "", "cancel", "delay"},
                  QJsonArray{"function:onReady", "always", "", "sound", "Ready|75|523,659,784"},
                  QJsonArray{"timer:delay", "always", "", "message", "Time expired"}});
        mechanic("Do Once", "Play a chime only on the first pickup or hit. Set local.first to 0 to reset the gate.",
                 {QJsonValue(QJsonArray{event, "once", "local.first", "chime", ""})});
        mechanic("Wait Then", "Wait 500 ms after the last pickup or hit. Each new event restarts the countdown.",
                 {QJsonArray{event, "always", "", "after", "delay=500"},
                  QJsonArray{"timer:delay", "always", "", "message", "Ready!"}});
        mechanic("Wait Then · Ignore repeats", "Wait 500 ms from the first event. Ignore new events until this timer expires.",
                 {QJsonArray{event, "chain", QJsonArray{QJsonValue(QJsonArray{"AND NOT", "running", "delay"})}, "after", "delay=500"},
                  QJsonArray{"timer:delay", "always", "", "message", "Ready!"}});
        mechanic("Branch", "Roll once on pickup or hit. Open either call to edit its sequence of actions.",
                 {QJsonArray{event, "chance", "50", "call", "winRoll", "call", "loseRoll"},
                  QJsonArray{"function:winRoll", "always", "", "add", "points=5"},
                  QJsonArray{"function:winRoll", "always", "", "chime", ""},
                  QJsonArray{"function:loseRoll", "always", "", "message", "Try again"}});
        mechanic("Sequence", "Run two actions in order on one call. Use Earlier or Later to change their order.",
                 {QJsonArray{event, "always", "", "call", "sequence"},
                  QJsonArray{"function:sequence", "always", "", "add", "points=1"},
                  QJsonArray{"function:sequence", "always", "", "message", "Point earned"}});
        const bool inventory = kind == GameKind::Room;
        QJsonArray collect{
            QJsonArray{kind == GameKind::Arena ? "out" : "pickup", "chain",
                       QJsonArray{QJsonArray{"AND", inventory ? "count" : "score", inventory ? "Coin=3" : "3"},
                                  QJsonArray{"AND", "once", "local.paid"}},
                       "call", "collectReward"},
            QJsonArray{"function:collectReward", "always", "", "give", "Key"},
            QJsonArray{"function:collectReward", "always", "", "hud", "Reward|item|Key|4|44"},
            QJsonArray{"function:collectReward", "always", "", "message", "Key earned!"}};
        if (inventory)
            collect.append(QJsonArray{"function:collectReward", "always", "", "quest", "collection|0|1|Use the Key|-"});
        mechanic("Collect N → Reward", inventory ? "Collect three Coin items to earn a Key, update the HUD and advance the collection quest. Reset local.paid to 0 to allow another reward." : "Reach score 3 to earn a Key and update the HUD. Edit Score equals and the reward subgraph.", collect);
        if (inventory)
            mechanic("Take Damage", "Attach takeDamage to Interaction succeeded. Each prop gets its own shield, health and one-time reward.",
                     {QJsonArray{"function:takeDamage", "once", "self.ready", "set", "self.hp=2"},
                      QJsonArray{"function:takeDamage", "once", "self.blocked", "call", "blocked", "call", "strike"},
                      QJsonArray{"function:strike", "atleast", "self.hp=1", "call", "subtractHP|self.hp,1|self.hp"},
                      QJsonArray{"function:strike", "below", "self.hp=1", "call", "defeated", "call", "hurt"},
                      QJsonArray{"function:subtractHP|hp:int,damage:int|int", "compare", "arg.hp<=arg.damage", "return", "0"},
                      QJsonArray{"function:subtractHP|hp:int,damage:int|int", "always", "", "return", "arg.hp-arg.damage"},
                      QJsonArray{"function:blocked", "always", "", "message", "Blocked!"},
                      QJsonArray{"function:hurt", "always", "", "message", "Hit!"},
                      QJsonArray{"function:defeated", "once", "self.paid", "call", "giveReward", "message", "Already defeated"},
                      QJsonArray{"function:giveReward", "always", "", "give", "Coin"},
                      QJsonArray{"function:giveReward", "always", "", "chime", ""},
                      QJsonArray{"function:giveReward", "always", "", "message", "Defeated! +1 Coin"}});
        subgraph("Reward function", "A reusable reward subgraph. Call reward from any trigger in this scene.",
                 {QJsonArray{"pickup", "always", "", "call", "reward"}, QJsonArray{"function:reward", "always", "", "calc", "points=points+10"}});
        subgraph("Input cooldown", "Press Center to call boost at most twice a second.",
                 {QJsonArray{"start", "always", "", "bind", "use=Center"}, QJsonArray{"pressed:use", "cooldown", "boost=500", "call", "boost"},
                  QJsonArray{"function:boost", "always", "", "chime", ""}});
        subgraph("Typed reward", "Double a reward when the bonus input is true. Read the result in points.",
                 {QJsonArray{"start", "always", "", "call", "reward|5,1|points"},
                  QJsonArray{"function:reward|amount:int,bonus:bool|int", "always", "", "return", "arg.amount*(1+arg.bonus)"}});
        if (kind == GameKind::Room)
            subgraph("Delayed interaction", "After interacting, wait 300 ms to call response. Accept another interaction after one second.",
                     {QJsonArray{"interact", "cooldown", "busy=1000", "after", "respond=300"},
                      QJsonArray{"timer:respond", "always", "", "call", "response"},
                      QJsonArray{"function:response", "always", "", "message", "Ready!"}});
        if (kind == GameKind::Tiles)
            subgraph("Platform controls", "Left and Right to run, Up to jump. Add solid ground below the player.",
                     {QJsonArray{"start", "always", "", "gravity", "24"}, QJsonArray{"start", "always", "", "friction", "18"},
                      QJsonArray{"start", "always", "", "bind", "leap=Up"}, QJsonArray{"pressed:leap", "always", "", "jump", "10"},
                      QJsonArray{"start", "always", "", "bind", "east=Right"}, QJsonArray{"held:east", "always", "", "velocity", "6,*"},
                      QJsonArray{"start", "always", "", "bind", "west=Left"}, QJsonArray{"held:west", "always", "", "velocity", "-6,*"}});
        add("Welcome", "Timers & Triggers", "Game starts. Display a message at the start.", {"start", "always", "", "message", "Ready!"});
        add("Pickup sound", "Inventory", "Play a chime on each pickup.", {"pickup", "always", "", "chime", ""});
        if (kind == GameKind::Tiles)
        {
            add("Two gems", score, "Finish the round at two gems.", {"pickup", "score", "2", "finish", "Two gems found"});
            add("Reach exit", flow, "End the game on entering a tile. Edit the zone and choose Rules in Game and sprites for optional gems.",
                {"enter:2,1,1,1", "always", "", "finish", "Exit reached"});
        }
        if (kind == GameKind::Arena)
        {
            add("Shield boost", health, "Restore shield after the second rival leaves.", {"out", "score", "2", "heal", "2"});
            add("Low shield warning", health, "Warn on damage when the remaining shield equals the chosen value.",
                {"damage", "shield", "1", "message", "Low shield!"});
        }
        if (kind == GameKind::Room)
        {
            add("Victory condition", flow, "Finish on a pickup while carrying the chosen item.",
                {"pickup", "has", "Brass Key", "finish", "You win!"});
        }
        else
        {
            const QString trigger = kind == GameKind::Tiles ? "pickup" : "out";
            add("Score milestone", score, "Show a message at an exact score.", {trigger, "score", "1", "message", "Milestone reached!"});
            add("Objective complete", score, "Play a chime and show a message at the chosen score.",
                {trigger, "score", "1", "message", "Objective complete!"}, true);
            add("Victory condition", flow, "Finish the game at an exact score.", {trigger, "score", "2", "finish", "You win!"});
        }
        return result;
    }

    bool builtinName(const QString &name, bool object)
    {
        const auto presets = object ? objectPresets() : scenePresets(GameKind::Room) + scenePresets(GameKind::Tiles) + scenePresets(GameKind::Arena);
        return std::any_of(presets.cbegin(), presets.cend(), [&](const Preset &p)
                           { return p.name.compare(name, Qt::CaseInsensitive) == 0; });
    }

    QList<Preset> sceneLibrary(GameKind kind, const QString &manifest, const QJsonObject &local)
    {
        auto entries = scenePresets(kind) + clipPresets(kind, manifest);
        auto group = [&](QString name, QJsonArray nodes, bool project)
        {
            const auto part = decode(nodes);
            QJsonArray rows;
            const bool valid = !part.isEmpty() && compile(part, kind, rows).isEmpty();
            entries.append({name, project ? "Project groups" : "My Presets",
                            valid ? "Insert an independent copy of this group." : "This group cannot run in the current game.", nodes, valid});
        };
        for (auto it = local.begin(); it != local.end(); ++it)
            group(it.key(), it.value().toArray(), false);
        if (!project_assets::projectId(manifest).isEmpty())
        {
            const auto saved = project_assets::Store(QFileInfo(manifest).absoluteDir()).values("group");
            // Old projects can contain multiple revisions with the same name.
            // Never pick the first one implicitly or rewrite those files on load.
            QHash<QString, int> counts;
            for (const auto &item : saved)
                ++counts[item.first.toCaseFolded()];
            for (const auto &item : saved)
            {
                const auto nodes = item.second.toObject()["nodes"].toArray();
                group(item.first, nodes, true);
                if (counts.value(item.first.toCaseFolded()) > 1)
                {
                    auto &entry = entries.last();
                    const auto bytes = QJsonDocument(item.second.toObject()).toJson(QJsonDocument::Compact);
                    entry.legacyGroupId = QString::fromLatin1(QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex());
                    entry.name += " · " + entry.legacyGroupId.left(8);
                }
            }
        }
        return entries;
    }

    bool readBehavior(const QJsonObject &data, ObjectEvent &event)
    {
        if (data.contains("rules") && !data["rules"].isArray())
            return false;
        const auto rows = data["rules"].toArray();
        const QUuid source(data["source"].toString());
        if (!rows.isEmpty() && source.isNull())
            return false;
        if (!data.contains("trigger"))
        {
            event = {};
            return hasPhysicalRule(rows, source);
        }
        return ObjectEvent::read(data, event) && event.destination.isEmpty() && event.openTarget.isNull();
    }

    QList<Preset> behaviorLibrary(const QString &manifest, const QJsonObject &local)
    {
        auto entries = objectPresets();
        for (auto &p : entries)
            if (p.destination && manifest.isEmpty())
            {
                p.available = false;
                p.description = "Open a game project to choose a destination.";
            }
        auto group = [&](QString name, QJsonObject data, bool project)
        {
            ObjectEvent event;
            const bool valid = readBehavior(data, event);
            entries.append({name, project ? "Project groups" : "My Presets",
                            valid ? "Replace the event and its interaction and contact rules." : "Invalid behavior.", data, valid});
        };
        if (!project_assets::projectId(manifest).isEmpty())
        {
            const auto saved = project_assets::Store(QFileInfo(manifest).absoluteDir()).values("behavior");
            for (const auto &item : saved)
                group(item.first, item.second.toObject()["event"].toObject(), true);
        }
        for (auto it = local.begin(); it != local.end(); ++it)
            group(it.key(), it.value().toObject(), false);
        return entries;
    }

    // Single-strike assemblies expose the same parameters to the picker and MCP.
    static QPair<int, int> enemyAction(const QJsonArray &rows)
    {
        QPair<int, int> found{-1, -1};
        for (int i = 0; i < rows.size(); ++i)
        {
            const auto row = rows[i].toArray();
            for (int j = 3; j + 1 < row.size(); j += 2)
                if (row[j] == "strike")
                {
                    if (found.first >= 0)
                        return {-1, -1};
                    found = {i, j + 1};
                }
        }
        return found;
    }

    QString configureEnemy(QJsonArray &rows, QJsonObject &inputs)
    {
        const QStringList keys{"hp", "damage", "drop", "signal"};
        if (std::none_of(keys.begin(), keys.end(), [&](const auto &key)
                         { return inputs.contains(key); }))
            return {};
        auto [i, j] = enemyAction(rows);
        if (i < 0)
            return "Choose a behavior with one Damage enemy action.";
        auto row = rows[i].toArray();
        const auto value = row[j].toString();
        auto fields = value.section('|', 1).split(',');
        if (fields.size() != 4)
            return "Invalid Damage enemy settings.";
        for (int k = 0; k < 4; ++k)
            if (inputs.contains(keys[k]))
            {
                auto input = inputs.take(keys[k]);
                fields[k] = k < 2 ? QString::number(input.toInt(-1)) : input.toString();
            }
        row[j] = value.section('|', 0, 0) + "|" + fields.join(',');
        rows[i] = row;
        return validateRules(rows, GameKind::Room);
    }

    bool chooseEvent(QWidget *parent, const Preset &preset, const QString &manifest,
                     std::function<bool(const ObjectEvent &, const QJsonObject &)> commit)
    {
        ObjectEvent initial;
        const auto data = preset.data.toObject();
        if (!preset.available || !readBehavior(data, initial))
            return false;
        const auto rows = data["rules"].toArray();
        auto [i, j] = enemyAction(rows);
        const bool custom = !initial.trigger.isEmpty() && (preset.saved() || preset.category == "Project groups");
        if (i < 0 && !custom && !preset.destination)
            return commit(initial, data);

        auto &options = *new ToolForm(parent);
        options.setWindowTitle("Configure " + preset.name);
        options.setProperty("roomDraft", true);
        auto *form = new QFormLayout(&options);
        form->setRowWrapPolicy(QFormLayout::WrapLongRows);
        auto &next = options.keep<ObjectEvent>(initial);
        QSpinBox *hp = nullptr, *damage = nullptr;
        QLineEdit *drop = nullptr, *signal = nullptr;
        if (i >= 0)
        {
            auto values = rows[i].toArray()[j].toString().section('|', 1).split(',');
            if (values.size() != 4)
            {
                options.deleteLater();
                return false;
            }
            hp = new QSpinBox;
            damage = new QSpinBox;
            hp->setRange(1, 9999);
            damage->setRange(1, 9999);
            hp->setValue(values[0].toInt());
            damage->setValue(values[1].toInt());
            drop = new QLineEdit(values[2]);
            signal = new QLineEdit(values[3]);
            form->addRow("Enemy HP", hp);
            form->addRow("Damage per strike", damage);
            form->addRow("Drop item or -", drop);
            form->addRow("Defeat signal or -", signal);
        }
        QList<QPair<QString *, QLineEdit *>> fields;
        if (custom)
        {
            auto input = [&](QString label, QString &value, int limit)
            {
                auto *edit = new QLineEdit(value);
                edit->setMaxLength(limit);
                form->addRow(label, edit);
                fields.append({&value, edit});
            };
            if (next.trigger == "interact")
                input("Prompt", next.prompt, 24);
            input("Has item", next.required, 28);
            input("Otherwise", next.otherwise, 80);
            input("Give item", next.give, 28);
            input("Message", next.message, 80);
        }
        QComboBox *scenes = nullptr;
        if (preset.destination)
        {
            scenes = new QComboBox;
            sceneChoices(*scenes, manifest, {});
            scenes->removeItem(0);
            form->addRow("Go to scene", scenes);
        }
        auto *error = new QLabel;
        error->setWordWrap(true);
        form->addRow(error);
        auto *buttons = new QDialogButtonBox(QDialogButtonBox::Apply | QDialogButtonBox::Cancel);
        form->addRow(buttons);
        QObject::connect(buttons, &QDialogButtonBox::rejected, &options, &QDialog::reject);
        QObject::connect(buttons->button(QDialogButtonBox::Apply), &QPushButton::clicked, &options, [=, &options, &next]
                         {
        auto configured=data;
        if(hp) {
            auto rules=rows;
            QJsonObject inputs{{"hp",hp->value()},{"damage",damage->value()},{"drop",drop->text()},{"signal",signal->text()}};
            auto issue=configureEnemy(rules,inputs);
            if(!issue.isEmpty()){error->setText(issue);return;}
            configured["rules"]=rules;
        }
        for(const auto &pair:fields)*pair.first=pair.second->text().trimmed();
        if(scenes) {
            next.destination=scenes->currentData().toString();
            QComboBox fresh;
            sceneChoices(fresh,manifest,{});
            if(next.destination.isEmpty() || fresh.findData(next.destination)<1){
                error->setText("Choose a saved destination scene. Reopen after adding a level.");return;
            }
        }
        if(commit(next,configured))options.accept();
        else error->setText("No changes applied. Check the original prop and its behavior."); });
        options.present();
        if (auto *field = form->itemAt(0, QFormLayout::FieldRole))
            field->widget()->setFocus();
        return true;
    }

    QList<Preset> blocks(GameKind kind)
    {
        const Catalog catalog(kind);
        QList<Preset> result;
        const QStringList categories{"Triggers", "Conditions", "Actions"};
        for (Type type : {Trigger, Condition, Action})
        {
            for (const auto &op : catalog.operations(type))
            {
                Preset p{caption(op), categories[type], Catalog::description(op), QJsonArray{}};
                p.block = type;
                p.op = op;
                result << p;
                if (op == "watch")
                    for (const auto &d : prop_trigger::catalog())
                    {
                        auto named = p;
                        named.name = d.label;
                        named.category = "Object triggers · " + d.group;
                        named.description = "Object trigger · " + d.group + " · " + d.label;
                        named.triggerKind = d.key;
                        result << named;
                    }
            }
        }
        return result;
    }

    PresetBrowser::PresetBrowser()
    {
        auto *layout = new QVBoxLayout(this);
        layout->setContentsMargins(4, 4, 4, 4);
        layout->setSpacing(3);
        auto *row = new QHBoxLayout;
        layout->addLayout(row);
        search = new QLineEdit;
        search->setPlaceholderText("Search nodes and groups");
        search->setAccessibleName("Search presets");
        search->setClearButtonEnabled(true);
        row->addWidget(search, 1);
        star = new QToolButton;
        star->setIcon(studio_icons::glyph(studio_icons::Mark::Star));
        star->setCheckable(true);
        row->addWidget(star);
        list->setMinimumHeight(36);
        list->setAccessibleName("Node groups");
        list->setObjectName("PresetTree");
        list->setColumnCount(2);
        list->setHeaderHidden(true);
        list->header()->setStretchLastSection(false);
        list->header()->setSectionResizeMode(0, QHeaderView::Stretch);
        list->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
        list->setIndentation(14);
        list->setUniformRowHeights(true);
        list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        list->setExpandsOnDoubleClick(false);
        layout->addWidget(list, 1);
        empty = new QLabel("No matching presets.");
        empty->setAlignment(Qt::AlignCenter);
        empty->hide();
        layout->addWidget(empty, 1);
        buttons = new QHBoxLayout;
        layout->addLayout(buttons);
        connect(list, &QTreeWidget::currentItemChanged, this, [this]
                { updateSelection(); });
        connect(list, &QTreeWidget::itemClicked, this, [](QTreeWidgetItem *item)
                {
        if (!item->parent()) item->setExpanded(!item->isExpanded()); });
        connect(list, &QTreeWidget::itemExpanded, this, [this](QTreeWidgetItem *item)
                {
        if (search->text().trimmed().isEmpty()) expanded.insert(item->text(0)); });
        connect(list, &QTreeWidget::itemCollapsed, this, [this](QTreeWidgetItem *item)
                {
        if (search->text().trimmed().isEmpty()) expanded.remove(item->text(0));
        if (list->currentItem() && list->currentItem()->parent()==item) list->setCurrentItem(item); });
        connect(search, &QLineEdit::textChanged, this, [this]
                { refresh(); });
        connect(search, &QLineEdit::returnPressed, this, [this]
                {
        if (current()) list->itemActivated(list->currentItem(),0); });
        connect(star, &QToolButton::clicked, this, [this](bool on)
                {
        const auto *p=current();
        if (!p) return;
        loadPreferences();
        favorites.removeAll(p->key());
        if(on)favorites.append(p->key());
        savePreferences();
        refresh(); });
        setFocusProxy(search);
    }

    static const QString settingsPath = "gameplay/presets/";
    void PresetBrowser::loadPreferences()
    {
        QSettings settings("PicoGameEngine", "SceneStudio");
        auto read = [&](QString field)
        {
            const auto key = settingsPath + field;
            if (settings.contains(key))
                return settings.value(key).toStringList();
            // Keep stars and recent items from the former separate pickers.
            QStringList merged;
            for (QString scope : {"object/", "scene/"})
                for (const auto &name : settings.value(settingsPath + scope + field).toStringList())
                    merged << scope + name;
            return merged;
        };
        favorites = read("favorites");
        recent = read("recent").mid(0, 10);
    }

    void PresetBrowser::savePreferences()
    {
        QSettings settings("PicoGameEngine", "SceneStudio");
        settings.setValue(settingsPath + "favorites", favorites);
        settings.setValue(settingsPath + "recent", recent);
    }

    void PresetBrowser::used(const Preset &preset)
    {
        loadPreferences();
        recent.removeAll(preset.key());
        recent.prepend(preset.key());
        recent = recent.mid(0, 10);
        savePreferences();
        // Let Qt finish activation or drop handling before rebuilding the tree.
        QTimer::singleShot(0, this, [this]
                           { refresh(); });
    }

    void PresetBrowser::forget(const Preset &preset)
    {
        loadPreferences();
        favorites.removeAll(preset.key());
        recent.removeAll(preset.key());
        savePreferences();
    }

    const Preset *PresetBrowser::entry(const QTreeWidgetItem *item) const
    {
        if (!item || !item->data(0, Qt::UserRole).isValid())
            return nullptr;
        return &entries.at(item->data(0, Qt::UserRole).toInt());
    }

    void PresetBrowser::setEntries(QList<Preset> data)
    {
        loadPreferences();
        {
            const QSignalBlocker guard(list);
            list->clear();
        }
        entries = std::move(data);
        refresh();
    }

    void PresetBrowser::resetFilter()
    {
        const QSignalBlocker guard(search);
        search->clear();
        refresh();
    }

    void PresetBrowser::refresh()
    {
        const auto query = search->text().trimmed();
        const auto prior = current() ? current()->key() : QString();
        const auto parent = current() ? list->currentItem()->parent()->text(0) : QString();
        const QSignalBlocker guard(list);
        list->clear();
        QStringList categories = {"Favorites", "Recently Used", "Triggers", "Conditions", "Actions", "Interaction", "Inventory", "Doors & Travel",
                                  "Quests & Dialogue", "Objectives & Scoring", "Timers & Triggers", "Mechanics", "Functions", "Player & Health", "Game Flow", "Music clips", "Sound FX clips", "Project groups", "My Presets"};
        int at = categories.indexOf("Triggers") + 1;
        for (const auto &d : prop_trigger::catalog())
        {
            const auto group = "Object triggers · " + d.group;
            if (!categories.contains(group))
                categories.insert(at++, group);
        }
        const bool props = std::any_of(entries.cbegin(), entries.cend(), [](const auto &p)
                                       { return p.object(); });
        const bool rules = std::any_of(entries.cbegin(), entries.cend(), [](const auto &p)
                                       { return !p.object(); });
        QTreeWidgetItem *selected = nullptr;
        auto exact = [&](const Preset &p)
        {
            return !query.isEmpty() && (p.name.compare(query, Qt::CaseInsensitive) == 0 || p.op.compare(query, Qt::CaseInsensitive) == 0);
        };
        bool matched = false;
        for (const auto &category : categories)
        {
            const bool starred = category == "Favorites", history = category == "Recently Used";
            if (!query.isEmpty() && (starred || history))
                continue;
            QList<int> matches;
            for (int i = 0; i < entries.size(); ++i)
            {
                const auto &p = entries.at(i);
                if (starred ? !favorites.contains(p.key()) : history ? !recent.contains(p.key())
                                                                     : p.category != category)
                    continue;
                if (!(p.name + " " + p.category + " " + p.description).contains(query, Qt::CaseInsensitive))
                    continue;
                matches << i;
            }
            if (!query.isEmpty())
                std::stable_partition(matches.begin(), matches.end(), [&](int i)
                                      { return exact(entries[i]); });
            if (history)
                std::sort(matches.begin(), matches.end(), [&](int a, int b)
                          { return recent.indexOf(entries[a].key()) < recent.indexOf(entries[b].key()); });
            QString hint;
            if (matches.isEmpty())
            {
                if (!query.isEmpty())
                    continue;
                if (starred)
                    hint = "Select a preset and click ☆.";
                else if (history)
                    hint = "Use a preset to see it here.";
                else if (category == "My Presets")
                    hint = "Use Save Group to add a preset.";
                else if (category == "Player & Health" && props && rules)
                    hint = "Available in arena games.";
                else
                    continue;
            }
            auto *folder = new QTreeWidgetItem(list, {category, QString::number(matches.size())});
            folder->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable);
            auto font = list->font();
            font.setWeight(QFont::DemiBold);
            folder->setFont(0, font);
            folder->setTextAlignment(1, Qt::AlignRight | Qt::AlignVCenter);
            if (!hint.isEmpty())
            {
                auto *note = new QTreeWidgetItem(folder, {hint});
                note->setFlags(Qt::NoItemFlags);
                note->setFirstColumnSpanned(true);
                note->setToolTip(0, hint);
            }
            for (int i : matches)
            {
                const auto &p = entries.at(i);
                const auto type = p.block >= 0 ? "Node" : p.object() ? "Prop"
                                                      : p.clip()     ? "Clip"
                                                                     : "Rule";
                auto *item = new QTreeWidgetItem(folder, {p.name + (p.available ? "" : " (unavailable)"), props && rules ? type : ""});
                item->setData(0, Qt::UserRole, i);
                item->setToolTip(0, p.name + " — " + p.description);
                item->setToolTip(1, p.description);
                auto flags = Qt::ItemIsEnabled | Qt::ItemIsSelectable;
                if (p.available && !p.object())
                    flags |= Qt::ItemIsDragEnabled;
                if (!p.available && !p.saved())
                    flags = Qt::NoItemFlags;
                item->setFlags(flags);
                if (!matched && p.key() == prior && category == parent)
                    selected = item;
                if (!matched && p.available && exact(p))
                {
                    selected = item;
                    matched = true;
                }
                if (!selected && !query.isEmpty() && p.available)
                    selected = item;
            }
            folder->setExpanded(!query.isEmpty() || expanded.contains(category));
        }
        const bool any = list->topLevelItemCount() > 0;
        list->setVisible(any);
        empty->setVisible(!any);
        if (selected && selected->parent()->isExpanded())
        {
            list->setCurrentItem(selected);
            list->scrollToItem(selected);
        }
        else
            list->scrollToTop();
        updateSelection();
    }

    void PresetBrowser::updateSelection()
    {
        const auto *p = current();
        star->setEnabled(p && p->available);
        star->setChecked(p && favorites.contains(p->key()));
        star->setText(star->isChecked() ? "★" : "☆");
        star->setToolTip(star->isChecked() ? "Remove from Favorites" : "Add to Favorites");
        star->setAccessibleName(star->toolTip());
        if (selectionChanged)
            selectionChanged(p);
    }
}
