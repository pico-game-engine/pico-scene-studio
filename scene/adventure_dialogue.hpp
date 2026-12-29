#pragma once
#include <QJsonArray>
#include <QJsonObject>
namespace king {
class Workspace;
namespace dialogue {
QString attach(QJsonArray &row);
QString removeAction(QJsonObject &room,int spot,int rule);
QString validate(const QJsonObject &room);
QJsonObject read(const QJsonArray &row);
QString change(QJsonObject &room,const QJsonArray &rooms,const QJsonObject &node,
               const QJsonObject &fields,bool reply);
QString speakerName(const QJsonObject &room,int actor,bool royal);
QString summary(const QJsonObject &room,const QJsonArray &rule,bool royal);
QString catalog(const QString &manifest,const QJsonObject &room,const QJsonObject &args,QJsonObject &result);
}
}
