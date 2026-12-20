#pragma once
#include "project.hpp"

class QWidget;
struct NewGame {
    Starter starter;
    QString folder;
    bool play=false;
    QJsonObject metadata;
};

std::optional<NewGame> chooseNewGame(QWidget *parent);
