#pragma once
#include <QJsonObject>
#include <QMap>
#include <functional>
class QWidget;

namespace game_input {
// Each action has desktop and device key lists. A numeric profile replaces
// the device list for that action only, including an explicit empty list.
const QMap<QString,int> &keys(bool desktop);
QJsonObject readSettings(QJsonObject settings);
QString validate(const QJsonValue &inputs);
QMap<int,QString> resolve(const QJsonObject &inputs,const QString &profile);
QByteArray playerProfiles(const QJsonObject &inputs);
QStringList review(const QString &manifest,const QJsonObject &before,const QJsonObject &after);
void edit(QWidget *parent,const QString &manifest,const QString &action,
          std::function<QString(QJsonObject)> save);
}
