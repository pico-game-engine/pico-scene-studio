#pragma once
#include "gizmo.hpp"
#include "cutscene_playback.hpp"
#include "gameplay.hpp"
#include "actors.hpp"
#include "play_media.hpp"
#include "arena.hpp"
#include "project.hpp"
#include "selection_view.hpp"
#include "view_navigation.hpp"
#include <QCache>
#include <QElapsedTimer>
#include <QPainterPath>
#include <QSet>
#include <QTimer>
#include <QWidget>
#include <functional>
#include <memory>
#include <optional>

class LayoutView : public SelectionView {
  public:
    LayoutView(const Scene &scene, const Library &library);
    struct Framing {QPointF center;double zoom;};
    Framing framing() const {return {center,zoom};}
    void restoreFraming(Framing state){center=state.center;zoom=state.zoom;invalidateSurface();}
    void fit();
    void cancelDrag();
    void frameContents();
    void frameSelection();
    void frameItems(const QSet<int> &items);
    void zoomBy(double factor);
    void setGridVisible(bool visible) { gridVisible = visible; update(); }
    void setShading(std::optional<ViewportShading> value) {
        shading = value;
        invalidateSurface();
    }
    void invalidateSurface() { surface.dirty = true; update(); }
    TransformGizmo gizmo;
    std::optional<HitBox> inspectorBox;
    int selected = -1; // -1 is the player start.
    QPointF eye;
    double heading = 0;
    std::function<void(int)> select;
    std::function<void(QPointF)> move;
    std::function<void(int, QPoint)> assetMenu;

  protected:
    void paintEvent(QPaintEvent *) override;
    void mousePressEvent(QMouseEvent *) override;
    void mouseMoveEvent(QMouseEvent *) override;
    void mouseReleaseEvent(QMouseEvent *) override;
    void wheelEvent(QWheelEvent *) override;
    void contextMenuEvent(QContextMenuEvent *) override;

  private:
    GizmoFrame gizmoFrame() const;
    QTransform grid() const;
    std::optional<ViewportShading> shading;
    struct MapSurface {
        EditorView renderer;
        QTransform transform;
        QColor ink;
        QSet<int> selection;
        bool dirty = true;
    };
    mutable MapSurface surface;
    const EditorView &renderSurface(const QTransform &transform) const;
    void frameBounds(const QRectF &bounds, double minimumSpan);
    void zoomAt(double factor, QPointF pixel);
    bool gridVisible = true;
    std::optional<QVector3D> placementAt(QPointF pixel) const override;
    int hitAt(QPointF pixel) const override;
    QSet<int> objectsInRegion(const QPainterPath &path) const override;
    struct OutlineKey {
        QString asset;
        double pitch, roll;
        std::array<double, 3> scale;
        bool operator==(const OutlineKey &other) const {
            return asset == other.asset && pitch == other.pitch && roll == other.roll && scale == other.scale;
        }
        friend size_t qHash(const OutlineKey &key, size_t seed = 0) noexcept {
            return qHashMulti(seed, key.asset, key.pitch, key.roll, key.scale[0], key.scale[1], key.scale[2]);
        }
    };
    mutable QCache<OutlineKey, QPainterPath> outlines{128};
    QPainterPath footprint(const Object &object) const;
    const Scene &scene;
    const Library &library;
    QPointF grabOffset;
    QPointF center;
    double zoom = 24;
    Qt::MouseButton panButton = Qt::NoButton;
    struct Drag {
        QPointF press, start;
        bool copy;
    };
    std::optional<Drag> drag;
    void dragTo(QPointF pixel);
};

class QSoundEffect;

class Preview : public SelectionView {
  public:
    enum class Pane { Free, Top, Left, Front };
    Preview(const Scene &scene, const Library &library, Pane pane = Pane::Free);
    void syncFixedPane();
    std::optional<QVector3D> groundAt(QPointF pixel) const override;
    TransformGizmo gizmo;
    void rebuild(const Scene &scene);
    void resetScene();
    void scrubCut(Scene &copy,const Scene &source,const cutscene::Playback &plan,int at);
    PlayWorld world;
    QString currentRoom;
    std::function<void(QString,bool)> levelEnded;
    bool failed = false;
    QString previewError;
    bool visiting() const { return isPlaying() && currentRoom != world.entry; }
    void endSession() { clock.stop(); changed = {}; }
    void frameScene();
    bool hasFrameSelection() const { return selected == -1 || !selectedObjects.isEmpty(); }
    void frameSelection();
    void frameItems(const QSet<int> &items);
    void frameWorld();
    void zoomBy(double factor);
    void setShading(ViewportShading value) {
        shading = value;
        if (game && !isPlaying()) render();
    }
    void setGridVisible(bool visible) { gridVisible = visible; if (game && !isPlaying()) render(); }
    void toggleProjection();
    bool isOrthographic() const { return orthographic; }
    void syncVisibility();
    double lastRenderMs = 0;
    void refreshFrame() { render(); }
    void updateRules();
    void updateObjects(const QSet<int> &indices);
    enum Mode { Editing, Playing, Paused };
    struct ViewPose {
        QPointF eye;
        double heading = 0, height = 1.4, pitch = 0;
    };
    // Returns the blocking scene object if Play cannot start or resume.
    std::optional<int> setMode(Mode next);
    PlayDebugger *debugger=nullptr;
    const ActorRoom *liveActors() const { return actors ? &*actors : nullptr; }
    QJsonObject carry;
    QJsonObject flowState() const;
    PlayState *liveState() {return isPlaying() || isPaused() ? &state : nullptr;}
    QString inspectPlay() const;
    int traceRow() const { return mode==Editing || currentRoom!=world.entry ? 0 : (state.traceElse?-1:1)*state.traceRow; }
    bool isPaused() const { return mode == Paused; }
    bool isPlaying() const { return mode == Playing; }
    struct Framing {ViewPose pose;double distance;bool parallel;};
    bool navigateView(view_nav::Motion motion, QPointF delta, bool dryRun);
    Framing framing() const {return {camera,orbitDistance,orthographic};}
    void restoreFraming(Framing state) {
        camera=state.pose;orbitDistance=state.distance;orthographic=state.parallel;
        needsFrame=false;cameraChanged();
    }
    const ViewPose &view() const { return camera; }
    void setSelected(int index, const QSet<int> &objects);
    std::function<void(int)> select;
    std::function<void(QPointF)> moveStart;
    std::function<void(int, QPointF, double)> moveObject;
    std::function<bool(int)> pickRuleTarget;
    std::function<void(int, QPoint)> assetMenu;
    std::function<void()> changed;

  protected:
    void resizeEvent(QResizeEvent *) override;
    void paintEvent(QPaintEvent *) override;
    void mousePressEvent(QMouseEvent *) override;
    void mouseMoveEvent(QMouseEvent *) override;
    void mouseReleaseEvent(QMouseEvent *) override;
    void contextMenuEvent(QContextMenuEvent *) override;
    void wheelEvent(QWheelEvent *) override;
    bool event(QEvent *) override;
    void keyPressEvent(QKeyEvent *) override;
    void keyReleaseEvent(QKeyEvent *) override;
    void focusOutEvent(QFocusEvent *) override;

  private:
    void releaseInputs();
    struct Drag {
        int index, previousSelection;
        QSet<int> previousObjects;
        QPointF press, position, forward;
        double height, depth, unitsPerPixel;
        bool alongGround;
        bool copy = false, moving = false;
    };
    std::optional<Drag> drag;
  protected:
    EditorCamera viewCamera() const;
    void fitCameraPath(QVector3D low,QVector3D high) { frameBounds(low,high,4.); }
    bool cleanPreview=false;
  private:
    QPoint framePixel(QPointF pixel) const;
    EditorView *editorLevel() const;
    QVector3D orbitPivot() const;
    void setEye(QVector3D eye);
    void snapView(int axis, int sign);
    void cameraChanged();
    void frameObjects(const QSet<int> *items);
    QRect navigationRect() const;
    void frameBounds(QVector3D low, QVector3D high, double minimumDistance, bool selection = false);
    void zoomAt(double factor, QPointF pixel, float depth);
    bool gridVisible = true;
    ViewportShading shading = ViewportShading::Textured;
    bool orthographic = true;
    double orbitDistance = 12;
    std::optional<QPointF> orbitMouse;
    using Navigation = view_nav::Motion;
    void moveCamera(Navigation motion, QPointF delta);
    Navigation navigation = Navigation::Pan;
    QPointF zoomAnchor;
    float zoomDepth = 0;
    struct StartDrag { QPointF press, origin; };
    std::optional<StartDrag> startDrag;
    std::optional<QPointF> startPixel() const;
    bool hitsStart(QPointF pixel) const;
    int objectAt(QPointF pixel) const;
    void paintStart(QPainter &p) const;
    void dragStart(QPointF pixel);
    void mouseDoubleClickEvent(QMouseEvent *) override;
    void dragTo(QPointF pixel);
    void endDrag();
    void liftCamera(double y);
    void orbitTo(QPointF pixel);
    void lookTo(QPointF pixel);
    std::optional<GizmoFrame> gizmoFrame() const;
    QRect imageRect() const;
    std::optional<QVector3D> projectPlacement(QPointF pixel, bool groundOnly) const;
    std::optional<QVector3D> placementAt(QPointF pixel) const override;
    int hitAt(QPointF pixel) const override;
    QSet<int> objectsInRegion(const QPainterPath &path) const override;
    std::optional<int> blockerAt(QPointF p, const Scene *candidate=nullptr) const;
    bool walkable(QPointF p) const;
    friend struct GameplayReplay;
    void step(qint64 frameMs = -1);
    void stepCut(int ms,bool skip);
    std::unique_ptr<Preview> setView;
    cutscene::Playback cutPlayback;
    QMap<QUuid,Object> cutOrigins;
    void render();
    const Scene &visibleScene() const;
    void buildLevel(const Scene &s);
    void updateFeedback(bool interact);
    void restoreHidden();
    void paintHud(QPainter &p, QRect target) const;
    QSet<QString> inventory;
    QMap<QUuid,int> openTargets; // Remaining play time in milliseconds, scoped to this room.
    PlayState state;
    TrackPlayer tracks;
    std::optional<ActorRoom> actors;
    void startActors();
    void stepActors(double dt);
    void collisions();
    int sensorDelta=0;
    QUuid instance;
    void advanceTargets(int ms);
    QMap<QString,QSet<QString>> completed;
    QSet<QString> inside;
    QString prompt, message, ending;
    QSoundEffect *chime = nullptr;
    std::optional<ArenaRound> arena;
    void tickArena(double dt, bool fire);
    bool runRules(const QString &trigger);
    void progress();
    bool restored=false;
    void restartGame();
    QElapsedTimer messageTime;
    QVector<int> eventObjects;
    void syncActors();
    void syncObject(int index, const Object &object);
    QQuaternion viewRotation() const;
    void resetNavigation();
    const Pane pane;
    bool needsFrame = true;
    Mode mode = Editing;
    ViewPose camera, inspectionCamera, pausedPlayer;
    struct {
        ViewPose pose;
        double orbitDistance;
        bool orthographic;
    } beforePlay{};
    QPointF lastLook;
    std::optional<QPointF> lookPress;
    std::optional<double> liftY;
    bool looking = false, rightOrbit = false;
    const Library &library;
    const Scene &scene;
    Draw draw;
    QMap<int, QByteArray> billboardData; // Own the frame buffers referenced by preview entities.
    int selected = -1;
    std::unique_ptr<Game> game;
    QTimer clock;
    QElapsedTimer elapsed;
    QSet<int> keys;
};
