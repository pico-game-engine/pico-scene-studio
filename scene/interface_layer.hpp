#pragma once
#include "node_graph.hpp"

namespace logic {
inline QString appendLayer(Graph &draft,GameKind kind,const QString &trigger,const QString &op,const QString &value) {
    QJsonArray rows{QJsonValue(QJsonArray{trigger,"always","",op,value})};
    auto issue=validateRules(rows,kind);
    if(!issue.isEmpty()) return issue;
    QPointF origin;
    if(!draft.isEmpty()) {
        origin=draft.first().pos;
        for(const auto &n:std::as_const(draft)) {
            origin.setX(qMin(origin.x(),n.pos.x()));
            origin.setY(qMax(origin.y(),n.pos.y()));
        }
        origin.ry()+=140;
    }
    const int base=draft.size();
    for(auto node:fromRules(rows)) {
        if(node.input>=0) node.input+=base;
        node.pos+=origin;
        draft.append(node);
    }
    return {};
}
}
