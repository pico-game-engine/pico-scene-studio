#pragma once
#include "node_canvas.hpp"
#include "item_shortcuts.hpp"
#include <QShortcut>
#include "interface_layer.hpp"
#include "studio_icons.hpp"
#include "play_media.hpp"
#include <QLabel>
#include <QListWidget>
#include "node_design.hpp"
#include "room_design.hpp"
#include <QCheckBox>
#include <QSettings>

namespace studio_nodes
{
    // Edit a copy of the graph. Every layer is an ordinary action, including
    // conditional actions. Their original wires and execution order stay intact.
    class InterfacePreview final : public QWidget
    {
    public:
        PlayState sample;
        QSet<QString> items;
        QRect handle;
        QPoint offset;
        std::function<void(QPoint)> moveLayer;
        InterfacePreview()
        {
            setMinimumSize(166, 166);
            setCursor(Qt::OpenHandCursor);
        }
        QRect screen() const
        {
            int side = qMin(width(), height());
            return {(width() - side) / 2, (height() - side) / 2, side, side};
        }
        QPoint logical(QPoint at) const { return ((at - screen().topLeft()) * (320. / screen().width())); }
        void paintEvent(QPaintEvent *) override
        {
            QPainter p(this);
            p.fillRect(rect(), palette().window());
            p.translate(screen().topLeft());
            p.scale(screen().width() / 320., screen().height() / 320.);
            auto font = p.font();
            font.setPixelSize(12);
            p.setFont(font);
            p.fillRect(0, 0, 320, 320, palette().base());
            p.setPen(palette().mid().color());
            for (int i = 0; i < 320; i += 16)
            {
                p.drawLine(i, 0, i, 320);
                p.drawLine(0, i, 320, i);
            }
            drawWidgets(p, {0, 0, 320, 320}, sample, items);
            sample.room.draw(p, sample, items);
            if (handle.isValid())
            {
                canvas_feedback::border(p, handle.adjusted(0, 0, -1, -1));
                if (dragging)
                    canvas_feedback::destination(p, QRect(2, 2, 316, 316), false);
            }
        }
        void mousePressEvent(QMouseEvent *e) override
        {
            dragging = e->button() == Qt::LeftButton && screen().contains(e->pos());
            if (!dragging)
                return;
            auto at = logical(e->pos());
            offset = handle.contains(at) ? at - handle.topLeft() : QPoint();
            moveLayer(at - offset);
        }
        void mouseMoveEvent(QMouseEvent *e) override
        {
            if (dragging && e->buttons() & Qt::LeftButton)
                moveLayer(logical(e->pos()) - offset);
        }
        bool dragging = false;
        void mouseReleaseEvent(QMouseEvent *) override
        {
            dragging = false;
            update();
        }
    };

    class InterfaceDesigner final : public QWidget
    {
        Canvas &canvas;
        Graph draft;
        QJsonArray original;
        GameKind kind = GameKind::Room;
        QComboBox type, event;
        QLineEdit signal;
        QPushButton remove{"Remove Layer"}, add{"Add layer"}, use{"Use layers"}, cancel{"Cancel"};
        InterfacePreview preview;
        LayerProperties properties;
        QListWidget layers;
        QSpinBox x, y;
        QCheckBox snap{"Snap to 8 px"}, isolate{"Solo selected layer"};
        QLabel hint;
        int current() const { return layers.currentItem() ? layers.currentItem()->data(Qt::UserRole).toInt() : -1; }
        QString label(const Node &node) const
        {
            const auto f = node.value.split('|');
            return node.op == "panel" ? f.value(0) + " · " + f.value(1) : f.value(1) + " · " + f.value(0);
        }
        void selectLayer()
        {
            int i = current();
            properties.load(i < 0 ? QString() : draft[i].op, i < 0 ? QString() : draft[i].value);
            refresh();
        }
        void message(const QString &text)
        {
            hint.setText(text);
            hint.setToolTip(text);
        }
        void refresh()
        {
            int i = current();
            remove.setEnabled(i >= 0);
            x.setEnabled(i >= 0);
            y.setEnabled(i >= 0);
            auto &state = preview.sample;
            state.hp = 72;
            state.counters.clear();
            state.room.selected = properties.selectedButton();
            state.hud.clear();
            state.room.panel.clear();
            preview.items = {"Coin", "Key", "Pass"};
            QStringList warnings;
            QMap<int, QRect> boxes;
            for (int j = 0; j < draft.size(); ++j)
            {
                const auto &node = draft[j];
                if (node.op != "hud")
                    continue;
                const auto fields = node.value.split('|');
                if (fields.size() != 5)
                    continue;
                const auto width = fields[1] == "wind" ? 96 : fields[1] == "icon" ? 18 : fields[1] == "bar" ? 104
                                                                                 : qMax(20, 8 * int(fields[2].size()));
                boxes[j] = QRect(fields[3].toInt(), fields[4].toInt(), width, 20);
                if (isolate.isChecked() && j != i)
                    continue;
                state.hud[fields[0]] = node.value;
                state.counters[fields[2]] = 3;
                if (fields[1] == "icon" || fields[1] == "item")
                    preview.items.insert(fields[2]);
            }
            preview.handle = {};
            if (i >= 0)
            {
                const auto &node = draft[i];
                bool panel = node.op == "panel";
                const auto f = node.value.split('|');
                if (panel)
                    state.room.panel = node.value;
                else if (f.size() == 5)
                    state.hud[f[0]] = node.value;
                const QSignalBlocker bx(x), by(y);
                x.setRange(0, properties.maxX());
                y.setRange(0, panel ? 102 : 300);
                x.setValue(f.value(panel ? 2 : 3).toInt());
                y.setValue(f.value(panel ? 3 : 4).toInt());
                preview.handle = boxes.value(i, QRect(x.value(), y.value(), 264, 218));
                if (!QRect(0, 0, 320, 320).contains(preview.handle))
                    warnings << "May clip at screen edge";
                for (auto it = boxes.cbegin(); it != boxes.cend(); ++it)
                    if (it.key() != i && it.value().intersects(preview.handle))
                        warnings << "Possible overlap with " + draft[it.key()].value.section('|', 0, 0);
                QSet<int> seen;
                for (int j = node.input; j >= 0 && j < draft.size() && !seen.contains(j); j = draft[j].input)
                {
                    seen << j;
                    warnings << draft[j].op + " " + draft[j].value;
                }
            }
            message(i < 0 ? "Choose an element and trigger, then add a layer." : "Drag to move. Play follows the connected conditions. " + warnings.join(" · "));

            preview.update();
        }
        void populate(int chosen)
        {
            QSignalBlocker block(layers);
            layers.clear();
            for (int i = 0; i < draft.size(); ++i)
            {
                const auto &node = draft[i];
                if (node.op != "panel" && node.op != "hud")
                    continue;
                auto *item = new QListWidgetItem(studio_icons::commandIcon(node.op == "panel" ? "Panels" : "Game Settings"), label(node), &layers);
                item->setData(Qt::UserRole, i);
                if (i == chosen)
                    layers.setCurrentItem(item);
            }
            if (layers.currentRow() < 0 && layers.count())
                layers.setCurrentRow(0);
            selectLayer();
        }
        void moveLayer(QPoint p)
        {
            int i = current();
            if (i < 0)
                return;
            auto align = [&](int v, int limit)
            { return qBound(0, snap.isChecked() ? qRound(v / 8.) * 8 : v, limit); };
            draft[i].value = properties.value(align(p.x(), x.maximum()), align(p.y(), y.maximum()));
            refresh();
            if (changed)
                changed();
        }
        void addLayer()
        {
            QString trigger = event.currentData().toString();
            if (trigger == "signal")
                trigger += ":" + signal.text().trimmed();
            auto mode = type.currentData().toString();
            const bool panel = QStringList{"menu", "dialogue", "inventory", "shop"}.contains(mode);
            QString label;
            int n = 0;
            do
                label = "layer" + QString::number(++n);
            while (std::any_of(draft.cbegin(), draft.cend(), [&](const auto &node)
                               { return node.op == "hud" && node.value.startsWith(label + "|"); }));
            QString value = label + "|" + (mode == "wind" ? "wind|right" : mode == "hud" ? "bar|HP" : mode == "counter" ? "counter|points"
                                                                                        : "text|Objective") +
                            "|8|" + QString::number(8 + (n - 1) % 12 * 24);
            if (panel)
                value = mode + "|" + type.currentText() + "|28|51|-" + (mode == "inventory" ? "" : "|Close=-");
            auto issue = appendLayer(draft, kind, trigger, panel ? "panel" : "hud", value);
            if (!issue.isEmpty())
            {
                message(issue);
                return;
            }
            populate(draft.size() - 1);
            if (changed)
                changed();
        }
        void apply()
        {
            if (encode(canvas.graph) != original)
            {
                message("Scene rules changed. Cancel and reopen UI Designer to load the new rules.");
                return;
            }
            for (int i = 0; i < draft.size(); ++i)
            {
                const auto &n = draft[i];
                if (n.op != "panel" && n.op != "hud")
                    continue;
                const auto issue = validateRules(QJsonArray{QJsonValue(QJsonArray{"start", "always", "", n.op, n.value})}, kind);
                if (!issue.isEmpty())
                {
                    for (int j = 0; j < layers.count(); ++j)
                        if (layers.item(j)->data(Qt::UserRole).toInt() == i)
                            layers.setCurrentRow(j);
                    message(issue);
                    return;
                }
            }
            if (original != encode(draft))
            {
                canvas.checkpoint();
                canvas.graph = draft;
                ++canvas.indexGeneration;
                canvas.selected.clear();
                canvas.visibleNodes.clear();
                original = encode(draft);
            }
            int i = current();
            if (i >= 0)
                canvas.selected = {i};
            canvas.refresh();
            if (changed)
                changed();
            done();
            if (i >= 0)
                canvas.focusNode(i);
        }

    public:
        QAction *snapAction()
        {
            auto *action = new QAction(snap.text(), this);
            action->setCheckable(true);
            snap.setChecked(QSettings("PicoGameEngine", "SceneStudio").value("gameplay/snapLayers", false).toBool());
            action->setProperty("preferencePath", "gameplay/snapLayers");
            action->setChecked(snap.isChecked());
            connect(action, &QAction::toggled, &snap, &QCheckBox::setChecked);
            connect(&snap, &QCheckBox::toggled, action, [action](bool on)
                    {
            action->setChecked(on);
            QSettings("PicoGameEngine","SceneStudio").setValue("gameplay/snapLayers",on); });
            return action;
        }
        bool pending() const { return encode(draft) != original; }
        std::function<void()> changed;
        QJsonObject draftData() const
        {
            return {{"base", original}, {"nodes", encode(draft)}, {"selected", current()}};
        }
        bool restoreDraft(GameKind next, const QJsonObject &data)
        {
            if (!data["nodes"].isArray() || !data["base"].isArray())
                return false;
            const auto rows = data["nodes"].toArray();
            auto recovered = decode(rows, true);
            if (recovered.size() != rows.size())
                return false;
            begin(next, true);
            original = data["base"].toArray();
            draft = std::move(recovered);
            populate(data["selected"].toInt(-1));
            if (changed)
                changed();
            return true;
        }
        std::function<void()> done;
        void chooseLayerType(bool panel)
        {
            const int index = type.findData(panel ? "menu" : "hud");
            if (index >= 0)
                type.setCurrentIndex(index);
            type.setFocus();
        }
        void begin(GameKind next, bool reset = false)
        {
            // Hidden work stays local until Use layers. Don't silently overwrite a changed graph.
            if (!reset && next == kind && encode(draft) != original)
            {
                if (encode(canvas.graph) != original)
                    message("Scene rules changed. Cancel to reload the graph.");
                return;
            }
            kind = next;
            draft = canvas.graph;
            original = encode(draft);
            type.clear();
            event.clear();
            signal.clear();
            type.addItem("Health bar", "hud");
            type.addItem("Counter", "counter");
            type.addItem("Text", "text");
            type.addItem("Wind", "wind");
            if (kind == GameKind::Room)
                for (auto name : QStringList{"Menu", "Dialogue", "Inventory", "Shop"})
                    type.addItem(name, name.toLower());
            event.addItem("Game starts", "start");
            if (kind == GameKind::Room)
                event.addItem("Interact", "interact");
            event.addItem("Signal received", "signal");
            populate(canvas.current());
        }
        InterfaceDesigner(Canvas &source, QWidget *parent) : QWidget(parent), canvas(source)
        {
            setObjectName("InterfaceDesigner");
            auto *layout = new QVBoxLayout(this);
            layout->setContentsMargins(5, 2, 5, 4);
            layout->setSpacing(3);
            auto *tools = new QHBoxLayout;
            layout->addLayout(tools);
            tools->addWidget(new QLabel("Layer"));
            tools->addWidget(&type);
            tools->addWidget(new QLabel("Trigger"));
            tools->addWidget(&event);
            signal.setPlaceholderText("Signal name");
            signal.setMaxLength(20);
            signal.setMaximumWidth(154);
            signal.hide();
            type.setObjectName("LayerType");
            event.setObjectName("LayerTrigger");
            signal.setObjectName("LayerSignal");
            add.setIcon(studio_icons::glyph(studio_icons::Mark::Add));
            add.setObjectName("AddLayer");
            tools->addWidget(&signal);
            tools->addWidget(&add);
            tools->addStretch();
            tools->addWidget(&snap);
            tools->addWidget(&isolate);
            auto *body = new QHBoxLayout;
            layout->addLayout(body, 1);
            auto *sidebar = new QVBoxLayout;
            sidebar->setSpacing(3);
            auto *heading = new QLabel("Layers in execution order");
            heading->setObjectName("PanelHeading");
            sidebar->addWidget(heading);
            layers.setObjectName("InterfaceLayers");
            layers.setMinimumWidth(196);
            layers.setIconSize({18, 18});
            sidebar->addWidget(&layers, 1);
            sidebar->addWidget(&remove);
            remove.setObjectName("RemoveLayer");
            auto erase = [this](int i)
            {
                if (i < 0 || i >= draft.size() || (draft[i].op != "panel" && draft[i].op != "hud"))
                    return;
                QSet<int> drop{i};
                auto issue = removalPlan(draft, drop);
                if (!issue.isEmpty())
                {
                    message(issue);
                    return;
                }
                removeNodes(draft, drop);
                populate(-1);
                if (changed)
                    changed();
            };
            connect(&remove, &QPushButton::clicked, this, [this, erase]
                    { erase(current()); });
            auto *del = new QShortcut(QKeySequence::Delete, &layers);
            del->setContext(Qt::WidgetShortcut);
            connect(del, &QShortcut::activated, &remove, &QPushButton::click);
            itemShortcuts(&layers, [this, erase](auto action, auto *item)
                          {
            const int i=item->data(Qt::UserRole).toInt();
            action("Edit layer properties",[this]{properties.focusLabel();});
            action({},{});
            action("Remove Layer",[this,i,id=draft.at(i).id,erase]{if(i<draft.size() && draft.at(i).id==id)erase(i);}); });
            auto *position = new QHBoxLayout;
            x.setPrefix("X   ");
            y.setPrefix("Y   ");
            x.setObjectName("LayerX");
            y.setObjectName("LayerY");
            position->addWidget(&x);
            position->addWidget(&y);
            sidebar->addLayout(position);
            body->addLayout(sidebar, 2);
            preview.setObjectName("InterfacePreview");
            preview.setToolTip("Drag the selected layer to place it on the target display.");
            body->addWidget(&preview, 3);
            body->addWidget(&properties, 4);
            auto *footer = new QHBoxLayout;
            hint.setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
            hint.setTextFormat(Qt::PlainText);
            hint.setObjectName("LayerFeedback");
            cancel.setObjectName("CancelLayers");
            cancel.setIcon(studio_icons::glyph(studio_icons::Mark::Close));
            use.setObjectName("Main");
            use.setProperty("studioApply",true);
            use.setIcon(studio_icons::glyph(studio_icons::Mark::Check));
            footer->addWidget(&hint, 1);
            footer->addWidget(&cancel);
            footer->addWidget(&use);
            layout->addLayout(footer);
            connect(&event, &QComboBox::currentIndexChanged, this, [this]
                    { signal.setVisible(event.currentData() == "signal"); });
            connect(&isolate, &QCheckBox::toggled, this, &InterfaceDesigner::refresh);
            connect(&layers, &QListWidget::currentRowChanged, this, &InterfaceDesigner::selectLayer);
            connect(&add, &QPushButton::clicked, this, &InterfaceDesigner::addLayer);
            connect(&use, &QPushButton::clicked, this, &InterfaceDesigner::apply);
            connect(&cancel, &QPushButton::clicked, this, [this]
                    {begin(kind,true);if(changed)changed();done(); });
            preview.moveLayer = [this](QPoint p)
            { moveLayer(p); };
            for (auto *spin : {&x, &y})
                connect(spin, &QSpinBox::valueChanged, this, [this]
                        { moveLayer({x.value(), y.value()}); });
            properties.changed = [this]
            {
                int i = current();
                if (i < 0)
                    return;
                draft[i].value = properties.value(qMin(x.value(), properties.maxX()), y.value());
                layers.currentItem()->setText(label(draft[i]));
                refresh();
                if (changed)
                    changed();
            };
        }
    };
}
