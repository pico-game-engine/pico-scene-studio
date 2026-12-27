#pragma once
#include <QJsonObject>
class QWidget;
class QImage;

namespace king {
QImage readGraphic(const QString &manifest,const QString &file,QString &issue);
QString validateRoom(const QJsonObject &room);
void open(QWidget *parent);
void playProject(QWidget *parent,const QString &manifest,const QJsonObject &room,bool fromRoom);
QJsonObject projectCommand(const QString &manifest,const QJsonObject &room,const QJsonObject &args,const QString &path);
QJsonObject command(const QJsonObject &args, const QString &path);
}
