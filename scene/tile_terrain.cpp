#include "gameplay.hpp"
#include "node_graph.hpp"
#include "tile_edit.hpp"
#include "tile_game.hpp"
#include <QRect>
#include <QSet>

bool TileGame::supported(QPoint p) const {
    // blocked() also returns true outside the map. A walker needs a real tile.
    return !blocked(p) && p.y() + 1 < rows.size() && blocked(p + QPoint(0, 1));
}

QPair<int, int> TileGame::groundRange(QPoint start) const {
    if (!supported(start)) return {-1, -1};
    int left = start.x(), right = left;
    while (supported({left - 1, start.y()}))
        --left;
    while (supported({right + 1, start.y()}))
        ++right;
    return {left, right};
}

QJsonArray TileGame::groundPatrols() const {
    QJsonArray result;
    for (const auto &a : actors)
        if (a.behavior == "ground") {
            auto [left, right] = groundRange(a.position);
            result.append(
                QJsonObject{{"name", a.name}, {"y", a.position.y()}, {"left", left}, {"right", right}});
        }
    return result;
}

QString TilePit::zone() const { return QString("%1,%2,%3,1").arg(x).arg(y).arg(width()); }

QJsonObject TilePit::json() const { return {{"x", x}, {"y", y}, {"ground", ground}, {"ownsRule", ownsRule}}; }

int TileGame::pitAt(QPoint cell) const {
    for (int i = 0; i < pits.size(); ++i) {
        const auto &p = pits[i];
        if (cell.y() == p.y && cell.x() >= p.x && cell.x() < p.x + p.width()) return i;
    }
    return -1;
}

namespace {
QString terrain(const TileGame &game, int x, int y) {
    return QString(game.rows[y][x]) + game.cell(0, x, y) + game.cell(1, x, y) + game.cell(2, x, y);
}
void setTerrain(TileGame &game, int x, int y, const QString &marks) {
    game.rows[y][x] = marks[0];
    for (int i = 0; i < 3; ++i)
        if (!game.layers[i].isEmpty()) game.layers[i][y][x] = marks[i + 1];
}
bool solid(const QString &marks) {
    return (marks[0] == '#' || marks[0] == '.') && (marks[0] == '#' || marks[3] == '#');
}
QJsonArray deathRule(const TilePit &pit) {
    return {"enter:" + pit.zone(), "always", "", "fail", "Fell in! Try again"};
}
// Honeybound originally used a single death strip under the whole level.
// Never take ownership of an artist's existing trigger.
bool covered(const QJsonArray &rules, const TilePit &p) {
    for (QJsonValue v : rules) {
        if (v[1] != "always" || v[3] != "fail" || !v[0].toString().startsWith("enter:")) continue;
        auto fields = v[0].toString().mid(6).split(',');
        if (fields.size() != 4) continue;
        QRectF area(fields[0].toDouble(), fields[1].toDouble(), fields[2].toDouble(), fields[3].toDouble());
        if (area.contains(QRectF(p.x, p.y, p.width(), 1))) return true;
    }
    return false;
}
int ownedRule(const QJsonArray &rules, const TilePit &pit) {
    auto expected = deathRule(pit);
    for (int i = 0; i < rules.size(); ++i)
        if (rules[i] == expected) return i;
    return -1;
}
} // namespace

QString TileGame::terrainIssue() const {
    for (const auto &a : actors)
        if (a.behavior == "ground" && !supported(a.position))
            return "Keep solid ground below " + a.name + " or move its start first.";
    QSet<QPoint> used;
    for (const auto &p : pits) {
        if (p.x < 0 || p.y < 1 || p.y >= rows.size() || p.ground.isEmpty() || p.ground.size() % 4 ||
            p.width() > rows.first().size() || p.x > rows.first().size() - p.width())
            return "Keep the whole pit inside the map.";
        for (int i = 0; i < p.width(); ++i) {
            QPoint pos(p.x + i, p.y);
            const auto prior = p.ground.mid(i * 4, 4);
            if (!solid(prior) || used.contains(pos) || terrain(*this, pos.x(), pos.y()) != "....")
                return "Move or erase the pit before changing its terrain.";
            for (int j = 0; j < 3; ++j) {
                QChar mark = prior[j + 1];
                if (mark != '.' &&
                    (layers[j].isEmpty() || (j == 2 ? mark != '#' : tileId(mark)<1 || tileId(mark)>tileCount())))
                    return "Check the pit's saved terrain.";
            }
            used.insert(pos);
        }
    }
    return {};
}

QString TileGame::pitRuleIssue(const QJsonArray &actions) const {
    for (const auto &p : pits) {
        if (p.ownsRule ? ownedRule(actions, p) < 0 : !covered(actions, p))
            return "Restore the pit's Enter and Fail rule at " + p.zone() + " or erase the pit.";
        for (const auto &v : actions) {
            const auto r = v.toArray();
            for (int i = 3; i + 1 < r.size(); i += 2)
                if (r[i] == "flight") {
                    const auto f = r[i + 1].toString().split(',');
                    QRect area(f.value(0).toInt(), f.value(1).toInt(), f.value(2).toInt(),
                               f.value(3).toInt());
                    if (area.intersects(QRect(p.x, p.y, p.width(), 1)))
                        return "Keep the pit outside the flight formation.";
                }
        }
    }
    return {};
}

// Called on a disposable draft for both a brush stroke and tiles.edit.
// Restore the old footprint first, so even a one-cell shift is reversible.
QString TileGame::editPit(const QJsonObject &request, QStringList &review) {
    const QString op = request["operation"].toString();
    const bool move = op == "move", erase = op == "erase", adopt = op == "adopt";
    if (!move && !erase && !adopt && op != "paint") return "Choose paint, adopt, move or erase.";
    QStringList fields{"operation", "x", "y"};
    if (move) fields << "toX" << "toY";
    if (!move && !erase) fields << "width";
    for (auto key : request.keys())
        if (!fields.contains(key)) return "Unexpected pit field · " + key;
    if (!beatmap.isEmpty()) return "Choose a tile level.";
    int x = request["x"].toInt(-1), y = request["y"].toInt(-1);
    int width = request.contains("width") ? request["width"].toInt() : 1;
    const int columns = rows.first().size();
    int index = pitAt({x, y}), owned = -1;
    if (move || erase) {
        if (index < 0) return "Choose a pit first.";
        auto prior = pits.takeAt(index);
        width = prior.width();
        if (prior.ownsRule) owned = ownedRule(rules, prior);
        if (move && prior.ownsRule && owned < 0)
            return "Restore the original pit rule or erase this pit first.";
        for (int i = 0; i < width; ++i) {
            QPoint pos(prior.x + i, prior.y);
            if (actorAt(pos) >= 0 || !compositesAt(pos).isEmpty())
                return "Move the sprite over the pit first.";
            for (const auto &a : std::as_const(actors))
                if (a.route.contains(pos)) return "Move the patrol point for " + a.name + " first.";
            setTerrain(*this, pos.x(), pos.y(), prior.ground.mid(i * 4, 4));
        }
        review << "Restore terrain and collision at " + prior.zone();
        if (erase) {
            if (owned >= 0) rules.removeAt(owned);
            review << (owned >= 0 ? "Remove pit death zone" : "Keep independent rules");
            return terrainIssue();
        }
        x = request["toX"].toInt(-1);
        y = request["toY"].toInt(-1);
    }
    if (x < 0 || y < 1 || y >= rows.size() || width < 1 || width > columns || x > columns - width)
        return "Choose a horizontal strip inside the map, below row 0.";
    TilePit pit{x, y, {}, false};
    QString sample;
    if (adopt) {
        if (x == 0 || x + width >= columns) return "Choose an existing gap between matching floor tiles.";
        sample = terrain(*this, x - 1, y);
        if (!solid(sample) || sample != terrain(*this, x + width, y))
            return "Choose matching solid floor tiles on both sides.";
    }
    for (int col = x; col < x + width; ++col) {
        auto marks = terrain(*this, col, y);
        if (pitAt({col, y}) >= 0) return "Pits cannot overlap.";
        if (!compositesAt({col, y}).isEmpty() || actorAt({col, y}) >= 0)
            return "Move the sprite before cutting a pit.";
        if (blocked({col, y - 1})) return "Choose exposed ground with open space above.";
        if (adopt ? marks != "...." : !solid(marks))
            return adopt ? "Select only empty gap cells."
                         : "Drag across solid ground without gems or Player start.";
        pit.ground += adopt ? sample : marks;
        setTerrain(*this, col, y, "....");
    }
    pit.ownsRule = owned >= 0 || !covered(rules, pit);
    if (pit.ownsRule) {
        if (owned >= 0)
            rules[owned] = deathRule(pit);
        else
            rules.append(deathRule(pit));
    }
    pits.insert(index >= 0 ? index : pits.size(), pit);
    if (auto issue = terrainIssue(); !issue.isEmpty()) return issue;
    if (auto issue = pitRuleIssue(rules); !issue.isEmpty()) return issue;
    if (auto issue = validateRules(rules, GameKind::Tiles); !issue.isEmpty()) return issue;
    review << QString("%1 %2 floor cells · no collision · %3 death zone %4")
                  .arg(adopt ? "Adopt" : "Clear")
                  .arg(width)
                  .arg(pit.ownsRule ? "local" : "shared")
                  .arg(pit.zone());
    return {};
}

// Preserve node IDs, disconnected work and shared inputs. A pit creates or
// removes at most one rule. Moving a pit or a composite only changes operands.
QString rebindTileLayout(QJsonArray &layout, const QJsonArray &before, const QJsonArray &after) {
    if (layout.isEmpty() || before == after) return {};
    auto graph = logic::sceneGraph(layout, before, GameKind::Tiles);
    const QString conflict = "Review the shared zone and flight nodes before applying this change.";
    if (after.size() == before.size() + 1) {
        const auto origin = logic::nextClipPosition(graph) - QPointF(444, 0);
        const int base = graph.size();
        for (auto node : logic::fromRules({after.last()})) {
            if (node.input >= 0) node.input += base;
            node.pos += origin;
            graph.append(node);
        }
    } else if (after.size() + 1 == before.size()) {
        int row = 0;
        while (row < after.size() && before[row] == after[row])
            ++row;
        const logic::RulePaths paths(graph);
        if (row >= paths.actions.size()) return conflict;
        QSet<int> drop;
        for (int i : paths.path(graph, paths.actions[row]))
            drop.insert(i);
        for (int i = 0; i < graph.size(); ++i)
            if (!drop.contains(i)) {
                int parent = graph[i].input;
                while (parent >= 0 && drop.remove(parent))
                    parent = graph[parent].input;
            }
        QList<int> keep;
        for (int i = 0; i < graph.size(); ++i)
            if (!drop.contains(i)) keep.append(i);
        graph = logic::subset(graph, keep);
    } else if (!logic::rebindRows(graph, after, GameKind::Tiles))
        return conflict;
    QJsonArray check;
    if (!logic::compile(graph, GameKind::Tiles, check).isEmpty() || check != after) return conflict;
    layout = logic::encode(graph);
    return {};
}
