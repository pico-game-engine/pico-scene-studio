#pragma once
#include "node_commands.hpp"

namespace studio_nodes {
// Indices refer to the full graph, including nodes outside the current canvas filter.
// Compute once on press, so repainting a drag never walks a chain per socket.
struct WireOptions {
    QSet<int> inputs,outputs,values;
    QSet<Type> add;
    QMap<Type,QStringList> addOperations,inputOperations;
    int branch=-1;
    QStringList linkedActions;

    WireOptions()=default;
    WireOptions(const Graph &g,int source,const Catalog &catalog) {
        if(source<0 || source>=g.size())return;
        const auto &s=g[source];
        QHash<int,int> actions;
        QSet<int> alternatives;
        QMultiHash<int,int> children;
        for(int i=0;i<g.size();++i) {
            const auto &n=g[i];
            if(n.input<0)continue;
            if(n.type==Else)alternatives.insert(n.input);
            if(n.type==Action)++actions[n.input];
            if(n.type==Condition)children.insert(n.input,i);
        }
        // A single Always compiles to an unconditional rule. A longer chain,
        // even one ending in Always, is still a condition in the runtime.
        auto unconditional=[&](int i) {
            return g[i].type==Condition && g[i].op=="always" && g[i].join=="AND" &&
                g[i].input>=0 && g[i].input<g.size() && g[g[i].input].type==Trigger;
        };
        auto allows=[&](int parent,Type child){
            if(parent<0 || parent>=g.size() || !accepts(g[parent].type,child))return false;
            if(child==Else)return !unconditional(parent) && !alternatives.contains(parent) && actions.value(parent)==1;
            if(child==Condition && (g[parent].op=="once" || g[parent].op=="always"))return false;
            return child!=Action || !alternatives.contains(parent) || !actions.value(parent);
        };
        // A condition carries its entire branch when reconnected. Propagate
        // each restriction at most once per node, even in a cyclic draft.
        QVector<QString> required(g.size());
        for(int i=0;i<g.size();++i)if(g[i].type>=Action) {
            const auto event=requiredTrigger(g[i].op);
            if(event.isEmpty())continue;
            for(int j=i;j>=0 && j<g.size() && g[j].type!=Trigger;j=g[j].input) {
                if(required[j]==event || required[j]=="conflict")break;
                required[j]=required[j].isEmpty()?event:QString("conflict");
            }
        }
        // Cache resolved roots for Return and Allow, including disconnected drafts.
        QVector<int> roots(g.size(),-2);
        auto rootOf=[&](int i) {
            QList<int> path;
            while(i>=0 && i<g.size() && roots[i]==-2) {
                if(g[i].type==Trigger){roots[i]=i;break;}
                path<<i;
                roots[i]=-1;
                i=g[i].input;
            }
            const int root=i>=0 && i<g.size()?roots[i]:-1;
            for(int j:path)roots[j]=root;
            return root;
        };
        auto fits=[&](int parent,const QString &event) {
            if(event.isEmpty())return true;
            if(event=="start")return g[parent].op=="start" ||
                (unconditional(parent) && g[g[parent].input].op=="start");
            const int root=rootOf(parent);
            return root>=0 && g[root].op==event && (event!="function" || g[root].value.contains('|'));
        };
        auto canMove=[&](int parent,int child) {
            if(!allows(parent,g[child].type))return false;
            if(g[child].type==Condition) {
                if(g[child].op=="always" && g[parent].type==Condition)return false;
                if(required[child]=="start" && (g[child].op!="always" || g[parent].type!=Trigger))return false;
            }
            return fits(parent,required[child]);
        };
        for(auto type:{Condition,Action,Else})if(allows(source,type)) {
            for(const auto &op:catalog.operations(type)) {
                if(type==Condition ? (s.type==Condition && op=="always") : !fits(source,requiredTrigger(op)))continue;
                addOperations[type]<<op;
            }
            if(!addOperations.value(type).isEmpty())add.insert(type);
        }
        for(auto type:{Trigger,Condition})if(accepts(type,s.type)) {
            auto ops=catalog.operations(type);
            const auto event=required[source];
            if(type==Trigger) {
                if(!event.isEmpty())ops=ops.contains(event)?QStringList{event}:QStringList{};
            } else {
                if(s.type==Else || s.op=="always")continue;
                const bool connected=s.input>=0 && s.input<g.size();
                if(connected && !allows(s.input,Condition))continue;
                if(s.type==Condition || (connected && g[s.input].type==Condition))ops.removeAll("always");
                if(s.type==Condition)ops.removeAll("once");
                if(!event.isEmpty() && (!connected || !fits(s.input,event)))continue;
                if(event=="start")ops=ops.contains("always")?QStringList{"always"}:QStringList{};
            }
            if(!ops.isEmpty())inputOperations.insert(type,ops);
        }
        QSet<int> ancestors,descendants;
        if(s.type==Condition) {
            for(int i=s.input;i>=0 && i<g.size() && !ancestors.contains(i);i=g[i].input)
                ancestors.insert(i);
            QList<int> todo{source};
            while(!todo.isEmpty()) {
                const int i=todo.takeLast();
                if(descendants.contains(i))continue;
                descendants.insert(i);
                todo+=children.values(i);
            }
        }
        const bool canShare=!s.value.isEmpty() && !valueType(s.op).isEmpty();
        for(int i=0;i<g.size();++i) {
            if(i==source)continue;
            const auto &n=g[i];
            if(!ancestors.contains(i) && (n.input==source || canMove(source,i)))outputs.insert(i);
            if(!descendants.contains(i) && (s.input==i || canMove(i,source)))inputs.insert(i);
            if(canShare && compatibleValue(s,n))values.insert(i);
        }
        if(!canShare)return;
        branch=s.type<Action?source:s.input;
        if(!allows(branch,Action) || alternatives.contains(branch))return;
        for(const auto &op:catalog.operations(Action))
            if(fits(branch,requiredTrigger(op)) && valueType(op)==valueType(s.op) && !(s.op=="signal" && op=="emit"))
                linkedActions<<op;
    }
};

// Add Step may create a timer or extract an outcome into a new function.
// Neither destination inherits the original trigger's special permissions.
inline QStringList stepActions(const Graph &graph,int source,int delay,const Catalog &catalog) {
    if(source<0 || source>=graph.size())return {};
    int parent=source;
    if(graph[source].type>=Action) {
        parent=graph[source].input;
        if(parent<0 || parent>=graph.size())return {};
        if(graph[parent].type==Condition && graph[parent].op!="always")
            return catalog.actionsFor("timer");
    }
    const WireOptions options(graph,parent,catalog);
    if(!options.add.contains(Action))return {};
    return delay?catalog.actionsFor("timer"):options.addOperations.value(Action);
}

inline QString branchStepValue(const Graph &graph,int source,const QString &op,QUuid id,const QString &value) {
    if(id.isNull() && value.isNull() && objectAction(op)) {
        const int root=subgraphs::root(graph,source);
        if(root>=0 && propReference(graph[root].op))id=QUuid(graph[root].value.section('|',0,0));
    }
    return stepValue(op,id,value);
}

inline QString addLinkedAction(Graph &graph,int source,const Catalog &catalog,const QString &op,int &added) {
    const WireOptions options(graph,source,catalog);
    if(!options.linkedActions.contains(op))return "Choose a compatible action on a connected branch.";
    auto issue=subgraphs::addStep(graph,options.branch,op,graph[source].value,0,added);
    if(!issue.isEmpty())return issue;
    return shareValue(graph,added,source);
}
}
