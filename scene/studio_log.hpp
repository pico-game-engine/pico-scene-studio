#pragma once
#include <QString>
#include <QStringList>

class QMenu;
namespace StudioLog {
void start(const QString &dataDirectory);
QString path();
QStringList sessionLines(int count);
bool openFolder();
void addMenuActions(QMenu *menu);
}
