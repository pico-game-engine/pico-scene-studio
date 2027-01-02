#include "cutscene_timeline.hpp"
#include "score.hpp"
#include "gameplay.hpp"
#include "tile_game.hpp"
#include "tile_projectile.hpp"
#include "prop_trigger.hpp"
#include "expression.hpp"
#include <QRegularExpression>
#include <algorithm>
#include <QDir>
#include <QPainter>
#include <QFile>
#include <QJsonDocument>
#include <QCryptographicHash>
#include <QStandardPaths>
#include <QSaveFile>
#include <cmath>
#include <QScopeGuard>

static const QStringList controls{"show", "hide", "toggleVisible", "solid", "passable", "toggleSolid", "enable", "disable", "toggleEnabled"};
static const QMap<QString, QString> actors{
    {"attach", ""}, {"lob", "0,400,0,150,1200,75,Player==Ball,contact,miss"}, {"strike", "3,1,Coin,defeated"}, {"guard", "8,100,0,2,seen,lost"}, {"timeline", "0,0,0,0,0,1,-;1000,1,0,0,90,1,arrived"}, {"box", "2,255,1,1,1,0,solid"}, {"machine", "idle;idle,use,active,react,0;active,use,idle,-,0"}, {"notify", "use"}, {"invoke", "react"}, {"avatar", ""}, {"route", "2;0,0;3,0"}, {"navigate", "2"}, {"move", "1,0"}, {"rotate", "90"}, {"patrol", "3,0,1"}, {"follow", "1"}, {"idle", ""}, {"wander", "4,1"}, {"chase", "6,1.5"}, {"flee", "5,2"}, {"spawn", "2,2"}, {"duplicate", "1,0"}, {"destroy", ""}};
bool actorAction(const QString &op) { return actors.contains(op); }
QString actorDefault(const QString &op) { return actors.value(op); }
bool objectAction(const QString &op) { return controls.contains(op) || actorAction(op); }
bool namedTrigger(const QString &op)
{
    return op == "watch" || op == "rivalHit" || op == "rivalOut" || op == "pressed" || op == "held" || op == "released" || op == "function" || op == "contact" || op == "collision" || op == "timer" || op == "signal" || op == "choice" || interactionTrigger(op) || op == "enter" || op == "leave";
}
bool needsValue(const QString &op)
{
    return op != "musicPlaying" && op != "fxPlaying" && op != "stopSound" && op != "pauseMusic" && op != "resumeMusic" &&
           op != "remember" && op != "cameraFollow" && op != "stopMusic" && op != "always" && op != "chime" && op != "code" && op != "empty" && op != "allow" && op != "checkpoint" && op != "respawn";
}

QString optionIssue(const QString &op,const QString &arg) {
    static const QRegularExpression key(R"(\A[A-Za-z_][A-Za-z0-9_]{0,19}\z)");
    const auto name=arg.section('=',0,0);
    if(!key.match(name).hasMatch())return "Use a name of up to 20 letters, digits or underscores. Start with a letter or underscore.";
    if(op!="setSetting" && op!="settingIs")
        return arg==name?QString():"Use a name without a value.";
    bool valid=false;
    const auto value=arg.section('=',1);
    const int n=value.toInt(&valid);
    if(!valid || QString::number(n)!=value || n < -999999 || n>999999)
        return "Use name=number, for example difficulty=2 (up to six digits).";
    if((name=="music" || name=="sound" || name=="lowPower") && n!=0 && n!=1)
        return "Use 0 for off or 1 for on.";
    return {};
}

RuleVocabulary::RuleVocabulary(GameKind kind)
{
    triggers << "pressed" << "held" << "released" << "function";
    tests << "compare" << "cooldown" << "once";
    actions << "lowPower" << "setSetting" << "getSetting" << "deleteSetting" << "deleteSave";
    actions << "bind" << "calc" << "call" << "return" << "code";
    triggers << "timer" << "signal" << "choice" << "enter" << "leave";
    tests << "running" << "flag" << "count" << "chance";
    actions << "after" << "every" << "cancel" << "setFlag" << "clearFlag" << "emit" << "grant" << "consume" << "trade"
            << "ask" << "seed" << "loot" << "checkpoint" << "respawn" << "save" << "load";
    triggers << "musicCue" << "fxInterrupted" << "fxSkipped" << "musicEnd" << "fxEnd" << "musicBeat" << "musicBar";
    tests << "musicPlaying" << "fxPlaying";
    actions << "queueMusic" << "musicMarker" << "fadeIn" << "fadeOut" << "keepMusic" << "fxPriority" << "fxCooldown" << "fxRepeat" << "musicOnce" << "pauseMusic" << "resumeMusic" << "stopSound" << "soundIdle";
    actions << "hud" << "clearHud" << "sound" << "music" << "stopMusic";
    if (kind != GameKind::Arena)
    {
        triggers << "hurt" << "healed" << "death";
        tests << "healthBelow";
        actions << "health" << "hurtPlayer" << "recover";
    }
    if (kind == GameKind::Room)
    {
        actions << "lob" << "attach" << "strike" << "trackQuest" << "quest" << "remember" << "guard" << "timeline" << "cameraPath" << "cutscene";
        tests << "stage";
        actions << "box" << "machine" << "notify" << "invoke" << "avatar" << "body" << "leap" << "rig" << "panel" << "particles" << "profile";
        tests << "inState";
        triggers << "revisit" << "object" << "success" << "denied" << "contact" << "collision" << "watch";
        actions << "navigate" << "route" << "move" << "rotate" << "patrol" << "follow" << "idle" << "wander" << "chase" << "flee"
                << "spawn" << "duplicate" << "destroy" << "stream" << "budget";
        actions << "allow";
        actions += controls;
    }
    if (kind == GameKind::Tiles)
    {
        triggers << "step";
        actions << "profile" << "cutscene" << "gravity" << "jump" << "velocity" << "acceleration" << "friction"
                << "retryPost" << "travelPercent" << "parallax" << "stomp" << "stun" << "projectile" << "flight" << "cameraFollow" << "zoom" << "pan" << "shake" << "animation" << "pose";
    }
    else
        triggers << "touch" << "interact";
    if (kind != GameKind::Room)
        tests << "score";
    if (kind == GameKind::Arena)
    {
        triggers << "fire" << "reload" << "miss" << "rivalHit" << "rivalOut" << "hit" << "out" << "damage";
        tests << "shield";
        actions << "heal";
    }
}

namespace
{
    bool identifier(const QString &name)
    {
        static const QRegularExpression pattern(R"(\A[A-Za-z_][A-Za-z0-9_]{0,19}\z)");
        return pattern.match(name).hasMatch();
    }

    bool number(const QString &s, int min, int max)
    {
        bool ok = false;
        const int n = s.toInt(&ok);
        return ok && QString::number(n) == s && n >= min && n <= max;
    }

    QString checkOperand(const QString &op, const QString &value)
    {
        if (!needsValue(op))
            return value.isEmpty() ? QString() : "This operation takes no value.";
        if (value.trimmed().isEmpty())
            return "Enter a value for " + op + ".";
        if (op == "cutscene")
        {
            const auto data = cutscene::read(value);
            const auto name = data["name"].toString();
            const int duration = data["duration"].toInt();
            const auto frames = data["frames"].toArray();
            int bytes = value.toUtf8().size();
            if (data.contains("clips") || data.contains("sources"))
            {
                if (bytes > 262144)
                    return "Keep the editable sequence within 256 KiB.";
                cutscene::Timeline timeline;
                auto problem = timeline.load(data);
                if (!problem.isEmpty())
                    return problem;
                bytes = cutscene::write({{"name", name}, {"duration", duration}, {"frames", frames}}).toUtf8().size();
            }
            if (!identifier(name) || name.size() > 13 || duration < 1 || duration > 60000 ||
                frames.isEmpty() || frames.size() > 96 || bytes > 16384)
                return "Name the sequence (1–13 identifier characters), set 1–60000 ms and add 1–96 frames within 16 KiB.";
            for (auto item : frames)
            {
                const auto f = item.toArray();
                const auto kind = f[1].toString();
                if (f[0].toInt(-1) < 0 || f[0].toInt() > duration)
                    return "Place every frame within the sequence.";
                if (cutscene::cue(kind))
                {
                    if (f.size() != 3 || f[2].toString().startsWith("arg."))
                        return "Choose a literal clip or a line of dialogue.";
                    auto issue = checkOperand(kind, f[2].toString());
                    if (!issue.isEmpty())
                        return issue;
                }
                else
                {
                    if (f.size() != 7 || (kind != "camera" && kind != "player" && QUuid(kind).toString(QUuid::WithoutBraces) != kind))
                        return "Choose Camera or a free prop for each pose.";
                    for (int j = 2; j < 7; ++j)
                        if (!f[j].isDouble())
                            return "Fill in all five pose coordinates.";
                }
            }
            const cutscene::Plan plan(data);
            if (data.contains("setRoom"))
            {
                if (data["setRoom"].toString().isEmpty())
                    return "Choose a saved 3D set or omit setRoom.";
                if (plan.tracks.size() != 1 || !plan.tracks.contains("camera"))
                    return "Separate sets use camera and cue tracks only. Use Current level for prop animation.";
                for (auto item : data["clips"].toArray())
                    if (!item.toObject()["target"].toString().isEmpty())
                        return "Aim at a point on the separate set instead of a current-level prop.";
            }
            for (auto i = plan.tracks.begin(); i != plan.tracks.end(); ++i)
            {
                auto issue = (i.key() == "camera" || i.key() == "player") ? checkOperand("cameraPath", *i) : checkOperand("timeline", i.key() + "|" + *i);
                if (!issue.isEmpty())
                    return issue;
            }
            return {};
        }
        if (value.contains('"') || value.contains('\n') || value.contains('\r'))
            return "Use a single line without double quotes.";
        if (op == "once")
        {
            auto key = value.startsWith("self.") ? value.mid(5) : value.startsWith("local.") ? value.mid(6)
                                                                                             : value;
            return identifier(key) ? QString() : "Name the gate counter, for example local.prize or self.prize.";
        }
        if (op == "fxRepeat")
            return value == "restart" || value == "ignore" ? QString() : "Use restart or ignore.";
        if (op == "musicMarker")
            return number(value, 1, 4096) ? QString() : "Use 1 to 4096 beats.";
        if (op == "fxPriority")
            return number(value, 0, 255) ? QString() : "Use priority 0 to 255.";
        if (op == "fadeIn" || op == "fadeOut" || op == "fxCooldown")
            return number(value, op == "fxCooldown" ? 0 : 1, 60000) ? QString() : "Enter milliseconds up to 60000. Fades need at least 1 ms.";
        if (op=="setSetting" || op=="getSetting" || op=="deleteSetting" || op=="deleteSave")
            return optionIssue(op,value);
        if (op == "profile" || op == "keepMusic" || op=="lowPower")
            return value == "on" || value == "off" ? QString() : "Use on or off.";
        if (op == "inState")
            return identifier(value) ? QString() : "Enter a state name.";
        if (op == "panel")
        {
            const auto f = value.split('|');
            if (f.size() < 5 || !QStringList{"menu", "inventory", "shop", "dialogue"}.contains(f[0]) ||
                f[1].size() > 22 || f[1].trimmed().isEmpty() || !number(f[2], 0, 56) || !number(f[3], 0, 102))
                return "Use Design panel to choose a title and position.";
            if (f[4] != "-" && (f[4].size() != 64 || f[4].contains(QRegularExpression("[^0-3]"))))
                return "Draw an 8 × 8 portrait.";
            if (f[0] == "inventory")
                return f.size() == 5 ? QString() : "Inventory uses the current items.";
            if (f.size() < 6 || f.size() > 9)
                return "Add one to four buttons.";
            for (auto item : f.mid(5))
            {
                const auto label = item.section('=', 0, 0), sig = item.section('=', 1);
                if (label.trimmed().isEmpty() || label.size() > 24 || (sig != "-" && !identifier(sig)))
                    return "Use Label=signal or Resume=-.";
            }
            return {};
        }
        auto numeric = [](const QString &s, double low, double high)
        {
            bool ok;
            const double d = s.toDouble(&ok);
            return ok && d >= low && d <= high;
        };
        if (op == "particles")
        {
            auto f = value.split(',');
            if (f.size() != 5 || !QStringList{"rain", "snow", "dust", "sparks", "off"}.contains(f[0]) ||
                !number(f[1], 1, 64) || !number(f[2], 0, 60000) || !number(f[3], 0, 319) || !number(f[4], 0, 319))
                return "Use rain, snow, dust, sparks or off with count, milliseconds, X, Y.";
            return {};
        }
        if (op == "body")
        {
            auto f = value.split(',');
            if (f.size() != 4 || !numeric(f[0], .1, 100) || !numeric(f[1], .1, 12) || !numeric(f[2], .1, 100) || !numeric(f[3], .1, 100))
                return "Use gravity, speed, acceleration, friction. Try 18,4,18,16.";
            return {};
        }
        if (op == "leap")
            return numeric(value, .1, 20) ? QString() : "Jump speed must be above 0 and at most 20.";
        if (op == "rivalHit" || op == "rivalOut")
            return value.trimmed().isEmpty() || value.size() > 64 ? "Choose a rival name." : QString();
        if (op == "trackQuest")
            return identifier(value) ? QString() : "Use a name such as courier or Rival1.";
        if (op == "stage")
        {
            auto parts = value.split('=');
            return parts.size() == 2 && identifier(parts[0]) && number(parts[1], 0, 9999) ? QString() : "Use quest=stage.";
        }
        if (op == "quest")
        {
            const auto f = value.split('|');
            if (f.size() != 5 || !identifier(f[0]) || !number(f[1], 0, 9998) || !number(f[2], f[1].toInt() + 1, 9999) ||
                f[3].trimmed().isEmpty() || f[3].size() > 22 || f[4].trimmed().isEmpty() || f[4].size() > 28)
                return "Use name|required stage|higher stage|objective (22 characters)|reward item or -.";
            return {};
        }
        if (op == "timeline" || op == "cameraPath")
        {
            if (op == "timeline" && (value.count('|') != 1 || !checkOperand("contact", value.section('|', 0, 0)).isEmpty()))
                return "Pick a prop for the timeline.";
            auto keys = value.section('|', -1).split(';');
            if (keys.size() < 2 || keys.size() > 32)
                return "Add 2 to 32 keyframes.";
            int last = -1;
            for (auto key : keys)
            {
                auto f = key.split(',');
                if (f.size() != 7 || !number(f[0], last + 1, 60000) || (last < 0 && f[0] != "0") ||
                    !numeric(f[1], -420, 420) || !numeric(f[2], -420, 420) || !numeric(f[3], -100, 100) ||
                    !numeric(f[4], -3600, 3600) || !numeric(f[5], .05, 10) || (op == "cameraPath" && f[5].toDouble() != 1) ||
                    (f[6] != "-" && !identifier(f[6])) || (last < 0 && f[6] != "-"))
                    return "Start at 0 ms without a cue. Increase time up to 60000 ms. Use a signal name or -.";
                last = f[0].toInt();
            }
            return {};
        }
        if (op == "rig")
        {
            auto f = value.split(',');
            if (!number(f.last(), 0, 60000))
                return "Enter transition time in milliseconds.";
            if (f[0] == "eye" && f.size() == 2)
                return {};
            if (f[0] == "follow" && f.size() == 4 && numeric(f[1], .2, 50) && numeric(f[2], -10, 10))
                return {};
            if (f[0] == "fixed" && f.size() == 6 && numeric(f[1], -420, 420) && numeric(f[2], -420, 420) &&
                numeric(f[3], -100, 100) && numeric(f[4], -360, 360))
                return {};
            return "Use eye,ms or follow,distance,lift,ms or fixed,x,z,height,yaw,ms.";
        }
        if (op == "compare" || op == "calc")
        {
            const auto key = value.section('=', 0, 0);
            const bool compare = op == "compare";
            if (!compare && !identifier(key.startsWith("local.") ? key.mid(6) : key.startsWith("self.") ? key.mid(5)
                                                                                                        : key))
                return "Use name=expression.";
            int result;
            if (!CounterExpression(compare ? value : value.section('=', 1), {}).evaluate(compare, result))
                return compare ? "Compare two expressions with ==, !=, <, <=, > or >=." : "Use name=expression with counters, integers, parentheses and + - * / %.";
            return {};
        }
        if (op == "bind")
            return identifier(value.section('=', 0, 0)) &&
                           QStringList{"Up", "Down", "Left", "Right", "Center"}.contains(value.section('=', 1))
                       ? QString()
                       : "Use action=Up, Down, Left, Right or Center.";
        if (op == "return")
        {
            int result;
            return CounterExpression(value, {}).evaluate(false, result) ? QString() : "Use a bounded integer expression.";
        }
        if ((op == "function" || op == "call") && value.contains('|'))
        {
            const auto parts = value.split('|');
            if (parts.size() != 3 || !identifier(parts[0]))
                return "Use name|parameters|result.";
            auto args = parts[1].split(',');
            if (args.size() > 4)
                return "Use at most four parameters.";
            if (op == "function")
            {
                QSet<QString> names;
                for (const auto &item : args)
                {
                    const auto name = item.section(':', 0, 0), type = item.section(':', 1);
                    if (!identifier(name) || names.contains(name) || (type != "int" && type != "bool" && type != "item" && !clip_arg::type(type)))
                        return "Use distinct names and int, bool, item, music or fx parameters.";
                    names.insert(name);
                }
                if (parts[2] != "int" && parts[2] != "bool")
                    return "Choose int or bool as the result type.";
            }
            else
            {
                int result;
                for (const auto &arg : args)
                {
                    const auto kind = arg.section('@', 0, 0);
                    if (arg.startsWith("item@"))
                    {
                        const auto item = arg.mid(5);
                        if (item.trimmed() != item || item.isEmpty() || item.size() > 28 || item.contains('=') || item.contains('@'))
                            return "Use an item name of 1 to 28 characters without @, comma, = or |.";
                    }
                    else if (clip_arg::type(kind) && arg.contains('@'))
                    {
                        const auto clip = clip_arg::unpack(arg);
                        if (clip.startsWith("arg.") || clip_arg::literal(kind, clip) != arg)
                            return "Invalid audio argument.";
                        auto error = checkOperand(kind == "fx" ? "sound" : "music", clip);
                        if (!error.isEmpty())
                            return error;
                    }
                    else if (!CounterExpression(arg, {}).evaluate(false, result))
                        return "Use an expression or select a Music or Sound FX clip.";
                }
                if (!identifier(parts[2].startsWith("self.") ? parts[2].mid(5) : parts[2].startsWith("local.") ? parts[2].mid(6)
                                                                                                               : parts[2]))
                    return "Enter the counter that receives the result.";
            }
            return {};
        }
        if (op == "pressed" || op == "held" || op == "released" || op == "function" || op == "call")
            return identifier(value) ? QString() : "Enter a name with up to 20 letters, digits or underscores.";
        if (op == "animation" || op == "pose")
        {
            const auto name = value.section(op == "pose" ? ',' : '=', 0, 0);
            if (!QStringList{"idle", "walk", "run", "interact"}.contains(name))
                return "Use idle, walk, run or interact.";
            if (op == "pose")
                return number(value.section(',', 1), 1, 60000) ? QString() : "Use interact,400 (milliseconds).";
            const auto clip = value.section('=', 1);
            static const QRegularExpression frames(R"(\A[1-8]{1,8},[0-9]+\z)");
            return frames.match(clip).hasMatch() && number(clip.section(',', 1), 40, 2000) ? QString() : "Use walk=12,160 for frames 1 and 2 at 160 ms.";
        }
        if (op == "projectile") return tile_projectile::validate(value);
        if (op == "retryPost")
            return value.count(',') == 1 && number(value.section(',',0,0),0,TileGame::maxColumns-1) &&
                   number(value.section(',',1),0,TileGame::maxRows-2) ? QString() : "Use the checkpoint cell X,Y above solid ground.";
        if (op == "parallax")
            return value.count(',') == 1 && number(value.section(',',0,0),0,100) && number(value.section(',',1),0,48)
                ? QString() : "Use background speed (0–100 percent),rain streaks (0–48).";
        if (op == "travelPercent")
            return number(value, 1, 100) ? QString() : "Use a ground and patrol speed from 1 to 100 percent.";
        if (op == "stomp")
            return number(value, 1, 30) ? QString() : "Use a bounce speed from 1 to 30.";
        if (op == "stun")
            return value.count(',') == 1 && number(value.section(',',0,0),1,64) && number(value.section(',',1),1,60000)
                ? QString() : "Use radius in cells (1–64), duration in milliseconds (1–60000).";
        if (op == "zoom")
            return number(value, 50, 300) ? QString() : "Use 50 to 300 percent.";
        if (op == "gravity" || op == "friction" || op == "jump")
            return number(value, 0, 100) ? QString() : "Use a value from 0 to 100.";
        if (op == "velocity" || op == "acceleration")
        {
            const auto parts = value.split(',');
            if (parts.size() != 2 || value == "*,*")
                return "Use x,y such as 5,*";
            for (auto part : parts)
                if (part != "*" && !number(part, -100, 100))
                    return "Use -100 to 100, or * to leave one axis unchanged.";
            return {};
        }
        if (op == "flight")
        {
            const auto v = value.split(',');
            if (v.size() != 7 || !number(v[0],0,TileGame::maxColumns-1) || !number(v[1],0,63)
                || !number(v[2],1,TileGame::maxColumns) || !number(v[3],1,64)
                || !number(v[4],1-TileGame::maxColumns,TileGame::maxColumns-1) || !number(v[5],-63,63) || !number(v[6],1,60000))
                return "Use column,row,width,height,offset X,offset Y,milliseconds.";
            return {};
        }
        if (op == "pan" || op == "shake")
        {
            const bool pan = op == "pan";
            const auto fields = value.split(',');
            return fields.size() == (pan ? 3 : 2) && number(fields[0], 0, pan ? TileGame::maxColumns-1 : 4) && (!pan || number(fields[1], 0, 63)) && number(fields.last(), 1, 60000) ? QString() : pan ? "Use column,row,milliseconds."
                                                                                                                                                                                   : "Use cells (0–4),milliseconds.";
        }
        if (op == "health" || op == "healthBelow" || op == "hurtPlayer" || op == "recover")
            return number(value, 1, 9999) ? QString() : "Use a health amount from 1 to 9999.";
        if (op == "stream")
            return number(value, 4, 420) ? QString() : "Use a radius of 4 to 420 world units.";
        if (op == "budget")
            return number(value.section(',', 0, 0), 1, 120) && number(value.section(',', 1), 0, 65535)
                       ? QString()
                       : "Use target FPS,minimum free KB, for example 15,48.";
        if (op == "hud")
        {
            const auto fields = value.split('|');
            if (fields.size() != 5 || !identifier(fields[0]) ||
                !QStringList{"bar", "health", "counter", "text", "item", "icon", "wind"}.contains(fields[1]) ||
                fields[2].isEmpty() || fields[2].size() > 22 || !number(fields[3], 0, 300) || !number(fields[4], 0, 300))
                return "Use Design HUD to choose a label, content and position.";
            if (fields[1] == "wind" && ((fields[2] != "right" && fields[2] != "up") || fields[3].toInt() > 224))
                return "Wind needs direction right or up and X 0–224.";
            return {};
        }
        if (op == "clearHud")
            return identifier(value) ? QString() : "Enter a HUD label.";
        if (op == "sound" || op == "soundIdle" || op == "music" || op == "queueMusic" || op == "musicOnce")
        {
            if (value.startsWith("arg.") && identifier(value.mid(4)))
                return {};
            const auto parts = value.split('|');
            if (score::timed(value) && identifier(parts.first()))
            {
                score::Sequence sequence;
                if (auto issue = sequence.parse(value); !issue.isEmpty())
                    return issue;
                if ((op == "music" || op == "queueMusic") && !sequence.loopAudible())
                    return "Add a note inside the loop or use Play once.";
                return {};
            }
            if (parts.size() != 3 || !identifier(parts[0]) || !number(parts[1], 40, 2000))
                return "Use Track name|milliseconds|frequencies";
            const auto notes = parts[2].split(',');
            if (notes.size() > 32)
                return "Use up to 32 notes per track.";
            for (auto pitch : notes)
                if (pitch != "0" && !number(pitch, 40, 5000))
                    return "Use 40–5000 Hz or 0 for a rest.";
            return {};
        }
        if (op == "watch")
        {
            using namespace prop_trigger;
            const auto s = Spec::read(value);
            const auto d = definition(s.kind);
            if (d.key.isEmpty() || s.value() != value || !checkOperand("contact", s.owner).isEmpty())
                return "Choose a prop and configure its trigger.";
            auto valid = [](int v, bool used, int min, int max)
            { return used ? v >= min && v <= max : v == 0; };
            if (!valid(s.cm, d.fields & Range, 1, 100000) || !valid(s.angle, d.fields & Cone, 1, 360) ||
                !valid(s.ms, d.fields & Duration, 50, 3600000) || s.cooldown < 0 || s.cooldown > 3600000 ||
                (s.once != 0 && s.once != 1))
                return "Check distance, angle, interval and cooldown.";
            if (d.fields & Partner)
                return checkOperand("collision", s.owner + "|" + s.arg);
            if (d.fields & Name)
                return identifier(s.arg) ? QString() : QString("Use a name of 1–20 letters, digits or underscores starting with a letter or underscore.");
            return s.arg.isEmpty() ? QString() : QString("Unexpected trigger parameter.");
        }
        if (op == "collision" || op == "attach")
        {
            const auto ids = value.split('|');
            if (ids.size() != 2 || ids[0] == ids[1] || !checkOperand("contact", ids[0]).isEmpty() ||
                !checkOperand("contact", ids[1]).isEmpty())
                return "Pick two different props.";
            return {};
        }
        if (actorAction(op) && !actorDefault(op).isEmpty())
        {
            const auto parts = value.split('|');
            if (parts.size() != 2 || !checkOperand("contact", parts.first()).isEmpty())
                return "Pick a target and set its motion.";
            if (op == "lob")
            {
                const auto f = parts[1].split(',');
                if (f.size() != 9)
                    return "Provide X, Z, rise, arc, time, bounce, contact test, hit and miss.";
                int result;
                for (int j = 0; j < 7; ++j)
                    if (!CounterExpression(f[j], {}).evaluate(j == 6, result))
                        return "Check the lob expression in field " + QString::number(j + 1) + ".";
                if (f[6].contains("arg.") || f[6].contains("self.") || !identifier(f[7]) || !identifier(f[8]))
                    return "Use global counters for contact and two signal names.";
                return {};
            }
            if (op == "strike")
            {
                const auto f = parts[1].split(',');
                if (f.size() != 4 || !number(f[0], 1, 9999) || !number(f[1], 1, 9999) ||
                    (f[2].trimmed().isEmpty() || f[2].size() > 28) || (f[3] != "-" && !identifier(f[3])))
                    return "Use HP,damage,drop item,defeat signal. Use - for no drop or signal.";
                return {};
            }
            if (op == "guard")
            {
                auto path = parts[1].split(';');
                auto f = path.takeFirst().split(',');
                if ((f.size() != 6 && f.size() != 7) || !numeric(f[0], .1, 100) || !numeric(f[1], 1, 360) || !numeric(f[2], -360, 360) ||
                    !numeric(f[3], .1, 20) || !identifier(f[4]) || !identifier(f[5]))
                    return "Use distance,cone degrees,facing degrees,speed,seen signal,lost signal.";
                if (f.size() == 7 && !numeric(f[6], 0, 60))
                    return "Investigate for 0 to 60 seconds.";
                if (!path.isEmpty())
                    return checkOperand("route", parts[0] + "|" + f[3] + ";" + path.join(';'));
                return {};
            }
            if (op == "box")
            {
                auto f = parts[1].split(',');
                if (f.size() != 7 || !number(f[0], 1, 255) || !number(f[1], 0, 255) || !numeric(f[2], .01, 100) ||
                    !numeric(f[3], .01, 100) || !numeric(f[4], .01, 100) || !numeric(f[5], -100, 100) ||
                    !QStringList{"solid", "sensor", "platform"}.contains(f[6]))
                    return "Use layer,mask,width,height,depth,Y offset,solid/sensor/platform.";
                return {};
            }
            if (op == "machine")
            {
                auto rows = parts[1].split(';');
                if (rows.size() < 2 || rows.size() > 17 || !identifier(rows.takeFirst()))
                    return "Choose an initial state and 1–16 transitions.";
                QSet<QString> seen;
                for (auto row : rows)
                {
                    auto f = row.split(',');
                    if (f.size() != 5 || !identifier(f[0]) || !identifier(f[1]) || !identifier(f[2]) ||
                        (f[3] != "-" && !identifier(f[3])) || !number(f[4], 0, 255))
                        return "Use from,event,to,function,pose. A dash skips the function.";
                    auto k = f[0] + "," + f[1];
                    if (seen.contains(k))
                        return "Use each state and event pair once.";
                    seen.insert(k);
                }
                return {};
            }
            if (op == "invoke" || op == "notify")
                return identifier(parts[1]) ? QString() : "Enter a function or event name.";
            if (op == "route")
            {
                auto path = parts[1].split(';');
                if (path.size() < 3 || path.size() > 33)
                    return "Place 2 to 32 waypoints.";
                bool ok;
                const double speed = path.takeFirst().toDouble(&ok);
                if (!ok || !(speed > 0 && speed <= 40))
                    return "Set speed above 0 and at most 40.";
                for (auto point : path)
                    if (!checkOperand("enter", point + ",1,1").isEmpty())
                        return "Use speed;x,z;x,z with valid coordinates.";
                return {};
            }
            const auto args = parts[1].split(',');
            const bool ranged = op == "wander" || op == "chase" || op == "flee";
            if (args.size() != actorDefault(op).count(',') + 1)
                return "Expected values like " + actorDefault(op);
            for (int i = 0; i < args.size(); ++i)
            {
                bool ok;
                const double n = args[i].toDouble(&ok);
                const bool speed = i == args.size() - 1 && (ranged || op == "navigate" || op == "follow" || op == "patrol");
                if (!ok || !std::isfinite(n) || std::abs(n) > 1000 || (speed && (n <= 0 || n > 40)) ||
                    (ranged && i == 0 && n <= 0))
                    return "Check motion values. Radius and speed must be positive, speed at most 40.";
            }
            return {};
        }
        if (objectAction(op) || interactionTrigger(op) || op == "contact")
        {
            const auto id = QUuid(value);
            return !id.isNull() && id.toString(QUuid::WithoutBraces) == value ? QString() : "Pick a target prop.";
        }
        if (op == "enter" || op == "leave")
        {
            const auto rect = value.split(',');
            if (rect.size() != 4)
                return "Use x,z,width,depth, for example 0,0,2,2.";
            for (int i = 0; i < 4; i++)
            {
                bool ok;
                const auto v = rect[i].toDouble(&ok);
                if (!ok || !std::isfinite(v) || std::abs(v) > 1000 || (i >= 2 && v <= 0))
                    return "Use coordinates within ±1000 and positive zone dimensions.";
            }
            return {};
        }
        if (op == "choice")
        {
            const auto parts = value.split('=');
            if (parts.size() != 2 || !identifier(parts[0]) || !number(parts[1], 1, 4))
                return "Use question=option, for example shop=1.";
        }
        if (op == "flag" || op == "setFlag" || op == "clearFlag")
        {
            if (!identifier(value.startsWith("local.") ? value.mid(6) : value))
                return "Use a flag name such as ready or local.ready.";
        }
        if ((op == "emit" || op == "signal" || op == "save" || op == "load") && !identifier(value))
            return "Use a name such as shop or slot1 (up to 20 letters, digits or underscores).";
        if (op == "seed" && !number(value, 1, 65535))
            return "Use a seed from 1 to 65535.";
        if (op == "chance" && !number(value, 0, 100))
            return "Use a percentage from 0 to 100.";
        if (op == "ask" || op == "loot")
        {
            const auto parts = value.split('|');
            const bool ask = op == "ask";
            if (parts.size() < (ask ? 4 : 2) || parts.size() > (ask ? 6 : 8) || (ask && !identifier(parts[0])))
                return ask ? "Use name|Question|Answer 1|Answer 2 with 2 to 4 answers." : "Use 2 to 8 items, for example Coin|Key.";
            for (const auto &part : parts)
                if (part.trimmed().isEmpty() || part != part.trimmed() || part.size() > (ask ? 22 : 28))
                    return "Check the length and spacing of each option.";
            return {};
        }
        if (op == "grant" && value.contains("=arg."))
        {
            if (value.startsWith("arg.") && identifier(value.section('=', 0, 0).mid(4)) &&
                identifier(value.section('=', 1).mid(4)))
                return {};
            return "Use arg.item=arg.quantity with an item and an integer input.";
        }
        if (op == "grant" || op == "count" || op == "consume" || op == "trade")
        {
            const auto parts = value.split('|');
            if (parts.size() != (op == "trade" ? 2 : 1))
                return "Use cost and reward, for example Coin=2|Pass=1.";
            for (const auto &part : parts)
            {
                const auto name = part.section('=', 0, 0);
                if (name.trimmed().isEmpty() || name.trimmed() != name || name.size() > 28 || !number(part.section('=', 1), 1, 9999))
                    return "Use Item=quantity, from 1 to 9999.";
            }
            return {};
        }
        if ((op == "score" || op == "shield") && !number(value, 0, 400))
            return "Use a whole number from 0 to 400.";
        if (op == "heal" && !number(value, 1, 50))
            return "Heal needs a whole number from 1 to 50.";
        if ((op == "cancel" || op == "running" || op == "timer") && !identifier(value))
            return "Enter a timer name such as bell.";
        if (op == "cooldown" || op == "after" || op == "every")
        {
            if (!identifier(value.section('=', 0, 0)) || !number(value.section('=', 1), 1, 3600000))
                return "Use name=milliseconds, for example bell=1000 (1 to 3600000 ms).";
        }
        if (op == "equals" || op == "atleast" || op == "below" || op == "set" || op == "add")
        {
            static const QRegularExpression counter(R"(\A[A-Za-z_][A-Za-z0-9_]{0,19}=-?(?:0|[1-9][0-9]{0,5})\z)");
            if (!counter.match(value.startsWith("local.") ? value.mid(6) : value.startsWith("self.") ? value.mid(5)
                                                                                                     : value)
                     .hasMatch())
                return "Use name=number, for example coins=3 (up to six digits).";
            return {};
        }
        if (op == "ask" || op == "loot" || op == "trade" || op == "count" || op == "grant" || op == "consume")
            return {};
        const int limit = op == "message" || op == "finish" || op == "fail" ? 36 : 28;
        if (value.size() > limit)
            return QString("Keep the value within %1 characters.").arg(limit);
        return {};
    }

    QString checkRow(const QJsonArray &row, const RuleVocabulary &v, const QJsonArray &validatedChain)
    {
        if (row.size() != 5 && row.size() != 7)
            return "Expected one action and an optional Else action.";
        QStringList r;
        for (int i = 0; i < row.size(); ++i)
        {
            if (!row[i].isString() && !(i == 2 && row[1] == "chain"))
                return "Invalid gameplay rule value.";
            r << row[i].toString();
        }
        const auto event = r[0].section(':', 0, 0);
        if (!v.triggers.contains(event))
            return "Choose a valid trigger.";
        if (namedTrigger(event))
        {
            const auto error = checkOperand(event, r[0].section(':', 1));
            if (!error.isEmpty())
                return error;
        }
        else if (event != r[0])
            return "Unexpected trigger value.";
        if (usesAction(row, "allow") && event != "object")
            return "Allow requires an object event.";
        if (usesAction(row, "remember") && (event != "start" || r[1] != "always"))
            return "Remember room requires Game starts → Always.";
        if ((usesAction(row, "stream") || usesAction(row, "budget")) && (event != "start" || r[1] != "always"))
            return "Streaming and budget nodes require Game starts → Always.";
        if (r.size() == 7 && r[1] == "always")
            return "Else requires a condition.";
        if (r[1] == "chain")
        {
            const auto chain = row[2].toArray();
            if (chain.isEmpty())
                return "Connect a condition.";
            bool gated = false;
            if (chain != validatedChain)
                for (const auto &value : chain)
                {
                    if (gated)
                        return "Place Do Once last so a failed requirement leaves the gate open.";
                    const auto part = value.toArray();
                    if (part.size() != 3 || !part[2].isString() ||
                        (part[0] != "AND" && part[0] != "OR" && part[0] != "AND NOT" && part[0] != "OR NOT"))
                        return "Invalid condition connection.";
                    const auto test = part[1].toString();
                    if (test == "once")
                    {
                        gated = true;
                        if (part[0] != "AND")
                            return "Join Do Once with AND after the other conditions.";
                    }
                    if (!v.tests.contains(test) || test == "always")
                        return "Choose a test other than Always for each linked condition.";
                    const auto error = checkOperand(test, part[2].toString());
                    if (!error.isEmpty())
                        return error;
                }
        }
        else
        {
            if (!v.tests.contains(r[1]))
                return "Unknown condition.";
            const auto error = checkOperand(r[1], r[2]);
            if (!error.isEmpty())
                return error;
        }
        for (int i = 3; i < r.size(); i += 2)
        {
            if (!v.actions.contains(r[i]))
                return "Unknown action.";
            const auto error = checkOperand(r[i], r[i + 1]);
            if (!error.isEmpty())
                return error;
        }
        return {};
    }
}

namespace logic::node_code
{
    QString operandIssue(const QString &op, const QString &value) { return checkOperand(op, value); }
}

bool validAction(const QString &name) { return identifier(name); }

bool usesAction(const QJsonArray &rule, const QString &action)
{
    return rule.at(3) == action || (rule.size() == 7 && rule.at(5) == action);
}

QString validateRules(const QJsonArray &rules, GameKind kind)
{
    const RuleVocabulary v(kind);
    QHash<QString, QString> signatures;
    QSet<QString> returns;
    QSet<QUuid> parents, children;
    QJsonArray validatedChain;
    for (int i = 0; i < rules.size(); ++i)
    {
        const auto row = rules.at(i).toArray();
        const auto error = checkRow(row, v, validatedChain);
        if (row[1] == "chain")
            validatedChain = row[2].toArray();
        if (!error.isEmpty())
            return QString("Rule %1 — %2").arg(i + 1).arg(error);
        const auto event = row[0].toString();
        for (int j = 3; j < row.size(); j += 2)
            if (row[j] == "attach")
            {
                const auto pair = row[j + 1].toString().split('|');
                const QUuid child(pair.first()), parent(pair.last());
                if (event != "start" || row[1] != "always" || child == parent || parents.contains(child) ||
                    children.contains(child) || children.contains(parent))
                    return "Attach each child once at unconditional Start. Nested attachments are unavailable.";
                children.insert(child);
                parents.insert(parent);
            }
        const auto spec = event.section(':', 1);
        if (event.startsWith("function:"))
        {
            auto name = spec.section('|', 0, 0);
            if (signatures.contains(name) && signatures[name] != spec)
                return "Conflicting function signatures for " + name;
            signatures[name] = spec;
        }
        if (usesAction(row, "return"))
        {
            if (!event.startsWith("function:") || !spec.contains('|'))
                return "Connect Return value to a typed Function entry.";
            if (row[1] == "always" || (row[3] == "return" && row[5] == "return"))
                returns.insert(spec);
        }
    }

    for (auto spec : signatures)
        if (spec.contains('|') && !returns.contains(spec))
            return "Add an unconditional Return value to " + spec.section('|', 0, 0);
    validatedChain = {};
    QString validatedEvent;
    for (auto v : rules)
    {
        auto row = v.toArray();
        const auto event = row[0].toString();
        const auto params = event.startsWith("function:") ? event.section('|', 1, 1).split(',') : QStringList{};
        auto checkArgs = [&](const QString &expression) -> QString
        {
            static const QRegularExpression arg(R"(\barg\.([A-Za-z_][A-Za-z_0-9]*))");
            auto it = arg.globalMatch(expression);
            while (it.hasNext())
            {
                auto name = it.next().captured(1);
                if (!params.contains(name + ":int") && !params.contains(name + ":bool"))
                    return "Unknown parameter arg." + name;
            }
            return {};
        };
        auto tests = row[1] == "chain" ? row[2].toArray() : QJsonArray{QJsonValue(QJsonArray{"AND", row[1], row[2]})};
        if (event != validatedEvent || tests != validatedChain)
        {
            for (auto test : tests)
                if (test.toArray()[1] == "compare")
                {
                    auto error = checkArgs(test.toArray()[2].toString());
                    if (!error.isEmpty())
                        return error;
                }
            validatedEvent = event;
            validatedChain = tests;
        }

        for (int i = 3; i < row.size(); i += 2)
        {
            const auto op = row[i].toString(), value = row[i + 1].toString();
            if (op == "grant" && value.contains("=arg.") &&
                (!params.contains(value.section('=', 0, 0).mid(4) + ":item") ||
                 !params.contains(value.section('=', 1).mid(4) + ":int")))
                return "Give quantity needs a matching item and integer parameter.";
            if (!clip_arg::kind(op).isEmpty() && value.startsWith("arg.") &&
                !params.contains(value.mid(4) + ":" + clip_arg::kind(op)))
                return "Use a matching " + clip_arg::kind(op) + " parameter for " + value;
            if (op == "calc" || op == "return" || op == "lob")
            {
                auto error = checkArgs(op == "lob" ? value.section('|', 1).section(',', 0, 5) : value);
                if (!error.isEmpty())
                    return error;
            }
            if (op != "call" && op != "invoke")
                continue;
            const auto call = op == "invoke" ? value.section('|', 1) : value;
            const auto name = call.section('|', 0, 0), spec = signatures.value(name);
            if (call.contains('|') != spec.contains('|') ||
                (call.contains('|') && call.section('|', 1, 1).count(',') != spec.section('|', 1, 1).count(',')))
                return "Check argument count and result counter for " + name;
            if (!spec.contains('|'))
                continue;
            const auto signature = spec.section('|', 1, 1).split(',');
            const auto args = call.section('|', 1, 1).split(',');
            for (int j = 0; j < signature.size(); ++j)
            {
                const auto type = signature[j].section(':', 1);
                const auto &arg = args[j];
                if (type == "item" || clip_arg::type(type))
                {
                    if (arg.startsWith(type + "@"))
                        continue;
                    if (arg.startsWith("arg.") && params.contains(arg.mid(4) + ":" + type))
                        continue;
                    return "Choose a matching " + type + " input for " + name + "." + signature[j];
                }
                if (arg.contains('@'))
                    return "Expected a number for " + name + "." + signature[j];
                auto error = checkArgs(arg);
                if (!error.isEmpty())
                    return error;
            }
        }
    }
    return {};
}

void PlayState::startMusic(const QString &clip, bool once)
{
    music = clip;
    musicOnce = once;
    musicPaused = false;
    musicTime = markerBeats = fadeLeft = 0;
    musicGain = 100;
    queuedMusic.clear();
    ++musicSerial;
}

QString PlayState::requestEffect(const QString &clip, bool idleOnly)
{
    const bool busy = effectLeft > 0;
    const bool skip = effectCooldowns.contains(clip) ||
                      (busy && (idleOnly || nextPriority < effectPriority || (ignoreRepeat && clip == effect)));
    const auto previous = effect;
    if (!skip)
    {
        effect = clip;
        effectLeft = score::duration(clip);
        effectPriority = nextPriority;
        if (nextCooldown)
            effectCooldowns[clip] = nextCooldown;
        ++effectSerial;
    }
    nextPriority = nextCooldown = 0;
    ignoreRepeat = false;
    if (skip)
    {
        effectDecision = "Skipped " + clip.section('|', 0, 0);
        return "fxSkipped";
    }
    if (busy)
    {
        effectDecision = "Interrupted " + previous.section('|', 0, 0) + " with " + clip.section('|', 0, 0);
        return "fxInterrupted";
    }
    return {};
}

void PlayState::advance(int ms, const std::function<void(const QString &)> &fire,
                        const std::function<void(const QString &, QUuid)> &owned)
{
    windPhase = (windPhase + ms) % 720;
    // Rules follow game time, including on silent targets. Collect the due
    // events before dispatch so a newly started clip never consumes this frame.
    QStringList audio;
    for (auto i = effectCooldowns.begin(); i != effectCooldowns.end();)
    {
        i.value() -= ms;
        if (i.value() <= 0)
            i = effectCooldowns.erase(i);
        else
            ++i;
    }
    if (effectLeft > 0 && (effectLeft = qMax(0, effectLeft - ms)) == 0)
    {
        effect.clear();
        effectPriority = 0;
        audio << "fxEnd";
    }
    if (!musicPaused && !music.isEmpty())
    {
        const bool arranged = score::timed(music);
        const int step = music.section('|', 1, 1).toInt();
        const int length = arranged ? (musicOnce ? score::duration(music) : 0) : step * (1 + music.count(','));
        int end = musicTime + (fadeLeft && !fadeTo ? qMin(ms, fadeLeft) : ms);
        if (musicOnce)
            end = qMin(length, end);
        const int quarter = arranged ? music.section('|', 2, 2).section(':', 0, 0).toInt() : 4000 * step;
        if (quarter > 0)
        {
            const int before = qint64(musicTime) * 1000 / quarter;
            const int after = qint64(end) * 1000 / quarter;
            const int bar = before - before % 4 + 4;
            const bool change = !queuedMusic.isEmpty() && after >= bar;
            const int last = change ? bar : after;
            for (int i = before + 1; i <= last && audio.size() < 16; ++i)
            {
                audio << "musicBeat";
                if (i % 4 == 0)
                    audio << "musicBar";
            }
            if (markerBeats)
            {
                markerBeats = qMax(0, markerBeats - (last - before));
                if (!markerBeats)
                    audio << "musicCue";
            }
            bool faded = false;
            if (fadeLeft)
            {
                fadeLeft = qMax(0, fadeLeft - ms);
                musicGain = (fadeFrom * fadeLeft + fadeTo * (fadeLength - fadeLeft)) / fadeLength;
                faded = !fadeLeft && !fadeTo;
            }
            musicTime = arranged ? end : end % (length * 16);
            const bool finished = musicOnce && end == length;
            if (finished)
                audio << "musicEnd";
            if (change || finished || faded)
                startMusic(queuedMusic);
        }
    }
    // During a cutscene, keep the mix moving and suspend gameplay events.
    if (!room.cut.isEmpty())
        return;
    QList<QPair<int, QString>> due;
    for (auto it = timers.begin(); it != timers.end(); ++it)
    {
        it->remaining -= ms;
        if (it->remaining <= 0)
            due.append({it->remaining, it.key()});
    }
    for (const auto &event : audio)
    {
        fire(event);
        if (!dialogue.isEmpty() || !room.panel.isEmpty())
            return;
    }
    std::sort(due.begin(), due.end());
    for (const auto &entry : due)
    {
        // An earlier event may have cancelled or replaced this timer.
        auto it = timers.find(entry.second);
        if (it == timers.end() || it->remaining > 0)
            continue;
        if (it->interval)
            it->remaining = it->interval + it->remaining % it->interval;
        else
            timers.erase(it);
        const auto &key = entry.second;
        if (key.startsWith('@'))
        {
            const auto event = "timer:" + key.mid(38);
            if (owned)
                owned(event, QUuid(key.mid(1, 36)));
            else
                fire(event);
        }
        else
            fire("timer:" + key);
        if (!dialogue.isEmpty() || !room.panel.isEmpty())
            break;
    }
}

QString PlayState::setDebugCounter(const QString &name, int value)
{
    const auto arg = name + "=" + QString::number(value);
    if (!validateRules(QJsonArray{QJsonValue(QJsonArray{"start", "always", "", "set", arg})}, GameKind::Tiles).isEmpty())
        return "Enter a valid counter name and value.";
    counters[name] = value;
    record("Debugger   " + arg);
    return {};
}

void PlayState::record(const QString &line)
{
    if (executionLog.isEmpty() || executionLog.first() != line)
    {
        executionLog.prepend(line);
        if (executionLog.size() > 120)
            executionLog.removeLast();
    }
    recent.prepend(line);
    if (recent.size() > 8)
        recent.removeLast();
}

void PlayState::track(const QString &name)
{
    tracked = name;
    if (!objectives.contains(tracked))
        tracked = objectives.isEmpty() ? QString() : objectives.firstKey();
    if (tracked.isEmpty())
        hud.remove("Objective");
    else
        hud["Objective"] = "Objective|text|" + objectives.value(tracked) + "|4|28";
}

void PlayState::inherit(const QJsonObject &carry, QSet<QString> &items)
{
    const auto counts = carry["counters"].toObject(), bag = carry["bag"].toObject();
    for (const auto &entry : carry["carry"].toString().split(',', Qt::SkipEmptyParts))
    {
        const auto kind = entry.trimmed().section(':', 0, 0), name = entry.trimmed().section(':', 1);
        if (kind == "item" && bag.contains(name))
            give(items, name, bag[name].toInt());
        if (kind == "flag" && carry["flags"].toArray().contains(name))
            flags.insert(name);
        if (kind == "counter" && counts.contains(name))
            counters[name] = counts[name].toInt();
        if (kind == "quest" && counts.contains("$" + name))
        {
            counters["$" + name] = counts["$" + name].toInt();
            const auto label = carry["objectives"].toObject()[name].toString();
            if (!label.isEmpty())
                objectives[name] = label;
        }
    }
    if (!objectives.isEmpty())
        track(carry["tracked"].toString());
}

QString PlayState::describe(const QSet<QString> &items) const
{
    QStringList held = items.values();
    held.sort();
    for (auto &item : held)
        if (quantity(items, item) > 1)
            item += " × " + QString::number(quantity(items, item));
    QStringList lines{"Inventory   " + (held.isEmpty() ? QString("—") : held.join(", ")), "", "Counters"};
    for (auto i = objectives.begin(); i != objectives.end(); ++i)
        lines << (tracked == i.key() ? "★ " : "  ") + i.key() + " · " + i.value();
    if (counters.isEmpty())
        lines << "—";
    for (auto it = counters.cbegin(); it != counters.cend(); ++it)
        lines << it.key() + " = " + QString::number(it.value());
    lines << QString("Health   %1 / %2").arg(hp).arg(maxHp);
    if (!music.isEmpty())
        lines << "Music   " + music.section('|', 0, 0) + (musicPaused ? " (paused)" : musicOnce ? " (once)"
                                                                                                : " (loop)");
    if (!queuedMusic.isEmpty())
        lines << "Queued   " + queuedMusic.section('|', 0, 0);
    if (fadeLeft)
        lines << QString("Music level   %1%").arg(musicGain);
    if (markerBeats)
        lines << QString("Marker in %1 beats").arg(markerBeats);
    if (!effectDecision.isEmpty())
        lines << effectDecision;
    if (effectLeft > 0)
        lines << "Sound FX   " + effect.section('|', 0, 0);
    if (!flags.isEmpty())
        lines << "" << "Flags   " + flags.values().join(", ");
    if (!dialogue.isEmpty())
        lines << "Question   " + dialogue[1];
    if (!checkpoint.isEmpty())
        lines << "Checkpoint active";
    if (!timers.isEmpty())
        lines << "" << "Timers";
    for (auto it = timers.cbegin(); it != timers.cend(); ++it)
        lines << it.key() + " = " + QString::number(it->remaining) + " ms" + (it->interval ? " (repeat)" : "");
    lines << "" << "Recent events · newest first";
    if (recent.isEmpty())
        lines << "—";
    lines << recent;
    return lines.join('\n');
}

bool RuleContext::run(const QJsonArray &rules, const QString &trigger, PlayState &state, const QMap<QString, int> *parameters, int *output, const QMap<QString, QString> *clips)
{
    state.indexRules(rules);
    auto transition = [&](QUuid id, const QString &event)
    {
        const auto old = state.room.machines.value(id).state;
        auto fn = state.room.transition(id, event);
        const auto next = state.room.machines.value(id).state;
        if (notifyProp && old != next)
        {
            notifyProp("stateOut", id, old);
            notifyProp("stateIn", id, next);
        }
        return fn;
    };
    auto &counters = state.counters;
    auto prefix = [&]()
    { return instance.isNull() ? QString("self.") : "@" + instance.toString(QUuid::WithoutBraces) + "."; };
    auto scoped = [&](QString k)
    { return k.startsWith("self.") ? prefix() + k.mid(5) : k; };
    // As in the SD player, calls are synchronous but signals wait for the
    // triggering event to finish. A typed return exits only its own frame.
    QStringList events{trigger};
    if (!instance.isNull() && (trigger.startsWith("contact:") || trigger.startsWith("collision:") || trigger.startsWith("object:")))
    {
        auto fn = transition(instance, trigger.startsWith("contact:") ? "touch" : trigger.startsWith("collision:") ? "hit"
                                                                                                                   : "use");
        if (!fn.isEmpty())
            events.prepend("function:" + fn);
    }
    const int initial = events.size() - 1;
    bool allowed = true, overflow = false, asking = false;
    QString question;
    auto enqueue = [&](const QString &event)
    {
        if (events.size() < initial + 1 + 32)
            events << event;
        else
        {
            if (!overflow)
                state.record("Signal limit reached");
            overflow = true;
        }
    };
    auto dispatch = [&](auto &dispatch, QString event, bool countCall, const QMap<QString, int> *parameters = nullptr,
                        int *output = nullptr, const QMap<QString, QString> *clips = nullptr) -> bool
    {
        if (countCall && ++calls > 32)
        {
            state.record("Function limit reached");
            return false;
        }
        // One shared Do Once output compiles to several ordered rows. Keep
        // its decision local to this dispatch, including across nested calls.
        QHash<QString, QJsonValue> admitted;
        if (notifyProp && (event == "start" || event == "revisit" || event.startsWith("timer:") || event.startsWith("signal:")))
            notifyProp(event.section(':', 0, 0), event.startsWith("timer:") ? instance : QUuid(), event.section(':', 1));
        const auto indices = state.byTrigger.value(event);
        if (indices.isEmpty() && event.startsWith("function:"))
            state.record("Missing handler for " + event);
        for (int index : indices)
        {
            const auto r = rules.at(index - 1).toArray();
            QStringList failures;
            auto evaluate = [&](const QString &test, const QString &value) -> bool
            {
                if (test == "stage")
                    return counters.value("$" + value.section('=', 0, 0)) == value.section('=', 1).toInt();
                if (test == "inState")
                    return state.room.machines.value(instance).state == value;
                if (test == "compare")
                {
                    int result;
                    return CounterExpression(value, counters, prefix(), parameters).evaluate(true, result) && result;
                }
                if (test == "once")
                    return counters.value(scoped(value)) == 0;
                if (test == "cooldown")
                    return !state.timers.contains(PlayState::timerKey(value.section('=', 0, 0), instance));
                if (test == "always")
                    return true;
                if (test == "healthBelow")
                    return state.hp < value.toInt();
                if (test == "flag")
                    return state.flags.contains(value);
                if (test == "chance")
                    return state.roll(100) < value.toInt();
                if (test == "count")
                    return state.quantity(items, value.section('=', 0, 0)) >= value.section('=', 1).toInt();
                if (test == "musicPlaying")
                    return !state.music.isEmpty() && !state.musicPaused;
                if (test == "fxPlaying")
                    return state.effectLeft > 0;
                if (test == "running")
                    return state.timers.contains(state.activeTimer(value, instance));
                if (test == "has")
                    return items.contains(value);
                if (test == "lacks")
                    return !items.contains(value);
                if (test == "score")
                    return score == value.toInt();
                if (test == "shield")
                    return shield && *shield == value.toInt();
                const int count = counters.value(scoped(value.section('=', 0, 0))), limit = value.section('=', 1).toInt();
                return test == "equals" ? count == limit : test == "atleast" ? count >= limit
                                                                             : count < limit;
            };
            auto matches = [&](const QString &test, const QString &value, bool invert = false)
            {
                const bool result = evaluate(test, value) != invert;
                if (result)
                    return true;
                const auto name = value.section('=', 0, 0);
                QString actual;
                if (test == "count" || test == "has" || test == "lacks")
                    actual = QString::number(state.quantity(items, name));
                else if (test == "healthBelow")
                    actual = QString::number(state.hp);
                else if (test == "flag")
                    actual = state.flags.contains(name) ? "on" : "off";
                else if (test == "stage")
                    actual = QString::number(counters.value("$" + name));
                else if (test == "inState")
                    actual = state.room.machines.value(instance).state;
                else if (test == "running" || test == "cooldown")
                    actual = state.timers.contains(state.activeTimer(name, instance)) ? "running" : "stopped";
                else if (test == "score")
                    actual = QString::number(score);
                else if (test == "shield" && shield)
                    actual = QString::number(*shield);
                else if (test == "equals" || test == "atleast" || test == "below")
                    actual = QString::number(counters.value(scoped(name)));
                else
                    actual = invert ? "true" : "false";
                failures << (invert ? "NOT " + test : test) + " " + value + " · actual " + actual;
                return false;
            };
            const auto chain = r[2].toArray();
            QString gate;
            if (r[1] == "once")
                gate = scoped(r[2].toString());
            else if (!chain.isEmpty() && chain.last().toArray()[1] == "once")
                gate = scoped(chain.last().toArray()[2].toString());
            bool passed = !gate.isEmpty() && admitted.value(gate) == r[2];
            if (!passed)
            {
                QStringList cooldowns;
                if (r[1] == "chain")
                {
                    for (int i = 0; i < chain.size(); ++i)
                    {
                        const auto part = chain[i].toArray();
                        const auto join = part[0].toString();
                        const auto op = part[1].toString(), value = part[2].toString();
                        const bool either = join.startsWith("OR"), invert = join.endsWith("NOT");
                        const bool result = matches(op, value, invert);
                        if (op == "cooldown" && result && !invert && (!either || !passed))
                            cooldowns << value;
                        passed = !i ? result : either ? passed || result
                                                      : passed && result;
                        if (!passed)
                            cooldowns.clear();
                    }
                }
                else
                {
                    passed = matches(r[1].toString(), r[2].toString());
                    if (passed && r[1] == "cooldown")
                        cooldowns << r[2].toString();
                }
                // Commit before an action can re-enter the gate through a call.
                if (passed && !gate.isEmpty())
                {
                    counters[gate] = 1;
                    admitted.insert(gate, r[2]);
                }
                for (const auto &value : cooldowns)
                    state.timers[PlayState::timerKey(value.section('=', 0, 0), instance)] = {value.section('=', 1).toInt(), 0};
            }
            if (!passed && event.startsWith("object:"))
                allowed = false;
            if (!passed)
                state.record(QString("#%1 %2 · expected %3").arg(index).arg(event, failures.join(", ")));
            if (!passed && r.size() < 7)
                continue;
            const int branch = passed ? 3 : 5;
            const auto action = r[branch].toString();
            auto arg = r[branch + 1].toString();
            if (action == "grant" && arg.contains("=arg."))
            {
                if (!clips || !parameters)
                    return false;
                const auto item = clips->value(arg.section('=', 0, 0).mid(4));
                const int count = parameters->value(arg.section('=', 1).mid(4));
                if (item.isEmpty() || count < 1 || count > 9999)
                    continue;
                arg = item + "=" + QString::number(count);
            }
            if (arg.startsWith("arg.") && !clip_arg::kind(action).isEmpty())
            {
                if (!clips || !clips->contains(arg.mid(4)))
                    return false;
                arg = clips->value(arg.mid(4));
            }
            state.traceRow = index;
            state.traceElse = !passed;
            const auto detail = action == "cutscene" ? cutscene::read(arg)["name"].toString() : (action == "sound" || action == "soundIdle" || action == "music" || action == "queueMusic" || action == "musicOnce") ? arg.section('|', 0, 0)
                                                                                                                                                                                                                     : arg;
            if (beforeAction)
                beforeAction(index, event + " → " + action + " " + detail);
            state.record(QString("#%1  %2 → %3%4 %5").arg(index).arg(event, passed ? "" : "Else ", action, detail));
            QElapsedTimer cost;
            if (state.profiler.enabled)
                cost.start();
            const auto recordCost = qScopeGuard([&]
                                                {
            if(cost.isValid()) {
                auto &entry=state.profiler.costs[index];
                entry.first+=cost.nsecsElapsed();++entry.second;
            } });
            if (action == "quest")
            {
                auto f = arg.split('|');
                const auto key = "$" + f[0];
                if (counters.value(key) == f[1].toInt())
                {
                    counters[key] = f[2].toInt();
                    if (f[3] == "-")
                        state.objectives.remove(f[0]);
                    else
                        state.objectives[f[0]] = f[3];
                    state.track(state.tracked);
                    if (f[4] != "-")
                        state.give(items, f[4]);
                }
            }
            else if (action == "trackQuest")
            {
                if (state.objectives.contains(arg))
                    state.track(arg);
            }
            else if (action == "remember")
                state.remember = true;
            else if (action == "cutscene")
            {
                if (state.room.cut.isEmpty())
                {
                    state.room.cut = cutscene::read(arg);
                    state.room.cutTime = -1;
                }
            }
            else if (action == "cameraPath")
                state.room.startCamera(arg);
            else if (action=="lowPower")
                state.lowPower=arg;
            else if (action=="getSetting")
                state.counters[arg]=state.setting(arg);
            else if (action=="setSetting" || action=="deleteSetting")
                state.record(state.changeSetting(action,arg) ? "Settings saved" : "Settings failed");
            else if (action == "profile")
            {
                state.profiler = {};
                state.profiler.enabled = arg == "on";
            }
            else if (action == "body" || action == "leap" || action == "rig" || action == "particles" || action == "panel")
            {
                if (action == "rig")
                {
                    state.room.from = state.room.view(state.playerPose);
                    state.room.startCamera({});
                }
                state.room.command(action, arg);
                if (action == "panel")
                    return false;
            }
            else if (action == "bind")
                state.controls.bind(arg);
            else if (action == "calc")
            {
                int result;
                if (CounterExpression(arg.section('=', 1), counters, prefix(), parameters).evaluate(false, result))
                    counters[scoped(arg.section('=', 0, 0))] = result;
            }
            else if (action == "return")
            {
                if (output)
                    CounterExpression(arg, counters, prefix(), parameters).evaluate(false, *output);
                return true;
            }
            else if (action == "call")
            {
                if (!arg.contains('|'))
                {
                    if (!dispatch(dispatch, "function:" + arg, true))
                        return false;
                }
                else
                {
                    const auto signature = state.functionSignatures.value(arg.section('|', 0, 0));
                    const auto names = signature.section('|', 1, 1).split(',');
                    const auto expressions = arg.section('|', 1, 1).split(',');
                    if (signature.isEmpty() || names.size() != expressions.size())
                        return false;
                    QMap<QString, int> locals;
                    QMap<QString, QString> tracks;
                    for (int j = 0; j < names.size(); ++j)
                    {
                        const auto type = names[j].section(':', 1);
                        if (type == "item" || clip_arg::type(type))
                        {
                            const auto &expr = expressions[j];
                            const auto key = names[j].section(':', 0, 0);
                            if (expr.startsWith("arg."))
                            {
                                if (!clips || !clips->contains(expr.mid(4)))
                                    return false;
                                tracks[key] = clips->value(expr.mid(4));
                            }
                            else
                                tracks[key] = type == "item" ? expr.mid(5) : clip_arg::unpack(expr);
                            continue;
                        }
                        int value;
                        if (!CounterExpression(expressions[j], counters, prefix(), parameters).evaluate(false, value))
                            return false;
                        locals[names[j].section(':', 0, 0)] = names[j].endsWith(":bool") ? int(value != 0) : value;
                    }
                    int result = 0;
                    if (!dispatch(dispatch, signature, true, &locals, &result, &tracks))
                        return false;
                    counters[scoped(arg.section('|', 2))] = signature.endsWith("|bool") ? int(result != 0) : result;
                }
            }
            else if (action == "after" || action == "every")
            {
                const int ms = arg.section('=', 1).toInt();
                state.timers.insert(PlayState::timerKey(arg.section('=', 0, 0), instance), {ms, action == "every" ? ms : 0});
            }
            else if (action == "cancel")
                state.timers.remove(state.activeTimer(arg, instance));
            else if (action == "set" || action == "add")
            {
                auto &count = counters[scoped(arg.section('=', 0, 0))];
                count = std::clamp((action == "add" ? count : 0) + arg.section('=', 1).toInt(), -999999, 999999);
            }
            else if (action == "message")
            {
                message = arg;
                notified = true;
            }
            else if (action == "chime")
                chime = true;
            else if (action == "setFlag")
                state.flags.insert(arg);
            else if (action == "clearFlag")
                state.flags.remove(arg);
            else if (action == "emit")
            {
                enqueue("signal:" + arg);
            }
            else if (action == "ask")
            {
                asking = true;
                if (question.isEmpty())
                    question = arg;
                else
                    state.record("Question already pending");
                return false;
            }
            else if (action == "seed")
                state.random = arg.toUInt();
            else if (action == "loot")
            {
                const auto options = arg.split('|');
                state.give(items, options[state.roll(options.size())]);
            }
            else if (action == "give")
                state.give(items, arg);
            else if (action == "take")
                state.give(items, arg, -1);
            else if (action == "grant" || action == "consume" || action == "trade")
            {
                const auto parts = arg.split('|');
                const auto name = parts[0].section('=', 0, 0);
                const int count = parts[0].section('=', 1).toInt();
                if (action == "grant")
                    state.give(items, name, count);
                else if (state.quantity(items, name) < count)
                {
                    notified = true;
                    message = "Need " + parts[0];
                    return false;
                }
                else
                {
                    state.give(items, name, -count);
                    if (action == "trade")
                        state.give(items, parts[1].section('=', 0, 0), parts[1].section('=', 1).toInt());
                }
            }
            else if (action == "health")
                state.hp = state.maxHp = arg.toInt();
            else if (action == "hurtPlayer" || action == "recover")
            {
                const int before = state.hp;
                state.hp = std::clamp(before + (action == "recover" ? 1 : -1) * arg.toInt(), 0, state.maxHp);
                if (state.hp != before)
                    enqueue(state.hp == 0 ? "death" : state.hp < before ? "hurt"
                                                                        : "healed");
            }
            else if (action == "hud")
                state.hud[arg.section('|', 0, 0)] = arg;
            else if (action == "clearHud")
                state.hud.remove(arg);
            else if (action == "fxPriority")
                state.nextPriority = arg.toInt();
            else if (action == "fxCooldown")
                state.nextCooldown = arg.toInt();
            else if (action == "fxRepeat")
                state.ignoreRepeat = arg == "ignore";
            else if (action == "stopSound")
            {
                state.effect.clear();
                state.effectLeft = state.effectPriority = state.nextPriority = state.nextCooldown = 0;
                state.ignoreRepeat = false;
                ++state.effectSerial;
            }
            else if (action == "sound" || action == "soundIdle")
            {
                const auto outcome = state.requestEffect(arg, action == "soundIdle");
                if (!outcome.isEmpty())
                    enqueue(outcome);
            }
            else if (action == "queueMusic" && !state.music.isEmpty())
                state.queuedMusic = arg;
            else if (action == "keepMusic")
                state.roomMusic = arg == "on";
            else if (action == "musicMarker")
                state.markerBeats = state.music.isEmpty() ? 0 : arg.toInt();
            else if (action == "fadeIn" || action == "fadeOut")
            {
                if (!state.music.isEmpty())
                {
                    state.fadeLength = state.fadeLeft = arg.toInt();
                    state.fadeFrom = state.musicGain = action == "fadeIn" ? 0 : state.musicGain;
                    state.fadeTo = action == "fadeIn" ? 100 : 0;
                }
            }
            else if (action == "music" || action == "queueMusic" || action == "musicOnce" || action == "stopMusic")
            {
                const bool preserve = state.roomMusic == 1 && event == "start" && !arg.isEmpty() && state.music == arg && state.musicOnce == (action == "musicOnce");
                if (!preserve)
                    state.startMusic(arg, action == "musicOnce");
            }
            else if (action == "pauseMusic" || action == "resumeMusic")
            {
                if (!state.music.isEmpty())
                    state.musicPaused = action == "pauseMusic";
            }
            else if (objectAction(action))
            {
                QUuid id(arg.section('|', 0, 0));
                if (!instance.isNull() && id == source)
                    id = instance;
                if (action == "strike")
                {
                    const auto f = arg.section('|', 1).split(',');
                    const auto target = id.toString(QUuid::WithoutBraces);
                    const auto key = "@" + target + ".$hp";
                    const int hp = counters.value(key, f[0].toInt());
                    if (hp <= 0)
                        continue;
                    counters[key] = qMax(0, hp - f[1].toInt());
                    if (notifyProp)
                        notifyProp("damage", id, {});
                    if (!counters[key])
                    {
                        if (notifyProp)
                            notifyProp("defeat", id, {});
                        commands.append({"destroy", target + "|"});
                        if (f[2] != "-")
                            state.give(items, f[2]);
                        if (f[3] != "-")
                            enqueue("signal:" + f[3]);
                    }
                    continue;
                }
                if (action == "box" || action == "machine" || action == "avatar" || action == "invoke" || action == "notify")
                {
                    const auto param = arg.section('|', 1);
                    if (action == "box")
                        state.room.boxes[id] = HitBox::parse(param);
                    else if (action == "avatar")
                    {
                        state.room.avatar = id;
                        state.solidity[id] = false;
                    }
                    else if (action == "machine")
                    {
                        state.room.machines[id] = {param, param.section(';', 0, 0), 0};
                        if (notifyProp)
                            notifyProp("stateIn", id, param.section(';', 0, 0));
                    }
                    else
                    {
                        auto fn = action == "invoke" ? param : transition(id, param);
                        const auto old = instance, owner = source;
                        instance = id;
                        source = QUuid(arg.section('|', 0, 0));
                        bool ok = fn.isEmpty() || dispatch(dispatch, "function:" + fn, true);
                        instance = old;
                        source = owner;
                        if (!ok)
                            return false;
                    }
                    continue;
                }
                if (action == "lob")
                {
                    const auto f = arg.section('|', 1).split(',');
                    int n[6] = {};
                    for (int j = 0; j < 6; ++j)
                        CounterExpression(f[j], counters, prefix(), parameters).evaluate(false, n[j]);
                    const int ms = qBound(100, n[4], 60000), bounce = n[5] > 0 ? qBound(10, n[5], 90) : 100;
                    QStringList keys;
                    auto segment = [&](int from, int to, double arc)
                    {
                        for (int j = from ? 1 : 0; j <= 4; ++j)
                        {
                            const double t = j / 4., p = (from + (to - from) * t) / 100.;
                            keys << QStringList{QString::number(int(ms * p + .5)), QString::number(qBound(-42000, n[0], 42000) * p / 100.),
                                                QString::number(qBound(-42000, n[1], 42000) * p / 100.),
                                                QString::number((qBound(-5000, n[2], 5000) * p + 4 * t * (1 - t) * arc) / 100.), "0", "1",
                                                j == 4 && to == 100 ? "?" + f[6] + "~" + f[7] + "~" + f[8] : QString("-")}
                                        .join(',');
                        }
                    };
                    const auto arc = qBound(0, n[3], 5000);
                    segment(0, bounce, arc);
                    if (bounce < 100)
                        segment(bounce, 100, arc * .35);
                    commands.append({"timeline", id.toString(QUuid::WithoutBraces) + "|" + keys.join(';')});
                    continue;
                }
                if (actorAction(action))
                {
                    commands.append({action, id.toString(QUuid::WithoutBraces) + "|" + arg.section('|', 1)});
                    continue;
                }
                if (action == "solid" || action == "passable" || action == "toggleSolid")
                    state.solidity[id] = action == "toggleSolid" ? !state.solidity.value(id, true) : action == "solid";
                else
                {
                    auto &set = (action == "hide" || action == "show" || action == "toggleVisible") ? state.hidden : state.disabled;
                    if (action == "hide" || action == "disable" || (action.startsWith("toggle") && !set.contains(id)))
                        set.insert(id);
                    else
                        set.remove(id);
                }
            }
            else if (action == "checkpoint" || action == "respawn" || action == "save" || action == "load" || action=="deleteSave")
            {
                state.request = action;
                state.slot = arg;
                return false;
            }
            else if (action == "heal" && shield)
                *shield = std::min(maximum, *shield + arg.toInt());
            else if (action == "finish" || action == "fail")
            {
                failed = action == "fail";
                ending = arg;
                state.timers.clear();
                return false;
            }
            else
                state.motion.command(action, arg, state.tile);
        }
        return true;
    };
    for (int n = 0; n < events.size(); ++n)
    {
        // Ask stops this call chain. Drain events already queued before pausing.
        if (n == initial && !question.isEmpty())
            continue;
        asking = false;
        const bool ok = n == initial ? dispatch(dispatch, trigger, true, parameters, output, clips)
                                     : dispatch(dispatch, events[n], false);
        if (!ok && !asking)
            return false;
    }
    if (!question.isEmpty())
    {
        state.dialogue = question.split('|');
        state.choice = 0;
        return false;
    }
    if (!state.hp && ending.isEmpty())
    {
        ending = "Game over";
        failed = true;
        state.timers.clear();
        return false;
    }
    return allowed && !overflow;
}

int PlayState::quantity(const QSet<QString> &items, const QString &name) const
{
    return items.contains(name) ? quantities.value(name, 1) : 0;
}

void PlayState::give(QSet<QString> &items, const QString &name, int count)
{
    const auto next = std::clamp(quantity(items, name) + count, 0, 999999);
    if (next > 0)
    {
        items.insert(name);
        quantities[name] = next;
    }
    else
    {
        items.remove(name);
        quantities.remove(name);
    }
}

int PlayState::roll(int range)
{
    // All intermediate values fit a small MicroPython integer.
    random = (random * 25173 + 13849) & 65535;
    return (random * range) >> 16;
}

void PlayState::leaveRoom()
{
    if (roomMusic == 0)
        startMusic({});
    // Project controls span rooms. Only Bind control rules and physical presses are local.
    lowPower.clear();
    controls.bindings.clear();
    controls.held.clear();
    remember = false;
    room = {};
    profiler = {};
    timers.clear();
    zones.clear();
    hidden.clear();
    disabled.clear();
    solidity.clear();
    counters.removeIf([](auto it)
                      { return it.key().startsWith("local.") || it.key().startsWith("@"); });
    flags.removeIf([](const QString &name)
                   { return name.startsWith("local."); });
}

void PlayState::indexRules(const QJsonArray &rules)
{
    if (indexedRows == rules)
        return;
    indexedRows = rules;
    byTrigger.clear();
    functionSignatures.clear();
    zoneRows = {};
    for (int i = 0; i < rules.size(); ++i)
    {
        const auto t = rules[i].toArray()[0].toString();
        byTrigger[t].append(i + 1);
        if (t.startsWith("function:") && t.contains('|'))
            functionSignatures.insert(t.section('|', 0, 0).mid(9), t);
        if (t.startsWith("enter:") || t.startsWith("leave:"))
            zoneRows.append(rules[i]);
    }
}

QStringList PlayState::zoneEvents(const QJsonArray &rules, QPointF p)
{
    indexRules(rules);
    QStringList events;
    QSet<QString> now;
    for (const auto &row : zoneRows)
    {
        const auto trigger = row.toArray().at(0).toString();
        if (!trigger.startsWith("enter:") && !trigger.startsWith("leave:"))
            continue;
        const auto name = trigger.section(':', 1);
        const auto parts = name.split(',');
        auto local = p;
        const QRectF zone(parts[0].toDouble(),parts[1].toDouble(),parts[2].toDouble(),parts[3].toDouble());
        if (QRectF(motion.flight.area).contains(zone))
            local -= motion.flight.displacement().toPoint();
        const double x = local.x() - zone.x(), z = local.y() - zone.y();
        const bool inside = x >= 0 && z >= 0 && x < parts[2].toDouble() && z < parts[3].toDouble();
        if (inside)
            now.insert(name);
        if (inside != zones.contains(name) && inside == trigger.startsWith("enter:") && !events.contains(trigger))
            events << trigger;
    }
    zones = now;
    return events;
}

bool PlayState::dialogueKey(int key,bool repeat)
{
    const int count=dialogue.size()-2;
    if(count<=0)return false;
    if(key==Qt::Key_Up || key==Qt::Key_Left)choice=(choice+count-1)%count;
    if(key==Qt::Key_Down || key==Qt::Key_Right)choice=(choice+1)%count;
    return !repeat && (key==Qt::Key_Return || key==Qt::Key_Enter);
}

QString PlayState::answer()
{
    const auto event = "choice:" + dialogue.first() + "=" + QString::number(choice + 1);
    dialogue.clear();
    choice = 0;
    return event;
}

QJsonObject PlayState::snapshot(const QSet<QString> &items) const
{
    QJsonObject counts, bag, collision, deadlines;
    for (auto it = timers.cbegin(); it != timers.cend(); ++it)
        deadlines[it.key()] = QJsonArray{qMax(1, it->remaining), it->interval};
    for (auto it = counters.begin(); it != counters.end(); ++it)
        counts[it.key()] = it.value();
    for (const auto &item : items)
        bag[item] = quantity(items, item);
    for (auto it = solidity.begin(); it != solidity.end(); ++it)
        collision[it.key().toString()] = it.value();
    auto ids = [](const auto &values)
    {
        QJsonArray result;
        for (auto id : values)
            result.append(id.toString());
        return result;
    };
    QJsonObject widgets;
    for (auto it = hud.cbegin(); it != hud.cend(); ++it)
        widgets[it.key()] = it.value();
    QJsonObject keys;
    for (auto i = controls.bindings.begin(); i != controls.bindings.end(); ++i)
        keys[i.key()] = i.value();
    QJsonObject journal;
    for (auto it = objectives.begin(); it != objectives.end(); ++it)
        journal[it.key()] = it.value();
    return {{"objectives", journal}, {"tracked", tracked}, {"visits", visits}, {"remember", remember}, {"roomTools", room.save()}, {"profile", profiler.enabled}, {"keys", keys}, {"motion", motion.save()}, {"hp", hp}, {"maxHp", maxHp}, {"hud", widgets}, {"music", music}, {"roomMusic", roomMusic}, {"musicPaused", musicPaused}, {"musicOnce", musicOnce}, {"version", 1}, {"counters", counts}, {"bag", bag}, {"flags", QJsonArray::fromStringList(flags.values())}, {"zones", QJsonArray::fromStringList(zones.values())}, {"seed", int(random)}, {"timers", deadlines}, {"hidden", ids(hidden)}, {"disabled", ids(disabled)}, {"solid", collision}};
}

bool PlayState::restore(const QJsonObject &data, QSet<QString> &items)
{
    if (data["version"] != 1 || !data["bag"].isObject() || !data["counters"].isObject() ||
        !data["flags"].isArray() || !data["seed"].isDouble())
        return false;
    // Reject malformed optional fields before coercion can silently reset
    // progress. Missing fields are still allowed for earlier saves.
    for (auto key : {"objectives", "keys", "visits", "roomTools", "motion", "timers", "solid", "hud"})
        if (data.contains(key) && !data[key].isObject())
            return false;
    for (auto key : {"remember", "profile", "musicPaused", "musicOnce"})
        if (data.contains(key) && !data[key].isBool())
            return false;
    for (auto key : {"tracked", "music"})
        if (data.contains(key) && !data[key].isString())
            return false;
    for (auto key : {"objectives", "keys", "hud"})
        for (auto value : data[key].toObject())
            if (!value.isString())
                return false;
    for (auto key : {"flags", "zones", "hidden", "disabled"})
    {
        if (data.contains(key) && !data[key].isArray())
            return false;
        for (auto value : data[key].toArray())
            if (!value.isString() || value.toString().isEmpty())
                return false;
    }
    for (auto value : data["bag"].toObject())
        if (value.toInt() < 1 || value.toInt() > 999999)
            return false;
    for (auto value : data["counters"].toObject())
        if (!value.isDouble() || value.toDouble() != value.toInt())
            return false;
    for (auto value : data["solid"].toObject())
        if (!value.isBool())
            return false;
    if (data["seed"].toInt(-1) < 0 || data["seed"].toInt() > 65535)
        return false;
    PlayState fresh;
    fresh.controls.project = controls.project;
    const auto journal = data["objectives"].toObject();
    for (auto i = journal.begin(); i != journal.end(); ++i)
        fresh.objectives[i.key()] = i.value().toString();
    fresh.tracked = data["tracked"].toString();
    fresh.checkpoint = checkpoint;
    fresh.visits = data["visits"].toObject();
    fresh.remember = data["remember"].toBool();
    fresh.room.load(data["roomTools"].toObject());
    fresh.profiler.enabled = data["profile"].toBool();
    fresh.motion.restore(data["motion"].toObject());
    const auto keys = data["keys"].toObject();
    for (auto i = keys.begin(); i != keys.end(); ++i)
        fresh.controls.bindings[i.key()] = i.value().toString();
    fresh.maxHp = std::clamp(data["maxHp"].toInt(100), 1, 9999);
    fresh.hp = std::clamp(data["hp"].toInt(100), 0, fresh.maxHp);
    const auto widgets = data["hud"].toObject();
    for (auto it = widgets.begin(); it != widgets.end(); ++it)
    {
        if (!checkOperand("hud", it.value().toString()).isEmpty())
            return false;
        fresh.hud[it.key()] = it.value().toString();
    }
    fresh.music = data["music"].toString();
    if (!fresh.music.isEmpty() && !checkOperand(data["musicOnce"].toBool() ? "musicOnce" : "music", fresh.music).isEmpty())
        return false;
    fresh.roomMusic = qBound(-1, data["roomMusic"].toInt(-1), 1);
    fresh.musicSerial = musicSerial + 1;
    fresh.effectSerial = effectSerial + 1;
    fresh.musicPaused = data["musicPaused"].toBool();
    fresh.musicOnce = data["musicOnce"].toBool();
    const auto deadlines = data["timers"].toObject();
    for (auto i = deadlines.begin(); i != deadlines.end(); ++i)
    {
        const auto timer = i.value().toArray();
        const int remaining = timer.at(0).toInt(-1), repeat = timer.at(1).toInt(-1);
        const auto key = i.key();
        const bool valid = key.startsWith('@') ? !QUuid(key.mid(1, 36)).isNull() &&
                                                     key.mid(37, 1) == "." && identifier(key.mid(38))
                                               : identifier(key);
        if (!valid || remaining < 1 || remaining > 3600000 || repeat < 0 || repeat > 3600000)
            return false;
        fresh.timers[i.key()] = {remaining, repeat};
    }
    fresh.random = data["seed"].toInt() & 65535;
    const auto counts = data["counters"].toObject(), bag = data["bag"].toObject(), collision = data["solid"].toObject();
    for (auto i = counts.begin(); i != counts.end(); ++i)
        fresh.counters[i.key()] = std::clamp(i.value().toInt(), -999999, 999999);
    for (auto i = collision.begin(); i != collision.end(); ++i)
        fresh.solidity[QUuid(i.key())] = i.value().toBool();
    for (auto v : data["flags"].toArray())
        fresh.flags.insert(v.toString());
    for (auto v : data["zones"].toArray())
        fresh.zones.insert(v.toString());
    for (auto v : data["hidden"].toArray())
        fresh.hidden.insert(QUuid(v.toString()));
    for (auto v : data["disabled"].toArray())
        fresh.disabled.insert(QUuid(v.toString()));
    items.clear();
    for (auto i = bag.begin(); i != bag.end(); ++i)
        fresh.give(items, i.key(), i.value().toInt());
    fresh.settingsKey=settingsKey;
    fresh.settings=settings;
    fresh.lowPower=lowPower;
    fresh.executionLog = executionLog;
    *this = std::move(fresh);
    return true;
}

static QString savePath(const QByteArray &identity, const QString &slot)
{
    const auto root = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + "/play-saves";
    if (!identifier(slot) || !QDir().mkpath(root))
        return {};
    return root + "/" + QCryptographicHash::hash(identity, QCryptographicHash::Sha256).toHex() + "-" + slot + ".json";
}

bool PlayState::deleteSlot(const QByteArray &identity,const QByteArray &legacyIdentity) const
{
    slotError.clear();
    for(const auto &key : {identity,legacyIdentity}) {
        if(key.isEmpty())continue;
        const auto path=savePath(key,slot);
        if(path.isEmpty() || (QFile::exists(path) && !QFile::remove(path))) {
            slotError="Cannot delete slot "+slot;
            return false;
        }
    }
    return true;
}

void PlayState::openSettings(const QString &key) {
    settingsKey=key;
    settings={};
    if(key.isEmpty())return;
    PlayState store;
    store.slot="settings";
    settings=store.readSlot("preferences:"+key.toUtf8());
}

int PlayState::setting(const QString &key) const {
    return settings.value(key).toInt(key=="music" || key=="sound" ? 1 : 0);
}

bool PlayState::changeSetting(const QString &op,const QString &arg) {
    if(!optionIssue(op,arg).isEmpty())return false;
    auto next=settings;
    if(op=="deleteSetting")next.remove(arg);
    else next[arg.section('=',0,0)]=arg.section('=',1).toInt();
    if(next==settings)return true;
    if(next.size()>64)return false;
    if(!settingsKey.isEmpty()) {
        PlayState store;
        store.slot="settings";
        const auto id="preferences:"+settingsKey.toUtf8();
        if(next.isEmpty() ? !store.deleteSlot(id) : !store.writeSlot(id,next))return false;
    }
    settings=next;
    return true;
}

bool PlayState::writeSlot(const QByteArray &identity, const QJsonObject &data) const
{
    QSaveFile file(savePath(identity, slot));
    const auto bytes = QJsonDocument(data).toJson(QJsonDocument::Compact);
    slotError.clear();
    if (bytes.size() > 65536)
        slotError = "Save exceeds 64 KiB. Reduce the saved game state.";
    else if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size() || !file.commit())
        slotError = "Cannot write slot " + slot + " · " + file.errorString();
    return slotError.isEmpty();
}

QJsonObject PlayState::readSlot(const QByteArray &identity, const QByteArray &legacyIdentity) const
{
    QFile file(savePath(identity, slot));
    if (!legacyIdentity.isEmpty() && !file.exists())
        file.setFileName(savePath(legacyIdentity, slot));
    slotError.clear();
    if (file.fileName().isEmpty())
        slotError = "Invalid slot or unavailable save directory";
    else if (!file.exists())
        slotError = "No save in slot " + slot + ". Save a game first.";
    else if (!file.open(QIODevice::ReadOnly))
        slotError = "Cannot read save · " + file.errorString();
    else if (file.size() > 65536)
        slotError = "Save exceeds 64 KiB";
    else
    {
        QJsonParseError error;
        auto doc = QJsonDocument::fromJson(file.readAll(), &error);
        if (file.error() != QFile::NoError)
            slotError = file.errorString();
        else if (!doc.isObject())
            slotError = "Corrupt save in slot " + slot;
        else if (doc.object().isEmpty())
            slotError = "Empty save in slot " + slot;
        else
            return doc.object();
    }
    return {};
}

void drawDialogue(QPainter &p, const QRect &area, const PlayState &state)
{
    p.save();
    p.fillRect(area, QColor(11, 26, 32, 220));
    auto font = p.font();
    font.setPixelSize(area.height() < 100 ? 8 : std::clamp(area.width() / 23, 11, 18));
    p.setFont(font);
    const int row = std::min(36, area.height() / qMax(1, int(state.dialogue.size()) - 1));
    int y = area.center().y() - (state.dialogue.size() - 1) * row / 2;
    for (int i = 1; i < state.dialogue.size(); ++i, y += row)
    {
        const auto line = QRect(area.x() + 12, y, area.width() - 24, row - 2);
        const bool current = i == state.choice + 2;
        if (current)
            p.fillRect(line, QColor("#63d6bd"));
        p.setPen(i == 1 ? QColor("#ffe6a4") : current ? QColor("#14252d")
                                                      : QColor(Qt::white));
        p.drawText(line, Qt::AlignCenter, p.fontMetrics().elidedText(state.dialogue[i], Qt::ElideRight, line.width()));
    }
    p.restore();
}
