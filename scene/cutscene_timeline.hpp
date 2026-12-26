#pragma once
#include "cutscene.hpp"
#include "node_graph.hpp"
#include <QVector3D>

struct Scene;
namespace cutscene {
// The library lives in the editable graph. Each node carries its own source
// snapshots so rules-only saves, graph copies and deleted nodes stay playable.
struct Clip {
    QString source;
    int start=0, length=0, in=0, out=0, loops=1;
    QString bind, aim, target;
    QPointF point;
    bool relative=false;
    QJsonObject json() const;
    int end() const { return start+length; }
    int time(int local,int cycle=0) const;
    int localTime(int at) const;
    QString track(QString original) const;
};

struct Timeline {
    QString setRoom;
    QMap<QString,QJsonObject> sources;
    QList<Clip> clips;
    QSet<QString> muted,locked;
    QString load(const QJsonObject &sequence);
    QJsonObject save(QString name,int duration) const;
    QJsonArray frames(int index) const;
    QString add(QString name,int duration,QJsonArray rows);
    QSet<QString> tracks(int index) const;
    bool fixed(int index) const;
    QString insertKey(const Scene &scene,int at,int duration,QString track,int &clip,int &key);
    QString bake(const Scene &scene,QJsonObject &sequence) const;
};
QVector3D position(const QJsonArray &row);
QJsonArray coordinates(QVector3D p);
QVector3D handle(const QJsonArray &row,int side);
QString prepare(const Scene &scene,QJsonObject &sequence);
QString update(const Scene &scene,logic::Graph &graph,int index,QJsonObject sequence);
}
