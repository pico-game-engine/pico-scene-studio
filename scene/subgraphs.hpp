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

inline QString setSignature(Graph &graph,int index,const QString &value) {
    if(index<0 || index>=graph.size() || graph[index].op!="function") return "Select a Function entry.";
    const auto old=name(graph[index]),next=value.section('|',0,0);
    if(next!=old && entry(graph,next)>=0) return "This subgraph name is already in use.";
    if(old.isEmpty()) graph[index].value=value;
    else {
        rename(graph,old,next);
        for(auto &n:graph) if(n.op=="function" && name(n)==next) n.value=value;
    }
    return {};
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
// Promote both sides of one existing test to ordinary functions. The
// condition remains a single rule, even when either body grows to many steps.
inline QString splitBranches(Graph &g,int condition,QString &yes,QString &no) {
    if(condition<0 || condition>=g.size() || g.at(condition).type!=Condition)
        return "Select the condition with an Action and an Else.";
    int a=-1,b=-1;
    double y=0;
    for(int i=0;i<g.size();++i) {
        const auto &n=g.at(i);
        y=std::max(y,n.pos.y()+132);
        if(n.input!=condition || n.type< Action) continue;
        int &index=n.type==Else?b:a;
        if(index!=-1) return "Choose a single pair of branches.";
        if(QStringList{"allow","return","emit","budget","stream","remember"}.contains(n.op) || n.value.contains("arg."))
            return "Keep gates, return values, signal sends, startup settings and parameters in the original rule.";
        index=i;
    }
    if(a<0 || b<0) return "Connect one Action and one Else first.";
    const auto names=reserved(g);
    yes=unique("onTrue",names);
    no=unique("onFalse",names);
    for(int i:{a,b}) {
        const auto fn=i==a?yes:no;
        Node body=g[i];
        g[i].id=QUuid::createUuid();
        g[i].op="call";g[i].value=fn;g[i].sharedValue={};g[i].note.clear();
        body.type=Action;body.input=g.size();body.pos=QPointF(222,y);
        body.group=0;body.name.clear();
        g.append(Node{Trigger,"function",fn,QPointF(0,y)});
        g.append(body);
        y+=132;
    }
    return {};
}

// Build sequences from ordinary rules. A branch with Else must evaluate its
// condition only once, even if it tests chance, Do Once or a cooldown.
inline QString addStep(Graph &g,int source,QString op,QString value,int delay,int &index,
                       QUuid prop={},QString outcome={}) {
    if(delay<0 || delay>3600000)return "Choose a delay between 0 and 3600000 ms.";
    double bottom=0;
    for(const auto &n:g)bottom=qMax(bottom,n.pos.y()+144);
    if(!prop.isNull()) {
        if(source!=-1 || (!interactionTrigger(outcome) && outcome!="contact"))return "Choose one prop outcome.";
        if(!allowedOnOutcome(op,outcome))return "Choose an action available for this outcome.";
        for(int i=0;i<g.size();++i)
            if(g[i].type==Trigger && g[i].op==outcome && QUuid(g[i].value)==prop) {source=i;break;}
        if(source<0) {
            source=g.size();
            g.append(Node{Trigger,outcome,prop.toString(QUuid::WithoutBraces),{0,bottom}});
            bottom+=144;
        }
    }
    if(source<0 || source>=g.size())return "Choose a node or prop outcome.";
    if(g[source].type>=Action) {
        const int parent=g[source].input;
        if(parent<0)return "Connect the action first.";
        const bool paired=std::any_of(g.cbegin(),g.cend(),[parent](const Node &n){return n.type==Else && n.input==parent;});
        if(paired) {
            const bool negative=g[source].type==Else;
            QString yes,no;
            auto issue=splitBranches(g,parent,yes,no);
            if(!issue.isEmpty())return issue;
            source=entry(g,negative?no:yes);
            bottom=g.last().pos.y()+144;
        } else if(g[parent].type==Condition && (g[parent].op!="always" || g[parent].join.endsWith("NOT"))) {
            auto issue=extractionIssue(g,{source});
            if(!issue.isEmpty())return issue;
            const auto fn=unique("sequence",reserved(g));
            auto body=g[source];
            g[source].op="call";g[source].value=fn;
            g[source].id=QUuid::createUuid();g[source].sharedValue={};g[source].note.clear();
            source=g.size();
            body.input=source;body.pos={222,bottom};body.group=0;body.name.clear();
            g.append(Node{Trigger,"function",fn,{0,bottom}});
            g.append(body);
            bottom+=144;
        } else source=parent;
    }
    if(source<0 || source>=g.size() || g[source].type>=Action)return "Choose a connected branch.";
    if(std::any_of(g.cbegin(),g.cend(),[source](const Node &n){return n.input==source && n.type==Else;}))
        return "Select the Action or Else to extend that outcome.";
    auto pos=g[source].pos+QPointF(222,0);
    for(const auto &n:g)if(n.input==source)pos.setY(qMax(pos.y(),n.pos.y()+132));
    while(std::any_of(g.cbegin(),g.cend(),[&](const Node &n){
        return qAbs(pos.y()-n.pos.y())<116 && qAbs(pos.x()-n.pos.x())<182;
    }))pos.ry()+=132;
    if(delay) {
        QSet<QString> timers;
        for(const auto &n:g)timers.insert(n.value.section('=',0,0));
        auto timer=unique("step",timers);
        g.append(Node{Action,"after",timer+"="+QString::number(delay),pos,source});
        source=g.size();
        bottom=qMax(bottom,pos.y()+144);
        g.append(Node{Trigger,"timer",timer,{0,bottom}});
        pos={222,bottom};
    }
    index=g.size();
    g.append(Node{Action,op,value,pos,source});
    return {};
}

// Keep the call and its result test together behind a wrapper. That way an
// Else, Once or chance input fires just once and other callers stay independent.
inline QString routeResult(Graph &graph,int index,GameKind kind,QString &wrapper,QString &success,QString &denied) {
    if(index<0 || index>=graph.size() || graph.at(index).op!="call" || graph.at(index).value.count('|')!=2)
        return "Choose a typed Call function with a result counter.";
    const auto original=graph.at(index);
    if(original.value.contains("arg.")) return "Keep calls that use the enclosing function’s parameters in that function.";
    auto used=reserved(graph);
    static const QRegularExpression valid(R"(\A[A-Za-z_][A-Za-z0-9_]{0,19}\z)");
    auto choose=[&](QString &label,const QString &fallback) {
        if(label.isEmpty()) label=unique(fallback,used);
        if(used.contains(label) || !valid.match(label).hasMatch()) return false;
        used.insert(label);
        return true;
    };
    if(!choose(success,"onSuccess") || !choose(denied,"onDenied") || !choose(wrapper,"routeResult"))
        return "Use distinct unused function names of up to 20 letters, digits or underscores.";
    const auto counter=original.value.section('|',2);
    auto nodes=fromRules({
        QJsonArray{"function:"+wrapper,"always","","call",original.value},
        QJsonArray{"function:"+wrapper,"compare",counter+" != 0","call",success,"call",denied},
        QJsonArray{"function:"+success,"always","","message","Success"},
        QJsonArray{"function:"+denied,"always","","message","Denied"}});
    if(graph.size()+nodes.size()>4096) return "Too many nodes.";
    Graph next=graph;
    next[index].value=wrapper;
    next[index].id=QUuid::createUuid();
    nodes[2].id=original.id;
    double y=0;
    for(const auto &node:graph) y=qMax(y,node.pos.y()+140);
    for(auto node:nodes) {
        if(node.input>=0) node.input+=graph.size();
        node.pos.ry()+=y;
        next.append(node);
    }
    QJsonArray rows;
    auto issue=compile(next,kind,rows);
    if(issue.isEmpty()) graph=std::move(next);
    return issue;
}

// Preconditions are checked by extractionIssue. A single call stays at the
// first selected action's exact position in the execution order.
inline Graph extract(const Graph &graph,const QSet<int> &selection,const QString &fn,int &call) {
    QList<int> keep;
    QJsonArray rows;
    QList<QUuid> shared,ids;
    call=-1;
    for(int i=0;i<graph.size();++i) {
        if(selection.contains(i)) {
            const auto &n=graph[i];
            shared.append(n.sharedValue);
            ids.append(n.id);
            rows.append(QJsonArray{"function:"+fn,"always","",n.op,n.value});
            if(call>=0)continue;
            call=keep.size();
        }
        keep<<i;
    }
    auto result=subset(graph,keep);
    result[call].id=QUuid::createUuid();
    result[call].op="call";
    result[call].sharedValue={};
    result[call].value=fn;
    auto body=fromRules(rows);
    double top=0;
    for(const auto &n:result)top=std::max(top,n.pos.y()+172);
    const int base=result.size();
    for(auto n:body) {
        if(n.type==Action) {n.sharedValue=shared.takeFirst();n.id=ids.takeFirst();}
        n.pos.ry()+=top;
        if(n.input>=0)n.input+=base;
        result<<n;
    }
    return result;
}
}
