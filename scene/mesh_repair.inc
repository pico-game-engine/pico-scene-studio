// Geometry is stored as triangle corners. Equal positions identify a shared
// vertex even after export, so copying an index alone cannot separate sheets.
namespace {
struct Fans {
    QVector<int> parent;
    explicit Fans(int count) : parent(count) {
        for (int i = 0; i < count; ++i)
            parent[i] = i;
    }
    int root(int i) {
        while (i != parent[i]) {
            parent[i] = parent[parent[i]];
            i = parent[i];
        }
        return i;
    }
    void join(int a, int b) {
        a = root(a);
        b = root(b);
        parent[qMax(a, b)] = qMin(a, b);
    }
    void link(const Mesh &m, int a, int b) {
        int an = a / 3 * 3 + (a + 1) % 3, bn = b / 3 * 3 + (b + 1) % 3;
        if (m[a / 3].v[a % 3].p != m[b / 3].v[b % 3].p)
            std::swap(b, bn);
        join(a, b);
        join(an, bn);
    }
};

QSet<int> disconnectedFans(const Mesh &m, const Links &links) {
    Fans fans(3 * m.size());
    for (const auto &[e, uses] : links)
        for (int j = 1; j < uses.size(); j++)
            fans.link(m, uses.first(), uses[j]);
    // Report one representative corner per disconnected vertex.
    std::map<V, int, Less> first;
    QSet<int> bad;
    for (int k = 0; k < fans.parent.size(); k++) {
        auto [it, inserted] = first.emplace(m[k / 3].v[k % 3].p, k);
        if (!inserted && fans.root(k) != fans.root(it->second))
            bad << it->second;
    }
    return bad;
}

using FaceKey = std::array<int, 3>;
FaceKey faceKey(const Triangle &t, std::map<V, int, Less> &vertices) {
    FaceKey ids;
    for (int j = 0; j < 3; j++)
        ids[j] = vertices.emplace(t.v[j].p, int(vertices.size())).first->second;
    std::sort(ids.begin(), ids.end());
    return ids;
}

// Two closed parts may each have a cap at the join, triangulated across
// opposite diagonals. Only remove opposed planar quads with the same four
// perimeter edges and precisely two exterior neighbors on every side.
QSet<int> internalQuads(const Mesh &m, const Links &links) {
    std::map<std::vector<Edge>, int> caps;
    QSet<int> remove;
    for (int i = 0; i < m.size(); i++) {
        const int j = m[i].mate;
        if (j <= i || j >= m.size() || m[j].mate != i || !share(m[i], m[j]) ||
            V::dotProduct(m[i].normal(), m[j].normal()) < .99999f)
            continue;
        std::vector<Edge> rim;
        for (int f : {i, j})
            for (int k = 0; k < 3; k++) {
                const auto e = edge(m, 3 * f + k);
                auto it = links.find(e);
                if (it == links.end() || it->second.size() != 4)
                    continue;
                if (std::none_of(it->second.begin(), it->second.end(),
                                 [&](int a) { return a / 3 == (f == i ? j : i); }))
                    rim.push_back(e);
            }
        if (rim.size() != 4)
            continue;
        std::sort(rim.begin(), rim.end());
        auto [it, inserted] = caps.emplace(rim, i);
        if (!inserted && V::dotProduct(m[i].normal(), m[it->second].normal()) < -.99999f) {
            remove << i << j << it->second << m[it->second].mate;
        }
    }
    return remove;
}

void separateFans(Mesh &m, RepairReport &report) {
    const auto links = adjacency(m, every(m));
    Fans fans(3 * m.size());
    for (const auto &[e, uses] : links)
        if (uses.size() == 2)
            fans.link(m, uses[0], uses[1]);

    // At a branch keep the smoothest pairs together. Prefer two triangles
    // already connected by a fan at either end of the edge.
    for (const auto &[e, uses] : links) {
        if (uses.size() < 3)
            continue;
        auto remaining = uses;
        std::sort(remaining.begin(), remaining.end());
        auto at = [&](int k, V p) { return m[k / 3].v[k % 3].p == p ? k : k / 3 * 3 + (k + 1) % 3; };
        auto score = [&](int a, int b) {
            // Prefer a continuous sheet even if one triangle needs reversing.
            float value = V::dotProduct(m[a / 3].normal(), m[b / 3].normal());
            if (m[a / 3].v[a % 3].p == m[b / 3].v[b % 3].p)
                value = -value;
            for (auto p : {e.a, e.b})
                if (fans.root(at(a, p)) == fans.root(at(b, p)))
                    value += 2;
            return value;
        };
        while (remaining.size() > 1) {
            int a = remaining.takeFirst(), best = remaining.first();
            float highest = score(a, best);
            for (int b : std::as_const(remaining)) {
                const float value = score(a, b);
                if (value > highest) {
                    best = b;
                    highest = value;
                }
            }
            // In a T junction the first triangle can itself be the branch.
            if (remaining.size() == 2 && score(remaining[0], remaining[1]) > highest) {
                fans.link(m, remaining[0], remaining[1]);
                break;
            }
            fans.link(m, a, best);
            remaining.removeOne(best);
        }
    }
    std::map<V, std::map<int, QVector<int>>, Less> vertices;
    for (int k = 0; k < 3 * m.size(); k++)
        vertices[m[k / 3].v[k % 3].p][fans.root(k)] << k;
    Points occupied;
    for (auto &[p, groups] : vertices)
        occupied.insert(p);
    for (const auto &[p, groups] : vertices) {
        if (groups.size() == 1)
            continue;
        const auto largest = std::max_element(groups.begin(), groups.end(),
                                              [](auto &a, auto &b) { return a.second.size() < b.second.size(); });
        for (const auto &[id, corners] : groups) {
            if (id == largest->first)
                continue;
            V direction;
            float shortest = std::numeric_limits<float>::max();
            for (int k : corners) {
                for (int offset : {1, 2}) {
                    const auto delta = m[k / 3].v[(k + offset) % 3].p - p;
                    shortest = qMin(shortest, delta.length());
                    direction += delta.normalized();
                }
            }
            if (direction.lengthSquared() < 1e-10f)
                direction = m[id / 3].normal();
            direction.normalize();
            // The on-disk mesh has no independent vertex IDs. Use a small,
            // bounded inset, never a global weld or a cut through another fan.
            V q;
            for (int attempt = 1; attempt <= 8; attempt++) {
                q = p + direction * (shortest * .00001f * attempt);
                if (!occupied.count(q))
                    break;
            }
            require(!occupied.count(q), "Cannot safely separate these vertices. Move the touching parts apart.");
            occupied.insert(q);
            for (int k : corners) {
                m[k / 3].v[k % 3].p = q;
                report.separated << k;
            }
        }
    }
}

UVMarks remapMarks(const UVMarks &marks, const QVector<int> &source, const QSet<int> &flips) {
    UVMarks out;
    for (int i = 0; i < source.size(); i++) {
        int old = source[i];
        if (marks.locked.contains(old))
            out.locked << i;
        if (marks.detail.contains(old))
            out.detail << i;
        if (marks.stacked.contains(old))
            out.stacked << i;
        for (int j = 0; j < 3; j++) {
            const bool flip = flips.contains(i);
            if (marks.seams.contains(3 * old + (flip ? 2 - j : j)))
                out.seams << 3 * i + j;
            if (marks.pins.contains(3 * old + (flip ? (3 - j) % 3 : j)))
                out.pins << 3 * i + j;
        }
    }
    return out;
}
} // namespace

QString RepairReport::summary() const {
    QString text = "Whole mesh";
    if (!removed.isEmpty())
        text += QString(" · %1 faces removed").arg(removed.size());
    if (partitions)
        text += QString(" (%1 internal)").arg(partitions);
    if (backfaces)
        text += QString(" · Check both sides, %1 backfaces removed").arg(backfaces);
    if (!flipped.isEmpty())
        text += QString(" · %1 flipped").arg(flipped.size());
    if (!separated.isEmpty())
        text += QString(" · %1 corners moved slightly apart").arg(separated.size());
    text += QString(" · %1 open edges").arg(after.boundary.size());
    return text;
}
QJsonObject RepairReport::json() const {
    return {{"before", before.json()},     {"after", after.json()},           {"removed", uv::ids(removed)},
            {"flipped", uv::ids(flipped)}, {"separated", uv::ids(separated)}, {"internalFaces", partitions},
            {"backfaces", backfaces}};
}

RepairReport repairMesh(Document &doc) {
    const auto &m = doc.mesh;
    require(!m.isEmpty(), "Create a mesh first.");
    require(!doc.clip.active(), "Repair a static copy before adding parts or poses.");
    require(doc.generator.isEmpty(), "Choose Bake to Mesh before repairing a generated asset.");
    RepairReport report;
    report.before = inspectMesh(m);
    report.removed = report.before.degenerate;
    auto internal = internalQuads(m, adjacency(m, every(m) - report.removed));
    report.partitions = internal.size();
    report.removed.unite(internal);
    std::map<FaceKey, int> first;
    std::map<V, int, Less> vertices;
    QVector<int> source;
    for (int i = 0; i < m.size(); i++) {
        if (report.removed.contains(i))
            continue;
        auto [it, inserted] = first.emplace(faceKey(m[i], vertices), i);
        if (inserted)
            source << i;
        else {
            if (V::dotProduct(m[i].normal(), m[it->second].normal()) < 0)
                ++report.backfaces;
            report.removed << i;
        }
    }
    require(!source.isEmpty(), "Cannot repair a mesh with no usable triangles.");
    Mesh result;
    copyFaces(result, m, every(m) - report.removed);
    separateFans(result, report);
    for (int i = 0; i < result.size(); i++)
        require(V::dotProduct(result[i].normal(), m[source[i]].normal()) > 0,
                "Separation would collapse a face. Move the touching parts apart.");
    auto topology = inspectMesh(result);
    require(topology.nonManifold.isEmpty() && topology.splitVertices.isEmpty(),
            "Ambiguous junction. Separate the intersecting parts or delete the extra faces, then retry.");
    report.flipped = topology.inverted;
    for (int i : report.flipped) {
        result[i].flip();
        const bool b = report.separated.remove(3 * i + 1), c = report.separated.remove(3 * i + 2);
        if (b)
            report.separated << 3 * i + 2;
        if (c)
            report.separated << 3 * i + 1;
    }
    repairPairs(result);
    report.after = inspectMesh(result);
    require(report.after.inverted.isEmpty() && report.after.degenerate.isEmpty() &&
                report.after.nonManifold.isEmpty() && report.after.splitVertices.isEmpty() &&
                report.after.duplicates.isEmpty(),
            "Repair could not resolve every junction. Check Mesh diagnostics.");
    require(!report.removed.isEmpty() || !report.flipped.isEmpty() || !report.separated.isEmpty(),
            report.after.boundary.isEmpty()
                ? "No mesh repairs needed."
                : "No mesh repairs needed. Select a boundary and use Fill Hole to close an opening.");
    doc.marks = remapMarks(doc.marks, source, report.flipped);
    doc.mesh = std::move(result);
    return report;
}
