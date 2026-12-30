#include "asset_uv.hpp"
#include <QJsonArray>
#include <QtMath>
#include <algorithm>
#include <map>
#include <tuple>

namespace author {
UVReport inspectUVs(const Mesh &mesh) {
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
    UVReport report;
    struct Face { int index; float left, right, top, bottom; };
    QVector<Face> faces;
    faces.reserve(mesh.size());
    for (int i = 0; i < mesh.size(); ++i) {
        const auto &t = mesh[i];
        UV lo = t.v[0].uv, hi = lo;
        for (auto &v : t.v)
            for (int j = 0; j < 2; ++j) {
                lo[j] = qMin(lo[j], v.uv[j]);
                hi[j] = qMax(hi[j], v.uv[j]);
            }
        if (lo.x() < -1e-6 || lo.y() < -1e-6 || hi.x() > 1.000001 || hi.y() > 1.000001)
            report.outside << i;
        if (qAbs(side(t.v[0].uv, t.v[1].uv, t.v[2].uv)) <= 1e-12)
            report.collapsed << i;
        else
            faces.append(Face{i, lo.x(), hi.x(), lo.y(), hi.y()});
    }
    // Sweep in U. Only test faces whose open intervals intersect on both axes.
    std::stable_sort(faces.begin(), faces.end(), [](const Face &a, const Face &b) { return a.left < b.left; });
    for (int i = 0; i < faces.size(); ++i) {
        const auto &a = faces.at(i);
        for (int j = i + 1; j < faces.size(); ++j) {
            const auto &b = faces.at(j);
            if (b.left >= a.right) break;
            if (a.bottom <= b.top || b.bottom <= a.top) continue;
            if (!separated(mesh[a.index], mesh[b.index]) && !separated(mesh[b.index], mesh[a.index])) {
                report.overlap = {a.index, b.index};
                return report;
            }
        }
    }
    return report;
}

QString UVReport::summary() const {
    QStringList issues;
    if (!collapsed.isEmpty()) issues << QString("%1 collapsed").arg(collapsed.size());
    if (!outside.isEmpty()) issues << QString("%1 outside image").arg(outside.size());
    if (!overlap.isEmpty())
        issues << QString("overlap on faces %1 and %2 (normal for Box)").arg(overlap.first()).arg(overlap.last());
    return issues.isEmpty() ? "UV check passed." : "UV check · " + issues.join(" · ");
}
QJsonObject UVReport::json() const {
    auto indices = [](const QList<int> &list) {
        QJsonArray result;
        for (int i : list) result.append(i);
        return result;
    };
    return {{"collapsed", indices(collapsed)}, {"outside", indices(outside)}, {"overlap", indices(overlap)}};
}
QString checkUVs(const Mesh &mesh) {
    return mesh.isEmpty() ? "Create a mesh first." : inspectUVs(mesh).summary();
}
void ensureMapping(Document &doc) {
    if (doc.mesh.isEmpty() || doc.mapped) return;
    Pick all;
    all.all(doc.mesh);
    project(doc.mesh, all.items);
    doc.mapped = true;
}

namespace {
int nextCorner(int k) { return k / 3 * 3 + (k + 1) % 3; }
const Corner &corner(const Mesh &mesh, int k) { return mesh[k / 3].v[k % 3]; }
using Point = std::tuple<float, float, float>;
Point point(V p) { return {p.x(), p.y(), p.z()}; }
// Only join manifold edges. Coincident UVs on unrelated geometry must stay separate.
QVector<int> neighbours(const Mesh &mesh) {
    std::map<std::pair<Point, Point>, int> edges;
    QVector<int> result(mesh.size() * 3, -1);
    for (int k = 0; k < result.size(); ++k) {
        auto a = point(corner(mesh, k).p), b = point(corner(mesh, nextCorner(k)).p);
        if (a == b) continue;
        if (b < a) std::swap(a, b);
        auto [it, added] = edges.emplace(std::make_pair(a, b), k);
        if (added) continue;
        const int other = it->second;
        if (result[other] == -1) {
            result[other] = k;
            result[k] = other;
        } else if (result[other] >= 0) {
            result[result.at(other)] = -1;
            result[other] = -2;
        }
    }
    return result;
}
int opposite(const Mesh &mesh, int k, int edge) {
    return corner(mesh, k).p == corner(mesh, edge).p ? edge : nextCorner(edge);
}
int direction(const Triangle &t) {
    const auto n = t.normal();
    int axis = 0;
    for (int j = 1; j < 3; ++j)
        if (qAbs(n[j]) > qAbs(n[axis])) axis = j;
    return axis * 2 + (n[axis] < 0);
}
QSet<int> chart(const Mesh &mesh, int seed, const QVector<int> &links, QSet<int> &remaining,
                const QSet<int> &seams, bool unwrap) {
    QSet<int> group{seed};
    QList<int> pending{seed};
    remaining.remove(seed);
    const int normal = direction(mesh[seed]);
    while (!pending.isEmpty()) {
        const int face = pending.takeLast();
        for (int j = 0; j < 3; ++j) {
            const int k = 3 * face + j, other = links[k];
            if (other < 0 || !remaining.contains(other / 3) || seams.contains(k) || seams.contains(other)) continue;
            auto joined = [&](int id) { return corner(mesh, id).uv == corner(mesh, opposite(mesh, id, other)).uv; };
            const bool connected = unwrap ? direction(mesh[other / 3]) == normal : joined(k) && joined(nextCorner(k));
            if (!connected) continue;
            remaining.remove(other / 3);
            group.insert(other / 3);
            pending << other / 3;
        }
    }
    return group;
}
void layout(Mesh &mesh, QSet<int> faces, const UVEdit &edit) {
    const bool unwrap = edit.action == UVAction::Unwrap;
    const auto links = neighbours(mesh);
    QList<QSet<int>> groups;
    for (int i = 0; i < mesh.size(); ++i)
        if (faces.contains(i)) groups.append(chart(mesh, i, links, faces, edit.seams, unwrap));
    // Give each chart a padded cell, keeping the aspect ratio within the cell.
    const int columns = qCeil(std::sqrt(double(groups.size())));
    const float cell = 1.f / columns;
    for (int i = 0; i < groups.size(); ++i) {
        const auto &group = groups.at(i);
        const int axis = direction(mesh.at(*group.begin())) / 2;
        UV lo(1e30f, 1e30f), hi = -lo;
        for (int face : group)
            for (auto &v : mesh[face].v) {
                if (unwrap) v.uv = {v.p[axis == 0 ? 2 : 0], -v.p[axis == 1 ? 2 : 1]};
                for (int j = 0; j < 2; ++j) {
                    lo[j] = qMin(lo[j], v.uv[j]);
                    hi[j] = qMax(hi[j], v.uv[j]);
                }
            }
        const float span = qMax(hi.x() - lo.x(), hi.y() - lo.y());
        require(span > 0, "Collapsed UV island. Try Unwrap UVs first.");
        const UV center = UV(i % columns + .5f, i / columns + .5f) * cell;
        for (int face : group)
            for (auto &v : mesh[face].v)
                v.uv = center + (v.uv - (lo + hi) * .5f) * (.94f * cell / span);
    }
}
} // namespace

QSet<int> uvIsland(const Mesh &mesh, int face, const QSet<int> &seams) {
    require(face >= 0 && face < mesh.size(), "Unknown UV face.");
    Pick all;
    all.all(mesh);
    return chart(mesh, face, neighbours(mesh), all.items, seams, false);
}

bool applyUVEdit(Document &doc, Pick pick, const UVEdit &edit) {
    require(!doc.mesh.isEmpty(), "Create a mesh first.");
    const auto op = edit.action;
    const auto count = doc.mesh.size();
    for (int id : pick.items)
        require(id >= 0 && id < (pick.mode >= Edges ? count * 3 : count), "Invalid UV selection.");
    for (int id : edit.pins)
        require(id >= 0 && id < count * 3 && doc.mapped, "Pin a valid corner on a mapped model.");
    for (int id : edit.seams)
        require(id >= 0 && id < count * 3, "Invalid UV seam.");
    if (pick.items.isEmpty()) {
        require(op != UVAction::Stitch, "Select a UV edge to stitch.");
        pick = {Triangles, {}};
        pick.all(doc.mesh);
    }
    const auto faces = pick.faces(doc.mesh);
    require(!faces.isEmpty(), "Choose valid UV faces.");
    if (op == UVAction::ClearTint) {
        bool changed = false;
        for (int i : faces)
            if (doc.mesh.at(i).color != 0xffff) {
                doc.mesh[i].color = 0xffff;
                changed = true;
            }
        return changed;
    }
    Document draft = doc;
    ensureMapping(draft);
    auto &mesh = draft.mesh;
    const auto ids = pick.corners(mesh, false);
    if (op == UVAction::Bake) {
        colorsFromTexture(mesh, draft.texture);
        draft.texture = {};
    } else if (op == UVAction::Project) {
        require(edit.axis >= -1 && edit.axis <= 2, "Choose -1 for automatic projection or axis 0–2.");
        project(mesh, faces, edit.axis);
    } else if (op == UVAction::Unwrap || op == UVAction::Pack) {
        layout(mesh, faces, edit);
    } else if (op == UVAction::Stitch) {
        require(pick.mode == Edges && pick.items.size() == 1, "Select one UV edge to stitch.");
        require(doc.mapped, "Project UVs before stitching an edge.");
        const int k = *pick.items.begin(), other = neighbours(mesh).at(k);
        require(!edit.pins.contains(k) && !edit.pins.contains(nextCorner(k)), "Clear pins on this edge before stitching.");
        require(other >= 0, "Stitch needs exactly two faces sharing the selected edge.");
        for (int id : {k, nextCorner(k)})
            mesh[id / 3].v[id % 3].uv = corner(mesh, opposite(mesh, id, other)).uv;
    } else if (op == UVAction::Snap) {
        const QSize size = draft.texture.isNull() ? edit.resolution : draft.texture.size();
        require(size == QSize(64,64) || size == QSize(128,64) || size == QSize(128,128), "Invalid texture size.");
        for (int id : ids) {
            auto &uv = mesh[id / 3].v[id % 3].uv;
            uv = {std::round(uv.x() * size.width()) / size.width(), std::round(uv.y() * size.height()) / size.height()};
        }
    } else {
        require(qAbs(edit.u) <= 100 && qAbs(edit.v) <= 100 && edit.scale >= .001 && edit.scale <= 100 &&
                qAbs(edit.degrees) <= 360, "Invalid UV transform. Check Move, Scale and Rotate.");
        const double a = qDegreesToRadians(std::remainder(edit.degrees, 360.));
        if (edit.scale != 1 || a != 0 || edit.u || edit.v) {
            double x = 0, y = 0;
            for (int id : ids) {
                x += corner(mesh, id).uv.x();
                y += corner(mesh, id).uv.y();
            }
            const UV center(x / ids.size(), y / ids.size());
            const double c = std::cos(a), s = std::sin(a);
            for (int id : ids) {
                auto &uv = mesh[id / 3].v[id % 3].uv;
                const UV p = (uv - center) * edit.scale;
                if (a == 0 && edit.scale == 1) uv += UV(edit.u, edit.v);
                else uv = center + UV(c * p.x() - s * p.y() + edit.u, s * p.x() + c * p.y() + edit.v);
            }
        }
    }
    for (int id : edit.pins)
        mesh[id / 3].v[id % 3].uv = corner(doc.mesh, id).uv;
    bool changed = op == UVAction::Bake || draft.mapped != doc.mapped;
    for (int i : faces)
        for (int j = 0; j < 3; ++j) {
            const auto uv = mesh.at(i).v[j].uv;
            require(qAbs(uv.x()) <= 1e6f && qAbs(uv.y()) <= 1e6f,
                    "UV transform cancelled. Reduce Scale or Move to keep coordinates within ±1,000,000.");
            changed |= uv != doc.mesh.at(i).v[j].uv;
        }
    if (changed) doc = std::move(draft);
    return changed;
}
} // namespace author
