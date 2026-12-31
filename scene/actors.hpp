#pragma once
#include "document.hpp"
#include <QRectF>
#include "gameplay.hpp"
#include "prop_trigger.hpp"

// The working copy only exists during Play. Props referenced by gameplay
// stay resident. Scenery can leave the render and collision level together.
struct ActorRoom {
    struct Motion {
        QString mode;
        QPointF home, end;
        double radius=0, speed=0, phase=0;
        bool returning=false;
        QVector<QPointF> route;
        int waypoint=0;
        QPointF leg;
        double retry=0;
        QString track;
        QList<KeyPose> path;
        bool finished() const {return mode=="timeline" && (path.isEmpty() || phase>=path.last().ms);}
        double height=0,yaw=0;
        std::array<double,3> scale{1,1,1};
    };
    QVector<QRectF> obstacles;
    Scene level;
    QVector<Object> scenery;
    QMap<QUuid,Motion> motion;
    QMultiMap<QUuid,QUuid> children;
    void inherit(const Object &before);
    QMap<QUuid,QUuid> prototypes;
    QSet<QUuid> destroyed, changed;
    // Snapshot history outlives the transforms waiting for the next render.
    QSet<QUuid> renderDirty;
    int indexOf(QUuid id) const {
        const int i=indices.value(id,-1);
        return i>=0 && i<level.objects.size() && level.objects.at(i).id==id ? i : level.objectIndex(id);
    }
    QSet<QString> contacts;
    QStringList triggers, cues;
    struct Watch {QString event;prop_trigger::Spec spec; QUuid owner,other;};
    struct Latch { bool inside=false,used=false; int elapsed=0,wait=0; };
    QList<Watch> watches;
    QHash<QString,Latch> latches;
    // Eight 64-event batches, including bursts from simultaneous contacts.
    static constexpr int pendingLimit=512;
    QList<QPair<QString,QUuid>> pending;
    bool pendingOverflow=false;
    bool enqueue(const QString &event,QUuid owner);
    void subscribe(const Scene &room,const Library &library);
    void notify(const QString &kind,QUuid id={},const QString &arg={});
    void fire(const Watch &watch,QUuid id,const QString &key);
    void reindex();
    QHash<QUuid,int> indices;
    QHash<QUuid,QList<QUuid>> instances;
    int fixed=0, radius=0, fps=0, minKB=0;
    QPointF last{-10000,-10000};

    bool start(const Scene &room,const Library &library);
    bool stream(QPointF eye, bool force=false);
    void rebuildObjects(const Scene &room,const Library &library,QPointF eye);
    bool updateObjects(const Scene &room,const QSet<int> &indices,QPointF eye);
    bool command(const QString &action,const QString &arg,PlayState &state);
    void advance(double dt,QPointF player);
    QJsonObject save() const;
    bool restore(const QJsonObject &data);
  private:
    QVector<Object> authored;
};
