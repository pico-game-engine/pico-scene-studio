#pragma once
#include <QSize>
#include <QRect>
#include <QPointF>
#include <QJsonObject>
#include <QMap>
#include <QStringList>
#include <functional>

struct Controls {
    QMap<QString,QString> bindings;
    QMap<int,QString> project,held;
    QStringList active() const;
    // Clear first so a release rule that moves focus cannot release the same action twice.
    QStringList releaseAll() {
        const auto names=active();
        held.clear();
        return names;
    }
    bool mapped(int key) const;
    void bind(const QString &arg);
    QString press(int key);
    QString release(int key);
};

// Coordinates are tile centres, in cells. Physics is opt-in. The grid walker
// still travels one cell per unbound keypress.
struct TileFlight {
    QRect area;
    QPointF from, target;
    int duration=1, elapsed=0, phase=0;
    QPointF displacement() const;
    double flap() const;
    bool carries(QPoint p,const QString &kind) const {return kind=="still" && area.contains(p);}
};

struct TileMotion {
    TileFlight flight;
    QPointF offset,velocity,acceleration,focus,from,target;
    double gravity=0,friction=0;
    QList<QPoint> posts;
    int backgroundSpeed=100,rain=0;
    int travelPercent=100,stomp=0,stunRadius=0,stunMs=0;
    int zoom=100,pan=0,duration=0,shake=0,power=0,poseTime=0,walk=0;
    bool follow=true,physics=false,grounded=false;
    QString pose;
    QMap<QString,QString> clips,projectiles;
    void command(const QString &op,const QString &arg,QPoint player);
    void tick(int ms,QPoint &player,const std::function<bool(QPoint)> &blocked,
              const std::function<bool(QPoint)> &move);
    QString animation() const;
    QPoint origin(QPoint player,QSize map,QSize window) const;
    QJsonObject save() const;
    void restore(const QJsonObject &data);
};
