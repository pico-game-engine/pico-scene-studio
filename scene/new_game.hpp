#pragma once
#include "project.hpp"
#include <functional>

class QWidget;
enum class ProjectCatalog { Presets, Examples };
struct NewGame {
    ProjectCatalog catalog;
    QString id,folder;
    QJsonObject metadata;
    bool play=false;
};

bool isGamePreset(const QString &id);
QString createGame(const NewGame &game,const Library &library,QString &manifest);
void chooseNewGame(QWidget *parent,ProjectCatalog catalog,const QString &initial,
                   std::function<QString(const NewGame &)> create);
