#pragma once
#include "node_graph.hpp"
#include <QSet>

namespace studio_nodes {

// Follow execution wires only. Shared values and subgraph calls aren't wires.
inline QSet<int> linkedNodes(const logic::Graph &graph,int start,bool downstream) {
    if(start<0 || start>=graph.size())return {};
    QVector<QList<int>> links(graph.size());
    for(int i=0;i<graph.size();++i) {
        const int parent=graph[i].input;
        if(parent<0 || parent>=graph.size())continue;
        if(downstream)links[parent].append(i);
        else links[i].append(parent);
    }
    QSet<int> found{start};
    QList<int> todo{start};
    while(!todo.isEmpty()) {
        const int i=todo.takeLast();
        for(int next:links.at(i))if(!found.contains(next)) {
            found.insert(next);
            todo.append(next);
        }
    }
    return found;
}

inline bool validGrid(int step) {return step>=4 && step<=128;}

inline QPointF gridPoint(QPointF p,int step) {
    if(!step)return p;
    return {std::round(p.x()/step)*step,std::round(p.y()/step)*step};
}

// MCP moves use the same anchor as a mouse drag. The remaining nodes translate
// together, even when their original positions are off the grid.
inline QString planMove(const QJsonObject &args,int anchor,const QVector<QPointF> &positions,
                        QMap<int,QPointF> &moves) {
    for(auto key:args.keys())if(!QStringList{"index","nodeId","revision","x","y","indices","grid","preview"}.contains(key))
        return "Move nodes separately from other edits.";
    const int step=args.value("grid").toInt(0);
    if(step && !validGrid(step))return "Choose grid 0 (free) or 4 to 128.";
    if(anchor<0 || anchor>=positions.size() || !args["x"].isDouble() || !args["y"].isDouble())
        return "Choose an anchor node and supply x and y.";
    const auto delta=gridPoint({args["x"].toDouble(),args["y"].toDouble()},step)-positions[anchor];
    auto indices=args["indices"].toArray();
    indices.append(anchor);
    for(auto value:indices) {
        const int i=value.toInt(-1);
        if(i<0 || i>=positions.size())return "Invalid node in the selection.";
        const auto p=positions[i]+delta;
        if(std::abs(p.x())>100000 || std::abs(p.y())>100000)return "Position outside the graph.";
        moves.insert(i,p);
    }
    return {};
}
}
