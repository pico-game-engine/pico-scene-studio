#pragma once
#include "prop_trigger.hpp"
#include "node_graph.hpp"
#include "document.hpp"

namespace studio_nodes {
QJsonArray triggerChoices();
QString setTrigger(logic::Graph &graph,const Scene &scene,int index,QUuid owner,
                   const QJsonObject &settings,const QString &action={},const QString &argument={});
void triggerEditor(QWidget *parent,const Scene &scene,const Library &library,QUuid owner,
                   const logic::Graph &graph,int index,std::function<QString(logic::Graph)> apply);
}
