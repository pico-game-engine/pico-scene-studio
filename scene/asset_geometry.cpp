#include "asset_document.hpp"
#include <QtMath>
#include <algorithm>
#include <map>
#include "mesh_operations.hpp"
#include <set>
#include <tuple>

namespace author {
namespace {
struct Less {
    bool operator()(V a, V b) const { return std::tuple(a.x(), a.y(), a.z()) < std::tuple(b.x(), b.y(), b.z()); }
};
using Points = std::set<V, Less>;
struct Edge {
    V a, b;
    Edge(V x, V y) : a(x), b(y) {
        if (Less()(b, a)) std::swap(a, b);
    }
    bool operator<(const Edge &o) const { return a == o.a ? Less()(b, o.b) : Less()(a, o.a); }
};
Edge edge(const Mesh &m, int k) {
    auto &t = m[k / 3];
    return {t.v[k % 3].p, t.v[(k + 1) % 3].p};
}
using Links = std::map<Edge, QList<int>>;
Links adjacency(const Mesh &m, const QSet<int> &faces) {
    Links links;
    for (int i : faces)
        for (int j = 0; j < 3; j++)
            links[edge(m, 3 * i + j)] << 3 * i + j;
    return links;
}
void append(Mesh &m, Corner a, Corner b, Corner c, quint16 color) {
    require(m.size() < 2048, "Operation exceeds the 2,048 triangle limit.");
    m.append(Triangle{{a, b, c}, color});
}
void quad(Mesh &m, Corner a, Corner b, Corner c, Corner d, quint16 color) {
    int i = m.size();
    append(m, a, b, c, color);
    append(m, a, c, d, color);
    m[i].mate = i + 1;
    m[i + 1].mate = i;
}
void copyFaces(Mesh &out, const Mesh &m, const QSet<int> &take) {
    QMap<int, int> map;
    for (int i = 0; i < m.size(); i++)
        if (take.contains(i)) {
            map[i] = out.size();
            out << m[i];
        }
    for (int idx : map)
        out[idx].mate = map.value(out[idx].mate, -1);
}
QSet<int> every(const Mesh &m) {
    QSet<int> s;
    for (int i = 0; i < m.size(); i++)
        s.insert(i);
    return s;
}
bool share(const Triangle &a, const Triangle &b) {
    if (a.normal().isNull() || b.normal().isNull()) return false;
    for (int i = 0; i < 3; i++)
        for (int j = 0; j < 3; j++)
            if (a.v[i].p == b.v[(j + 1) % 3].p && a.v[(i + 1) % 3].p == b.v[j].p &&
                a.v[(i + 2) % 3].p != b.v[(j + 2) % 3].p)
                return true;
    return false;
}
} // namespace
void inferPairs(Mesh &m) {
    // Prefer rectangular pairs. Never infer over an explicit (even empty) S3QE list.
    std::vector<std::tuple<float, int, int>> candidates;
    for (const auto &[e, uses] : adjacency(m, every(m))) {
        if (uses.size() != 2) continue;
        int i = uses[0] / 3, j = uses[1] / 3;
        const auto &a = m[i], &b = m[j];
        if (i == j || a.color != b.color || a.wire != b.wire || !share(a, b) ||
            V::dotProduct(a.normal(), b.normal()) < .99999f)
            continue;
        V loop[] = {a.v[(uses[0] + 2) % 3].p, a.v[uses[0] % 3].p, b.v[(uses[1] + 2) % 3].p, a.v[(uses[0] + 1) % 3].p};
        float score = 0;
        for (int k = 0; k < 4; k++) {
            V left = loop[(k + 3) % 4] - loop[k], right = loop[(k + 1) % 4] - loop[k];
            if (V::dotProduct(V::crossProduct(right, left), a.normal()) <= 0) {
                score = 5;
                break;
            }
            score += qAbs(V::dotProduct(left.normalized(), right.normalized()));
        }
        if (score < 5) candidates.emplace_back(score, i, j);
    }
    std::sort(candidates.begin(), candidates.end());
    for (auto [score, i, j] : candidates)
        if (m[i].mate < 0 && m[j].mate < 0) {
            m[i].mate = j;
            m[j].mate = i;
        }
}
void repairPairs(Mesh &m) {
    for (int i = 0; i < m.size(); i++) {
        auto &a = m[i];
        int j = a.mate;
        if (j >= 0 && (j >= m.size() || m[j].mate != i || !share(a, m[j]))) a.mate = -1;
    }
}
QSet<int> Pick::faces(const Mesh &m) const {
    QSet<int> ids;
    for (int k : items) {
        int i = mode >= Edges ? k / 3 : k;
        if (i >= 0 && i < m.size()) ids.insert(i);
    }
    return ids;
}
QSet<int> Pick::corners(const Mesh &m, bool linked) const {
    QSet<int> ids;
    if (mode < Edges) {
        for (int i : faces(m))
            for (int j = 0; j < 3; j++)
                ids.insert(i * 3 + j);
    } else
        for (int k : items)
            if (k >= 0 && k < m.size() * 3) {
                ids.insert(k);
                if (mode == Edges) ids.insert(k / 3 * 3 + (k + 1) % 3);
            }
    if (linked) {
        Points points;
        for (int k : ids)
            points.insert(m[k / 3].v[k % 3].p);
        for (int k = 0; k < m.size() * 3; k++)
            if (points.count(m[k / 3].v[k % 3].p)) ids.insert(k);
    }
    return ids;
}
void Pick::all(const Mesh &m) {
    items.clear();
    for (int i = 0; i < m.size() * (mode >= Edges ? 3 : 1); i++)
        items.insert(i);
}
void Pick::select(const Mesh &m, int face, int corner, bool toggle) {
    if (!toggle) items.clear();
    if (face < 0 || face >= m.size()) return;
    QSet<int> group{face};
    if (mode == Model) group = every(m);
    if (mode == Quads && m[face].mate >= 0) group.insert(m[face].mate);
    if (mode == Islands) {
        auto links = adjacency(m, every(m));
        QList<int> pending{face};
        while (!pending.isEmpty()) {
            int i = pending.takeLast();
            for (int j = 0; j < 3; j++)
                for (int k : links[edge(m, i * 3 + j)])
                    if (!group.contains(k / 3)) {
                        group.insert(k / 3);
                        pending << k / 3;
                    }
        }
    }
    if (mode >= Edges) {
        int key = face * 3 + corner;
        group = {key};
        for (int k = 0; k < m.size() * 3; k++) {
            if (mode == Vertices && m[k / 3].v[k % 3].p == m[face].v[corner].p) group.insert(k);
            if (mode == Edges && !(edge(m, k) < edge(m, key)) && !(edge(m, key) < edge(m, k))) group.insert(k);
        }
    }
    if (toggle && items.contains(*group.begin()))
        items.subtract(group);
    else
        items.unite(group);
}
V Pick::center(const Mesh &m) const {
    auto ids = corners(m, false);
    if (ids.isEmpty()) return {};
    V lo(1e20, 1e20, 1e20), hi = -lo;
    for (int k : ids) {
        V p = m[k / 3].v[k % 3].p;
        for (int j = 0; j < 3; j++) {
            lo[j] = qMin(lo[j], p[j]);
            hi[j] = qMax(hi[j], p[j]);
        }
    }
    return (lo + hi) * .5;
}
void transform(Mesh &m, const Pick &pick, bool linked, V center, V offset, QQuaternion rotation, V scale) {
    for (int k : pick.corners(m, linked)) {
        auto &p = m[k / 3].v[k % 3].p;
        p = rotation.rotatedVector((p - center) * scale) + center + offset;
    }
    repairPairs(m);
}
void project(Mesh &m, const QSet<int> &faces, int axis) {
    V lo(1e20, 1e20, 1e20), hi = -lo;
    for (int i : faces)
        for (auto &v : m[i].v)
            for (int j = 0; j < 3; j++) {
                lo[j] = qMin(lo[j], v.p[j]);
                hi[j] = qMax(hi[j], v.p[j]);
            }
    for (int i : faces) {
        auto &t = m[i];
        V n = t.normal();
        int a = axis;
        if (a < 0) {
            a = 0;
            for (int j = 1; j < 3; j++)
                if (qAbs(n[j]) > qAbs(n[a])) a = j;
        }
        for (auto &v : t.v) {
            auto u = [&](int j) { return hi[j] == lo[j] ? .5f : (v.p[j] - lo[j]) / (hi[j] - lo[j]); };
            v.uv = {u(a == 0 ? 2 : 0), 1 - u(a == 1 ? 2 : 1)};
        }
    }
}
QString checkUVs(const Mesh &mesh) {
    if (mesh.isEmpty()) return "Create a mesh first.";
    // Strict interior intersection: touching at a shared seam is not overlap.
    auto side = [](UV a, UV b, UV p) {
        return (double(b.x()) - a.x()) * (double(p.y()) - a.y()) -
               (double(b.y()) - a.y()) * (double(p.x()) - a.x());
    };
    auto separated = [&](const Triangle &a, const Triangle &b) {
        for (int i = 0; i < 3; ++i) {
            UV p = a.v[i].uv, q = a.v[(i + 1) % 3].uv;
            const double sign = side(p, q, a.v[(i + 2) % 3].uv) > 0 ? 1 : -1;
            if (std::none_of(std::begin(b.v), std::end(b.v),
                             [&](const Corner &v) { return sign * side(p, q, v.uv) > 1e-12; }))
                return true;
        }
        return false;
    };
    struct Face { const Triangle *t; QRectF box; };
    QVector<Face> faces;
    int collapsed = 0, outside = 0;
    bool overlap = false;
    for (const auto &t : mesh) {
        UV lo = t.v[0].uv, hi = lo;
        for (auto &v : t.v)
            for (int i = 0; i < 2; ++i) {
                lo[i] = qMin(lo[i], v.uv[i]);
                hi[i] = qMax(hi[i], v.uv[i]);
            }
        if (lo.x() < -1e-6 || lo.y() < -1e-6 || hi.x() > 1.000001 || hi.y() > 1.000001) ++outside;
        if (qAbs(side(t.v[0].uv, t.v[1].uv, t.v[2].uv)) <= 1e-12) {
            ++collapsed;
        } else if (!overlap) {
            QRectF box(lo.toPointF(), hi.toPointF());
            for (const auto &other : faces)
                if (box.intersects(other.box) && !separated(t, *other.t) && !separated(*other.t, t)) {
                    overlap = true;
                    break;
                }
            faces.append(Face{&t, box});
        }
    }
    QStringList issues;
    if (collapsed) issues << QString("%1 collapsed").arg(collapsed);
    if (outside) issues << QString("%1 outside image").arg(outside);
    if (overlap) issues << "overlap (normal for Box)";
    return issues.isEmpty() ? "UV check passed." : "UV check · " + issues.join(" · ");
}

void colorsFromTexture(Mesh &m, const QImage &texture) {
    require(!texture.isNull(), "Create a texture first.");
    for (auto &t : m) {
        int r = 0, g = 0, b = 0, k = 0;
        auto tint = unpack565(t.color);
        for (int i = 0; i < 16; i++)
            for (int j = 0; j < 16 - i; j++) {
                float u = (i + 1.f / 3) / 16, v = (j + 1.f / 3) / 16;
                auto p = t.v[0].uv * (1 - u - v) + t.v[1].uv * u + t.v[2].uv * v;
                QRgb c = texture.pixel(qBound(0, int(p.x() * texture.width()), texture.width() - 1),
                                       qBound(0, int(p.y() * texture.height()), texture.height() - 1));
                r += qRed(c);
                g += qGreen(c);
                b += qBlue(c);
                k++;
            }
        t.color = pack565(qRgb(r * qRed(tint) / k / 255, g * qGreen(tint) / k / 255, b * qBlue(tint) / k / 255));
    }
}
void primitive(Mesh &m, const QString &kind, double size, V o, quint16 color) {
    require(size > 0, "Use a positive size.");
    float h = size / 2, s = size;
    int start = m.size();
    auto face = [&](QVector<V> p) {
        auto v = [&](int i) { return Corner{p[i] + o, {}}; };
        if (p.size() == 4)
            quad(m, v(0), v(1), v(2), v(3), color);
        else
            for (int i = 1; i + 1 < p.size(); i++)
                append(m, v(0), v(i), v(i + 1), color);
    };
    V a(-h, 0, -h), b(h, 0, -h), c(h, 0, h), d(-h, 0, h), y(0, s, 0);
    if (kind == "Triangle")
        face({{-h, 0, 0}, {h, 0, 0}, y});
    else if (kind == "Plane")
        face({a, d, c, b});
    else if (kind == "Box" || kind == "Pyramid" || kind == "Wedge") {
        QVector<V> base{a, b, c, d};
        face(base);
        if (kind == "Pyramid")
            for (int i = 0; i < 4; i++)
                face({base[i], y, base[(i + 1) % 4]});
        else if (kind == "Wedge") {
            face({b, a, a + y, b + y});
            face({d, c, b + y, a + y});
            face({a, d, a + y});
            face({b, b + y, c});
        } else {
            for (int i = 0; i < 4; i++) {
                V l = base[i], r = base[(i + 1) % 4];
                face({l, l + y, r + y, r});
            }
            face({a + y, d + y, c + y, b + y});
        }
    } else {
        QVector<QPointF> profile;
        int steps = kind == "Octahedron" ? 4 : 8;
        if (kind == "Cone" || kind == "Cylinder") profile = {{h, 0}, {kind == "Cone" ? 0 : h, s}};
        if (kind == "Octahedron") profile = {{0, 0}, {h, h}, {0, s}};
        if (kind == "Sphere" || kind == "Capsule") {
            float r = kind == "Sphere" ? h : h / 2;
            profile << QPointF(0, 0);
            for (int i = -2; i <= 2; i++) {
                double angle = M_PI * i / 6;
                profile << QPointF(r * cos(angle), (i > 0 ? s - r : r) + r * sin(angle));
                if (!i && r < h) profile << QPointF(r, s - r);
            }
            profile << QPointF(0, s);
        }
        if (kind == "Torus") {
            for (int i = 0; i < 6; i++)
                profile << QPointF(s / 3 + s / 6 * cos(M_PI * i / 3), s / 6 + s / 6 * sin(M_PI * i / 3));
            profile << profile.first();
        }
        QVector<V> previous, first;
        for (auto pt : profile) {
            QVector<V> ring;
            for (int i = 0; i < steps; i++)
                ring << V(pt.x() * cos(2 * M_PI * i / steps), pt.y(), pt.x() * sin(2 * M_PI * i / steps));
            if (previous.isEmpty())
                first = ring;
            else
                for (int i = 0; i < steps; i++) {
                    int j = (i + 1) % steps;
                    if (previous[i] == previous[j])
                        face({previous[i], ring[i], ring[j]});
                    else if (ring[i] == ring[j])
                        face({previous[i], ring[i], previous[j]});
                    else
                        face({previous[i], ring[i], ring[j], previous[j]});
                }
            previous = ring;
        }
        if (kind == "Cylinder" || kind == "Cone") face(first);
        if (kind == "Cylinder") {
            std::reverse(previous.begin(), previous.end());
            face(previous);
        }
    }
    QSet<int> created;
    for (int i = start; i < m.size(); i++)
        created.insert(i);
    project(m, created);
}

namespace {
Corner mix(Corner a, Corner b, float amount = .5f) {
    return {a.p + (b.p - a.p) * amount, a.uv + (b.uv - a.uv) * amount};
}
// A cut made on one triangle must also split its neighbour. Interpolate
// corners on the neighbour itself so UV seams and face materials survive.
void splitEdge(Mesh &m, int index, int j, V point) {
    require(m.size() < 2048, "Operation exceeds the 2,048 triangle limit.");
    auto other = m[index];
    const int next = (j + 1) % 3;
    auto a = other.v[j], b = other.v[next];
    auto cut = mix(a,b,(point-a.p).length()/(b.p-a.p).length());
    cut.p = point;
    m[index].v[next] = other.v[j] = cut;
    m[index].mate = other.mate = -1;
    require(!other.normal().isNull() && !m[index].normal().isNull(), "Cut would create a degenerate triangle.");
    m.append(other);
}
using Cuts = std::map<Edge,V>;
void conform(Mesh &m, const Cuts &cuts) {
    for (int i=0; i<m.size(); ++i)
        for (int j=0; j<3; ++j) {
            auto it=cuts.find(edge(m,3*i+j));
            if (it==cuts.end()) continue;
            splitEdge(m,i,j,it->second);
            j=-1;
        }
}

// A face key is independent of winding and UV seams. Use exact positions
// for both Cleanup and diagnostics so they agree about duplicate faces.
struct FaceKeys {
    std::map<V,int,Less> vertices;
    std::map<std::array<int,3>,int> faces;

    int insert(const Triangle &t,int index) {
        std::array<int,3> ids;
        for (int j=0;j<3;++j)
            ids[j]=vertices.emplace(t.v[j].p,int(vertices.size())).first->second;
        std::sort(ids.begin(),ids.end());
        return faces.emplace(ids,index).first->second;
    }
};
void clean(Mesh &m, const QSet<int> &ids, bool duplicates) {
    auto keep = every(m) - ids;
    FaceKeys keys;
    if (duplicates)
        for (int i:std::as_const(keep)) keys.insert(m[i],i);
    for (int i=0;i<m.size();++i) {
        if (!ids.contains(i) || m[i].normal().isNull()) continue;
        if (!duplicates || keys.insert(m[i],i)==i) keep.insert(i);
    }
    Mesh result;
    copyFaces(result, m, keep);
    m = result;
}
void orient(Mesh &m, const QSet<int> &ids) {
    // Use the entire surface for context, including unselected neighbours
    // and enclosing shells. Only the selected faces may change.
    const auto report = inspectMesh(m);
    for (int face : report.inverted)
        if (ids.contains(face)) m[face].flip();
}
void boundaries(Mesh &m, const Pick &pick, bool bridge, quint16 color) {
    auto links = adjacency(m, every(m));
    std::map<V, Corner, Less> next;
    for (int k : pick.items) {
        require(links[edge(m, k)].size() == 1, "Select open boundary edges.");
        const auto &t = m[k / 3];
        next[t.v[(k + 1) % 3].p] = t.v[k % 3];
    }
    QVector<QVector<Corner>> loops;
    while (!next.empty()) {
        QVector<Corner> loop;
        V start = next.begin()->first, p = start;
        do {
            require(next.count(p), "Select complete boundary loops.");
            auto v = next[p];
            next.erase(p);
            loop << v;
            p = v.p;
        } while (p != start);
        require(loop.size() >= 3, "Invalid boundary.");
        loops.append(loop);
    }
    require(loops.size() == (bridge ? 2 : 1), "Select one loop for Fill Hole or two equal loops for Bridge.");
    auto a = loops[0];
    if (!bridge) {
        V normal;
        for (int i = 0; i < a.size(); i++)
            normal += V::crossProduct(a[i].p, a[(i + 1) % a.size()].p);
        while (a.size() > 2) {
            bool cut = false;
            for (int i = 0; i < a.size(); i++) {
                auto l = a[(i + a.size() - 1) % a.size()], p = a[i], r = a[(i + 1) % a.size()];
                auto side = [&](V x, V y, V z) { return V::dotProduct(normal, V::crossProduct(y - x, z - x)); };
                if (side(l.p, p.p, r.p) <= 0) continue;
                bool inside = false;
                for (auto v : a)
                    if (v.p != l.p && v.p != p.p && v.p != r.p && side(l.p, p.p, v.p) >= 0 &&
                        side(p.p, r.p, v.p) >= 0 && side(r.p, l.p, v.p) >= 0)
                        inside = true;
                if (inside) continue;
                append(m, l, p, r, color);
                a.removeAt(i);
                cut = true;
                break;
            }
            require(cut, "Cannot triangulate this boundary.");
        }
    } else {
        auto b = loops[1];
        int n = a.size();
        require(n == b.size(), "Bridge needs equal edge counts.");
        int start = 0;
        for (int i = 1; i < n; i++)
            if ((a[0].p - b[i].p).lengthSquared() < (a[0].p - b[start].p).lengthSquared()) start = i;
        for (int i = 0; i < n; i++)
            quad(m, a[i], a[(i + 1) % n], b[(start + n - i - 1) % n], b[(start + n - i) % n], color);
    }
}
void bevel(Mesh &m, const Pick &pick, float amount) {
    auto links = adjacency(m, every(m));
    std::set<Edge> selected;
    for (int k : pick.items)
        selected.insert(edge(m, k));
    require(selected.size() == 1, "Select one shared edge to bevel.");
    Cuts cuts;
    auto e = *selected.begin();
    auto adjacent = links[e];
    std::sort(adjacent.begin(),adjacent.end());
    require(adjacent.size() == 2 && amount > 0, "Bevel needs two adjacent faces and a positive width.");
    // Cut each incident triangle at both ends and close the ends of the chamfer.
    Corner l[2], r[2], a, b;
    for (int i = 0; i < 2; i++) {
        int k = adjacent[i];
        auto t = m[k / 3];
        auto p = t.v[k % 3], q = t.v[(k + 1) % 3], h = t.v[(k + 2) % 3];
        float f = amount / ((h.p - p.p).distanceToLine({}, (q.p - p.p).normalized()));
        require(f > 0 && f < 1, "Reduce bevel width.");
        if (!i) {
            a = p;
            b = q;
        } else
            require(a.p == q.p && b.p == p.p, "Fix face winding before beveling.");
        l[i] = mix(i ? q : p, h, f);
        r[i] = mix(i ? p : q, h, f);
        cuts.emplace(Edge(a.p,h.p),l[i].p);
        cuts.emplace(Edge(b.p,h.p),r[i].p);
        m[k / 3].v[k % 3] = i ? r[i] : l[i];
        m[k / 3].v[(k + 1) % 3] = i ? l[i] : r[i];
    }
    quint16 c = m[adjacent.first() / 3].color;
    quad(m, r[0], l[0], l[1], r[1], c);
    append(m, a, l[1], l[0], c);
    append(m, b, r[0], r[1], c);
    conform(m,cuts);
}
// The percentage only determines where to stop along this sequence.
DecimationPlan collapseOrder(Mesh m,QSet<int> ids) {
    DecimationPlan plan;
    plan.source=m;
    plan.selection=ids;
    plan.solid=inspectMesh(m).closed();
    std::map<V,QList<int>,Less> incident;
    for (int i:std::as_const(ids))
        for (const auto &v:m.at(i).v) incident[v.p].append(i);
    auto links = adjacency(m, ids);
    std::vector<std::pair<float, Edge>> edges;
    Points fixed;
    for (int i : every(m) - ids)
        for (auto v : m[i].v)
            fixed.insert(v.p);
    for (auto &[e, neighbours] : links) {
        if (neighbours.size() != 2) {
            fixed.insert(e.a);
            fixed.insert(e.b);
        } else
            edges.emplace_back((e.a - e.b).lengthSquared(), e);
    }
    std::sort(edges.begin(), edges.end());
    for (const auto &[cost,e]:edges) {
        if (ids.size()<=2) break;
        if (fixed.count(e.a) || fixed.count(e.b) || e.a==e.b) continue;
        const V mid=(e.a+e.b)*.5f;
        if (incident.count(mid) || fixed.count(mid)) continue;
        // Only faces touching an endpoint can change. Removed faces in
        // another vertex's list are ignored via the live selection.
        QSet<int> local;
        for (auto v:{e.a,e.b})
            for (int i:incident.at(v)) if (ids.contains(i)) local.insert(i);
        DecimationPlan::Step step{mid,{},{}};
        Points neighboursA,neighboursB,opposite;
        bool valid=true;
        for (int i:std::as_const(local)) {
            auto t=m.at(i);
            bool touchesA=false,touchesB=false;
            for (auto v:t.v) {
                touchesA |= v.p==e.a;
                touchesB |= v.p==e.b;
            }
            for (int j=0;j<3;++j) {
                auto &v=t.v[j];
                if (v.p==e.a || v.p==e.b) {
                    v.p=mid;
                    step.corners.append(3*i+j);
                    continue;
                }
                if (touchesA) neighboursA.insert(v.p);
                if (touchesB) neighboursB.insert(v.p);
                if (touchesA && touchesB) opposite.insert(v.p);
            }
            if (touchesA && touchesB) step.removed.append(i);
            else if (V::dotProduct(t.normal(),m.at(i).normal())<=0) valid=false;
        }
        // Link condition. Do not join unrelated fans or flatten the last
        // tetrahedron of a component into a pair of coincident faces.
        if (!valid || step.removed.size()!=2 || opposite.size()!=2 ||
            (neighboursA.size()==3 && neighboursB.size()==3)) continue;
        for (auto v:neighboursA)
            if (neighboursB.count(v) && !opposite.count(v)) valid=false;
        if (!valid) continue;
        for (int k:std::as_const(step.corners)) m[k/3].v[k%3].p=mid;
        for (int i:std::as_const(step.removed)) ids.remove(i);
        // Existing candidates use original endpoints only. No later edge
        // may collapse an endpoint twice or weld to a new midpoint.
        fixed.insert(e.a);
        fixed.insert(e.b);
        fixed.insert(mid);
        plan.steps.append(std::move(step));
    }
    return plan;
}

void decimate(Mesh &m,const QSet<int> &ids,float percent,DecimationPlan &plan) {
    require(percent>0 && percent<100,"Enter the percentage to keep (1–99).");
    const int target=qMax(1,qRound(ids.size()*percent/100));
    if (plan.source.constData()!=m.constData() || plan.source.size()!=m.size() || plan.selection!=ids)
        plan=collapseOrder(m,ids);
    const int count=qMin(int(plan.steps.size()),(int(ids.size())-target)/2);
    require(count>0,"No safe edge collapse. Select more faces or keep a smaller percentage.");
    auto keep=every(m);
    for (int i=0;i<count;++i) {
        const auto &step=plan.steps.at(i);
        for (int k:step.corners) m[k/3].v[k%3].p=step.midpoint;
        for (int face:step.removed) keep.remove(face);
    }
    Mesh kept;
    copyFaces(kept,m,keep);
    require(!plan.solid || inspectMesh(kept).closed(),"Decimation would open the solid.");
    m=std::move(kept);
}
} // namespace
#include "mesh_topology.inc"

bool flatRegion(const Mesh &mesh, const QSet<int> &faces) {
    if (faces.isEmpty()) return false;
    const V normal = mesh[*faces.begin()].normal();
    for (int face : faces)
        if (!(V::dotProduct(normal, mesh[face].normal()) > .9999)) return false;
    return true;
}
void modelTool(Document &doc, Pick &pick, const QString &op, double amount, int axis, quint16 color, DecimationPlan *plan) {
    Mesh &m = doc.mesh;
    auto ids = pick.faces(m);
    require(!ids.isEmpty(), "Select geometry first.");
    if (op == "Paint faces" || op == "Wireframe" || op == "Flip winding" || op == "Recalculate normals") {
        if (op == "Recalculate normals")
            orient(m, ids);
        else
            for (int i : ids) {
                if (op == "Paint faces") m[i].color = color;
                if (op == "Wireframe") m[i].wire = !m[i].wire;
                if (op == "Flip winding") m[i].flip();
            }
        repairPairs(m);
        return;
    }
    require(!doc.clip.active(), "Clear parts and poses before changing topology.");
    if (op == "Join as Quad" || op == "Split into Triangles") {
        if (op == "Join as Quad") {
            require(ids.size() == 2, "Select two triangles.");
            auto v = ids.values();
            auto &a = m[v[0]], &b = m[v[1]];
            require(a.mate < 0 && b.mate < 0 && share(a, b) && V::dotProduct(a.normal(), b.normal()) > .99999f,
                    "Select two unpaired coplanar triangles sharing an edge.");
            a.mate = v[1];
            b.mate = v[0];
        } else
            for (int i : ids)
                if (m[i].mate >= 0) {
                    m[m[i].mate].mate = -1;
                    m[i].mate = -1;
                }
        return;
    }
    auto rest = every(m) - ids;
    Mesh out;
    if (op == "Delete") {
        copyFaces(out, m, rest);
        m = out;
        pick.items.clear();
        return;
    }
    if (op == "Duplicate" || op == "Mirror") {
        int start = m.size();
        copyFaces(out, m, ids);
        for (auto &f : out) {
            if (f.mate >= 0) f.mate += start;
            for (auto &v : f.v)
                if (op == "Duplicate")
                    v.p[axis] += amount;
                else
                    v.p[axis] = 2 * amount - v.p[axis];
            if (op == "Mirror") f.flip();
        }
        m += out;
        require(m.size() <= 2048, "Too many triangles.");
        pick.mode = Triangles;
        pick.items = every(m);
        for (int i = 0; i < start; i++)
            pick.items.remove(i);
        return;
    }
    if (op == "Union" || op == "Difference" || op == "Intersection")
        m = booleanMesh(m, ids, op);
    else if (op == "Cleanup")
        clean(m, ids, true);
    else if (op == "Decimate") {
        DecimationPlan single;
        decimate(m,ids,amount,plan ? *plan : single);
    } else if (op == "Face from vertices" || op == "Merge Vertices") {
        require(pick.mode == Vertices, "Use Vertices selection.");
        QVector<Corner> pts;
        Points seen;
        auto keys = pick.items.values();
        std::sort(keys.begin(), keys.end());
        for (int k : keys) {
            auto v = m[k / 3].v[k % 3];
            if (seen.insert(v.p).second) pts << v;
        }
        if (op == "Face from vertices") {
            require(pts.size() == 3 && !Triangle{{pts[0],pts[1],pts[2]}}.normal().isNull(),
                    "Select three non-collinear vertices.");
            append(m, pts[0], pts[1], pts[2], color);
        } else {
            require(pts.size() >= 2, "Select at least two vertices.");
            V p;
            for (auto v : pts)
                p += v.p;
            for (int k : pick.corners(m, true))
                m[k / 3].v[k % 3].p = p / pts.size();
            clean(m, ids, false);
        }
    } else if (op == "Fill Hole" || op == "Bridge" || op == "Bevel") {
        require(pick.mode == Edges, "Use Edges selection.");
        if (op == "Bevel")
            bevel(m, pick, amount);
        else
            boundaries(m, pick, op == "Bridge", color);
    } else if (op == "Subdivide") {
        copyFaces(out, m, rest);
        Cuts cuts;
        auto midpoint = [&](Corner a, Corner b) {
            auto v=mix(a,b);
            v.p=cuts.emplace(Edge(a.p,b.p),(a.p+b.p)*.5f).first->second;
            return v;
        };
        // Face ordering is part of the asset key and the MCP selection API.
        for (int i=0; i<m.size(); ++i) {
            if (!ids.contains(i)) continue;
            auto &t = m[i];
            auto a = t.v[0], b = t.v[1], c = t.v[2], x = midpoint(a,b), y = midpoint(b,c), z = midpoint(c,a);
            for (auto tri : {Triangle{{a, x, z}}, Triangle{{x, b, y}}, Triangle{{z, y, c}}, Triangle{{x, y, z}}}) {
                tri.color = t.color;
                tri.wire = t.wire;
                out << tri;
            }
        }
        conform(out,cuts);
        m = out;
    } else if (op == "Extrude" || op == "Inset") {
        require(amount != 0, "Enter an amount.");
        require(flatRegion(m, ids), "Select a flat region with consistent winding.");
        const bool inset = op == "Inset";
        const auto links = adjacency(m, ids);
        // Each edge-connected patch needs its own centre and safe inset radius.
        // Discover the patch before moving any of its original corners.
        auto remaining = ids;
        for (int seed = 0; seed < m.size() && !remaining.isEmpty(); ++seed) {
            if (!remaining.remove(seed)) continue;
            QList<int> patch{seed}, boundary;
            for (int i = 0; i < patch.size(); ++i)
                for (int j = 0; j < 3; ++j) {
                    const int k = patch[i] * 3 + j;
                    const auto &uses = links.at(edge(m, k));
                    require(uses.size() <= 2, "Select a region without non-manifold edges.");
                    if (uses.size() == 1) boundary.append(k);
                    for (int other : uses)
                        if (remaining.remove(other / 3)) patch.append(other / 3);
                }
            require(!boundary.isEmpty(), "Select a region with a boundary.");
            const V n = m[seed].normal();
            V center;
            float radius = 1e20f;
            if (inset) {
                // Averaging boundary points stays in the plane even for tilted triangles.
                const V origin = m[seed].v[0].p;
                for (int k : boundary) center += m[k / 3].v[k % 3].p - origin;
                center = origin + center / boundary.size();
                for (int k : boundary) {
                    const auto &t = m[k / 3];
                    const V a = t.v[k % 3].p, side = t.v[(k + 1) % 3].p - a;
                    // A centre outside any directed boundary would fold the rim.
                    radius = qMin(radius, V::dotProduct(n, V::crossProduct(side, center - a)) / side.length());
                }
                require(amount > 0 && amount < radius, "Use a smaller positive inset or select a simpler region.");
            }
            auto moved = [&](Corner v) {
                v.p += inset ? (center - v.p) * (amount / radius) : n * amount;
                return v;
            };
            for (int k : boundary) {
                auto t = m[k / 3];
                auto a = t.v[k % 3], b = t.v[(k + 1) % 3], c = moved(b), d = moved(a);
                a.uv = {0, 1};
                b.uv = {1, 1};
                c.uv = {1, 0};
                d.uv = {0, 0};
                quad(m, a, b, c, d, t.color);
            }
            for (int i : patch)
                for (auto &v : m[i].v)
                    v = moved(v);
        }
        repairPairs(m);
        return;
    } else
        require(false, "Unknown operation.");
    require(m.size() <= 2048, "Operation exceeds 2,048 triangles.");
    repairPairs(m);
    pick.items.clear();
}
} // namespace author
