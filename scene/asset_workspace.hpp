#pragma once
#include "asset_document.hpp"
#include "gizmo.hpp"
#include "viewport_shading.hpp"
#include "view_navigation.hpp"
#include <QMainWindow>
#include <QEventLoop>
#include <QTimer>
#include <QHash>
#include <QPointer>

class CanvasPanel;
class SceneRibbon;
class QButtonGroup;
class QActionGroup;
class QToolButton;
class QVBoxLayout;
class QHBoxLayout;
class QComboBox;
class QLabel;
class QLineEdit;
class QDoubleSpinBox;
class QStackedWidget;
class QCheckBox;
class QTabBar;
class QPushButton;
class EditorView;
struct StudioTest;
namespace author {
enum Mode { ModelMode, TextureMode, AnimationMode, BillboardMode, UVMode };
enum Apply { LibraryOnly, One, All };
struct State {
    bool blankGenerator = false;
    bool generating() const { return blankGenerator || !doc.generator.isEmpty(); }
    QString suggestedName = "New asset";
    Document doc;
    QMap<QString, QJsonObject> recipes;
    QMap<QString, QVector<QJsonObject>> batches;
    bool baked = false, modelEdited = false, staleBake = false;
    QSet<int> isolation;
    Pick pick;
    std::optional<Pick> uvPick;
    int part = 0, pose = 0, frame = 0, direction = 0;
};
class UVEditor;
class Canvas;
class Workspace : public QMainWindow {
  public:
    Workspace(QWidget *host, const Library &library, QString key, int instance);
    QString run(Library &target);
    void editInBlender();
    void openUV();
    QJsonObject dockCommand(const QJsonObject &args);
    void startGenerator();
    std::function<void(QJsonObject)> useRecipe;
    std::function<bool()> targetCurrent;
    QString companionKey;
    QString detailProfile="Standard";
    SceneRibbon *generatorRibbon = nullptr, *meshRibbon = nullptr;
    QToolBar *meshBar = nullptr;
    QMap<QString, QAction *> meshActions;
    struct GeneratorSession {
        State state;
        QString name;
    };
    GeneratorSession *session = nullptr;
    std::function<bool(const Asset &, bool)> placeGenerated;
    Apply scope = LibraryOnly;
    std::function<QString(bool,bool)> validateAssignment;

  private:
    friend class Canvas;
    UVEditor *uv = nullptr;
    friend struct ::StudioTest;
    friend class UVEditor;
    const Library &library;
    Library *destination = nullptr;
    QString initialKey, savedKey, currentKey;
    int instance;
    State state;
    QVector<State> past, future;
    struct ShapePreview {
        QString tool;
        int revision;
        Pick target;
        double originalAmount;
        Mesh mesh;
        Pick result;
        QString error;
        UVMarks marks;
        QString review;
    };
    std::optional<ShapePreview> shape;
    QWidget *shapeBar, *emptyBar;
    QLabel *shapeName;
    QPushButton *applyShape, *addPrimitive;
    QDoubleSpinBox *shapeAmount;
    bool shapeTargetValid() const;
    bool showingShape() const;
    void beginShape(const QString &tool);
    void previewShape();
    void finishShape(bool apply);
    void syncShape();
    void shapeControls(QAction *generate);
    void focusGenerators();
    int revision = 0, clean = -1;
    QString savedName;
    QEventLoop loop;
    QTimer playback;
    Canvas *canvas;
    QLineEdit *name;
    QTabBar *tabs;
    QStackedWidget *left, *right;
    QLabel *status, *timeline, *stats;
    QPushButton *isolate, *play, *swatch, *prev, *next, *saveTexture, *saveFrame;
    QVector<QPushButton *> directionSteps;
    QAction *duplicatePose, *deletePose, *copyFrame, *pasteFrame, *mirrorFrame, *projectAction, *exportAction,
        *showGuide, *blenderAction, *libraryAction;
    int displayedPart = -1, suspendedTool = -1;
    QAction *suspendedBrush = nullptr;
    QPushButton *cancelBlender = nullptr;
    std::optional<Asset> waitForBlender();
    QLabel *heading;
    QToolButton *back;
    QToolButton *save, *context, *panelButton;
    QButtonGroup *tools;
    QActionGroup *brush;
    QString paintTool() const;
    double snapStep = 0;
    CanvasPanel *toolsPanel, *inspector, *guide = nullptr;
    QPushButton *pickVertex;
    QAction *diagnostics;
    MeshReport report;
    QLabel *diagnosticText, *measurements;
    QComboBox *precision, *precisionAxis;
    QDoubleSpinBox *precisionValue;
    void syncMeshInfo();
    QAction *orbit, *panView, *orientation, *vertexInfo, *undo, *redo, *frameSelection, *grid, *normals, *lengths,
        *culling, *uvOverlay, *strip;
    QComboBox *selection, *camera, *direction, *primitiveType, *operation, *axis, *part, *parentPart, *motion,
        *motionAxis, *textureSize, *projection, *resolution, *views, *front, *sheetSize, *sheetViews, *apply;
    QCheckBox *linked, *xray, *outline, *limited, *animated, *clipLoop, *sheetLoop, *invert;
    QDoubleSpinBox *primitiveSize, *amount, *brushSize, *uvAngle, *uvScale, *elevation, *fps, *worldHeight, *facing,
        *sheetSpeed, *strength, *phase, *bendLength;
    std::array<QDoubleSpinBox *, 3> values, pivot;
    std::array<QDoubleSpinBox *, 2> uvMove;
    std::array<QDoubleSpinBox *, 12> transforms;
    QLineEdit *partName;
    QRgb ink = qRgb(255, 255, 255);
    QImage clipboard;
    QWidget *colors;
    bool syncing = false, hasTarget = false;
    bool continuingGeneratorDrag = false;
    int lastScope = 1, conversionScope = 0;
    Pick &currentPick();
    void limitSelection();
    Mode mode() const;
    void updateUi();
    void updateContext();
    void resetPanels();
    void loadPanels();
    bool savePanels();
    CanvasPanel *libraryPanel;
    void sizePanels();
    void resetNavigation();
    void message(const QString &s);
    void record(State before, bool generated = false);
    void generatorUi();
    void placeRecipe(const QJsonObject &, bool drag);
    void regenerate(QJsonObject recipe);
    std::function<void(bool)> syncGenerator;
    std::function<void()> searchGenerator, searchMesh;
    std::function<void()> commandSearch(SceneRibbon *, QVBoxLayout *, const QList<QPointer<QAction>> &, QString);
    void clearGenerated();
    void change(const std::function<void()> &fn);
    void history(bool forward);
    void chooseColor(QRgb color);
    void useTool(const QString &type);
    void load(const Asset *asset, QString key = {});
    void saveAsset();
    void exportFile(bool project);
    void imageFile(bool write);
    void step(int delta);
    void setFrame(int index);
    void setPart(int index);
    void newSheet();
    void syncSheetControls();
    void syncTextureSize();
    QSet<int> uvFaces();
    QCheckBox *wholeUV;
    void editUVs(QJsonObject request);
    void reportUVs();
    void bakeBillboard(bool blender);
    bool keepStaleBake();
    bool discard();
    void leave();
    void modelUi(QHBoxLayout *page, QVBoxLayout *l, QVBoxLayout *r);
    void pixelsUi(QHBoxLayout *page, QVBoxLayout *l, QVBoxLayout *r, bool billboard);
    void animationUi(QHBoxLayout *page, QVBoxLayout *l, QVBoxLayout *r);
    void resizeEvent(QResizeEvent *) override;
    bool eventFilter(QObject *, QEvent *) override;
};
class Canvas : public QWidget {
    friend class Workspace;
    friend struct ::StudioTest;
    friend class UVEditor;

  public:
    explicit Canvas(Workspace *workspace);
    void fit(bool selection = false);
    void zoomBy(double factor, bool image);
    TransformGizmo gizmo;
    enum View { Perspective, Orthographic, Top, Left, Front, Quad, Right, Back, Bottom, Isometric };
    int view = Perspective;
    ViewportShading shading = ViewportShading::TexturedEdges;
    bool imageActive = false;
    void fitActive();
    struct Framing { V center; double yaw, pitch, span; };
    Framing framing() const { return {center, yaw, pitch, span}; }
    bool navigateView(view_nav::Motion motion, QPointF delta, bool dryRun);
    double zoom = 1;
    QPointF pan;

  private:
    Workspace &w;
    V center;
    double yaw = 34, pitch = 24, span = 3;
    QPoint start, previous, firstPixel;
    std::optional<State> before;
    QRectF pixels;
    QRect imageArea;
    int activePane = 0;
    enum Gesture { Idle, PendingOrbit, Navigate, Paint, PanImage, Handle, Shape } gesture = Idle;
    using Navigation = view_nav::Motion;
    Navigation navigation = Navigation::Orbit;
    void moveCamera(Navigation motion, QPointF delta, int index, V anchor);
    Qt::MouseButton dragButton = Qt::NoButton;
    int snapAxis = 0;
    double initialAmount = 0, dragScale = 0;
    bool shapeMoved = false;
    void dragShape(QMouseEvent *event);
    QPointF lastPosition;
    V zoomAnchor;
    QPointF viewAngles(int kind) const;
    void navigate(QPointF position);
    V anchorAt(int pane, QPointF position) const;
    void zoomAt(double factor, V anchor);
    void stopGesture();
    struct Pane;
    std::array<std::shared_ptr<Pane>, 4> panes;
    QImage &image();
    QPoint pixel(QPointF p);
    void drawPixels(QPainter &p, QRect area);
    void drawModel(QPainter &p, QRect area, int index, int kind, const Mesh &m, const QImage &tex);
    void paintEvent(QPaintEvent *) override;
    void mousePressEvent(QMouseEvent *) override;
    void mouseDoubleClickEvent(QMouseEvent *) override;
    void mouseReleaseEvent(QMouseEvent *) override;
    void mouseMoveEvent(QMouseEvent *) override;
    void wheelEvent(QWheelEvent *) override;
    void keyPressEvent(QKeyEvent *) override;
    void stroke(QPoint point, bool erase);
    void contextMenuEvent(QContextMenuEvent *) override;
    void pie(QPoint point);
};
} // namespace author
