#pragma once
#include <QJsonObject>
#include <QVariantList>

class QDockWidget;
class QMainWindow;
class QMenu;
class QWidget;

// One layout per main window. Panel identities are object names, never titles.
namespace dock_groups {
void install(QMainWindow *host, QDockWidget *dock);
void handle(QMainWindow *host, QWidget *panel, QWidget *grip, QMenu *menu);
QDockWidget *groupOf(const QWidget *panel);
void visibility(QWidget *panel, bool visible);
void refresh(QWidget *panel);
void remove(QWidget *panel);
void clear(QMainWindow *host);
QVariantList save(QMainWindow *host);
void restore(QMainWindow *host, const QVariantList &groups);
QJsonObject command(QMainWindow *host, const QJsonObject &args);
}
