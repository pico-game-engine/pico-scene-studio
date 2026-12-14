#pragma once
#include "document.hpp"
class QWidget;
class QComboBox;
void itemChoices(QComboBox &box, const Scene &scene, const QString &value);
void sceneChoices(QComboBox &box, const QString &manifest, const QString &current);

bool editOpenTarget(QWidget *parent,ObjectEvent &event,const Scene &scene,const Library &library,int source);
