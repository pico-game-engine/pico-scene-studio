#include "uv_tools.hpp"
#include <QBitArray>
#include <QtMath>
#include <QPainter>
#include <QTransform>
#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <numeric>
#include <queue>

namespace author::uv {
namespace {
int next(int i) {
    return i / 3 * 3 + (i + 1) % 3;
}
const Corner &at(const Mesh &m, int i) {
    return m.at(i / 3).v[i % 3];
}
UV &coord(Mesh &m, int i) {
    return m[i / 3].v[i % 3].uv;
}
UV dimensions(QSize size) {
    return {float(size.width()), float(size.height())};
}
double cross(UV a, UV b) {
    return double(a.x()) * b.y() - double(a.y()) * b.x();
}
double area(const Triangle &t) {
    return cross(t.v[1].uv - t.v[0].uv, t.v[2].uv - t.v[0].uv);
}
bool near(UV a, UV b) {
    return (a - b).lengthSquared() < 1e-12f;
}
void check(const std::atomic_bool *stop) {
    if (stop && stop->load())
        throw QString("Cancelled");
}
struct Union {
    QVector<int> parent;
    Union(int n) : parent(n) { std::iota(parent.begin(), parent.end(), 0); }
    int find(int i) {
        while (i != parent[i]) {
            parent[i] = parent[parent[i]];
            i = parent[i];
        }
        return i;
    }
    bool join(int a, int b) {
        a = find(a);
        b = find(b);
        if (a == b)
            return false;
        parent[std::max(a, b)] = std::min(a, b);
        return true;
    }
};
using Point = std::array<float, 3>;
Point point(V v) {
    return {v.x(), v.y(), v.z()};
}
Set range(int n) {
    Set all;
    for (int i = 0; i < n; ++i)
        all.insert(i);
    return all;
}
Set read(const QJsonObject &o, QString key, int n) {
    Set s;
    if (!o.contains(key))
        return s;
    require(o[key].isArray(), key + " must be an array.");
    for (auto x : o[key].toArray()) {
        int i = x.toInt(-1);
        require(i >= 0 && i < n, "Invalid " + key + " index.");
        s.insert(i);
    }
    return s;
}
} // namespace
Layout::Layout(const Document &d, bool infer) {
    const auto &m = d.mesh;
    const int n = m.size() * 3;
    opposite.fill(-1, n);
    Union corners(n), faces(m.size());
    std::map<std::pair<Point, Point>, QVector<int>> uses;
    for (int i = 0; i < n; i++) {
        auto a = point(at(m, i).p), b = point(at(m, next(i)).p);
        if (b < a)
            std::swap(a, b);
        uses[{a, b}].append(i);
        if (m[i / 3].normal().isNull())
            bad.insert(i / 3);
    }
    for (const auto &[e, list] : uses) {
        if (list.size() == 1) {
            boundary.insert(list.front());
            continue;
        }
        int a = list.front(), b = list.back();
        if (list.size() != 2 || at(m, a).p != at(m, next(b)).p || at(m, next(next(a))).p == at(m, next(next(b))).p) {
            for (int i : list)
                bad.insert(i / 3);
            continue;
        }
        opposite[a] = b;
        opposite[b] = a;
        bool split = d.marks.seams.contains(a) || d.marks.seams.contains(b);
        if (infer && d.mapped)
            split |= !near(at(m, a).uv, at(m, next(b)).uv) || !near(at(m, b).uv, at(m, next(a)).uv);
        if (split) {
            seams << a << b;
            continue;
        }
        corners.join(a, next(b));
        corners.join(next(a), b);
        faces.join(a / 3, b / 3);
    }
    for (int i = 0; i < n; i++)
        vertex << corners.find(i);
    QHash<int, int> indices;
    for (int i = 0; i < m.size(); i++) {
        const int root = faces.find(i);
        if (!indices.contains(root)) {
            indices.insert(root, charts.size());
            charts.append(Chart{});
        }
        island << indices[root];
        charts[island.last()] << i;
    }
}
Set Layout::connected(Set subset) const {
    Set out, seen;
    for (int i : subset)
        if (i >= 0 && i < island.size() && !seen.contains(island[i])) {
            seen << island[i];
            for (int j : charts[island[i]])
                out << j;
        }
    return out;
}
Set Layout::path(const Mesh &m, int from, int to, bool loop) const {
    if (from < 0 || to < 0 || from >= opposite.size() || to >= opposite.size())
        return {};
    std::map<Point, QVector<int>> nodes;
    for (int i = 0; i < opposite.size(); i++) {
        if (opposite[i] >= 0 && opposite[i] < i)
            continue;
        if (m[i / 3].mate >= 0 && opposite[i] >= 0 && opposite[i] / 3 == m[i / 3].mate)
            continue;
        nodes[point(at(m, i).p)] << i;
        nodes[point(at(m, next(i)).p)] << i;
    }
    auto other = [&](int i, V p) { return at(m, i).p == p ? at(m, next(i)).p : at(m, i).p; };
    if (loop) {
        Set result{from};
        for (int start : {from, next(from)}) {
            V a = at(m, start).p, b = other(from, a);
            for (;;) {
                int best = -1;
                float value = .35f;
                for (int e : nodes[point(b)]) {
                    if (result.contains(e) || result.contains(opposite[e]))
                        continue;
                    float score = V::dotProduct((b - a).normalized(), (other(e, b) - b).normalized());
                    if (score > value) {
                        best = e;
                        value = score;
                    }
                }
                if (best < 0)
                    break;
                result << best;
                auto c = other(best, b);
                a = b;
                b = c;
                if (b == at(m, start).p)
                    break;
            }
        }
        return result;
    }
    using Step = std::pair<double, Point>;
    std::priority_queue<Step, std::vector<Step>, std::greater<Step>> queue;
    std::map<Point, Step> prev;
    std::map<Point, int> via;
    for (int i : {from, next(from)}) {
        auto p = point(at(m, i).p);
        prev[p] = {0, p};
        queue.push({0, p});
    }
    while (!queue.empty()) {
        auto [cost, p] = queue.top();
        queue.pop();
        if (cost != prev[p].first)
            continue;
        if (p == point(at(m, to).p) || p == point(at(m, next(to)).p)) {
            Set result{from, to};
            while (via.count(p)) {
                result << via[p];
                p = prev[p].second;
            }
            return result;
        }
        for (int i : nodes[p]) {
            V a(p[0], p[1], p[2]), b = other(i, a);
            auto q = point(b);
            double bend =
                via.count(p) ? 1 - V::dotProduct((a - other(via[p], a)).normalized(), (b - a).normalized()) : 0;
            double sharp = opposite[i] < 0 ? 1 : 1 - V::dotProduct(m[i / 3].normal(), m[opposite[i] / 3].normal());
            double weight = cost + (a - b).length() * (1 + .35 * bend - .2 * sharp);
            if (!prev.count(q) || weight < prev[q].first) {
                prev[q] = {weight, p};
                via[q] = i;
                queue.push({weight, q});
            }
        }
    }
    return {};
}
QJsonArray ids(Set s) {
    auto l = s.values();
    std::sort(l.begin(), l.end());
    QJsonArray out;
    for (int i : l)
        out.append(i);
    return out;
}
namespace {
bool separates(const Triangle &a, const Triangle &b) {
    for (int i = 0; i < 3; i++) {
        UV p = a.v[i].uv, q = a.v[(i + 1) % 3].uv;
        const double sign = area(a) > 0 ? 1 : -1;
        if (std::none_of(std::begin(b.v), std::end(b.v),
                         [&](Corner v) { return sign * cross(q - p, v.uv - p) > 1e-12; }))
            return true;
    }
    return false;
}
struct Bounds {
    UV lo{1e30f, 1e30f}, hi{-1e30f, -1e30f};
    void add(UV p) {
        for (int j = 0; j < 2; j++) {
            lo[j] = qMin(lo[j], p[j]);
            hi[j] = qMax(hi[j], p[j]);
        }
    }
    UV span() const { return hi - lo; }
    UV center() const { return (lo + hi) * .5; }
};
template <class F> void raster(const Triangle &t, QSize size, F sample) {
    auto scale = dimensions(size);
    UV a = t.v[0].uv * scale, b = t.v[1].uv * scale, c = t.v[2].uv * scale;
    double div = cross(b - a, c - a);
    if (qAbs(div) < 1e-10)
        return;
    Bounds r;
    r.add(a);
    r.add(b);
    r.add(c);
    for (int y = qMax(0, int(r.lo.y())); y < qMin(size.height(), int(r.hi.y()) + 1); y++)
        for (int x = qMax(0, int(r.lo.x())); x < qMin(size.width(), int(r.hi.x()) + 1); x++) {
            UV p(x + .5, y + .5);
            double u = cross(p - a, c - a) / div, v = cross(b - a, p - a) / div;
            if (u >= -1e-6 && v >= -1e-6 && u + v <= 1.000001 && !sample(x, y, u, v))
                return;
        }
}
} // namespace
Report inspect(const Document &d, QSize size) {
    Report r;
    const auto &m = d.mesh;
    Layout l(d, true);
    r.bad = l.bad;
    if (!d.mapped)
        return r;
    QVector<double> signs(l.charts.size());
    for (int i = 0; i < m.size(); ++i)
        signs[l.island[i]] += area(m[i]);
    struct Entry {
        int index;
        Bounds bounds;
    };
    QVector<Entry> entries;
    for (int i = 0; i < m.size(); i++) {
        const auto &t = m[i];
        Bounds b;
        double minRatio = 1e30, maxRatio = 0;
        for (int j = 0; j < 3; j++) {
            auto &a = t.v[j], &v = t.v[(j + 1) % 3];
            b.add(a.uv);
            double ratio = ((v.uv - a.uv) * dimensions(size)).length() / qMax(1e-15f, (v.p - a.p).length());
            minRatio = qMin(minRatio, ratio);
            maxRatio = qMax(maxRatio, ratio);
        }
        r.stretch << maxRatio / qMax(1e-12, minRatio);
        if (b.lo.x() < -1e-6 || b.lo.y() < -1e-6 || b.hi.x() > 1.000001 || b.hi.y() > 1.000001)
            r.outside << i;
        double a = area(t);
        if (qAbs(a) <= 1e-12) {
            r.collapsed << i;
            continue;
        }
        if (a * signs[l.island[i]] < 0)
            r.flipped << i;
        bool sampled = false;
        raster(t, size, [&](int, int, double, double) {
            sampled = true;
            return false;
        });
        if (!sampled && !r.outside.contains(i))
            r.tiny << i;
        entries.append({i, b});
        r.coverage += qAbs(a) * .5;
    }
    std::sort(entries.begin(), entries.end(), [](auto a, auto b) { return a.bounds.lo.x() < b.bounds.lo.x(); });
    for (int i = 0; i < entries.size(); i++) {
        auto a = entries[i];
        for (int j = i + 1; j < entries.size(); j++) {
            auto b = entries[j];
            if (b.bounds.lo.x() >= a.bounds.hi.x())
                break;
            if (a.bounds.lo.y() >= b.bounds.hi.y() || b.bounds.lo.y() >= a.bounds.hi.y())
                continue;
            if (d.marks.stacked.contains(a.index) && d.marks.stacked.contains(b.index) &&
                l.island[a.index] != l.island[b.index] && near(m[a.index].v[0].uv, m[b.index].v[0].uv) &&
                near(m[a.index].v[1].uv, m[b.index].v[1].uv) && near(m[a.index].v[2].uv, m[b.index].v[2].uv))
                continue;
            if (r.pairs.size() >= 256 && r.overlap.contains(a.index) && r.overlap.contains(b.index))
                continue;
            if (separates(m[a.index], m[b.index]) || separates(m[b.index], m[a.index]))
                continue;
            r.overlap << a.index << b.index;
            if (r.pairs.size() < 256)
                r.pairs.append(QJsonArray{a.index, b.index});
        }
    }
    return r;
}
QString Report::summary() const {
    QStringList out;
    auto add = [&](const Set &s, QString name) {
        if (!s.isEmpty())
            out << QString::number(s.size()) + " " + name;
    };
    add(bad, "invalid mesh");
    add(collapsed, "collapsed");
    add(overlap, "overlapping");
    add(flipped, "flipped");
    add(outside, "outside");
    add(tiny, "subpixel");
    return out.isEmpty() ? "UV check passed." : out.join(" · ");
}
QJsonObject describe(const Document &d, QSize size) {
    Layout l(d, true);
    auto r = inspect(d, size);
    QJsonArray charts, uvs, stretch;
    for (auto &c : l.charts)
        charts.append(ids(Set(c.begin(), c.end())));
    for (auto &t : d.mesh) {
        QJsonArray a;
        for (auto &v : t.v)
            a.append(QJsonArray{v.uv.x(), v.uv.y()});
        uvs.append(a);
    }
    for (auto x : r.stretch)
        stretch.append(x);
    return {{"mapped", d.mapped},
            {"seams", ids(d.marks.seams)},
            {"boundaries", ids(l.seams | l.boundary)},
            {"pins", ids(d.marks.pins)},
            {"locked", ids(d.marks.locked)},
            {"stacked", ids(d.marks.stacked)},
            {"detail", ids(d.marks.detail)},
            {"islands", charts},
            {"uv", uvs},
            {"stretch", stretch},
            {"overlapPairs", r.pairs},
            {"overlap", ids(r.overlap)},
            {"collapsed", ids(r.collapsed)},
            {"outside", ids(r.outside)},
            {"flipped", ids(r.flipped)},
            {"tiny", ids(r.tiny)},
            {"invalid", ids(r.bad)},
            {"area", r.coverage},
            {"width", size.width()},
            {"height", size.height()}};
}
namespace {
void mark(Document &d, const Layout &l, int edge, bool value) {
    int other = l.opposite[edge];
    if (other < 0)
        return;
    for (int k : {edge, other})
        if (value)
            d.marks.seams.insert(k);
        else
            d.marks.seams.remove(k);
}
// A spanning forest of uncut joins opens a closed shell. Keep paired triangles
// and coplanar fans intact, then prefer joins with the smallest dihedral angle.
void suggest(Document &d, const Set &faces, bool sharp) {
    const Layout l(d);
    auto &m = d.mesh;
    Union tree(m.size());
    QVector<std::pair<double, int>> edges;
    for (int i = 0; i < l.opposite.size(); i++) {
        int j = l.opposite[i];
        if (j < i || l.seams.contains(i) || !faces.contains(i / 3) || !faces.contains(j / 3))
            continue;
        float cosine = V::dotProduct(m[i / 3].normal(), m[j / 3].normal());
        if (cosine > .99999f || m[i / 3].mate == j / 3) {
            tree.join(i / 3, j / 3);
            continue;
        }
        if (sharp && cosine < .6f) {
            mark(d, l, i, true);
            continue;
        }
        edges.append({-cosine, i});
    }
    std::sort(edges.begin(), edges.end());
    for (auto [score, i] : edges)
        if (!tree.join(i / 3, l.opposite[i] / 3))
            mark(d, l, i, true);
}
struct Basis {
    double x, y, length;
    Basis(const Triangle &t) {
        V a = t.v[1].p - t.v[0].p, b = t.v[2].p - t.v[0].p;
        length = a.length();
        require(length > 1e-12, "Zero length edge. Check the mesh.");
        x = V::dotProduct(a, b) / length;
        y = V::crossProduct(a, b).length() / length;
        require(y > 1e-12, "Collapsed geometry. Check the mesh.");
    }
};
// Exact hinge unfolding. A repeated vertex with inconsistent placement
// indicates intrinsic curvature, which needs a least-squares solve.
bool rigid(Mesh &m, const Layout &l, const Chart &chart) {
    QVector<int> pending{chart.front()};
    Set done;
    QHash<int, UV> pos;
    while (!pending.isEmpty()) {
        int f = pending.takeFirst();
        if (done.contains(f))
            continue;
        int k = 3 * f;
        auto &t = m[f];
        if (done.isEmpty()) {
            pos[l.vertex[k]] = {};
            pos[l.vertex[k + 1]] = {(t.v[1].p - t.v[0].p).length(), 0};
        }
        for (int j = 0; j < 3; j++, k++) {
            int b = next(k), c = next(b);
            if (!pos.contains(l.vertex[k]) || !pos.contains(l.vertex[b]))
                continue;
            auto p = pos[l.vertex[k]], q = pos[l.vertex[b]], u = (q - p).normalized();
            auto e = at(m, b).p - at(m, k).p, h = at(m, c).p - at(m, k).p;
            auto v = p + u * V::dotProduct(h, e.normalized()) +
                     UV(-u.y(), u.x()) * V::crossProduct(e.normalized(), h).length();
            if (pos.contains(l.vertex[c]) && (pos[l.vertex[c]] - v).length() > 1e-5 * e.length())
                return false;
            pos[l.vertex[c]] = v;
            break;
        }
        if (k == 3 * f + 3)
            return false;
        done << f;
        for (int j = 3 * f; j < 3 * f + 3; j++) {
            int b = l.opposite[j];
            if (b >= 0 && !l.seams.contains(j) && !done.contains(b / 3))
                pending << b / 3;
        }
    }
    if (done.size() != chart.size())
        return false;
    for (int f : chart)
        for (int j = 0; j < 3; j++)
            m[f].v[j].uv = pos[l.vertex[3 * f + j]];
    return true;
}
// Two Cauchy-Riemann residuals per face in its local orthonormal basis.
// Apply A^T A without materializing a dense 2V by 2V matrix.
void conformal(Document &d, const Layout &l, const Chart &chart, QSize size, bool relax, const std::atomic_bool *stop) {
    using Vec = QVector<double>;
    struct Row {
        int k[6];
        double w[6];
    };
    QVector<Row> rows;
    QMap<int, int> index;
    Set boundary, fixed;
    auto &m = d.mesh;
    for (int f : chart)
        for (int j = 3 * f; j < 3 * f + 3; j++) {
            int key = l.vertex[j];
            if (!index.contains(key))
                index.insert(key, 2 * index.size());
            if (l.opposite[j] < 0 || l.seams.contains(j))
                boundary << key << l.vertex[next(j)];
            if (d.marks.pins.contains(j))
                fixed << key;
        }
    require(boundary.size() >= 2, "Closed island. Mark a seam loop or use Suggest Seams.");
    const int n = 2 * index.size();
    Vec x(n), diag(n), rhs(n);
    auto scale = dimensions(size);
    for (auto k : index.keys()) {
        auto uv = at(m, k).uv * scale;
        int a = index[k];
        x[a] = uv.x();
        x[a + 1] = uv.y();
    }
    if (fixed.isEmpty()) {
        int first = *std::min_element(boundary.begin(), boundary.end());
        fixed << first;
        if (!relax) {
            x[index[first]] = 0;
            x[index[first] + 1] = 0;
        }
    }
    if (fixed.size() == 1) {
        int a = *fixed.begin(), b = -1;
        float best = 0;
        for (int k : boundary) {
            auto dist = (at(m, a).p - at(m, k).p).length();
            if (dist > best || (dist == best && k < b)) {
                best = dist;
                b = k;
            }
        }
        require(b >= 0 && best > 0, "Use two distinct anchors.");
        fixed << b;
        if (!relax) {
            x[index[b]] = x[index[a]] + best;
            x[index[b] + 1] = x[index[a] + 1];
        }
    }
    for (int f : chart) {
        Basis b(m[f]);
        int i = index[l.vertex[3 * f]], j = index[l.vertex[3 * f + 1]], k = index[l.vertex[3 * f + 2]];
        double s = 1 / std::sqrt(b.length * b.y);
        double h = b.y * s, a = b.x * s, len = b.length * s;
        rows.append(Row{{i, j, k, i + 1, j + 1, k + 1}, {-h, h, 0, len - a, a, -len}});
        rows.append(Row{{i, j, k, i + 1, j + 1, k + 1}, {a - len, -a, len, -h, h, 0}});
    }
    for (const auto &row : rows)
        for (int j = 0; j < 6; j++)
            diag[row.k[j]] += row.w[j] * row.w[j];
    auto apply = [&](const Vec &in, Vec &out) {
        out.fill(0);
        for (auto &row : rows) {
            double v = 0;
            for (int j = 0; j < 6; j++)
                v += in[row.k[j]] * row.w[j];
            for (int j = 0; j < 6; j++)
                out[row.k[j]] += row.w[j] * v;
        }
        for (int k : fixed)
            out[index[k]] = out[index[k] + 1] = 0;
    };
    auto dot = [](const Vec &a, const Vec &b) { return std::inner_product(a.begin(), a.end(), b.begin(), 0.); };
    apply(x, rhs);
    Vec p(n), v(n), z(n);
    for (int i = 0; i < n; ++i) {
        rhs[i] = -rhs[i];
        p[i] = rhs[i] / qMax(1e-18, diag[i]);
    }
    double rz = dot(rhs, p), initial = rz;
    for (int iter = 0; iter < qMin(1800, 2 * n) && rz > 1e-17 * initial; iter++) {
        check(stop);
        apply(p, v);
        double den = dot(p, v);
        if (den < 1e-30)
            break;
        double alpha = rz / den;
        for (int i = 0; i < n; i++) {
            x[i] += alpha * p[i];
            rhs[i] -= alpha * v[i];
            z[i] = rhs[i] / qMax(1e-18, diag[i]);
        }
        double value = dot(rhs, z);
        for (int i = 0; i < n; i++)
            p[i] = z[i] + value / rz * p[i];
        rz = value;
    }
    for (int f : chart)
        for (int j = 3 * f; j < 3 * f + 3; j++) {
            int k = index[l.vertex[j]];
            UV v(x[k], x[k + 1]);
            require(std::isfinite(v.x()) && std::isfinite(v.y()), "Cannot flatten this island. Add a cut.");
            coord(m, j) = v / scale;
        }
}
struct Piece {
    Chart faces;
    Bounds box;
    float density = 1;
};
void pack(Document &d, const Set &scope, QSize size, int gap, const std::atomic_bool *stop) {
    const Layout l(d, true);
    auto pixels = dimensions(size);
    QVector<Piece> pieces;
    Set reserved;
    // A stack consists of coincident matching charts. Other stacks must be
    // independently placeable, and a lock on one member protects the group.
    std::map<std::vector<float>, int> stacks;
    QVector<Chart> groups;
    for (const auto &chart : l.charts) {
        std::vector<float> key;
        if (std::all_of(chart.begin(), chart.end(), [&](int f) { return d.marks.stacked.contains(f); })) {
            for (int f : chart)
                for (const auto &corner : d.mesh.at(f).v) {
                    key.push_back(corner.uv.x());
                    key.push_back(corner.uv.y());
                }
            auto [it, first] = stacks.emplace(std::move(key), int(groups.size()));
            if (!first) {
                groups[it->second] += chart;
                continue;
            }
        }
        groups.append(chart);
    }
    for (const auto &group : groups) {
        bool move = true;
        for (int f : group) {
            move &= scope.contains(f) && !d.marks.locked.contains(f);
            for (int j = 0; j < 3; j++)
                move &= !d.marks.pins.contains(3 * f + j);
        }
        if (move)
            pieces.append({group});
        else
            for (int f : group)
                reserved << f;
    }
    require(!pieces.isEmpty(), "No movable islands. Check locks, pins and selection.");
    double high = 1e12;
    for (auto &piece : pieces) {
        double world = 0, mapped = 0;
        for (int f : piece.faces) {
            const auto &t = d.mesh.at(f);
            for (auto &v : t.v)
                piece.box.add(v.uv * pixels);
            world += V::crossProduct(t.v[1].p - t.v[0].p, t.v[2].p - t.v[0].p).length();
            mapped += qAbs(area(t)) * size.width() * size.height();
        }
        require(mapped > 1e-15 && world > 0, "Collapsed island. Unwrap it before packing.");
        piece.density = std::sqrt(world / mapped) * (d.marks.detail.contains(piece.faces.first()) ? 1.5 : 1);
        auto span = piece.box.span() * piece.density;
        high = qMin(high, double(qMax(size.width(), size.height())) / qMax(span.x(), span.y()));
    }
    std::stable_sort(pieces.begin(), pieces.end(), [](auto &a, auto &b) {
        return a.box.span().length() * a.density > b.box.span().length() * b.density;
    });
    const int W = size.width(), H = size.height();
    // Conservative row spans in physical pixels. Preserve locked regions.
    using Interval = QPair<int, int>;
    QVector<QVector<Interval>> initial(H);
    auto occupy = [&](auto &rows, int y, int x0, int x1) {
        for (int i = qMax(0, y - gap); i <= qMin(H - 1, y + gap); ++i)
            rows[i].append({x0 - gap, x1 + gap});
    };
    for (int f : reserved) {
        Bounds b;
        for (auto &v : d.mesh.at(f).v)
            b.add(v.uv * pixels);
        for (int y = qMax(0, int(b.lo.y())); y < qMin(H, int(ceil(b.hi.y()))); y++)
            occupy(initial, y, floor(b.lo.x()), ceil(b.hi.x()));
    }
    Mesh best;
    double low = 0;
    for (int attempt = 0; attempt < 15; attempt++) {
        check(stop);
        double scale = (high + low) * .5;
        auto rows = initial;
        auto out = d.mesh;
        bool fit = true;
        for (auto &piece : pieces) {
            check(stop);
            bool placed = false;
            for (int rotation = 0; rotation < 2 && !placed; rotation++) {
                UV extent = piece.box.span() * (scale * piece.density);
                int width = qMax(1, int(ceil(rotation ? extent.y() : extent.x())));
                int height = qMax(1, int(ceil(rotation ? extent.x() : extent.y())));
                if (width + 2 * gap > W || height + 2 * gap > H)
                    continue;
                auto local = [&](UV p) {
                    auto v = (p * pixels - piece.box.lo) * (scale * piece.density);
                    return rotation ? UV(extent.y() - v.y(), v.x()) : v;
                };
                QVector<Interval> mask(height, {width, 0});
                for (int f : piece.faces) {
                    auto &t = d.mesh.at(f);
                    for (int i = 0; i < 3; i++) {
                        auto a = local(t.v[i].uv), b = local(t.v[(i + 1) % 3].uv);
                        if (a.y() > b.y())
                            std::swap(a, b);
                        for (int y = qMax(0, int(a.y())); y < height && y <= b.y(); ++y) {
                            for (int end : {y, y + 1}) {
                                double u = b.y() == a.y() ? end - y : qBound(0., (end - a.y()) / (b.y() - a.y()), 1.);
                                double x = a.x() + (b.x() - a.x()) * u;
                                mask[y].first = qMin(mask[y].first, int(floor(x)));
                                mask[y].second = qMax(mask[y].second, int(ceil(x)));
                            }
                        }
                    }
                }
                for (int y = gap; y + height <= H - gap && !placed; ++y) {
                    for (int x = gap; x + width <= W - gap; ++x) {
                        int jump = x;
                        for (int r = 0; r < height && jump == x; ++r) {
                            auto [a, b] = mask[r];
                            if (b <= a)
                                continue;
                            for (auto [l, h] : rows[y + r])
                                if (x + a < h && x + b > l)
                                    jump = qMax(jump, h - a);
                        }
                        if (jump > x) {
                            x = jump - 1;
                            continue;
                        }
                        for (int r = 0; r < height; ++r)
                            if (mask[r].second > mask[r].first)
                                occupy(rows, y + r, x + mask[r].first, x + mask[r].second);
                        for (int f : piece.faces)
                            for (auto &v : out[f].v)
                                v.uv = (UV(x, y) + local(v.uv)) / pixels;
                        placed = true;
                        break;
                    }
                }
            }
            if (!placed) {
                fit = false;
                break;
            }
        }
        if (fit) {
            low = scale;
            best = out;
        } else
            high = scale;
    }
    require(!best.isEmpty(), "No space for these islands. Reduce the margin, release locks or use a larger texture.");
    d.mesh = best;
}
void paintTransfer(const Document &from, Document &d, QSize size, Set faces, bool pad) {
    require(!from.texture.isNull() && from.mapped, "A painted map is required.");
    QImage out = from.texture;
    QBitArray used(size.width() * size.height());
    for (int f = 0; f < d.mesh.size(); ++f) {
        const auto &t = from.mesh.at(f);
        raster(d.mesh.at(f), size, [&](int x, int y, double u, double v) {
            UV src = t.v[0].uv * (1 - u - v) + t.v[1].uv * u + t.v[2].uv * v;
            if (faces.contains(f))
                out.setPixel(x, y,
                             from.texture.pixel(qBound(0, int(src.x() * size.width()), size.width() - 1),
                                                qBound(0, int(src.y() * size.height()), size.height() - 1)));
            used.setBit(y * size.width() + x);
            return true;
        });
    }
    if (pad)
        for (int y = 0; y < size.height(); ++y)
            for (int x = 0; x < size.width(); ++x)
                if (!used.testBit(y * size.width() + x)) {
                    for (auto delta : {QPoint(1, 0), QPoint(-1, 0), QPoint(0, 1), QPoint(0, -1)}) {
                        auto p = QPoint(x, y) + delta;
                        if (out.valid(p) && used.testBit(p.y() * size.width() + p.x())) {
                            out.setPixel(x, y, out.pixel(p));
                            break;
                        }
                    }
                }
    d.texture = out;
}
void operate(Document &d, const QJsonObject &o, QSize size, const std::atomic_bool *stop, int retries = 3) {
    auto &m = d.mesh;
    const int n = m.size();
    require(n > 0 && n <= 2048, "Create a mesh first.");
    require(size == QSize(64, 64) || size == QSize(128, 64) || size == QSize(128, 128),
            "Choose 64 × 64, 128 × 64 or 128 × 128.");
    const auto op = o["op"].toString();
    require(commands().contains(op), "Unknown UV operation.");
    const auto all = range(n);
    auto faces = read(o, "faces", n), edges = read(o, "edges", n * 3), corners = read(o, "corners", n * 3);
    if (o["whole"].toBool())
        faces = all;
    auto pixels = dimensions(size);
    const int gap = o["margin"].toInt(1);
    require(gap >= 0 && gap <= 16, "Margin must be 0–16 pixels.");
    check(stop);
    Layout topology(d);
    if (op == "check")
        return;
    if (op == "inferSeams") {
        require(d.mapped, "Map the mesh first.");
        auto copy = d;
        copy.marks.seams.clear();
        d.marks.seams = Layout(copy, true).seams;
        return;
    }
    if (op == "seamPath" || op == "seamLoop") {
        const int from = o["from"].toInt(-1), to = op == "seamLoop" ? from : o["to"].toInt(-1);
        edges = topology.path(m, from, to, op == "seamLoop");
        require(!edges.isEmpty(), "Choose two connected edges or a loop start.");
        for (int i : edges)
            mark(d, topology, i, !o["erase"].toBool());
        return;
    }
    if (op == "markSeam" || op == "clearSeam" || op == "stitch") {
        require(!edges.isEmpty(), "Select edges first.");
        for (int i : edges) {
            int b = topology.opposite[i];
            if (op == "stitch") {
                require(d.mapped && b >= 0, "Stitch requires corresponding sides of a mesh edge.");
                Layout l(d, true);
                for (auto pair : {std::pair{i, next(b)}, std::pair{next(i), b}}) {
                    auto a = l.vertex[pair.first], c = l.vertex[pair.second];
                    UV p = (at(m, a).uv + at(m, c).uv) * .5;
                    for (int j = 0; j < 3 * n; ++j)
                        if (l.vertex[j] == a || l.vertex[j] == c) {
                            require(!d.marks.pins.contains(j) || near(at(m, j).uv, p),
                                    "Unpin the edge before stitching.");
                            coord(m, j) = p;
                        }
                }
            }
            mark(d, topology, i, op == "markSeam");
        }
        return;
    }
    if (op == "suggestSeams") {
        require(!faces.isEmpty(), "Select faces or choose Whole mesh.");
        suggest(d, faces, o["sharp"].toBool());
        return;
    }
    if (op == "project") {
        int axis = o["axis"].toInt(-1);
        require(axis >= -1 && axis <= 2, "Choose Box or a planar axis.");
        require(!faces.isEmpty(), "Choose a projection scope.");
        require(d.mapped || faces == all, "Project the whole mesh before editing a subset.");
        d.marks.stacked.subtract(faces);
        project(m, faces, axis);
        d.mapped = true;
        return;
    }
    for (int k : corners)
        faces << k / 3;
    if (op == "unwrap" || op == "autoUnwrap") {
        require(!faces.isEmpty(), "Choose Whole mesh or select faces.");
        require((topology.bad & faces).isEmpty(),
                "Non-manifold, reversed or flat faces. Choose Repair Mesh and review the preview.");
        if (!d.mapped && faces != all)
            throw QString("Unwrap the whole mesh before editing a subset.");
        for (int i = 0; i < 3 * n; ++i)
            if (topology.opposite[i] >= 0 && faces.contains(i / 3) != faces.contains(topology.opposite[i] / 3)) {
                require(o["cutBoundary"].toBool() || topology.seams.contains(i),
                        "Selection crosses an uncut join. Include linked faces or cut the selection boundary.");
                mark(d, topology, i, true);
            }
        if (op == "autoUnwrap")
            suggest(d, faces, o["sharp"].toBool());
        Layout cut(d);
        Set movable, updated;
        for (auto &chart : cut.charts) {
            check(stop);
            if (!faces.contains(chart.first()))
                continue;
            bool pinned = false, locked = false, opened = false;
            for (int f : chart) {
                locked |= d.marks.locked.contains(f);
                for (int j = 3 * f; j < 3 * f + 3; j++) {
                    pinned |= d.marks.pins.contains(j);
                    opened |= cut.seams.contains(j) || cut.boundary.contains(j);
                }
            }
            if (locked)
                continue;
            for (int f : chart)
                updated << f;
            require(opened, "Closed surface. Mark seams or use Auto Unwrap.");
            if (!pinned && rigid(m, cut, chart)) {
                for (int f : chart)
                    for (auto &v : m[f].v)
                        v.uv /= pixels;
            } else
                conformal(d, cut, chart, size, pinned, stop);
            for (int f : chart)
                if (!pinned)
                    movable << f;
        }
        d.mapped = true;
        d.marks.stacked.subtract(updated);
        if (!movable.isEmpty())
            pack(d, movable, size, gap, stop);
        auto report = inspect(d, size);
        // Open only the offending movable faces on a failed automatic layout.
        // Leave manual cuts and pinned charts alone and bound the extra work.
        if (retries > 0 && op=="autoUnwrap" && o["sharp"].toBool() && !(report.overlap & movable).isEmpty()) {
            const auto count=d.marks.seams.size();
            for(int f:report.overlap & movable)
                for(int k=3*f;k<3*f+3;k++)
                    if(cut.opposite[k]>=0 && movable.contains(cut.opposite[k]/3))mark(d,cut,k,true);
            if(count!=d.marks.seams.size()) {
                operate(d,o,size,stop,retries - 1);
                return;
            }
        }
        require(((report.collapsed | report.outside | report.flipped | report.overlap) & faces).isEmpty(),
                "Cannot unfold this cut pattern. Add a seam or try Sharp edges. " + report.summary());
        return;
    }
    require(d.mapped, "Choose Unwrap or Project UVs first.");
    Layout l(d, true);
    if (corners.isEmpty())
        for (int f : faces)
            for (int j = 0; j < 3; j++)
                corners << 3 * f + j;
    require(!corners.isEmpty(), "Select UVs first.");
    if (op == "pin" || op == "unpin") {
        Set vertices;
        for (int k : corners)
            vertices << l.vertex[k];
        for (int i = 0; i < 3 * n; i++)
            if (vertices.contains(l.vertex[i])) {
                if (op == "pin")
                    d.marks.pins << i;
                else
                    d.marks.pins.remove(i);
            }
        return;
    }
    if (op == "lock" || op == "unlock" || op == "detail" || op == "normalDensity" || op == "unstack") {
        Set full = l.connected(faces);
        if (op == "lock")
            d.marks.locked.unite(full);
        if (op == "unlock")
            d.marks.locked.subtract(full);
        if (op == "detail")
            d.marks.detail.unite(full);
        if (op == "normalDensity")
            d.marks.detail.subtract(full);
        if (op == "unstack") {
            d.marks.stacked.subtract(full);
            pack(d, full, size, gap, stop);
        }
        return;
    }
    if (op == "pack") {
        pack(d, l.connected(faces), size, gap, stop);
        return;
    }
    if (op == "pad") {
        require(faces == all, "Padding affects the whole image.");
        return;
    }
    if (op == "relax") {
        const auto pinned = d.marks.pins;
        const auto scope = l.connected(faces);
        for (int f : scope)
            for (int j = f * 3; j < f * 3 + 3; ++j)
                if (!corners.contains(j))
                    d.marks.pins << j;
        for (auto &chart : l.charts) {
            if (!scope.contains(chart.first()))
                continue;
            conformal(d, l, chart, size, true, stop);
        }
        d.marks.pins = pinned;
        auto r = inspect(d, size);
        require(((r.collapsed | r.flipped | r.overlap | r.outside) & faces).isEmpty(),
                "Relax would invalidate the map. Add pins or seams.");
        return;
    }
    if (op == "stack" || op == "copy") {
        QVector<int> chosen;
        for (int i = 0; i < l.charts.size(); ++i)
            for (int f : l.charts[i])
                if (faces.contains(f)) {
                    chosen << i;
                    break;
                }
        require(chosen.size() >= 2, "Select at least two matching islands.");
        auto src = l.charts[chosen.first()];
        for (int idx : chosen) {
            auto target = l.charts[idx];
            require(src.size() == target.size(), "Choose matching island topology.");
            UV delta;
            if (op == "copy")
                delta = at(m, 3 * target.first()).uv - at(m, 3 * src.first()).uv;
            QHash<int, int> match, inverse;
            for (int j = 0; j < src.size(); ++j)
                for (int k = 0; k < 3; k++) {
                    int a = 3 * src[j] + k, b = 3 * target[j] + k;
                    int u = l.vertex[a], v = l.vertex[b];
                    require(match.value(u, v) == v && inverse.value(v, u) == u, "Island connectivity differs.");
                    match.insert(u, v);
                    inverse.insert(v, u);
                    coord(m, b) = at(m, a).uv + delta;
                }
        }
        if (op == "stack")
            d.marks.stacked.unite(l.connected(faces));
        return;
    }
    if (op == "split") {
        for (int i = 0; i < 3 * n; i++)
            if (faces.contains(i / 3) && l.opposite[i] >= 0 && !faces.contains(l.opposite[i] / 3))
                mark(d, l, i, true);
        return;
    }
    Bounds bounds;
    for (int i : corners)
        bounds.add(at(m, i).uv * pixels);
    auto pivot = bounds.center();
    const auto mode = o["pivot"].toString();
    if (mode == "cursor")
        pivot = UV(o["u"].toDouble(.5), o["v"].toDouble(.5)) * pixels;
    QHash<int, Bounds> per;
    if (mode == "island")
        for (int i : corners)
            per[l.island[i / 3]].add(at(m, i).uv * pixels);
    if (op == "straighten") {
        Set vertices;
        UV mean;
        for (int k : corners)
            vertices << l.vertex[k];
        require(vertices.size() >= 3, "Select at least three UV vertices.");
        for (int k : vertices)
            mean += at(m, k).uv * pixels;
        mean /= vertices.size();
        double xx = 0, xy = 0, yy = 0;
        for (int k : vertices) {
            auto v = at(m, k).uv * pixels - mean;
            xx += v.x() * v.x();
            xy += v.x() * v.y();
            yy += v.y() * v.y();
        }
        const double angle = .5 * std::atan2(2 * xy, xx - yy);
        const UV axis(std::cos(angle), std::sin(angle));
        for (int k : corners) {
            const auto v = at(m, k).uv * pixels - mean;
            coord(m, k) = (mean + axis * UV::dotProduct(v, axis)) / pixels;
        }
        return;
    }
    const double radians = qDegreesToRadians(o["degrees"].toDouble());
    const double co = cos(radians), si = sin(radians);
    const double sx = o["sx"].toDouble(1), sy = o["sy"].toDouble(1);
    require(std::abs(sx) > 1e-8 && std::abs(sy) > 1e-8, "Use a non-zero scale.");
    if (op == "transform" && sx == 1 && sy == 1 && std::remainder(o["degrees"].toDouble(), 360.) == 0 &&
        !o["snap"].toBool() && !o["dx"].toDouble() && !o["dy"].toDouble())
        return;
    for (int i : corners) {
        UV p = at(m, i).uv * pixels;
        const auto c = mode == "island" ? per[l.island[i / 3]].center() : pivot;
        if (op == "alignU")
            p.setX(c.x());
        else if (op == "alignV")
            p.setY(c.y());
        else if (op == "snap")
            p = UV(round(p.x()), round(p.y()));
        else {
            auto q = p - c;
            p = c + UV(q.x() * sx * co - q.y() * sy * si, q.x() * sx * si + q.y() * sy * co) +
                UV(o["dx"].toDouble(), o["dy"].toDouble());
            if (o["snap"].toBool())
                p = UV(round(p.x()), round(p.y()));
        }
        coord(m, i) = p / pixels;
    }
}
} // namespace
QStringList commands() {
    return {"check",    "inferSeams", "markSeam",      "clearSeam", "suggestSeams", "autoUnwrap", "unwrap",
            "pack",     "pin",        "unpin",         "lock",      "unlock",       "stack",      "unstack",
            "copy",     "detail",     "normalDensity", "split",     "stitch",       "relax",      "project",
            "seamPath", "seamLoop",   "straighten",    "alignU",    "alignV",       "snap",       "transform",
            "pad"};
}
bool equal(const Document &a, const Document &b) {
    if (a.mapped != b.mapped || a.mesh.size() != b.mesh.size() || a.texture != b.texture)
        return false;
    auto &x = a.marks, &y = b.marks;
    if (x.seams != y.seams || x.pins != y.pins || x.locked != y.locked || x.stacked != y.stacked ||
        x.detail != y.detail)
        return false;
    for (int i = 0; i < a.mesh.size(); ++i)
        for (int k = 0; k < 3; ++k)
            if (a.mesh[i].v[k].uv != b.mesh[i].v[k].uv || a.mesh[i].v[k].p != b.mesh[i].v[k].p)
                return false;
    return true;
}
void execute(Document &d, const QJsonObject o, QSize size, const std::atomic_bool *stop) {
    auto next = d;
    if (!d.texture.isNull())
        size = d.texture.size();
    require(o["width"].toInt(size.width()) == size.width() && o["height"].toInt(size.height()) == size.height(),
            "Keep the existing texture dimensions.");
    for (auto key : {"dx", "dy", "sx", "sy", "degrees", "margin", "axis", "u", "v"})
        require(!o.contains(key) || o[key].isDouble(), "UV controls require numeric values.");
    for (auto key : {"width", "height", "margin", "axis", "from", "to"})
        require(!o.contains(key) || o[key].toInt(INT_MIN) != INT_MIN,
                "Use integer UV dimensions, indices, margin and projection axis.");
    require(!o.contains("pivot") || QStringList{"center", "island", "cursor"}.contains(o["pivot"].toString()),
            "Unknown UV pivot.");
    require(!o["whole"].toBool() || (!o.contains("faces") && !o.contains("corners") && !o.contains("edges")),
            "Choose whole or a selection.");
    require(int(o.contains("faces")) + int(o.contains("corners")) + int(o.contains("edges")) <= 1,
            "Choose faces, corners or edges.");
    for (auto key : {"whole", "transfer", "sharp", "snap", "cutBoundary", "erase"})
        require(!o.contains(key) || o[key].isBool(), "UV toggles require boolean values.");
    operate(next, o, size, stop);
    for (const auto &t : std::as_const(next.mesh))
        for (auto &v : t.v)
            require(qAbs(v.uv.x()) <= 1e6f && qAbs(v.uv.y()) <= 1e6f, "UV transform cancelled. Reduce scale or move.");
    if (o["transfer"].toBool() || o["op"] == "pad") {
        Set changed;
        for (int i = 0; i < next.mesh.size(); i++)
            for (int j = 0; j < 3; j++)
                if (at(next.mesh, 3 * i + j).uv != at(d.mesh, 3 * i + j).uv)
                    changed << i;
        if (!changed.isEmpty() || o["op"] == "pad")
            paintTransfer(d, next, size, changed, o["op"] == "pad");
    }
    check(stop);
    d = std::move(next);
}
QImage outline(const Document &d, QSize size) {
    QImage img(size, QImage::Format_ARGB32);
    img.fill(Qt::transparent);
    QPainter p(&img);
    p.setPen(Qt::white);
    for (auto &t : d.mesh) {
        QPolygonF poly;
        for (auto &v : t.v)
            poly << QPointF(v.uv.x() * (size.width() - 1), v.uv.y() * (size.height() - 1));
        p.drawPolygon(poly);
    }
    return img;
}
} // namespace author::uv
