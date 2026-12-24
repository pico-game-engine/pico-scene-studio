#pragma once
#include <QJsonObject>
#include <QSet>
#include <functional>
class QWidget;

namespace studio_mcp {
QSet<QString> toolNames(bool ui);
using Handler=std::function<QJsonObject(const QString &,const QJsonObject &)>;
void serve(QWidget *window,Handler handler,bool ui);
QJsonObject error(const QString &message);
QString path(const QString &root,const QString &requested);
QJsonObject writeNew(const QString &path,const QByteArray &data);
}
