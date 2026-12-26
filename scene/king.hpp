#pragma once
#include <QJsonObject>
class QWidget;

namespace king {
void open(QWidget *parent);
QJsonObject command(const QJsonObject &args, const QString &path);
}
