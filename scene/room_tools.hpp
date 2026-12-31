#pragma once
#include <QMap>
#include <QSet>
#include <QUuid>
#include <QPointF>
#include <QJsonObject>
#include <QElapsedTimer>

class QPainter;
struct PlayState;
struct HitBox {
    int layer=2,mask=255;
    double width=1,height=1,depth=1,offset=0;
    QString kind;
    bool contains(QPointF p,double pad=0) const {
        return qAbs(p.x())<=width*.5+pad && qAbs(p.y())<=depth*.5+pad;
    }
    bool meets(const HitBox &b) const {return (layer & b.mask) && (mask & b.layer);}
    static HitBox parse(QString value);
    QString text() const;
};
struct KeyPose {
    int ms=0;
    QPointF point;
    double height=0, yaw=0, scale=1;
    QString cue;
    static QList<KeyPose> decode(const QString &keys);
    static KeyPose sample(const QList<KeyPose> &path,int before,int now,QStringList &events);
    static KeyPose sample(const QString &keys,int before,int now,QStringList &events);
};
struct RoomTools {
    QJsonObject cut;
    int cutTime=-1;
    QString cameraKeys;
    QList<KeyPose> cameraPath;
    int cameraTime=0;
    QStringList cues;
    void startCamera(QString keys) {cameraKeys=keys;cameraPath=KeyPose::decode(keys);cameraTime=0;remaining=0;}
    struct Pose {QPointF eye; double y=0,yaw=0;};
    struct Machine {QString graph,state; int pose=0;};
    QMap<QUuid,Machine> machines;
    QMap<QUuid,HitBox> boxes;
    QUuid avatar,ride;
    double gravity=0,speed=3,acceleration=15,drag=15,feet=0,vertical=0;
    bool grounded=true;
    QPointF velocity;
    QString camera="eye";
    Pose from;
    int duration=0,remaining=0;
    QString effect,panel;
    int age=0,selected=0;
    QString transition(QUuid id,const QString &event);
    void command(const QString &op,const QString &arg);
    Pose view(Pose player) const;
    void tick(int ms);
    QJsonObject save() const;
    void load(const QJsonObject &data);
    void draw(QPainter &p,const PlayState &state,const QSet<QString> &items) const;
    QString choose(int key,int items);
};
struct FrameProfile {
    bool enabled=false;
    QElapsedTimer clock;
    QVector<int> frames;
    QMap<int,QPair<qint64,int>> costs;
    void frame();
    QString summary() const;
};
