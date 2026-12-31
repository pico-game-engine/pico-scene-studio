#pragma once
#include "uv_tools.hpp"
#include "asset_workspace.hpp"
#include <QPolygonF>
#include <QFutureWatcher>
#include <QTimer>

struct EditorCamera;
class QToolBar;
namespace author {
class UVEditor final : public QObject {
    friend class Canvas;
    QSet<int> selectedCorners, selectedEdges;
    QPointF mapPoint(UV p) const;
    bool stale = false;
    QString constraint;
    QCheckBox *cutBoundary, *automatic;
    QComboBox *view;
    QPointF dragCenter;
    Workspace &w;
    Canvas &canvas;
    struct Result {
        Document doc;
        QString error;
    };
    QFutureWatcher<Result> task;
    std::shared_ptr<std::atomic_bool> stop;
    int baseRevision = -1;
    std::optional<Document> draft;
    QVector<Document> undo, redo;
    int cachedRevision = -1;
    bool working = false;
    QString last, lastOperation, repairSummary;
    QLabel *repairNotice;
    QPushButton *repairButton;
    void clearComponents();
    QToolBar *bar;
    std::function<void()> search;
    std::optional<Pick> oldSelection;
    QComboBox *tool, *component, *target, *resolution, *pivot, *overlay, *axis, *issues, *method;
    QCheckBox *snap, *transfer;
    QDoubleSpinBox *gap, *turn, *sx, *sy, *dx, *dy;
    QPushButton *apply, *cancel;
    QLabel *summary, *notice;
    QWidget *footer;
    QMap<QString, QAction *> actions;
    uv::Report report;
    int hover = -1, anchor = -1;
    QSet<int> stroke, hovered;
    QPointF origin, mouse, cursor{.5, .5};
    QRectF image;
    QPolygonF polygon;
    QString drag;
    bool additive = false, erase = false, keyboard = false;
    std::optional<Document> live;
    QJsonObject transform(QPointF p) const;
    void finish(Result result);
    void pick(int key, bool toggle);
    void selectFaces(QSet<int> set);
    void begin(int key, QPointF pos, Qt::KeyboardModifiers mods, bool inMap);
    int hit(QPointF pos, QVector<int> *all = nullptr) const;
    void frame();
    void menu(QPoint at);
    void updateHover(int key);
    void refresh();
    QSize size() const;
    void trigger(QString op);
    void run(QJsonObject request);

  public:
    UVEditor(Workspace &workspace, QHBoxLayout *page, QVBoxLayout *left, QVBoxLayout *right);
    ~UVEditor() override;
    const Document &doc() const;
    std::optional<uv::Layout> layout;
    bool pending() const { return draft.has_value() || working || live.has_value(); }
    void reset();
    void invalidate();
    void sync();
    void commit();
    void discard();
    void history(bool forward);
    void draw(QPainter &p, QRect area);
    void drawModel(QPainter &p, const EditorCamera &cam, EditorView &r);
    void press(QPointF pos, Qt::KeyboardModifiers mods);
    void pressModel(QPointF pos, int face, const EditorCamera &cam, QPointF local, EditorView &r,
                    Qt::KeyboardModifiers mods);
    bool move(QPointF pos);
    void hoverModel(QPointF local, int face, const EditorCamera &cam, EditorView &r);
    void release(QPointF pos);
    bool key(QKeyEvent *event);
    bool gestures() const { return !drag.isEmpty(); }
    bool seams() const;
    int pane = 0;
    double split = .5;
    QRect divider;
    QPointF savedPan;
    double savedZoom = 1;
    bool visible = false;
    QImage checker;
};
} // namespace author
