#pragma once
#include "document.hpp"
#include "gameplay.hpp"
#include "subgraphs.hpp"
#include "project_assets.hpp"
#include "node_presets.hpp"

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
        for(auto edge:arg.section('|',1).split(';').mid(1)) {
            const auto fn=edge.section(',',3,3);
            if(fn!="-")callbacks.insert("function:"+fn);
        }
    if(op=="strike" && arg.section(',',-1)!="-") callbacks.insert("signal:"+arg.section(',',-1));
    if (op=="emit") callbacks.insert("signal:"+arg);
    if (op=="panel") for(const auto &button:arg.split('|').mid(5)) {
        const auto signal=button.section('=',1);
        if(signal!="-") callbacks.insert("signal:"+signal);
    }
    if (op=="after" || op=="every") callbacks.insert("timer:"+arg.section('=',0,0));
    if (op=="ask") callbacks.insert("choice:"+arg.section('|',0,0));
}

// Track rows by ordinal. Identical actions are distinct, and a single
// condition can own several actions. Only follow outbound callback edges.
inline QString callbackKey(const QString &trigger) {
    return trigger.section('|',0,0).section('=',0,0);
}
inline QSet<int> linkedRows(const QJsonArray &rows,QSet<int> roots) {
    QMultiHash<QString,int> handlers;
    for(int i=0;i<rows.size();++i)handlers.insert(callbackKey(rows[i].toArray()[0].toString()),i);
    auto queue=roots.values();
    QSet<QString> seen;
    while(!queue.isEmpty()) {
        const auto row=rows[queue.takeLast()].toArray();
        QSet<QString> callbacks;
        for(int i=3;i<row.size();i+=2)collectRuleCallbacks(row[i].toString(),row[i+1].toString(),callbacks);
        for(const auto &key:callbacks) {
            if(seen.contains(key))continue;
            seen.insert(key);
            for(int i:handlers.values(key))if(!roots.contains(i)) {roots.insert(i);queue.append(i);}
        }
    }
    return roots;
}
inline QSet<int> propRows(const QJsonArray &rows,const QSet<QUuid> &members,bool startup) {
    QSet<int> result;
    for(int i=0;i<rows.size();++i) {
        const auto row=rows[i].toArray();
        const auto trigger=row[0].toString();
        if(interactionTrigger(trigger.section(':',0,0)) || trigger.startsWith("contact:") || trigger.startsWith("collision:"))
            for(const auto &id:trigger.section(':',1).split('|')) if(members.contains(QUuid(id)))result.insert(i);
        if(startup && trigger=="start")
            for(int k=3;k<row.size();k+=2)
                if(objectAction(row[k].toString()) && members.contains(QUuid(row[k+1].toString().section('|',0,0))))result.insert(i);
    }
    return result;
}
inline QJsonArray rowsAt(const QJsonArray &rows,const QSet<int> &indices) {
    QJsonArray result;
    for(int i=0;i<rows.size();++i)if(indices.contains(i))result.append(rows[i]);
    return result;
}
inline QJsonArray ownedRules(const Scene &scene,const QSet<QUuid> &members,bool startup,QJsonArray *layout=nullptr) {
    const auto indices=linkedRows(scene.rules,propRows(scene.rules,members,startup));
    if(layout) {
        const auto graph=logic::sceneGraph(scene.nodeLayout,scene.rules,scene.arena?GameKind::Arena:GameKind::Room);
        *layout=logic::encode(logic::ruleSubset(graph,indices));
    }
    return rowsAt(scene.rules,indices);
}

inline QSet<QUuid> physicalRuleTargets(const QJsonArray &rows) {
    QSet<QUuid> targets;
    for(const auto &row:rows) {
        const auto trigger=row.toArray().at(0).toString();
        if(trigger.startsWith("contact:") || trigger.startsWith("collision:"))
            for(const auto &id:trigger.section(':',1).split('|'))targets.insert(QUuid(id));
    }
    targets.remove(QUuid());
    return targets;
}
inline bool hasPhysicalRule(const QJsonArray &rows,const QUuid &id) {
    return physicalRuleTargets(rows).contains(id);
}
inline bool hasBehavior(const Scene &scene,const Object &prop) {
    return !prop.event.trigger.isEmpty() || hasPhysicalRule(scene.rules,prop.id);
}

inline QSet<QString> callbackNames(const QJsonArray &rows) {
    QSet<QString> names;
    for(const auto &v:rows) {
        const auto r=v.toArray();
        const auto event=r[0].toString();
        if(event.startsWith("function:") || event.startsWith("timer:") ||
           event.startsWith("signal:") || event.startsWith("choice:")) names.insert(callbackKey(event).section(':',1));
        QSet<QString> refs;
        for(int i=3;i<r.size();i+=2) {
            collectRuleCallbacks(r[i].toString(),r[i+1].toString(),refs);
            if(r[i]=="cancel")names.insert(r[i+1].toString());
        }
        for(const auto &ref:refs)names.insert(ref.section(':',1));
        if(r[1]=="running")names.insert(r[2].toString());
        if(r[1]=="chain")for(auto entry:r[2].toArray())if(entry.toArray()[1]=="running")names.insert(entry.toArray()[2].toString());
    }
    return names;
}

inline QJsonArray instanceRules(const QJsonArray &rules,const QMap<QUuid,QUuid> &ids,QSet<QString> &reserved) {
    // Allocate from the destination namespace, including names already issued
    // in this batch. The same preview and edit yield the same aliases.
    QMap<QString,QString> names;
    reserved.unite(callbackNames(rules));
    auto localize=[&](const QString &key) {
        if(key.isEmpty() || names.contains(key))return;
        const auto alias=logic::subgraphs::unique(key,reserved);
        names.insert(key,alias);
        reserved.insert(alias);
    };
    for(const auto &v:rules) {
        const auto r=v.toArray();
        if(r[0].toString().startsWith("function:"))localize(callbackKey(r[0].toString()).section(':',1));
        for(int i=3;i<r.size();i+=2) {
            QSet<QString> refs;
            collectRuleCallbacks(r[i].toString(),r[i+1].toString(),refs);
            // An unconnected defeat signal is an output to the receiving scene.
            // Only rename it when copying a bundled handler with the enemy.
            if(r[i]=="strike" && std::none_of(rules.begin(),rules.end(),[&](const auto &v){
                return refs.contains(v.toArray()[0].toString());
            })) continue;
            auto sorted=refs.values();
            sorted.sort();
            for(const auto &ref:sorted)localize(ref.section(':',1));
        }
    }
    auto link=[&](QString value) {
        auto parts=value.split('|');
        for (auto &id:parts) if (ids.contains(QUuid(id))) id=ids.value(QUuid(id)).toString(QUuid::WithoutBraces);
        return parts.join('|');
    };
    QJsonArray extra;
    for (auto v:rules) {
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
            if(op=="strike") {
                const auto signal=value.section(',',-1);
                row[i+1]=link(value).section(',',0,2)+","+names.value(signal,signal);
            }
            if (op=="emit" || op=="after" || op=="every" || op=="ask" || op=="cancel") {
                auto key=value.section(op=="ask" ? '|' : '=',0,0);
                row[i+1]=names.value(key,key)+value.mid(key.size());
            }
        }
        extra.append(row);
    }
    return extra;
}

// All three reuse paths append one independently editable graph. The layout
// is optional for older presets. Its operands must match the validated rules.
inline QString appendInstance(logic::Graph &graph,const QJsonArray &rules,const QJsonArray &layout,
                              const QMap<QUuid,QUuid> &ids,QSet<QString> &reserved,GameKind kind) {
    if(rules.isEmpty())return {};
    const auto extra=instanceRules(rules,ids,reserved);
    auto issue=validateRules(extra,kind);
    if(!issue.isEmpty())return issue;
    auto part=logic::sceneGraph(layout,rules,kind);
    if(!logic::rebindRows(part,extra,kind))return "Could not remap behavior connections.";
    logic::isolateValues(part);
    double top=0,first=part.first().pos.y();
    int group=0;
    for(const auto &n:std::as_const(graph)) {top=std::max(top,n.pos.y()+164);group=std::max(group,n.group);}
    for(const auto &n:std::as_const(part))first=std::min(first,n.pos.y());
    const int base=graph.size();
    for(auto &n:part) {
        if(n.input>=0)n.input+=base;
        if(n.group)n.group+=group;
        n.pos.ry()+=top-first;
    }
    graph+=part;
    return {};
}

// Shared collisions are keyed by both partners. Preserve a different
// partner's rule. A callback is private only if no surviving row reaches it.
inline QString prepareBehavior(Scene &draft,const QSet<QUuid> &targets,QUuid source,
                               const QJsonArray &rules,const QJsonArray &layout,QJsonObject *plan) {
    const auto kind=draft.arena?GameKind::Arena:GameKind::Room;
    auto roots=propRows(draft.rules,targets,false);
    QSet<QString> pairs;
    for(const auto &v:rules) {
        const auto trigger=v.toArray()[0].toString();
        if(!trigger.startsWith("collision:"))continue;
        for(auto id:targets) {
            auto parts=trigger.section(':',1).split('|');
            for(auto &p:parts)if(QUuid(p)==source)p=id.toString(QUuid::WithoutBraces);
            pairs.insert("collision:"+parts.join('|'));
        }
    }
    roots.removeIf([&](int i) {
        const auto t=draft.rules[i].toArray()[0].toString();
        return t.startsWith("collision:") && !pairs.contains(t);
    });
    const auto candidates=linkedRows(draft.rules,roots);
    QSet<int> retained;
    for(int i=0;i<draft.rules.size();++i)if(!candidates.contains(i))retained.insert(i);
    retained=linkedRows(draft.rules,retained);
    auto graph=logic::ruleSubset(logic::sceneGraph(draft.nodeLayout,draft.rules,kind),retained);
    const auto kept=rowsAt(draft.rules,retained);
    auto reserved=callbackNames(kept);
    for(const auto &obj:std::as_const(draft.objects)) if(targets.contains(obj.id)) {
        auto error=appendInstance(graph,rules,layout,{{source,obj.id}},reserved,kind);
        if(!error.isEmpty())return error;
    }
    QJsonArray rows;
    auto error=logic::compile(graph,kind,rows);
    if(!error.isEmpty())return error;
    if(plan) {
        QJsonArray added;
        for(int i=kept.size();i<rows.size();++i)added.append(rows[i]);
        *plan={{"added",added},{"removed",rowsAt(draft.rules,candidates-retained)},
               {"shared",rowsAt(draft.rules,retained & candidates)},{"retained",kept}};
    }
    if(!roots.isEmpty() || !rules.isEmpty()) {
        draft.rules=rows;
        draft.nodeLayout=logic::encode(graph);
    }
    return {};
}

inline QString behaviorSummary(const QJsonObject &plan) {
    return QString("Add %1 rules, remove %2 and keep %3. Shared callbacks kept: %4.")
        .arg(plan["added"].toArray().size()).arg(plan["removed"].toArray().size())
        .arg(plan["retained"].toArray().size()).arg(plan["shared"].toArray().size());
}

inline QString behaviorDetails(const Scene &scene,const QJsonObject &plan) {
    const auto ids=plan["ids"].toObject();
    QHash<QString,QString> originals;
    for(auto it=ids.begin();it!=ids.end();++it)originals.insert(it.value().toString(),it.key());
    auto label=[&](QString id) {
        const auto src=originals.value(id,id);
        int i=scene.objectIndex(QUuid(src));
        if(i<0)return id;
        const auto &obj=scene.objects[i];
        return QString("%1 #%2%3").arg(obj.instanceName.isEmpty()?obj.asset:obj.instanceName)
            .arg(i+1).arg(src==id?"":" (copy)");
    };
    QStringList lines;
    for(auto key:{"added","removed","shared","retained"}) {
        const auto rows=plan[key].toArray();
        if(rows.isEmpty())continue;
        lines<<QString("\n%1 (%2)").arg(QString(key).toUpper()).arg(rows.size());
        for(const auto &v:rows) {
            const auto row=v.toArray();
            const auto trigger=row[0].toString();
            const auto op=trigger.section(':',0,0);
            auto text=logic::caption(op);
            if(trigger.contains(':')) {
                auto args=trigger.section(':',1).split('|');
                if(op=="collision" || op=="contact" || interactionTrigger(op))
                    for(auto &id:args)id=label(id);
                text+=" "+args.join(" / ");
            }
            if(row[1]=="chain") {
                for(const auto &test:row[2].toArray()) {
                    auto fields=test.toArray();
                    text+=" "+fields[0].toString()+" "+logic::caption(fields[1].toString())+" "+fields[2].toString();
                }
            } else if(row[1]!="always")text+=" · "+logic::caption(row[1].toString())+" "+row[2].toString();
            for(int j=3;j<row.size();j+=2) {
                const auto action=row[j].toString();
                auto value=row[j+1].toString();
                if(objectAction(action)) {
                    const auto id=value.section('|',0,0);
                    value=label(id)+value.mid(id.size());
                }
                text+=(j==3?" → ":" / Else ")+logic::caption(action)+" "+value;
            }
            lines<<text;
        }
    }
    return lines.join('\n').trimmed();
}

inline QString saveBehaviorComponent(const QString &project,const QString &name,const Scene &scene,
                                     const Object &o,const ObjectEvent &event,QJsonObject &data,bool preview) {
    if(name.isEmpty() || name.size()>48 || studio_nodes::builtinName(name,true))return "Choose a unique name of up to 48 characters.";
    if(!event.destination.isEmpty() || !event.openTarget.isNull() || !hasBehavior(scene,o))
        return "Use an object behavior without external door or prop links.";
    data=event.trigger.isEmpty()?QJsonObject{}:event.json();
    if(!event.trigger.isEmpty())data["id"]="template";
    data["source"]=o.id.toString();
    QJsonArray layout;
    data["rules"]=ownedRules(scene,{o.id},false,&layout);
    if(!layout.isEmpty())data["layout"]=layout;
    if(project_assets::projectId(project).isEmpty())return {};
    project_assets::Store store(QFileInfo(project).absoluteDir());
    for(auto entry:store.values("behavior"))if(!entry.first.compare(name,Qt::CaseInsensitive))return "Choose a unique project behavior name.";
    return preview ? QString() : store.save("behavior",name,data);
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
    part.rules=ownedRules(scene,members,true,&part.nodeLayout);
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
inline QJsonObject prefabOverrides(const Object &o) {
    QJsonObject result;
    if(o.prefab.isEmpty())return result;
    const auto values=inheritedProps(o,QUuid(o.prefab["source"].toString()));
    for(auto it=values.begin();it!=values.end();++it)
        if(it.key()!="source" && it.value()!=o.prefab.value(it.key()))result[it.key()]=it.value();
    return result;
}
inline int updateLinked(Scene &room,int index,bool revert,const QString &property={},const QJsonObject &refresh={}) {
    if(index<0 || index>=room.objects.size()) return 0;
    const auto &selected=room.objects[index];
    QUuid source(selected.prefab["source"].toString());
    if(source.isNull()) return 0;
    const auto next=!refresh.isEmpty() ? refresh : revert ? selected.prefab : inheritedProps(selected,source);
    if(property=="source" || (!property.isEmpty() && !next.contains(property)))return 0;
    int count=0;
    for(int i=0;i<room.objects.size();++i) {
        auto &o=room.objects[i];
        if(QUuid(o.prefab.value("source").toString())!=source || (revert && i!=index)) continue;
        auto values=inheritedProps(o,source);
        for(auto k=next.begin();k!=next.end();++k) {
            if(k.key()=="source" || (!property.isEmpty() && property!=k.key()))continue;
            if(revert || values.value(k.key())==o.prefab.value(k.key()))values[k.key()]=k.value();
            o.prefab[k.key()]=k.value();
        }
        o.angle=values["yaw"].toDouble(o.angle);
        o.rotationX=values["pitch"].toDouble(o.rotationX);o.rotationZ=values["roll"].toDouble(o.rotationZ);
        o.height=values["height"].toDouble(o.height);
        for(int j=0;j<3;++j) o.scale[j]=values[QString("s")+"xyz"[j]].toDouble(o.scale[j]);
        if(!o.event.trigger.isEmpty()) {
            o.event.prompt=values["prompt"].toString();o.event.message=values["message"].toString();
            o.event.required=values["required"].toString();o.event.give=values["give"].toString();
            o.event.otherwise=values["otherwise"].toString();o.event.sound=values["sound"].toBool();
        }
        ++count;
    }
    return count;
}

inline QString insertPrefab(Scene &destination,const Scene &part,QPointF anchor,QSet<int> &added,bool linked=false) {
    auto scene=destination;
    const auto first=scene.objects.size();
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
    for (auto o:part.objects) {
        o.prefab=linked ? inheritedProps(o,o.id) : QJsonObject();
        o.id=ids[o.id];
        o.editor=std::make_shared<Object::EditorState>();
        if (!o.event.trigger.isEmpty()) o.event.id=QUuid::createUuid().toString(QUuid::WithoutBraces);
        if (!o.event.openTarget.isNull()) o.event.openTarget=ids[o.event.openTarget];
        o.position+=offset;
        scene.objects<<o;
    }
    if(!part.rules.isEmpty()) {
        auto graph=logic::sceneGraph(scene.nodeLayout,scene.rules,GameKind::Room);
        auto reserved=callbackNames(scene.rules);
        auto issue=appendInstance(graph,part.rules,part.nodeLayout,ids,reserved,GameKind::Room);
        if(!issue.isEmpty())return issue;
        issue=logic::compile(graph,GameKind::Room,scene.rules);
        if(!issue.isEmpty())return issue;
        scene.nodeLayout=logic::encode(graph);
        issue=scene.checkTargets();
        if(!issue.isEmpty())return issue;
    }
    destination=std::move(scene);
    for(int i=first;i<destination.objects.size();++i)added.insert(i);
    return {};
}
