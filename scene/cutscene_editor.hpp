#pragma once
#include "cutscene_timeline.hpp"
#include "document.hpp"

class QWidget;
namespace studio_nodes {
void cutsceneDialog(QWidget *parent,const Scene &scene,const Library &library,
                    const logic::Graph &graph,int index,const std::function<QString(QString)> &propName,
                    const std::function<void(logic::Graph)> &apply,bool creating);
}
