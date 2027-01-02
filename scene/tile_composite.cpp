#include "tile_edit.hpp"
#include <QRect>
#include <QRegularExpression>
#include <QSet>

namespace {
using Obj = QJsonObject;
using Arr = QJsonArray;
QPoint xy(QJsonValue v) { return TileGame::offset(v); }
bool id(QString s) {
    static const QRegularExpression pattern(R"(\A[A-Za-z_][A-Za-z0-9_]{0,19}\z)");
    return pattern.match(s).hasMatch();
}
bool point(QJsonValue v) {
    const int x = v["x"].toInt(TileGame::maxColumns), y = v["y"].toInt(100);
    return x > -TileGame::maxColumns && x < TileGame::maxColumns && y >= -63 && y <= 63;
}
QRect box(QJsonValue v) { return {xy(v), QSize(v["w"].toInt(), v["h"].toInt())}; }
QRect rect(QString text) {
    const auto v = text.split(',');
    return {v.value(0).toInt(), v.value(1).toInt(), v.value(2).toInt(), v.value(3).toInt()};
}
QString coords(QRect b) {
    return QString("%1,%2,%3,%4").arg(b.x()).arg(b.y()).arg(b.width()).arg(b.height());
}
Obj area(QRect r) { return {{"x", r.x()}, {"y", r.y()}, {"w", r.width()}, {"h", r.height()}}; }
bool zone(QString event) { return event.startsWith("enter:") || event.startsWith("leave:"); }
int indexOf(const TileGame &game, QString name) {
    for (int i = 0; i < game.actors.size(); ++i)
        if (game.actors[i].name == name) return i;
    return -1;
}
bool referenced(const TileGame &game, QString name) {
    for (QJsonValue r : game.rules)
        if (r[0] == "signal:" + name) return true;
    return false;
}
} // namespace

QStringList TileGame::compositesAt(QPoint cell) const {
    QStringList hits;
    for (auto it = uses.begin(); it != uses.end(); ++it) {
        const auto src = spriteSource(it.key());
        const auto local = cell - xy(it.value());
        for (auto key : {"parts", "wings"})
            for (QJsonValue part : src[key].toArray())
                if (xy(part) == local && !hits.contains(it.key())) hits << it.key();
    }
    return hits;
}

bool TileGame::linkedTile(QPoint cell) const {
    for (auto it = uses.begin(); it != uses.end(); ++it)
        for (auto wing : spriteSource(it.key())["wings"].toArray())
            if (xy(it.value()) + xy(wing) == cell) return true;
    return false;
}

QString TileGame::validateComposites() const {
    if (sources.size() > 64 || uses.size() > 64) return "Use up to 64 sources and 64 placements.";
    const QRect map(0, 0, rows.first().size(), rows.size());
    for (auto it = sources.begin(); it != sources.end(); ++it) {
        const QJsonValue src = it.value();
        const auto parts = src["parts"].toArray();
        if (!src["actor"].isBool() || !id(it.key()) || parts.isEmpty() || parts.size() > 16 ||
            !src["areas"].isArray() || !src["wings"].isArray() || src["wings"].toArray().size() > 64 ||
            src["areas"].toArray().size() > 64)
            return "Choose 1–16 sprite parts and up to 64 hit areas.";
        QSet<QString> names;
        for (QJsonValue part : parts) {
            const auto name = part["name"].toString();
            static const QRegularExpression pixels(R"(\A[0-7]{64}\z)");
            if (part.toObject().size() != 4 || !point(part) || !id(name) || names.contains(name) ||
                !pixels.match(part["pixels"].toString()).hasMatch() || part["pixels"] == QString(64, '0'))
                return "Each part needs a unique name, a visible sprite and a local offset.";
            names.insert(name);
        }
        QRect flight;
        auto validBox = [](QJsonValue v) {
            return point(v) && v["w"].toInt() > 0 && v["w"].toInt() <= TileGame::maxColumns && v["h"].toInt() > 0 &&
                   v["h"].toInt() <= 64;
        };
        if (!src["flight"].isUndefined()) {
            if (!validBox(src["flight"])) return "Check the local flight rectangle.";
            flight = box(src["flight"]);
            if (!flight.contains(QPoint())) return "Check the local flight rectangle.";
            for (QJsonValue p : parts)
                if (!flight.contains(xy(p))) return "Keep every flying part in the formation.";
        }
        for (QJsonValue w : src["wings"].toArray())
            if (w.toObject().size() != 3 || !point(w) || !flight.contains(xy(w)) ||
                xy(w).y() != flight.top() || w["tile"].toInt() < 1 || w["tile"].toInt() > 8)
                return "Check foreground wing offsets.";
        names.clear();
        QSet<QString> bounds;
        for (QJsonValue a : src["areas"].toArray()) {
            auto name = a["name"].toString();
            if (a.toObject().size() != 5 || !id(name) || names.contains(name) || !validBox(a) ||
                bounds.contains(coords(box(a))) || (!flight.isEmpty() && !flight.contains(box(a))))
                return "Give each hit area a unique name and rectangle inside the formation.";
            names.insert(name);
            bounds.insert(coords(box(a)));
        }
    }
    QSet<QPoint> occupied;
    QSet<QString> zones;
    int count = 0;
    for (auto it = uses.begin(); it != uses.end(); ++it) {
        const QJsonValue use = it.value();
        auto src = spriteSource(it.key());
        auto origin = xy(use);
        int i = indexOf(*this, it.key());
        if (use["actor"] != src["actor"] || !id(it.key()) || src.isEmpty() || !point(use) ||
            !map.contains(origin) || !use["actor"].isBool() || use["actor"].toBool() != (i >= 0) ||
            (i >= 0 && (actors[i].position != origin || actors[i].behavior != "still" || actors[i].damage)))
            return "Check the source, name and starting cell of " + it.key() + ".";
        if (src.contains("flight") &&
            (!use["actor"].toBool() || !map.contains(box(src["flight"]).translated(origin))))
            return "Keep the entire flight on the map with an actor.";
        for (QJsonValue a : src["areas"].toArray()) {
            const auto target = box(a).translated(origin);
            if (!map.contains(target)) return "Keep hit areas on the map.";
            if (zones.contains(coords(target))) return "Two placements cannot share the same hit rectangle.";
            zones.insert(coords(target));
        }
        for (QJsonValue p : src["parts"].toArray()) {
            if (!map.contains(origin + xy(p))) return "Keep all sprite parts on the map.";
            if (++count > 256) return "Use at most 256 placed parts.";
        }
        for (QJsonValue w : src["wings"].toArray()) {
            auto p = origin + xy(w);
            if (occupied.contains(p) || cell(1, p.x(), p.y()).digitValue() != w["tile"].toInt())
                return "Move the composite before changing its foreground tiles.";
            occupied.insert(p);
        }
    }
    return {};
}

// Work only on a draft. The UI, map drag and MCP discard the whole draft on error.
QString TileGame::composite(const QString &op, const Obj &request, QStringList &review) {
    const auto name = request["name"].toString();
    if (!id(name)) return "Use 1–20 letters, digits or underscores. Start with a letter or underscore.";
    QStringList fields{"name"};
    if (op == "group") fields << "members" << "decoration";
    if (op == "place") fields << "source";
    if (op == "place" || op == "move") fields << "x" << "y";
    if (op == "layout") fields << "parts" << "areas";
    for (auto field : request.keys())
        if (!fields.contains(field)) return "Unexpected field for " + op + " · " + field;
    const auto original = uses.value(name).toObject();
    const auto prior = xy(original);
    auto src = spriteSource(name);
    QString key = original["source"].toString();
    QPoint origin = prior;
    bool actor = original["actor"].toBool();
    const auto initial = actors.size();
    if (op == "deleteSource") {
        if (!sources.contains(name)) return "Select an existing source.";
        for (QJsonValue use : std::as_const(uses))
            if (use["source"] == name) return "Remove or ungroup all uses first.";
        sources.remove(name);
        review << "Delete unused source " + name;
        return {};
    }
    const bool create = op == "group" || op == "place";
    if (create && (!original.isEmpty() || indexOf(*this, name) >= 0))
        return "Choose an unused placement name.";
    if (!create && original.isEmpty()) return "Choose an existing composite.";
    if (op == "group") {
        if (sources.contains(name)) return "That source already exists. Choose another name.";
        key = name;
        if (request.contains("decoration") && !request["decoration"].isBool())
            return "Choose actor or decoration.";
        actor = !request["decoration"].toBool();
        Arr parts, wings, areas;
        QRect bounds;
        for (QJsonValue member : request["members"].toArray()) {
            int i = indexOf(*this, member.toString());
            if (i < 0 || uses.contains(member.toString())) return "Choose distinct, ungrouped actors.";
            auto a = actors.takeAt(i);
            if (a.behavior != "still" || a.damage)
                return "Convert only stationary actors with zero contact damage.";
            if (referenced(*this, a.name))
                return "Reassign Signal received for " + a.name + " before grouping.";
            if (parts.isEmpty()) origin = a.position;
            auto p = a.position - origin;
            bounds |= QRect(a.position, QSize(1, 1));
            parts.append(Obj{{"name", a.name}, {"pixels", a.pixels}, {"x", p.x()}, {"y", p.y()}});
        }
        if (parts.isEmpty()) return "Choose at least one actor to group.";
        QRect formation;
        for (QJsonValue v : std::as_const(rules)) {
            const auto r = v.toArray();
            for (int j = 3; j + 1 < r.size(); j += 2)
                if (r[j] == "flight") {
                    const auto f = rect(r[j + 1].toString());
                    if (!f.intersects(bounds)) continue;
                    if (!actor || !f.contains(bounds) || (!formation.isEmpty() && formation != f))
                        return "Select parts from a single flight and group them as an actor.";
                    formation = f;
                }
        }
        if (!formation.isEmpty()) {
            const QRect map(0, 0, rows.first().size(), rows.size());
            if (!map.contains(formation)) return "Move the formation inside the map.";
            for (const auto &a : std::as_const(actors))
                if (a.behavior == "still" && formation.contains(a.position))
                    return "Include the remaining formation member " + a.name + ".";
            bounds = formation;
            src["flight"] = area(bounds.translated(-origin));
            for (int x = bounds.left(); x <= bounds.right(); ++x) {
                int tile = cell(1, x, bounds.top()).digitValue();
                if (tile > 0)
                    wings.append(
                        Obj{{"x", x - origin.x()}, {"y", bounds.top() - origin.y()}, {"tile", tile}});
            }
        }
        QSet<QString> seen;
        for (QJsonValue r : std::as_const(rules)) {
            auto event = r[0].toString(), value = event.section(':', 1);
            if (!zone(event) || seen.contains(value) || !bounds.contains(rect(value))) continue;
            seen.insert(value);
            auto a = area(rect(value).translated(-origin));
            a["name"] = "Area" + QString::number(areas.size() + 1);
            areas.append(a);
        }
        src["parts"] = parts;
        src["wings"] = wings;
        src["areas"] = areas;
        src["actor"] = actor;
        sources[key] = src;
        review << QString("Group %1 parts and %2 foreground tiles at %3,%4.")
                      .arg(parts.size())
                      .arg(wings.size())
                      .arg(origin.x())
                      .arg(origin.y());
    } else if (op == "place") {
        key = request["source"].toString();
        src = sources.value(key).toObject();
        if (src.isEmpty()) return "Choose an existing source.";
        actor = src["actor"].toBool();
        review << "Reuse " + key + ". Rules are not duplicated.";
    } else if (op == "removeUse" || op == "ungroup") {
        if (actor && referenced(*this, name)) return "Reassign Signal received for " + name + " first.";
        if (actor) actors.removeAt(indexOf(*this, name));
        uses.remove(name);
        if (op == "ungroup") {
            for (QJsonValue p : src["parts"].toArray()) {
                auto pos = origin + xy(p);
                auto child = p["name"].toString();
                if (uses.contains(child) || indexOf(*this, child) >= 0)
                    return "The original part name " + child + " is already used.";
                auto issue = editActor(
                    {{"name", child}, {"pixels", p["pixels"]}, {"x", pos.x()}, {"y", pos.y()}}, true);
                if (!issue.isEmpty()) return child + " · " + issue;
            }
        }
        review << "Keep source " + key + " and leave any rules at their current coordinates.";
    } else if (op != "move" && op != "layout")
        return "Choose group, move, layout, place, ungroup, removeUse or deleteSource.";
    if (op == "move" || op == "place") {
        if (!point(request)) return "Supply integer x and y.";
        origin = xy(request);
    }
    if (create || op == "move") {
        if (actor) {
            auto issue = editActor({{"name", name},
                                    {"pixels", src.value("parts")[0]["pixels"]},
                                    {"x", origin.x()},
                                    {"y", origin.y()}},
                                   create);
            if (!issue.isEmpty()) return issue;
        }
        uses[name] = Obj{{"source", key}, {"actor", actor}, {"x", origin.x()}, {"y", origin.y()}};
    }
    if (op == "move" || op == "removeUse")
        for (QJsonValue w : src["wings"].toArray()) {
            auto p = prior + xy(w);
            layers[1][p.y()][p.x()] = '.';
        }
    if (op == "move" || op == "place")
        for (QJsonValue w : src["wings"].toArray()) {
            auto p = origin + xy(w);
            if (!QRect(0, 0, rows.first().size(), rows.size()).contains(p) || cell(1, p.x(), p.y()) != '.')
                return "Choose empty foreground cells inside the map for the wings.";
            if (layers[1].isEmpty()) layers[1] = QStringList(rows.size(), QString(rows.first().size(), '.'));
            layers[1][p.y()][p.x()] = QChar('0' + w["tile"].toInt());
        }
    auto old = src;
    if (op == "layout") {
        if (request.contains("parts")) {
            Arr parts;
            QMap<QString, QJsonValue> pixels;
            for (QJsonValue p : src["parts"].toArray())
                pixels[p["name"].toString()] = p["pixels"];
            for (QJsonValue v : request["parts"].toArray()) {
                auto p = v.toObject();
                auto child = p["name"].toString();
                if (!pixels.contains(child)) return "Include each original part once in draw order.";
                if (p.contains("pixels") && p["pixels"] != pixels.value(child))
                    return "Ungroup before editing the original pixels.";
                p["pixels"] = pixels.take(child);
                parts.append(p);
            }
            if (!pixels.isEmpty()) return "Include all parts in draw order.";
            src["parts"] = parts;
        }
        if (request.contains("areas")) src["areas"] = request["areas"];
        if (!request.contains("parts") && !request.contains("areas")) return "Supply parts or areas.";
        sources[key] = src;
    }
    if (auto error = validateComposites(); !error.isEmpty()) return error;
    // The ordered rules are authoritative. Rebase exact local rectangles in one
    // pass so swapping areas cannot move a rule twice. Preserve world triggers.
    QMap<QString, QString> zones, flights;
    for (auto i = uses.cbegin(); i != uses.cend(); ++i) {
        if (i.value().toObject()["source"] != key || (op != "layout" && i.key() != name)) continue;
        auto at = xy(i.value()), before = op == "move" ? prior : at;
        if (op == "layout") review << "Update " + i.key();
        if (src.contains("flight"))
            flights[coords(box(src["flight"]).translated(before))] =
                coords(box(src["flight"]).translated(at));
        const auto previous = old["areas"].toArray(), current = src["areas"].toArray();
        QSet<QString> kept;
        for (int index = 0; index < current.size(); ++index) {
            const auto a = current.at(index);
            auto target = coords(box(a).translated(at)), from = target;
            QJsonValue match;
            for (QJsonValue b : previous)
                if (a["name"] == b["name"]) match = b;
            // Editing a name and a coordinate in the same row is a rename.
            if (match.isNull() && current.size() == previous.size()) match = previous.at(index);
            if (!match.isNull()) {
                from = coords(box(match).translated(before));
                if (kept.contains(from)) return "Rename and reorder areas in separate edits.";
                kept.insert(from);
            }
            zones[from] = target;
            review << a["name"].toString() + " · " + target;
        }
        for (QJsonValue b : previous)
            if (!kept.contains(coords(box(b).translated(before))))
                review << "Detach " + b["name"].toString() + " and keep its rules at the original position.";
    }
    int targets = 0, paths = 0;
    for (int i = 0; i < rules.size(); ++i) {
        auto row = rules.at(i).toArray();
        auto event = row[0].toString(), v = event.section(':', 1);
        if (zone(event) && zones.contains(v)) {
            row[0] = event.left(6) + zones[v];
            ++targets;
        } else if (zone(event) && zones.values().contains(v))
            return "A world zone already occupies this hit rectangle.";
        for (int j = 3; j + 1 < row.size(); j += 2)
            if (row[j] == "flight") {
                auto value = row[j + 1].toString(), prefix = value.section(',', 0, 3);
                if (flights.contains(prefix)) {
                    row[j + 1] = flights[prefix] + value.mid(prefix.size());
                    ++paths;
                }
            }
        if (row != rules.at(i)) rules[i] = row;
    }
    if (paths && op == "move") {
        if (auto error = tileFlightIssue(*this, rules); !error.isEmpty()) return error;
        const auto bounds = box(src["flight"]).translated(origin);
        for (const auto &a : std::as_const(actors))
            if (a.name != name && a.behavior == "still" && bounds.contains(a.position))
                return "Move the flight away from " + a.name + " first.";
        for (int x = bounds.left(); x <= bounds.right(); ++x)
            if (cell(1, x, bounds.top()) != '.' && !linkedTile({x, bounds.top()}))
                return "Move the flight away from unrelated foreground tiles.";
    }
    review << QString("Actors %1 → %2 · %3 zone rules · %4 flights")
                  .arg(initial)
                  .arg(actors.size())
                  .arg(targets)
                  .arg(paths);
    return {};
}
