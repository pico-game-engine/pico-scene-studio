#pragma once
#include "node_catalog.hpp"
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

// Commands edit a working graph. The caller owns validation and Undo.
inline void appendGroup(Graph &graph,Graph part,const QString &name={},std::optional<QPointF> drop={}) {
    if(part.isEmpty())return;
    isolateValues(part);
    if(!name.isEmpty())subgraphs::isolate(part,graph);
    const auto box=bounds(graph);
    const auto origin=graph.isEmpty()?QPointF():QPointF(box.left(),box.bottom()+74);
    const auto delta=drop ? *drop-bounds(part).center() : origin-bounds(part).topLeft();
    const int base=graph.size();
    for(auto &n:part) {
        n.pos+=delta;
        if(n.input>=0)n.input+=base;
        n.group=name.isEmpty()?0:base+1;
        n.name=name;
    }
    graph+=part;
}

inline void removeNodes(Graph &graph,const QSet<int> &selected,QSet<int> *visible=nullptr) {
    QList<int> keep;
    QSet<int> remaining;
    for(int i=0;i<graph.size();++i) if(!selected.contains(i)) {
        if(visible && visible->contains(i))remaining.insert(keep.size());
        keep<<i;
    }
    graph=subset(graph,keep);
    if(visible)*visible=remaining;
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
