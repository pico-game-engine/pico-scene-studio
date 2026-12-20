#pragma once
#include <QString>
#include <QHelpEvent>
class QWidget;
class QAction;
namespace studio_hints {
void install();
QString operation(const QString &op);
QString flow(const QString &kind);
QString describe(QWidget *widget, QPoint where);
QString command(const QAction *action);
bool show(QWidget *widget,QHelpEvent *event,const QString &title,const QString &details);
}
