#include "canvas_feedback.hpp"
#include <QImageReader>
#include "item_shortcuts.hpp"
#include "clip_drag.hpp"
#include "node_choices.hpp"
#include "studio_hints.hpp"
#include "project_assets.hpp"
#include <cmath>
#include "flow_editor.hpp"
#include <QMessageBox>
#include "pie_menu.hpp"
#include <QContextMenuEvent>
#include "game_flow.hpp"
#include "flow_story.hpp"
#include "selection_view.hpp"
#include <QListWidget>
#include <QTabWidget>
#include "studio_tools.hpp"
#include <QBoxLayout>
#include <QCheckBox>
#include <QComboBox>
#include <QDragEnterEvent>
#include <QFileDialog>
#include <QJsonDocument>
#include <QLabel>
#include "draft_input.hpp"
#include <QLineEdit>
#include <QMenu>
#include <QMimeData>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QSpinBox>
#include <QToolButton>
#include <QTimer>

namespace
{
    using namespace flow;
    const QColor mint("#77dfba"), gold("#f1c06c"), blue("#86bcff");
    constexpr int widthNode = 178;
    QPointF position(const QJsonObject &node)
    {
        return {node["x"].toDouble(), node["y"].toDouble()};
    }
    QString subtitle(const QJsonObject &node)
    {
        if(storageNodes().contains(node["kind"].toString()))return node["value"].toString();
        if (node["kind"] == "branch")
            return node["test"].toString() + " " + node["value"].toString();
        if (node["kind"] == "level")
            return QFileInfo(node["scene"].toString()).completeBaseName();
        if (node.contains("clip"))
            return node["clip"].toString().section('|', 0, 0);
        return node["title"].toString().section('\n', 0, 0);
    }
    QString caption(const QJsonObject &node)
    {
        const auto text = subtitle(node);
        return name(node["kind"].toString()) + (text.isEmpty() ? QString() : " · " + text);
    }
    QPointF input(const QJsonObject &n) { return position(n) + QPointF(0, 18); }
    QPointF output(const QJsonObject &n, int port) { return position(n) + QPointF(widthNode, 61 + port * 23); }
    QRectF bounds(const QJsonObject &n) { return {position(n), QSizeF(widthNode, 51 + 23 * outputs(n).size())}; }

    class FlowCanvas final : public QWidget, public audio_studio::ClipTarget
    {
    public:
        QJsonObject graph;
        QMap<QString, QStringList> doors;
        QMap<QString, QString> engines;
        QString current = "start";
        QStringList highlighted;
        int markedPort = -1;
        QString artwork;
        bool draggingScene = false, draggingClip = false;
        void previewClip(const audio_studio::Clip *clip) override
        {
            draggingClip = clip != nullptr;
            clearDrop();
        }
        enum Payload
        {
            None,
            Picture,
            Level,
            Audio
        } payload = None;
        QPointF cursor;
        QString payloadIssue, existingLevel;
        std::function<QString(QString)> projectScene;
        QPointF freePosition(QPointF pos) const
        {
            auto overlaps = [&]
            {
                for (auto v : graph)
                    if (bounds(v.toObject()).intersects(QRectF(pos, QSizeF(widthNode, 124))))
                        return true;
                return false;
            };
            while (overlaps())
                pos += QPointF(0, 148);
            return pos;
        }
        static bool acceptsArt(const QString &kind)
        {
            return kind == "menu" || kind == "splash" || kind == "over";
        }
        QString artworkTarget(QPointF pixel) const
        {
            const auto id = hit(world(pixel));
            return acceptsArt(graph.value(id).toObject()["kind"].toString()) ? id : QString();
        }
        std::function<void()> inspect, erase, open;
        std::function<void(int, QString)> edit;
        std::function<void(QPoint, QPointF, QString)> menu;
        std::function<void(QString, QPointF, bool)> drop;
        std::function<void(audio_studio::Clip, QPointF)> dropClip;
        std::function<void(QJsonObject)> commit;
        QPointF offset{30, 35};
        double zoom = 1;
        QPointF origin, mouse, start, pan;
        bool moving = false, panning = false, fitToDock = true;
        int wire = -1;
        FlowCanvas()
        {
            setObjectName("GameFlowCanvas");
            setProperty("customHoverHelp", true);
            setFocusPolicy(Qt::StrongFocus);
            setAcceptDrops(true);
            setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Ignored);
            setToolTip("Drag an output to a node. Right-click a pin to disconnect. Right-click or press Shift+F10 for a pie. Double-click to edit. Drag empty space to pan. Home frames all.");
        }
        QPointF world(QPointF p) const { return (p - offset) / zoom; }
        void resizeEvent(QResizeEvent *event) override
        {
            QWidget::resizeEvent(event);
            if (fitToDock && !moving && !panning && wire < 0)
                frame();
        }
        void frame()
        {
            fitToDock = true;
            QRectF box;
            for (auto v : graph)
                box |= bounds(v.toObject());
            if (box.isEmpty())
                return;
            box.adjust(-36, 0, 36, 68);
            zoom = qBound(.15, qMin((width() - 44) / box.width(), (height() - 36) / box.height()), 1.2);
            offset = QPointF(width() / 2., height() / 2.) - box.center() * zoom;
            update();
        }
        void showEvent(QShowEvent *) override
        {
            QTimer::singleShot(0, this, [this]
                               { frame(); });
        }
        QString hit(QPointF point) const
        {
            for (auto i = graph.begin(); i != graph.end(); ++i)
                if (bounds(i.value().toObject()).adjusted(-10, -5, 10, 5).contains(point))
                    return i.key();
            return {};
        }
        bool event(QEvent *event) override
        {
            if (event->type() != QEvent::ToolTip)
                return QWidget::event(event);
            auto *help = static_cast<QHelpEvent *>(event);
            const auto point = world(help->pos());
            auto id = hit(point);
            if (id.isEmpty())
                return studio_hints::show(this, help, "Game Flow", toolTip());
            auto n = graph.value(id).toObject();
            auto kind = n["kind"].toString();
            QString detail = studio_hints::flow(kind);
            if (kind != "start" && QLineF(point, input(n)).length() <= 12)
                detail = "Input · Drop a connection here to enter this screen or level.";
            if (kind == "level" && !doors.value(n["scene"].toString()).isEmpty() &&
                QLineF(point, position(n) + QPointF(widthNode, 36)).length() <= 9)
                detail = "Doors · " + doors.value(n["scene"].toString()).join(", ");
            const auto ports = outputs(n);
            for (int i = 0; i < ports.size(); ++i)
                if (qAbs(point.y() - output(n, i).y()) <= 11.5)
                {
                    const auto target = destination(n, i);
                    const auto next = graph.value(target).toObject();
                    detail = ports[i] + " → " + (next.isEmpty() ? QString("Unconnected") : name(next["kind"].toString()) + " " + subtitle(next));
                    detail += "\nDrag the output to a node. Right-click the pin to disconnect.";
                }
            return studio_hints::show(this, help, name(kind) + "  " + subtitle(n), detail);
        }
        void paintEvent(QPaintEvent *) override
        {
            QPainter p(this);
            p.fillRect(rect(), QColor("#121d24"));
            p.setPen(QColor("#2b393e"));
            const double step = zoom * (zoom < .5 ? 80 : 40);
            for (double x = std::fmod(offset.x(), step); x < width(); x += step)
                for (double y = std::fmod(offset.y(), step); y < height(); y += step)
                    p.drawPoint(QPointF(x, y));
            p.translate(offset);
            p.scale(zoom, zoom);
            p.setRenderHint(QPainter::Antialiasing);
            auto drawWire = [&](QPointF a, QPointF b, QColor color, bool door = false)
            {
                QPainterPath path(a);
                double bend = qMax(38., qAbs(a.x() - b.x()) * .45);
                if (b.x() > a.x() && b.y() - a.y() > 140 && b.x() - a.x() < 70)
                {
                    path.cubicTo(a + QPointF(12, 40), b - QPointF(44, 0), b);
                }
                else if (b.x() <= a.x() && b.y() > a.y() + 22)
                {
                    const double x = a.x() + 38;
                    path.cubicTo({x, a.y()}, {x, b.y() - 38}, {b.x() - 27, b.y() - 38});
                    path.cubicTo(b - QPointF(55, 38), b - QPointF(50, 0), b);
                }
                else if (b.x() <= a.x())
                {
                    double y = qMax(a.y(), b.y() + 62) + 24;
                    path.cubicTo(a + QPointF(66, 0), {a.x() + 44, y}, {a.x(), y});
                    path.lineTo(b.x(), y);
                    path.cubicTo({b.x() - 44, y}, b - QPointF(64, 0), b);
                }
                else
                    path.cubicTo(a + QPointF(bend, 0), b - QPointF(bend, 0), b);
                p.setBrush(Qt::NoBrush);
                p.setPen(QPen(color, 2.1, door ? Qt::DashLine : Qt::SolidLine));
                p.drawPath(path);
                p.setBrush(color);
                p.setPen(Qt::NoPen);
                p.drawPolygon(QPolygonF{b - QPointF(6, 0), b - QPointF(15, 5), b - QPointF(15, -5)});
            };
            auto shown = graph;
            if (moving)
            {
                auto n = shown[current].toObject();
                const auto v = start + mouse - origin;
                n["x"] = v.x();
                n["y"] = v.y();
                shown[current] = n;
            }
            for (auto it = shown.begin(); it != shown.end(); ++it)
            {
                auto n = it.value().toObject();
                for (int i = 0; i < outputs(n).size(); ++i)
                {
                    auto to = destination(n, i);
                    if (it.key() == current && wire == i)
                        drawWire(output(n, i), mouse, gold);
                    else if (shown.contains(to))
                        drawWire(output(n, i), input(shown[to].toObject()),
                                 highlighted.contains(it.key()) && highlighted.contains(to) ? QColor("#ff7969") : mint);
                }
                for (const auto &path : doors.value(n["scene"].toString()))
                {
                    auto to = levelId(shown, path);
                    if (!to.isEmpty())
                        drawWire(position(n) + QPointF(widthNode, 36), input(shown[to].toObject()), blue, true);
                }
            }
            for (auto it = shown.begin(); it != shown.end(); ++it)
            {
                const auto n = it.value().toObject();
                auto kind = n["kind"].toString();
                const auto accent = kind == "level" ? blue : kind == "start"                ? mint
                                                         : kind == "over" || kind == "exit" ? QColor("#f29189")
                                                         : kind == "menu"                   ? gold
                                                                                            : QColor("#cfadfc");
                p.save();
                p.translate(position(n));
                p.setBrush(QColor("#21313b"));
                p.setPen(QPen(QColor("#536671"), 1));
                const auto body = bounds(n).translated(-position(n));
                p.drawRoundedRect(body, 7, 7);
                if (it.key() == current)
                    canvas_feedback::border(p, body);
                p.fillRect(6, 8, 3, 14, accent);
                QFont f = font();
                f.setPixelSize(13);
                f.setBold(true);
                p.setFont(f);
                p.setPen(accent);
                auto heading = name(kind);
                if (kind == "level")
                {
                    heading = engines.value(n["scene"].toString(), heading);
                    if (n["checkpoint"].toBool())
                        heading += " · Checkpoint";
                }
                p.drawText(16, 19, p.fontMetrics().elidedText(heading, Qt::ElideRight, 156));
                f.setPixelSize(12);
                f.setBold(false);
                p.setFont(f);
                p.setPen(QColor("#c1d3dc"));
                p.drawText(15, 39, p.fontMetrics().elidedText(subtitle(n), Qt::ElideRight, 149));
                p.setPen(Qt::NoPen);
                p.setBrush(mint);
                if (kind != "start")
                    p.drawEllipse(QPointF(0, 18), 5, 5);
                if (kind == "level" && !doors.value(n["scene"].toString()).isEmpty())
                {
                    p.setBrush(blue);
                    p.drawEllipse(QPointF(widthNode, 36), 4, 4);
                }
                auto ports = outputs(n);
                for (int i = 0; i < ports.size(); ++i)
                {
                    const double y = 61 + i * 23;
                    p.setPen(QColor("#344955"));
                    p.drawLine(1, y - 12, widthNode - 1, y - 12);
                    p.setPen(QColor("#edf4f6"));
                    if (kind == "menu" && n["resume"].toInt() == i + 1)
                        p.setPen(mint);
                    p.drawText(QRectF(8, y - 11, 155, 22), Qt::AlignVCenter | Qt::AlignRight,
                               p.fontMetrics().elidedText(ports[i], Qt::ElideRight, 151));
                    const bool bad = (it.key() == current && i == markedPort) ||
                                     (kind != "level" && !shown.contains(destination(n, i)));
                    p.setPen(QPen(bad ? QColor("#ff7969") : mint, bad ? 4 : 2));
                    p.setBrush(destination(n, i).isEmpty() ? QColor("#132027") : mint);
                    p.drawEllipse(QPointF(widthNode, y), 5, 5);
                }
                p.restore();
            }
            const bool image = payload == Picture || !artwork.isEmpty();
            if (wire < 0 && !image && !draggingScene && !draggingClip && payload == None)
                return;
            p.resetTransform();
            const auto point = wire >= 0 ? offset + mouse * zoom : cursor;
            const bool active = wire >= 0 || payload != None;
            const auto over = active ? hit(world(point)) : QString();
            const auto issue = dropIssue(point);
            if (wire >= 0 || image)
            {
                for (auto it = shown.begin(); it != shown.end(); ++it)
                {
                    const auto n = it.value().toObject();
                    const bool valid = wire >= 0 ? it.key() != "start" : acceptsArt(n["kind"].toString()) && payloadIssue.isEmpty();
                    if (!valid && it.key() != over)
                        continue;
                    const auto box = bounds(n);
                    canvas_feedback::destination(p, QRectF(offset + box.topLeft() * zoom, box.size() * zoom).adjusted(-3, -3, 3, 3),
                                                 it.key() == over, valid);
                }
            }
            else
            {
                canvas_feedback::destination(p, rect().adjusted(3, 3, -3, -3), active, issue.isEmpty());
                if (active && issue.isEmpty())
                {
                    const auto box = existingLevel.isEmpty() ? QRectF(freePosition(world(point)), QSizeF(widthNode, payload == Level ? 97 : 74)) : bounds(graph.value(existingLevel).toObject());
                    canvas_feedback::destination(p, QRectF(offset + box.topLeft() * zoom, box.size() * zoom), true);
                }
            }
            if (active)
            {
                const QString label = wire >= 0 ? "Connect" : image                 ? "Set screen artwork"
                                                          : payload == Audio        ? "Add audio"
                                                          : existingLevel.isEmpty() ? "Add level"
                                                                                    : "Select existing level";
                canvas_feedback::hint(p, rect(), point.toPoint(), issue.isEmpty() ? label : issue, issue.isEmpty());
            }
        }
        void wheelEvent(QWheelEvent *e) override
        {
            fitToDock = false;
            const auto anchor = world(e->position());
            zoom = qBound(.15, zoom * std::pow(1.13, e->angleDelta().y() / 120.), 2.5);
            offset = e->position() - anchor * zoom;
            update();
        }
        void mousePressEvent(QMouseEvent *e) override
        {
            setFocus();
            mouse = origin = world(e->position());
            auto id = hit(mouse);
            if (id.isEmpty() || e->button() == Qt::MiddleButton)
            {
                if (e->button() == Qt::RightButton)
                    menu(e->globalPosition().toPoint(), mouse, {});
                else
                {
                    panning = true;
                    pan = e->position() - offset;
                }
                return;
            }
            current = id;
            auto n = graph[id].toObject();
            inspect();
            update();
            for (int i = 0; i < outputs(n).size(); ++i)
                if (QLineF(output(n, i), mouse).length() < 12)
                {
                    if (e->button() == Qt::RightButton)
                        edit(i, {});
                    else
                        wire = i;
                    return;
                }
            if (e->button() == Qt::RightButton)
            {
                menu(e->globalPosition().toPoint(), mouse, id);
                return;
            }
            start = position(n);
            moving = true;
        }
        void mouseMoveEvent(QMouseEvent *e) override
        {
            if (panning)
            {
                fitToDock = false;
                offset = e->position() - pan;
            }
            mouse = world(e->position());
            update();
        }
        void mouseReleaseEvent(QMouseEvent *e) override
        {
            mouse = world(e->position());
            const int from = wire;
            const bool drag = moving;
            moving = panning = false;
            wire = -1;
            if (from >= 0)
            {
                const auto to = hit(mouse);
                if (!to.isEmpty() && to != "start")
                    edit(from, to);
            }
            else if (drag && QLineF(mouse, origin).length() > 2)
            {
                auto next = graph;
                auto n = next[current].toObject();
                auto v = start + mouse - origin;
                n["x"] = qRound(v.x());
                n["y"] = qRound(v.y());
                next[current] = n;
                commit(next);
            }
            update();
        }
        void mouseDoubleClickEvent(QMouseEvent *e) override
        {
            moving = false;
            if (!hit(world(e->position())).isEmpty())
                open();
        }
        void contextMenuEvent(QContextMenuEvent *e) override
        {
            if (e->reason() == QContextMenuEvent::Keyboard)
            {
                const auto center = bounds(graph.value(current).toObject()).center();
                menu(mapToGlobal((offset + center * zoom).toPoint()), center, current);
            }
            e->accept();
        }
        void keyPressEvent(QKeyEvent *e) override
        {
            if (e->key() == Qt::Key_Menu || (e->key() == Qt::Key_F10 && e->modifiers() == Qt::ShiftModifier))
            {
                const auto center = bounds(graph.value(current).toObject()).center();
                menu(mapToGlobal((offset + center * zoom).toPoint()), center, current);
            }
            else if (e->key() == Qt::Key_Home)
                frame();
            else if (e->key() == Qt::Key_Delete)
                erase();
            else if (e->key() == Qt::Key_Escape)
            {
                wire = -1;
                moving = panning = false;
                update();
            }
            else
                QWidget::keyPressEvent(e);
        }
        QString dropIssue(QPointF at) const
        {
            if (wire >= 0)
            {
                auto id = hit(world(at));
                if (id.isEmpty() || id == "start")
                    return "Connect to a node other than Game Start";
            }
            if (!payloadIssue.isEmpty())
                return payloadIssue;
            if ((payload == Audio || payload == Level) && existingLevel.isEmpty() && graph.size() >= 128)
                return "Game Flow allows up to 128 nodes";
            if (payload == Picture && artworkTarget(at).isEmpty())
                return "Choose a menu, splash or game over screen";
            return {};
        }
        void clearDrop()
        {
            payload = None;
            payloadIssue.clear();
            existingLevel.clear();
            update();
        }
        void dragEnterEvent(QDragEnterEvent *e) override
        {
            clearDrop();
            const auto *mime = e->mimeData();
            if (dynamic_cast<const audio_studio::ClipDrag *>(mime))
                payload = Audio;
            else if (mime->hasFormat(sceneAssetMime))
            {
                payload = Picture;
                if (artwork.isEmpty() || mime->data(sceneAssetMime) != artwork.toUtf8())
                    payloadIssue = "Choose a billboard or textured model";
            }
            else if (mime->hasUrls())
            {
                const auto file = mime->urls().first().toLocalFile();
                if (file.endsWith(".picoscene", Qt::CaseInsensitive))
                {
                    payload = Level;
                    const auto relative = projectScene(file);
                    if (relative.isEmpty())
                        payloadIssue = "Choose a level inside this project";
                    else
                        existingLevel = levelId(graph, relative);
                }
                else
                {
                    payload = Picture;
                    if (file.isEmpty() || QImageReader::imageFormat(file).isEmpty())
                        payloadIssue = "Choose a readable image";
                }
            }
            else
                return;
            cursor = e->position();
            e->acceptProposedAction();
        }
        void dragMoveEvent(QDragMoveEvent *e) override
        {
            cursor = e->position();
            update();
            if (payload != None && dropIssue(cursor).isEmpty())
                e->acceptProposedAction();
            else
                e->ignore();
        }
        void dragLeaveEvent(QDragLeaveEvent *) override { clearDrop(); }
        void dropEvent(QDropEvent *e) override
        {
            const bool valid = payload != None && dropIssue(e->position()).isEmpty();
            clearDrop();
            if (!valid)
            {
                e->ignore();
                return;
            }
            if (auto *data = dynamic_cast<const audio_studio::ClipDrag *>(e->mimeData()))
            {
                dropClip(data->clip, world(e->position()));
                e->setDropAction(Qt::CopyAction);
                e->accept();
                return;
            }
            auto urls = e->mimeData()->urls();
            if (e->mimeData()->hasFormat(sceneAssetMime))
            {
                if (artwork.isEmpty() || e->mimeData()->data(sceneAssetMime) != artwork.toUtf8() || artworkTarget(e->position()).isEmpty())
                    return;
                drop(artwork, world(e->position()), true);
            }
            else if (!urls.isEmpty())
                drop(urls.first().toLocalFile(), world(e->position()), false);
            e->acceptProposedAction();
        }
    };
    class SceneList final : public canvas_feedback::Source<QListWidget>
    {
        QMimeData *mimeData(const QList<QListWidgetItem *> &items) const override
        {
            auto *data = new QMimeData;
            if (!items.isEmpty())
                data->setUrls({QUrl::fromLocalFile(items.first()->data(Qt::UserRole).toString())});
            return data;
        }
    };

    class FlowPanel final : public FlowEditor
    {
        QTabWidget *tabs = new QTabWidget;
        SceneList *scenes = new SceneList;
        FlowCanvas *canvas = new FlowCanvas;
        QScrollArea *side = new QScrollArea;
        QLabel *status = new QLabel;
        QToolButton *add = new QToolButton;
        QPushButton *save, *undo, *redo, *removeNode = nullptr;
        QString manifest;
        QJsonObject initial;
        QList<QJsonObject> past, future;
        bool loaded = false;
        void message(const QString &s)
        {
            status->setText(s);
            status->setToolTip(s);
        }
        void sync(bool notify = true)
        {
            canvas->highlighted.clear();
            canvas->markedPort = -1;
            canvas->update();
            undo->setEnabled(!past.isEmpty());
            redo->setEnabled(!future.isEmpty());
            save->setEnabled(pending());
            message(pending() ? "Unsaved flow" : "Drag pins to connect · Dashed links are doors");
            if (notify && changed)
                changed();
        }
        void updateDoors()
        {
            QStringList paths;
            for (auto v : canvas->graph)
                if (v.toObject()["kind"] == "level")
                    paths << v.toObject()["scene"].toString();
            if (!describeLevels)
                return;
            levels = describeLevels(paths);
            canvas->doors.clear();
            canvas->engines.clear();
            for (auto it = levels.begin(); it != levels.end(); ++it)
            {
                const auto info = it.value().toObject();
                canvas->doors[it.key()] = info["doors"].toVariant().toStringList();
                const auto engine = info["engine"].toString();
                canvas->engines[it.key()] = engine == "tiles" ? "Tile map" : engine == "room" ? "3D scene"
                                                                                              : "Adventure";
            }
        }
        void change(const QJsonObject &graph, bool rebuild = true)
        {
            if (graph == canvas->graph)
                return;
            past.append(canvas->graph);
            if (past.size() > 80)
                past.removeFirst();
            future.clear();
            canvas->graph = graph;
            if (rebuild)
            {
                updateDoors();
                inspect();
            }
            sync();
        }
        void history(QList<QJsonObject> &from, QList<QJsonObject> &to)
        {
            if (from.isEmpty())
                return;
            to.append(canvas->graph);
            canvas->graph = from.takeLast();
            updateDoors();
            inspect();
            sync();
        }
        // Like the Node Editor canvas, keep history keys inside the draft.
        // Non-editable combos otherwise consume letters for incremental search.
        bool eventFilter(QObject *watched, QEvent *event) override
        {
            if (event->type() == QEvent::ShortcutOverride || event->type() == QEvent::KeyPress)
            {
                const auto *key = static_cast<QKeyEvent *>(event);
                const bool back = key->matches(QKeySequence::Undo);
                if (back || key->matches(QKeySequence::Redo))
                {
                    event->accept();
                    auto *action = back ? undo : redo;
                    if (event->type() == QEvent::KeyPress && action->isEnabled())
                    {
                        canvas->setFocus();
                        action->click();
                    }
                    return true;
                }
            }
            return FlowEditor::eventFilter(watched, event);
        }
        void field(const QString &key, QJsonValue value, bool rebuild = false)
        {
            auto graph = canvas->graph;
            auto node = graph[canvas->current].toObject();
            node[key] = value;
            graph[canvas->current] = node;
            change(graph, rebuild);
        }
        void editDraft(QJsonObject request)
        {
            auto graph = canvas->graph;
            request["id"] = canvas->current;
            QJsonObject result;
            auto issue = flow::edit(graph, request, result);
            if (!issue.isEmpty())
            {
                message(issue);
                return;
            }
            if (request["operation"] == "remove")
                canvas->current = "start";
            if (result.contains("id"))
                canvas->current = result["id"].toString();
            change(graph);
            if (result.contains("id"))
                canvas->frame();
        }
        void link(int port, const QString &to)
        {
            editDraft({{"operation", "connect"}, {"port", port}, {"target", to}});
        }
        void erase()
        {
            const auto id = canvas->current;
            const auto graph = canvas->graph;
            if (id == "start" || !graph.contains(id))
            {
                message("Game Start is required.");
                return;
            }
            const auto links = graph[id].toObject()["to"].toArray();
            bool incoming = false;
            for (auto it = graph.begin(); it != graph.end(); ++it)
                incoming |= it.value().toObject()["to"].toArray().contains(id);
            bool reconnect = false;
            if (incoming && links.size() == 1 && links.first() != id && graph.contains(links.first().toString()))
            {
                auto choice = QMessageBox::question(this, "Remove Node", "Reconnect incoming links to " + caption(graph[links.first().toString()].toObject()) + "? Choose No to disconnect them.",
                                                    QMessageBox::Yes | QMessageBox::No | QMessageBox::Cancel, QMessageBox::Cancel);
                if (choice == QMessageBox::Cancel || graph != canvas->graph || id != canvas->current)
                    return;
                reconnect = choice == QMessageBox::Yes;
            }
            editDraft({{"operation", "remove"}, {"reconnect", reconnect}});
        }
        void saveScreens()
        {
            QJsonObject result;
            auto issue = flow::edit(canvas->graph, {{"operation", "group"}, {"id", canvas->current}}, result);
            if (!issue.isEmpty())
            {
                message(issue);
                return;
            }
            draft_input::text(this, "Save Screen Group", "Project group name", {},
                              [this, result, graph = canvas->graph, id = canvas->current, path = manifest](QString label) -> QString
                              {
                                  if (graph != canvas->graph || id != canvas->current || path != manifest)
                                      return "Game Flow changed. Select the screens again.";
                                  const auto issue = project_assets::Store(QFileInfo(manifest).absoluteDir()).save("screenGroup", label, result["group"]);
                                  if (issue.isEmpty())
                                      message("Saved under Add Node → Screen Groups.");
                                  return issue;
                              });
        }
        QString insert(QJsonObject &graph, QString kind, QPointF pos, QString path = {}, QString clip = {})
        {
            int i = 1;
            while (graph.contains("n" + QString::number(i)))
                ++i;
            const auto id = "n" + QString::number(i);
            QJsonObject n{{"kind", kind}, {"x", qRound(pos.x())}, {"y", qRound(pos.y())}};
            if(storageNodes().contains(kind))
                n["value"]=kind=="deleteSetting"?"music":kind=="settingIs" || kind=="setSetting"?"music=1":"flow";
            if (kind == "level")
                n["scene"] = path;
            if (!clip.isEmpty())
                n["clip"] = clip;
            if (kind == "branch")
            {
                n["test"] = "has";
                n["value"] = "Key";
            }
            if (kind == "menu" || kind == "over")
            {
                n["title"] = kind == "over" ? "Game Over" : QFileInfo(manifest).completeBaseName().left(32);
                n["choices"] = kind == "over" ? QJsonArray{"Retry", "Main Menu"} : QJsonArray{"New Game", "Credits", "Quit"};
            }
            if (kind == "splash" || kind == "fade" || kind == "credits")
            {
                n["title"] = kind == "credits" ? "Credits\nMade with Pico Scene Studio" : kind == "fade" ? "Get ready"
                                                                                                         : "Studio Logo";
                n["ms"] = kind == "credits" ? 6000 : kind == "fade" ? 1000
                                                                    : 2000;
                n["skip"] = true;
            }
            QJsonArray links;
            for (int j = 0; j < outputs(n).size(); ++j)
                links.append("");
            n["to"] = links;
            QJsonObject result;
            if (!flow::edit(graph, {{"operation", "put"}, {"id", id}, {"node", n}}, result).isEmpty())
                return {};
            return id;
        }
        void titleMenu()
        {
            auto g = canvas->graph;
            auto start = g["start"].toObject();
            const auto first = destination(start, 0);
            if (g[first].toObject()["kind"] != "level")
            {
                message("Connect Game Start directly to a Level first.");
                return;
            }
            if (g.size() > 124)
            {
                message("Title Menu Setup needs space for four nodes.");
                return;
            }
            auto base = position(g[first].toObject()) - QPointF(690, 0);
            start["x"] = base.x();
            start["y"] = base.y();
            g["start"] = start;
            const auto logo = insert(g, "splash", base + QPointF(230, 0));
            const auto menu = insert(g, "menu", base + QPointF(460, 0));
            const auto credits = insert(g, "credits", base + QPointF(690, 154));
            const auto exit = insert(g, "exit", base + QPointF(690, 296));
            auto to = [&](QString id, QJsonArray links)
            {auto n=g[id].toObject();n["to"]=links;g[id]=n; };
            to("start", {logo});
            to(logo, {menu});
            to(menu, {first, credits, exit});
            to(credits, {menu});
            canvas->current = menu;
            change(g);
            canvas->frame();
            checkFlow();
        }
        void addNode(QString kind, QPointF pos, QString path = {}, QString dropped = {})
        {
            auto g = canvas->graph;
            if (kind == "level" && path.isEmpty())
            {
                for (auto &candidate : projectScenes(manifest))
                    if (levelId(g, candidate).isEmpty())
                    {
                        path = candidate;
                        break;
                    }
                if (path.isEmpty())
                {
                    message("Save another scene in this project first.");
                    return;
                }
            }
            if (kind == "level" && !levelId(g, path).isEmpty())
            {
                canvas->current = levelId(g, path);
                inspect();
                canvas->frame();
                return;
            }
            if (g.size() >= 128)
            {
                message("Game Flow allows up to 128 nodes.");
                return;
            }
            pos = canvas->freePosition(pos);
            canvas->current = insert(g, kind, pos, path, dropped);
            change(g);
            canvas->frame();
        }
        void loadImage(const QString &path)
        {
            if (path.isEmpty())
                return;
            const auto art = encodePicture(QImage(path));
            if (art.isEmpty())
            {
                message("Cannot read this image.");
                return;
            }
            field("art", art, true);
        }
        void populate(QMenu *menu, QPointF pos)
        {
            menu->addAction("Title Menu Setup", this, [this]
                            { titleMenu(); });
            menu->addSeparator();
            if (!project_assets::projectId(manifest).isEmpty())
            {
                auto *groups = menu->addMenu("Screen Groups");
                for (auto entry : project_assets::Store(QFileInfo(manifest).absoluteDir()).values("screenGroup"))
                    groups->addAction(entry.first, this, [this, entry, pos]
                                      {
                    const auto group=entry.second.toObject(),nodes=group["nodes"].toObject();
                    auto anchor=pos;
                    const auto origin=position(nodes[group["entry"].toString()].toObject());
                    QRectF area;
                    for(auto n:nodes)area|=bounds(n.toObject()).translated(-origin);
                    for(auto v:canvas->graph) {
                        auto b=bounds(v.toObject());
                        if(b.adjusted(-20,-20,20,20).intersects(area.translated(anchor))) {
                            for(auto other:canvas->graph)anchor.setY(qMax(anchor.y(),bounds(other.toObject()).bottom()+32-area.top()));
                            break;
                        }
                    }
                    editDraft({{"operation","insertGroup"},{"group",group},{"x",anchor.x()},{"y",anchor.y()}}); });
                groups->setEnabled(!groups->isEmpty());
            }
            auto *storage=menu->addMenu("Settings and saves");
            for(const auto &kind:storageNodes().keys())
                storage->addAction(name(kind),this,[=]{addNode(kind,pos);})->setToolTip(studio_hints::flow(kind));
            for (QString kind : {"splash", "menu", "level", "branch", "music", "sound", "stopMusic", "fade", "over", "credits", "exit"})
                menu->addAction(name(kind), this, [=]
                                { addNode(kind, pos); })
                    ->setToolTip(studio_hints::flow(kind));
        }
        QString editLabel(const QString &kind) const
        {
            if (kind == "music" || kind == "sound")
                return "Open Audio Studio";
            if(storageNodes().contains(kind))return "Edit "+name(kind);
            if (kind == "branch")
                return "Edit Branch";
            if (kind == "level")
                return "Open Level";
            if (kind == "splash")
                return "Edit Logo";
            if (kind == "menu")
                return "Edit Menu";
            if (kind == "over")
                return "Edit Game Over";
            if (kind == "fade")
                return "Edit Transition";
            if (kind == "credits")
                return "Edit Credits";
            return "Inspector";
        }
        void pie(QPoint at, QPointF pos, const QString &id)
        {
            using C = PieCommand;
            // The keyboard target can be obscured by another node at the same position.
            if (!id.isEmpty() && !canvas->graph.contains(id))
                return;
            const auto node = canvas->graph.value(id).toObject();
            auto kind = node["kind"].toString();
            QMenu commands;
            QHash<C, QAction *> actions;
            actions[C::FlowAdd] = commands.addAction("Add Node", this, [=]
                                                     {
            QMenu items;
            populate(&items,id.isEmpty()?pos:position(node)+QPointF(230,0));
            items.exec(at); });
            actions[C::FlowSetup] = commands.addAction("Title Menu Setup", this, [this]
                                                       { titleMenu(); });
            actions[C::FlowSave] = commands.addAction("Save Flow", this, [this]
                                                      { apply(); });
            actions[C::FlowSave]->setEnabled(pending());
            actions[C::FlowCheck] = commands.addAction("Check", this, [this]
                                                       { checkFlow(); });
            actions[C::FlowScenes] = commands.addAction("Scenes", this, [this]
                                                        { tabs->setCurrentIndex(1); });
            actions[C::FrameAll] = commands.addAction("Frame All", canvas, &FlowCanvas::frame);
            actions[C::FlowPlay] = commands.addAction("Play Game", this, [this]
                                                      {if (playGame) playGame(); });
            if (!id.isEmpty())
            {
                actions[C::FlowEdit] = commands.addAction(editLabel(kind), this, [this]
                                                          { canvas->open(); });
                actions[C::Frame] = commands.addAction("Frame", this, [this, node]
                                                       {
                canvas->fitToDock=false;
                canvas->zoom=1.2;
                canvas->offset=QPointF(canvas->rect().center())-bounds(node).center()*canvas->zoom;
                canvas->update(); });
                actions[C::Delete] = commands.addAction("Delete", this, [this]
                                                        { erase(); });
                actions[C::Delete]->setEnabled(kind != "start");
                actions[C::FlowLinks] = commands.addAction("Connect", this, [this, at, node]
                                                           {
                QMenu ports;
                const auto labels=outputs(node);
                for (int i=0;i<labels.size();++i) {
                    auto *menu=ports.addMenu(labels[i]);
                    menu->addAction("Disconnect",this,[this,i]{link(i,{});});
                    const auto &graph=canvas->graph;
                    for (auto it=graph.begin();it!=graph.end();++it) {
                        auto key=it.key();
                        if (key!="start") menu->addAction(caption(it.value().toObject()),this,[this,i,key]{link(i,key);});
                    }
                }
                ports.exec(at); });
                actions[C::FlowLinks]->setEnabled(!outputs(node).isEmpty());
            }
            showPieMenu(canvas, at, id.isEmpty() ? PieContext::FlowGraph : PieContext::FlowNode, actions);
        }
        void checkFlow() override
        {
            const auto issue = check(canvas->graph, false);
            message(issue.isEmpty() ? "Game Flow links and player starts checked" : issue);
            if (checked)
                checked(issue);
        }
        void inspect()
        {
            tabs->setCurrentIndex(0);
            if (!canvas->graph.contains(canvas->current))
                canvas->current = "start";
            const auto node = canvas->graph[canvas->current].toObject();
            const auto kind = node["kind"].toString();
            if (removeNode)
                removeNode->setEnabled(kind != "start");
            if (auto *old = side->takeWidget())
            {
                old->hide();
                old->deleteLater();
            }
            auto *panel = new QWidget;
            auto *layout = new QVBoxLayout(panel);
            layout->setContentsMargins(6, 4, 6, 6);
            layout->setSpacing(4);
            auto label = [&](QString text)
            {
                auto *l = new QLabel(text);
                l->setTextFormat(Qt::PlainText);
                l->setWordWrap(true);
                layout->addWidget(l);
                return l;
            };
            auto button = [&](QString text, auto fn)
            {
                auto *b = new QPushButton(text);
                layout->addWidget(b);
                connect(b, &QPushButton::clicked, b, fn);
            };
            label(kind == "level" ? canvas->engines.value(node["scene"].toString(), name(kind)) : name(kind))->setObjectName("PanelHeading");
            auto combo = [&]
            {
                auto *box = new QComboBox;
                box->installEventFilter(this);
                box->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
                layout->addWidget(box);
                return box;
            };
            if (kind == "level")
            {
                auto *scene = combo();
                scene->setAccessibleName("Scene");
                for (auto &path : projectScenes(manifest))
                    scene->addItem(path);
                scene->setCurrentIndex(scene->findText(node["scene"].toString()));
                connect(scene, &QComboBox::activated, scene, [this, scene]
                        { field("scene", scene->currentText(), true); });
                label("Carry into level");
                auto *carry = new QLineEdit(node["carry"].toString());
                carry->setAccessibleName("Carry into level");
                carry->setPlaceholderText("item:Key, flag:ready");
                carry->setToolTip("Import progress from the last completed level. Use item:Key, flag:flag_open, counter:gold or quest:courier. Adventures accept items and story flags.");
                const bool story = levels.value(node["scene"].toString()).toObject()["engine"] == "adventure";
                QStringList storyItems;
                if (story)
                    for (auto info : levels)
                        if (info.toObject()["engine"] == "adventure")
                            storyItems += info.toObject()["progress"].toVariant().toStringList();
                auto *summary = label({});
                auto *pick = new QPushButton("Choose progress…");
                pick->setObjectName("FlowPickProgress");
                auto *menu = new QMenu(pick);
                pick->setMenu(menu);
                layout->addWidget(pick);
                auto *advanced = new QCheckBox("Advanced");
                advanced->setAccessibleName("Advanced carry list");
                layout->addWidget(advanced);
                layout->addWidget(carry);
                carry->hide();
                connect(advanced, &QCheckBox::toggled, carry, &QWidget::setVisible);
                auto entries = [](QString text)
                {
                    QStringList result;
                    for (auto s : text.split(',', Qt::SkipEmptyParts))
                        result.append(s.trimmed());
                    return result;
                };
                auto pretty = [](QString part)
                {
                    auto k = part.section(':', 0, 0);
                    if (!k.isEmpty())
                        k[0] = k.at(0).toUpper();
                    return k + " · " + part.section(':', 1);
                };
                auto updateSummary = [=](QString text)
                {
                    QStringList labels;
                    for (auto s : entries(text))
                        labels << pretty(s);
                    summary->setText(labels.isEmpty() ? QString("No imports") : labels.join("\n"));
                };
                summary->setTextFormat(Qt::PlainText);
                updateSummary(carry->text());
                connect(carry, &QLineEdit::textChanged, carry, updateSummary);
                connect(carry, &QLineEdit::textEdited, carry, [this](QString s)
                        { field("carry", s); });
                connect(menu, &QMenu::aboutToShow, menu, [this, menu, entries, carry, pretty, story, storyItems]
                        {
                menu->clear();
                auto selected=entries(carry->text());
                auto options=selected;
                for(auto info:levels)for(auto raw:info.toObject()["progress"].toArray()) {
                    auto token=raw.toString();
                    if(!story || storyItems.contains(token) || token.startsWith("flag:flag_"))options<<token;
                }
                options.removeDuplicates();options.sort();
                if(options.isEmpty())menu->addAction("No progress found. Use Advanced.")->setEnabled(false);
                for(const auto &token:options) {
                    auto *a=menu->addAction(pretty(token).replace("&","&&"));
                    a->setCheckable(true);a->setChecked(selected.contains(token));
                    connect(a,&QAction::triggered,carry,[=](bool on) mutable {
                        if(on)selected.append(token);else selected.removeAll(token);
                        carry->setText(selected.join(", "));
                        field("carry",carry->text());
                    });
                } });
                auto *checkpoint = new QCheckBox("Save checkpoint on entry");
                checkpoint->setObjectName("FlowCheckpoint");
                checkpoint->setToolTip("Save the level and incoming progress. Choose a Continue button on Main Menu to restore it.");
                checkpoint->setChecked(node["checkpoint"].toBool());
                layout->addWidget(checkpoint);
                connect(checkpoint, &QCheckBox::toggled, checkpoint, [this](bool on)
                        { field("checkpoint", on ? QJsonValue(true) : QJsonValue(QJsonValue::Undefined)); });
                button("Open Level", [this]
                       { canvas->open(); });
                label("End game → Completed\nFail level → Failed\nUnwired outcomes restart this level.");
                for (auto path : canvas->doors.value(node["scene"].toString()))
                    label("Door → " + path);
            }
            if (kind == "music" || kind == "sound")
            {
                const auto target = canvas->current;
                logic::Graph clips{{logic::Action, kind, node["clip"].toString()}};
                for (auto it = canvas->graph.constBegin(); it != canvas->graph.constEnd(); ++it)
                {
                    const auto other = it.value().toObject();
                    if (other["kind"] == kind)
                        clips.append({logic::Action, kind, other["clip"].toString()});
                }
                auto *tracks = combo();
                tracks->setObjectName("FlowClipChoices");
                tracks->setAccessibleName(kind == "music" ? "Music" : "Sound FX");
                studio_nodes::fillChoices(tracks, studio_nodes::valueChoices(clips, 0, manifest, nullptr, true), node["clip"].toString());
                connect(tracks, &QComboBox::activated, tracks, [this, tracks, target, kind]
                        {
                auto updated=canvas->graph.value(target).toObject();
                if(canvas->current!=target || updated["kind"]!=kind)return;
                updated["clip"]=tracks->currentData().toString();
                editDraft({{"operation","put"},{"node",updated}}); });
                tracks->setContextMenuPolicy(Qt::ActionsContextMenu);
                auto *open = tracks->addAction("Open Audio Studio");
                open->setShortcuts({QKeySequence(Qt::Key_Menu), QKeySequence(Qt::SHIFT | Qt::Key_F10)});
                open->setShortcutContext(Qt::WidgetShortcut);
                connect(open, &QAction::triggered, tracks, [this, target]
                        {if(canvas->current==target)canvas->open(); });
                label(studio_hints::flow(kind));
            }
            else if (kind == "stopMusic")
                label(studio_hints::flow(kind));
            if (kind == "branch")
            {
                label("Check the last level result. Before the first level, variables are zero and inventory is empty.");
                auto *test = combo();
                test->setObjectName("FlowBranchTest");
                test->setAccessibleName("Branch test");
                for (auto it = branchTests().begin(); it != branchTests().end(); ++it)
                    test->addItem(it.value(), it.key());
                test->setCurrentIndex(test->findData(node["test"].toString()));
                connect(test, &QComboBox::activated, test, [this, test]
                        { field("test", test->currentData().toString(), true); });
                const auto op = node["test"].toString();
                label(op == "has" || op == "lacks" ? "Item name" : op == "stage" ? "Quest and stage (courier=1)"
                                                               : op == "flag"    ? "Flag name"
                                                               : op == "count"   ? "Item and count (Key=2)"
                                                                                 : "Variable and number (score=3)");
                auto *value = new QLineEdit(node["value"].toString());
                value->setAccessibleName("Branch value");
                layout->addWidget(value);
                connect(value, &QLineEdit::textEdited, value, [this](QString s)
                        { field("value", s); });
            }
            if(storageNodes().contains(kind)) {
                label(studio_hints::flow(kind));
                const bool setting=kind=="setSetting" || kind=="settingIs" || kind=="deleteSetting";
                const auto current=node["value"].toString();
                if(setting) {
                    const bool reset=kind=="deleteSetting";
                    label("Game setting");
                    auto *key=combo();
                    key->setAccessibleName("Game setting");
                    key->addItem("Music","music");
                    key->addItem("Sound FX","sound");
                    key->addItem("Low power mode","lowPower");
                    key->addItem("Custom integer",QString(""));
                    const auto name=current.section('=',0,0);
                    const int index=key->findData(name);
                    key->setCurrentIndex(index<0?3:index);
                    connect(key,&QComboBox::activated,key,[=,this](int i){
                        const auto k=i==3?QString("difficulty"):key->itemData(i).toString();
                        field("value",k+(reset?"":"=1"),true);
                    });
                    if(index<0 || index==3) {
                        label(reset?"Setting name":"Name and number (difficulty=2)");
                        auto *value=new QLineEdit(current);
                        value->setAccessibleName("Custom setting");
                        layout->addWidget(value);
                        connect(value,&QLineEdit::textEdited,value,[this](QString s){field("value",s);});
                    } else if(!reset) {
                        auto *value=combo();
                        value->setAccessibleName("Setting value");
                        value->addItems({"Off","On"});
                        value->setCurrentIndex(current.section('=',1).toInt());
                        connect(value,&QComboBox::activated,value,[this,name](int i){field("value",name+"="+QString::number(i));});
                    }
                } else {
                    label("Save slot (flow for Continue)");
                    auto *slot=new QLineEdit(current);
                    slot->setAccessibleName("Save slot");
                    layout->addWidget(slot);
                    connect(slot,&QLineEdit::textEdited,slot,[this](QString s){field("value",s);});
                }
            }
            if (!storageNodes().contains(kind) && kind != "branch" && kind != "level" && kind != "start" && kind != "exit" && kind != "stopMusic")
                button(editLabel(kind) + "…", [this]
                       { canvas->open(); });
            if (kind == "credits")
            {
                label("Credits · one line per entry");
                auto *text = new QPlainTextEdit(node["title"].toString());
                text->setFixedHeight(92);
                layout->addWidget(text);
                connect(text, &QPlainTextEdit::textChanged, text, [this, text]
                        { field("title", text->toPlainText()); });
            }
            else if (node.contains("title"))
            {
                auto *title = new QLineEdit(node["title"].toString());
                title->setMaxLength(32);
                title->setPlaceholderText("Title");
                title->setAccessibleName("Title");
                layout->addWidget(title);
                connect(title, &QLineEdit::textEdited, title, [this](QString s)
                        { field("title", s); });
            }
            if (kind == "menu" || kind == "over" || kind == "splash")
            {
                if (node.contains("art"))
                {
                    auto *image = label({});
                    image->setPixmap(QPixmap::fromImage(picture(node)).scaledToWidth(92));
                    image->setAlignment(Qt::AlignCenter);
                    button("Remove Image", [this]
                           { field("art", QJsonValue::Undefined, true); });
                }
                button("Choose Image…", [this]
                       { loadImage(QFileDialog::getOpenFileName(this, "Choose Image", {}, "Images (*.png *.jpg *.jpeg *.bmp)")); });
            }
            if (kind=="splash") {
                label("Story pages");
                layout->addWidget(storyField(node,[this](QJsonValue pages){field("story",pages);}));
            }
            if (node.contains("ms"))
            {
                auto *time = new QSpinBox;
                time->setRange(100, 60000);
                time->setSingleStep(100);
                time->setSuffix(" ms");
                time->setAccessibleName("Duration");
                time->setValue(node["ms"].toInt());
                layout->addWidget(time);
                connect(time, &QSpinBox::valueChanged, time, [this](int value)
                        { field("ms", value); });
                auto *skip = new QCheckBox("Allow skip");
                skip->setChecked(node["skip"].toBool(true));
                layout->addWidget(skip);
                connect(skip, &QCheckBox::toggled, skip, [this](bool on)
                        { field("skip", on); });
            }
            auto labels = outputs(node);
            if (kind == "menu")
            {
                label("Continue from checkpoint");
                auto *resume = combo();
                resume->setObjectName("FlowResume");
                resume->setAccessibleName("Continue from checkpoint");
                resume->setToolTip("Restore a saved Level on this button. If there is no compatible checkpoint, follow its wire.");
                resume->addItem("No button");
                for (int i = 0; i < labels.size(); ++i)
                    resume->addItem(QString("%1 · %2").arg(i + 1).arg(labels[i]));
                resume->setCurrentIndex(node["resume"].toInt());
                connect(resume, &QComboBox::activated, resume, [this](int index)
                        { field("resume", index ? QJsonValue(index) : QJsonValue(QJsonValue::Undefined)); });
            }
            for (int i = 0; i < labels.size(); ++i)
            {
                if (node.contains("choices"))
                {
                    auto *line = new QLineEdit(labels[i]);
                    line->setMaxLength(26);
                    line->setAccessibleName("Button " + QString::number(i + 1));
                    auto *row = new QHBoxLayout;
                    layout->addLayout(row);
                    row->addWidget(line, 1);
                    auto *remove = new QToolButton;
                    remove->setText("−");
                    remove->setToolTip("Remove button " + QString::number(i + 1) + " and its link");
                    remove->setAccessibleName(remove->toolTip());
                    remove->setEnabled(labels.size() > 1);
                    row->addWidget(remove);
                    connect(remove, &QToolButton::clicked, remove, [this, i]
                            { editDraft({{"operation", "removeButton"}, {"port", i}}); });
                    connect(line, &QLineEdit::textEdited, line, [this, i](QString text)
                            {
                    auto a=canvas->graph[canvas->current].toObject()["choices"].toArray();
                    a[i]=text;field("choices",a);
                    if(auto resume=findChild<QComboBox*>("FlowResume"))
                        resume->setItemText(i+1,QString("%1 · %2").arg(i+1).arg(text)); });
                }
                else
                    label(labels[i]);
                auto *dest = combo();
                dest->setAccessibleName(labels[i] + " destination");
                dest->addItem(kind == "level" ? "Restart level" : "Connect…", "");
                const auto &graph = canvas->graph;
                for (auto it = graph.begin(); it != graph.end(); ++it)
                    if (it.key() != "start")
                        dest->addItem(caption(it.value().toObject()), it.key());
                dest->setCurrentIndex(dest->findData(destination(node, i)));
                connect(dest, &QComboBox::activated, dest, [this, dest, i]
                        { link(i, dest->currentData().toString()); });
            }
            if (node.contains("choices"))
            {
                if (labels.size() < 6)
                    button("Add Button", [this]
                           {
                auto n=canvas->graph[canvas->current].toObject();
                auto a=n["choices"].toArray(),links=n["to"].toArray();
                a.append("New button");links.append("");
                n["choices"]=a;n["to"]=links;
                editDraft({{"operation","put"},{"node",n}}); });
                if (labels.size() > 1)
                    button("Remove Last Button", [this, port = int(labels.size() - 1)]
                           { editDraft({{"operation", "removeButton"}, {"port", port}}); });
            }
            if (kind == "start")
                button("Title Menu Setup", [this]
                       { titleMenu(); });
            if (kind == "exit")
                label("Close Play Game or return to Picoware.");
            layout->addStretch();
            side->setWidget(panel);
        }

    public:
        FlowPanel()
        {
            setObjectName("GameFlow");
            setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Ignored);
            setFocusProxy(canvas);
            auto *outer = new QVBoxLayout(this);
            outer->setContentsMargins(5, 3, 5, 4);
            outer->setSpacing(4);
            auto row = [&]
            {auto *layout=new QHBoxLayout;layout->setSpacing(3);outer->addLayout(layout);return layout; };
            auto *bar = row();
            auto button = [this](QHBoxLayout *layout, QString text, auto fn)
            {
                auto *b = new QPushButton(text);
                b->setAutoDefault(false);
                layout->addWidget(b);
                connect(b, &QPushButton::clicked, this, fn);
                return b;
            };
            auto *popup = new QMenu(add);
            add->setMenu(popup);
            add->setText("Add Node");
            add->setPopupMode(QToolButton::InstantPopup);
            add->setToolTip("Add a screen, transition or level. Connect an output to enter it during play.");
            bar->addWidget(add);
            removeNode = button(bar, "Remove Node", [this]
                                { erase(); });
            removeNode->setObjectName("RemoveFlowNode");
            removeNode->setToolTip("Remove the selected node. Game Start is required.");
            connect(popup, &QMenu::aboutToShow, this, [this, popup]
                    {
            studio_nodes::clearNodeMenu(popup);
            populate(popup,position(canvas->graph[canvas->current].toObject())+QPointF(230,0)); });
            auto *tools = new QToolButton;
            auto *commands = new QMenu(tools);
            tools->setText("Edit");
            tools->setMenu(commands);
            tools->setPopupMode(QToolButton::InstantPopup);
            tools->setToolTip("Delete the selected node or restore the last saved Game Flow.");
            bar->addWidget(tools);
            commands->addAction("Save Screen Group…", this, [this]
                                {
            if(project_assets::projectId(manifest).isEmpty())message("Use a shared asset project to save screen groups.");
            else saveScreens(); });
            commands->addAction("Delete Node", this, [this]
                                { erase(); });
            commands->addAction("Revert Flow", this, [this]
                                {reset(manifest);refresh(); });
            undo = button(bar, "Undo", [this]
                          { history(past, future); });
            redo = button(bar, "Redo", [this]
                          { history(future, past); });
            installEventFilter(this);
            bar->addStretch();
            button(bar, "Frame All", [this]
                   { canvas->frame(); });
            auto *body = new QHBoxLayout;
            outer->addLayout(body, 1);
            body->addWidget(canvas, 1);
            side->setWidgetResizable(true);
            tabs->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Ignored);
            tabs->setMaximumWidth(234);
            tabs->setMinimumWidth(135);
            tabs->addTab(side, "Inspector");
            tabs->addTab(scenes, "Scenes");
            scenes->previewDrag = [this](bool on)
            {canvas->draggingScene=on;canvas->clearDrop(); };
            canvas->projectScene = [this](QString file)
            { return relativeProjectScene(manifest, file); };
            scenes->setDragDropMode(QAbstractItemView::DragOnly);
            scenes->setDefaultDropAction(Qt::CopyAction);
            scenes->setToolTip("Drag a project scene into the graph or double-click to add it.");
            connect(tabs, &QTabWidget::currentChanged, this, [this](int index)
                    {
            if (index!=1) return;
            scenes->clear();
            for (auto path:projectScenes(manifest)) {
                auto *item=new QListWidgetItem(path,scenes);
                item->setData(Qt::UserRole,QFileInfo(manifest).absoluteDir().filePath(path));
            } });
            itemShortcuts(scenes, [this](auto add, auto *item)
                          {
            if(openLevel) add("Open scene",[this,path=item->text()]{openLevel(path);});
            add("Add level",[this,item]{scenes->itemDoubleClicked(item);}); });
            connect(scenes, &QListWidget::itemDoubleClicked, this, [this](QListWidgetItem *item)
                    { addNode("level", position(canvas->graph[canvas->current].toObject()) + QPointF(230, 0), item->text()); });
            side->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
            body->addWidget(tabs);
            auto *bottom = row();
            status->setTextFormat(Qt::PlainText);
            status->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
            bottom->addWidget(status, 1);
            button(bottom, "Check", [this]
                   { checkFlow(); })
                ->setToolTip("Check Game Flow connections and player starts before saving.");
            save = button(bottom, "Save Flow", [this]
                          { apply(); });
            button(bottom, "Play Game", [this]
                   {if (playGame) playGame(); });
            canvas->inspect = [this]
            { inspect(); };
            canvas->erase = [this]
            { erase(); };
            canvas->dropClip = [this](audio_studio::Clip clip, QPointF pos)
            {
                addNode(clip.effect ? "sound" : "music", pos, {}, clip.value);
            };
            canvas->open = [this]
            {
                const auto id = canvas->current;
                auto n = canvas->graph.value(id).toObject();
                const auto kind = n["kind"].toString();
                if (kind == "level")
                {
                    if (openLevel)
                        openLevel(n["scene"].toString());
                }
                else if (kind == "music" || kind == "sound")
                {
                    if (editAudio)
                        editAudio({n["clip"].toString(), kind == "sound"}, [this, id, n, project = manifest](const QString &value) mutable
                                  {
                    if(project!=manifest || canvas->graph.value(id)!=n)return false;
                    auto g=canvas->graph;n["clip"]=value;g[id]=n;change(g);
                    return true; });
                }
                else if (kind == "branch" || storageNodes().contains(kind))
                {
                    tabs->setCurrentIndex(0);
                    inspect();
                }
                else if (kind == "start" || kind == "exit" || kind == "stopMusic")
                    inspect();
                else
                    editScreen(this, n, GameTarget::read(projectInfo(manifest)).display, [this, id, n](QJsonObject updated)
                               {
                if(canvas->graph.value(id)!=n) {message("Screen changed. Reopen its editor.");return;}
                auto g=canvas->graph;g[id]=updated;change(g); });
            };
            canvas->commit = [this](QJsonObject graph)
            { change(graph, false); };
            canvas->edit = [this](int port, QString target)
            { link(port, target); };
            canvas->menu = [this](QPoint at, QPointF pos, QString id)
            { pie(at, pos, id); };
            canvas->drop = [this](QString path, QPointF pos, bool asset)
            {
                if (!asset && path.endsWith(".picoscene", Qt::CaseInsensitive))
                {
                    auto relative = relativeProjectScene(manifest, path);
                    if (relative.isEmpty())
                    {
                        message("Drop a scene inside this project.");
                        return;
                    }
                    addNode("level", pos, relative);
                }
                else
                {
                    const auto id = canvas->hit(pos);
                    const auto kind = canvas->graph.value(id).toObject()["kind"].toString();
                    if (!FlowCanvas::acceptsArt(kind))
                    {
                        message("Drop an image onto a menu, splash or game over screen.");
                        return;
                    }
                    canvas->current = id;
                    inspect();
                    if (asset && assetImage)
                    {
                        const auto art = encodePicture(assetImage(path));
                        if (art.isEmpty())
                            message("Choose a billboard or a textured model.");
                        else
                            field("art", art, true);
                    }
                    else
                        loadImage(path);
                }
            };
        }
        void reset(const QString &path) override
        {
            manifest = path;
            loaded = false;
            past.clear();
            future.clear();
            initial = {};
            canvas->graph = {};
            canvas->doors.clear();
            canvas->current = "start";
            if (changed)
                changed();
            if (isVisible() && !path.isEmpty())
                refresh();
        }
        void refresh() override
        {
            if (manifest.isEmpty())
                return;
            if (loaded)
            {
                updateDoors();
                inspect();
                canvas->update();
                return;
            }
            loaded = true;
            QFile f(manifest);
            if (!f.open(QIODevice::ReadOnly) || f.size() > manifestLimit)
            {
                message("Cannot read project.");
                return;
            }
            const auto header = QJsonDocument::fromJson(f.readAll()).object();
            initial = flow::savedGraph(header);
            if (!initial.isEmpty() && header.contains("assetProject"))
            {
                const auto issue = project_assets::Store(QFileInfo(manifest).absoluteDir()).decodeFlow(initial);
                if (!issue.isEmpty())
                {
                    message(issue);
                    loaded = false;
                    return;
                }
            }
            if (initial.isEmpty())
            {
                PlayWorld world;
                world.entry = header["openingScene"].toString();
                QStringList queue{world.entry};
                while (!queue.isEmpty() && world.rooms.size() < 127)
                {
                    auto path = queue.takeFirst();
                    if (world.rooms.contains(path))
                        continue;
                    world.rooms.insert(path, Scene{});
                    if (describeLevels)
                        queue += describeLevels({path}).value(path).toObject()["doors"].toVariant().toStringList();
                }
                initial = defaults(world);
            }
            canvas->graph = initial;
            updateDoors();
            inspect();
            sync(false);
            canvas->frame();
        }
        void restoreDraft(const QJsonObject &graph) override
        {
            refresh();
            if (loaded && graph.contains("start"))
                change(graph);
        }
        void previewAsset(const QString &key) override
        {
            canvas->artwork.clear();
            canvas->clearDrop();
            if (!key.isEmpty() && canvas->isVisible() && assetImage && !assetImage(key).isNull())
                canvas->artwork = key;
            canvas->update();
        }
        void openItem(const QString &id) override
        {
            locate(id, -1, {});
            if (canvas->current == id && canvas->graph.contains(id))
                canvas->open();
        }
        void locate(const QString &id, int port, const QStringList &cycle) override
        {
            refresh();
            if (!canvas->graph.contains(id))
                return;
            canvas->current = id;
            canvas->markedPort = port;
            canvas->highlighted = cycle;
            inspect();
            if (cycle.isEmpty())
            {
                canvas->fitToDock = false;
                canvas->zoom = 1;
                canvas->offset = QPointF(canvas->rect().center()) - bounds(canvas->graph[id].toObject()).center();
            }
            else
                canvas->frame();
            canvas->update();
        }
        bool pending() const override { return loaded && canvas->graph != initial; }
        QJsonObject document() override
        {
            refresh();
            return canvas->graph;
        }
        const QJsonObject *draft() const override { return pending() ? &canvas->graph : nullptr; }
        bool apply() override
        {
            if (!pending())
                return true;
            const auto issue = check(canvas->graph, true);
            if (checked)
                checked(issue);
            if (!issue.isEmpty())
            {
                message(issue);
                return false;
            }
            initial = canvas->graph;
            sync();
            message("Saved to project");
            return true;
        }
    };
}
FlowEditor *FlowEditor::create() { return new FlowPanel; }
