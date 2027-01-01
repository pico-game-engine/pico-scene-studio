#pragma once
#include "mechanics.hpp"
#include "room_tools.hpp"
#include <QJsonArray>
#include <QJsonObject>
#include <QPointF>
#include <QUuid>
#include <QSet>
#include <functional>
#include <QMap>
#include <QStringList>

enum class GameKind { Tiles, Room, Arena };

// Inline clip literals keep commas and pipes reserved for call arguments.
// Track names are identifiers, so @ and . are unambiguous in the payload.
namespace clip_arg {
inline bool type(const QString &kind) {return kind=="music" || kind=="fx";}
inline QString kind(const QString &op) {
    if(op=="music" || op=="queueMusic" || op=="musicOnce") return "music";
    if(op=="sound" || op=="soundIdle") return "fx";
    return {};
}
inline QString literal(const QString &kind,QString clip) {
    return kind+"@"+clip.replace('|','@').replace(',','.');
}
inline QString unpack(const QString &arg) {
    return arg.section('@',1).replace('@','|').replace('.',',');
}
}

// Each row is [trigger, condition, operand, action, argument, optional else action and argument]. Only validated
// rows reach the runtimes. Node values are data, never executable code.
QString validateRules(const QJsonArray &rules, GameKind kind);
bool usesAction(const QJsonArray &rule,const QString &action);
bool actorAction(const QString &op);
QString actorDefault(const QString &op);
bool objectAction(const QString &op);
inline bool interactionTrigger(const QString &op) {return op=="object" || op=="success" || op=="denied";}
bool validAction(const QString &name);
bool namedTrigger(const QString &op);
bool needsValue(const QString &op);
struct RuleVocabulary {
    QStringList triggers{"start","pickup"}, tests{"always","has","lacks","equals","atleast","below"}, actions{"message","give","take","chime","finish","fail","set","add"};
    explicit RuleVocabulary(GameKind kind);
};
QString optionIssue(const QString &op,const QString &arg);
struct PlayState {
    // Preferences outlive a slot. Replays use an empty key for in-memory settings.
    QString settingsKey,lowPower;
    QJsonObject settings;
    void openSettings(const QString &key);
    int setting(const QString &key) const;
    bool changeSetting(const QString &op,const QString &arg);
    bool deleteSlot(const QByteArray &identity,const QByteArray &legacyIdentity={}) const;
    RoomTools room;
    FrameProfile profiler;
    RoomTools::Pose playerPose;
    Controls controls;
    TileMotion motion;
    QPoint tile;
    struct Timer { int remaining, interval; };
    QMap<QString,Timer> timers;
    static QString timerKey(const QString &name,const QUuid &owner) {
        return owner.isNull() ? name : "@"+owner.toString(QUuid::WithoutBraces)+"."+name;
    }
    QString activeTimer(const QString &name,const QUuid &owner) const {
        const auto key=timerKey(name,owner);
        return timers.contains(key) ? key : name;
    }
    void advance(int ms,const std::function<void(const QString &)> &fire,
        const std::function<void(const QString &,QUuid)> &owned={});
    QMap<QString,int> counters, quantities;
    QSet<QString> flags, zones;
    QSet<QUuid> hidden, disabled;
    QMap<QUuid,bool> solidity;
    int hp=100, maxHp=100, traceRow=0;
    bool traceElse=false;
    QMap<QString,QString> hud, objectives;
    QString tracked;
    void track(const QString &name);
    void inherit(const QJsonObject &carry,QSet<QString> &items);
    QString music, effect, queuedMusic, effectDecision;
    int markerBeats=0, fadeLeft=0, fadeLength=0, fadeFrom=100, fadeTo=100, musicGain=100;
    int effectPriority=0, nextPriority=0, nextCooldown=0;
    bool ignoreRepeat=false;
    // -1 preserves the implicit continuity of older projects.
    int roomMusic=-1;
    QMap<QString,int> effectCooldowns;
    void startMusic(const QString &clip,bool once=false);
    QString requestEffect(const QString &clip,bool idleOnly);
    int effectSerial=0, musicSerial=0;
    int effectLeft=0, musicTime=0, windPhase=0;
    bool musicPaused=false, musicOnce=false;
    bool audioActive() const { return effectLeft>0 || (!musicPaused && !music.isEmpty()); }
    QStringList dialogue;
    int choice=0;
    quint32 random=1;
    QString request,slot;
    QJsonObject checkpoint, visits;
    bool remember=false;
    int roll(int range);
    void leaveRoom();
    int quantity(const QSet<QString> &items,const QString &name) const;
    void give(QSet<QString> &items,const QString &name,int count=1);
    // Derived indices, never serialized. Retain the implicitly shared source
    // so edits, Undo and room switches invalidate the index automatically.
    QJsonArray indexedRows,zoneRows;
    QHash<QString,QList<int>> byTrigger;
    QHash<QString,QString> functionSignatures;
    void indexRules(const QJsonArray &rules);
    QStringList zoneEvents(const QJsonArray &rules,QPointF position);
    bool dialogueKey(int key,bool repeat);
    QString answer();
    QJsonObject snapshot(const QSet<QString> &items) const;
    bool restore(const QJsonObject &data,QSet<QString> &items);
    bool writeSlot(const QByteArray &identity,const QJsonObject &data) const;
    QJsonObject readSlot(const QByteArray &identity,const QByteArray &legacyIdentity={}) const;
    QStringList recent,executionLog;
    mutable QString slotError;
    void record(const QString &line);
    QString setDebugCounter(const QString &name,int value);
    QString describe(const QSet<QString> &items) const;
};
class QPainter;
void drawDialogue(QPainter &p,const QRect &area,const PlayState &state);
struct PlayDebugger {
    int breakpoint=0;
    bool step=false,paused=false;
    std::function<void(PlayState &,int,const QString &)> inspect;
    bool stop(PlayState &state,int row,const QString &description) {
        if(paused || (!step && row!=breakpoint) || !inspect) return false;
        paused=true;
        step=false;
        inspect(state,row,description);
        paused=false;
        return true;
    }
};
struct RuleContext {
    QSet<QString> &items;
    QString &message, &ending;
    int score = 0;
    int *shield = nullptr;
    int maximum = 0;
    bool chime = false, notified = false, failed = false;
    QVector<QPair<QString,QString>> commands;
    QUuid source, instance;
    std::function<void(int,const QString &)> beforeAction;
    int calls=0;
    std::function<void(QString,QUuid,QString)> notifyProp;
    bool run(const QJsonArray &rules, const QString &trigger, PlayState &state,
             const QMap<QString,int> *parameters=nullptr,int *output=nullptr,
             const QMap<QString,QString> *clips=nullptr);
};
