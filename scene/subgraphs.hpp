#pragma once
#include "node_graph.hpp"
#include <QRegularExpression>

// A subgraph is the set of rows for one function. Keep authoring operations
// on the original graph so indices, breakpoints and exported order agree.
namespace logic::subgraphs {
inline QString name(const Node &n) {
    if(n.op=="invoke")return n.value.section('|',1);
    if(n.op=="call" || n.op=="function")return n.value.section('|',0,0);
    return {};
}
inline int root(const Graph &g,int i) {
    for(int count=0;i>=0 && i<g.size() && count<g.size();++count) {
        if(g[i].type==Trigger)return i;
        i=g[i].input;
    }
    return -1;
}
inline QString owner(const Graph &g,int i) {
    const auto r=root(g,i);
    return r<0 ? QString() : name(g[r]);
}
inline int entry(const Graph &g,const QString &fn) {
    if(!fn.isEmpty())for(int i=0;i<g.size();++i)
        if(g[i].op=="function" && name(g[i])==fn)return i;
    return -1;
}
inline QSet<QString> references(const Node &node) {
    QSet<QString> result;
    if(node.op=="machine") {
        for(auto edge:node.value.split(';').mid(1)) {
            const auto fn=edge.section(',',3,3);
            if(!fn.isEmpty() && fn!="-")result.insert(fn);
        }
    } else if(!name(node).isEmpty()) result.insert(name(node));
    return result;
}
// All ancestors of the selected definition would create a synchronous loop.
inline QSet<QString> recursiveTargets(const Graph &g,int source) {
    auto fn=owner(g,source);
    if(fn.isEmpty())return {};
    QHash<QString,QSet<QString>> callers;
    for(int i=0;i<g.size();++i) {
        if(g[i].op!="call" && g[i].op!="invoke")continue;
        auto parent=owner(g,i);
        if(!parent.isEmpty())callers[name(g[i])].insert(parent);
    }
    QSet<QString> blocked{fn};
    QStringList pending{fn};
    while(!pending.isEmpty()) {
        const auto next=callers.value(pending.takeLast())-blocked;
        blocked.unite(next);
        pending.append(next.values());
    }
    return blocked;
}
inline QSet<QString> reserved(const Graph &g) {
    QSet<QString> names;
    for(const auto &n:g)names.unite(references(n));
    return names;
}
inline QString unique(QString base,const QSet<QString> &used) {
    if(!used.contains(base))return base;
    for(int i=2;;++i) {
        const auto suffix="_"+QString::number(i);
        const auto candidate=base.left(20-suffix.size())+suffix;
        if(!used.contains(candidate))return candidate;
    }
}
inline void relink(Node &node,const QString &oldName,const QString &replacement) {
    if(node.op=="machine") {
        auto parts=node.value.split(';');
        for(int i=1;i<parts.size();++i) {
            auto fields=parts[i].split(',');
            if(fields.size()==5 && fields[3]==oldName)fields[3]=replacement;
            parts[i]=fields.join(',');
        }
        node.value=parts.join(';');
    } else if(name(node)==oldName) {
        if(node.op=="invoke")node.value=node.value.section('|',0,0)+"|"+replacement;
        else node.value=replacement+node.value.mid(oldName.size());
    }
}
inline void rename(Graph &graph,const QString &oldName,const QString &replacement) {
    if(oldName.isEmpty() || oldName==replacement)return;
    for(auto &n:graph)relink(n,oldName,replacement);
}

// Only definitions brought by a preset get new names. A call to an existing
// definition without an embedded body is deliberately a link.
inline void isolate(Graph &part,const Graph &existing) {
    auto used=reserved(existing);
    auto taken=reserved(part)+used;
    QSet<QString> timers,definitions,gates;
    for(const auto &n:existing) {
        if(n.op=="once")gates.insert(n.value);
        if(n.op=="timer" || n.op=="after" || n.op=="every" || n.op=="cooldown" || n.op=="running" || n.op=="cancel")
            timers.insert(n.value.section('=',0,0));
    }
    for(auto &n:part) {
        if(n.op=="timer")definitions.insert(n.value);
        if(n.op!="function" || !used.contains(name(n)))continue;
        const auto fn=name(n),fresh=unique(fn,taken);
        taken.insert(fresh);
        rename(part,fn,fresh);
    }
    for(auto &n:part) {
        if(n.op!="once" || !n.value.startsWith("local.") || !gates.contains(n.value))continue;
        const auto key=n.value;
        const auto fresh=unique(key,gates);
        gates.insert(fresh);
        for(auto &other:part) {
            if(other.op=="once" && other.value==key)other.value=fresh;
            else if((other.op=="set" || other.op=="add" || other.op=="equals" ||
                     other.op=="atleast" || other.op=="below") && other.value.startsWith(key+"="))
                other.value=fresh+other.value.mid(key.size());
        }
    }
    for(auto key:definitions) {
        if(!timers.contains(key))continue;
        auto fresh=unique(key,timers+definitions);
        timers.insert(fresh);
        for(auto &n:part)
            if((n.op=="timer" || n.op=="running" || n.op=="after" || n.op=="every" || n.op=="cancel") &&
               n.value.section('=',0,0)==key)n.value=fresh+n.value.mid(key.size());
    }
}
inline QString extractionIssue(const Graph &g,const QSet<int> &selection) {
    if(selection.isEmpty())return "Select the actions to move into a subgraph.";
    int parent=-1;
    bool started=false,gap=false;
    for(int i=0;i<g.size();++i) {
        const auto &n=g[i];
        if(!selection.contains(i)) {
            if(started && n.type==Action)gap=true;
            continue;
        }
        if(n.type!=Action || root(g,i)<0 || gap || (started && parent!=n.input))
            return "Select consecutive actions connected to the same output.";
        if(QStringList{"return","remember","stream","budget","emit","allow"}.contains(n.op) ||
           n.value.contains("arg."))
            return "Keep returns, parameter references, signals, gates and startup settings in their original rule.";
        parent=n.input;
        started=true;
    }
    if(selection.size()>1 && g[parent].type!=Trigger && g[parent].op!="always")
        return "Extract one conditional action at a time to preserve repeated condition checks.";
    return {};
}
// Preconditions are checked by extractionIssue. A single call stays at the
// first selected action's exact position in the execution order.
inline Graph extract(const Graph &graph,const QSet<int> &selection,const QString &fn,int &call) {
    QList<int> keep;
    QJsonArray rows;
    call=-1;
    for(int i=0;i<graph.size();++i) {
        if(selection.contains(i)) {
            const auto &n=graph[i];
            rows.append(QJsonArray{"function:"+fn,"always","",n.op,n.value});
            if(call>=0)continue;
            call=keep.size();
        }
        keep<<i;
    }
    auto result=subset(graph,keep);
    result[call].op="call";
    result[call].value=fn;
    auto body=fromRules(rows);
    double top=0;
    for(const auto &n:result)top=std::max(top,n.pos.y()+172);
    const int base=result.size();
    for(auto n:body) {
        n.pos.ry()+=top;
        if(n.input>=0)n.input+=base;
        result<<n;
    }
    return result;
}
}
