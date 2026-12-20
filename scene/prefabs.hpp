#pragma once
#include "document.hpp"
#include "gameplay.hpp"
#include "node_graph.hpp"

// Keep each copy's guard and keyframe signals local to that instance.
template<typename F>
inline QString mapCues(const QString &op,QString value,F map) {
    if(op!="timeline" && op!="cameraPath" && op!="guard") return value;
    auto keys=value.section('|',-1).split(';');
    for(auto &key:keys) {
        auto parts=key.split(',');
        for(int i=op=="guard"?4:6;i<parts.size() && (op!="guard" || i<6);++i)
            if(parts[i]!="-") parts[i]=map(parts[i]);
        key=parts.join(',');
    }
    return (op=="cameraPath" ? QString() : value.section('|',0,0)+"|")+keys.join(';');
}

// Both the scene explorer and prefab extraction follow these callbacks.
inline void collectRuleCallbacks(const QString &op,const QString &arg,QSet<QString> &callbacks) {
    mapCues(op,arg,[&](QString cue){callbacks.insert("signal:"+cue);return cue;});
    if(op=="invoke") callbacks.insert("function:"+arg.section('|',1));
    if(op=="call") callbacks.insert("function:"+arg.section('|',0,0));
    if(op=="machine")
        for(auto edge:arg.section('|',1).split(';').mid(1)) callbacks.insert("function:"+edge.section(',',3,3));
    if (op=="emit") callbacks.insert("signal:"+arg);
    if (op=="panel") for(const auto &button:arg.split('|').mid(5)) {
        const auto signal=button.section('=',1);
        if(signal!="-") callbacks.insert("signal:"+signal);
    }
    if (op=="after" || op=="every") callbacks.insert("timer:"+arg.section('=',0,0));
    if (op=="ask") callbacks.insert("choice:"+arg.section('|',0,0));
}

// Prefabs use the scene codec so embedded assets get the same validation.
// Carry only rules owned by this selection, plus their named callbacks.
inline QString makePrefab(const Scene &scene,const QSet<int> &selected,Scene &part) {
    if (scene.tiles || scene.arena || selected.isEmpty()) return "Select free props in a 3D room.";
    part={};
    QSet<QUuid> members;
    for (int i=0;i<scene.objects.size();++i) if (selected.contains(i)) {
        if (!scene.canOpen(-1,i)) return "Select free props only.";
        part.objects<<scene.objects[i];
        members.insert(scene.objects[i].id);
    }
    if (members.isEmpty()) return "Select a prop first.";
    QSet<QString> callbacks;
    QSet<int> included;
    bool again=true;
    while (again) {
        again=false;
        for (int i=0;i<scene.rules.size();++i) {
            if (included.contains(i)) continue;
            const auto row=scene.rules[i].toArray();
            const auto trigger=row[0].toString();
            bool belongs=callbacks.contains(trigger.section('|',0,0)) || callbacks.contains(trigger);
            if (interactionTrigger(trigger.section(':',0,0)) || trigger.startsWith("contact:") || trigger.startsWith("collision:"))
                for (auto id:trigger.section(':',1).split('|')) belongs|=members.contains(QUuid(id));
            if (trigger=="start")
                for (int k=3;k<row.size();k+=2)
                    if (objectAction(row[k].toString())) belongs|=members.contains(QUuid(row[k+1].toString().section('|',0,0)));
            for (const auto &name:callbacks)
                if (name.startsWith("choice:") && trigger.startsWith(name+"=")) belongs=true;
            if (!belongs) continue;
            included.insert(i);
            for (int k=3;k<row.size();k+=2) {
                const auto op=row[k].toString(),arg=row[k+1].toString();
                collectRuleCallbacks(op,arg,callbacks);
            }
            again=true;
        }
    }
    for (int i=0;i<scene.rules.size();++i) if (included.contains(i)) part.rules.append(scene.rules[i]);
    if (!part.checkTargets().isEmpty()) return "Include the linked props in the selection.";
    for (const auto &obj:part.objects) if (!obj.event.destination.isEmpty()) return "Keep project doors outside reusable prefabs.";
    return {};
}

// Source IDs stay stable in .picoprefab files. Instances inherit each
// property independently, so moving a prop never changes its neighbours.
inline QJsonObject inheritedProps(const Object &o,QUuid source) {
    return {{"source",source.toString()},{"yaw",o.angle},{"pitch",o.rotationX},{"roll",o.rotationZ},
        {"sx",o.scale[0]},{"sy",o.scale[1]},{"sz",o.scale[2]},{"height",o.height},
        {"prompt",o.event.prompt},{"message",o.event.message},{"required",o.event.required},
        {"give",o.event.give},{"otherwise",o.event.otherwise},{"sound",o.event.sound}};
}
inline int updateLinked(Scene &room,int index,bool revert) {
    if(index<0 || index>=room.objects.size()) return 0;
    const auto &selected=room.objects[index];
    QUuid source(selected.prefab["source"].toString());
    if(source.isNull()) return 0;
    const auto next=revert ? selected.prefab : inheritedProps(selected,source);
    int count=0;
    for(int i=0;i<room.objects.size();++i) {
        auto &o=room.objects[i];
        if(QUuid(o.prefab.value("source").toString())!=source || (revert && i!=index)) continue;
        auto values=inheritedProps(o,source);
        for(auto k=next.begin();k!=next.end();++k)
            if(revert || values.value(k.key())==o.prefab.value(k.key())) values[k.key()]=k.value();
        o.angle=values["yaw"].toDouble(o.angle);
        o.rotationX=values["pitch"].toDouble(o.rotationX);o.rotationZ=values["roll"].toDouble(o.rotationZ);
        o.height=values["height"].toDouble(o.height);
        for(int j=0;j<3;++j) o.scale[j]=values[QString("s")+"xyz"[j]].toDouble(o.scale[j]);
        if(!o.event.trigger.isEmpty()) {
            o.event.prompt=values["prompt"].toString();o.event.message=values["message"].toString();
            o.event.required=values["required"].toString();o.event.give=values["give"].toString();
            o.event.otherwise=values["otherwise"].toString();o.event.sound=values["sound"].toBool();
        }
        o.prefab=next;++count;
    }
    return count;
}

inline QString insertPrefab(Scene &scene,const Scene &part,QPointF anchor,QSet<int> &added,bool linked=false) {
    if (part.tiles || part.arena || part.objects.isEmpty() || scene.tiles || scene.arena ||
        !part.checkTargets().isEmpty() || part.objects.size()+scene.objects.size()>objectLimit)
        return "Choose a valid prop prefab that fits this room.";
    QMap<QUuid,QUuid> ids;
    const auto offset=anchor-part.objects.first().position;
    for (const auto &o:part.objects) {
        const auto p=o.position+offset;
        if (o.terrain || o.placement || !o.event.destination.isEmpty() ||
            std::abs(p.x())>worldRadius || std::abs(p.y())>worldRadius) return "Prefab does not fit here.";
        ids[o.id]=QUuid::createUuid();
    }
    // Localize internal signals, timers and answer IDs for repeated instances.
    QMap<QString,QString> names;
    const auto suffix="_"+ids.first().toString(QUuid::WithoutBraces).left(7);
    for (auto v:part.rules) {
        const auto r=v.toArray();
        if(r[0].toString().startsWith("function:")) {
            auto fn=r[0].toString().section(':',1).section('|',0,0);
            names[fn]=fn.left(12)+suffix;
        }
        for (int i=3;i<r.size();i+=2) {
            const auto op=r[i].toString(),arg=r[i+1].toString();
            mapCues(op,arg,[&](QString cue){return names[cue]=cue.left(12)+suffix;});
            if (op=="panel") for(const auto &button:arg.split('|').mid(5)) {
                const auto signal=button.section('=',1);
                if(signal!="-") names[signal]=signal.left(12)+suffix;
            }
            if (op=="emit" || op=="after" || op=="every" || op=="ask") {
                const auto name=arg.section(op=="ask" ? '|' : '=',0,0);
                names[name]=name.left(12)+suffix;
            }
        }
    }
    auto link=[&](QString value) {
        auto parts=value.split('|');
        for (auto &id:parts) if (ids.contains(QUuid(id))) id=ids.value(QUuid(id)).toString(QUuid::WithoutBraces);
        return parts.join('|');
    };
    for (auto o:part.objects) {
        o.prefab=linked ? inheritedProps(o,o.id) : QJsonObject();
        o.id=ids[o.id];
        o.editor=std::make_shared<Object::EditorState>();
        if (!o.event.trigger.isEmpty()) o.event.id=QUuid::createUuid().toString(QUuid::WithoutBraces);
        if (!o.event.openTarget.isNull()) o.event.openTarget=ids[o.event.openTarget];
        o.position+=offset;
        added.insert(scene.objects.size());
        scene.objects<<o;
    }
    QJsonArray extra;
    for (auto v:part.rules) {
        auto row=v.toArray();
        const auto trigger=row[0].toString(),event=trigger.section(':',0,0),arg=trigger.section(':',1);
        if (interactionTrigger(event) || event=="contact" || event=="collision") row[0]=event+":"+link(arg);
        if (event=="signal" || event=="timer" || event=="choice" || event=="function") {
            auto key=arg.section('=',0,0).section('|',0,0);
            row[0]=event+":"+names.value(key,key)+arg.mid(key.size());
        }
        if (row[1]=="running") row[2]=names.value(row[2].toString(),row[2].toString());
        if (row[1]=="chain") {
            QJsonArray chain;
            for (auto condition:row[2].toArray()) {
                auto test=condition.toArray();
                if (test[1]=="running") test[2]=names.value(test[2].toString(),test[2].toString());
                chain.append(test);
            }
            row[2]=chain;
        }
        for (int i=3;i<row.size();i+=2) {
            auto op=row[i].toString(),value=row[i+1].toString();
            if (objectAction(op)) row[i+1]=link(value);
            if(op=="guard" || op=="timeline" || op=="cameraPath")
                row[i+1]=mapCues(op,row[i+1].toString(),[&](QString cue){return names.value(cue,cue);});
            if(op=="call") {
                const auto fn=value.section('|',0,0);
                row[i+1]=names.value(fn,fn)+value.mid(fn.size());
            }
            if(op=="panel") {
                auto fields=value.split('|');
                for(int j=5;j<fields.size();++j) {
                    const auto signal=fields[j].section('=',1);
                    fields[j]=fields[j].section('=',0,0)+"="+names.value(signal,signal);
                }
                row[i+1]=fields.join('|');
            }
            if(op=="invoke") {
                auto fn=value.section('|',1);
                row[i+1]=link(value).section('|',0,0)+"|"+names.value(fn,fn);
            }
            if(op=="machine") {
                auto rows=link(value).split(';');
                for(int k=1;k<rows.size();k++) {
                    auto fields=rows[k].split(',');
                    if(fields.size()==5) fields[3]=names.value(fields[3],fields[3]);
                    rows[k]=fields.join(',');
                }
                row[i+1]=rows.join(';');
            }
            if (op=="emit" || op=="after" || op=="every" || op=="ask" || op=="cancel") {
                auto key=value.section(op=="ask" ? '|' : '=',0,0);
                row[i+1]=names.value(key,key)+value.mid(key.size());
            }
        }
        extra.append(row);
    }
    // Preserve hand-placed nodes in the destination graph.
    if (!scene.nodeLayout.isEmpty() && !extra.isEmpty()) {
        auto graph=logic::decode(scene.nodeLayout);
        QJsonArray compiled;
        if (logic::compile(graph,GameKind::Room,compiled).isEmpty() && compiled==scene.rules) {
            double top=0;
            for (const auto &node:graph) top=std::max(top,node.pos.y()+164);
            const int base=graph.size();
            for (auto n:logic::fromRules(extra)) {
                if (n.input>=0) n.input+=base;
                n.pos.ry()+=top;
                graph.append(n);
            }
            scene.nodeLayout=logic::encode(graph);
        }
    }
    for (auto row:extra) scene.rules.append(row);
    return {};
}
