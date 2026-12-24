#pragma once
#include "document.hpp"
#include "node_graph.hpp"
#include <QVector3D>

namespace properties {
inline QString key(const Object &o) { return o.id.toString(QUuid::WithoutBraces); }
inline const QStringList motions{"patrol","follow","chase","wander","flee","navigate","route","guard","idle"};
// Only a single, unconditional binding can safely be represented by one field.
// Leave conditional actions, multiple writers and custom triggers to the graph.
struct Binding {
    int index=-1;
    QString op,value;
    bool ambiguous=false;
};
inline Binding binding(const QJsonArray &rows,const QString &id,const QStringList &ops,
                       const QString &when="start") {
    Binding b;
    for(int i=0;i<rows.size();++i) {
        const auto row=rows[i].toArray();
        if(row[0]!=when) continue;
        for(int j=3;j+1<row.size();j+=2) {
            const auto arg=row[j+1].toString();
            if(!ops.contains(row[j].toString()) || (when=="start" && arg.section('|',0,0)!=id)) continue;
            if(b.index>=0 || row[1]!="always" || row.size()!=5) b.ambiguous=true;
            b.index=i;
            b.op=row[j].toString();
            b.value=when=="start" ? arg.section('|',1) : arg;
        }
    }
    return b;
}
inline QString patch(const Scene &scene,const Binding &old,const QJsonArray &replacement,
                     QJsonArray &rows,QJsonArray &layout) {
    if(old.ambiguous) return "Several or conditional actions control this property. Edit them in Scene rules.";
    using namespace logic;
    Graph graph=sceneGraph(scene.nodeLayout,scene.rules,GameKind::Room);
    rows=scene.rules;
    if(old.index>=0) {
        int row=-1,action=-1;
        for(int i=0;i<graph.size();++i)
            if(graph[i].type==Action && ++row==old.index) {action=i;break;}
        if(action<0) return "Open Scene rules to review this binding.";
        if(replacement.isEmpty()) {
            rows.removeAt(old.index);
            QSet<int> drop{action};
            for(int parent=graph[action].input;parent>=0;parent=graph[parent].input) {
                bool shared=false;
                for(int i=0;i<graph.size();++i)
                    if(!drop.contains(i) && graph[i].input==parent) shared=true;
                if(shared) break;
                drop.insert(parent);
            }
            QList<int> keep;
            for(int i=0;i<graph.size();++i) if(!drop.contains(i)) keep<<i;
            graph=subset(graph,keep);
        } else {
            rows[old.index]=replacement;
            auto &target=graph[action];
            if(valueType(target.op)!=valueType(replacement[3].toString())) target.sharedValue={};
            target.op=replacement[3].toString();
            assignValue(graph,action,replacement[4].toString());
            if(!target.sharedValue.isNull()) {
                auto issue=compile(graph,GameKind::Room,rows);
                if(!issue.isEmpty()) return issue;
            }
        }
    } else if(!replacement.isEmpty()) {
        qreal y=0;
        for(const auto &n:std::as_const(graph)) y=qMax(y,n.pos.y()+144);
        const int offset=graph.size();
        for(auto n:fromRules(QJsonArray{replacement})) {
            n.pos.ry()+=y;
            if(n.input>=0) n.input+=offset;
            graph<<n;
        }
        rows.append(replacement);
    }
    QJsonArray compiled;
    auto error=compile(graph,GameKind::Room,compiled);
    if(!error.isEmpty()) return error;
    if(compiled!=rows) return "The graph changed. Review it in Scene rules.";
    layout=encode(graph);
    return scene.checkTargets(rows);
}
struct Bounds {
    QVector3D low,high;
    bool valid=false;
    QVector3D size() const { return high-low; }
    void include(const QVector3D &v) {
        if(!valid) {low=high=v;valid=true;}
        for(int i=0;i<3;++i) {low[i]=qMin(low[i],v[i]);high[i]=qMax(high[i],v[i]);}
    }
};
inline Bounds bounds(const Object &o,const Asset &asset) {
    Bounds b;
    if(o.terrain) return b;
    if(!asset.billboard.isEmpty()) {
        const float h=asset.worldHeight*o.scale[1],w=asset.worldHeight*o.scale[0],d=asset.worldHeight*o.scale[2];
        b.include({-w/2,0,-d/2});b.include({w/2,h,d/2});
    } else {
        const auto q=o.orientation();
        for(const auto &f:asset.faces) for(int j=0;j<9;j+=3)
            b.include(q.rotatedVector(QVector3D(f.v[j],f.v[j+1],f.v[j+2])*QVector3D(o.scale[0],o.scale[1],o.scale[2])));
    }
    return b;
}
}
