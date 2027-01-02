#include "flight_editor.hpp"
#include "mechanics.hpp"
#include "node_graph.hpp"
#include "tile_edit.hpp"
#include "tile_sprite.hpp"
#include "tool_form.hpp"
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QSlider>
#include <QSpinBox>

namespace flight_editor {
using Obj = QJsonObject;
using Arr = QJsonArray;
using Graph = logic::Graph;
static const QStringList keys{"x", "y", "width", "height", "offsetX", "offsetY", "durationMs"};

Obj fields(const QString &value) {
    Obj out;
    auto parts = value.split(',');
    for (int i = 0; i < keys.size(); ++i)
        out[keys[i]] = parts.value(i).toInt();
    return out;
}

QString patch(const QString &op, QString &value, const Obj &request) {
    if (request.contains("delayMs")) {
        int ms = request["delayMs"].toInt(-1);
        if (request.contains("flight") || op != "after" || ms < 1 || ms > 3600000)
            return "Choose a Start timer node and 1 to 3600000 ms.";
        value = value.section('=', 0, 0) + "=" + QString::number(ms);
        return {};
    }
    const auto changes = request["flight"].toObject();
    if (op != "flight" || changes.isEmpty()) return "Choose Fly formation and at least one flight field.";
    auto data = fields(value);
    for (auto it = changes.begin(); it != changes.end(); ++it) {
        if (!data.contains(it.key()) || !it->isDouble() || it->toDouble() != it->toInt())
            return "Unknown or non-integer flight field · " + it.key();
        data[it.key()] = it.value();
    }
    QStringList parts;
    for (const auto &key : keys)
        parts << QString::number(data[key].toInt());
    value = parts.join(',');
    return {};
}

namespace {
QRect rect(QJsonValue v) { return {v["x"].toInt(), v["y"].toInt(), v["w"].toInt(), v["h"].toInt()}; }
QRect zone(QString trigger) {
    auto v = trigger.section(':', 1).split(',');
    return {v.value(0).toInt(), v.value(1).toInt(), v.value(2).toInt(), v.value(3).toInt()};
}
Obj box(QRect r) { return {{"x", r.x()}, {"y", r.y()}, {"w", r.width()}, {"h", r.height()}}; }
QString label(QString trigger) { return trigger == "start" ? "Start" : trigger.section(':', 1); }

struct Phase {
    int index, at;
    QString name;
    TileFlight flight;
    QMap<QString, int> counters;
};
struct Path {
    QList<Phase> phases;
    Arr attacks;
    QMap<QString, QString> products;
    int end = 0;
};

// Follow the first cycle of unconditional Start timer edges. Timer names are
// keys, just as in PlayState. This is a timing diagram, not a second VM.
Path plan(const TileGame &game, const Graph &graph, const Arr &rules) {
    Path path;
    const auto actions = logic::RulePaths(graph).actions;
    QMap<QString, QList<int>> handlers;
    QMap<QString, QRect> floors;
    QSet<QString> exits;
    for (int i = 0; i < rules.size(); ++i) {
        const auto row = rules[i].toArray();
        const auto event = row[0].toString(), op = row[3].toString(), arg = row[4].toString();
        handlers[event].append(i);
        if (row[1] != "always") continue;
        if (op == "calc") path.products[arg.section('=', 0, 0)] = arg.section('=', 1);
        if (op != "set") continue;
        auto name = arg.section('=', 0, 0);
        if (event.startsWith("enter:") && arg.endsWith("=1")) floors[name] = zone(event);
        if (event.startsWith("leave:") && arg.endsWith("=0")) exits.insert(name + "/" + event.mid(6));
    }
    QMap<QString, int> timers, counters;
    QSet<QString> visited;
    QString event = "start";
    int now = 0;
    for (int step = 0; step < 128; ++step) {
        if (visited.contains(event)) break;
        visited.insert(event);
        for (int i : handlers.value(event)) {
            const auto row = rules[i].toArray();
            const auto op = row[3].toString(), arg = row[4].toString(), test = row[2].toString();
            if (op == "hurtPlayer" && row[1] == "equals") {
                const auto name = test.section('=', 0, 0);
                if (!floors.contains(name) || !(test.endsWith("=0") || test.endsWith("=1"))) continue;
                const auto floor = floors[name];
                const auto coords = QString("%1,%2,%3,%4")
                                        .arg(floor.x())
                                        .arg(floor.y())
                                        .arg(floor.width())
                                        .arg(floor.height());
                if (!exits.contains(name + "/" + coords)) continue;
                bool ground = test.endsWith("=1");
                if (!ground && (floor.x() != 0 || floor.width() != game.rows.first().size())) continue;
                const QRect area = ground ? floor : QRect(0, 0, floor.width(), floor.y());
                path.attacks.append(Obj{{"name", label(event)},
                                        {"atMs", now},
                                        {"damage", arg.toInt()},
                                        {"region", ground ? "ground" : "air"},
                                        {"area", box(area)},
                                        {"dodge", ground ? "Jump" : "Stay low"}});
            }
            if (row[1] != "always") continue;
            if (op == "set") counters[arg.section('=', 0, 0)] = arg.section('=', 1).toInt();
            if (op == "after") timers["timer:" + arg.section('=', 0, 0)] = now + arg.section('=', 1).toInt();
            if (op == "cancel") timers.remove("timer:" + arg);
            if (op == "flight" && i < actions.size() && graph[actions[i]].op == "flight") {
                TileMotion motion;
                if (!path.phases.isEmpty()) {
                    auto &prev = path.phases.last();
                    motion.flight = prev.flight;
                    motion.flight.elapsed = qMin(motion.flight.duration, now - prev.at);
                }
                motion.command(op, arg, {});
                path.phases.append({actions[i], now, label(event), motion.flight, counters});
                path.end = now + motion.flight.duration;
            }
        }
        if (timers.isEmpty()) break;
        auto next = std::min_element(timers.begin(), timers.end());
        event = next.key();
        now = next.value();
        timers.erase(next);
        path.end = qMax(path.end, now);
    }
    return path;
}

Arr hitAreas(const TileGame &game, const Arr &rules, const Path &path, const Phase &phase, QPoint shift,
             QString wing) {
    Arr areas;
    // Legacy levels may have Enter/Leave zones but no named composite yet.
    // Index their conditions once so a larger graph stays cheap to scrub.
    QHash<QRect, QStringList> tests;
    QList<QRect> cells;
    QHash<QRect, QString> names;
    for (auto it = game.uses.begin(); it != game.uses.end(); ++it) {
        const auto origin = TileGame::offset(it.value());
        const auto src = game.spriteSource(it.key());
        if (rect(src["flight"]).translated(origin) != phase.flight.area) continue;
        for (QJsonValue part : src["areas"].toArray()) {
            auto home = rect(part).translated(origin);
            cells.append(home);
            names[home] = part["name"].toString();
        }
    }
    for (QJsonValue row : rules) {
        auto event = row[0].toString();
        if (!event.startsWith("enter:") && !event.startsWith("leave:")) continue;
        const auto home = zone(event);
        if (!phase.flight.area.contains(home) || home.isEmpty()) continue;
        if (!names.contains(home)) {
            cells.append(home);
            names[home] = QString("Area %1, %2 · %3 × %4")
                              .arg(home.x())
                              .arg(home.y())
                              .arg(home.width())
                              .arg(home.height());
        }
        if (row[1] == "equals" && event.startsWith("enter:")) tests[home].append(row[2].toString());
    }
    for (const auto &home : cells) {
        Obj area = box(home.translated(shift));
        const auto name = names.value(home);
        area["name"] = name;
        bool available = false, active = false;
        for (const auto &test : tests.value(home)) {
            const auto terms = path.products.value(test.section('=', 0, 0)).split('*');
            if (terms.size() != 2 || !phase.counters.contains(terms[0]) || !phase.counters.contains(terms[1]))
                continue;
            available = phase.counters.value(terms[1]) != 0;
            active =
                available && (wing.isEmpty() ? phase.counters.value(terms[0]) == test.section('=', 1).toInt()
                                             : wing == name);
            area["target"] = true;
        }
        area["available"] = available;
        area["active"] = active;
        areas.append(area);
    }
    return areas;
}
} // namespace

QString sample(const TileGame &game, const Graph &graph, const Arr &rules, const Obj &request, Obj &out) {
    for (auto k : request.keys())
        if (!QStringList{"index", "nodeId", "ms", "wing"}.contains(k))
            return "Unknown flight preview field · " + k;
    int index = request["index"].toInt(-1);
    if (request.contains("nodeId")) {
        const QUuid id(request["nodeId"].toString());
        int found = -1;
        for (int i = 0; i < graph.size(); ++i)
            if (graph[i].id == id) found = i;
        if (request.contains("index") && found != index) return "Conflicting flight node ID.";
        index = found;
    }
    if (index < 0 || index >= graph.size() || graph[index].type != logic::Action ||
        graph[index].op != "flight")
        return "Choose a Fly formation node.";
    if (auto issue = tileFlightIssue(game, rules); !issue.isEmpty()) return issue;
    const auto path = plan(game, graph, rules);
    Phase selected{index, 0, "Standalone", {}, {}};
    TileMotion single;
    single.command("flight", graph[index].value, {});
    selected.flight = single.flight;
    Arr phases;
    bool scheduled = false;
    for (const auto &phase : path.phases) {
        phases.append(Obj{{"index", phase.index}, {"name", phase.name}, {"atMs", phase.at}});
        if (phase.index == index) {
            selected = phase;
            scheduled = true;
        }
    }
    int length = scheduled ? qMax(0, path.end - selected.at) : selected.flight.duration;
    int ms = request.contains("ms") ? request["ms"].toInt(-1) : 0;
    if (ms < 0 || ms > length) return QString("Choose 0 to %1 ms for this flight.").arg(length);
    const int now = selected.at + ms;
    Phase current = selected;
    if (scheduled)
        for (const auto &phase : path.phases)
            if (phase.at <= now) current = phase;
    auto f = current.flight;
    f.elapsed = qMin(now - current.at, f.duration);
    const auto pos = f.displacement();
    const auto areas = hitAreas(game, rules, path, current, pos.toPoint(), request["wing"].toString());
    if (request.contains("wing")) {
        bool known = false;
        for (QJsonValue area : areas)
            if (area["target"].toBool() && area["name"] == request["wing"]) known = true;
        if (!known) return "Choose a named wing target.";
    }
    Arr attacks;
    if (scheduled)
        for (QJsonValue a : path.attacks) {
            auto attack = a.toObject();
            int at = a["atMs"].toInt() - selected.at;
            if (at < 0) continue;
            attack["ms"] = at;
            attack["hitNow"] = at == ms;
            attacks.append(attack);
        }
    out = {{"phase", current.name}, {"phaseIndex", current.index}, {"ms", ms},
           {"atMs", now},           {"lengthMs", length},          {"scheduled", scheduled},
           {"phases", phases},      {"attacks", attacks},          {"areas", areas},
           {"home", box(f.area)},   {"offsetX", pos.x()},          {"offsetY", pos.y()},
           {"fromX", f.from.x()},   {"fromY", f.from.y()},         {"toX", f.target.x()},
           {"toY", f.target.y()}};
    return {};
}

namespace {
class Map : public QWidget {
    TileGame game;
    QPoint dragStart, initial;
    bool dragging = false, dragSource = false;
    int unit() const {
        return qMax(1, qMin((width() - 12) / game.rows.first().size(), (height() - 12) / game.rows.size()));
    }
    QPoint origin() const {
        return {(width() - int(game.rows.first().size()) * unit()) / 2,
                (height() - int(game.rows.size()) * unit()) / 2};
    }
    QRectF cell(QRect box, QPointF offset = {}) const {
        return {origin() + (QPointF(box.topLeft()) + offset) * unit(), QSizeF(box.size()) * unit()};
    }
    QPointF end() const { return cell(home, target).center(); }

  public:
    Obj frame;
    QRect home;
    QPoint target;
    QPointF from;
    int previous = -1;
    std::function<void(QPoint, bool)> moveTarget;
    explicit Map(const TileGame &g) : game(g) {
        setMinimumSize(198, 166);
        setObjectName("FlightMap");
        setAccessibleName("Flight path");
        setToolTip(
            "Drag the solid teal handle to set the destination or use X and Y. Drag a hollow teal handle to "
            "change the preceding destination. Gold outlines home. Green marks the active target.");
        setCursor(Qt::CrossCursor);
    }
    void mousePressEvent(QMouseEvent *e) override {
        if (e->button() != Qt::LeftButton || frame.isEmpty()) return;
        const double finish = QLineF(e->position(), end()).length();
        const double start = QLineF(e->position(), cell(home, from).center()).length();
        dragSource = previous >= 0 && start < finish;
        if ((dragSource ? start : finish) > 12) return;
        dragging = true;
        dragStart = e->pos();
        initial = dragSource ? from.toPoint() : target;
    }
    void mouseMoveEvent(QMouseEvent *e) override {
        if (!dragging) return;
        auto at = initial + (QPointF(e->pos() - dragStart) / unit()).toPoint();
        at.setX(qBound(-home.left(), at.x(), int(game.rows.first().size()) - 1 - home.right()));
        at.setY(qBound(-home.top(), at.y(), int(game.rows.size()) - 1 - home.bottom()));
        moveTarget(at, dragSource);
    }
    void mouseReleaseEvent(QMouseEvent *e) override {
        if (e->button() == Qt::LeftButton && dragging) {
            mouseMoveEvent(e);
            dragging = false;
        }
    }
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.fillRect(rect(), QColor("#11222b"));
        if (frame.isEmpty()) return;
        const auto area = flight_editor::rect(frame["home"]);
        QPointF shift(frame["offsetX"].toDouble(), frame["offsetY"].toDouble());
        for (int y = 0; y < game.rows.size(); ++y)
            for (int x = 0; x < game.rows[0].size(); ++x) {
                QRect r(x, y, 1, 1);
                p.fillRect(cell(r), QColor(game.blocked({x, y}) ? "#4d6770"
                                           : (x + y) % 2        ? "#233b46"
                                                                : "#203540"));
                for (int layer = 0; layer <= 1; ++layer) {
                    int tile = game.cell(layer, x, y).digitValue();
                    if (tile <= 0 || game.art.size() <= 5 + tile) continue;
                    bool flies = layer == 1 && y == area.y() && area.contains(x, y);
                    p.setOpacity(flies ? 1. : .34);
                    tile_art::sprite(p, cell(r, flies ? shift : QPointF()).toRect(), game.art[5 + tile]);
                    p.setOpacity(1.);
                }
            }
        for (const auto &a : game.actors)
            if (!game.uses.contains(a.name)) {
                const bool carried = area.contains(a.position) && a.behavior == "still";
                tile_art::sprite(
                    p, cell(QRect(a.position, QSize(1, 1)), carried ? shift : QPointF()).toRect(), a.pixels);
            }
        for (auto it = game.uses.begin(); it != game.uses.end(); ++it) {
            const auto pt = TileGame::offset(it.value());
            const bool flies = it.value().toObject()["actor"].toBool() && area.contains(pt);
            for (QJsonValue v : game.spriteSource(it.key())["parts"].toArray())
                tile_art::sprite(
                    p, cell(QRect(pt + TileGame::offset(v), QSize(1, 1)), flies ? shift : QPointF()).toRect(),
                    v["pixels"].toString());
        }
        for (QJsonValue a : frame["attacks"].toArray())
            if (a["hitNow"].toBool()) {
                auto r = cell(flight_editor::rect(a["area"]));
                p.fillRect(r, QColor(250, 61, 73, 92));
                p.setPen(QPen(QColor("#ff8585"), 2));
                p.drawRect(r);
            }
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(QColor("#ffcc62"), 1, Qt::DashLine));
        p.drawRect(cell(home));
        const QColor teal("#58e3dd");
        p.setPen(QPen(teal, 1, Qt::DashLine));
        p.drawRect(cell(home, target));
        for (QJsonValue a : frame["areas"].toArray()) {
            const bool active = a["active"].toBool();
            auto r = cell(flight_editor::rect(a));
            if (active) p.fillRect(r, QColor(52, 255, 158, 105));
            p.setPen(QPen(active ? QColor("#63ff8c") : QColor("#fff6e2"), active ? 3 : 1));
            p.drawRect(r.adjusted(1, 1, -1, -1));
        }
        const auto start = cell(home, from).center();
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(QPen(QColor("#0c202a"), 4));
        p.drawLine(start, end());
        p.setPen(QPen(teal, 2));
        p.drawLine(start, end());
        p.setBrush(QColor("#152830"));
        if (previous < 0) p.setPen(QPen(QColor("#ffcc62"), 2));
        p.drawEllipse(start, 5, 5);
        p.setBrush(teal);
        p.setPen(QPen(QColor("#113844"), 2));
        p.drawEllipse(end(), 6, 6);
    }
};

class Form : public ToolForm {
    TileGame game;
    Graph draft;
    Arr rules;
    std::function<QString(const Graph &)> save;
    Map *map;
    QComboBox *phase, *wing, *timer;
    QSpinBox *x, *y, *duration, *delay;
    QSlider *scrub;
    QLabel *time, *status, *bounds;
    QPushButton *apply;
    QHBoxLayout *hits;
    bool loading = false;
    int index() const { return phase->currentData().toInt(); }
    void issue(QString text) {
        status->setText(text);
        apply->setEnabled(text.isEmpty());
        status->setVisible(!text.isEmpty());
        if (!text.isEmpty()) {
            map->frame = {};
            map->update();
            time->clear();
        }
    }
    void showTime() {
        if (loading || !apply->isEnabled()) return;
        Obj req{{"index", index()}, {"ms", scrub->value()}};
        if (wing->currentIndex() > 0) req["wing"] = wing->currentText();
        Obj f;
        auto error = sample(game, draft, rules, req, f);
        if (!error.isEmpty()) {
            issue(error);
            return;
        }
        map->frame = f;
        map->update();
        QString text = QString("%1  ·  %2 ms").arg(f["phase"].toString()).arg(scrub->value());
        for (QJsonValue a : f["areas"].toArray())
            if (a["active"].toBool()) text += "  ·  " + a["name"].toString();
        for (QJsonValue a : f["attacks"].toArray())
            if (a["hitNow"].toBool())
                text += QString("  ·  %1 damage in %2  ·  %3")
                            .arg(a["damage"].toInt())
                            .arg(a["region"].toString(), a["dodge"].toString());
        time->setText(text);
        if (wing->currentIndex() > 0) {
            bool open = false;
            for (QJsonValue a : f["areas"].toArray())
                open |= a["available"].toBool();
            if (!open) time->setText(text + "  ·  Wings closed");
        }
    }
    void rebuild(bool reset) {
        if (loading) return;
        Arr rows;
        auto error = logic::compile(draft, GameKind::Tiles, rows);
        Obj f;
        if (error.isEmpty()) error = sample(game, draft, rows, {{"index", index()}}, f);
        if (error.isEmpty()) error = game.pitRuleIssue(rows);
        issue(error);
        if (!error.isEmpty()) return;
        rules = rows;
        loading = true;
        const auto old = wing->currentText();
        wing->clear();
        wing->addItem("From rules");
        for (QJsonValue a : f["areas"].toArray())
            if (a["target"].toBool()) wing->addItem(a["name"].toString());
        wing->setCurrentIndex(qMax(0, wing->findText(old)));
        wing->setEnabled(wing->count() > 1);
        wing->setToolTip("Pick a possible target after a stomp. A closed target stays unavailable. This "
                         "never changes the game.");
        map->home = flight_editor::rect(f["home"]);
        map->target = {x->value(), y->value()};
        map->from = {f["fromX"].toDouble(), f["fromY"].toDouble()};
        map->previous = -1;
        const auto phases = f["phases"].toArray();
        for (int i = 1; i < phases.size(); ++i)
            if (phases.at(i)["index"].toInt() == index()) {
                int before = phases.at(i - 1)["index"].toInt();
                const auto prior = fields(draft[before].value);
                const int gap = phases.at(i)["atMs"].toInt() - phases.at(i - 1)["atMs"].toInt();
                if (gap >= prior["durationMs"].toInt() &&
                    draft[before].value.section(',', 0, 3) == draft[index()].value.section(',', 0, 3))
                    map->previous = before;
            }
        auto home = map->home;
        bounds->setText(QString("Home (%1, %2) · %3 × %4    →    (%5, %6)")
                            .arg(home.x())
                            .arg(home.y())
                            .arg(home.width())
                            .arg(home.height())
                            .arg(home.x() + x->value())
                            .arg(home.y() + y->value()));
        scrub->setRange(0, f["lengthMs"].toInt());
        if (reset) scrub->setValue(0);
        while (auto *item = hits->takeAt(0)) {
            item->widget()->hide();
            item->widget()->deleteLater();
            delete item;
        }
        for (QJsonValue a : f["attacks"].toArray()) {
            const int ms = a["ms"].toInt();
            auto *jump = new QPushButton(QString("%1 · %2 ms").arg(a["name"].toString()).arg(ms));
            jump->setObjectName("Strike/" + a["name"].toString());
            jump->setToolTip("Show the damage instant · " + a["dodge"].toString());
            hits->addWidget(jump);
            connect(jump, &QPushButton::clicked, this, [this, ms] { scrub->setValue(ms); });
        }
        loading = false;
        showTime();
    }
    void select() {
        loading = true;
        const auto data = fields(draft[index()].value);
        x->setValue(data["offsetX"].toInt());
        y->setValue(data["offsetY"].toInt());
        duration->setValue(data["durationMs"].toInt());
        loading = false;
        rebuild(true);
    }
    void updatePath() {
        if (loading) return;
        auto &node = draft[index()];
        Obj data{{"offsetX", x->value()}, {"offsetY", y->value()}, {"durationMs", duration->value()}};
        auto error = patch(node.op, node.value, {{"flight", data}});
        if (!error.isEmpty()) {
            issue(error);
            return;
        }
        rebuild(false);
    }

  public:
    Form(QWidget *owner, const TileGame &level, const Graph &source, int selected,
         std::function<QString(const Graph &)> commit)
        : ToolForm(owner), game(level), draft(source), save(std::move(commit)) {
        setWindowTitle("Edit flight");
        auto *layout = new QVBoxLayout(this);
        layout->setSpacing(4);
        auto combo = [&](QString id, QString title) {
            auto *c = new QComboBox;
            c->setObjectName("Flight" + id);
            c->setAccessibleName(title);
            c->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
            c->setMinimumContentsLength(8);
            return c;
        };
        auto number = [](QString id, QString title, int low, int high) {
            auto *n = new QSpinBox;
            n->setObjectName("Flight" + id);
            n->setAccessibleName(title);
            n->setRange(low, high);
            n->setKeyboardTracking(false);
            n->setToolTip(title);
            return n;
        };
        phase = combo("Phase", "Flight phase");
        wing = combo("Wing", "Active target while open");
        timer = combo("Timer", "Timer rule");
        delay = number("Delay", "Timer delay in milliseconds", 1, 3600000);
        auto *row = new QHBoxLayout;
        row->addWidget(new QLabel("Phase"));
        row->addWidget(phase, 1);
        layout->addLayout(row);
        bounds = new QLabel;
        bounds->setWordWrap(true);
        layout->addWidget(bounds);
        map = new Map(game);
        layout->addWidget(map, 1);
        auto *axes = new QHBoxLayout;
        x = number("X", "Horizontal offset", 1-TileGame::maxColumns, TileGame::maxColumns-1);
        y = number("Y", "Vertical offset · negative climbs", -63, 63);
        duration = number("Duration", "Travel time in milliseconds", 1, 60000);
        duration->setSuffix(" ms");
        for (auto spin : {x, y, duration}) {
            axes->addWidget(new QLabel(spin == x ? "X" : spin == y ? "Y" : "Time"));
            axes->addWidget(spin, 1);
            connect(spin, &QSpinBox::valueChanged, this, [this] { updatePath(); });
        }
        layout->addLayout(axes);
        map->moveTarget = [this](QPoint p, bool source) {
            if (source) {
                if (map->previous < 0) return;
                auto &node = draft[map->previous];
                const Obj offsets{{"offsetX", p.x()}, {"offsetY", p.y()}};
                auto error = patch(node.op, node.value, {{"flight", offsets}});
                if (!error.isEmpty()) {
                    issue(error);
                    return;
                }
                rebuild(false);
            } else {
                loading = true;
                x->setValue(p.x());
                y->setValue(p.y());
                loading = false;
                updatePath();
            }
        };
        time = new QLabel;
        time->setObjectName("FlightTime");
        time->setWordWrap(true);
        layout->addWidget(time);
        scrub = new QSlider(Qt::Horizontal);
        scrub->setObjectName("FlightScrub");
        scrub->setAccessibleName("Milliseconds from selected phase");
        layout->addWidget(scrub);
        hits = new QHBoxLayout;
        layout->addLayout(hits);
        auto *target = new QHBoxLayout;
        target->addWidget(new QLabel("Active wing"));
        target->addWidget(wing, 1);
        layout->addLayout(target);
        auto *alarms = new QHBoxLayout;
        alarms->addWidget(new QLabel("Timer"));
        alarms->addWidget(timer, 1);
        delay->setSuffix(" ms");
        alarms->addWidget(delay);
        layout->addLayout(alarms);
        status = new QLabel;
        status->setObjectName("FlightIssue");
        status->setWordWrap(true);
        status->setMinimumWidth(210);
        layout->addWidget(status);
        auto *buttons = new QDialogButtonBox(QDialogButtonBox::Cancel | QDialogButtonBox::Apply);
        apply = buttons->button(QDialogButtonBox::Apply);
        apply->setObjectName("FlightApply");
        layout->addWidget(buttons);
        buttons->button(QDialogButtonBox::Cancel)->setObjectName("FlightCancel");
        connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
        connect(apply, &QPushButton::clicked, this, [this] {
            auto error = save(draft);
            if (error.isEmpty())
                accept();
            else
                issue(error);
        });
        Arr rows;
        if (logic::compile(draft, GameKind::Tiles, rows).isEmpty()) {
            auto path = plan(game, draft, rows);
            const auto actions = logic::RulePaths(draft).actions;
            for (auto &s : path.phases)
                phase->addItem(QString("%1 · Rule %2").arg(s.name).arg(actions.indexOf(s.index) + 1),
                               s.index);
        }
        int rule = 0;
        for (int i = 0; i < draft.size(); ++i) {
            const auto &n = draft[i];
            if (n.type != logic::Action) continue;
            if (n.op == "flight" && phase->findData(i) < 0)
                phase->addItem(QString("Flight · Rule %1").arg(rule + 1), i);
            if (n.op == "after")
                timer->addItem(QString("%1 → %2 · Rule %3")
                                   .arg(label(rule < rows.size() ? rows.at(rule)[0].toString() : QString()),
                                        n.value.section('=', 0, 0))
                                   .arg(rule + 1),
                               i);
            ++rule;
        }
        phase->setCurrentIndex(qMax(0, phase->findData(selected)));
        auto readDelay = [this] {
            if (timer->currentIndex() < 0) return;
            loading = true;
            delay->setValue(draft[timer->currentData().toInt()].value.section('=', 1).toInt());
            loading = false;
        };
        timer->setEnabled(timer->count() > 0);
        delay->setEnabled(timer->count() > 0);
        readDelay();
        connect(timer, &QComboBox::currentIndexChanged, this, readDelay);
        connect(delay, &QSpinBox::valueChanged, this, [this] {
            if (loading || timer->currentIndex() < 0) return;
            auto &n = draft[timer->currentData().toInt()];
            auto error = patch(n.op, n.value, {{"delayMs", delay->value()}});
            if (!error.isEmpty()) {
                issue(error);
                return;
            }
            rebuild(false);
        });
        connect(phase, &QComboBox::currentIndexChanged, this, [this] { select(); });
        connect(scrub, &QSlider::valueChanged, this, [this] { showTime(); });
        connect(wing, &QComboBox::currentIndexChanged, this, [this] { showTime(); });
        select();
    }
};
} // namespace
void open(QWidget *owner, const TileGame &game, const Graph &graph, int index,
          std::function<QString(const Graph &)> commit) {
    if (std::none_of(graph.begin(), graph.end(),
                     [](auto &n) { return n.op == "flight" && n.type == logic::Action; }))
        return;
    const auto id = QString("Flight/%1").arg(index);
    if (ToolForm::resume(owner, id)) return;
    auto *form = new Form(owner, game, graph, index, std::move(commit));
    form->setObjectName(id);
    form->present();
}
} // namespace flight_editor
