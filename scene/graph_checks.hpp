#pragma once
#include "cutscene.hpp"
#include "node_graph.hpp"
#include "document.hpp"
#include "rule_callbacks.hpp"

namespace logic {
struct Finding { int row; QString message; };

// Iterative Kosaraju traversal. Long signal chains must not consume the C++
// call stack. Only immediate edges participate, including single-node loops.
inline QSet<QString> cyclicHandlers(const QHash<QString,QStringList> &edges) {
    QHash<QString,QStringList> incoming;
    QSet<QString> seen,cyclic;
    QStringList order;
    struct Frame {QString event; int next=0;};
    for(auto it=edges.cbegin();it!=edges.cend();++it) {
        if(seen.contains(it.key()))continue;
        seen.insert(it.key());
        QList<Frame> stack{{it.key()}};
        while(!stack.isEmpty()) {
            auto &top=stack.last();
            const auto links=edges.constFind(top.event);
            if(links==edges.cend() || top.next>=links->size()) {
                order.append(top.event);
                stack.removeLast();
                continue;
            }
            const auto next=links->at(top.next++);
            incoming[next].append(top.event);
            if(next==top.event)cyclic.insert(next);
            if(seen.contains(next))continue;
            seen.insert(next);
            stack.append(Frame{next});
        }
    }
    while(!order.isEmpty()) {
        const auto root=order.takeLast();
        if(!seen.remove(root))continue;
        QStringList component{root};
        for(int i=0;i<component.size();++i)
            for(const auto &from:incoming.value(component.at(i)))
                if(seen.remove(from))component.append(from);
        if(component.size()>1)
            for(const auto &event:component)cyclic.insert(event);
    }
    return cyclic;
}

// Check compiled action order. Timer, input and panel callbacks are deferred
// edges: they can make a handler reachable, but cannot recurse in this tick.
inline QList<Finding> inspectGraph(const QJsonArray &rows,const Scene &scene,int *peak=nullptr) {
    struct Edge {QString from,to;int row;bool immediate;};
    QList<Edge> edges;
    QList<Finding> issues;
    QSet<QString> events,reachable,stopped,callbacks;
    // TileBoard dispatches contacts directly, without an Emit node.
    if(scene.tiles) for(const auto &actor:scene.tiles->actors)
        reachable.insert("signal:"+actor.name);
    if(scene.tiles && !scene.tiles->beatmap.isEmpty()) {
        for(QString event:{"Perfect","Good","Miss","Combo","Clear","Broken"})
            reachable.insert("signal:"+event);
        if(scene.tiles->beatmap["shift"].toInt()>0)reachable.insert("signal:Shift");
    }
    QHash<QString,int> entryRows;
    QHash<QString,QHash<int,QStringList>> immediate;
    QMap<QString,QString> writes;
    auto handler=[](QString event){return event.startsWith("function:") ? event.section('|',0,0) : event;};
    for(int n=0;n<rows.size();++n) {
        const auto row=rows[n].toArray();
        const auto event=handler(row[0].toString());
        events.insert(event);
        if(event.startsWith("function:") && row[0]==event)callbacks.insert(event);
        if(!entryRows.contains(event))entryRows[event]=n+1;
        if(!QStringList{"function","signal","timer","choice"}.contains(event.section(':',0,0))) reachable.insert(event);
        auto warn=[&](QString message){issues.append({n+1,message});};
        if(stopped.contains(event)) {warn("Unreachable after an action that stops "+event);continue;}
        auto target=[&](QString id) {
            if(scene.objectIndex(QUuid(id))<0) warn("Missing prop · pick an existing target");
        };
        if(event.startsWith("watch:")) {
            target(event.mid(6).section('|',0,0));
            events.insert(listenerKey(event));
            auto partner=event.section('|',2,2);
            if(!QUuid(partner).isNull())target(partner);
        }
        if(interactionTrigger(event.section(':',0,0)) || event.startsWith("contact:") || event.startsWith("collision:"))
            for(const auto &id:event.section(':',1).split('|')) target(id);
        auto link=[&](QString key,bool immediate=false) {
            if(!key.endsWith(":-")) edges.append({event,key,n+1,immediate});
        };
        forEachTest(row,[&](const QString &op,const QString &value,bool inverted){
            if(op=="cooldown" && !inverted)link("timer:"+value.section('=',0,0));
        });
        for(int i=3;i<row.size();i+=2) {
            const auto op=row[i].toString(),v=row[i+1].toString(),key=v.section('|',0,0);
            if(objectAction(op)) target(key);
            if(op=="stomp")link("signal:Stomp");
            if(op=="projectile") {link("signal:Charge");link("signal:Launch");}
            if(op=="ask") {
                for(int j=1;j<=v.count('|')-1;++j) link("choice:"+key+"="+QString::number(j));
            } else {
                QSet<QString> refs;
                collectRuleCallbacks(op,v,refs);
                for(const auto &ref:refs)link(ref,op=="call" || op=="invoke" || op=="emit" || op=="strike");
            }
            if(row[1]!="always") continue;
            if(QStringList{"finish","fail","return","panel","ask","checkpoint","save","load","deleteSave","respawn"}.contains(op))
                stopped.insert(event);
            QString field;
            if(op=="set" || op=="calc") field="counter "+v.section('=',0,0);
            if(op=="hud") field="HUD "+key;
            if(op=="show" || op=="hide") field="visibility "+v;
            if(op=="solid" || op=="passable") field="collision "+v;
            if(op=="after" || op=="every") field="timer "+v.section('=',0,0);
            if(field.isEmpty()) continue;
            const auto identity=event+"\n"+field;
            if(writes.contains(identity) && writes[identity]!=op+":"+v) warn("Conflicting writes to "+field+" on "+event);
            writes[identity]=op+":"+v;
        }
    }
    QHash<QString,QStringList> sync,all;
    for(const auto &e:edges) {
        all[e.from]<<e.to;
        if(e.immediate) sync[e.from]<<e.to;
        if(e.immediate)immediate[e.from][e.row]<<e.to;
        if((e.immediate && !events.contains(e.to)) ||
           (!e.immediate && e.to.startsWith("function:") && !callbacks.contains(e.to)))
            issues.append({e.row,"Missing handler for "+e.to});
    }
    // Calls and queued signals have separate budgets but share the same
    // triggering event. Count the more expensive arm per row for each limit.
    // Saturation bounds cycles and avoids expanding branching call trees.
    using Cost=QPair<int,int>; // additional calls, queued events
    QHash<QString,Cost> costs;
    for(int depth=0;depth<65 && !immediate.isEmpty();++depth) {
        QHash<QString,Cost> next;
        for(auto it=immediate.cbegin();it!=immediate.cend();++it) {
            Cost cost{};
            for(const auto &arms:it.value()) {
                Cost branch{};
                for(const auto &target:arms) {
                    auto child=costs.value(target);
                    if(target.startsWith("function:"))++child.first;
                    else ++child.second;
                    branch.first=qMax(branch.first,child.first);
                    branch.second=qMax(branch.second,child.second);
                }
                cost.first=qMin(32,cost.first+branch.first);
                cost.second=qMin(33,cost.second+branch.second);
            }
            next[it.key()]=cost;
        }
        if(costs==next)break;
        costs=std::move(next);
    }
    int maximum=0;
    for(auto it=entryRows.cbegin();it!=entryRows.cend();++it) {
        if(it.key().startsWith("function:"))continue;
        const auto cost=costs.value(it.key());
        maximum=qMax(maximum,1+cost.first);
        if(cost.first>=32)issues.append({it.value(),"Possible call limit exceeded · "+it.key()+
            " may need more than 32 dispatches including the trigger. Split the work across timers."});
        if(cost.second>32)issues.append({it.value(),"Possible signal limit exceeded · "+it.key()+
            " may queue more than 32 events. Split the work across timers."});
    }
    if(peak)*peak=maximum;
    auto queue=reachable.values();
    while(!queue.isEmpty()) {
        auto event=queue.takeLast();
        for(const auto &to:all.value(event)) if(!reachable.contains(to)) {reachable.insert(to);queue.append(to);}
    }
    const auto cyclic=cyclicHandlers(sync);
    QSet<QString> checked;
    for(int n=0;n<rows.size();++n) {
        auto event=handler(rows[n].toArray()[0].toString());
        if(checked.contains(event)) continue;
        checked.insert(event);
        if(!reachable.contains(event)) issues.append({n+1,"Unreachable handler · "+event});
        if(cyclic.contains(event))issues.append({n+1,"Possible immediate cycle · "+event});
    }
    return issues;
}
}
