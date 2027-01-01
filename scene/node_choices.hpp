#pragma once
#include "node_graph.hpp"
#include <QMenu>

struct Scene;
class QComboBox;

namespace studio_nodes {
// QMenu::clear removes actions but leaves child menus alive. Shared menus
// such as Subgraphs are parented to the workspace and must survive a rebuild.
inline void clearNodeMenu(QMenu *menu) {
    menu->clear();
    qDeleteAll(menu->findChildren<QMenu *>(QString(),Qt::FindDirectChildrenOnly));
}

struct ValueChoice {
    QString label,value,source;
};
using ValueChoices=QList<ValueChoice>;
inline bool audioValue(const QString &op) {return logic::musicClip(op) || logic::effectClip(op);}
inline QString choiceType(const QString &op) {
    if(op=="setSetting")return "Setting value";
    if(op=="lowPower") return "Idle mode";
    if(op=="save" || op=="load" || op=="deleteSave")return "Save slot";
    if(op=="getSetting" || op=="deleteSetting")return "Setting";
    if(op=="projectile") return "Shooter";
    if(op=="timer" || op=="running" || op=="cancel") return "Timer";
    if(op=="pressed" || op=="held" || op=="released") return "Input";
    if(op=="trackQuest") return "Quest";
    if(op=="clearHud") return "HUD";
    const auto type=logic::valueType(op);
    return audioValue(op) || type=="Item" || type=="Flag" || type=="Signal" ? type : QString();
}
inline bool canCreateChoice(const QString &op) {return !audioValue(op) && op!="projectile" && op!="lowPower";}
inline bool namedValue(const QString &op) {return !choiceType(op).isEmpty();}
inline QString clipName(const QString &value) {
    if(value.startsWith("arg.")) return "Parameter · "+value.mid(4);
    return value.section('|',0,0);
}
inline QString settingLabel(const QString &value) {
    const auto key=value.section('=',0,0);
    const QString label=key=="music"?"Music":key=="sound"?"Sound FX":key=="lowPower"?"Low power mode":"";
    if(label.isEmpty())return value;
    if(!value.contains('='))return label;
    return label+(value.endsWith("=1")?" · On":" · Off");
}
inline QString displayValue(const logic::Node &n) {
    if(n.op=="setSetting" || n.op=="getSetting" || n.op=="deleteSetting")return settingLabel(n.value);
    if(n.op=="lowPower")return n.value=="off"?"Keep awake":n.value=="on"?"Allow dimming":n.value;
    if(audioValue(n.op)) return clipName(n.value);
    if(n.op=="call" || n.op=="function" || n.op=="hud") return n.value.section('|',0,0);
    if(n.op=="panel") return n.value.section('|',1,1);
    if(n.op=="cutscene") return cutscene::read(n.value)["name"].toString("Edit cutscene…");
    if(n.op=="projectile") return n.value.section(',',0,0)+" · "+n.value.section(',',1,1);
    if(n.op=="flight") {
        const auto parts=n.value.split(',');
        return QString("Move %1, %2 · %3 ms").arg(parts.value(4),parts.value(5),parts.value(6));
    }
    if(n.op=="cameraPath") return "Edit timeline…";
    return n.value;
}
ValueChoices valueChoices(const logic::Graph &graph,int index,const QString &manifest,const Scene *scene,bool local);
void fillChoices(QComboBox *box,const ValueChoices &choices,const QString &current);
inline void chooseValue(logic::Graph &graph,int index,const QString &value) {
    if(audioValue(graph[index].op) && value.startsWith("arg.")) graph[index].sharedValue={};
    logic::assignValue(graph,index,value);
}
}
