#pragma once
#include "prop_trigger.hpp"
#include "node_graph.hpp"
#include "document.hpp"
#include <optional>
class QComboBox;
class QMenu;

namespace studio_nodes {
QJsonArray triggerChoices();
void triggerMenu(QMenu *menu,std::function<void(QString)> choose);
void triggerCombo(QComboBox *box,bool show,const QString &prefix);
struct TriggerRequest {
    QString kind;
    int index=-1;       // replace a trigger, retaining its outgoing wires
    int input=-1;       // insert upstream of this node
    std::optional<QPointF> position;
    bool fixedOwner=false;
};
QString wireTrigger(logic::Graph &graph,const Scene &scene,int input,QUuid owner,
                    const QJsonObject &settings,QPointF position);
QString setTrigger(logic::Graph &graph,const Scene &scene,int index,QUuid owner,
                   const QJsonObject &settings,const QString &action={},const QString &argument={});
void triggerEditor(QWidget *parent,const Scene &scene,const Library &library,QUuid owner,
                   const QString &manifest,const logic::Graph &graph,TriggerRequest request,std::function<QString(logic::Graph)> apply);
}
