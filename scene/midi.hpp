#pragma once
#include <QJsonObject>
#include <QJsonArray>
#include <QByteArray>
class QWidget;

namespace studio_midi {
struct Event {
    int track=0, tick=0;
    QByteArray data;
    double ms=0;
};
struct Song {
    int format=0, division=480, tracks=1;
    QList<Event> events;
    QString read(QByteArray bytes);
    QString fromJson(QJsonObject json);
    QJsonObject json() const;
    QByteArray bytes() const;
    QString prepare();
    QJsonObject lane(const QJsonObject &args) const;
    QJsonObject reduce(QString name,int stepMs,int track,int channel,QString mode,int startMs) const;
    QByteArray render(int track,int channel,QString chip="studio",int rate=22050) const;
    QByteArray vgm(int track,int channel,QString chip) const;
    static Song fromClip(const QString &clip);
};
QJsonObject tool(const QString &name,const QJsonObject &args,const QString &target);
QJsonObject ports();
QString chooseTracker(QWidget *owner);
QString editor(QWidget *owner,QString clip,bool fx,QString file={},QString chip="studio");
}
