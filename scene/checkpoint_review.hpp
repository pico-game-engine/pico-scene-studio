#pragma once
#include <QJsonObject>
#include <functional>

struct PlayWorld;
class QWidget;
namespace checkpoint {
QJsonObject schema(const PlayWorld &world);
QJsonObject review(const QString &app,const QJsonObject &schema,const QJsonObject &request,const QString &root);
QWidget *panel(QWidget *parent,std::function<QJsonObject(const QJsonObject &)> run);
}
