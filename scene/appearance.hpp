#pragma once
#include <QIcon>
#include <QStringList>

class QWidget;
class QAction;
class QMenu;

void loadEditorAppearance();
QStringList editorThemes();
QString editorTheme();
void setEditorTheme(const QString &name);
QIcon editorToolIcon(const QPixmap &mask, bool accent = false);
