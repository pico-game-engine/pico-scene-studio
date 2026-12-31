#include "asset_generator.hpp"
#include "play_budget.hpp"
#include <QtMath>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSet>
#include <QSettings>
#include <QQuaternion>
#include <QMatrix4x4>
#include <QColor>
#include <QRegularExpression>
#include <random>

namespace author {
namespace {
Mesh treeMesh(const QJsonObject &), rockMesh(const QJsonObject &), buildingMesh(const QJsonObject &);
Mesh familyMesh(const QJsonObject &), graphMesh(const QJsonObject &);
QJsonObject component(QString source,int parent,int index);
bool validGraph(const QJsonObject &r,QVector<Mesh> *snapshots);
void addFamilies(QVector<Generator> &list);
}
const QVector<Generator> &generators() {
    static const QVector<Generator> list = [] {
        QVector<Generator> entries{
        {"Tree", {{"shape", "Crown", 0, 0, 1, 0, {"Pine", "Rounded"}},
                  {"height", "Height", 4, .5, 50, 2},
                  {"width", "Spread", 2.4, .5, 40, 2},
                  {"trunk", "Trunk %", 12, 4, 35},
                  {"tiers", "Layers", 3, 1, 6},
                  {"variation", "Variation %", 55, 0, 100},
                  {"palette", "Foliage", 0, 0, 3, 0, {"Green", "Autumn", "Frost", "Copper"}, true, 2}},
                  "Nature", "forest pine wood foliage rounded", treeMesh},
        {"Rock", {{"width", "Width", 2, .2, 50, 2},
                  {"depth", "Depth", 1.65, .2, 50, 2},
                  {"height", "Height", 1.3, .2, 50, 2},
                  {"sides", "Sides", 8, 4, 16},
                  {"variation", "Roughness %", 70, 0, 100},
                  {"stone", "Stone", 0, 0, 2, 0, {"Granite", "Sandstone", "Slate"}, true}},
                  "Nature", "stone boulder granite sandstone slate", rockMesh},
        {"Building", {{"roof", "Roof", 0, 0, 2, 0, {"Gable", "Hip", "Flat"}},
                      {"width", "Width", 5, 1, 50, 2},
                      {"depth", "Depth", 4, 1, 50, 2},
                      {"floors", "Floors", 2, 1, 8},
                      {"storey", "Floor height", 2.5, 1, 6, 2},
                      {"windows", "Window bays", 3, 1, 6},
                      {"palette", "Walls", 0, 0, 4, 0, {"Automatic", "Brick", "Lime", "Ochre", "Blue"}, true, 2}},
                      "Buildings", "house town home roof architecture", buildingMesh}};
        addFamilies(entries);
        return entries;
    }();
    return list;
}
QJsonObject Generator::defaults(int seed) const {
    QJsonObject result{{"version", 2}, {"locks", QJsonArray{}}, {"ranges", QJsonObject{}}, {"kind", name}, {"seed", seed}, {"uv", true}};
    if (build == familyMesh || build == graphMesh) {
        result["version"] = 3;
        result["style"] = 0;
        result["colors"] = QJsonArray{};
    }
    if (build == graphMesh) result["nodes"] = QJsonArray{component("Box", 0, 1)};
    for (const auto &field : fields) result.insert(field.key, field.initial);
    return result;
}
static const Generator *checkedGenerator(const QJsonObject &r,QVector<Mesh> *snapshots) {
    // Recipes also arrive from imported projects. Unknown settings leave a usable static mesh.
    int version = r["version"].toInt();
    if ((version < 1 || version > 3) || r["seed"].toInt(-1) < 0 ||
        r["seed"].toInt() > recipeSeed.maximum || !r["uv"].isBool()) return nullptr;
    if (version >= 2 && (!r["locks"].isArray() || !r["ranges"].isObject())) return nullptr;
    for (const auto &g : generators()) {
        if (r["kind"].toString() != g.name) continue;
        QSet<QString> keys{"seed"};
        auto ranges = r["ranges"].toObject();
        int expected = version == 1 ? 4 : 6;
        if (version < 3 && (g.build == familyMesh || g.build == graphMesh)) return nullptr;
        if (version == 3) {
            expected += 2;
            int style = r["style"].toInt(-1);
            if (style < 0 || style >= generatorStyles().size() || !r["colors"].isArray()) return nullptr;
            auto custom = r["colors"].toArray();
            if (custom.size() != (style == generatorStyles().size()-1 ? 6 : 0)) return nullptr;
            static const QRegularExpression rgb("^#[a-fA-F0-9]{6}\\z");
            for (auto color : custom) if (!rgb.match(color.toString()).hasMatch()) return nullptr;
        }
        if (g.build == graphMesh) {
            ++expected;
            if (!validGraph(r,snapshots)) return nullptr;
            for (const auto &p : exposedFields(r)) {
                keys.insert(p.key);
                if (!ranges.contains(p.key)) continue;
                auto limits=ranges.take(p.key).toArray();
                if (limits.size()!=2 || !p.choices.isEmpty() || limits.at(0).toDouble()>limits.at(1).toDouble()) return nullptr;
                for (auto v:limits) if (!v.isDouble() || v.toDouble()<p.minimum || v.toDouble()>p.maximum ||
                    (!p.decimals && v.toDouble()!=qRound(v.toDouble()))) return nullptr;
            }
        }
        for (const auto &field : g.fields) {
            if (field.since > version) continue;
            ++expected;
            keys.insert(field.key);
            auto valid = [&](QJsonValue v) {
                return v.isDouble() && v.toDouble() >= field.minimum && v.toDouble() <= field.maximum &&
                       (field.decimals || v.toInt(-1) != -1);
            };
            if (!valid(r[field.key])) return nullptr;
            if (field.choices.isEmpty() && ranges.contains(field.key)) {
                auto bounds = ranges.take(field.key).toArray();
                if (bounds.size() != 2 || !valid(bounds[0]) || !valid(bounds[1]) ||
                    bounds[0].toDouble() > bounds[1].toDouble()) return nullptr;
            }
        }
        if (expected != r.size() || !ranges.isEmpty()) return nullptr;
        for (auto key : r["locks"].toArray()) if (!keys.remove(key.toString())) return nullptr;
        return &g;
    }
    return nullptr;
}

const Generator *generatorFor(const QJsonObject &r) {
    return checkedGenerator(r,nullptr);
}

QJsonObject editableRecipe(const QJsonObject &r) {
    auto g = generatorFor(r);
    require(g, "Invalid procedural asset settings.");
    if (r["version"].toInt() >= 2) return r;
    auto upgraded = g->defaults();
    for (auto i = r.begin(); i != r.end(); ++i)
        if (i.key() != "version") upgraded.insert(i.key(), i.value());
    return upgraded;
}

const QStringList &variationModes() {
    static const QStringList modes{"all", "shape", "materials", "similar"};
    return modes;
}

QVector<QJsonObject> variations(const QJsonObject &recipe, QString mode, int count, int batchSeed) {
    auto base = editableRecipe(recipe);
    require(variationModes().contains(mode) && count >= variationCount.minimum && count <= variationCount.maximum &&
            batchSeed >= variationSeed.minimum && batchSeed <= variationSeed.maximum, "Invalid variation mode, count (1–24) or batch seed (0–999999).");
    const auto fields = generatorFor(base)->fields + exposedFields(base);
    const auto locks = base["locks"].toArray();
    const auto ranges = base["ranges"].toObject();
    std::mt19937 rng(batchSeed);
    QVector<QJsonObject> results;
    // Small palettes and fixed ranges can exhaust the available combinations.
    for (int attempt = 0; attempt < count * 12 && results.size() < count; ++attempt) {
        auto r = base;
        if (mode == "all" && !locks.contains("seed")) r["seed"] = int(rng() % 1000000);
        for (const auto &f : fields) {
            if (locks.contains(f.key) || (mode == "materials" && !f.material) ||
                (mode == "shape" && f.material) || (mode == "similar" && !f.choices.isEmpty())) continue;
            const double value = fieldValue(base, f.key);
            double lo = f.minimum, hi = f.maximum;
            auto limits = ranges[f.key].toArray();
            if (!limits.isEmpty()) {
                lo = limits[0].toDouble();
                hi = limits[1].toDouble();
            } else if (f.decimals) {
                // Keep dimensions close to the authored scale even for a very large allowed domain.
                double radius = qMax(.1, qAbs(value)*.4);
                lo = qMax(lo, value - radius);
                hi = qMin(hi, value + radius);
            }
            if (mode == "similar") {
                double step = f.decimals ? qMax(.05, qAbs(value) * .12) : qMax(1., double(qRound((hi - lo) * .1)));
                lo = qBound(lo, value - step, hi);
                hi = qBound(lo, value + step, hi);
            }
            int scale = f.ticksPerUnit();
            int first = qCeil(lo * scale - 1e-8), last = qFloor(hi * scale + 1e-8);
            setField(r, f.key, first > last ? lo : (first + int(rng() % (last - first + 1))) / double(scale));
        }
        if (r != base && !results.contains(r) && generatorFor(r)) results.append(r);
    }
    return results;
}

#include "generator_graph.inc"

static const QString presetPath = "assetWorkspace/generatorPresets";
QVariantMap generatorPresets() {
    return QSettings("PicoGameEngine", "SceneStudio").value(presetPath).toMap();
}
QString saveGeneratorPreset(QString name, const QJsonObject &recipe, bool replace, bool preview) {
    if (name.trimmed().isEmpty() || name.trimmed() != name || name.contains('\n')) return "Choose a preset name.";
    if (!generatorFor(recipe)) return "Invalid generator recipe.";
    auto entries = generatorPresets();
    if (entries.contains(name) && !replace) return "This preset exists. Confirm replacement or choose another name.";
    if (!preview) {
        entries.insert(name, recipe.toVariantMap());
        QSettings settings("PicoGameEngine", "SceneStudio");
        settings.setValue(presetPath, entries);
        settings.sync();
        if (settings.status() != QSettings::NoError) return "Could not save this preset.";
    }
    return {};
}

namespace {
struct Builder {
    Mesh mesh;
    std::mt19937 rng;
    explicit Builder(int seed) : rng(seed) {}
    // Fixed conversion keeps the same sequence across standard library implementations.
    float noise() { return float(rng() >> 8) / 8388608.f - 1.f; }
    quint16 tint(QRgb color, float light) {
        auto channel = [light](int c) { return qBound(0, qRound(c * light), 255); };
        return pack565(qRgb(channel(qRed(color)), channel(qGreen(color)), channel(qBlue(color))));
    }
    void face(V a, V b, V c, quint16 color) {
        mesh.append(Triangle{{{a, {}}, {b, {}}, {c, {}}}, color});
    }
    void quad(V a, V b, V c, V d, quint16 color) {
        int i = mesh.size();
        face(a, b, c, color);
        face(a, c, d, color);
        mesh[i].mate = i + 1;
        mesh[i + 1].mate = i;
    }
    void solid(QString kind, V origin, V size, quint16 color) {
        int first = mesh.size();
        primitive(mesh, kind, 1, {}, color);
        for (int i = first; i < mesh.size(); ++i)
            for (auto &v : mesh[i].v) v.p = v.p * size + origin;
    }
    // A flat base, optional shoulder ring and a tip. Shared vertices keep each shell closed.
    void crown(V origin, V size, int sides, float roughness, QRgb color, bool rounded) {
        QVector<V> base, shoulder;
        float phase = noise() * roughness;
        auto point = [&](float angle, float radius, float height) {
            return origin + V(cos(angle) * radius, height, sin(angle) * radius) * size;
        };
        for (int i = 0; i < sides; ++i) {
            float angle = phase + 2 * M_PI * i / sides;
            base << point(angle, 1 + .23f * roughness * noise(), 0);
            if (rounded) {
                float radius = .78f + .27f * roughness * noise();
                shoulder << point(angle, radius, .70f + .26f * roughness * noise());
            }
        }
        V tip = point(phase, (rounded ? .38f : .15f) * roughness, 1);
        for (int i = 0; i < sides; ++i) {
            int j = (i + 1) % sides;
            face(origin, base[i], base[j], tint(color, .65f));
            auto shade = tint(color, .91f + .18f * roughness * noise());
            if (rounded) {
                face(base[i], shoulder[i], shoulder[j], shade);
                face(base[i], shoulder[j], base[j], tint(color, .8f + .2f * roughness * noise()));
                face(shoulder[i], tip, shoulder[j], tint(color, 1.16f + .15f * roughness * noise()));
            } else face(base[i], tip, base[j], shade);
        }
    }
    void tree(const QJsonObject &r) {
        float height = r["height"].toDouble(), width = r["width"].toDouble();
        float trunk = width * r["trunk"].toInt() / 100, variation = r["variation"].toInt() / 100.f;
        int layers = r["tiers"].toInt();
        bool round = r["shape"].toInt();
        solid("Cylinder", {}, {trunk, height * .48f, trunk}, tint(0x86502e, 1));
        for (int i = 0; i < layers; ++i) {
            float fraction = i / float(layers + 1);
            float bottom = .27f + .73f * fraction;
            float radius = width * .5f * (1 - fraction * (round ? .51f : .89f));
            const QRgb leaves[] = {round ? 0x79aa41u : 0x2d945bu, 0xe9a632, 0x9bcbce, 0xbf5336};
            QRgb green = leaves[r["palette"].toInt()];
            float light = .74f + .6f * fraction + variation * .09f * noise();
            crown({0, height * bottom, 0}, {radius, height * 1.46f / (layers + 1), radius},
                  7, variation, unpack565(tint(green, light)), round);
        }
    }
    void rock(const QJsonObject &r) {
        static constexpr QRgb stones[] = {0x89919c, 0xcc8553, 0x4b6575};
        crown({}, {float(r["width"].toDouble() / 2), float(r["height"].toDouble()),
                   float(r["depth"].toDouble() / 2)}, r["sides"].toInt(),
              r["variation"].toInt() / 100.f, stones[r["stone"].toInt()], true);
    }
    void building(const QJsonObject &r) {
        float w = r["width"].toDouble(), d = r["depth"].toDouble(), step = r["storey"].toDouble();
        int floors = r["floors"].toInt(), bays = r["windows"].toInt(), roof = r["roof"].toInt();
        float h = floors * step, rise = qMin(w * .3f, step * .7f);
        static constexpr QRgb walls[] = {0xeed6aa, 0xd8956b, 0xc3cfb0, 0xa2becd, 0xe4c6b8};
        const QRgb finishes[] = {walls[rng() % 5], 0xb35843, 0xeee7d2, 0xdeae57, 0x628bad};
        auto wall = tint(finishes[r["palette"].toInt()], 1);
        auto tile = tint(roof == 2 ? 0x536273 : 0xa44130, 1.f + .22f * noise());
        solid("Box", {}, {w, h, d}, wall);
        if (roof == 2) solid("Box", {0,h,0}, {w * 1.06f, step * .09f, d * 1.06f}, tile);
        else if (roof == 1) solid("Pyramid", {0,h,0}, {w * 1.08f, rise, d * 1.08f}, tile);
        else {
            V a(-w/2,h,-d/2), b(w/2,h,-d/2), c(w/2,h,d/2), e(-w/2,h,d/2);
            V back(0,h+rise,-d/2), front(0,h+rise,d/2);
            face(b,a,back,wall);
            face(e,c,front,wall);
            V lip(0, 0, d * .045f);
            V left = (a - back) * .10f, right = (b - back) * .10f;
            quad(a + left - lip, e + left + lip, front + lip, back - lip, tile);
            quad(c + right + lip, b + right - lip, back - lip, front + lip, tile);
        }
        for (int side = 0; side < 4; ++side) {
            V normal = side == 0 ? V(0,0,1) : side == 1 ? V(1,0,0) : side == 2 ? V(0,0,-1) : V(-1,0,0);
            V right(normal.z(), 0, -normal.x());
            float pitch = (side % 2 ? d : w) / bays;
            for (int i = 0; i < floors; ++i) {
                for (int j = 0; j < bays; ++j) {
                    bool door = !side && !i && j == bays / 2;
                    V center = normal * ((side % 2 ? w : d) * .5f + .012f)
                             + right * ((j + .5f - bays * .5f) * pitch)
                             + V(0, (i + (door ? .39f : .54f)) * step, 0);
                    V x = right * (pitch * (door ? .32f : .24f)), y(0, step * (door ? .39f : .21f), 0);
                    auto glass = noise() > .38f ? 0xffd376 : 0x30516b;
                    quad(center-x-y, center+x-y, center+x+y, center-x+y, tint(door ? 0x623929 : glass, 1));
                }
            }
        }
    }
};
#include "generator_families.inc"

Mesh treeMesh(const QJsonObject &r) {
    Builder b(r["seed"].toInt());
    b.tree(r);
    return std::move(b.mesh);
}
Mesh rockMesh(const QJsonObject &r) {
    Builder b(r["seed"].toInt());
    b.rock(r);
    return std::move(b.mesh);
}
Mesh buildingMesh(const QJsonObject &r) {
    Builder b(r["seed"].toInt());
    b.building(r);
    return std::move(b.mesh);
}
} // namespace

Document generate(const QJsonObject &r) {
    QVector<Mesh> snapshots;
    auto g = checkedGenerator(r,&snapshots);
    require(g, "Invalid procedural asset settings.");
    Document doc;
    doc.mesh = g->build==graphMesh ? buildGraph(r,std::move(snapshots)) : g->build(r);
    applyStyle(doc.mesh, r);
    doc.generator = r;
    doc.mapped = r["uv"].toBool();
    if (doc.mapped) {
        Pick all;
        all.all(doc.mesh);
        project(doc.mesh, all.items);
    }
    return doc;
}
#include "generator_output.inc"
} // namespace author
