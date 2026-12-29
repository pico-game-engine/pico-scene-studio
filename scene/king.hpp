#pragma once
#include <QJsonObject>
#include <functional>
class QWidget;
class QImage;

namespace king {
inline bool hasSpell(const QJsonObject &room) {
    return room.contains("intro") && (!room.contains("story") || room["story"].toObject()["classic"].toBool());
}
bool illustrated(const QString &manifest,const QJsonObject &active={});
QString storyCommand(const QString &manifest,QJsonObject &draft,const QJsonObject &args,
                     const QString &path,QJsonObject &result);
QImage readGraphic(const QString &manifest,const QString &file,QString &issue);
QStringList flagNames();
QString openingIssue(const QString &manifest,const QString &relative);
bool usesFlow(const QString &manifest);
QJsonObject emptyRoom(int id,const QString &name);
QJsonArray roomList(const QString &manifest,QString &issue);
QString checkExits(const QJsonObject &room,const QJsonArray &rooms);
QString removeIssue(const QString &manifest,const QString &relative);
QString createRoom(const QString &manifest,const QString &name,const QString &source,QJsonObject &result);
QImage background(const QString &manifest,const QJsonObject &room,QString &issue);
QString importBackground(const QString &manifest,const QString &path,QJsonObject &room,bool preview,bool sprite=false);
QImage propImage(const QString &manifest,const QString &relative,QString &issue);
QJsonObject overview(const QString &manifest,const QJsonObject &active,QStringList path);
QString checkClips(const QString &manifest,const QJsonObject &room);
QImage firstFrame(const QJsonObject &room,const QString &key,QImage fallback);
QString validateFont(const QJsonObject &font);
QString fontCommand(const QString &manifest,QJsonObject &room,const QJsonObject &args,QJsonObject &result);
QString validateRoom(const QJsonObject &room);
QWidget *flowLevel(QWidget *parent,const QString &manifest,const QJsonObject &active,int id,const QJsonArray &flags,
                   std::function<void()> complete);
QString appendRuntime(QByteArray &app,QByteArray &data,const QString &manifest,const QJsonObject &active);
void open(QWidget *parent);
void playProject(QWidget *parent,const QString &manifest,const QJsonObject &room,bool fromRoom);
QJsonObject projectCommand(const QString &manifest,const QJsonObject &room,const QJsonObject &args,const QString &path);
QJsonObject command(const QJsonObject &args, const QString &path);
}
