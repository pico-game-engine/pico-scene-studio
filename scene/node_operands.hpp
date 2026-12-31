#pragma once
#include "node_graph.hpp"
#include "rule_callbacks.hpp"
#include <functional>

namespace logic::node_code {
QString operandIssue(const QString &,const QString &);
using OperandMap=std::function<QString(Type,const QString &,const QString &)>;
void mapCode(Node &node,const QString &body,GameKind kind,const OperandMap &fn);
}

namespace logic::subgraphs {
// Use the compiler for local and shared overrides, including private helper
// steps. Keep the original node identity and never rewrite free-form text.
inline void mapOperands(const Graph &graph,Node &n,GameKind kind,const node_code::OperandMap &fn) {
    const auto source=graph.source(n);
    if(source.isEmpty())n.value=fn(n.type,n.op,n.value);
    else node_code::mapCode(n,source,kind,fn);
}
inline QString triggerKey(const Graph &graph,Node n,GameKind kind) {
    QString key;
    mapOperands(graph,n,kind,[&](Type,const QString &op,const QString &value){
        key=listenerKey(op+":"+value);
        return value;
    });
    return key;
}
inline void collectOperandCallbacks(Type type,const QString &join,const QString &op,const QString &value,QSet<QString> &refs) {
    if(type>=Action || (op=="cooldown" && !join.endsWith("NOT")))
        collectRuleCallbacks(op,value,refs);
}
inline void nodeCallbacks(const Graph &graph,Node n,GameKind kind,QSet<QString> &refs) {
    mapOperands(graph,n,kind,[&](Type type,const QString &op,const QString &value){
        collectOperandCallbacks(type,n.join,op,value,refs);
        return value;
    });
}
}
