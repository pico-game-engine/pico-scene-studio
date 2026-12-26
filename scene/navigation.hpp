#pragma once
#include "gameplay.hpp"
#include "document.hpp"
#include <QLineF>
#include <QRectF>
#include <algorithm>
#include <cmath>

namespace navigation {
// Bake only stationary, solid props. The same flattened bounds are written
// to the SD app, including scenery outside the current streaming radius.
inline QVector<QRectF> obstacles(const Scene &room,const Library &library) {
    QSet<QUuid> moving;
    bool needed=false;
    for(auto value:room.rules) {
        const auto row=value.toArray();
        const auto event=row[0].toString();
        if(event.startsWith("watch:") && QStringList{"look","seen","lost"}.contains(event.section('|',1,1)))
            needed=true;
        for(int i=3;i<row.size();i+=2) {
            auto op=row[i].toString();
            needed|=op=="guard" || op=="route" || op=="navigate";
            if((actorAction(op) && op!="invoke" && op!="notify" && op!="machine" && op!="box") || op=="passable" || (op=="box" && row[i+1].toString().endsWith(",sensor")))
                moving.insert(QUuid(row[i+1].toString().section('|',0,0)));
        }
    }
    QVector<QRectF> boxes;
    if(!needed) return boxes;
    for(const auto &obj:room.objects) {
        auto asset=library.constFind(obj.asset);
        if(moving.contains(obj.id) || obj.terrain || obj.event.trigger=="touch" ||
           asset==library.cend() || asset->roadSurface() || asset->blankBillboard) continue;
        double l=1e9,r=-1e9,t=1e9,b=-1e9,high=-1e9,low=1e9;
        if(!asset->billboard.isEmpty()) {
            r=b=asset->worldHeight*qMax(obj.scale[0],obj.scale[2])*.5;
            l=t=-r;low=0;high=asset->worldHeight*obj.scale[1];
        } else {
            const auto rotation=obj.orientation();
            for(auto &face:asset->faces) for(int j=0;j<9;j+=3) {
                const auto p=rotation.rotatedVector({float(face.v[j]*obj.scale[0]),float(face.v[j+1]*obj.scale[1]),float(face.v[j+2]*obj.scale[2])});
                l=std::min(l,double(p.x()));r=std::max(r,double(p.x()));
                t=std::min(t,double(p.z()));b=std::max(b,double(p.z()));
                low=std::min(low,double(p.y()));high=std::max(high,double(p.y()));
            }
        }
        const auto ground=room.ground(obj.position);
        if(obj.height+high<=ground+.02 || obj.height+low>=ground+1.4) continue;
        boxes<<QRectF(obj.position+QPointF(l-.32,t-.32),obj.position+QPointF(r+.32,b+.32));
    }
    return boxes;
}

inline bool clear(QPointF a,QPointF b,const QVector<QRectF> &boxes,bool sight=false) {
    const auto d=b-a;
    for(auto &box:boxes) {
        if(sight && (box.contains(a) || box.contains(b)))continue;
        double lo=0,hi=1;
        auto slab=[&](double x,double dx,double left,double right){
            if(std::abs(dx)<1e-8) return x>=left && x<=right;
            double start=(left-x)/dx,end=(right-x)/dx;
            lo=std::max(lo,std::min(start,end));hi=std::min(hi,std::max(start,end));
            return lo<=hi;
        };
        if(slab(a.x(),d.x(),box.left(),box.right()) && slab(a.y(),d.y(),box.top(),box.bottom())) return false;
    }
    return true;
}

// Dijkstra on visible corners. Bound candidate count on the handheld.
// Check every obstacle for every traversed segment. If boxed in, stay put.
inline QPointF next(QPointF start,QPointF goal,const QVector<QRectF> &boxes) {
    if(clear(start,goal,boxes)) return goal;
    auto near=boxes;
    std::stable_sort(near.begin(),near.end(),[&](auto &a,auto &b) {
        return QLineF(start,a.center()).length()<QLineF(start,b.center()).length();
    });
    QVector<QPointF> points{start,goal};
    for(auto box:near) {
        box.adjust(-.04,-.04,.04,.04);
        points<<box.topLeft()<<box.topRight()<<box.bottomLeft()<<box.bottomRight();
        if(points.size()>=42) break;
    }
    QVector<double> cost(points.size(),1e9);
    QVector<int> first(points.size(),0);
    cost[0]=0;
    while(true) {
        int i=-1;
        double best=1e9;
        for(int j=0;j<points.size();++j) if(cost[j]>=0 && cost[j]<best) {i=j;best=cost[j];}
        if(i<0) return start;
        if(i==1) return points[first[1]];
        cost[i]=-1;
        for(int j=1;j<points.size();++j) {
            if(cost[j]<=best) continue;
            const double alt=best+QLineF(points[i],points[j]).length();
            if(alt<cost[j] && clear(points[i],points[j],boxes)) {
                cost[j]=alt;
                first[j]=i ? first[i] : j;
            }
        }
    }
}
}
