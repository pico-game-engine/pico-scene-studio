#pragma once
#include "node_catalog.hpp"
#include "prop_references.hpp"
#include "subgraphs.hpp"
#include <QRectF>
#include <optional>
#include <algorithm>

namespace studio_nodes {
inline constexpr int widthNode = 166, heightNode = 90;
inline QRectF bounds(const Graph &graph) {
    QRectF box;
    for (const auto &n : graph) box |= QRectF(n.pos,QSizeF(widthNode,heightNode));
    return box;
}

// A step can act on a different prop than the one that fired its branch.
inline QList<QUuid> inspectTargets(const Graph &graph,int i) {
    if(i<0 || i>=graph.size())return {};
    auto ids=prop_refs::targets(graph[i].op,graph[i].value);
    const int root=subgraphs::root(graph,i);
    if(root>=0 && root!=i)
        for(const auto &id:prop_refs::targets(graph[root].op,graph[root].value))
            if(!ids.contains(id))ids.append(id);
    return ids;
}

// Commands edit a working graph. The caller owns validation and Undo.
inline void appendGroup(Graph &graph,Graph part,const QString &name={},std::optional<QPointF> drop={},GameKind kind=GameKind::Room) {
    if(part.isEmpty())return;
    isolateValues(part);
    if(!name.isEmpty())subgraphs::isolate(part,graph,kind);
    const auto box=bounds(graph);
    const auto origin=graph.isEmpty()?QPointF():QPointF(box.left(),box.bottom()+74);
    const auto delta=drop ? *drop-bounds(part).center() : origin-bounds(part).topLeft();
    const int base=graph.size();
    for(auto &n:part) {
        // Import a preset's definition as a local override, without changing unrelated instances.
        if(n.code.isEmpty() && part.definitions.value(n.definitionKey())!=graph.definitions.value(n.definitionKey()))
            n.code=part.definitions.value(n.definitionKey());
        n.pos+=delta;
        if(n.input>=0)n.input+=base;
        n.group=name.isEmpty()?0:base+1;
        n.name=name;
    }
    graph+=part;
}

// Only a single condition without an alternative can be bypassed.
// Never attach more actions to an existing Action/Else pair.
inline bool bypassCondition(const Graph &graph,int i) {
    if(i<0 || i>=graph.size() || graph[i].type!=Condition)return false;
    const int parent=graph[i].input;
    if(parent<0 || parent>=graph.size() || parent==i)return false;
    bool downstream=false;
    for(const auto &n:graph) {
        if(n.type==Else && (n.input==i || n.input==parent))return false;
        if(n.input==i) {
            if(!accepts(graph[parent].type,n.type))return false;
            downstream=true;
        }
    }
    return downstream;
}

inline void removeNodes(Graph &graph,const QSet<int> &selected,QSet<int> *visible=nullptr) {
    if(selected.size()==1 && bypassCondition(graph,*selected.begin())) {
        const int i=*selected.begin(),parent=graph[i].input;
        for(auto &node:graph)if(node.input==i) {
            node.input=parent;
            if(node.type==Condition && graph[parent].type==Trigger)
                node.join=node.join.endsWith("NOT")?"AND NOT":"AND";
        }
    }
    QList<int> keep;
    QSet<int> remaining;
    for(int i=0;i<graph.size();++i) if(!selected.contains(i)) {
        if(visible && visible->contains(i))remaining.insert(keep.size());
        keep<<i;
    }
    graph=subset(graph,keep);
    if(visible)*visible=remaining;
}

// Build the complete removal set before editing. Only walk up through
// parents that just lost their last consumer, never unrelated loose work.
inline QString removalPlan(const Graph &graph,QSet<int> &drop,const QString &scope="node") {
    if(drop.isEmpty())return "Select a node first.";
    if(scope!="node" && scope!="rule" && scope!="subgraph")return "Choose node, rule or subgraph.";
    if(scope=="node" && drop.size()==1 && bypassCondition(graph,*drop.begin()))return {};
    const auto requested=drop;
    for(int i:requested) {
        if(i<0 || i>=graph.size())return "Select an existing node.";
        if(scope=="subgraph") {
            if(graph[i].op!="function" || subgraphs::name(graph[i]).isEmpty())return "Choose a Function entry.";
            const auto fn=graph[i].value.section('|',0,0);
            for(int j=0;j<graph.size();++j)
                if(subgraphs::owner(graph,j)==fn)drop.insert(j);
        }
        if(scope=="rule" && graph[i].type==Action)
            for(int j=0;j<graph.size();++j)
                if(graph[j].type==Else && graph[j].input>=0 && graph[j].input==graph[i].input)drop.insert(j);
    }
    QVector<QList<int>> children(graph.size());
    for(int i=0;i<graph.size();++i) {
        const int parent=graph[i].input;
        if(parent>=0 && parent<graph.size())children[parent]<<i;
    }
    auto queue=drop.values();
    if(scope=="rule") {
        while(!queue.isEmpty()) {
            const int i=queue.takeLast();
            for(int child:children[i])if(!drop.contains(child)) {
                drop.insert(child);queue<<child;
            }
        }
        queue=drop.values();
    }
    while(!queue.isEmpty()) {
        const int parent=graph[queue.takeLast()].input;
        if(parent<0 || parent>=graph.size() || drop.contains(parent))continue;
        bool used=false;
        for(int child:children[parent])if(!drop.contains(child))used=true;
        if(!used){drop.insert(parent);queue<<parent;}
    }
    for(int i=0;i<graph.size();++i)if(!drop.contains(i)) {
        const int parent=graph[i].input;
        if(drop.contains(parent))return "This node has connected steps. Use Remove Rule to remove the branch.";
        if(graph[i].type==Else && parent>=0 && parent<graph.size())
            for(int j:children[parent])if(graph[j].type==Action && drop.contains(j))
                return "This action has an Else. Use Remove Rule to remove both outcomes.";
    }
    for(int i:drop)if(graph[i].op=="function") {
        const auto fn=graph[i].value.section('|',0,0);
        bool remains=false;
        for(int j=0;j<graph.size();++j)if(!drop.contains(j) && graph[j].op=="function" &&
            graph[j].value.section('|',0,0)==fn)remains=true;
        if(!remains)for(int j=0;j<graph.size();++j)if(!drop.contains(j) && subgraphs::references(graph[j]).contains(fn))
            return QString("Subgraph %1 is still used by %2 (#%3). Use Find callers first.").arg(fn,caption(graph[j].op)).arg(j+1);
    }
    return {};
}

inline QSet<int> duplicateNodes(Graph &graph,QSet<int> selected) {
    // Keep execution inputs outside the selection. Copies get independent values.
    auto order=selected.values();
    std::sort(order.begin(),order.end());
    QHash<int,int> copies;
    const double top=bounds(graph).bottom()+74;
    double first=top;
    for (int i:order) {
        copies.insert(i,graph.size()+copies.size());
        first=std::min(first,graph[i].pos.y());
    }
    selected.clear();
    for (int i:order) {
        auto n=graph[i];
        n.id=QUuid::createUuid();
        n.pos.ry()+=top-first;
        n.input=copies.value(n.input,n.input);
        n.group=0;
        n.sharedValue={};
        n.name.clear();
        selected.insert(graph.size());
        graph.append(n);
    }
    return selected;
}
}
