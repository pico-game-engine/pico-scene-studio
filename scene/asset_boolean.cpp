#include "asset_document.hpp"
#include <algorithm>
#include <memory>

namespace author {
namespace {
// Partition convex polygons against oriented face planes. Keep material seams by
// interpolating UVs independently on each side of an edge.
struct Polygon {
    QVector<Corner> vertices;
    V normal;
    quint16 color;
    quint8 wire;
    void reverse() {
        std::reverse(vertices.begin(), vertices.end());
        normal = -normal;
    }
};
using Polys = QVector<Polygon>;
struct Tree {
    V normal, point;
    Polys faces;
    std::unique_ptr<Tree> front, back;
    int &budget;
    const float tolerance;
    Tree(int &remaining, float epsilon) : budget(remaining), tolerance(epsilon) {}
    void split(const Polygon &poly, Polys &same, Polys &opposite, Polys &above, Polys &below) const {
        auto &v = poly.vertices;
        QVector<float> distances;
        bool pos = false, neg = false;
        float nearest = tolerance, farthest = -tolerance;
        for (auto &c : v) {
            float d = V::dotProduct(normal, c.p - point);
            nearest = qMin(nearest, d);
            farthest = qMax(farthest, d);
            if (qAbs(d) < tolerance) d = 0;
            distances << d;
            pos |= d > 0;
            neg |= d < 0;
        }
        if (!neg && !pos) {
            // Small fragments from curved cuts can straddle the tolerance band.
            // Reject distinct parallel surfaces, not round-off along a shared edge.
            const float alignment = V::dotProduct(normal, poly.normal);
            if (qAbs(alignment) > .999999f && (nearest > 0 || farthest < 0))
                require(farthest - nearest >= qMin(qAbs(nearest), qAbs(farthest)),
                        "Faces are too close for a reliable Boolean. Increase their separation.");
            (alignment > 0 ? same : opposite) << poly;
            return;
        }
        if (!neg) {
            above << poly;
            return;
        }
        if (!pos) {
            below << poly;
            return;
        }
        require(--budget > 0, "Boolean too complex. Simplify the operands.");
        Polygon a = poly, b = poly;
        a.vertices.clear();
        b.vertices.clear();
        for (int i = 0; i < v.size(); i++) {
            int j = (i + 1) % v.size();
            float x = distances[i], y = distances[j];
            if (x >= 0) a.vertices << v[i];
            if (x <= 0) b.vertices << v[i];
            if (x * y < 0) {
                float t = x / (x - y);
                Corner c{v[i].p + (v[j].p - v[i].p) * t, v[i].uv + (v[j].uv - v[i].uv) * t};
                a.vertices << c;
                b.vertices << c;
            }
        }
        above << a;
        below << b;
    }
    void insert(const Polys &input, int depth = 0) {
        if (input.isEmpty()) return;
        require(depth < 512, "Boolean too deep. Simplify the operands.");
        if (faces.isEmpty()) {
            normal = input.first().normal;
            point = input.first().vertices.first().p;
        }
        Polys a, b;
        for (auto &p : input)
            split(p, faces, faces, a, b);
        auto add = [&](std::unique_ptr<Tree> &node, Polys &pieces) {
            if (pieces.isEmpty()) return;
            if (!node) node = std::make_unique<Tree>(budget, tolerance);
            node->insert(pieces, depth + 1);
        };
        add(front, a);
        add(back, b);
    }
    void invert() {
        for (auto &f : faces)
            f.reverse();
        normal = -normal;
        if (front) front->invert();
        if (back) back->invert();
        front.swap(back);
    }
    Polys outside(const Polys &input) const {
        Polys a, b;
        for (auto &p : input)
            split(p, a, b, a, b);
        if (front && !a.isEmpty()) a = front->outside(a);
        if (back && !b.isEmpty()) a += back->outside(b);
        return a;
    }
    void trim(const Tree &other) {
        faces = other.outside(faces);
        if (front) front->trim(other);
        if (back) back->trim(other);
    }
    Polys gather() const {
        auto pieces = faces;
        if (front) pieces += front->gather();
        if (back) pieces += back->gather();
        return pieces;
    }
};
// Inspect each operand independently. A reversed shell still pairs every edge,
// but represents the complement of the intended solid to the clipping tree.
float operand(const Mesh &mesh, Polys &polys) {
    require(!mesh.isEmpty(), "Select one closed solid. The remaining faces form the second solid.");
    const auto report = inspectMesh(mesh);
    require(report.closed(), "Each operand must be a closed solid. Check Mesh diagnostics and Recalculate normals.");
    V low = mesh.first().v[0].p, high = low;
    for (const auto &f : mesh) {
        polys.append(Polygon{{f.v[0], f.v[1], f.v[2]}, f.normal(), f.color, f.wire});
        for (const auto &v : f.v)
            for (int i = 0; i < 3; ++i) {
                low[i] = qMin(low[i], v.p[i]);
                high[i] = qMax(high[i], v.p[i]);
            }
    }
    const auto extent = high - low;
    return std::max({extent.x(), extent.y(), extent.z()});
}
} // namespace
Mesh booleanMesh(const Mesh &mesh, const QSet<int> &selected, const QString &op) {
    Mesh selectedMesh, remainder;
    for (int i = 0; i < mesh.size(); ++i)
        (selected.contains(i) ? selectedMesh : remainder).append(mesh[i]);
    Polys left, right;
    // Keep clipping and welding at the same precision, relative to the smaller solid.
    const float scale = qMin(operand(selectedMesh, left), operand(remainder, right));
    const float tolerance = qMin(1e-5f, scale * 1e-6f);
    int budget = 32768;
    Tree a(budget, tolerance), b(budget, tolerance);
    a.insert(left);
    b.insert(right);
    // Difference is the complement of the union of the complement of A with B.
    if (op != "Union") a.invert();
    if (op == "Intersection") {
        b.trim(a);
        b.invert();
        a.trim(b);
        b.trim(a);
    } else {
        a.trim(b);
        b.trim(a);
        b.invert();
        b.trim(a);
        b.invert();
    }
    auto result = a.gather() + b.gather();
    Mesh out;
    for (auto &p : result) {
        if (op != "Union") p.reverse();
        for (int j = 2; j < p.vertices.size(); j++) {
            Triangle t{{p.vertices[0], p.vertices[j - 1], p.vertices[j]}, p.color, p.wire};
            if (!t.normal().isNull()) out << t;
        }
    }
    require(!out.isEmpty(), "The boolean result is empty.");
    stitchSolid(out, tolerance);
    return out;
}
} // namespace author
