#include "cutscene.hpp"
#include "prop_references.hpp"
#include "project_assets.hpp"
#include "studio_icons.hpp"
#include "node_editor.hpp"
#include "flight_editor.hpp"
#include "king_workspace.hpp"
#include "king.hpp"
#include "studio_tools.hpp"
#include <QDir>
#include <QPointer>
#include <QScopedValueRollback>
#include "settings_nodes.hpp"
#include "event_dialog.hpp"
#include "node_graph.hpp"
#include "graph_checks.hpp"
#include "object_nodes.hpp"
#include "prop_trigger_editor.hpp"
#include <QStackedWidget>
#include <QTabBar>
#include "document.hpp"
#include <QComboBox>
#include <QCheckBox>
#include <QClipboard>
#include <QResizeEvent>
#include <QTabWidget>
#include <QAction>
#include <QFormLayout>
#include "tool_form.hpp"
#include <QDialogButtonBox>
#include <QSpinBox>
#include <QScrollArea>
#include <QJsonDocument>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QSettings>
#include <QShortcut>
#include <QToolButton>
#include <QTimer>
#include <QVBoxLayout>
#include <algorithm>
#include <functional>
#include <utility>
#include <type_traits>

#include "node_canvas.hpp"
#include "node_code_panel.hpp"
#include "rule_explorer.hpp"
#include "subgraph_menu.hpp"
#include "route_editor.hpp"
#include "room_design.hpp"
#include "interface_designer.hpp"
#include "function_design.hpp"
#include "adventure_design.hpp"
#include "adventure_debug.hpp"
#include "cutscene_editor.hpp"

// A wire can offer the entire action catalog. Keep it in one scrolling column.
void studio_nodes::showWirePicker(QMenu *menu, QPoint pos, QString hint, QList<WireChoice> rows)
{
    clearNodeMenu(menu);
    auto *panel = new QWidget;
    auto *layout = new QVBoxLayout(panel);
    layout->setContentsMargins(6, 6, 6, 6);
    layout->setSpacing(4);
    struct WireSearch final : QLineEdit
    {
        QListWidget *list = new QListWidget;
        void keyPressEvent(QKeyEvent *event) override
        {
            const auto key = event->key();
            if (key != Qt::Key_Up && key != Qt::Key_Down)
            {
                QLineEdit::keyPressEvent(event);
                return;
            }
            int i = list->currentRow(), count = list->count();
            for (int j = 0; j < count; ++j)
            {
                i = (i + (key == Qt::Key_Down ? 1 : count - 1)) % count;
                if (!list->item(i)->isHidden())
                {
                    list->setCurrentRow(i);
                    break;
                }
            }
        }
    };
    auto *search = new WireSearch;
    search->setPlaceholderText(hint);
    search->setAccessibleName(hint);
    auto *list = search->list;
    list->setAccessibleName("Compatible connections");
    list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    list->setFocusPolicy(Qt::NoFocus);
    layout->addWidget(search);
    layout->addWidget(list);
    const int rowHeight = list->fontMetrics().height() + 9;
    for (const auto &choice : rows)
    {
        auto *row = new QListWidgetItem(choice.title + "  ·  " + choice.detail, list);
        row->setToolTip(choice.hint);
        row->setSizeHint(QSize(0, rowHeight));
        row->setData(Qt::UserRole, choice.title);
    }
    list->setFixedHeight(qMin(9, int(rows.size())) * rowHeight + 12);
    panel->setFixedWidth(qBound(300, search->fontMetrics().horizontalAdvance("M") * 30, 420));
    auto *widget = new QWidgetAction(menu);
    widget->setDefaultWidget(panel);
    menu->addAction(widget);
    auto filter = [list](QString text)
    {
        text = text.trimmed();
        int match = -1;
        for (int i = 0; i < list->count(); ++i)
        {
            auto *item = list->item(i);
            const bool show = (item->text() + " " + item->toolTip()).contains(text, Qt::CaseInsensitive);
            item->setHidden(!show);
            if (show && (match < 0 || (item->data(Qt::UserRole).toString().compare(text, Qt::CaseInsensitive) == 0 &&
                                       list->item(match)->data(Qt::UserRole).toString().compare(text, Qt::CaseInsensitive) != 0)))
                match = i;
        }
        list->setCurrentRow(match);
        if (match >= 0)
            list->scrollToItem(list->item(match));
    };
    QObject::connect(search, &QLineEdit::textChanged, panel, filter);
    filter({});
    auto accept = [menu, list, rows = std::move(rows)]
    {
        const int row = list->currentRow();
        if (row < 0 || list->item(row)->isHidden())
            return;
        auto run = rows[row].run;
        menu->close();
        run();
    };
    QObject::connect(list, &QListWidget::itemClicked, panel, accept);
    QObject::connect(search, &QLineEdit::returnPressed, panel, accept);
    menu->popup(pos);
    search->setFocus();
}

// Project the ordered interaction records onto the same nodes, selection,
// rule index and camera used by scene rules. Room coordinates stay local
// to their hotspot so an edit elsewhere never changes the saved layout.
static logic::Graph adventureGraph(const QJsonArray &rows)
{
    using namespace logic;
    Graph graph;
    int previous = -1, offset = 0, next = 0;
    for (auto raw : rows)
    {
        const auto row = raw.toObject();
        int field = row["field"].toInt(), spot = row["spot"].toInt();
        if (previous != spot)
        {
            offset = next;
            previous = spot;
        }
        next = qMax(next, offset + (row["rule"].toInt() + 1) * 132 + 60);
        Node node{field == 0 ? Trigger : field == 1 ? Condition
                                                    : Action,
                  row["title"].toString(),
                  row["display"].toString(),
                  {row["x"].toDouble(), offset + row["y"].toDouble()},
                  row["input"].toInt(-1)};
        node.name = QString::number(spot + 1) + " · " + row["name"].toString();
        graph.append(node);
    }
    return graph;
}
QJsonArray studio_nodes::searchRules(const Scene &scene, const logic::Graph &graph, const QString &query)
{
    return RuleIndex(graph, scene).results(query);
}
QJsonArray studio_nodes::searchAdventure(const Scene &scene, const QJsonArray &rows, const QString &query)
{
    return RuleIndex(adventureGraph(rows), scene, true).results(query);
}

namespace
{
    using namespace studio_nodes;

    QPushButton *button(QString label, QBoxLayout *row, std::function<void()> fn)
    {
        auto *b = new QPushButton(label);
        b->setAutoDefault(false);
        row->addWidget(b);
        QObject::connect(b, &QPushButton::clicked, b, fn);
        return b;
    }

    class NodeWorkspace final : public NodeEditor
    {
        const Scene &scene;
        const Library &assets;
        int picking = -1;
        bool pickSecond = false;
        QLabel *lastAction = new QLabel, *sceneAction = new QLabel;
        QStackedWidget *sceneStatus = new QStackedWidget;
        void trace(int row, const PlayState *state, int breakpoint) override
        {
            if (adventure)
            {
                canvas->breakpoint = breakpoint;
                canvas->live.clear();
                canvas->executing.clear();
                if (row > 0 && row <= canvas->graph.size())
                    canvas->executing.insert(row - 1);
                canvas->update();
                return;
            }
            const auto text = state && !dirty ? state->executionLog.value(0) : QString();
            // Keep the action number under the pointer when the trace starts.
            // Scene rules already have a status row below the canvas.
            lastAction->setVisible(!text.isEmpty() && scope->currentIndex() == 1);
            sceneStatus->setCurrentWidget(text.isEmpty() ? status : sceneAction);
            if (!text.isEmpty())
            {
                const auto recent = state->executionLog.mid(0, 12).join('\n');
                for (auto *label : {lastAction, sceneAction})
                {
                    if (label->text() != text)
                        label->setText(text);
                    if (label->toolTip() != recent)
                        label->setToolTip(recent);
                }
            }
            QHash<int, QString> live;
            if (state && !dirty && canvas->isVisible())
            {
                const auto owner = explorer->activeProp();
                auto collect = [&](int i)
                {
                    if (i < 0 || i >= canvas->graph.size())
                        return;
                    auto value = liveValue(canvas->graph.at(i), *state, owner);
                    if (!value.isEmpty())
                        live.insert(i, value);
                };
                if (canvas->visibleNodes.isEmpty())
                    for (int i = 0; i < canvas->graph.size(); ++i)
                        collect(i);
                else
                    for (int i : std::as_const(canvas->visibleNodes))
                        collect(i);
            }
            if (canvas->breakpoint != breakpoint || canvas->live != live)
            {
                canvas->breakpoint = breakpoint;
                canvas->live = live;
                canvas->update();
            }
            QSet<int> path;
            const auto &graph = canvas->graph;
            if (row && !dirty && paths && std::abs(qint64(row)) <= paths->actions.size())
            {
                const int action = paths->actions.at(std::abs(row) - 1);
                const int leaf = row < 0 ? paths->alternatives.value(graph.at(action).input, action) : action;
                for (int k = leaf; k >= 0 && k < graph.size() && !path.contains(k); k = graph[k].input)
                    path.insert(k);
            }
            object->trace(path);
            if (!path.isEmpty())
            {
                canvas->pulse = (canvas->pulse + 1) % 8;
                canvas->update();
            }
            if (path != canvas->executing)
            {
                canvas->executing = path;
                canvas->update();
            }
        }
        QString propName(const QString &value) const
        {
            if (value.contains('|'))
            {
                const auto arg = value.section('|', 1);
                const auto spec = prop_trigger::Spec::read(value);
                if (!prop_trigger::definition(spec.kind).key.isEmpty() && spec.value() == value)
                    return spec.label() + " · " + propName(spec.owner) + (QUuid(spec.arg).isNull() ? QString() : " / " + propName(spec.arg));
                return propName(value.section('|', 0, 0)) + " · " + (QUuid(arg).isNull() ? arg : propName(arg));
            }
            if (value.isEmpty())
                return "Pick prop";
            const int i = scene.objectIndex(QUuid(value));
            if (i < 0)
                return "Missing prop";
            const auto &obj = scene.objects[i];
            const auto asset = assets.constFind(obj.asset);
            const auto label = !obj.instanceName.isEmpty() ? obj.instanceName : asset != assets.end() ? asset->name
                                                                                                      : obj.asset;
            return QString("%1 · %2").arg(i + 1).arg(label);
        }
        bool eligible(int node, int i) const
        {
            return scene.canOpen(-1, i) && (!interactionTrigger(canvas->graph[node].op) || !scene.objects[i].event.trigger.isEmpty());
        }
        bool pickTarget(int i) override
        {
            if (picking < 0)
                return object->pickOpenTarget(i);
            if (i == -1 || scope->currentIndex() != 0 || !isVisible())
            {
                picking = -1;
                describeRules();
                return i == -1;
            }
            if (!eligible(picking, i))
            {
                status->setText(interactionTrigger(canvas->graph[picking].op) ? "Pick a prop with a Touch or Interact event. Esc cancels." : "Pick a free prop. Esc cancels.");
                return true;
            }
            canvas->checkpoint();
            auto &node = canvas->graph[picking];
            const auto id = scene.objects[i].id.toString(QUuid::WithoutBraces);
            if (pickSecond && (node.op == "collision" || node.op == "attach"))
                node.value = node.value.section('|', 0, 0) + "|" + id;
            else
                node.value = id + (node.value.contains('|') ? "|" + node.value.section('|', 1) : QString());
            assignValue(canvas->graph, picking, node.value);
            pickSecond = false;
            picking = -1;
            canvas->refresh();
            return true;
        }
        GameKind kind = GameKind::Room;
        QJsonArray initial, sourceRules, sourceLayout;
        QHBoxLayout *bar = new QHBoxLayout;
        QBoxLayout *bottom = new QHBoxLayout;
        QList<QToolButton *> tools;
        QToolButton *more = new QToolButton;
        QMenu *menu = new QMenu(this);
        QTabWidget *side = new QTabWidget;
        QBoxLayout *body = new QHBoxLayout;
        QPushButton *applyButton, *revertButton;
        QTabBar *scope = new QTabBar;
        QWidget *switcher = new QWidget;
        QStackedWidget *pages = new QStackedWidget;
        ObjectNodes *object;
        SettingsNodes *gameSettings;
        QString manifestPath;
        QLabel *settingsHint;
        void loadSettings()
        {
            const auto error = gameSettings->reload(manifestPath);
            settingsHint->setText(error.isEmpty() ? (manifestPath.isEmpty() ? "Clear Has item to hide the indicator." : "The item indicator applies to the whole project.") : error);
            gameSettings->changed();
        }
        QPushButton *frameObject;
        QToolButton *expandButton = new QToolButton;
        bool dirty = false;
        bool live = false;
        QLabel *feedback = new QLabel;
        QString sceneIssue, flowIssue;
        QTimer flowDelay;
        void showFeedback()
        {
            const bool flow = scope->currentIndex() == 2;
            const auto issue = flow ? flowIssue : sceneIssue;
            const bool blocked = !issue.isEmpty();
            const bool visible = (flow || scope->currentIndex() == 0) && (live || blocked);
            feedback->setVisible(visible);
            if (!visible)
                return;
            const auto message = blocked ? (flow ? "Game Flow · " : "Rule changes blocked · ") + issue : flow ? (flowEditor->pending() ? (flowDelay.isActive() ? "Checking Game Flow…" : "Live preview · Play Game uses this draft. Save Flow to keep it.") : "Live updates · Game Flow")
                                                                                                     : dirty  ? "Live updates · Finish editing to validate."
                                                                                                              : "Live rules · New events use these rules. Restart Play for startup changes.";
            if (feedback->text() == message)
                return;
            feedback->setText(message);
            feedback->setToolTip(message);
            feedback->setStyleSheet(blocked ? "background:#502d25;color:#ffe1c1;padding:4px;" : "background:#183c37;color:#c0f7df;padding:4px;");
        }

        QString validateDraft(QJsonArray &rows, int *node = nullptr) const
        {
            auto issue = compile(canvas->graph, kind, rows, node);
            if (issue.isEmpty() && checkLinkedAudio)
                issue = checkLinkedAudio(encode(canvas->graph));
            return issue.isEmpty() && kind != GameKind::Arena ? scene.checkTargets(rows) : issue;
        }
        bool editingArgument = false;
        bool standalone = true;
        Canvas *canvas = new Canvas;
        CodePanel *codePanel = new CodePanel;
        QStackedWidget *ruleStack = new QStackedWidget;
        bool codePending() const override { return ruleStack->currentWidget() == codePanel && codePanel->dirty(); }
        RuleExplorer *explorer = new RuleExplorer(*canvas, scene);
        QUuid codeObject;
        bool revealGraph()
        {
            showSceneRules();
            if (ruleStack->currentWidget() != codePanel) return true;
            if (codePending())
            {
                codePanel->report("Apply or Cancel the current draft before opening another rule.");
                codePanel->setFocus();
                return false;
            }
            codePanel->clear();
            ruleStack->setCurrentIndex(0);
            setFocusProxy(canvas);
            canvas->setFocus();
            return true;
        }
        SubgraphMenu *subgraphMenu = new SubgraphMenu(*canvas, *explorer, this);
        InterfaceDesigner *designer;
        QLabel *status = new QLabel;
        PresetBrowser *presets = new PresetBrowser;
        QSettings settings{"PicoGameEngine", "SceneStudio"};
        QJsonObject groups;
        static constexpr auto libraryKey = "gameplay/nodeGroups";

        QPointer<king::Workspace> adventure;
        QJsonArray adventureRows;
        QList<Preset> adventureBlocks;
        std::function<void(bool)> configureScope;
        QLabel *adventureTitle = nullptr, *adventureValue = nullptr;
        QAction *frameCommand = nullptr;
        QPushButton *adventureEdit = nullptr, *adventureStep = nullptr, *adventureReply = nullptr;
        bool syncingAdventure = false;

        void setNodeGrid(int step) override
        {
            if (!validGrid(step))
                return;
            nodeGrid = step;
            canvas->snapStep = snapNodes->isChecked() ? step : 0;
            snapNodes->setToolTip(QString("Snap the dragged node to a %1-unit grid. Other selected nodes keep their spacing.").arg(step));
            canvas->update();
        }

        QJsonObject selectLinked(int index, const QString &direction, bool preview) override
        {
            if (index < 0 || index >= canvas->graph.size())
                return {{"error", "Choose a node first."}};
            if (direction != "only" && direction != "upstream" && direction != "downstream")
                return {{"error", "Choose only, upstream or downstream."}};
            const auto group = direction == "only" ? QSet<int>{index} : linkedNodes(canvas->graph, index, direction == "downstream");
            QJsonArray indices;
            for (int i = 0; i < canvas->graph.size(); ++i)
                if (group.contains(i))
                    indices.append(i);
            if (!preview)
            {
                if (!revealGraph()) return {{"error", "Apply or Cancel the current code draft first."}};
                if (canvas->current() != index || !canvas->shown(index) || direction == "only")
                    explorer->locate(index);
                canvas->selected = group;
                canvas->refresh();
                if (direction == "only")
                    canvas->focusNode(index);
                else
                    canvas->report(QString("%1 nodes selected, including the starting node.").arg(group.size()));
                canvas->setFocus();
            }
            return {{"indices", indices}, {"preview", preview}};
        }

        static QJsonArray matchingNodes(const QJsonArray &rows, const QString &query)
        {
            const auto words = query.simplified().split(' ', Qt::SkipEmptyParts);
            QJsonArray matches;
            for (QJsonValue v : rows)
            {
                const auto row = v.toObject();
                const auto text = row["room"].toString() + " " + row["level"].toString() + " " + row["branch"].toString() +
                                  " " + row["operation"].toString() + " " + row["value"].toString() + " " + row["note"].toString();
                if (std::all_of(words.begin(), words.end(), [&](const QString &word)
                                {
                if(word.startsWith('#') && word.mid(1).toInt()>0)return row["number"]==word.mid(1).toInt();
                return text.contains(word,Qt::CaseInsensitive); }))
                    matches.append(row);
            }
            return matches;
        }

        static QJsonArray describeNodes(const QString &path, const Scene &level, const Graph &graph)
        {
            const bool room = !level.adventure.isEmpty();
            const RuleIndex index(graph, level, room);
            const auto name = level.adventure["name"].toString(QFileInfo(path).completeBaseName());
            QJsonArray rows;
            int order = 0;
            for (int i = 0; i < graph.size(); ++i)
            {
                const auto &n = graph[i];
                QJsonObject row{{"room", path}, {"level", name}, {"index", i}, {"branch", index.branch(i).heading}, {"operation", room ? n.op : caption(n.op)}, {"value", room ? n.value : displayValue(n)}};
                if (room)
                    row["adventure"] = true;
                if (room || n.type == Action)
                    row["number"] = ++order;
                // Rules-only scenes and projected interactions have no persistent node IDs.
                if (!room && !level.nodeLayout.isEmpty())
                    row["nodeId"] = n.id.toString(QUuid::WithoutBraces);
                if (!n.note.isEmpty())
                    row["note"] = n.note;
                if (!room && propReference(n.op))
                {
                    QStringList names;
                    for (auto id : prop_refs::targets(n.op, n.value))
                    {
                        const auto label = index.objects.value(level.objectIndex(id));
                        if (!label.isEmpty())
                            names << label;
                    }
                    if (!names.isEmpty())
                        row["value"] = names.join(", ");
                }
                rows.append(row);
            }
            return rows;
        }

        QJsonObject projectNodes(const QString &query) const override
        {
            return collectProjectNodes(query, {});
        }
        QJsonObject collectProjectNodes(const QString &query, const QString &onlyRoom) const
        {
            QJsonArray results, errors;
            if (manifestPath.isEmpty() || !currentRoom)
                return {{"error", "Open a project to search all rooms."}};
            const auto active = currentRoom();
            const auto folder = QFileInfo(manifestPath).absoluteDir();
            QJsonArray destinations;
            bool haveRooms = false;
            for (const auto &path : projectScenes(manifestPath))
            {
                if (!onlyRoom.isEmpty() && path != onlyRoom)
                    continue;
                Scene disk;
                Graph saved;
                if (path != active)
                {
                    auto copy = assets;
                    auto issue = readSceneFile(folder.filePath(path), copy, disk);
                    if (!issue.isEmpty())
                    {
                        errors.append(QJsonObject{{"room", path}, {"error", issue}});
                        continue;
                    }
                    if (!disk.adventure.isEmpty())
                    {
                        if (!haveRooms)
                        {
                            haveRooms = true;
                            destinations = king::roomList(manifestPath, issue);
                            if (!issue.isEmpty())
                                errors.append(QJsonObject{{"room", path}, {"error", issue}});
                        }
                        saved = adventureGraph(king::graph(disk.adventure, destinations)["nodes"].toArray());
                    }
                    else
                        saved = sceneGraph(disk.nodeLayout, disk.tiles ? disk.tiles->rules : disk.rules,
                                           disk.tiles ? GameKind::Tiles : disk.arena ? GameKind::Arena
                                                                                     : GameKind::Room);
                }
                const auto rows = path == active ? describeNodes(path, scene, canvas->graph) : describeNodes(path, disk, saved);
                for (auto result : matchingNodes(rows, query))
                    results.append(result);
            }
            return {{"results", results}, {"errors", errors}};
        }

        QLineEdit *projectQuery = new QLineEdit;
        QTreeWidget *projectRows = new QTreeWidget;
        QLabel *projectSummary = new QLabel;
        QJsonObject catalog;

        void showResult(const QJsonObject &chosen, bool edit, bool debug = false)
        {
            if (chosen.isEmpty())
                return;
            const auto path = chosen["room"].toString();
            const int index = chosen["index"].toInt(-1);
            auto stale = [this]
            {
                projectSummary->setText("Result changed");
                projectSummary->setToolTip("Press Ctrl+Shift+F to refresh project results.");
            };
            // Re-read just the destination. Never navigate on a stale row, even
            // when a room or graph was replaced while its menu was open.
            if (path.isEmpty() || !collectProjectNodes({}, path)["results"].toArray().contains(chosen))
                return stale();
            if (!revealRoom || !revealRoom(path))
                return;
            if (!currentRoom || currentRoom() != path || index < 0 || index >= canvas->graph.size() ||
                describeNodes(path, scene, canvas->graph).at(index) != chosen)
                return stale();
            selectLinked(index, "only", false);
            if (debug && canvas->chain && canvas->chain->debug)
                canvas->chain->debug(index);
            else if (edit)
                openNodeEditor(index);
            // Opening a different room rebuilds the docks. Restore the selected
            // match after the tree has its final viewport height.
            QTimer::singleShot(0, projectRows, [this]
                               {
            if(auto *item=projectRows->currentItem())projectRows->scrollToItem(item); });
        }
        void filterProject()
        {
            auto *current = projectRows->currentItem();
            const auto previous = current ? current->data(0, Qt::UserRole) : QVariant();
            projectRows->clear();
            const auto rows = matchingNodes(catalog["results"].toArray(), projectQuery->text());
            for (QJsonValue v : rows)
            {
                const auto number = v["number"].isDouble() ? QString("  #%1").arg(v["number"].toInt()) : QString();
                const auto step = v["operation"].toString() + " · " + v["value"].toString().simplified();
                const auto heading = v["level"].toString() + number + " · " + v["branch"].toString();
                auto *item = new QTreeWidgetItem(projectRows, {heading + "\n" + step});
                item->setData(0, Qt::UserRole, v.toObject());
                item->setToolTip(0, (v["room"].toString() + "\n" + heading + "\n" + step).toHtmlEscaped());
                if (previous == item->data(0, Qt::UserRole))
                    projectRows->setCurrentItem(item);
            }
            if (!projectRows->currentItem())
                projectRows->setCurrentItem(projectRows->topLevelItem(0));
            if (auto *item = projectRows->currentItem())
                projectRows->scrollToItem(item);
            QStringList errors;
            if (catalog.contains("error"))
                errors << catalog["error"].toString();
            for (QJsonValue error : catalog["errors"].toArray())
                errors << error["room"].toString() + " · " + error["error"].toString();
            const auto summary = QString("%1 found").arg(rows.size());
            projectSummary->setText(errors.isEmpty() ? summary : QString("%1 errors").arg(errors.size()));
            projectSummary->setToolTip(errors.isEmpty() ? projectRows->toolTip() : summary + "\n" + errors.join('\n'));
        }
        void setupProjectSearch()
        {
            auto *view = new QWidget;
            auto *layout = new QVBoxLayout(view);
            layout->setContentsMargins(0, 0, 0, 0);
            layout->setSpacing(2);
            view->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Ignored);
            projectQuery->setObjectName("ProjectNodeQuery");
            projectQuery->setAccessibleName("Find project nodes");
            projectQuery->setPlaceholderText("Project · room, item or #…");
            projectQuery->setClearButtonEnabled(true);
            projectQuery->setToolTip("Search all rooms. Ctrl+Shift+F refreshes results. Esc or Ctrl+F returns to local search.");
            auto *local = projectQuery->addAction(studio_icons::glyph(studio_icons::Mark::Return), QLineEdit::LeadingPosition);
            local->setText("Back to local search (Esc)");
            local->setToolTip(local->text());
            connect(local, &QAction::triggered, this, [this]
                    { explorer->findLocal(); });
            layout->addWidget(projectQuery);
            projectRows->setObjectName("ProjectNodeResults");
            projectRows->setAccessibleName("Matching project nodes");
            projectRows->setHeaderHidden(true);
            projectRows->setRootIsDecorated(false);
            projectRows->setUniformRowHeights(true);
            projectRows->setToolTip("F3 next · Shift+F3 previous · Enter or double-click to show · Right-click or Shift+F10 to edit");
            auto *row = new QHBoxLayout;
            projectSummary->setObjectName("ProjectNodeSummary");
            projectSummary->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
            // A wrapping label forces the outer dock to scroll instead of the results.
            projectSummary->setTextFormat(Qt::PlainText);
            row->addWidget(projectSummary, 1);
            auto *show = new QPushButton("Show");
            show->setToolTip("Show in graph (Enter)");
            show->setAccessibleName("Show in graph");
            auto *edit = new QPushButton("Edit…");
            edit->setAccessibleName("Edit node");
            for (auto *button : {show, edit})
            {
                button->setEnabled(false);
                row->addWidget(button);
                connect(button, &QPushButton::clicked, this, [this, button, edit]
                        {
                if(auto *item=projectRows->currentItem())showResult(item->data(0,Qt::UserRole).toJsonObject(),button==edit); });
            }
            layout->addLayout(row);
            layout->addWidget(projectRows, 1);
            connect(projectRows, &QTreeWidget::currentItemChanged, this, [show, edit](auto *item)
                    {
            show->setEnabled(item);edit->setEnabled(item); });
            connect(projectRows, &QTreeWidget::itemActivated, this, [this](auto *item)
                    { showResult(item->data(0, Qt::UserRole).toJsonObject(), false); });
            itemShortcuts(projectRows, [this](auto add, auto *item)
                          {
            const auto result=item->data(0,Qt::UserRole).toJsonObject();
            add("Show in graph",[this,result]{showResult(result,false);});
            if(result["adventure"].toBool())
                add("Debug from this node",[this,result]{showResult(result,false,true);});
            add("Edit "+result["operation"].toString()+"…",[this,result]{showResult(result,true);}); });
            connect(projectQuery, &QLineEdit::textChanged, this, [this]
                    { filterProject(); });
            connect(projectQuery, &QLineEdit::returnPressed, show, &QPushButton::click);
            auto *down = new QShortcut(Qt::Key_Down, projectQuery);
            down->setContext(Qt::WidgetShortcut);
            connect(down, &QShortcut::activated, projectRows, [this]
                    { projectRows->setFocus(); });
            explorer->installProjectSearch(view, projectQuery, projectRows);
        }
        void findAcrossRooms()
        {
            if (revealPanel)
                revealPanel();
            if (!revealGraph()) return;
            catalog = projectNodes({});
            filterProject();
            explorer->findProject();
        }

        bool canReply(int i) const
        {
            auto node = adventureRows.at(i).toObject();
            while (i >= 0 && node["field"] != 0)
                node = adventureRows.at(--i).toObject();
            return i >= 0 && node["op"] != "use";
        }

        void describeAdventure()
        {
            int i = canvas->current();
            auto node = adventureRows.at(i).toObject();
            adventureEdit->setEnabled(!node.isEmpty());
            adventureEdit->setText(node["op"] == "say" ? "Edit Dialogue…" : "Edit node…");
            adventureReply->setEnabled(canReply(i));
            adventureStep->setEnabled(!node.isEmpty());
            adventureTitle->setText(node.isEmpty() ? "Select one step" : node["name"].toString() + " · " + node["title"].toString());
            adventureValue->setText(node["display"].toString().replace('|', '\n'));
            status->setText(node.isEmpty() ? "Choose an interaction or add a hotspot." : QString("%1 · %2   /   %3").arg(node["spot"].toInt() + 1).arg(node["name"].toString(), node["title"].toString()));
        }

        void insertAdventure(int i, const QString &op)
        {
            if (!adventure)
                return;
            if (op == "hotspot")
            {
                adventure->addHotspot();
                return;
            }
            auto node = adventureRows.at(i).toObject();
            if (node.isEmpty())
            {
                status->setText("Choose a step on the action to extend, or add a hotspot.");
                return;
            }
            if (op == "reply" && !canReply(i))
            {
                status->setText("Select a conversation action to add a reply.");
                return;
            }
            if (op == "choice")
                adventure->addChoice(node["spot"].toInt());
            else
                adventure->nodeDialog(node, true, op);
        }

        void changeAdventure(const QJsonObject &args)
        {
            auto draft = scene.adventure;
            auto issue = king::changeNode(draft, adventure->rooms(), "graph.update_node", args);
            if (issue.isEmpty())
                adventure->applyNodes(draft);
            else
                status->setText(issue);
        }

        void loadAdventure(bool reset)
        {
            if (syncingAdventure || !adventure)
                return;
            QScopedValueRollback<bool> lock(syncingAdventure, true);
            const auto data = king::graph(scene.adventure, adventure->rooms());
            const auto rows = data["nodes"].toArray();
            const auto target = adventure->actionTarget();
            const int chosen = canvas->current();
            const auto prior = adventureRows.at(chosen).toObject();
            const bool same = prior["spot"] == target.x() && prior["rule"] == target.y();
            if (reset)
            {
                adventureBlocks.clear();
                auto block = [this](QString category, QString title, QString op, QString hint)
                {
                    Preset p{title, category, hint};
                    p.block = category == "Triggers" ? Trigger : category == "Conditions" ? Condition
                                                                                          : Action;
                    p.op = op;
                    adventureBlocks.append(p);
                    auto *action = menu->addAction(title, this, [this, op]
                                                   { insertAdventure(canvas->current(), op); });
                    action->setToolTip(hint);
                };
                block("Triggers", "Add hotspot…", "hotspot", "Create an interaction in this room.");
                block("Triggers", "Add action…", "choice", "Add another choice to the selected hotspot.");
                block("Triggers", "Add reply…", "reply", "Offer a response after the selected action finishes.");
                block("Actions", "Edit dialogue…", "dialogue", "Choose speakers, expressions, repeat lines and inventory behaviour.");
                for (auto entry : data["catalog"].toArray())
                {
                    auto operation = entry.toObject();
                    int field = operation["field"].toInt();
                    if (field != 1 && field != 2)
                        continue;
                    block(field == 1 ? "Conditions" : "Actions", operation["title"].toString(), operation["op"].toString(),
                          field == 1 ? "Check a requirement before the dialogue." : "Apply an effect after the dialogue.");
                }
                refreshLibrary();
                presets->resetFilter();
                side->setCurrentIndex(rows.isEmpty() ? 0 : 1);
            }
            const bool rebuild = reset || rows != adventureRows;
            if (!reset && rebuild && rows.size() == adventureRows.size())
            {
                // Moving nodes (including Undo) keeps the current search, selection and camera.
                auto previous = adventureRows;
                for (int i = 0; i < rows.size(); ++i)
                {
                    auto row = previous.at(i).toObject();
                    auto next = rows.at(i).toObject();
                    row["x"] = next["x"];
                    row["y"] = next["y"];
                    previous[i] = row;
                }
                if (previous == rows)
                {
                    adventureRows = rows;
                    const auto layout = adventureGraph(rows);
                    for (int i = 0; i < layout.size(); ++i)
                        canvas->graph[i].pos = layout[i].pos;
                    canvas->update();
                    return;
                }
            }
            if (rebuild)
            {
                adventureRows = rows;
                canvas->graph = adventureGraph(rows);
                canvas->undo.clear();
                canvas->redo.clear();
                canvas->selected.clear();
                canvas->visibleNodes.clear();
                explorer->reset();
            }
            if (!rebuild && same)
                return;
            int selection = -1;
            for (int i = 0; i < rows.size(); ++i)
            {
                auto row = rows.at(i).toObject();
                if (row["spot"] != target.x() || row["rule"] != target.y())
                    continue;
                if (selection < 0)
                    selection = i;
                if (same && row["field"] == prior["field"] && row["token"] == prior["token"])
                {
                    selection = i;
                    break;
                }
            }
            if (selection >= 0)
                explorer->locate(selection);
            else
            {
                canvas->selected.clear();
                canvas->frameAll();
            }
            canvas->refresh();
        }

        void setAdventure(king::Workspace *room) override
        {
            if (adventure)
                adventure->selectionChanged = {};
            adventure = room;
            canvas->executing.clear();
            canvas->live.clear();
            canvas->breakpoint = 0;
            adventureRows = {};
            canvas->chain.reset();
            configureScope(room != nullptr);
            if (!room)
                return;
            room->selectionChanged = [this]
            { loadAdventure(false); };
            auto &chain = canvas->chain.emplace();
            chain.insert = [this](int i, QString op)
            { insertAdventure(i, op); };
            chain.edit = [this](int i)
            {
                if (adventure && i >= 0 && i < adventureRows.size())
                    adventure->nodeDialog(adventureRows.at(i).toObject(), false);
            };
            chain.add = [this](int i)
            { insertAdventure(i, {}); };
            chain.debug = [this](int i)
            {if(adventure && adventure->debugger)adventure->debugger->start(i); };
            chain.remove = [this](int i)
            {if(adventure)adventure->removeNode(adventureRows.at(i).toObject()); };
            chain.accepts = [this](int a, int b)
            {
                return king::compatible(adventureRows.at(a).toObject(), adventureRows.at(b).toObject());
            };
            chain.connect = [this](int a, int b)
            { changeAdventure({{"index", b}, {"input", a}}); };
            chain.moved = [this]
            {
                auto draft = scene.adventure;
                const auto before = adventureGraph(adventureRows);
                for (int i : canvas->selected)
                {
                    auto delta = canvas->graph[i].pos - before[i].pos;
                    auto row = adventureRows.at(i).toObject();
                    auto issue = king::changeNode(draft, adventure->rooms(), "graph.update_node", {{"index", i}, {"x", row["x"].toDouble() + delta.x()}, {"y", row["y"].toDouble() + delta.y()}});
                    if (!issue.isEmpty())
                    {
                        canvas->graph = before;
                        canvas->update();
                        status->setText(issue);
                        return;
                    }
                }
                adventure->applyNodes(draft);
            };
            chain.menu = [this](int i, QPoint point)
            {
                canvas->selected.clear();
                if (i >= 0)
                    canvas->selected = {i};
                canvas->refresh();
                QMenu choices(this);
                if (i >= 0)
                {
                    auto title = adventureRows.at(i).toObject()["title"].toString();
                    choices.addAction("Edit " + title + "…", canvas, [this, i]
                                      { canvas->editNode(i); });
                    if (adventure && adventure->debugger)
                    {
                        choices.addAction("Debug from this node", canvas, [this, i]
                                          { canvas->chain->debug(i); });
                        choices.addAction(canvas->breakpoint == i + 1 ? "Clear breakpoint" : "Set breakpoint",
                                          canvas, [this, i]
                                          { canvas->toggleBreakpoint(canvas->breakpoint == i + 1 ? 0 : i + 1); });
                    }
                    choices.addAction("Add step…", canvas, [this, i]
                                      { insertAdventure(i, {}); });
                    if (adventureRows.at(i).toObject()["op"] != "say")
                        choices.addAction("Edit dialogue…", canvas, [this, i]
                                          { insertAdventure(i, "dialogue"); });
                    if (adventure && adventure->openCutscene)
                        choices.addAction("Edit cutscene…", canvas, [this, i]
                                          {
                    auto target=adventureRows.at(i).toObject();
                    adventure->openCutscene(target["spot"].toInt(),target["rule"].toInt()); });
                    if (canReply(i))
                        choices.addAction("Add reply…", canvas, [this, i]
                                          { insertAdventure(i, "reply"); });
                    choices.addAction("Add action…", canvas, [this, i]
                                      { insertAdventure(i, "choice"); });
                    choices.addAction("Remove " + title + "…", canvas, [this, i]
                                      { canvas->chain->remove(i); });
                    choices.addSeparator();
                }
                choices.addAction(sceneCommands.first());
                choices.addAction(frameCommand);
                choices.exec(point);
            };
        }

        auto graphTarget() const
        {
            return [this, project = manifestPath, room = currentRoom ? currentRoom() : QString(),
                    selection = canvas->selected, before = encode(canvas->graph)]
            {
                return !adventure && manifestPath == project && (!currentRoom || currentRoom() == room) &&
                       canvas->selected == selection && encode(canvas->graph) == before;
            };
        }
        void pickStep(int source, QUuid id, QString outcome, int delay, QString op = {}, QString clip = {}, bool fromCode = false)
        {
            auto error = [this, fromCode](QString text) {
                if (fromCode) codePanel->report(text);
                else status->setText(text);
            };
            if (fromCode && (ruleStack->currentWidget() != codePanel || !codePanel->matches(canvas->graph) ||
                             sourceRules != rules() || sourceLayout != scene.nodeLayout))
            {
                error("Rule changed. Reopen Edit Code.");
                return;
            }
            const auto &working = fromCode ? codePanel->workingGraph() : canvas->graph;
            const int prop = scene.objectIndex(id);
            if (!id.isNull() && (prop < 0 ||
                                 (interactionTrigger(outcome) && scene.objects[prop].event.trigger.isEmpty())))
                return;
            if (op.isEmpty())
            {
                const auto options = source >= 0 ? stepActions(working, source, delay, canvas->catalog) : canvas->catalog.actionsFor(outcome);
                if (options.isEmpty())
                {
                    error("Choose a connected Action or Else, or an available branch.");
                    return;
                }
                const auto token = prop >= 0 ? scene.objects[prop].editor : nullptr;
                const auto valid = graphTarget();
                const auto draft = fromCode ? encode(working) : QJsonArray{};
                QList<WireChoice> rows;
                for (const auto &item : options)
                    rows.append({caption(item), "Action", studio_hints::operation(item), [=]
                    {
                        if (!valid() || (fromCode && draft != encode(codePanel->workingGraph())) || (prop >= 0 && (scene.objectIndex(id) != prop || scene.objects[prop].editor != token)))
                        {
                            error("Branch changed. Choose the action again.");
                            return;
                        }
                        pickStep(source, id, outcome, delay, item, {}, fromCode);
                    }});
                auto *list = new QMenu(this);
                list->setAttribute(Qt::WA_DeleteOnClose);
                showWirePicker(list, QCursor::pos(), "Search actions", std::move(rows));
                return;
            }
            auto next = working;
            int index = -1;
            auto issue = subgraphs::addStep(next, source, op, branchStepValue(next, source, op, id, clip), delay, index, id, outcome);
            if (!issue.isEmpty())
            {
                error(issue);
                return;
            }
            if (fromCode)
            {
                // Branch extraction can create several helper nodes. None of
                // them belong to the canvas or live scene until Apply.
                codePanel->appended(next, index);
                return;
            }
            canvas->checkpoint();
            canvas->graph = std::move(next);
            canvas->selected = {index};
            canvas->refresh();
            locateNode(index, id);
        }

        QUuid selectedProp;
        void addObjectTrigger(QUuid owner, QString key) override
        {
            object->configureTrigger(owner, -1, key);
        }
        void removeObjectTrigger(int index) override
        {
            if (index < 0 || index >= canvas->graph.size() || canvas->graph[index].op != "watch")
                return;
            auto issue = object->removeLinked({index});
            if (!issue.isEmpty())
                status->setText(issue);
            object->refreshRules();
        }
        void sceneTrigger(TriggerRequest request, std::optional<Preset> preset = {}, std::optional<QUuid> target = {})
        {
            if (kind != GameKind::Room || request.index >= canvas->graph.size() || request.input >= canvas->graph.size())
                return;
            QUuid owner = target.value_or(selectedProp);
            if (request.index >= 0)
            {
                const auto &n = canvas->graph[request.index];
                if (propReference(n.op))
                    owner = QUuid(n.value.section('|', 0, 0));
            }
            const auto before = encode(canvas->graph);
            const auto first = int(canvas->graph.size());
            const auto rows = sourceRules, layout = sourceLayout;
            triggerEditor(this, scene, assets, owner, manifestPath, canvas->graph, request, [=](Graph next) -> QString
                          {
            if(before!=encode(canvas->graph) || rows!=rules() || layout!=scene.nodeLayout || kind!=GameKind::Room)
                return "Scene changed. Reopen this trigger.";
            if(before==encode(next))return {};
            canvas->checkpoint();
            canvas->graph=std::move(next);
            const int root=request.index>=0?request.index:first;
            canvas->selected={root};
            if(!canvas->visibleNodes.isEmpty())
                for(int i=first;i<canvas->graph.size();++i)canvas->visibleNodes.insert(i);
            canvas->refresh();
            if(request.index<0)canvas->frame();
            if(preset)presets->used(*preset);
            return {}; });
        }

        void refreshLibrary() override
        {
            if (adventure)
            {
                presets->setEntries(adventureBlocks);
                return;
            }
            auto entries = blocks(kind) + sceneLibrary(kind, manifestPath, groups);
            if (kind != GameKind::Tiles)
                entries.append(object->libraryEntries());
            presets->setEntries(entries);
        }

        void insertGroup(const Preset *entry, bool configure = false)
        {
            if (!entry || !entry->available)
                return;
            // Applying a group can synchronously rebuild the browser.
            const auto copy = *entry;
            if (adventure)
            {
                insertAdventure(canvas->current(), copy.op);
                return;
            }
            if (copy.op == "watch")
            {
                sceneTrigger({copy.triggerKind}, copy);
                return;
            }
            if (copy.block >= 0)
            {
                canvas->insertBlock(Type(copy.block), copy.op);
            }
            else if (copy.object())
            {
                object->useOnProp(copy, [this, copy]
                                  {scope->setCurrentIndex(1);presets->used(copy); });
                return;
            }
            else
            {
                auto part = decode(copy.data.toArray());
                if (configure)
                {
                    configureGroup(copy, std::move(part));
                    return;
                }
                canvas->append(std::move(part), copy.name);
            }
            presets->used(copy);
        }

        void configureGroup(const Preset &preset, Graph graph)
        {
            auto &dialog = *new ToolForm(this);
            auto &part = dialog.keep<Graph>(std::move(graph));
            dialog.setWindowTitle("Configure · " + preset.name);
            auto *layout = new QVBoxLayout(&dialog);
            auto *hint = new QLabel(preset.description);
            hint->setWordWrap(true);
            layout->addWidget(hint);
            auto *scroll = new QScrollArea;
            scroll->setFrameShape(QFrame::NoFrame);
            scroll->setWidgetResizable(true);
            auto *fields = new QWidget;
            auto *form = new QFormLayout(fields);
            form->setContentsMargins(0, 0, 0, 0);
            scroll->setWidget(fields);
            layout->addWidget(scroll);
            auto usesItem = [](const QString &op)
            { return op == "has" || op == "lacks" || op == "give" || op == "take"; };
            for (auto &node : part)
            {
                if (!node.takesValue())
                    continue;
                const auto label = caption(node.op);
                if (node.op == "score" || node.op == "shield" || node.op == "heal")
                {
                    auto *number = new QSpinBox;
                    if (node.op == "heal")
                        number->setRange(1, 50);
                    else
                        number->setRange(0, 400);
                    number->setValue(node.value.toInt());
                    form->addRow(label, number);
                    connect(number, &QSpinBox::valueChanged, &dialog, [&node](int v)
                            { node.value = QString::number(v); });
                }
                else if (propReference(node.op))
                {
                    auto targetBox = [&](int field)
                    {
                        auto *targets = new QComboBox;
                        targets->setPlaceholderText("Select prop");
                        for (int j = 0; j < scene.objects.size(); ++j)
                        {
                            const auto &obj = scene.objects[j];
                            if (!scene.canOpen(-1, j) || (interactionTrigger(node.op) && obj.event.trigger.isEmpty()))
                                continue;
                            const auto id = obj.id.toString(QUuid::WithoutBraces);
                            targets->addItem(propName(id), id);
                        }
                        targets->setCurrentIndex(targets->findData(node.value.section('|', field, field)));
                        form->addRow(field ? QString("Other") : label, targets);
                        auto assign = [&node, field, targets]
                        {
                            auto parts = node.value.split('|');
                            while (parts.size() <= field)
                                parts.append(QString());
                            parts[field] = targets->currentData().toString();
                            node.value = parts.join('|');
                        };
                        connect(targets, &QComboBox::currentIndexChanged, &dialog, assign);
                    };
                    targetBox(0);
                    if (node.op == "collision" || node.op == "attach")
                        targetBox(1);
                    if (!actorDefault(node.op).isEmpty())
                    {
                        auto *params = new QLineEdit(node.value.section('|', 1));
                        form->addRow("Value", params);
                        connect(params, &QLineEdit::textChanged, &dialog, [&node](const QString &text)
                                { node.value = node.value.section('|', 0, 0) + "|" + text.trimmed(); });
                    }
                }
                else if (audioValue(node.op))
                {
                    auto *tracks = new QComboBox;
                    auto available = canvas->graph;
                    available.append(node);
                    fillChoices(tracks, valueChoices(available, available.size() - 1, manifestPath, &scene, true), node.value);
                    form->addRow(label, tracks);
                    connect(tracks, &QComboBox::activated, &dialog, [tracks, &node]
                            { node.value = tracks->currentData().toString(); });
                }
                else if (usesItem(node.op))
                {
                    auto *item = new QComboBox;
                    itemChoices(*item, scene, node.value);
                    for (const auto &other : std::as_const(canvas->graph))
                    {
                        if (usesItem(other.op) && item->findText(other.value) < 0)
                            item->addItem(other.value);
                    }
                    form->addRow(label, item);
                    connect(item, &QComboBox::currentTextChanged, &dialog, [&node](const QString &text)
                            { node.value = text.trimmed(); });
                }
                else
                {
                    auto *value = new QLineEdit(node.value);
                    value->setMaxLength(240);
                    form->addRow(label, value);
                    connect(value, &QLineEdit::textChanged, &dialog, [&node](const QString &text)
                            { node.value = text.trimmed(); });
                }
            }
            auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
            buttons->button(QDialogButtonBox::Ok)->setText("Insert Group");
            layout->addWidget(buttons);
            connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
            connect(buttons, &QDialogButtonBox::accepted, &dialog, [this, &part, &dialog, hint]
                    {
            QJsonArray rows;
            const auto issue=compile(part,kind,rows);
            if (issue.isEmpty()) dialog.accept();
            else hint->setText(issue); });
            dialog.resize(400, qBound(170, form->sizeHint().height() + 120, 480));
            connect(&dialog, &QDialog::accepted, this, [this, &part, preset]
                    {
            canvas->append(part,preset.name);
            presets->used(preset); });
            dialog.present();
        }

        // One retained tab per command. Repeating the shortcut brings back its
        // draft, including when Tools was hidden or another tab was active.
        QHash<QString, QPointer<ToolForm>> inputs;
        template <class Field, class Apply>
        void inputTool(QString title, QString label, QString action, Field *field, Apply apply)
        {
            const auto key = field->objectName();
            if (ToolForm *existing = inputs.value(key).data())
            {
                delete field;
                existing->present();
                existing->findChild<Field *>(key)->setFocus();
                return;
            }
            auto *tool = new ToolForm(this);
            inputs.insert(key, tool);
            tool->setWindowTitle(title);
            connect(tool, &QDialog::finished, this, [this, key]
                    { inputs.remove(key); });
            auto *layout = new QVBoxLayout(tool);
            auto *prompt = new QLabel(label);
            prompt->setWordWrap(true);
            prompt->setBuddy(field);
            field->setAccessibleName(label);
            layout->addWidget(prompt);
            layout->addWidget(field);
            if constexpr (std::is_same_v<Field, QSpinBox>)
                connect(field, &QSpinBox::valueChanged, tool, [tool, initial = field->value()](int value)
                        { tool->setProperty("roomDraft", value != initial); });
            else
                connect(field, &QLineEdit::textChanged, tool, [tool](const QString &value)
                        { tool->setProperty("roomDraft", !value.isEmpty()); });
            auto *issue = new QLabel;
            issue->setTextFormat(Qt::PlainText);
            issue->setWordWrap(true);
            issue->hide();
            layout->addWidget(issue);
            auto *buttons = new QDialogButtonBox(QDialogButtonBox::Cancel);
            auto *accept = buttons->addButton(action, action == "Apply" ? QDialogButtonBox::ApplyRole : QDialogButtonBox::AcceptRole);
            layout->addStretch();
            layout->addWidget(buttons);
            connect(buttons, &QDialogButtonBox::rejected, tool, &QDialog::reject);
            if (buttons->buttonRole(accept) == QDialogButtonBox::ApplyRole)
                connect(accept, &QPushButton::clicked, buttons, &QDialogButtonBox::accepted);
            connect(buttons, &QDialogButtonBox::accepted, tool, [=]
                    {
            const QString error=apply(field);
            if(error.isEmpty())tool->accept();
            else {issue->setText(error);issue->show();field->setFocus();} });
            for (auto key : {Qt::Key_Return, Qt::Key_Enter})
            {
                auto *submit = new QShortcut(key, field);
                submit->setContext(Qt::WidgetWithChildrenShortcut);
                connect(submit, &QShortcut::activated, accept, &QPushButton::click);
            }
            tool->present();
            field->setFocus();
            field->selectAll();
        }
        void saveGroup()
        {
            const auto part = subgraphs::groupRules(canvas->graph, canvas->selected, kind);
            QJsonArray rows;
            if (part.isEmpty())
            {
                status->setText("Select a connected rule to save.");
                return;
            }
            auto issue = compile(part, kind, rows);
            if (!issue.isEmpty())
            {
                status->setText(issue);
                return;
            }
            auto *field = new QLineEdit;
            field->setObjectName("NodeGroupName");
            inputTool("Save Group", "Name for this group", "Save Group", field, [this, part, valid = graphTarget()](auto *input) -> QString
                      {
            if(!valid())return "Selection or graph changed. Cancel and select the group again.";
            const auto name=input->text().trimmed();
            if(name.isEmpty() || name.size()>48 || builtinName(name,false))
                return "Choose a unique name of up to 48 characters.";
            const bool shared=!project_assets::projectId(manifestPath).isEmpty();
            if(shared) {
                const auto issue=project_assets::Store(QFileInfo(manifestPath).absoluteDir()).checkGroupName(name);
                if(!issue.isEmpty())return issue;
            }
            if(groups.contains(name) && QMessageBox::question(this,"Save Group",
                "Replace “"+name+"” in My Presets?",QMessageBox::Yes|QMessageBox::No,QMessageBox::No)!=QMessageBox::Yes)
                return "Choose a different name to keep both groups.";
            if(shared) {
                const auto error=project_assets::Store(QFileInfo(manifestPath).absoluteDir()).save("group",name,encode(part));
                if(!error.isEmpty())return error;
                if(projectGroupSaved)projectGroupSaved();
            }
            auto next=groups;
            next.insert(name,encode(part));
            store(next);
            if(groups==next && shared)status->setText("Saved to Project groups and My Presets");
            return {}; });
        }
        void removeGroup()
        {
            const auto *item = presets->current();
            if (!item || !item->saved())
                return;
            const auto name = item->name;
            if (item->object())
            {
                if (ObjectNodes::removePreset(this, name))
                {
                    presets->forget(*item);
                    refreshLibrary();
                }
                return;
            }
            if (QMessageBox::question(this, "Remove Group", "Remove “" + name + "” from this computer? Existing copies will stay in their scenes.") != QMessageBox::Yes)
                return;
            auto next = groups;
            next.remove(name);
            const auto removed = *item;
            store(next);
            if (!groups.contains(name))
                presets->forget(removed);
        }
        void store(const QJsonObject &next)
        {
            settings.setValue(libraryKey, QJsonDocument(next).toJson(QJsonDocument::Compact));
            settings.sync();
            if (settings.status() != QSettings::NoError)
            {
                status->setText("Cannot save the node library.");
                return;
            }
            groups = next;
            refreshLibrary();
            presets->resetFilter();
            status->setText("Local library updated. Existing copies are unchanged.");
        }
        const QJsonArray &rules() const { return scene.tiles ? scene.tiles->rules : scene.rules; }

        QString ruleSummary(const QJsonArray &rows, QString issue) const
        {
            if (issue.isEmpty() && scene.tiles)
            {
                const auto check = scene.tiles->check(rows);
                issue = check.error.isEmpty() ? check.warning : check.error;
            }
            if (issue.isEmpty())
                issue = itemWarning(scene, rows, standalone);
            return issue.isEmpty() ? QString("Rules checked · %1").arg(rows.size()) : issue;
        }

        void diagnostics()
        {
            QJsonArray rows;
            const auto error = compile(canvas->graph, kind, rows);
            int peak = 0;
            const auto findings = error.isEmpty() ? inspectGraph(rows, scene, &peak) : QList<Finding>();
            if (findings.isEmpty())
            {
                auto summary = ruleSummary(rows, error);
                if (peak > 1 && summary.startsWith("Rules checked"))
                    summary += QString(" · Calls including trigger and calls from signals, up to %1/32").arg(peak);
                status->setText(summary);
                status->setToolTip(summary);
                return;
            }
            auto &dialog = *new ToolForm(this);
            dialog.setWindowTitle("Graph diagnostics");
            auto &layout = *new QVBoxLayout(&dialog);
            layout.addWidget(new QLabel("Select a finding to locate its action. Conditional paths may be intentional."));
            auto &list = dialog.control<QListWidget>();
            list.setWordWrap(true);
            for (const auto &item : findings)
                list.addItem(QString("#%1    %2").arg(item.row).arg(item.message));
            layout.addWidget(&list);
            list.setCurrentRow(0);
            auto &buttons = dialog.control<QDialogButtonBox>(QDialogButtonBox::Cancel);
            buttons.addButton("Show node", QDialogButtonBox::AcceptRole);
            connect(&buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
            connect(&buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
            connect(&list, &QListWidget::itemDoubleClicked, &dialog, &QDialog::accept);
            layout.addWidget(&buttons);
            dialog.resize(540, 320);
            connect(&dialog, &QDialog::accepted, this, [this, findings, &list, original = encode(canvas->graph)]
                    {
            if(list.currentRow()<0 || original!=encode(canvas->graph)) return;
            auto issue=findings.at(list.currentRow());
            int row=0;
            for(int i=0;i<canvas->graph.size();++i) if(canvas->graph[i].type==Action && ++row==issue.row) {
                locateNode(i);
                status->setText(issue.message);break;
            } });
            dialog.present();
        }

        // The canvas also refreshes on selection and focus changes. Compare all
        // editable fields so Undo, direct edits and shared code cannot reuse stale rows.
        Graph described;
        std::optional<RulePaths> paths;
        QJsonArray describedRows;
        QString describedWarning;
        bool sameGraph() const
        {
            const auto &graph = std::as_const(canvas->graph);
            if (!paths || described.isEmpty() || graph.size() != described.size() || graph.definitions != described.definitions)
                return false;
            auto fields = [](const Node &n)
            {
                return std::tie(n.type, n.op, n.value, n.pos, n.input, n.group, n.name, n.join,
                                n.sharedValue, n.id, n.note, n.code);
            };
            for (int i = 0; i < graph.size(); ++i)
                if (fields(graph.at(i)) != fields(described.at(i)))
                    return false;
            return true;
        }

        enum class Description { Refresh, GraphEdit, Selection };
        void describeRules(Description change = Description::Refresh, const QJsonArray *compiled = nullptr)
        {
            if (adventure)
            {
                describeAdventure();
                return;
            }
            const auto &graph = canvas->graph;
            QJsonArray rows;
            QString issue;
            if (change == Description::Selection)
                rows = describedRows;
            else
            {
                if (compiled)
                    rows = *compiled;
                else
                    issue = compile(graph, kind, rows);
                paths.emplace(graph);
                if (change == Description::GraphEdit && !dirty && issue.isEmpty())
                {
                    described = graph;
                    described.detach();
                    describedRows = rows;
                }
                else
                {
                    described.clear();
                    describedRows = {};
                }
            }
            QString text;
            if (!issue.isEmpty())
                text = issue;
            else if (graph.isEmpty())
                text = "Add a rule or drag in a library group.";
            else
            {
                const auto &selected = canvas->selected;
                for (int i = 0; i < graph.size(); ++i)
                {
                    const auto &n = graph[i];
                    if (n.type != Action)
                        continue;
                    int trigger = n.input;
                    QList<int> conditions;
                    bool chosen = false;
                    while (graph[trigger].type == Condition)
                    {
                        conditions.prepend(trigger);
                        chosen |= selected.contains(trigger);
                        trigger = graph[trigger].input;
                    }
                    const int alt = paths->alternatives.value(n.input, -1);
                    if (!selected.isEmpty() && !selected.contains(i) && !selected.contains(alt) &&
                        !chosen && !selected.contains(trigger))
                        continue;
                    auto label = [this](const Node &node)
                    {
                        if (propReference(node.op))
                            return caption(node.op) + " " + propName(node.value);
                        if (node.op == "message" || node.op == "finish")
                            return caption(node.op) + " “" + node.value + "”";
                        return caption(node.op) + (node.takesValue() ? " " + displayValue(node) : QString());
                    };
                    text = label(graph[trigger]) + "  →  ";
                    for (int c : conditions)
                    {
                        const auto &test = graph[c];
                        if (test.op == "always")
                            continue;
                        if (c != conditions.first())
                            text += " " + test.join + " ";
                        else if (test.join.endsWith("NOT"))
                            text += "NOT ";
                        text += label(test);
                        if (c == conditions.last())
                            text += "  →  ";
                    }
                    text += label(n);
                    if (alt >= 0)
                        text += "  Else  " + label(graph[alt]);
                    break;
                }
                if (rows.size() > 1)
                    text = QString("%1 rules   ·   ").arg(rows.size()) + text;
            }
            if (issue.isEmpty())
            {
                if (change != Description::Selection)
                    describedWarning = itemWarning(scene, rows, standalone);
                if (!describedWarning.isEmpty())
                    text = describedWarning;
                if (dirty && !live)
                    text += "   ·   Unapplied changes";
            }
            status->setText(text);
            status->setToolTip(text);
        }

        void updatePending()
        {
            if (adventure)
                return;
            if (!dirty && sceneIssue.isEmpty() && sameGraph())
            {
                explorer->sync(initial);
                describeRules(Description::Selection);
                showFeedback();
                return;
            }
            const auto layout = encode(canvas->graph);
            explorer->sync(layout);
            const bool previous = dirty;
            dirty = layout != initial;
            QJsonArray rows;
            bool validated = false;
            if (!dirty)
                sceneIssue.clear();
            else if (live || !sceneIssue.isEmpty())
            {
                sceneIssue = validateDraft(rows);
                validated = sceneIssue.isEmpty();
                if (live && sceneIssue.isEmpty() && !editingArgument && !canvas->editingValue() && publishRules)
                {
                    if (sourceRules != rules() || sourceLayout != scene.nodeLayout)
                    {
                        sceneIssue = "Scene changed. Use Revert to reload or Apply to review replacing it.";
                    }
                    else
                    {
                        publishRules(rows, layout);
                        sourceRules = rows;
                        sourceLayout = initial = layout;
                        dirty = false;
                        // Valid edits now belong to the scene undo stack. Keep local undo for unfinished drafts.
                        canvas->undo.clear();
                        canvas->redo.clear();
                    }
                }
            }
            describeRules(Description::GraphEdit, validated ? &rows : nullptr);
            showFeedback();
            if (graphChanged && (dirty || previous))
                graphChanged();
            if (previous == dirty)
                return;
            scope->setTabText(0, dirty ? "Scene rules *" : "Scene rules");
            applyButton->setEnabled(dirty);
            revertButton->setEnabled(dirty);
            if (pendingChanged)
                pendingChanged();
        }

        void layoutCommands(int width)
        {
            // Preserve Add Action at dock widths. Add Node also lives in More.
            const int room = width - 10;
            auto *actionTool = tools.at(1);
            auto *nodeTool = tools.at(2);
            auto *removeTool = tools.at(3);
            for (auto *tool : {actionTool, nodeTool})
                tool->setToolButtonStyle(width < 425 ? Qt::ToolButtonTextOnly : Qt::ToolButtonTextBesideIcon);
            for (auto *tool : {tools.first(), removeTool})
                tool->setToolButtonStyle(width < (tool == removeTool ? 460 : 380) && !tool->icon().isNull()
                    ? Qt::ToolButtonIconOnly : Qt::ToolButtonTextBesideIcon);
            int available = room;
            auto applicable = [](QToolButton *tool)
            { return !tool->defaultAction() || tool->defaultAction()->isVisible(); };
            for (auto *tool : tools)
                if (applicable(tool))
                    available -= tool->sizeHint().width() + bar->spacing();
            const bool compact = available + bar->spacing() < 0;
            more->setVisible(compact);
            int remaining = room - (compact ? more->sizeHint().width() + bar->spacing() : 0);
            for (auto *tool : tools)
            {
                if (!applicable(tool))
                {
                    tool->hide();
                    continue;
                }
                if (tool == nodeTool && remaining < tool->sizeHint().width() + removeTool->sizeHint().width() + bar->spacing())
                {
                    tool->hide();
                    continue;
                }
                remaining -= tool->sizeHint().width();
                tool->setVisible(remaining >= 0 || tool == tools.first() || tool == actionTool || tool == removeTool);
                remaining -= bar->spacing();
            }
        }

        void keyPressEvent(QKeyEvent *event) override
        {
            if (event->key() == Qt::Key_Escape && pickTarget(-1))
            {
                event->accept();
                return;
            }
            QWidget::keyPressEvent(event);
        }

        void fitNodeWorkspace(int width)
        {
            // The enclosing scroll area handles compact docks. Let the form,
            // canvas and footer keep separate rows even beside a tool shelf.
            if (scope->currentIndex() == 1)
            {
                const int row = qMax(32, fontMetrics().height() + 15);
                setMinimumSize(365, width < 665 ? 240 + 7 * row : 110 + 5 * row);
            }
            else
                setMinimumSize(310, 212);
        }
        void resizeEvent(QResizeEvent *event) override
        {
            expandButton->setToolButtonStyle(event->size().width()<550 ? Qt::ToolButtonIconOnly : Qt::ToolButtonTextBesideIcon);
            fitNodeWorkspace(event->size().width());
            layoutCommands(event->size().width());
            bottom->setDirection(event->size().width() < 550 ? QBoxLayout::TopToBottom : QBoxLayout::LeftToRight);
            const bool stacked = event->size().width() < 580 && event->size().height() >= 345;
            body->setDirection(stacked ? QBoxLayout::TopToBottom : QBoxLayout::LeftToRight);
            side->setMaximumSize(stacked ? QWIDGETSIZE_MAX : 244, stacked ? qBound(115, (height() - 120) * 2 / 5, 305) : QWIDGETSIZE_MAX);
            QWidget::resizeEvent(event);
        }

    public:
        explicit NodeWorkspace(const Scene &source, const Library &library) : scene(source), assets(library)
        {
            cuts = new CutscenePane(this);
            cuts->hide();
            cuts->returnToGraph = [this]
            {if(returnToGraph)returnToGraph(); };
            // The scroll area must let us shrink before the compact layout can take over.
            setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Ignored);
            setMinimumSize(310, 212);
            setFocusProxy(canvas);
            groups = QJsonDocument::fromJson(settings.value(libraryKey).toByteArray()).object();
            auto *layout = new QVBoxLayout(this);
            layout->setContentsMargins(0, 0, 0, 0);
            layout->setSpacing(1);
            auto *header = new QHBoxLayout(switcher);
            header->setContentsMargins(4, 0, 5, 0);
            scope->setObjectName("CommandTabs");
            scope->setExpanding(false);
            scope->setUsesScrollButtons(true);
            scope->setElideMode(Qt::ElideNone);
            scope->addTab("Scene rules");
            scope->addTab("Object");
            scope->addTab("Game Flow");
            scope->addTab("Game Settings");
            scope->setTabEnabled(2, false);
            scope->setTabToolTip(2, "Open a project to edit its Game Flow.");
            scope->setTabEnabled(1, false);
            header->addWidget(scope, 1);
            expandGraph = new QAction("Expand Graph", this);
            expandGraph->setCheckable(true);
            expandGraph->setToolTip("Expand the Node Editor or restore its previous size.");
            expandGraph->setShortcut(QKeySequence("Ctrl+Shift+Space"));
            expandGraph->setShortcutContext(Qt::WidgetWithChildrenShortcut);
            addAction(expandGraph);
            expandGraph->setIcon(studio_icons::glyph(studio_icons::Mark::Expand));
            expandButton->setDefaultAction(expandGraph);
            expandButton->setAccessibleName(expandGraph->text());
            header->addWidget(expandButton);
            frameObject = button("Frame", header, [this]
                                 {if (frameTarget) frameTarget(); });
            frameObject->setToolTip("Frame this object in the editor views");
            frameObject->hide();
            layout->addWidget(switcher);
            for (auto *label : {lastAction, sceneAction})
            {
                label->setTextFormat(Qt::PlainText);
                label->setAccessibleName("Last action");
                label->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
                label->setStyleSheet("color:#7feccb;background:#14322e;padding:0 3px;");
            }
            lastAction->hide();
            layout->addWidget(lastAction);
            feedback->setObjectName("NodeFeedback");
            feedback->setTextFormat(Qt::PlainText);
            feedback->setWordWrap(true);
            feedback->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
            feedback->hide();
            layout->addWidget(feedback);
            layout->addWidget(pages, 1);
            auto *scenePage = new QWidget;
            scenePage->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Ignored);
            pages->addWidget(ruleStack);
            ruleStack->addWidget(scenePage);
            ruleStack->addWidget(codePanel);
            codePanel->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Ignored);
            codePanel->propName = [this](const QString &value) { return propName(value); };
            codePanel->append = [this](int i) { pickStep(i, {}, {}, 0, {}, {}, true); };
            codePanel->reviewRemoval = [this](const Graph &graph, QSet<int> &drop, QString &issue)
            {
                if (!codePanel->matches(canvas->graph) || sourceRules != rules() || sourceLayout != scene.nodeLayout)
                {
                    issue = "Rule changed. Reopen Edit Code.";
                    return false;
                }
                return Canvas::confirmRemoval(codePanel, graph, drop, "node", issue);
            };
            codePanel->done = [this]
            {
                codePanel->clear();
                ruleStack->setCurrentIndex(0);
                if (!codeObject.isNull() && selectedProp == codeObject && scope->isTabEnabled(1))
                {
                    scope->setCurrentIndex(1);
                    object->setFocus();
                }
                else
                {
                    setFocusProxy(canvas);
                    canvas->setFocus();
                }
                if (pendingChanged)
                    pendingChanged();
            };
            codePanel->changed = [this]
            {if(pendingChanged)pendingChanged(); };
            canvas->editCode = [this](int i)
            {
                if (i < 0 || i >= canvas->graph.size() || codePending())
                    return;
                codeObject = scope->currentIndex() == 1 ? selectedProp : QUuid();
                showSceneRules();
                canvas->finishEdit();
                // Keep the launch view intact while the user visits cards in the draft.
                if (!canvas->shown(i)) explorer->revealForEdit(i);
                canvas->selected = {i};
                canvas->refresh();
                codePanel->save = [this](int i, bool shared, const std::optional<QString> &source, bool preview) -> QString
                {
                    if (!codePanel->matches(canvas->graph) || sourceRules != rules() || sourceLayout != scene.nodeLayout)
                        return "The graph changed. Cancel and reopen Edit Code.";
                    auto next = codePanel->workingGraph();
                    QString issue;
                    // Accept untouched starter code without freezing its value
                    // in an unnecessary local override.
                    if (source)
                    {
                        issue = node_code::change(next, i, shared, *source, kind);
                        if (!issue.isEmpty())
                            return issue;
                    }
                    QJsonArray rows;
                    int problem = -1;
                    issue = compile(next, kind, rows, &problem);
                    // Disconnected nodes are valid drafts. Full validation still runs at Apply.
                    if (!issue.isEmpty() && (problem < 0 || !issue.startsWith("Connect the red")))
                        return issue;
                    if (issue.isEmpty() && kind != GameKind::Arena)
                    {
                        issue = scene.checkTargets(rows);
                        if (!issue.isEmpty())
                            return issue;
                    }
                    if (!preview && encode(next) != encode(canvas->graph))
                    {
                        canvas->checkpoint();
                        const bool structural = encode(canvas->graph) != encode(codePanel->workingGraph());
                        canvas->graph = std::move(next);
                        if (structural)
                        {
                            ++canvas->indexGeneration;
                            canvas->selected.clear();
                            if (i >= 0) canvas->selected.insert(i);
                        }
                        codePanel->committed(canvas->graph);
                        canvas->refresh();
                        if (structural && i >= 0) explorer->locate(i);
                    }
                    return {};
                };
                ruleStack->setCurrentWidget(codePanel);
                setFocusProxy(codePanel);
                QString from = codeObject.isNull() ? explorer->scopeName() : scope->tabText(1);
                if (currentRoom && !manifestPath.isEmpty())
                    from.prepend(QFileInfo(currentRoom()).completeBaseName() + " › ");
                codePanel->open(canvas->graph, i, kind, from);
            };
            object = new ObjectNodes(source, library);
            object->pasteBehavior = [this](int i, ObjectEvent ev, QUuid id, QJsonArray rows, QJsonArray layout, QJsonObject *plan)
            {
                return pasteBehavior ? pasteBehavior(i, ev, id, rows, layout, plan) : QString("No scene open.");
            };
            object->pendingRules = [this]
            { return dirty || codePending() || designerPending(); };
            canvas->configureTrigger = [this](TriggerRequest request, std::optional<Preset> preset)
            { sceneTrigger(request, preset); };
            object->configureTrigger = [this](QUuid owner, int index, QString key)
            {
                if (object->pendingRules() || sourceRules != rules() || sourceLayout != scene.nodeLayout)
                {
                    status->setText("Apply or revert Scene rules first.");
                    return;
                }
                const int pos = scene.objectIndex(owner);
                if (pos < 0 || index >= canvas->graph.size())
                    return;
                const auto before = encode(canvas->graph);
                const auto token = scene.objects.at(pos).editor;
                triggerEditor(this, scene, assets, owner, manifestPath, canvas->graph, {key, index, -1, {}, true}, [=](Graph next) -> QString
                              {
                const int prop=scene.objectIndex(owner);
                if(prop<0 || scene.objects[prop].editor!=token || object->pendingRules() ||
                   before!=encode(canvas->graph) || sourceRules!=rules() || sourceLayout!=scene.nodeLayout)
                    return "Scene changed. Reopen this trigger.";
                QJsonArray rows;
                auto issue=compile(next,kind,rows);
                if(issue.isEmpty())issue=scene.checkTargets(rows);
                if(!issue.isEmpty())return issue;
                if(before!=encode(next)) {
                    publishRules(rows,encode(next));
                    reloadGraph();
                    object->refreshRules();
                }
                return {}; });
            };
            object->extendTrigger = [this](int i, QUuid id)
            {
                if (object->pendingRules() || sourceRules != rules() || sourceLayout != scene.nodeLayout ||
                    i < 0 || i >= canvas->graph.size() || canvas->graph[i].id != id)
                    return;
                pickStep(i, {}, canvas->graph[i].op, 0);
            };
            object->addOutcome = [this](QUuid id, QString outcome, QString op, QString clip)
            { pickStep(-1, id, outcome, 0, op, clip); };
            object->removeLinked = [this](const QSet<int> &requested) -> QString
            {
                if (dirty || designer->pending() || sourceRules != rules() || sourceLayout != scene.nodeLayout)
                    return "Apply or revert pending edits before removing linked actions.";
                auto drop = requested;
                QString issue;
                if (!Canvas::confirmRemoval(this, canvas->graph, drop, "node", issue))
                    return issue;
                auto next = canvas->graph;
                removeNodes(next, drop);
                QJsonArray rows;
                issue = compile(next, kind, rows);
                if (issue.isEmpty())
                    issue = scene.checkTargets(rows);
                if (!issue.isEmpty())
                    return issue;
                publishRules(rows, encode(next));
                reloadGraph();
                return {};
            };
            object->editCode = [this](int i, QUuid id)
            {
                if (dirty || codePending() || i < 0 || i >= canvas->graph.size() || canvas->graph[i].id != id)
                {
                    showSceneRules();
                    status->setText("Finish scene edits to refresh object links.");
                    return;
                }
                openNodeEditor(i, true);
            };
            object->openRule = [this](int i, bool edit)
            {
                if (dirty || i < 0 || i >= canvas->graph.size())
                {
                    showSceneRules();
                    status->setText("Apply scene rules to refresh object links.");
                    return;
                }
                if (edit)
                    openNodeEditor(i);
                else
                    locateNode(i);
            };
            object->checkRules = [this]
            {
                QJsonArray rows;
                const auto issue = compile(canvas->graph, kind, rows);
                return ruleSummary(rows, issue);
            };
            object->frameObject = [this]
            { frameObject->click(); };
            object->editGate = [this](int i)
            {
                if (!scene.canOpen(-1, i))
                    return;
                scope->setCurrentIndex(0);
                const auto id = scene.objects[i].id.toString(QUuid::WithoutBraces);
                int trigger = 0;
                while (trigger < canvas->graph.size())
                {
                    const auto &node = canvas->graph[trigger];
                    if (node.op == "object" && node.value == id)
                        break;
                    ++trigger;
                }
                if (trigger == canvas->graph.size())
                    canvas->append(fromRules(QJsonArray{QJsonValue(QJsonArray{"object:" + id, "always", "", "allow", ""})}));
                locateNode(trigger, scene.objects[i].id);
                status->setText("Set conditions before Allow event. Connect Else for a failed check.");
            };
            object->inspectObjects = [this](QList<QUuid> ids)
            {if(inspectObjects)inspectObjects(ids); };
            object->selectObject = [this](int i)
            {if (selectObject) selectObject(i); };
            object->commit = [this](int i, const ObjectEvent &event, bool typing, bool rename)
            {
                if (commitObject)
                    commitObject(i, event, typing, rename);
            };
            pages->addWidget(object);
            flowEditor = FlowEditor::create();
            flowEditor->editAudio = [this](audio_studio::Clip clip, audio_studio::ApplyTrack apply)
            {
                if (editAudio)
                    editAudio(clip, std::move(apply));
            };
            pages->addWidget(flowEditor);
            auto *settingsPage = new QWidget;
            auto *settingsLayout = new QVBoxLayout(settingsPage);
            settingsLayout->setContentsMargins(5, 3, 5, 4);
            gameSettings = new SettingsNodes(source);
            settingsLayout->addWidget(gameSettings, 1);
            auto *settingsBar = new QHBoxLayout;
            settingsLayout->addLayout(settingsBar);
            settingsHint = new QLabel;
            settingsHint->setTextFormat(Qt::PlainText);
            settingsHint->setWordWrap(true);
            settingsBar->addWidget(settingsHint, 1);
            auto *resetSettings = button("Revert", settingsBar, [this]
                                         { loadSettings(); });
            auto *applySettings = button("Apply", settingsBar, [this]
                                         { apply(); });
            gameSettings->changed = [=]
            {
                const bool pending = gameSettings->pending();
                scope->setTabText(3, pending ? "Game Settings *" : "Game Settings");
                resetSettings->setEnabled(pending);
                applySettings->setEnabled(pending);
                if (pendingChanged)
                    pendingChanged();
            };
            pages->addWidget(settingsPage);
            flowDelay.setSingleShot(true);
            flowDelay.setInterval(180);
            connect(&flowDelay, &QTimer::timeout, this, [this]
                    {
            if (live && flowEditor->pending()) flowEditor->checkFlow(); });
            flowEditor->checked = [this](const QString &issue)
            {
                flowDelay.stop();
                flowIssue = issue;
                if (ribbonChanged)
                    ribbonChanged();
                showFeedback();
            };
            flowEditor->changed = [this]
            {
                if (graphChanged)
                    graphChanged();
                flowDelay.stop();
                flowIssue.clear();
                if (live && flowEditor->pending())
                    flowDelay.start();
                scope->setTabText(2, flowEditor->pending() ? "Game Flow *" : "Game Flow");
                showFeedback();
                if (pendingChanged)
                    pendingChanged();
            };
            connect(scope, &QTabBar::currentChanged, this, [this](int i)
                    {
            picking=-1;
            object->pickOpenTarget(-1);
            pages->setCurrentIndex(i);
            fitNodeWorkspace(width());
            frameObject->setVisible(i==1);
            lastAction->setVisible(i==1 && sceneStatus->currentWidget()==sceneAction);
            if(ribbonChanged)ribbonChanged();
            showFeedback();
            if (i==0) {
                describeRules();
                refreshLibrary();
                if (ruleStack->currentWidget()==codePanel) {
                    setFocusProxy(codePanel);
                    codePanel->setFocus();
                    return;
                }
            }
            if (i==2) flowEditor->refresh();
            if (i==3) {
                if (!gameSettings->pending()) loadSettings();
                setFocusProxy(gameSettings);
                return;
            }
            setFocusProxy(i==2 ? static_cast<QWidget*>(flowEditor) : i==1 ? static_cast<QWidget*>(object) : canvas); });
            auto *outer = new QVBoxLayout(scenePage);
            outer->setContentsMargins(5, 3, 5, 4);
            outer->setSpacing(4);
            bar->setSpacing(3);
            outer->addLayout(bar);
            auto *overflow = new QMenu(more);
            more->setText("More");
            more->setMenu(overflow);
            more->setPopupMode(QToolButton::InstantPopup);
            auto command = [this, overflow](const QString &label, auto fn)
            {
                auto *action = new QAction(studio_icons::commandIcon(label), label, this);
                connect(action, &QAction::triggered, this, fn);
                auto *tool = new QToolButton;
                tool->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
                tool->setDefaultAction(action);
                tool->setAccessibleName(label);
                tools.append(tool);
                bar->addWidget(tool);
                if (tools.size() > 1)
                    overflow->addAction(action);
                return action;
            };
            auto *addRule = command("Add Rule", [this]
                                    {
            if(adventure)adventure->addHotspot();
            else canvas->append(starterRule()); });
            connect(canvas->start, &QPushButton::clicked, addRule, &QAction::trigger);
            canvas->appendAction = [this](int i, const QString &op)
            {
                if (adventure || i < 0 || i >= canvas->graph.size() || codePending())
                    return;
                if (!op.isEmpty() && !stepActions(canvas->graph, i, 0, canvas->catalog).contains(op))
                {
                    status->setText("Choose an action available for this branch.");
                    return;
                }
                pickStep(i, {}, {}, 0, op);
            };
            auto *append = command("Add Action", [this]
            {
                if (!sceneRulesVisible() && revealPanel) revealPanel();
                showSceneRules();
                if (ruleStack->currentWidget() == codePanel) { codePanel->addSelected(); return; }
                canvas->appendAction(canvas->actionTarget(), {});
            });
            append->setShortcut(QKeySequence("Shift+Return"));
            append->setShortcutContext(Qt::WidgetShortcut);
            canvas->addAction(append);
            append->setToolTip("Search actions for the selected branch. Select Action or Else to extend just that outcome (Shift+Enter).");
            append->setStatusTip("Select a trigger, condition or connected outcome in Scene rules.");
            auto *add = new QToolButton;
            add->setText("Add Node");
            add->setPopupMode(QToolButton::InstantPopup);
            menu->setTitle("Add Node");
            addNodeMenu = menu;
            subgraphsMenu = subgraphMenu;
            add->setMenu(menu);
            overflow->addMenu(menu);
            bar->addWidget(add);
            tools.append(add);
            auto *erase = command("Delete", [this]
            {
                if (ruleStack->currentWidget() == codePanel) codePanel->removeSelected();
                else canvas->erase();
            });
            tools.last()->setObjectName("RemoveSceneNode");
            tools.last()->setAccessibleName("Remove Node");
            erase->setToolTip("Remove selected nodes and their unused inputs. Review connected branches before removal.");
            setupProjectSearch();
            findProjectNodes = command("Find Project Nodes…", [this]
                                       { findAcrossRooms(); });
            findProjectNodes->setShortcut(QKeySequence("Ctrl+Shift+F"));
            findProjectNodes->setToolTip("Search nodes in all project rooms (Ctrl+Shift+F).");
            findProjectNodes->setEnabled(false);
            auto *upstream = command("Select Upstream", [this]
                                     { selectLinked(canvas->current(), "upstream", false); });
            auto *downstream = command("Select Downstream", [this]
                                       { selectLinked(canvas->current(), "downstream", false); });
            upstream->setToolTip("Select this node and all nodes feeding its input.");
            downstream->setToolTip("Select this node and all nodes reached from its output.");
            auto *subgraphs = new QToolButton;
            subgraphs->setDefaultAction(subgraphMenu->menuAction());
            subgraphs->setPopupMode(QToolButton::InstantPopup);
            subgraphs->setToolButtonStyle(Qt::ToolButtonTextOnly);
            tools.append(subgraphs);
            bar->addWidget(subgraphs);
            overflow->addMenu(subgraphMenu);
            auto *save = command("Save Group…", [this]
                                 { saveGroup(); });
            save->setToolTip("Save the selected rules to the project or local library. Clear the selection to save all rules.");

            auto *undo = command("Undo", [this]
                                 { canvas->history(true); });
            auto *redo = command("Redo", [this]
                                 { canvas->history(false); });
            auto *frameAll = frameCommand = command("Frame All", [this]
                                                    { canvas->frameAll(); });
            auto *editNode = new QAction("Edit Node", this);
            auto *duplicate = new QAction("Duplicate Nodes", this);
            auto *link = new QAction("Add Connected", this);
            connect(editNode, &QAction::triggered, this, [this]
                    { canvas->editNode(canvas->current()); });
            connect(duplicate, &QAction::triggered, canvas, &Canvas::duplicateNodes);
            connect(link, &QAction::triggered, this, [this]
                    { canvas->connectNode(canvas->current(), true); });
            auto *arrange = new QAction("Arrange Nodes", this);
            arrange->setStatusTip("Select at least two scene nodes.");
            arrange->setToolTip("Line up the selected nodes without changing their links.");
            connect(arrange, &QAction::triggered, canvas, &Canvas::arrangeSelection);
            auto *map = command("Minimap", [this]
                                {canvas->minimap=!canvas->minimap;canvas->update(); });
            map->setCheckable(true);
            map->setToolTip("Show a clickable overview in the lower right of the graph.");
            minimap = map;
            snapNodes = command("Snap Nodes", [] {});
            snapNodes->setCheckable(true);
            connect(snapNodes, &QAction::toggled, this, [this]
                    { setNodeGrid(nodeGrid); });
            gridSpacing = command("Grid Spacing…", [this]
                                  {
            auto *field=new QSpinBox;
            field->setObjectName("NodeGridUnits");
            field->setRange(4,128);
            field->setValue(nodeGrid);
            inputTool("Grid Spacing","Grid units (4–128)","Apply",field,[this,original=nodeGrid](auto *input)->QString{
                if(nodeGrid!=original)return "Grid spacing changed. Cancel and reopen Grid Spacing.";
                setNodeGrid(input->value());
                return {};
            }); });
            gridSpacing->setToolTip("Choose spacing for Snap Nodes. Existing positions stay unchanged.");
            setNodeGrid(nodeGrid);
            overflow->addAction(expandGraph);
            sceneCommands = {addRule, append, editNode, duplicate, link, erase, save, frameAll, arrange};
            for (auto *a : {editNode, link})
                a->setStatusTip("Select one scene node.");
            for (auto *a : {duplicate, erase})
                a->setStatusTip("Select one or more scene nodes.");
            designer = new InterfaceDesigner(*canvas, this);
            snapLayers = designer->snapAction();
            designer->hide();
            designer->changed = [this]
            {if(pendingChanged)pendingChanged(); };
            designer->done = [this]
            {if(returnToGraph) returnToGraph(); };
            auto *interfaceAction = command("UI Designer", [this]
                                            {if(openDesigner) openDesigner(); });
            bar->addWidget(more);
            bar->addStretch();
            outer->addLayout(body, 1);
            body->addWidget(explorer, 1);
            body->addWidget(side);
            auto *properties = new QWidget;
            side->addTab(presets, "Node Library");
            auto *propertyView = new QScrollArea;
            propertyView->setFrameShape(QFrame::NoFrame);
            propertyView->setWidgetResizable(true);
            auto *propertyStack = new QStackedWidget;
            propertyStack->addWidget(properties);
            auto *interaction = new QWidget;
            auto *info = new QVBoxLayout(interaction);
            info->setContentsMargins(5, 3, 5, 3);
            adventureTitle = new QLabel;
            adventureTitle->setTextFormat(Qt::PlainText);
            adventureTitle->setWordWrap(true);
            adventureTitle->setObjectName("PanelHeading");
            info->addWidget(adventureTitle);
            adventureEdit = button("Edit node…", info, [this]
                                   { canvas->editNode(canvas->current()); });
            adventureStep = button("Add step…", info, [this]
                                   { insertAdventure(canvas->current(), {}); });
            adventureReply = button("Add reply…", info, [this]
                                    { insertAdventure(canvas->current(), "reply"); });
            adventureReply->setToolTip("Offer a choice after this action. Inventory actions do not take replies.");
            adventureValue = new QLabel;
            adventureValue->setWordWrap(true);
            adventureValue->setTextFormat(Qt::PlainText);
            info->addWidget(adventureValue);
            info->addStretch();
            propertyStack->addWidget(interaction);
            propertyView->setWidget(propertyStack);
            side->addTab(propertyView, "Properties");
            connect(side, &QTabWidget::currentChanged, this, [this]
                    {if(ribbonChanged)ribbonChanged(); });
            canvas->library = presets;
            presets->list->previewDrag = [this](bool on)
            { canvas->previewPreset(on ? presets->current() : nullptr); };
            presets->list->setDragEnabled(true);
            presets->list->setDefaultDropAction(Qt::CopyAction);
            auto *insert = button("Insert Group", presets->buttons, [this]
                                  { insertGroup(presets->current()); });
            auto *configure = button("Configure…", presets->buttons, [this]
                                     { insertGroup(presets->current(), true); });
            presets->buttons->setSpacing(2);
            auto *remove = new QToolButton;
            remove->setText("−");
            remove->setAccessibleName("Remove");
            remove->setToolTip("Remove saved group");
            presets->buttons->addWidget(remove);
            connect(remove, &QToolButton::clicked, this, &NodeWorkspace::removeGroup);
            presets->selectionChanged = [=](const Preset *p)
            {
                insert->setText(p && p->block >= 0 ? "Add Node" : p && p->object() ? "Use on prop…"
                                                                                   : "Insert Group");
                insert->setVisible(p);
                insert->setEnabled(p && p->available);
                configure->setVisible(p && p->block < 0 && !p->object());
                remove->setVisible(p && p->saved());
                const auto part = p ? decode(p->data.toArray()) : Graph{};
                configure->setEnabled(p && p->available && std::any_of(part.cbegin(), part.cend(), [](const Node &n)
                                                                       { return n.takesValue(); }));
            };
            itemShortcuts(presets->list, [this](auto add, auto *item)
                          {
            auto *p=presets->entry(item);
            if(!p || !p->available) return;
            if(kind==GameKind::Tiles && !p->saved() && !p->clip() && !p->object() && p->block<0) {
                for(const auto &n:decode(p->data.toArray()))
                    if(movementParameter(n)) {
                        add("Insert linked movement…",[this,key=p->key()]{if(shareMovement)shareMovement(key,-1);});
                        break;
                    }
            }
            if(p->clip()) {
                const auto n=decode(p->data.toArray()).last();
                add("Open Audio Studio",[this,n]{
                    if(editAudio) editAudio({n.value,effectClip(n.op)},{});
                });
            }
            if(p->op=="watch") {
                add("Add object trigger · "+p->name+"…",[this,preset=*p]{insertGroup(&preset);});
                return;
            }
            add(p->block>=0?"Add Node":p->object()?"Use on prop…":"Insert Group",[this,preset=*p]{insertGroup(&preset);});
            if(p->block<0 && !p->object()) add("Configure…",[this,preset=*p]{insertGroup(&preset,true);}); });
            connect(presets->list, &QTreeWidget::itemActivated, this, [this](QTreeWidgetItem *item)
                    { insertGroup(presets->entry(item)); });
            auto *panel = new QVBoxLayout(properties);
            auto *title = new QLabel("Node Properties");
            title->setObjectName("PanelHeading");
            panel->addWidget(title);
            auto *operation = new QComboBox;
            operation->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
            auto *argument = new QLineEdit;
            auto *form = new QFormLayout;
            operation->setAccessibleName("Operation");
            argument->setAccessibleName("Value");
            auto *join = new QComboBox;
            join->setAccessibleName("Combine");
            form->addRow("Combine", join);
            form->addRow("Operation", operation);
            auto *values = new QComboBox;
            values->setObjectName("NodeValueChoices");
            auto *valueLabel = new QLabel;
            valueLabel->setBuddy(values);
            form->addRow(valueLabel, values);
            auto *pattern=new QComboBox;
            pattern->setObjectName("ShotPattern");
            pattern->addItems({"Single","Burst of three","Three-way spread"});
            form->addRow("Pattern",pattern);
            auto shotField=[this](int field,QString text) {
                const int i=canvas->current();
                if(i<0 || canvas->graph[i].op!="projectile")return;
                auto value=canvas->graph[i].value;
                auto parts=value.split(',');
                if(parts.size()!=7)return;
                parts[field]=text;
                canvas->selectValue(i,parts.join(','));
            };
            connect(pattern,&QComboBox::activated,this,[shotField](int row){
                shotField(1,tile_projectile::patterns.value(row));
            });
            auto shotNumber=[&](QString label,int field,int lo,int hi) {
                auto *box=new QSpinBox;
                box->setObjectName("Shot"+tile_projectile::keys[field]);
                box->setRange(lo,hi);
                box->setKeyboardTracking(false);
                form->addRow(label,box);
                connect(box,&QSpinBox::valueChanged,this,[shotField,field](int v){shotField(field,QString::number(v));});
                return box;
            };
            auto *speed=shotNumber("Cells/s",2,1,16);
            auto *damage=shotNumber("Damage",3,1,100);
            auto *interval=shotNumber("Recharge (ms)",4,0,60000);
            interval->setSpecialValueText("Once");
            interval->setSingleStep(500);
            auto *warning=shotNumber("Warning (ms)",5,100,5000);
            auto *shotSprite=new QComboBox;
            shotSprite->setObjectName("ShotSprite");
            shotSprite->addItem("Pollen");
            for(int t=1;t<=TileGame::maxTiles;++t)shotSprite->addItem(QString("Tile %1").arg(t));
            form->addRow("Projectile",shotSprite);
            connect(shotSprite,&QComboBox::activated,this,[shotField](int row){shotField(6,QString::number(row));});
            auto showShot=[=](const QString &value) {
                const bool on=!value.isNull();
                for(QWidget *box:QList<QWidget*>{pattern,speed,damage,interval,warning,shotSprite})
                    form->setRowVisible(box,on);
                if(!on)return;
                const auto v=value.split(',');
                pattern->setCurrentIndex(tile_projectile::patterns.indexOf(v.value(1)));
                int field=2;
                for(auto *box:{speed,damage,interval,warning}) {
                    QSignalBlocker blocker(box);
                    box->setValue(v.value(field++).toInt());
                }
                shotSprite->setCurrentIndex(v.value(6).toInt());
            };
            showShot({});
            auto *design = new QPushButton;
            design->setObjectName("DesignNode");
            design->setIcon(studio_icons::commandIcon("Edit"));
            form->addRow(design);
            auto *code = new QPushButton("Edit Code");
            code->setObjectName("EditNodeCode");
            code->setToolTip("Edit this node or the level definition. Right-click a scene node for the same command.");
            form->addRow(code);
            connect(code, &QPushButton::clicked, this, [this]
                    { canvas->editCode(canvas->current()); });
            auto *advanced = new QCheckBox("Advanced");
            advanced->setObjectName("AdvancedNodeValue");
            advanced->setToolTip("Show the stored value for manual editing.");
            form->addRow(advanced);
            form->addRow("Value", argument);
            connect(advanced, &QCheckBox::toggled, this, [form, argument](bool show)
                    { form->setRowVisible(argument, show); });
            refreshInputs = [this, values]
            {
                const int i = canvas->current();
                if (i < 0 || choiceType(canvas->graph[i].op) != "Input")
                    return;
                fillChoices(values, canvas->choices(i), canvas->graph[i].value);
                values->addItem("New input…");
            };
            canvas->choices = [this](int i)
            { return valueChoices(canvas->graph, i, manifestPath, &scene, true); };
            canvas->newName = [this](int i)
            {
                const auto node = canvas->graph[i];
                const auto type = choiceType(node.op);
                auto *field = new QLineEdit;
                field->setObjectName("NewNode" + type);
                const auto label=node.op=="setSetting" ? QString("Name and number (difficulty=2)") : type+" name";
                inputTool("New " + type.toLower(), label, "Apply", field, [this, i, valid = graphTarget()](auto *input) -> QString
                          {
                if(!valid() || i!=canvas->current())return "Node changed. Cancel and reopen the node.";
                const auto name=input->text().trimmed();
                if(name.isEmpty())return "Enter a name.";
                const auto op=canvas->graph[i].op;
                if(op=="setSetting" || op=="getSetting" || op=="deleteSetting" || choiceType(op)=="Save slot") {
                    const auto error=optionIssue(op,name);
                    if(!error.isEmpty())return error;
                }
                canvas->selectValue(i,name);
                return {}; });
            };
            connect(values, &QComboBox::activated, this, [this, values](int row)
                    {
            const int i=canvas->current();
            if(i<0 || row<0) return;
            if(values->itemData(row).isValid()) canvas->selectValue(i,values->itemData(row).toString());
            else {
                values->setCurrentIndex(values->findData(canvas->graph[i].value));
                canvas->newName(i);
            } });
            auto *note = new QLineEdit;
            note->setAccessibleName("Node note");
            note->setMaxLength(240);
            note->setPlaceholderText("Editor only");
            form->addRow("Note", note);
            connect(note, &QLineEdit::textEdited, this, [this, note](const QString &text)
                    {
            const int i=canvas->current();
            if(i<0)return;
            if(!note->property("typing").toBool())canvas->checkpoint();
            note->setProperty("typing",true);
            canvas->graph[i].note=text;
            updatePending();canvas->update(); });
            connect(note, &QLineEdit::editingFinished, note, [note]
                    { note->setProperty("typing", false); });
            auto *immediate = new QToolButton;
            immediate->setDefaultAction(append);
            immediate->setToolButtonStyle(Qt::ToolButtonTextOnly);
            immediate->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
            auto *step = new QPushButton("Add Delayed Step…");
            step->setToolTip("Choose a delay, then search actions for this branch.");
            auto *removeStep = new QPushButton("Remove Node");
            removeStep->setObjectName("RemoveNode");
            connect(removeStep, &QPushButton::clicked, erase, &QAction::trigger);
            form->addRow(immediate, removeStep);
            form->addRow(step);
            auto *removeRule = new QPushButton("Remove Rule…");
            removeRule->setObjectName("RemoveRule");
            form->addRow(removeRule);
            connect(removeRule, &QPushButton::clicked, this, [this]
                    {
            if(canvas->current()>=0)canvas->removeSelection(canvas->selected,"rule"); });
            connect(step, &QPushButton::clicked, this, [this]
                    {
            const int i=canvas->actionTarget();
            if(i<0)return;
            auto *field=new QSpinBox;
            field->setObjectName("NodeStepDelay");
            field->setRange(1,3600000);
            field->setValue(500);
            inputTool("Add Delayed Step","Delay in ms","Choose action…",field,[this,i,valid=graphTarget()](auto *input)->QString{
                if(!valid() || i!=canvas->actionTarget())return "Branch changed. Cancel and select the branch again.";
                if(stepActions(canvas->graph,i,input->value(),canvas->catalog).isEmpty())
                    return "Choose a connected action or an available branch.";
                pickStep(i,{},QString(),input->value());
                return {};
            }); });
            canvas->propName = [this](const QString &id)
            { return propName(id); };
            auto *props = new QComboBox;
            props->setAccessibleName("Target prop");
            props->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
            form->addRow("Target", props);
            auto *pick = new QPushButton("Pick in view");
            form->addRow(pick);
            connect(props, &QComboBox::activated, this, [=](int index)
                    {
            picking=canvas->current();pickSecond=false;
            pickTarget(props->itemData(index).toInt()); });
            connect(pick, &QPushButton::clicked, this, [this]
                    {
            picking=canvas->current();pickSecond=false;
            canvas->setFocus();
            status->setText("Click a prop in the 3D view. Esc cancels."); });
            auto *other = new QComboBox;
            other->setAccessibleName("Second prop");
            other->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
            form->addRow("Other", other);
            auto *pickOther = new QPushButton("Pick second in view");
            form->addRow(pickOther);
            connect(other, &QComboBox::activated, this, [=](int j)
                    {
            picking=canvas->current();pickSecond=true;pickTarget(other->itemData(j).toInt()); });
            connect(pickOther, &QPushButton::clicked, this, [this]
                    {
            picking=canvas->current();pickSecond=true;canvas->setFocus();
            status->setText("Click the second prop in the 3D view."); });
            auto openChoice = [this, values, design](QPoint point)
            {
                const int i = canvas->current();
                if (i < 0 || (!audioValue(canvas->graph[i].op) && choiceType(canvas->graph[i].op) != "Input"))
                    return;
                const auto node = canvas->graph[i];
                auto *menu = new QMenu(values);
                menu->setAttribute(Qt::WA_DeleteOnClose);
                menu->addAction(designerLabel(node), this, [this, design, node, i]
                                {
                if(i==canvas->current() && node.id==canvas->graph[i].id && node.value==canvas->graph[i].value)
                    design->click(); });
                menu->popup(values->mapToGlobal(point));
            };
            values->setContextMenuPolicy(Qt::CustomContextMenu);
            connect(values, &QWidget::customContextMenuRequested, values, openChoice);
            for (auto key : {QKeySequence(Qt::Key_Menu), QKeySequence(Qt::SHIFT | Qt::Key_F10)})
            {
                auto *shortcut = new QShortcut(key, values);
                shortcut->setContext(Qt::WidgetShortcut);
                connect(shortcut, &QShortcut::activated, values, [values, openChoice]
                        { openChoice(values->rect().center()); });
            }
            auto *linkValue = new QPushButton("Share input…");
            linkValue->setObjectName("ShareNodeInput");
            form->addRow(linkValue);
            connect(linkValue, &QPushButton::clicked, this, [this, linkValue]
                    {
            int i=canvas->current();
            if(i<0) return;
            const auto &node=canvas->graph[i];
            const auto type=valueType(node.op);
            QMenu choices(this);
            choices.addSection(type+" input");
            if(!node.sharedValue.isNull()) choices.addAction("Make unique")->setData(-1);
            const int root=subgraphs::root(canvas->graph,i);
            const auto kind=clip_arg::kind(node.op);
            if(!kind.isEmpty() && root>=0 && canvas->graph[root].op=="function")
                for(auto spec:canvas->graph[root].value.section('|',1,1).split(',')) if(spec.section(':',1)==kind) {
                    const auto ref="arg."+spec.section(':',0,0);
                    choices.addAction("Use "+ref)->setData(ref);
                }
            for(int j=0;j<canvas->graph.size();++j) {
                const auto &other=canvas->graph[j];
                if(j==i || !compatibleValue(node,other) || other.value.isEmpty() || other.value.startsWith("arg.")) continue;
                auto label=type=="Cutscene"?cutscene::read(other.value)["name"].toString():type=="Object"?propName(other.value):other.value.section('|',0,0);
                choices.addAction(QString("%1 · %2 · %3").arg(j+1).arg(caption(other.op),label))->setData(j);
            }
            if(choices.actions().size()==1) choices.addAction("No matching input yet")->setEnabled(false);
            auto original=encode(canvas->graph);
            auto *choice=choices.exec(linkValue->mapToGlobal(QPoint(0,linkValue->height())));
            if(!choice || !choice->data().isValid() || original!=encode(canvas->graph)) return;
            canvas->checkpoint();
            if(choice->data().toString().startsWith("arg.")) {
                canvas->graph[i].sharedValue={};
                canvas->graph[i].value=choice->data().toString();
            } else shareValue(canvas->graph,i,choice->data().toInt());
            canvas->refresh(); });
            connect(design, &QPushButton::clicked, this, [this]
                    {
            int i=canvas->current();
            if (i<0) return;
            const auto node=canvas->graph[i];
            if(kind==GameKind::Tiles && movementParameter(node)) {
                if(pending())status->setText("Apply or cancel your node edits and save the level first.");
                else if(shareMovement)shareMovement({},i);
                return;
            }
            if(node.op=="flight") {editFlight(i);return;}
            if(node.op=="watch") {
                sceneTrigger({{},i});
                return;
            }
            if(choiceType(node.op)=="Input") {
                if(editInput) editInput(node.value);
                return;
            }
            if(node.op=="hud" || node.op=="panel") {
                if(openDesigner) openDesigner();
                return;
            }
            if(musicClip(node.op) || effectClip(node.op)) {
                if(node.value.startsWith("arg.")) {
                    const auto fn=subgraphs::owner(canvas->graph,i);
                    QMenu callers(this);
                    for(int j=0;j<canvas->graph.size();++j) {
                        const auto &n=canvas->graph[j];
                        if(n.op=="call" && subgraphs::name(n)==fn)
                            callers.addAction(QString("Call arguments · %1 · node %2").arg(fn).arg(j+1))->setData(j);
                    }
                    if(callers.isEmpty()) {status->setText("Add a call to "+fn+" to choose the clip.");return;}
                    const auto before=encode(canvas->graph);
                    auto *target=callers.exec(QCursor::pos());
                    if(target && before==encode(canvas->graph)) {
                        const int j=target->data().toInt();
                        canvas->selected={j};canvas->refresh();
                        canvas->designer(j);
                    }
                    return;
                }
                if(editAudio) editAudio({node.value,effectClip(node.op),node.id.toString(),node.op=="musicOnce"},[this,i,original=encode(canvas->graph)](const QString &value) {
                    // The scene remains editable while composing. Never retarget a reordered rule.
                    if(encode(canvas->graph)!=original) return false;
                    if(canvas->graph[i].value!=value) {
                        canvas->checkpoint();
                        assignValue(canvas->graph,i,value);
                        canvas->refresh();
                    }
                    return true;
                });
                return;
            }
            if(node.op=="invoke") {
                const auto fn=node.value.section('|',1);
                const int target=subgraphs::entry(canvas->graph,fn);
                if(target<0) {
                    status->setText("No definition for "+fn+". Use New subgraph… first.");
                    return;
                }
                if(!canvas->openDefinition(i))locateNode(target);
                status->setText("Each prop owns its self. counters. Connect more nodes to this function.");
                return;
            }
            auto apply=[this,i,original=encode(canvas->graph)](const QString &value) {
                if(encode(canvas->graph)!=original) {
                    status->setText("Rules changed. Reopen the node to edit its new value.");
                    return;
                }
                if(value.isEmpty() || value==canvas->graph[i].value) return;
                auto &g=canvas->graph;
                if(g[i].op=="function") {
                    auto next=g;
                    auto issue=subgraphs::setSignature(next,i,value);
                    if(!issue.isEmpty()) {status->setText(issue);return;}
                    canvas->checkpoint();
                    g=std::move(next);
                } else {
                    canvas->checkpoint();
                    assignValue(g,i,value);
                }
                canvas->refresh();
            };
            if(node.op=="function" || node.op=="call") functionDialog(this,canvas->graph,i,apply,manifestPath,editAudio);
            else if(node.op=="box") boxDialog(this,scene,assets,node.value,apply);
            else if(node.op=="lob") lobDialog(this,node.value,apply);
            else if(node.op=="cutscene") editSequence(i,true);
            else if(node.op=="timeline" || node.op=="cameraPath") timelineDialog(this,node.op,node.value,apply);
            else if(node.op=="route" || node.op=="guard") editRoute(this,scene,node.value,node.op=="guard",apply);
            else if(node.op=="machine") machineDialog(this,node.value,apply); });
            panel->addLayout(form);
            auto *order = new QHBoxLayout;
            panel->addLayout(order);
            auto *copyId = new QPushButton("Copy node ID");
            copyId->setToolTip("Copy the persistent ID of this node for an MCP client.");
            panel->addWidget(copyId);
            connect(copyId, &QPushButton::clicked, this, [this]
                    {
            int i=canvas->current();
            if(i>=0) QApplication::clipboard()->setText(canvas->graph.at(i).id.toString(QUuid::WithoutBraces)); });
            auto *earlier = button("Earlier", order, [this]
                                   { canvas->reorder(-1); });
            auto *later = button("Later", order, [this]
                                 { canvas->reorder(1); });
            panel->addStretch();
            canvas->setToolTip("Click an action number to toggle a breakpoint. Double-click a header to zoom in. Home frames all.\n"
                               "Drag + to connect or a diamond to share a value. Matching sockets glow. Drop on empty space to search. Drag a clip here to create a rule. Right-click a node or empty space for a pie. Right-click an input to disconnect.");
            status->setTextFormat(Qt::PlainText);
            status->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
            status->setWordWrap(false);
            status->setMinimumHeight(status->fontMetrics().height());
            outer->addLayout(bottom);
            bottom->setSpacing(3);
            sceneStatus->addWidget(status);
            sceneStatus->addWidget(sceneAction);
            sceneStatus->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
            sceneStatus->setFixedHeight(status->fontMetrics().height() + 2);
            bottom->addWidget(sceneStatus, 1);
            auto *actions = new QHBoxLayout;
            bottom->addLayout(actions);
            actions->addStretch();
            auto *check = button("Check rules", actions, [this]
                                 { diagnostics(); });
            canvas->toggleBreakpoint = [this](int row)
            {
                if (adventure && adventure->debugger)
                {
                    adventure->debugger->command({{"action", "configure"}, {"breakpoint", row - 1}});
                    status->setText(row ? QString("Breakpoint on #%1 · F7 debugs this room").arg(row) : "Breakpoint off");
                    return;
                }
                if (row && dirty)
                {
                    status->setText("Apply node changes before setting a breakpoint.");
                    return;
                }
                if (setBreakpoint)
                    setBreakpoint(row);
                canvas->breakpoint = row;
                canvas->update();
                status->setText(row ? QString("Break before rule #%1 · Press Play").arg(row) : "Breakpoint off");
            };
            revertButton = button("Revert", actions, [this]
                                  { reloadGraph(); });
            applyButton = button("Apply", actions, [this]
                                 { apply(); });
            applyButton->setEnabled(false);
            revertButton->setEnabled(false);
            canvas->designer = [this, design](int i)
            {
                if (!design->isHidden())
                    design->click();
                else
                    canvas->editNode(i);
            };
            canvas->addPieCommands = [this, check, save, design](QMenu &menu, auto &actions, QPoint, int index)
            {
                if (kind == GameKind::Room && index >= 0 && index < canvas->graph.size())
                {
                    const auto ids = inspectTargets(canvas->graph, index);
                    if (!ids.isEmpty() && inspectObjects)
                        actions[PieCommand::Properties] = menu.addAction("Properties", this, [this, ids]
                                                                         { inspectObjects(ids); });
                    actions[PieCommand::Trigger] = menu.addAction("Add Trigger", this, [this, ids]
                                                                  {
                    // Several referenced props need an explicit choice in the Object selector.
                    sceneTrigger({},{},ids.isEmpty()?selectedProp:ids.size()==1?ids.first():QUuid()); });
                }
                // Use the node under the pointer even if it is in a multi-selection.
                if (index >= 0 && index < canvas->graph.size())
                {
                    actions[PieCommand::EditCode] = menu.addAction("Edit Code", this, [this, index, id = canvas->graph[index].id]
                                                                   {
                    if(index<canvas->graph.size() && canvas->graph[index].id==id)canvas->editCode(index); });
                    auto title = designerLabel(canvas->graph[index]);
                    if (subgraphs::integerCall(canvas->graph, index))
                        actions[PieCommand::RouteInteger] = menu.addAction("Route integer result…", this,
                                                                           [this, index, original = encode(canvas->graph)]
                                                                           {
                                                                               if (encode(canvas->graph) == original)
                                                                                   subgraphMenu->integerDialog(index);
                                                                           });
                    if (!title.isEmpty())
                    {
                        auto *shortcut = menu.addAction(title, this, [this, index, design, original = encode(canvas->graph)]
                                                        {
                        if(encode(canvas->graph)!=original) return;
                        canvas->selected={index};
                        canvas->refresh();
                        design->click(); });
                        actions[PieCommand::NodeDesigner] = shortcut;
                    }
                }
                actions[PieCommand::SaveGroup] = save;
                actions[PieCommand::CheckRules] = menu.addAction("Check rules", check, &QPushButton::click);
                actions[PieCommand::Library] = menu.addAction("Node Library", this, [this]
                                                              { showLibrary(); });
            };
            canvas->report = [this](QString text)
            { status->setText(text); };
            configureScope = [=](bool enabled)
            {
                propertyStack->setCurrentIndex(enabled ? 1 : 0);
                canvas->start->setText(enabled ? "Add hotspot…" : "Add Rule");
                addRule->setText(enabled ? "Add hotspot…" : "Add Rule");
                for (auto *action : {append, save, undo, redo, subgraphMenu->menuAction(), duplicate, interfaceAction})
                    action->setVisible(!enabled);
                for (auto *b : {check, applyButton, revertButton})
                    b->setVisible(!enabled);
                scope->setTabText(0, enabled ? "Interactions" : "Scene rules");
                scope->setTabVisible(1, !enabled && !scene.tiles);
                scope->setTabVisible(3, !enabled && !scene.tiles);
                erase->setToolTip(enabled ? "Remove the selected step. Removing a trigger removes its action." : "Remove selected nodes and their unused inputs. Review connected branches before removal.");
                layoutCommands(width());
            };
            canvas->changed = [=]
            {
                upstream->setEnabled(canvas->current() >= 0);
                downstream->setEnabled(canvas->current() >= 0);
                if (adventure)
                {
                    int i = canvas->current();
                    erase->setEnabled(i >= 0);
                    duplicate->setEnabled(false);
                    arrange->setEnabled(canvas->selected.size() >= 2);
                    editNode->setEnabled(i >= 0);
                    link->setEnabled(i >= 0);
                    if (i >= 0 && !syncingAdventure)
                    {
                        const auto row = adventureRows.at(i).toObject();
                        QScopedValueRollback<bool> lock(syncingAdventure, true);
                        adventure->selectAction(row["spot"].toInt(), row["rule"].toInt());
                        side->setCurrentWidget(propertyView);
                    }
                    describeAdventure();
                    if (ribbonChanged)
                        ribbonChanged();
                    return;
                }
                editingArgument = false;
                updatePending();
                const int i = canvas->current();
                const auto count = canvas->selected.size();
                erase->setEnabled(count > 0);
                duplicate->setEnabled(count > 0);
                arrange->setEnabled(count >= 2);
                editNode->setEnabled(i >= 0);
                link->setEnabled(i >= 0);
                if (ribbonChanged)
                    ribbonChanged();
                undo->setEnabled(!canvas->undo.isEmpty());
                redo->setEnabled(!canvas->redo.isEmpty());
                save->setEnabled(!canvas->graph.isEmpty());
                copyId->setVisible(i >= 0);
                earlier->setEnabled(canvas->neighbor(-1) >= 0);
                later->setEnabled(canvas->neighbor(1) >= 0);
                showShot(i>=0 && canvas->graph[i].op=="projectile" ? canvas->graph[i].value : QString());
                form->setRowVisible(join, false);
                picking = -1;
                form->setRowVisible(props, false);
                form->setRowVisible(other, false);
                form->setRowVisible(pickOther, false);
                form->setRowVisible(design, false);
                form->setRowVisible(code, i >= 0);
                const auto type = i < 0 ? QString() : valueType(canvas->graph[i].op);
                form->setRowVisible(linkValue, !type.isEmpty());
                if (!type.isEmpty())
                {
                    const auto id = canvas->graph[i].sharedValue;
                    int count = 0;
                    if (!id.isNull())
                        for (const auto &n : canvas->graph)
                            if (n.sharedValue == id)
                                ++count;
                    linkValue->setText(count > 1 ? QString("Shared %1 · %2 nodes…").arg(type).arg(count) : type == "Cutscene" ? "Reuse cutscene…"
                                                                                                                              : "Share input…");
                    linkValue->setToolTip("Connect a " + type + " value. Changes affect all linked nodes. Choose Make unique to detach.");
                }
                design->setIcon(studio_icons::commandIcon("Edit"));
                argument->setToolTip({});
                advanced->setChecked(false);
                form->setRowVisible(advanced, false);
                form->setRowVisible(values, false);
                form->setRowVisible(pick, false);
                form->setRowVisible(argument, true);
                note->setEnabled(i >= 0);
                note->setText(i < 0 ? QString() : canvas->graph[i].note);
                const int target = canvas->actionTarget();
                const bool canAppend = target >= 0 && (canvas->graph[target].type < Action || canvas->extendsOutcome(target));
                append->setEnabled(canAppend);
                step->setEnabled(canAppend);
                removeStep->setEnabled(count > 0);
                removeRule->setEnabled(i >= 0);
                argument->setPlaceholderText({});
                if (i < 0)
                    form->setRowVisible(argument, false);
                operation->clear();
                operation->setToolTip({});
                argument->clear();
                operation->setEnabled(i >= 0);
                argument->setEnabled(false);
                title->setText(count > 1 ? QString("%1 nodes selected").arg(count) : "Node Properties");
                if (i < 0)
                    return;
                side->setCurrentWidget(propertyView);
                const auto &n = canvas->graph[i];
                title->setText(titles[n.type] + " properties");
                if (n.type == Condition)
                {
                    join->clear();
                    if (n.input >= 0 && canvas->graph[n.input].type == Condition)
                    {
                        join->addItems({"AND", "OR", "AND NOT", "OR NOT"});
                        join->setCurrentText(n.join);
                    }
                    else
                    {
                        join->addItems({"Is true", "NOT"});
                        join->setCurrentIndex(n.join.endsWith("NOT"));
                    }
                    form->setRowVisible(join, true);
                }
                for (const auto &op : canvas->catalog.operations(n.type))
                {
                    operation->addItem(caption(op), op);
                    operation->setItemData(operation->count() - 1, studio_hints::operation(op), Qt::ToolTipRole);
                }
                if (n.type == Trigger && kind == GameKind::Room)
                    triggerCombo(operation, true, {});
                operation->setCurrentIndex(operation->findData(n.op == "watch" ? "watch:" + n.value.section('|', 1, 1) : n.op));
                if (propReference(n.op))
                {
                    form->setRowVisible(props, true);
                    form->setRowVisible(pick, true);
                    if (n.op == "lob" || n.op == "box" || n.op == "timeline" || n.op == "guard" || n.op == "route" || n.op == "machine" || n.op == "invoke")
                    {
                        design->setText(n.op == "lob" ? "Edit lob…" : n.op == "guard"  ? "Guard patrol…"
                                                                  : n.op == "box"      ? "Edit collision box…"
                                                                  : n.op == "timeline" ? "Edit timeline…"
                                                                  : n.op == "machine"  ? "Edit states…"
                                                                  : n.op == "invoke"   ? "Edit function…"
                                                                                       : "Edit waypoints…");
                        form->setRowVisible(design, true);
                    }
                    if (n.op == "watch")
                    {
                        design->setText("Edit object trigger…");
                        form->setRowVisible(design, true);
                        const auto label = prop_trigger::Spec::read(n.value).label();
                        operation->setToolTip(label);
                        status->setText(label);
                    }
                    const auto param = actorDefault(n.op);
                    const bool structured = !param.isEmpty() && !design->isHidden();
                    form->setRowVisible(advanced, structured);
                    form->setRowVisible(argument, !param.isEmpty() && !structured);
                    if (!param.isEmpty())
                    {
                        auto hint = n.op == "lob" ? "X, Z, rise, arc (cm), time (ms), bounce %, contact test, hit, miss" : n.op == "strike"                     ? "HP, damage per strike, drop item or -, defeat signal or -"
                                                                                                                       : n.op == "guard"                        ? "Distance, cone, facing, speed, seen signal, lost signal"
                                                                                                                       : n.op == "timeline"                     ? "Time, X, Z, height, yaw, scale, signal"
                                                                                                                       : n.op == "machine"                      ? "Initial state and transitions"
                                                                                                                       : n.op == "invoke"                       ? "Function name"
                                                                                                                       : n.op == "box"                          ? "Layer, mask, width, height, depth, Y offset, type"
                                                                                                                       : n.op == "notify"                       ? "Event name"
                                                                                                                       : n.op == "rotate"                       ? "Degrees"
                                                                                                                       : n.op == "patrol"                       ? "Delta X, Z, speed"
                                                                                                                       : n.op == "route"                        ? "Speed;x,z;x,z"
                                                                                                                       : n.op == "follow" || n.op == "navigate" ? "Speed"
                                                                                                                       : n.op == "spawn"                        ? "World X, Z"
                                                                                                                       : n.op == "move" || n.op == "duplicate"  ? "Delta X, Z"
                                                                                                                                                                : "Radius, speed";
                        argument->setPlaceholderText(hint);
                        argument->setToolTip(hint);
                        argument->setEnabled(true);
                        argument->setText(n.value.section('|', 1));
                        status->setText(QString("%1 · %2 · Example %3").arg(caption(n.op), hint, param));
                    }
                    props->clear();
                    for (int j = 0; j < scene.objects.size(); ++j)
                        if (eligible(i, j))
                            props->addItem(propName(scene.objects[j].id.toString()), j);
                    props->setCurrentIndex(props->findData(scene.objectIndex(QUuid(n.value.section('|', 0, 0)))));
                    if (n.op == "collision" || n.op == "attach")
                    {
                        form->setRowVisible(other, true);
                        form->setRowVisible(pickOther, true);
                        if (n.op == "attach")
                            status->setText("Target is the child. Other is the parent. Place them at the desired offset.");
                        other->clear();
                        for (int k = 0; k < props->count(); ++k)
                            other->addItem(props->itemText(k), props->itemData(k));
                        other->setCurrentIndex(other->findData(scene.objectIndex(QUuid(n.value.section('|', 1)))));
                    }
                    props->setPlaceholderText(props->count() ? "Select prop" : "No matching prop");
                    return;
                }
                if (kind==GameKind::Tiles && movementParameter(n)) {
                    form->setRowVisible(design,true);
                    design->setText(designerLabel(n));
                }
                if (n.op == "function" || n.op == "call" || n.op == "cutscene" || n.op == "cameraPath" || n.op == "flight" || n.op == "hud" || effectClip(n.op) || musicClip(n.op) || n.op == "panel")
                {
                    form->setRowVisible(design, true);
                    if (musicClip(n.op) || effectClip(n.op))
                        design->setIcon(studio_icons::commandIcon("Audio Studio"));
                    design->setText(!clip_arg::kind(n.op).isEmpty() && n.value.startsWith("arg.") ? "Choose caller…" : n.op == "function" ? "Function parameters…"
                                                                                                                   : n.op == "call"       ? "Call arguments…"
                                                                                                                   : n.op == "cutscene"   ? "Edit cutscene…"
                                                                                                                   : n.op == "flight" ? designerLabel(n)
                                                                                                                   : n.op == "cameraPath" ? "Edit timeline…"
                                                                                                                   : n.op == "panel"      ? "Design panel…"
                                                                                                                   : n.op == "hud"        ? "Design HUD…"
                                                                                                                                          : "Audio Studio…");
                }
                if (namedValue(n.op))
                {
                    const auto type = choiceType(n.op);
                    if (type == "Input")
                    {
                        design->setText("Input Manager…");
                        form->setRowVisible(design, true);
                    }
                    const auto label = musicClip(n.op) ? QString("Music") : effectClip(n.op) ? QString("Sound FX")
                                                                                             : type;
                    valueLabel->setText(label);
                    values->setAccessibleName(label);
                    fillChoices(values, canvas->choices(i), n.value);
                    if (canCreateChoice(n.op))
                        values->addItem("New " + type.toLower() + "…");
                    values->setToolTip(n.op=="lowPower" ? "Keep awake or let Picoware dim the display after its idle timeout." : n.op=="projectile" ? "Choose an existing tile actor to fire at the player." : (audioValue(n.op) || type == "Input") ? "Choose by name. Right-click or Shift+F10 to open the editor." : "Choose a name used in this scene or create one.");
                    form->setRowVisible(values, true);
                }
                if (namedValue(n.op) || !design->isHidden())
                {
                    form->setRowVisible(advanced, true);
                    form->setRowVisible(argument, false);
                }
                const QMap<QString, QString> tips{
                    {"once", "Use local.prize per room or self.prize per prop. Set the counter to 0 to reset."},
                    {"function", "Use Subgraphs → Rename subgraph to update all calls."},
                    {"call", "Name or reward|5,1|points"},
                    {"return", "Use a parameter expression such as arg.amount*(1+arg.bonus)"},
                    {"trackQuest", "Name of the active quest to display on the HUD"},
                    {"rivalHit", "Rival instance name, or Rival1 for the first unnamed opponent"},
                    {"rivalOut", "Rival instance name, or Rival1 for the first unnamed opponent"},
                    {"quest", "Name | required stage | next stage | objective | reward item or -"},
                    {"stage", "Quest name=stage (starts at 0)"},
                    {"cameraPath", "Edit timeline to set camera positions and cue signals."},
                    {"particles", "rain, snow, dust, sparks or off · Count, duration in ms (0 loops), X, Y"},
                    {"body", "Gravity, speed, acceleration, friction"},
                    {"leap", "Upward speed in units per second"},
                    {"setSetting","music=0, sound=1, lowPower=0 or difficulty=2"},
                    {"profile", "on or off · Desktop Play Inspector and device overlay"},
                    {"rig", "eye,ms   ·   follow,distance,lift,ms   ·   fixed,X,Z,height,yaw,ms"}};
                if (QStringList{"fadeIn", "fadeOut", "keepMusic", "musicMarker", "fxPriority", "fxCooldown", "fxRepeat"}.contains(n.op))
                {
                    argument->setToolTip(studio_hints::operation(n.op));
                    status->setText(argument->toolTip());
                }
                if (tips.contains(n.op))
                {
                    argument->setToolTip(tips[n.op]);
                    status->setText(tips[n.op]);
                }
                argument->setPlaceholderText(n.takesValue() ? valueHint(n) : QString());
                argument->setEnabled(n.takesValue());
                argument->setText(n.value);
            };
            connect(join, &QComboBox::activated, this, [=]
                    {
            const int i=canvas->current();
            if (i<0) return;
            canvas->checkpoint();
            canvas->graph[i].join=join->count()==2 ? (join->currentIndex() ? "AND NOT" : "AND") : join->currentText();
            canvas->refresh(); });
            connect(operation, &QComboBox::activated, this, [=]
                    {
            const auto key=operation->currentData().toString();
            const int i=canvas->current();
            if(i<0)return;
            if(key.startsWith("watch:") || key=="watch") {
                const auto &n=canvas->graph[i];
                operation->setCurrentIndex(operation->findData(n.op=="watch"?"watch:"+n.value.section('|',1,1):n.op));
                sceneTrigger({key.section(':',1),i});
            } else canvas->changeOperation(i,key); });
            connect(argument, &QLineEdit::textEdited, this, [=](const QString &text)
                    {
            int i=canvas->current();
            if (i<0) return;
            const auto &node=canvas->graph[i];
            const auto value=actorAction(node.op) ? node.value.section('|',0,0)+"|"+text.trimmed() : text.trimmed();
            if (node.value==value) return;
            if (!editingArgument) canvas->checkpoint();
            editingArgument=true;
            assignValue(canvas->graph,i,value);
            undo->setEnabled(true);redo->setEnabled(false);
            updatePending();
            canvas->update(); });
            connect(argument, &QLineEdit::editingFinished, this, [=]
                    {
            if (!editingArgument) return;
            editingArgument=false;
            const int i=canvas->current();
            if(i>=0 && namedValue(canvas->graph[i].op)) {
                const auto &n=canvas->graph[i];
                fillChoices(values,canvas->choices(i),n.value);
                if(canCreateChoice(n.op)) values->addItem("New "+choiceType(n.op).toLower()+"…");
            }
            updatePending();
            undo->setEnabled(!canvas->undo.isEmpty());
            redo->setEnabled(!canvas->redo.isEmpty()); });
            auto shortcut = [this](QKeySequence seq, auto fn)
            {
                auto *key = new QShortcut(seq, canvas);
                key->setContext(Qt::WidgetShortcut);
                connect(key, &QShortcut::activated, this, fn);
            };
            shortcut(QKeySequence("Shift+A"), [add]
                     { add->showMenu(); });
            shortcut(QKeySequence("Ctrl+G"), [this]
                     {if(!adventure)saveGroup(); });
            reload();
        }

        void target(int index, const QString &name, const QString &manifest, bool reveal) override
        {
            const bool projectChanged = manifestPath != manifest;
            standalone = manifest.isEmpty();
            findProjectNodes->setEnabled(!standalone);
            if (projectChanged)
            {
                explorer->findLocal(false);
                catalog = {};
                projectQuery->clear();
                projectRows->clear();
                manifestPath = manifest;
                loadSettings();
            }
            scope->setTabVisible(3, !scene.tiles && scene.adventure.isEmpty());
            const bool available = index >= 0 && !scene.tiles && scene.adventure.isEmpty();
            selectedProp = available && scene.canOpen(-1, index) ? scene.objects[index].id : QUuid();
            switcher->setVisible(!scene.tiles || !standalone);
            scope->setTabVisible(1, !scene.tiles && scene.adventure.isEmpty());
            scope->setTabEnabled(2, !standalone);
            scope->setTabToolTip(2, standalone ? "Open a project to edit its Game Flow." : "Connect adventure rooms, tile maps and 3D scenes in one game.");
            const bool switched = object->setTarget(available ? index : -1, manifest);
            scope->setTabEnabled(1, available);
            scope->setTabText(1, available ? "Object · " + name : "Select one prop");
            scope->setTabToolTip(1, available ? name : "Select one free object in 3D, 2D Layout or Scene Objects.");
            if (reveal || scope->currentIndex() < 2 || (standalone && scope->currentIndex() == 2))
            {
                if (!available)
                    scope->setCurrentIndex(0);
                else if (switched || reveal)
                    scope->setCurrentIndex(1);
            }
            if (projectChanged)
            {
                describeRules();
                refreshLibrary();
            }
        }

        int ruleForProp(const QUuid &id) const override
        {
            // Search the current graph, including unapplied edits. Prefer a trigger
            // owned by this prop to an action that merely targets it.
            if (id.isNull())
                return -1;
            int action = -1;
            for (int i = 0; i < canvas->graph.size(); ++i)
            {
                const auto &node = canvas->graph[i];
                if (!prop_refs::targets(node.op, node.value).contains(id))
                    continue;
                if (node.type == Trigger)
                    return i;
                if (action < 0)
                    action = i;
            }
            return action;
        }

        bool sceneRulesVisible() const override { return explorer->isVisible(); }
        void chooseLayerType(bool panel) override { designer->chooseLayerType(panel); }
        bool designerPending() const override { return designer->pending(); }
        QWidget *interfaceDesigner() override { return designer; }
        void prepareDesigner(bool reset) override
        {
            canvas->finishEdit();
            designer->begin(kind, reset);
        }
        void insertAudio(const QString &track, bool effect) override
        {
            if (!revealGraph()) return;
            if (!effect)
            {
                int existing = -1;
                const auto issue = clipDestination(canvas->graph, "start", false, existing);
                if (!issue.isEmpty() || existing >= 0)
                {
                    if (canvas->report)
                        canvas->report(issue.isEmpty() ? "Music already starts here. Open that node or use Set music in Audio Studio." : issue);
                    return;
                }
            }
            if (canvas->insertClip(track, effect, -1, nextClipPosition(canvas->graph)))
                canvas->frame();
        }
        void insertPreset(const Preset &preset) override
        {
            if (revealGraph()) insertGroup(&preset, true);
        }
        bool applyObjectPreset(const Preset &preset) override
        {
            return object->applyPreset(preset, [this, preset]
                                       { presets->used(preset); });
        }
        void showLibrary() override
        {
            if (!revealGraph()) return;
            side->show();
            refreshLibrary();
            side->setCurrentWidget(presets);
            presets->search->setFocus();
            presets->search->selectAll();
        }

        void showFlow() override
        {
            if (scope->currentIndex() == 2)
                flowEditor->refresh();
            else
                scope->setCurrentIndex(2);
        }
        void showSettings() override
        {
            if (!adventure && !scene.tiles)
                scope->setCurrentIndex(3);
        }
        Page page() const override { return Page(scope->currentIndex()); }
        bool libraryActive() const override { return page() == Page::Rules && side->currentWidget() == presets; }
        void showSceneRules() override { scope->setCurrentIndex(0); }

        void refreshObjects() override
        {
            explorer->refreshObjects();
            if (object->isVisible())
                object->updateLinks();
        }

        QJsonObject draftData() const override
        {
            QJsonObject data;
            if (dirty || codePending())
                data["graph"] = encode(canvas->graph);
            if (codePending())
                data["nodeCode"] = codePanel->draft();
            if (gameSettings->pending())
                data["settings"] = gameSettings->draftData();
            if (designerPending())
                data["designer"] = designer->draftData();
            if (const auto *flow = flowEditor->draft())
                data["flow"] = *flow;
            return data;
        }
        void restoreDraft(const QJsonObject &data) override
        {
            if (data.contains("flow") && !manifestPath.isEmpty())
                flowEditor->restoreDraft(data["flow"].toObject());
            if (!adventure && data.contains("graph"))
            {
                showSceneRules();
                const auto draft = data["graph"].toArray();
                auto graph = decode(draft, true);
                if (graph.size() != draft.size())
                {
                    status->setText("Unable to read the recovered graph.");
                    return;
                }
                // Recovery restores a draft even when live updates are enabled.
                QScopedValueRollback<bool> pause(live, false);
                canvas->graph = graph;
                canvas->selected.clear();
                explorer->reset();
                canvas->refresh();
                canvas->frame();
            }
            else if (flowEditor->pending())
                showFlow();
            if (data.contains("nodeCode"))
            {
                const auto draft = data["nodeCode"].toObject();
                for (int i = 0; i < canvas->graph.size(); ++i)
                    if (canvas->graph[i].id == QUuid(draft["id"].toString()))
                    {
                        canvas->editCode(i);
                        codePanel->restore(draft);
                        break;
                    }
            }
            if (data.contains("settings") && !scene.tiles)
            {
                gameSettings->restoreDraft(data["settings"].toObject());
                if (!dirty && !flowEditor->pending())
                    showSettings();
            }
            if (data.contains("designer") && !designer->restoreDraft(kind, data["designer"].toObject()))
                status->setText("Unable to read recovered interface layers.");
        }
        void locateNode(int index, QUuid prop = {}) override
        {
            if (revealGraph()) explorer->locate(index, prop);
        }
        bool pending() const override { return dirty || codePending() || gameSettings->pending() || flowEditor->pending(); }
        void setLiveUpdates(bool enabled) override
        {
            canvas->finishEdit();
            live = enabled;
            flowDelay.stop();
            if (live && flowEditor->pending())
                flowDelay.start();
            canvas->refresh();
        }
        QString blockingIssue() const override { return scope->currentIndex() == 2 ? flowIssue : sceneIssue; }

        QJsonArray cutsceneGraph;
        void editCutscene() override
        {
            if (scene.arena || cuts->pending())
                return;
            sync();
            const auto &graph = canvas->graph;
            const int selected = canvas->current();
            if (sceneRulesVisible() && selected >= 0 && graph[selected].op == "cutscene")
            {
                editSequence(selected);
                return;
            }
            if (cuts->active() && cutsceneGraph == encode(graph))
                return;
            QStringList names;
            QList<int> indices;
            for (int i = 0; i < graph.size(); ++i)
                if (graph[i].op == "cutscene")
                {
                    auto name = cutscene::read(graph[i].value)["name"].toString();
                    names << QString("%1 · node %2").arg(name.isEmpty() ? "Untitled" : name).arg(i + 1);
                    indices << i;
                }
            if (indices.size() < 2)
            {
                editSequence(indices.isEmpty() ? -1 : indices.first());
                return;
            }
            const auto original = encode(graph);
            cuts->choose(names, [this, original, indices](int row)
                         {
            if(original==encode(canvas->graph))editSequence(indices.at(row));
            else editCutscene(); });
        }

        void editSequence(int i, bool fromNode = false)
        {
            const auto original = encode(canvas->graph);
            if (!cuts->pending())
                cutsceneGraph = original;
            auto draft = canvas->graph;
            const bool creating = i < 0;
            if (creating)
            {
                // Stage the entire rule outside the working graph. Cancel leaves
                // selection, shared sources and graph history exactly as they were.
                auto sequence = cutscene::read(defaultValue("cutscene"));
                const auto eye = scene.tiles ? QPointF(scene.tiles->start()) : scene.spawn;
                auto frames = sequence["frames"].toArray();
                for (int j = 0; j < frames.size(); ++j)
                {
                    auto key = frames.at(j).toArray();
                    key[2] = eye.x();
                    key[3] = eye.y();
                    key[4] = scene.tiles ? 0. : scene.eyeHeight;
                    key[5] = scene.tiles ? 0. : scene.heading;
                    frames[j] = key;
                }
                sequence["frames"] = frames;
                appendGroup(draft, fromRules(QJsonArray{QJsonValue(QJsonArray{"start", "always", "", "cutscene", cutscene::write(sequence)})}));
                i = draft.size() - 1;
            }
            cuts->edit(scene, assets, draft, i, [this](const QString &id)
                       { return propName(id); }, [this, original, i](Graph next) -> QString
                       {
                sync();
                if(encode(canvas->graph)!=original || sourceRules!=rules() || sourceLayout!=scene.nodeLayout)
                    return "Rules changed. Undo the graph change or cancel and reopen the cutscene.";
                canvas->checkpoint();
                canvas->graph=std::move(next);
                canvas->refresh();
                if(dirty && !sceneRulesVisible() && returnToGraph)returnToGraph();
                if(sceneRulesVisible() && canvas->current()!=i)locateNode(i);
                return {}; }, creating, fromNode);
        }

        void editFlight(int index) override
        {
            if (!scene.tiles || adventure) return;
            sync();
            const auto original = encode(canvas->graph);
            const auto map = scene.tiles->json();
            flight_editor::open(this, *scene.tiles, canvas->graph, index,
                [this, original, map](const Graph &next) -> QString {
                    if (!scene.tiles || scene.tiles->json()!=map || sourceLayout!=scene.nodeLayout ||
                        sourceRules!=rules() || encode(canvas->graph)!=original)
                        return "The level or rules changed. Cancel and reopen Edit flight.";
                    if (codePending() || designerPending() || cuts->pending() || gameSettings->pending())
                        return "Finish the other gameplay draft first.";
                    if (original==encode(next)) return {};
                    QJsonArray rows;
                    if (auto issue=compile(next,GameKind::Tiles,rows);!issue.isEmpty())return issue;
                    if (auto issue=scene.checkTargets(rows);!issue.isEmpty())return issue;
                    if (!dirty) {
                        commit(rows,encode(next),scene.arena);
                        reloadGraph();
                    } else {
                        canvas->checkpoint();
                        canvas->graph=next;
                        canvas->refresh();
                        status->setText("Flight updated in the graph draft. Apply the rules to save it.");
                    }
                    return {};
                });
        }

        void openNodeEditor(int index, bool code = false) override
        {
            if (index < 0 || index >= canvas->graph.size())
                return;
            if (!adventure && (code || canvas->graph[index].op == "code") && !codePending())
            {
                canvas->editCode(index);
                return;
            }
            if (!revealGraph()) return;
            explorer->revealForEdit(index);
            canvas->selected = {index};
            canvas->refresh();
            if (adventure) canvas->editNode(index);
            else canvas->designer(index);
        }
        void reload() override
        {
            loadSettings();
            reloadGraph();
        }

        void reloadGraph()
        {
            paths.reset();
            codePanel->clear();
            ruleStack->setCurrentIndex(0);
            if (scope->currentIndex()==0) setFocusProxy(canvas);
            kind = scene.tiles ? GameKind::Tiles : scene.arena ? GameKind::Arena
                                                               : GameKind::Room;
            canvas->finishEdit(true);
            canvas->catalog = Catalog(kind);
            clearNodeMenu(menu);
            if (adventure)
            {
                dirty = false;
                sceneIssue.clear();
                scope->setTabText(0, "Interactions");
                scope->setCurrentIndex(0);
                loadAdventure(true);
                return;
            }
            // One QAction per block. Family shortcuts share the original action.
            QMap<QString, QMenu *> audioMenus;
            for (Type type : {Trigger, Condition, Action, Else})
            {
                auto *sub = menu->addMenu(titles[type]);
                if (type == Trigger && kind == GameKind::Room)
                {
                    auto *named = sub->addMenu("Object triggers");
                    triggerMenu(named, [this](QString key)
                                { sceneTrigger({key}); });
                    menu->addMenu(named);
                    sub->addSeparator();
                }
                for (const auto &op : canvas->catalog.operations(type))
                {
                    auto *action = sub->addAction(caption(op), this, [this, type, op]
                                                  { canvas->insertBlock(type, op); });
                    action->setData(op);
                    action->setToolTip(studio_hints::operation(op));
                    const auto family = audioFamily(op);
                    if (type != Action || family.isEmpty())
                        continue;
                    auto *&familyMenu = audioMenus[family];
                    if (!familyMenu)
                        familyMenu = new QMenu(family, menu);
                    familyMenu->addAction(action);
                }
            }
            for (auto *family : audioMenus)
            {
                family->setIcon(studio_icons::commandIcon("Audio Studio"));
                menu->addMenu(family);
            }
            menu->addSeparator();
            menu->addMenu(subgraphMenu);
            auto *shortcuts = menu->addMenu("Mechanics");
            shortcuts->menuAction()->setToolTip("Insert a ready-to-edit branch, sequence, timer, reward or shared damage mechanic.");
            for (auto preset : scenePresets(kind))
                if (preset.category == "Mechanics")
                    shortcuts->addAction(preset.name, this, [this, preset]
                                         { insertGroup(&preset); })
                        ->setToolTip(preset.description);
            sourceRules = rules();
            sourceLayout = scene.nodeLayout;
            canvas->graph = sceneGraph(sourceLayout, sourceRules, kind);
            initial = encode(canvas->graph);
            canvas->undo.clear();
            canvas->redo.clear();
            canvas->selected.clear();
            explorer->reset();
            refreshLibrary();
            presets->resetFilter();
            side->setCurrentIndex(0);
            canvas->refresh();
            canvas->frame();
        }

        void sync() override
        {
            described.clear();
            if (adventure)
            {
                loadAdventure(false);
                return;
            }
            if (!gameSettings->pending() && gameSettings->stale())
                loadSettings();
            if (sourceRules == rules() && sourceLayout == scene.nodeLayout)
                return;
            if (!dirty && !codePending())
                reloadGraph();
            else
                status->setText("Scene rules changed. Revert to reload.");
        }

        QString resolveGraphDraft(bool discard, bool preview, QJsonArray &rows) override
        {
            if (codePending())
                return "Apply Code or Cancel the node code draft first.";
            if (!dirty)
                return "No pending scene graph.";
            if (canvas->editingValue())
                return "Finish editing the current node value first.";
            if (!discard)
            {
                if (gameSettings->pending() || designerPending() || flowEditor->pending())
                    return "Finish other pending edits before applying the graph.";
                if (sourceRules != rules() || sourceLayout != scene.nodeLayout)
                    return "The scene changed since this draft was started.";
                auto issue = validateDraft(rows);
                if (!issue.isEmpty())
                    return issue;
            }
            else
                rows = rules();
            if (!preview)
            {
                if (discard)
                    reloadGraph();
                else if (!apply())
                    return "Unable to apply this graph.";
            }
            return {};
        }

        bool apply() override
        {
            if (codePending())
            {
                showSceneRules();
                codePanel->report("Apply or Cancel the current draft before saving the graph.");
                return false;
            }
            object->finishEdit();
            canvas->finishEdit();
            if (!dirty && !gameSettings->pending())
                return true;
            QJsonArray rows;
            int problem = -1;
            auto issue = validateDraft(rows, &problem);
            if (!issue.isEmpty())
            {
                scope->setCurrentIndex(0);
                sceneIssue = issue;
                if (problem >= 0)
                {
                    locateNode(problem);
                    canvas->focusNode(problem);
                }
                showFeedback();
                status->setText(issue);
                return false;
            }
            if ((sourceRules != rules() || sourceLayout != scene.nodeLayout) &&
                QMessageBox::question(this, "Node Editor", "Scene rules changed. Replace them with the panel edits?",
                                      QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel) != QMessageBox::Yes)
                return false;
            if (gameSettings->hudChanged())
            {
                const auto hud = gameSettings->hud();
                if (!commitHud(hud))
                {
                    showSettings();
                    return false;
                }
                gameSettings->original = hud;
            }
            initial = encode(canvas->graph);
            if (dirty || gameSettings->arenaChanged())
                commit(rows, dirty ? initial : sourceLayout, gameSettings->arena());
            gameSettings->originalArena = scene.arena;
            gameSettings->changed();
            sourceRules = rules();
            sourceLayout = scene.nodeLayout;
            canvas->undo.clear();
            canvas->redo.clear();
            canvas->refresh();
            const auto warning = itemWarning(scene, rows, standalone);
            status->setText(warning.isEmpty() ? "Applied to scene" : warning);
            return true;
        }
    };
}

NodeEditor *NodeEditor::create(const Scene &scene, const Library &library)
{
    return new NodeWorkspace(scene, library);
}

QIcon NodeEditor::presetPreview(const studio_nodes::Preset &preset)
{
    using namespace studio_nodes;
    const auto graph = logic::decode(preset.data.toArray());
    QPixmap pix(240, 108);
    pix.fill(Qt::transparent);
    if (graph.isEmpty())
        return QIcon(pix);
    QPainter painter(&pix);
    painter.setRenderHint(QPainter::Antialiasing);
    auto box = bounds(graph);
    const auto scale = qMin(224. / box.width(), 96. / box.height());
    painter.translate(120, 54);
    painter.scale(scale, scale);
    painter.translate(-box.center());
    painter.setPen(QPen(QApplication::palette().text().color(), 8));
    for (auto &node : graph)
        if (node.input >= 0)
            painter.drawLine(graph[node.input].pos + QPointF(widthNode, heightNode / 2), node.pos + QPointF(0, heightNode / 2));
    painter.setPen(Qt::NoPen);
    for (auto &node : graph)
    {
        painter.setBrush(colors[node.type]);
        painter.drawRoundedRect(QRectF(node.pos, QSizeF(widthNode, heightNode)), 14, 14);
    }
    return QIcon(pix);
}

#include "generator_nodes.hpp"
#include "asset_generator.hpp"

studio_nodes::GeneratorView studio_nodes::generatorView(
    std::function<void(int)> select, std::function<void(int)> add,
    std::function<void(int)> remove, std::function<void(QJsonObject)> commit,
    std::function<void(QString)> report)
{
    auto *view = new Canvas;
    view->generatorGraph = true;
    view->setObjectName("GeneratorNodes");
    view->setAccessibleName("Generator nodes");
    view->setAcceptDrops(false);
    view->snapStep = 10;
    view->report = report;
    auto draft = std::make_shared<QJsonObject>();
    auto &chain = view->chain.emplace();
    view->changed = [=]
    { select(view->current()); };
    auto pick = [=](int index)
    {
        if (index < 0 || index >= view->graph.size())
            return;
        view->selected = {index};
        view->refresh();
    };
    chain.edit = pick;
    chain.add = add;
    chain.remove = remove;
    chain.accepts = [=](int from, int to)
    {
        if (to <= 0 || from < 0 || from >= view->graph.size() || to >= view->graph.size())
            return false;
        for (int p = from; p >= 0; p = view->graph[p].input)
            if (p == to)
                return false;
        return true;
    };
    auto reparent = [=](int from, int to)
    {
        try
        {
            commit(author::graphEdit(*draft, {{"op", "edit"}, {"index", to}, {"values", QJsonObject{{"parent", from}}}}));
            pick(to);
        }
        catch (const QString &issue)
        {
            report(issue);
        }
    };
    chain.connect = reparent;
    chain.moved = [=]
    {
        auto updated = *draft;
        auto nodes = updated["nodes"].toArray();
        auto root = view->graph.first().pos;
        for (int i = 1; i < view->graph.size(); ++i)
        {
            auto pos = view->graph.at(i).pos - root;
            auto n = nodes.at(i - 1).toObject();
            n["px"] = pos.x();
            n["py"] = pos.y();
            nodes[i - 1] = n;
        }
        updated["nodes"] = nodes;
        if (author::generatorFor(updated))
            commit(updated);
        else
            report("Keep nodes closer to the model root.");
    };
    chain.menu = [=](int i, QPoint pos)
    {
        QMenu menu(view);
        auto before = *draft;
        if (i > 0)
            menu.addAction("Edit " + view->graph.at(i).op, [=]
                           {if(before==*draft)pick(i); });
        menu.addAction("Add component…", [=]
                       {if(before==*draft)add(qMax(0,i)); });
        if (i > 0)
        {
            if (view->graph.at(i).input > 0)
                menu.addAction("Disconnect from parent", [=]
                               {if(before==*draft)reparent(0,i); });
            menu.addAction("Remove component", [=]
                           {if(before==*draft)remove(i); });
        }
        menu.addAction("Frame all", [=]
                       { view->frame(); });
        menu.exec(pos);
    };
    auto load = [=](const QJsonObject &r, int selected)
    {
        auto nodes = r["nodes"].toArray();
        bool fit = view->graph.size() != nodes.size() + 1;
        *draft = r;
        view->graph.clear();
        view->graph.append(logic::Node{logic::Trigger, "Model", "Combined mesh", {}});
        for (auto item : nodes)
        {
            auto n = item.toObject();
            auto description = QString("%1× · %2 controls").arg(n["copies"].toInt()).arg(n["expose"].toArray().size());
            view->graph.append(logic::Node{logic::Action, n["source"].toString(), description, {n["px"].toDouble(), n["py"].toDouble()}, n["parent"].toInt()});
        }
        pick(qBound(0, selected, int(nodes.size())));
        if (fit)
            view->frame();
    };
    return {view, load, [=]
            { view->frame(); }};
}
