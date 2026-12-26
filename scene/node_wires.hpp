#pragma once
#include "node_commands.hpp"

namespace studio_nodes {
// Indices refer to the full graph, including nodes outside the current canvas filter.
// Compute once on press, so repainting a drag never walks a chain per socket.
struct WireOptions {
    QSet<int> inputs,outputs,values;
    QSet<Type> add;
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
        auto allows=[&](int parent,Type child){
            if(parent<0 || parent>=g.size() || !accepts(g[parent].type,child))return false;
            if(child==Else)return !alternatives.contains(parent) && actions.value(parent)==1;
            return child!=Action || !alternatives.contains(parent) || !actions.value(parent);
        };
        for(auto type:{Condition,Action,Else})if(allows(source,type))add.insert(type);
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
            if(!ancestors.contains(i) && (n.input==source || add.contains(n.type)))outputs.insert(i);
            if(!descendants.contains(i) && (s.input==i || allows(i,s.type)))inputs.insert(i);
            if(canShare && compatibleValue(s,n))values.insert(i);
        }
        if(!canShare)return;
        branch=s.type<Action?source:s.input;
        if(!allows(branch,Action) || alternatives.contains(branch))return;
        for(const auto &op:catalog.operations(Action))
            if(valueType(op)==valueType(s.op) && !(s.op=="signal" && op=="emit"))
                linkedActions<<op;
    }
};

inline QString addLinkedAction(Graph &graph,int source,const Catalog &catalog,const QString &op,int &added) {
    const WireOptions options(graph,source,catalog);
    if(!options.linkedActions.contains(op))return "Choose a compatible action on a connected branch.";
    auto issue=subgraphs::addStep(graph,options.branch,op,graph[source].value,0,added);
    if(!issue.isEmpty())return issue;
    return shareValue(graph,added,source);
}
}
