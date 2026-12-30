// Shared by the editor and MCP. Edge IDs identify the first corner of a
// directed triangle edge. Face IDs and edge IDs are always zero-based.
bool MeshReport::closed() const {
    return islands && boundary.isEmpty() && nonManifold.isEmpty() && duplicates.isEmpty() &&
           degenerate.isEmpty() && inverted.isEmpty();
}
QJsonObject MeshReport::json() const {
    auto indices=[](const QSet<int> &set) {
        auto list=set.values();
        std::sort(list.begin(),list.end());
        QJsonArray out;
        for (auto i:list) out.append(i);
        return out;
    };
    return {{"closed",closed()},{"islands",islands},{"boundaryEdges",indices(boundary)},
            {"nonManifoldEdges",indices(nonManifold)},{"duplicateFaces",indices(duplicates)},
            {"degenerateFaces",indices(degenerate)},{"invertedFaces",indices(inverted)},
            {"detachedFaces",indices(detached)}};
}
MeshReport inspectMesh(const Mesh &m) {
    MeshReport result;
    const auto links=adjacency(m,every(m));
    std::map<std::array<int,3>,int> faces;
    std::map<V,int,Less> vertices;
    for (int i=0;i<m.size();++i) {
        if (m[i].normal().isNull()) result.degenerate.insert(i);
        std::array<int,3> ids;
        for (int j=0;j<3;++j)
            ids[j]=vertices.emplace(m[i].v[j].p,int(vertices.size())).first->second;
        std::sort(ids.begin(),ids.end());
        auto [it,unique]=faces.emplace(ids,i);
        if (!unique) result.duplicates << i << it->second;
    }
    for (const auto &[e,uses]:links) {
        if (uses.size()==1) result.boundary << uses.front();
        if (uses.size()>2) for (int k:uses) result.nonManifold << k;
    }
    // Propagate winding over each connected component. For an open sheet
    // there is no absolute outside, so report the smaller reversed subset.
    struct Shell {
        QSet<int> faces, flips;
        V low, high, sample;
        double volume;
    };
    QList<Shell> shells;
    QSet<int> visited,largest;
    for (int start=0;start<m.size();++start) {
        if (visited.contains(start)) continue;
        ++result.islands;
        QList<int> todo{start};
        visited << start;
        QSet<int> group,flips;
        bool sealed=true;
        double volume=0;
        const V origin=m[start].v[0].p;
        V low=origin, high=origin;
        while (!todo.isEmpty()) {
            int i=todo.takeLast();
            group << i;
            const auto &t=m[i];
            for (auto v:t.v) for (int axis=0;axis<3;++axis) {
                low[axis]=qMin(low[axis],v.p[axis]);
                high[axis]=qMax(high[axis],v.p[axis]);
            }
            volume+=(flips.contains(i)?-1.:1.)*V::dotProduct(t.v[0].p-origin,
                    V::crossProduct(t.v[1].p-origin,t.v[2].p-origin));
            for (int j=0;j<3;++j) {
                const auto &uses=links.at(edge(m,i*3+j));
                sealed &= uses.size()==2;
                for (int k:uses) {
                    int other=k/3;
                    if (i==other) continue;
                    bool flip=flips.contains(i)!=(t.v[j].p==m[other].v[k%3].p);
                    if (visited.contains(other)) {
                        if (uses.size()==2 && flips.contains(other)!=flip) result.nonManifold << k;
                        continue;
                    }
                    visited << other;
                    todo << other;
                    if (flip) flips << other;
                }
            }
        }
        if (sealed) shells.append(Shell{group,flips,low,high,origin,volume});
        else result.inverted.unite(flips.size()*2>group.size() ? group-flips : flips);
        if (group.size()>largest.size()) largest=group;
    }
    // A hollow solid has inward-facing cavity walls. Count enclosing
    // shells by their solid angle, using bounds to skip separate islands.
    for (const auto &inner:std::as_const(shells)) {
        bool cavity=false;
        for (const auto &outer:std::as_const(shells)) {
            if (&inner==&outer) continue;
            bool fits=true;
            for (int axis=0;axis<3;++axis)
                fits &= inner.low[axis]>=outer.low[axis] && inner.high[axis]<=outer.high[axis];
            if (!fits) continue;
            double angle=0;
            for (int i:outer.faces) {
                const auto &t=m[i];
                auto a=(t.v[0].p-inner.sample).normalized();
                auto b=(t.v[1].p-inner.sample).normalized();
                auto c=(t.v[2].p-inner.sample).normalized();
                angle+=(outer.flips.contains(i) ? -2. : 2.) * std::atan2(
                    V::dotProduct(a,V::crossProduct(b,c)),
                    1.+V::dotProduct(a,b)+V::dotProduct(b,c)+V::dotProduct(c,a));
            }
            if (std::abs(angle)>2*M_PI) cavity=!cavity;
        }
        result.inverted.unite((inner.volume<0)!=cavity ? inner.faces-inner.flips : inner.flips);
    }
    result.detached=every(m)-largest;
    return result;
}

// BSP clipping can produce one long edge opposite several shorter ones.
// Weld round-off at the clipping tolerance, then split only unmatched edges.
void stitchSolid(Mesh &m) {
    constexpr float tolerance=1e-5f;
    require(m.size()<=2048,"Boolean exceeds 2,048 triangles.");
    QVector<V> points;
    for (auto &t:m) for (auto &v:t.v) {
        auto it=std::find_if(points.cbegin(),points.cend(),[&](V p){
            return (p-v.p).lengthSquared()<tolerance*tolerance;
        });
        if (it==points.cend()) points.append(v.p);
        else v.p=*it;
    }
    m.removeIf([](const Triangle &t){return t.normal().isNull();});
    const auto links=adjacency(m,every(m));
    for (int i=0;i<m.size();++i)
        for (int j=0;j<3;++j) {
            auto e=edge(m,i*3+j);
            auto it=links.find(e);
            if (it!=links.end() && it->second.size()==2) continue;
            const auto delta=e.b-e.a;
            for (auto v:points) {
                if (v==e.a || v==e.b) continue;
                float u=V::dotProduct(v-e.a,delta)/delta.lengthSquared();
                if (u<=0 || u>=1 || (v-e.a-u*delta).lengthSquared()>=tolerance*tolerance) continue;
                splitEdge(m,i,j,v);
                j=-1;
                break;
            }
        }
    require(inspectMesh(m).closed(),"Boolean would leave an open or inverted surface. Adjust the overlap.");
}

void extendSelection(const Mesh &m, Pick &pick, const QString &command) {
    require(meshSelections.contains(command),"Choose a mesh selection command.");
    const auto links=adjacency(m,every(m));
    if (command=="Boundary") {
        pick={Edges,inspectMesh(m).boundary};
        return;
    }
    require(!pick.items.isEmpty(),"Select geometry first.");
    if (command=="Grow" || command=="Shrink") {
        const bool grow=command=="Grow";
        auto next=pick.items;
        auto pair=[&](int a,int b) {
            if (pick.items.contains(a) && !pick.items.contains(b)) {
                if (grow) next.insert(b);
                else next.remove(a);
            }
        };
        if (pick.mode>=Edges) {
            std::map<V,QList<int>,Less> use;
            for (int k=0;k<m.size()*3;++k) {
                use[m[k/3].v[k%3].p] << k;
                if (pick.mode==Edges) use[m[k/3].v[(k+1)%3].p] << k;
            }
            if (pick.mode==Edges) {
                for (const auto &[point,edges]:use)
                    for (int a:edges) for (int b:edges) pair(a,b);
            } else {
                for (const auto &[e,uses]:links)
                    for (int a:use.at(e.a)) for (int b:use.at(e.b)) {pair(a,b);pair(b,a);}
            }
        } else {
            for (const auto &[e,uses]:links)
                for (int a:uses) for (int b:uses) pair(a/3,b/3);
            if (pick.mode==Quads)
                for (int i=0;i<m.size();++i) {
                    int j=m[i].mate;
                    if (j<0 || next.contains(i)==next.contains(j)) continue;
                    if (grow) next << i << j;
                    else {next.remove(i);next.remove(j);}
                }
        }
        pick.items=next;
        return;
    }
    require(pick.mode==Edges,"Choose Edges (2) and select a quad edge.");
    // Ignore paired triangle diagonals. Rings cross quads, loops pass
    // through vertices to the unique edge outside the incident faces.
    std::map<V,std::set<Edge>,Less> incident;
    std::map<Edge,QSet<int>> patches;
    std::map<int,std::set<Edge>> sides;
    for (const auto &[e,uses]:links) {
        if (uses.size()==2 && m[uses.first()/3].mate==uses.last()/3) continue;
        incident[e.a].insert(e);
        incident[e.b].insert(e);
        for (int k:uses) {
            int id=m[k/3].mate<0 ? k/3 : qMin(k/3,m[k/3].mate);
            patches[e].insert(id);
            sides[id].insert(e);
        }
    }
    std::set<Edge> seen;
    std::vector<Edge> pending;
    auto visit=[&](Edge e){if (seen.insert(e).second) pending.push_back(e);};
    for (int k:pick.items) {
        Edge e=edge(m,k);
        require(patches.count(e),"Choose a perimeter edge, not a quad diagonal.");
        visit(e);
    }
    auto original=seen.size();
    while (!pending.empty()) {
        auto e=pending.back();
        pending.pop_back();
        if (command=="Edge ring") {
            for (int patch:patches.at(e))
                if (sides.at(patch).size()==4)
                    for (auto candidate:sides.at(patch))
                        if (candidate.a!=e.a && candidate.b!=e.a && candidate.a!=e.b && candidate.b!=e.b)
                            visit(candidate);
        } else for (auto p:{e.a,e.b}) {
            std::optional<Edge> next;
            for (auto candidate:incident.at(p)) {
                if (patches.at(e).intersects(patches.at(candidate))) continue;
                if (next) { next.reset(); break; }
                next=candidate;
            }
            if (next) visit(*next);
        }
    }
    require(seen.size()>original,"No further unambiguous edges. Try a regular quad strip.");
    for (auto e:seen) for (int k:links.at(e)) pick.items.insert(k);
}

V dimensions(const Mesh &m,const Pick &pick) {
    auto center=pick.center(m);
    V size;
    for (int k:pick.corners(m,false))
        for (int i=0;i<3;++i) size[i]=qMax(size[i],2*qAbs(m[k/3].v[k%3].p[i]-center[i]));
    return size;
}
void preciseTransform(Document &doc,const Pick &pick,bool linked,const QString &command,int axis,double value) {
    require(precisionTools.contains(command) && axis>=0 && axis<3 && std::isfinite(value) && qAbs(value)<=1000000,
            "Choose a precision tool, axis and valid value.");
    require(!doc.clip.active(),"Use part transforms for animated models.");
    auto &m=doc.mesh;
    const auto corners=pick.corners(m,linked);
    require(!corners.isEmpty(),"Select geometry first.");
    const V center=pick.center(m), size=dimensions(m,pick);
    V from=center, to=center;
    double factor=1;
    if (command=="Set dimension") {
        require(value>0 && size[axis]>0,"Select a non-flat axis and enter a positive length.");
        factor=value/size[axis];
    } else if (command=="Snap to grid") {
        require(value>=.001,"Use a grid step of at least 0.001.");
        for (int i=0;i<3;++i) to[i]=std::round(center[i]/value)*value;
    } else if (command=="Snap to vertex") {
        int k=int(value);
        require(k==value && k>=0 && k<3*m.size() && !corners.contains(k),"Choose a vertex outside the selection.");
        to=m[k/3].v[k%3].p;
        int closest=-1;
        for (int i:corners) {
            V candidate=m[i/3].v[i%3].p;
            auto distance=(to-candidate).lengthSquared();
            if (closest<0 || distance<(to-from).lengthSquared() ||
                (distance==(to-from).lengthSquared() && i<closest)) {
                from=candidate;
                closest=i;
            }
        }
    } else {
        to[axis]=value;
        if (command=="Align minimum") from[axis]-=size[axis]/2;
        if (command=="Align maximum") from[axis]+=size[axis]/2;
    }
    // Compute relative to the anchor in double precision. In particular
    // every copy of a snapped corner must equal the destination exactly.
    for (int k:corners) {
        V &p=m[k/3].v[k%3].p;
        for (int i=0;i<3;++i)
            if (from[i]!=to[i] || (i==axis && factor!=1))
                p[i]=(double(p[i])-from[i])*(i==axis?factor:1)+to[i];
    }
    repairPairs(m);
}
