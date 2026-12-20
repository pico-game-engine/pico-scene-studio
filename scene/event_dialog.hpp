#pragma once
#include "document.hpp"
class QWidget;
class QComboBox;
void itemChoices(QComboBox &box, const Scene &scene, const QString &value);
void sceneChoices(QComboBox &box, const QString &manifest, const QString &current);

void editOpenTarget(QWidget *parent,const ObjectEvent &event,const Scene &scene,const Library &library,int source,std::function<void(QUuid,int)> apply);
