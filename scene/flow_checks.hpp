#pragma once
#include <QJsonObject>
#include <QStringList>

namespace flow {
struct Problem {
    QString node, message;
    int port = -1;
    QStringList cycle;
};
QList<Problem> problems(const QJsonObject &graph);
}
