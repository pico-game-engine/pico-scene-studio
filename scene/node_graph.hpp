#pragma once
#include "gameplay.hpp"
#include <QHash>
#include <QJsonObject>
#include <QPointF>
#include <QVector>
#include <cmath>

namespace logic {
enum Type { Trigger, Condition, Action, Else };

struct Node {
    Type type;
    QString op, value;
    QPointF pos;
    int input = -1;
    int group = 0;
    QString name;
    QString join="AND";
    bool takesValue() const {
        return namedTrigger(op) || op=="prompt" || (type!=Trigger && needsValue(op));
    }
};

// One incoming wire per node. A trigger or condition can feed several actions.
// Action order in this list, independent of geometry, is the runtime rule order.
using Graph = QVector<Node>;

inline bool accepts(Type from, Type to) {
    return (from == Trigger && (to == Condition || to == Action)) ||
           (from == Condition && (to == Condition || to == Action || to == Else));
}

inline QString caption(const QString &op) {
    static const QHash<QString,QString> labels{
        {"revisit","Room revisited"},{"remember","Remember room"},{"guard","Watch for player"},{"quest","Advance quest"},{"stage","Quest stage is"},
        {"timeline","Animate prop"},{"cameraPath","Camera timeline"},
        {"machine","State machine"},{"notify","Send state event"},{"invoke","Run prop function"},{"inState","Prop state is"},
        {"box","Collision box"},{"body","Player physics"},{"leap","Jump in 3D"},{"avatar","Player model"},
        {"rig","3D camera"},{"particles","Particles"},{"panel","Open panel"},{"profile","Performance profiler"},
        {"return","Return value"},{"function","Function entry"},{"call","Call function"},{"cooldown","Cooldown ready"},
        {"bind","Bind control"},{"pressed","Input pressed"},{"held","Input held"},{"released","Input released"},
        {"compare","Compare expressions"},{"calc","Calculate variable"},
        {"gravity","Set gravity"},{"jump","Jump"},{"velocity","Set velocity"},{"acceleration","Set acceleration"},{"friction","Set friction"},
        {"cameraFollow","Camera follow"},{"zoom","Camera zoom"},{"shake","Camera shake"},{"pan","Camera pan"},
        {"animation","Animation state"},{"pose","Play state"},{"navigate","Find path to player"},{"route","Waypoint patrol"},
        {"move","Move prop"},{"rotate","Rotate prop"},{"patrol","Patrol"},{"follow","Follow player"},
        {"wander","Wander"},{"chase","Chase player"},{"flee","Flee player"},{"idle","Idle"},
        {"spawn","Spawn prop"},{"duplicate","Duplicate prop"},{"destroy","Destroy prop"},
        {"contact","Player contact"},{"collision","Props collide"},{"stream","Stream scenery"},{"budget","Device budget"},
        {"health","Set max health"},{"hurtPlayer","Damage player"},{"recover","Heal player"},{"healthBelow","Health below"},
        {"death","Player dies"},{"hurt","Player hurt"},{"healed","Player healed"},
        {"hud","HUD element"},{"clearHud","Remove HUD element"},{"sound","Play sound"},{"music","Loop music"},{"stopMusic","Stop music"},
        {"success","Interaction succeeded"},{"denied","Interaction denied"},{"once","Do Once"},
        {"object","Object event"},{"enter","Enter zone"},{"leave","Leave zone"},
        {"show","Show prop"},{"hide","Hide prop"},{"toggleVisible","Toggle visibility"},
        {"solid","Collision on"},{"passable","Collision off"},{"toggleSolid","Toggle collision"},
        {"enable","Interaction on"},{"disable","Interaction off"},{"toggleEnabled","Toggle interaction"},
        {"allow","Allow event"},{"flag","Flag set"},{"setFlag","Set flag"},{"clearFlag","Clear flag"},
        {"signal","Signal received"},{"emit","Send signal"},{"count","Item count ≥"},{"grant","Give quantity"},
        {"consume","Use quantity"},{"trade","Trade items"},{"ask","Ask question"},{"choice","Answer chosen"},
        {"checkpoint","Set checkpoint"},{"respawn","Respawn"},{"save","Save game"},{"load","Load game"},
        {"seed","Random seed"},{"chance","Chance (%)"},{"loot","Random item"},
        {"timer","Timer expires"}, {"after","Start timer"}, {"every","Repeat timer"},
        {"cancel","Cancel timer"}, {"running","Timer running"},
        {"set","Set counter"}, {"add","Add to counter"}, {"equals","Counter equals"},
        {"atleast","Counter at least"}, {"below","Counter below"}, {"open","Open target"},
        {"go","Go to scene"}, {"empty","Add action"}, {"prompt","Interact"},
        {"start","Game starts"}, {"pickup","Item picked up"}, {"step","Player steps"},
        {"touch","Touch object"}, {"interact","Interact"}, {"hit","Hit rival"},
        {"out","Rival out"}, {"damage","Take damage"},
        {"always","Always"}, {"has","Has item"}, {"lacks","Missing item"},
        {"score","Score equals"}, {"shield","Shield equals"},
        {"message","Show message"}, {"give","Give item"}, {"take","Take item"},
        {"chime","Play chime"}, {"finish","End game"}, {"fail","Fail level"}, {"heal","Restore shield"}
    };
    return labels.value(op,op);
}

inline QString compile(const Graph &graph, GameKind kind, QJsonArray &rows, int *problemNode=nullptr) {
    rows = {};
    QSet<int> used;
    QHash<int,int> alternatives,actions;
    for (int i = 0; i < graph.size(); ++i) {
        if (problemNode) *problemNode=i;
        const auto &node = graph[i];
        if (node.type == Trigger) continue;
        if (node.input < 0 || node.input >= graph.size() || !accepts(graph[node.input].type, node.type))
            return QString("Connect the red input on %1.").arg(caption(node.op));
        used.insert(node.input);
        if (node.type==Condition) {
            int steps=0;
            for (int n=i;n>=0 && n<graph.size() && graph[n].type==Condition;n=graph[n].input)
                if (++steps>graph.size()) return "Disconnect the loop between conditions.";
        }
        if (node.type==Action) ++actions[node.input];
        if (node.type==Else) {
            if (alternatives.contains(node.input)) return "Connect only one Else per condition.";
            alternatives.insert(node.input,i);
        }
    }
    for (int i = 0; i < graph.size(); ++i) {
        if (problemNode) *problemNode=i;
        const auto &node = graph[i];
        if (node.type==Else) {
            if (actions.value(node.input)!=1) return "Else needs one Action on the same condition.";
            continue;
        }
        if (node.type != Action) {
            if (!used.contains(i)) return QString("Connect the red output on %1 or remove it.").arg(caption(node.op));
            continue;
        }
        int root=node.input;
        QJsonArray chain;
        while (graph[root].type==Condition) {
            const auto &test=graph[root];
            chain.prepend(QJsonArray{test.join,test.op,test.value});
            root=test.input;
        }
        const auto &trigger=graph[root];
        QString event=trigger.op;
        if (namedTrigger(event)) event+=":"+trigger.value;
        QJsonArray row{event,"always","",node.op,node.value};
        if (chain.size()==1 && graph[node.input].join=="AND") {
            row[1]=graph[node.input].op;
            row[2]=graph[node.input].value;
        } else if (!chain.isEmpty()) {
            row[1]="chain";
            row[2]=chain;
        }
        if (alternatives.contains(node.input)) {
            if (actions.value(node.input)!=1) return "Connect exactly one Action and one Else to this condition.";
            const auto &other=graph[alternatives.value(node.input)];
            row.append(other.op);
            row.append(other.value);
        }
        rows.append(row);
    }
    if (problemNode) *problemNode=-1;
    return validateRules(rows, kind);
}

inline Graph fromRules(const QJsonArray &rows) {
    Graph graph;
    int y = 0;
    for (const auto &row : rows) {
        const QJsonArray r = row.toArray();
        const int start = graph.size();
        const auto when=r[0].toString();
        graph << Node{Trigger, when.section(':',0,0), when.section(':',1), QPointF(0,y)};
        const auto chain=r[1]=="chain" ? r[2].toArray() : QJsonArray{QJsonArray{"AND",r[1],r[2]}};
        int parent=start, x=222;
        for (const auto &part:chain) {
            const auto test=part.toArray();
            graph << Node{Condition,test[1].toString(),test[2].toString(),QPointF(x,y),parent};
            graph.last().join=test[0].toString();
            ++parent;
            x+=222;
        }
        graph << Node{Action,r[3].toString(),r[4].toString(),QPointF(x,y),parent};
        if (r.size()==7) {
            graph << Node{Else,r[5].toString(),r[6].toString(),QPointF(x,y+110),parent};
            y+=110;
        }
        y += 132;
    }
    return graph;
}

inline QJsonArray encode(const Graph &graph) {
    QJsonArray nodes;
    for (const auto &n : graph) {
        QJsonArray row{int(n.type), n.op, n.value, n.pos.x(), n.pos.y(), n.input, n.group, n.name};
        if (n.type==Condition && n.join!="AND") row.append(n.join);
        nodes.append(row);
    }
    return nodes;
}

// Layouts and local presets can come from older editors. Never execute them
// directly or let a stale layout replace a scene's actual rules.
inline Graph decode(const QJsonArray &nodes, bool allowDisconnected=false) {
    Graph graph;
    for (const auto &value : nodes) {
        const auto r = value.toArray();
        int type = r[0].toInt(-1), input = r[5].toInt(-2), group = r[6].toInt(-1);
        if ((r.size()!=8 && r.size()!=9) || type<Trigger || type>Else || !r[1].isString() || !r[2].isString() ||
            !r[3].isDouble() || !r[4].isDouble() || std::abs(r[3].toDouble())>1e7 ||
            std::abs(r[4].toDouble())>1e7 || group<0 || group>nodes.size() || !r[7].isString() ||
            (type==Trigger ? input!=-1 : input<(allowDisconnected ? -1 : 0) || input>=nodes.size())) return {};
        graph << Node{Type(type), r[1].toString(), r[2].toString(),
                      {r[3].toDouble(),r[4].toDouble()}, input, group, r[7].toString()};
        if (r.size()==9) graph.last().join=r[8].toString();
    }
    return graph;
}

// Reindex links when removing, extracting or reordering nodes.
inline Graph subset(const Graph &graph, const QList<int> &order) {
    QHash<int,int> indices, groups;
    for (int i=0; i<order.size(); ++i) indices.insert(order[i],i);
    Graph result;
    for (int index : order) {
        auto n = graph[index];
        n.input = indices.value(n.input,-1);
        if (n.group) {
            if (!groups.contains(n.group)) groups.insert(n.group,groups.size()+1);
            n.group = groups.value(n.group);
        }
        result << n;
    }
    return result;
}

inline Graph selectedRules(const Graph &graph, const QSet<int> &selected) {
    QSet<int> keep;
    for (int i=0; i<graph.size(); ++i) {
        if (graph[i].type != Action) continue;
        QSet<int> path;
        for (int n=i; n>=0 && !path.contains(n); n=graph[n].input) path.insert(n);
        for (int j=0;j<graph.size();++j)
            if (graph[j].type==Else && graph[j].input==graph[i].input) path.insert(j);
        if (selected.isEmpty() || path.intersects(selected)) keep.unite(path);
    }
    QList<int> order;
    for (int i=0; i<graph.size(); ++i) if (keep.contains(i)) order << i;
    return subset(graph,order);
}
}
