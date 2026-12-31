#pragma once
#include "node_graph.hpp"
#include "rule_callbacks.hpp"
#include "node_operands.hpp"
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
inline QString callExample(const QString &signature) {
    if(!signature.contains('|'))return signature;
    QStringList defaults;
    for(const auto &param:signature.section('|',1,1).split(','))
        defaults << (param.endsWith(":item") ? "item@Coin" : param.endsWith(":music") ? "music@Loop@125@262.330.392"
                     : param.endsWith(":fx") ? "fx@Coin@80@784.1047" : "0");
    return signature.section('|',0,0)+"|"+defaults.join(',')+"|local.result";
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
// Follow complete handlers, including callbacks reached by Else branches.
// Keep trigger namespaces distinct and preserve the original execution order.
inline Graph groupRules(const Graph &graph,const QSet<int> &selection,GameKind kind=GameKind::Room) {
    const auto selected=selectedRules(graph,selection);
    if(selection.isEmpty() || selected.isEmpty())return selected;
    auto key=[&](const Node &n){return triggerKey(graph,n,kind);};
    QHash<QString,QList<int>> bodies;
    QHash<int,QString> triggers;
    for(int i=0;i<graph.size();++i) {
        const auto trigger=root(graph,i);
        if(trigger<0)continue;
        if(!triggers.contains(trigger))triggers.insert(trigger,key(graph[trigger]));
        bodies[triggers.value(trigger)]<<i;
    }
    QSet<QUuid> keep;
    QSet<QString> needed;
    auto include=[&](const Node &n) {
        keep.insert(n.id);
        if(n.type==Trigger) {
            const auto event=key(n);
            if(event.startsWith("function:"))needed.insert(event);
        } else nodeCallbacks(graph,n,kind,needed);
    };
    for(const auto &n:selected)include(n);
    QSet<QString> seen;
    while(!needed.isEmpty()) {
        const auto next=*needed.begin();
        needed.remove(next);
        if(seen.contains(next))continue;
        seen.insert(next);
        for(int i:bodies.value(next))include(graph[i]);
    }
    QList<int> order;
    for(int i=0;i<graph.size();++i)if(keep.contains(graph[i].id))order<<i;
    return subset(graph,order);
}
inline QString unique(QString base,const QSet<QString> &used) {
    if(!used.contains(base))return base;
    for(int i=2;;++i) {
        const auto suffix="_"+QString::number(i);
        const auto candidate=base.left(20-suffix.size())+suffix;
        if(!used.contains(candidate))return candidate;
    }
}
// A sequence emits <name>Done implicitly. Keep the suffix and the
// 13-character sequence name limit when isolating a bundled handler.
inline QString uniqueCallback(const QString &key,const QSet<QString> &used) {
    if(!key.endsWith("Done") || key.size()>17 || !used.contains(key))return unique(key,used);
    for(int i=2;;++i) {
        const auto suffix="_"+QString::number(i);
        const auto candidate=key.chopped(4).left(13-suffix.size())+suffix+"Done";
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

// Renaming a sequence also changes the player-owned <name>Skipped counter.
// Limit replacements to counter operands, never dialogue or item names.
inline void relinkSkipped(const Graph &before,Graph &after) {
    QHash<QString,QString> renamed;
    for(int i=0;i<before.size();++i)if(before[i].op=="cutscene" && before[i].value!=after[i].value) {
        const auto old=cutscene::read(before[i].value)["name"].toString();
        const auto name=cutscene::read(after[i].value)["name"].toString();
        if(name!=old)renamed.insert(old+"Skipped",name+"Skipped");
    }
    if(renamed.isEmpty())return;
    static const QRegularExpression token(R"((?<![A-Za-z0-9_.])[A-Za-z_][A-Za-z_0-9]*Skipped\b)");
    auto rewrite=[&](QString text) {
        auto matches=token.globalMatch(text);
        int delta=0;
        while(matches.hasNext()) {
            const auto m=matches.next();
            if(!renamed.contains(m.captured()))continue;
            const auto value=renamed.value(m.captured());
            text.replace(m.capturedStart()+delta,m.capturedLength(),value);
            delta+=value.size()-m.capturedLength();
        }
        return text;
    };
    for(auto &n:after) {
        if(!n.value.contains("Skipped"))continue;
        if(n.op=="equals" || n.op=="atleast" || n.op=="below" || n.op=="once" ||
           n.op=="set" || n.op=="add" || n.op=="calc" || n.op=="compare" || n.op=="return")
            n.value=rewrite(n.value);
        if(n.op=="call" && n.value.contains('|')) {
            auto parts=n.value.split('|');
            auto args=parts[1].split(',');
            for(auto &a:args)if(!a.contains('@'))a=rewrite(a);
            parts[1]=args.join(',');
            parts[2]=rewrite(parts[2]);
            n.value=parts.join('|');
        }
        if(n.op=="hud" && n.value.section('|',1,1)=="counter") {
            auto parts=n.value.split('|');
            parts[2]=rewrite(parts[2]);
            n.value=parts.join('|');
        }
    }
}

// Rename bundled senders and receivers together. A listener without a
// sender (for example Signal or timeout) still listens to the room.
inline void isolateCallbacks(Graph &part,const Graph &existing,GameKind kind) {
    QSet<QString> sent,received,used,taken;
    auto keys=[&](const Graph &nodes,QSet<QString> &senders,QSet<QString> &listeners,QSet<QString> &references) {
        for(auto node:nodes)mapOperands(nodes,node,kind,[&](Type type,const QString &op,const QString &value){
            if(type==Trigger) {
                const auto key=listenerKey(op+":"+value);
                listeners.insert(key);
                // An explicit timer or function definition is private to the group.
                if(op=="timer" || op=="function")senders.insert(key);
            } else collectOperandCallbacks(type,node.join,op,value,senders);
            if(timerOperand(op))references.insert("timer:"+value.section('=',0,0));
            return value;
        });
    };
    keys(existing,used,used,used);
    keys(part,sent,received,taken);
    taken.unite(used).unite(sent).unite(received);
    auto local=(sent & received & used).values();
    local.sort();
    CallbackAliases aliases;
    for(const auto &key:local) {
        const auto prefix=key.section(':',0,0)+":";
        QSet<QString> names;
        for(const auto &other:taken)if(other.startsWith(prefix))names.insert(other.mid(prefix.size()));
        const auto fresh=prefix=="signal:"?uniqueCallback(key.mid(prefix.size()),names):unique(key.mid(prefix.size()),names);
        aliases.insert(key,fresh);
        taken.insert(prefix+fresh);
    }
    if(aliases.isEmpty())return;
    const auto before=part;
    for(auto &n:part)mapOperands(part,n,kind,[&](Type,const QString &op,const QString &value){
        return remapCallback(op,value,aliases);
    });
    relinkSkipped(before,part);
}
// Only definitions brought by a preset get new names. A call to an existing
// definition without an embedded body is deliberately a link.
inline void isolate(Graph &part,const Graph &existing,GameKind kind=GameKind::Room) {
    isolateCallbacks(part,existing,kind);
    QSet<QString> gates;
    for(const auto &n:existing) {
        if(n.op=="once")gates.insert(n.value);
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
        g[i].op="call";g[i].value=fn;g[i].sharedValue={};g[i].note.clear();g[i].code.clear();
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
            g[source].id=QUuid::createUuid();g[source].sharedValue={};g[source].note.clear();g[source].code.clear();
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

// The caller keeps its place and condition. The original call moves into the
// wrapper, including its identity, arguments and breakpoint metadata.
struct ResultRoute {
    QString wrapper,success,denied,fallback;
    QJsonArray cases;
};
inline bool integerCall(const Graph &g,int index) {
    if(index<0 || index>=g.size() || g[index].op!="call" || g[index].value.count('|')!=2) return false;
    const int definition=entry(g,name(g[index]));
    return definition>=0 && g[definition].value.endsWith("|int");
}
inline QString routeResult(Graph &graph,int index,GameKind kind,ResultRoute &route) {
    if(index<0 || index>=graph.size() || graph.at(index).op!="call" || graph.at(index).value.count('|')!=2)
        return "Choose a typed Call function with a result counter.";
    const auto original=graph.at(index);
    const int source=root(graph,index);
    if(source<0 || entry(graph,name(original))<0) return "Connect the call and its function definition first.";
    if(recursiveTargets(graph,index).contains(name(original))) return "Resolve the immediate call cycle before routing.";
    const bool multiple=!route.cases.isEmpty();
    if(multiple && !integerCall(graph,index)) return "Choose a function that returns int.";
    if(route.cases.size()>8) return "Use up to eight integer exits.";
    auto used=reserved(graph);
    static const QRegularExpression valid(R"(\A[A-Za-z_][A-Za-z0-9_]{0,19}\z)");
    auto choose=[&](QString &label,const QString &fallback) {
        if(label.isEmpty()) label=unique(fallback,used);
        if(used.contains(label) || !valid.match(label).hasMatch()) return false;
        used.insert(label);
        return true;
    };
    const QString invalid="Use distinct unused function names of up to 20 letters, digits or underscores.";
    if(!choose(route.wrapper,"routeResult")) return invalid;
    if(multiple) {
        QSet<int> seen;
        for(auto item:route.cases) {
            const auto c=item.toObject();
            const int key=c["value"].toInt(1000000);
            if(c.size()!=2 || !c["name"].isString() || key < -999999 || key > 999999 || seen.contains(key))
                return "Give each exit a distinct integer from -999999 to 999999 and a name.";
            auto label=c["name"].toString();
            if(label.isEmpty() || !choose(label,{})) return invalid;
            seen.insert(key);
        }
        if(!choose(route.fallback,"otherwise")) return invalid;
    } else if(!choose(route.success,"onSuccess") || !choose(route.denied,"onDenied")) return invalid;

    const auto counter=original.value.section('|',2);
    QString wrapperCall=route.wrapper,signature="function:"+route.wrapper;
    // Forward only referenced inputs, in declaration order. Keep expressions
    // intact so each one is evaluated exactly once by the original call.
    QStringList params,refs;
    if(graph[source].op=="function") {
        const auto args=original.value.section('|',1,1);
        for(const auto &spec:graph[source].value.section('|',1,1).split(',',Qt::SkipEmptyParts)) {
            const QString ref="arg."+spec.section(':',0,0);
            if(!args.contains(QRegularExpression("\\b"+QRegularExpression::escape(ref)+"\\b"))) continue;
            params<<spec;
            refs<<ref;
        }
    }
    if(!params.isEmpty()) {
        signature+="|"+params.join(',')+"|int";
        wrapperCall+="|"+refs.join(',')+"|"+counter;
    }
    QJsonArray rules;
    rules.append(QJsonArray{signature,"always","","call",original.value});
    auto exit=[&](QString fn,QString message) {
        rules.append(QJsonArray{"function:"+fn,"always","","message",message});
    };
    if(!multiple) {
        rules.append(QJsonArray{signature,"compare",counter+" != 0","call",route.success,"call",route.denied});
        exit(route.success,"Success");
        exit(route.denied,"Denied");
    } else {
        // Follow Else only on a miss. Independent comparisons could fire
        // twice if a selected branch writes the result counter itself.
        auto test=signature;
        for(int i=0;i<route.cases.size();++i) {
            const auto c=route.cases.at(i).toObject();
            const auto miss=i+1==route.cases.size()?route.fallback:unique("nextResult",used);
            used.insert(miss);
            rules.append(QJsonArray{test,"compare",counter+" == "+QString::number(c["value"].toInt()),
                                    "call",c["name"],"call",miss});
            test="function:"+miss;
        }
        for(auto c:route.cases) {
            const auto fn=c.toObject()["name"].toString();
            exit(fn,fn);
        }
        exit(route.fallback,route.fallback);
    }
    if(!params.isEmpty()) rules.append(QJsonArray{signature,"always","","return",counter});
    auto nodes=fromRules(rules);
    if(graph.size()+nodes.size()>4096) return "Too many nodes.";
    Graph next=graph;
    next[index].value=wrapperCall;
    next[index].id=QUuid::createUuid();
    next[index].note.clear();
    next[index].sharedValue={};
    nodes[2].id=original.id;
    nodes[2].note=original.note;
    nodes[2].sharedValue=original.sharedValue;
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
