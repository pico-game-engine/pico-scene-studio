#include "king.hpp"
#include "tile_edit.hpp"
#include "adventure_debug.hpp"
#include "sprite_studio.hpp"
#include "king_workspace.hpp"
#include "adventure_motion.hpp"
#include "adventure_cinema.hpp"
#include "adventure_dialogue.hpp"
#include <QToolBar>
#include "editor_settings.hpp"
#include "play_collision.hpp"
#include "input_map.hpp"
#include "midi.hpp"
#include "tracker.hpp"
#include "item_shortcuts.hpp"
#include "project_assets.hpp"
#include "project_explorer.hpp"
#include "shared_audio.hpp"
#include "tile_project.hpp"
#include "project_dashboard.hpp"
#include <QRegularExpression>
#include "tool_form.hpp"
#include "studio_icons.hpp"
#include <QScopedValueRollback>
#include "game_flow.hpp"
#include "flow_progress.hpp"
#include "play_media.hpp"
#include "project_checks.hpp"
#include "node_presets.hpp"
#include "node_commands.hpp"
#include <QTreeWidget>
#include <QDateTime>
#include <QCheckBox>
#include <QKeySequenceEdit>
#include <QProgressBar>
#include <QFormLayout>
#include <QPointer>
#include <QGroupBox>
#include <QDesktopServices>
#include <QShortcut>
#include <QCryptographicHash>
#include <QInputDialog>
#include <QScrollArea>
#include <QTimer>
#include "studio_tools.hpp"
#include "world_editor.hpp"
#include "terrain_panel.hpp"
#include "terrain_edit.hpp"
#include <QRandomGenerator>
#include <QtMath>
#include "studio_log.hpp"
#include <QStandardPaths>
#include "save_path.hpp"
#include "gameplay.hpp"
#include "node_editor.hpp"
#include "cutscene_editor.hpp"
#include "prefabs.hpp"
#include "gpu_raster.hpp"
#include "viewport.hpp"
#include "arrange.hpp"
#include "canvas_panel.hpp"
#include "dock_extent.hpp"
#include "appearance.hpp"
#include "command_strip.hpp"
#include "ribbon.hpp"
#include "pie_menu.hpp"
#include <QWidgetAction>
#include <QWindow>
#include <utility>
#include "help_reader.hpp"
#include "first_game.hpp"
#include "project.hpp"
#include "new_game.hpp"
#include "game_package.hpp"
#include "checkpoint_review.hpp"
#include "mcp.hpp"
#include "device_install.hpp"
#include <QPlainTextEdit>
#include <QDesktopServices>
#include <QUrl>
#include "tile_workspace.hpp"
#include "rhythm.hpp"
#include "asset_workspace.hpp"
#include "blender.hpp"
#include "asset_catalog.hpp"
#include "asset_icons.hpp"
#include "event_dialog.hpp"
#include <QJsonDocument>
#include <QUuid>
#include <QApplication>
#include <QButtonGroup>
#include <QCloseEvent>
#include <QDockWidget>
#include <QLineEdit>
#include <QDoubleSpinBox>
#include <QDialog>
#include <QComboBox>
#include <QSpinBox>
#include <QDir>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFormLayout>
#include <QGridLayout>
#include <QLabel>
#include <QListWidget>
#include <QMainWindow>
#include <QMenuBar>
#include <QMenu>
#include <QMessageBox>
#include <QPainter>
#include <QPushButton>
#include <QSaveFile>
#include <QSignalBlocker>
#include <QShortcut>
#include <QKeyEvent>
#include <QSettings>
#include <QActionGroup>
#include <QStatusBar>
#include <QStyle>
#include <QStylePainter>
#include <QToolBar>
#include <QTabBar>
#include <QStackedWidget>
#include <QToolButton>
#include <QVBoxLayout>
#include <QUndoStack>
#include <QMimeData>
#include <QDrag>
#include <cmath>

// The caller applies the first edit. Undo and subsequent redo swap the saved state.
class SceneEdit : public QUndoCommand {
  public:
    SceneEdit(const QString &label, std::function<void()> swap)
        : QUndoCommand(label), swapState(std::move(swap)) {}
    void undo() override { swapState(); }
    void redo() override {
        if (!first) swapState();
        first = false;
    }
  private:
    std::function<void()> swapState;
    bool first = true;
};

// Honor the test profile's INI format and path. The two-name constructor
// always uses native storage, including the shared Windows registry.
static QSettings workspaceSettings() {
    return QSettings(QSettings::defaultFormat(), QSettings::UserScope, "PicoGameEngine", "SceneStudio");
}

class ObjectInspector;
class Editor : public QMainWindow {
    friend struct StudioTest;
    friend class ObjectInspector;
    ObjectInspector *propertiesPanel=nullptr;
  public:
    Editor();
#ifndef STUDIO_TESTS
    bool mcpLocal=false,mcpDevice=false,debugDispatch=false;
    std::unique_ptr<studio_midi::LiveSession> liveMidi;
    QString debugError;
    QJsonObject workspaceTool(const QString &name,const QJsonObject &args,const QString &root);
    QJsonObject tilesTool(const QString &name,const QJsonObject &args);
    QJsonObject cityMcp(const QString &name,const QJsonObject &args,const QString &root);
    QJsonObject designTool(const QString &name,const QJsonObject &args);
    QJsonObject terrainTool(const QString &name,const QJsonObject &args);
    QJsonObject assetTool(const QString &name,const QJsonObject &args);
    QJsonObject projectTool(const QString &name,const QJsonObject &args,const QString &root);
    QJsonObject tool(const QString &name,const QJsonObject &args,const QString &root);
#endif
    ~Editor() override {
        // QUndoStack clears itself after the editor's feedback callbacks die.
        disconnect(&history,nullptr,this,nullptr);
    }
    void openScene(const QString &path, const QString &manifest = {}, bool changeOpening = false);
    void openDocument(const QString &path);
    void importFiles(const QStringList &paths);
    void welcome(bool startup = false);
    QString reviewRecovery(const QString &target,const QString &root,const QJsonObject &ticket,QJsonObject &report);
    void recoverScene(SceneRecovery copy,Scene incoming,const QString &original,const QString &manifest,const QJsonObject &draft);

  protected:
    void closeEvent(QCloseEvent *event) override {
        if (canReplace()) {
            recovery.clear();
            releasePlayWindow();
            if (editLayout) changeMode(Preview::Editing);
            auto settings = workspaceSettings();
            for (auto *panel : panels)
                settings.setValue("panels/" + panel->objectName(), panel->state());
            settings.setValue("canvas/groups", dock_groups::save(this));
            settings.setValue("canvas/docks", (tileWorkspace || kingWorkspace) ? meshLayout : saveState(1));
            settings.setValue("canvas/size", (tileWorkspace || kingWorkspace) ? meshSize : size());
            settings.setValue("canvas/quad", quad->isChecked());
            settings.setValue("canvas/restoreMap", restoreMapAfterQuad);
            event->accept();
        } else
            event->ignore();
    }

  private:
    Library library = readLibrary();
    Scene scene;
    QString file, project;
    QByteArray savedSceneHash;
    bool sceneChangedOnDisk() const;
    void newProject(bool useCurrent, Starter starter = Starter::Room, QString folder = {},
                    const QJsonObject &metadata = {{"board","auto"}});
    PlayDebugger debugger;
    PlayState *breakState=nullptr;
    int breakRow=0;
    QString breakDescription;
    std::function<void(const QString &)> breakCommand;
    TileCommands tileCommands{this};
    TileWorkspace *tileWorkspace = nullptr;
    king::Workspace *kingWorkspace = nullptr;
    QList<QAction*> adventureCommands;
    QAction *newLevelAction=nullptr,*backgroundAction=nullptr,*playRoomAction=nullptr;
    QString editAdventure(const QJsonObject &draft,bool preview=false);
    QByteArray meshLayout;
    QSize meshSize;
    QByteArray startupLayout;
    QList<QAction *> meshCommands;
    QList<QAction *> hiddenCommands;
    void setUpWorkspace();
    void showTileLibrary() {if(tileWorkspace)tileWorkspace->openLibrary(project);}
    bool canAddRivals(int count);
    void openNodes();
    void playGame();
    enum class AssetTool { Edit, Blender, Generate, UV };
    QMap<QString,QAction*> preferenceFlags;
    QMap<QString,QMenu*> preferenceChoices;
    std::function<void(QWidget*)> editShortcuts;
    EditorSettings editorSettings() const {return {preferenceFlags,preferenceChoices,ribbon,audio,editShortcuts};}
    QString modelTargets(const QString &key, QUuid target, bool all, bool billboard, QList<int> &rows) const;
    void assignModel(const QString &saved,const QList<int> &rows);
    void addTerrain(Terrain next);
    void replaceTerrain(int index,Terrain next,bool stroke,bool frame,bool gesture);
    QString snapTerrain(const QSet<int> &props,bool align,bool preview,QJsonArray &result);
    QString bakeTerrain(int index,int col,int row,const QString &name,bool preview,QString &key);
    QHash<QUuid,std::shared_ptr<const Terrain>> dragSurfaces;
    QString saveTerrain(int index,const QString &name,QString &key);
    QString scatterTerrain(int index,const QString &key,bool category,int seed,int count,double low,double high,double slope,
                           bool preview,QJsonObject &report);
    QString copyBehavior(int source,bool preview,QJsonObject *plan=nullptr);
    QString pasteBehavior(const QSet<int> &targets,ObjectEvent event,QUuid source,const QJsonArray &rules,bool preview,const QJsonArray &layout={},QJsonObject *plan=nullptr);
    author::Workspace::GeneratorSession generatorSession;
    void openAsset(QString key = {}, int instance = -1, AssetTool tool = AssetTool::Edit);
    int objectTextEdit=-1;
    QVector<int> itemConsumers;
    QString originalItem;
    QString updateStart(const Scene &draft,bool previewOnly);
    QString assetIssue(const Object &o,const QString &asset) const;
    QString removeComponent(int index,const QString &key,bool previewOnly);
    void changeObjectEvent(int index,const ObjectEvent &next,bool continuing,bool rename);
    QString writeManifest(const QString &manifest,const QString &key,QJsonValue value);
    void editInputs(const QString &action);
    bool updateManifest(const QString &manifest, const QString &key, QJsonValue value);
    QPushButton *objectNodes;
    enum class BuildTarget { AppFile, Package, Device, Test, Check };
    QDockWidget *problems=nullptr,*roomsDock=nullptr;
    QTreeWidget *problemList=nullptr;
    QLabel *problemSummary=nullptr;
    QPushButton *health=nullptr,*retryButton=nullptr,*dismissButton=nullptr;
    QTimer reviewDelay;
    int revision=0;
    QString retryLabel;
    std::function<void()> retryCommand;
    QList<studio_checks::Issue> issues;
    QString lastFailure;
    void setupProblems(QMenu *viewMenu);
    void dismissFailure();
    void scanProblems();
    void locateIssue(studio_checks::Issue issue);
    void refreshHealth();
    void blocked(QString name,QString message,std::function<void()> retry={});
    void indexCommand(QAction *action,const QString &name);
    void setupCommands(QMenu *files,QMenu *projects,QMenu *editMenu,QMenu *viewMenu,QMenu *options,QMenu *buildMenu,QAction *playGameAction);
    void openRoom(const QString &path);
    void updateRooms();
    void batchProps();
    void updateFocus(bool on);
    void showBudget();
    void openProjectBrowser();
    void openWorldMap();
    void openDashboard();
    dashboard::Model dashboardModel(bool capture);
    QString preparePrefab(const QString &path,bool linked,Scene &next,Library &assets,QSet<int> &added);
    void applyPrefab(Scene next,Library assets,const QSet<int> &added);
    QUuid prefabKey(const QString &path,QUuid part) const;
    QString prepareLinked(Scene &draft,const QString &operation,int &count,const QString &property={},const QString &path={});
    void applyLinked(Scene draft);
    void createLevel(bool duplicate,QString source={},QString group={});
    QString removeLevel(const QString &relative,bool preview,QJsonObject &result);
    QString removeProps(bool preview);
    QString writeLevel(QString name,bool duplicate,QString &relative,bool preview,QString source={},QString group={},QString kind={});
    QString currentWorld(PlayWorld &source,Library &assets) const;
    QString applyHud(const ItemIndicator &hud);
    void applyWorldMap(Scene draft);
    QPointer<QDialog> projectPlayer;
    QPointer<dashboard::Workspace> dashboardView;
    QAction *projectSettings = nullptr, *dashboardAction = nullptr;
    QPushButton *budgetIndicator = nullptr;
    QTimer budgetDelay;
    int checkRevision = -1, packageRevision = -1;
    QString packagePath;
    void setupDebug(QWidget *inspector,QVBoxLayout *layout);
    QString playRoute(const QString &operation,const QString &name,bool preview,const QString &root={});
    ProjectExplorer *explorer=nullptr;
    struct LevelView {
        LayoutView::Framing map;
        QList<Preview::Framing> views;
        QList<QUuid> selected;
        QUuid active;
        bool player=false;
    };
    QMap<QString,LevelView> levelViews;
    void rememberView();
    void restoreView();
    void projectAction(QString action,QJsonObject item);
    QJsonObject explorerFlow() const;
    bool event(QEvent *event) override {
        if(event->type()==QEvent::ModifiedChange && explorer)explorer->setDirty(isWindowModified());
        return QMainWindow::event(event);
    }
    QSet<QDockWidget*> folded;
    QList<QAction*> foldedPanels;
    QAction *focusGame=nullptr;
    QPointer<QAction> repeatCommand;
    QList<QPointer<QAction>> commandsIndex;
    QComboBox *buildHistory=nullptr;
    QStringList buildReports;
    QString attempt;
    int recoveryRevision=-1;
    bool externalFailure=false;
    void recordBuild(const QString &target);
    bool quickPackage=false;
    SceneRecovery recovery;
    bool recovered = false;
    QAction *startGame, *exampleGames, *openFile, *firstSteps, *walkthroughAction;
    QVector<TourStep> walkthrough;
    QPointer<FirstGame> currentTour;
    QList<QAction *> projectActions;
    void archiveProject();
    QString writeProjectArchive(const QString &path,const QStringList &files,bool includeRecovery,bool preview=false);
    void showProjectAssets(const QString &source,QString preferred={});
    QString shareGraph(const QJsonObject &request,QJsonObject &result);
    void shareGraphDialog();
    QString stepHistory(bool back);
    QString tileProjectReady();
    QString refreshTileProject(const project_assets::ClipUndo &change);
    QString tileProjectCommand(const QJsonObject &request,QJsonObject &reply);
    void showTileProject(bool actors,QString preset={},int index=-1);
    QString manageAsset(const QString &source,const QJsonObject &request,QJsonObject &result);
    void upgradeProject();
    void storeModels(const QStringList &keys);
    QAction *projectAssetsAction,*upgradeAction;
    void buildApp(BuildTarget target = BuildTarget::AppFile);
    void showBuildOutput();
    QJsonObject reviewCheckpoint(const QJsonObject &args,const QString &root);
    void adventureBuildResult(const QJsonObject &result,bool check,const QString &path);
    QString buildLog, lastOutput;
    QDialog *buildWindow = nullptr;
    QPlainTextEdit *buildText = nullptr;
    QPushButton *outputFolder = nullptr;
    QAction *openingSceneAction;
    void chooseOpeningScene();
    void setDocument(Scene incoming, const QString &path, const QString &manifest);
    int selected = -1; // Active object, player start (-1), or empty selection (-2).
    QSet<int> selection;
    QUndoStack history;
    SelectionView *gestureView = nullptr;
    bool graphAfterGesture = false;
    std::unique_ptr<SceneEdit> gestureEdit;
    void beforeEdit(const QString &label, bool gesture = false, int singleObject = -1);
    bool placeAsset(const QString &key, QVector3D point);
    int duplicateSelection(bool dragging,QJsonObject *preview=nullptr);
    QAction *duplicateAction, *deleteAction, *undo, *redo, *toggleSelection;
    double snapStep = 0;
    double snapped(double value) const {
        return snapStep ? std::round(value / snapStep) * snapStep : value;
    }
    QPointF placementXZ(QPointF p) const {
        return {std::clamp(snapped(p.x()),-double(worldRadius),double(worldRadius)),
                std::clamp(snapped(p.y()),-double(worldRadius),double(worldRadius))};
    }
    QLabel *objectHeading, *positionScope, *activeTransform;
    QAction *quad;
    QDockWidget *previewDock, *mapDock;
    TerrainPanel *terrainPanel = nullptr;
    bool reopenTerrain = false;
    void setupTerrain();
    void resnap(const Scene &previous, const QSet<int> &skip={});
    void showTerrain();
    CanvasPanel *libraryPanel, *inspectorPanel, *nodePanel, *audioPanel, *cutscenePanel, *designerPanel, *helpPanel = nullptr;
    audio_studio::Workspace *audio;
    project_assets::ClipUndo clipUndo;
    QString currentClipId;
    QString clipCommand(const QJsonObject &request,QJsonObject &reply);
    void showSharedClips(audio_studio::Clip clip,QJsonObject source={});
    void bindAudio();
    ToolShelf *toolShelf,*spriteShelf;
    void newSprite();
    CanvasPanel *playInspector;
    QStackedWidget *inspectionPages=nullptr;
    QWidget *sceneInspectorPage=nullptr;
    QList<CanvasPanel*> sharedPanels;
    NodeEditor *nodeEditor = nullptr;
    bool openingFlowLevel=false;
    bool applyNodes(bool includeFlow=true,QString task={});
    QString graphDraftIssue() const;
    void setTileRules(const QJsonArray &rules);
    QString changeBeat(TileGame &draft,const QJsonObject &options,bool commit);
    QString openBeatAudio(QString event);
    void commitGameplay(const QJsonArray &rules, const QJsonArray &layout,
                        const std::optional<ArenaRules> &arena);
    QList<CanvasPanel *> panels;
    bool arrangePending = false;
    void arrangePanels();
    bool eventFilter(QObject *watched, QEvent *event) override;
    void showEvent(QShowEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    SceneRibbon *ribbon = nullptr;
    struct RibbonActions {
        QAction *save, *add, *editAsset, *generate, *live, *world, *browser, *inspector;
        QAction *nodes, *library, *flow, *gameSettings, *game, *debug, *favorites;
        QAction *check, *checkDevice, *budget, *profile, *package, *buildApp, *install, *output, *exportCpp;
        QAction *saveLayout, *restoreLayout;
        QList<QAction*> prefabs;
    } toolsForRibbon{};
    QMap<QString,QAction*> panelShortcuts;
    void setupRibbon(QMenu *city,QMenu *terrain,SceneRibbon::Group *workspace);
    std::function<void()> syncRibbon;
    std::function<void()> syncRibbonHealth;
    QComboBox *viewChoice;
    QToolButton *play, *context3D, *contextMap, *editBlender;
    QPushButton *stop;
    struct EditLayout {
        bool mapVisible, previewVisible, quadEnabled, restoreMap;
    };
    std::optional<EditLayout> editLayout;
    QPushButton *addToScene;
    std::optional<QVector3D> libraryTarget;
    void setLibraryTarget(std::optional<QVector3D> point = QVector3D()) {
        libraryTarget = point;
        addToScene->setEnabled(point.has_value() && assets->currentItem());
        addToScene->setText(!point ? "Drag into view" : point->isNull() ? "Add to scene" : "Add at cursor");
        const QString hint = !point ? "Choose a point on the ground or drag an asset into a view."
            : QString("Add at X %1, Y %2, Z %3").arg(snapped(point->x()), 0, 'f', 2)
                .arg(scene.ground({snapped(point->x()),snapped(point->z())}),0,'f',2).arg(snapped(point->z()), 0, 'f', 2);
        addToScene->setToolTip(hint);
        assets->setToolTip(hint + " Double-click to add or drag to choose another location.");
    }
    void openLibrary(std::optional<QVector3D> point = QVector3D()) {
        setLibraryTarget(point);
        libraryPanel->open();
        assetBrowser->focusSearch();
    }
    void syncViewChoice();
    void changeView(int index);
    QMenu *visibilityMenu;
    QList<QAction *> alignActions, distributeActions;
    QAction *groupTransform;
    void updateArrangeActions();
    void updateVisibilityActions();
    void updateContextTools();
    QToolButton *makeContextTool(QWidget *view);
    void showPie(int index, QPoint global, SelectionView *view);
    bool restoreMapAfterQuad = false, initializedSplit = false;
    LayoutView *layoutView;
    Preview *preview;
    QList<Preview *> sceneViews; // Editing panes, plus the game view during a separate playtest.
    QDialog *playWindow = nullptr;
    Preview *windowView = nullptr;
    bool pickedInPlayWindow = false;
    QAction *playRecovery = nullptr;
    QPushButton *windowPause = nullptr;
    QAction *windowPlayAction;
    QAction *togglePlayAction;
    Preview *playView() const { return windowView ? windowView : preview; }
    void setupSelection(SelectionView *view);
    enum class Visibility { Hide, Isolate, ShowAll, Lock, UnlockAll };
    void addSelectionMenus(QMenu *editMenu, QMenu *selectMenu);
    bool allFreeProps() const;
    void arrange(arrangement::Command command);
    QString applyArrangement(arrangement::Command command,QVector<Object> draft);
    QHash<Visibility,QAction *> visibilityActions;
    void setVisibility(Visibility command);
    void setupPreview(Preview *view);
    void openPlayWindow();
    void releasePlayWindow();
    QListWidget *list;
    AssetCatalog *assetBrowser;
    AssetList *assets;
    void refreshAssets(const QString &key = {}) { assetBrowser->refresh(library, key); }
    QDoubleSpinBox *x, *y, *z, *angle, *rotationX, *rotationZ;
    std::array<QDoubleSpinBox *, 3> scale;
    QPushButton *remove;
    QAction *groundShadows, *frameMapSelection, *frame3DSelection;
    QActionGroup *editorCameraActions;
    QList<QPushButton *> gizmoButtons;
    QPushButton *lastSelectionTool = nullptr, *lastTransformTool = nullptr;
    QAction *projection;
    QToolBar *viewNavigation;
    ViewportShading editShading = ViewportShading::Textured;
    enum class CityTool { Road, Lot, Block };
    QAction *editGrid;
    void cityDialog(CityTool tool, int index = -1);
    QStringList cityFiles(const QDir &dir) const;
    bool importCityModels();
    void applyCity(Scene updated,int last,bool block);
    void replaceCity(Scene world);
    QString useLayout(QString name,bool save);
    void setPackageProfile(QString name,QString path);
    QAction *defaultLayoutAction=nullptr;
    void openCityWorld();
    void refreshList(QSet<int> objects = {});
    void showAssetMenu(int index, QPoint global);
    void editTransform(int index);
    void applyTransform(int index, const Object &updated);
    void commitObject(int index,Object updated,bool gesture,bool follow);
    enum class ResetPart { Position, Rotation, Scale, All };
    static QIcon resetIcon(ResetPart part);
    void resetTransform(ResetPart part);
    QToolButton *resetButton;
    QMenu *resetMenu;
    void select(int index);
    void showSelection(int active, bool followGraph=false);
    void revealSelectionGraph();
    void changeSelection(const QSet<int> &hits, SelectOperation operation);
    void moveSelection(int active, QPointF position, double height, bool useGrid = true);
    void edit(bool objectsChanged = false);
    void resetScene();
    void changeMode(Preview::Mode next);
    QDialog *pendingRoomTool() const;
    bool canReplace();
    void finishSave(const QString &path);
    bool save(bool choose,QString *failure=nullptr);
    void exportHeader();
    void title();
};
#include "object_inspector.hpp"
#include "editor_diagnostics.hpp"
#include "editor_commands.hpp"
#include "editor_ribbon.hpp"
#include "editor_dashboard.hpp"
static QLabel *heading(const QString &s) {
    auto *label = new QLabel(s);
    label->setObjectName("PanelHeading");
    return label;
}
QIcon Editor::resetIcon(ResetPart part) {
    QPixmap icon(48, 48);
    icon.fill(Qt::transparent);
    QPainter p(&icon);
    p.scale(2, 2);
    p.setRenderHint(QPainter::Antialiasing);
    const QPen stroke(QColor("#edf3f1"), 1.7, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
    const QPen accent(QColor("#8ad6b8"), 1.9, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
    p.setPen(stroke);
    switch (part) {
    case ResetPart::Position:
        // An arrow returns to the origin of the axes.
        p.drawPolyline(QPolygonF{{4,4}, {4,20}, {20,20}});
        p.setPen(accent);
        p.drawLine(QPointF(19,5), QPointF(8,16));
        p.drawPolyline(QPolygonF{{8,10}, {8,16}, {14,16}});
        break;
    case ResetPart::Rotation:
        p.drawLine(QPointF(12,5), QPointF(12,12));
        p.drawLine(QPointF(12,12), QPointF(17,15));
        p.setPen(accent);
        p.drawArc(QRectF(3,3,18,18), 155*16, 300*16);
        p.drawPolyline(QPolygonF{{7,2}, {3,8}, {10,8}});
        break;
    case ResetPart::Scale:
        p.drawPolyline(QPolygonF{{4,9}, {4,3}, {21,3}, {21,20}, {15,20}});
        p.setPen(accent);
        p.drawRect(QRectF(3,13,8,8));
        p.drawLine(QPointF(17,7), QPointF(11,13));
        break;
    case ResetPart::All:
        p.drawPolygon(QPolygonF{{9,10}, {14,7}, {19,10}, {19,16}, {14,19}, {9,16}});
        p.drawPolyline(QPolygonF{{9,10}, {14,13}, {19,10}});
        p.drawLine(QPointF(14,13), QPointF(14,19));
        p.setPen(accent);
        p.drawArc(QRectF(2,2,20,20), 54*16, 208*16);
        p.drawPolyline(QPolygonF{{6,17}, {10,22}, {4,22}});
        break;
    }
    p.end();
    return editorToolIcon(icon);
}

// Keep the full label for accessibility and let Qt lay out the toolbar at
// icon width before it has to move an entire task page into overflow.
static QDoubleSpinBox *field(double min, double max, double step) {
    auto *box = new QDoubleSpinBox;
    box->setRange(min, max);
    box->setSingleStep(step);
    box->setDecimals(2);
    box->setKeyboardTracking(false);
    return box;
}
Editor::Editor() {
    loadEditorAppearance();
    auto *files = menuBar()->addMenu("&File");
    files->addAction("Welcome…",this,[this]{welcome();});
    files->addAction("&New", QKeySequence::New, this, [this] {
        if (!canReplace())
            return;
        setDocument(Scene{},{},{});
    });
    openFile = files->addAction("&Open…", QKeySequence::Open, this, [this] {
        const auto path =
            QFileDialog::getOpenFileName(this, "Open scene or project", {}, "Pico scenes and projects (*.picoscene *.picoproject)");
        if (!path.isEmpty())
            openDocument(path);
    });
    auto &actions=toolsForRibbon;
    actions.save=files->addAction("&Save", QKeySequence::Save, this, [this] { save(false); });
    files->addAction("Save &as…", QKeySequence::SaveAs, this, [this] { save(true); });
    auto *generateAsset = files->addAction(author::icon(author::Icon::Mesh), "Generate Asset…", this,
                                          [this] { openAsset({}, -1, AssetTool::Generate); });
    auto *spriteAction=files->addAction(author::icon(author::Icon::Pencil),"Sprite Animator…");
    spriteAction->setObjectName("SpriteAnimator");
    spriteAction->setShortcut(QKeySequence("Ctrl+Shift+A"));
    spriteAction->setToolTip("Draw an animation, import a PNG sheet or render a 3D model into editable frames");
    meshCommands << generateAsset;
    auto *exportAction = new QAction("Export C++ header…", this);
    connect(exportAction,&QAction::triggered,this,&Editor::exportHeader);
    meshCommands << exportAction;

    files->addSeparator();
    files->addAction("&Quit", QKeySequence(Qt::CTRL | Qt::Key_Q), this, &QWidget::close);

    auto *projects = menuBar()->addMenu("&Project");
    dashboardAction=projects->addAction("Project Dashboard",this,&Editor::openDashboard);
    dashboardAction->setObjectName("DashboardAction");
    dashboardAction->setShortcut(QKeySequence("Ctrl+Shift+Home"));
    auto chooseProject=[this](ProjectCatalog catalog,QString initial={}) {
        chooseNewGame(this,catalog,initial,[this](const NewGame &game)->QString {
            if(!canReplace())return "The current project is still open.";
            QString manifest;
            auto issue=createGame(game,library,manifest);
            if(!issue.isEmpty())return issue;
            openDocument(manifest);
            if(game.play && project==manifest) {
                if(game.packagedExample())
                    toolsForRibbon.game->trigger();
                else togglePlayAction->trigger();
            }
            return {};
        });
    };
    startGame=projects->addAction("New Game…",this,[chooseProject]{chooseProject(ProjectCatalog::Presets);});
    exampleGames=projects->addAction("Examples…",this,[chooseProject]{chooseProject(ProjectCatalog::Examples);});
    projects->addSeparator();
    projects->addAction("Share Scene Rules…",this,[this]{shareGraphDialog();});
    projects->addSection("Examples");
    projects->addAction("A Slightly Dead King…", this, [this] { king::open(this); });
    auto example=[this,projects,chooseProject](QString name,QString id) {
        projects->addAction(name,this,[chooseProject,id]{chooseProject(ProjectCatalog::Examples,id);});
    };
    example("A Slightly Dead King Project…","king");
    example("PicoTennis Example…","picoTennis");
    example("One Room Example…","room");
    example("Key and Door Example…","keydoor");
    example("Gem Trail Example…","tiles");
    example("Beacon Run Example…","exploration");
    projects->addSection("Project");
    projects->addAction("Create Project from Current Scene…", this, [this] { newProject(true); });
    actions.world=projects->addAction("World Map…");
    actions.browser=projects->addAction("Project Browser…");
    projectActions << actions.world;
    newLevelAction=projects->addAction("New level…",this,[this]{projectAction("new",{});});
    backgroundAction=projects->addAction("Background…",this,[this]{
        if(kingWorkspace) kingWorkspace->editBackground();
    });
    backgroundAction->setToolTip("Choose, import or detach this adventure room’s background");
    backgroundAction->setVisible(false);
    projectActions << projects->addAction("Duplicate level…",this,[this]{createLevel(true);});
    projectAssetsAction=projects->addAction("Project Assets…",this,[this]{showProjectAssets(project);});
    upgradeAction=projects->addAction("Upgrade Project…",this,&Editor::upgradeProject);
    projectActions << projectAssetsAction << upgradeAction;
    auto *inputs=projects->addAction("Input Manager…",this,[this]{editInputs({});});
    projectActions << inputs;
    projectSettings=projects->addAction("Project Settings…",this,[this,inputs] {
        auto original=projectInfo(project);
        original.remove("inputs");
        editProjectInfo(this,projectInfo(project),[this,path=project,original](QJsonObject info){
            auto live=projectInfo(project);
            live.remove("inputs");
            if(path!=project || original!=live) {
                statusBar()->showMessage("Project settings changed. Reopen Project Settings before saving.",6000);
                return;
            }
            // The Input Manager can save separately while this form is open.
            info["inputs"]=projectInfo(path).value("inputs");
            if(updateManifest(project,"game",info)) {
                const auto target=GameTarget::read(info);
                statusBar()->showMessage("Game screen · "+target.display.label()+" · Applies on next Play",5000);
            }
        },inputs);
    });
    projectActions << projectSettings;
    projectActions << projects->addAction("Archive Project…",this,&Editor::archiveProject);
    openingSceneAction = projects->addAction("Choose Opening Scene…", this, &Editor::chooseOpeningScene);
    projects->addSeparator();
    auto *nodes = projects->addAction("Node Editor");
    auto *gameFlow = projects->addAction("Game Flow");
    auto *playGameAction = projects->addAction("Play Game",this,&Editor::playGame);
    projectActions << gameFlow << playGameAction;
    auto *nodeLibrary = projects->addAction("Node Library");
    auto *settingsNodes = projects->addAction("Game Settings");
    meshCommands << settingsNodes;
    actions.prefabs << projects->addAction("Save Prop Prefab…",this,[this] {
        if (!applyNodes()) return;
        Scene part;
        const auto issue=makePrefab(scene,selection,part);
        if (!issue.isEmpty()) {QMessageBox::information(this,"Save Prop Prefab",issue);return;}
        auto path=QFileDialog::getSaveFileName(this,"Save Prop Prefab",project_assets::directory(project,"prefabs"),"Prop prefabs (*.picoprefab)");
        if (path.isEmpty()) return;
        if (!path.endsWith(".picoprefab",Qt::CaseInsensitive)) path+=".picoprefab";
        QSaveFile out(path);
        const auto bytes=serialize(part,library);
        if (bytes.isEmpty() || !out.open(QIODevice::WriteOnly) || out.write(bytes)!=bytes.size() || !out.commit())
            QMessageBox::warning(this,"Save Prop Prefab","Could not write the prefab. "+out.errorString());
        else statusBar()->showMessage("Prop prefab saved",3500);
    });
    auto insertPart=[this](bool linked) {
        if (!applyNodes()) return;
        const auto path=QFileDialog::getOpenFileName(this,"Insert Prop Prefab",project_assets::directory(project,"prefabs"),"Prop prefabs (*.picoprefab)");
        if (path.isEmpty()) return;
        Library assets=library;
        Scene next=scene;
        QSet<int> added;
        auto issue=preparePrefab(path,linked,next,assets,added);
        if (!issue.isEmpty()) {QMessageBox::warning(this,"Insert Prop Prefab",issue);return;}
        applyPrefab(std::move(next),std::move(assets),added);
        statusBar()->showMessage("Prefab inserted. Move the selected props together.",4000);
    };
    actions.prefabs << projects->addAction("Insert Prop Prefab…",this,[=]{insertPart(false);});
    actions.prefabs << projects->addAction("Insert Linked Prefab…",this,[=]{insertPart(true);});
    auto updatePart=[this](QString operation,QString property=QString(),QString path=QString(),QLabel *error=nullptr){
        const bool revert=operation=="revert" || operation=="unlink";
        if(!applyNodes())return false;
        Scene draft=scene;
        int count=0;
        const auto issue=prepareLinked(draft,operation,count,property,path);
        if(!issue.isEmpty() || !count) {
            if(error)error->setText(issue);
            else statusBar()->showMessage(issue,4500);
            return false;
        }
        if(stop->isEnabled()) stop->click();
        if(QSettings("PicoGameEngine","SceneStudio").value("checks/confirm",true).toBool()) {
            QStringList affected;
            for(int i=0;i<draft.objects.size();++i)
                if(!scene.objects[i].prefab.isEmpty() && (!revert || i==selected) && scene.objects[i].prefab.value("source")==scene.objects[selected].prefab.value("source"))
                    affected<<list->item(i+1)->text();
            QMessageBox ask(QMessageBox::Question,"Linked props",QString("Update %1 props in this room? Undo restores the previous values.").arg(count),QMessageBox::Ok|QMessageBox::Cancel,this);
            ask.setDetailedText(affected.join('\n'));ask.setDefaultButton(QMessageBox::Cancel);
            if(ask.exec()!=QMessageBox::Ok)return false;
        }
        applyLinked(std::move(draft));
        statusBar()->showMessage(QString("Updated %1 linked props in this room").arg(count),4000);
        return true;
    };
    actions.prefabs << projects->addAction("Apply to Linked Props",this,[=]{updatePart("apply");});
    actions.prefabs << projects->addAction("Revert Linked Prop",this,[=]{updatePart("revert");});
    actions.prefabs << projects->addAction("Linked Properties…",this,[this,updatePart]{
        if(selected<0 || selected>=scene.objects.size() || scene.objects[selected].prefab.isEmpty()) {
            statusBar()->showMessage("Select a linked prop.",3500);return;
        }
        const auto &o=scene.objects[selected];
        const auto id=o.id;
        for(int i=0;i<toolShelf->count();++i) {
            auto *tab=toolShelf->form(i);
            if(tab->property("linkedProp").toUuid()==id) {
                toolShelf->showForm(tab);
                tab->findChild<QComboBox*>("LinkedOperation")->setFocus();
                return;
            }
        }
        const auto overrides=prefabOverrides(o),original=o.prefab;
        const auto label=list->item(selected+1)->text();
        auto *tool=new ToolForm(this);
        tool->setProperty("linkedProp",id);
        tool->setWindowTitle("Linked Properties · "+label);
        auto *form=new QFormLayout(tool);
        form->setRowWrapPolicy(QFormLayout::WrapLongRows);
        auto *info=new QLabel(label+"\nOverrides · "+(overrides.isEmpty()?QString("None"):overrides.keys().join(", ")));
        info->setWordWrap(true);
        info->setTextFormat(Qt::PlainText);
        form->addRow(info);
        auto *choice=new QComboBox;
        choice->setObjectName("LinkedOperation");
        choice->setAccessibleName("Operation");
        choice->addItem("Apply to Linked Props","apply");
        choice->addItem("Revert Linked Prop","revert");
        choice->addItem("Refresh from Prefab","refresh");
        choice->addItem("Make unique","unlink");
        form->addRow("Operation",choice);
        auto *key=new QComboBox;
        key->setObjectName("LinkedProperty");
        key->setAccessibleName("Property");
        key->addItem("All properties",QString());
        for(const auto &name:inheritedProps(o,{}).keys())if(name!="source")key->addItem(name,name);
        form->addRow("Property",key);
        auto *file=new QLineEdit;
        file->setAccessibleName("Original prefab");
        file->setPlaceholderText("Original .picoprefab file");
        auto *browse=new QPushButton("Browse…");
        form->addRow(file,browse);
        auto *issue=new QLabel;
        issue->setTextFormat(Qt::PlainText);
        issue->setWordWrap(true);
        form->addRow(issue);
        auto *buttons=new QDialogButtonBox(QDialogButtonBox::Apply|QDialogButtonBox::Cancel);
        form->addRow(buttons);
        auto update=[=]{
            const auto op=choice->currentData().toString();
            form->setRowVisible(key,op!="unlink");
            form->setRowVisible(file,op=="refresh");
            issue->clear();
        };
        auto changed=[=]{
            tool->setProperty("roomDraft",choice->currentIndex()!=0 || key->currentIndex()!=0 || !file->text().isEmpty());
        };
        connect(choice,&QComboBox::currentIndexChanged,tool,changed);
        connect(key,&QComboBox::currentIndexChanged,tool,changed);
        connect(file,&QLineEdit::textChanged,tool,changed);
        connect(choice,&QComboBox::currentIndexChanged,tool,update);
        update();
        connect(browse,&QPushButton::clicked,tool,[this,file]{
            auto path=QFileDialog::getOpenFileName(this,"Refresh from Prefab",project_assets::directory(project,"prefabs"),"Prop prefabs (*.picoprefab)");
            if(!path.isEmpty())file->setText(path);
        });
        connect(buttons,&QDialogButtonBox::rejected,tool,&QDialog::reject);
        connect(buttons->button(QDialogButtonBox::Apply),&QPushButton::clicked,tool,[=]{
            if(selected<0 || selected>=scene.objects.size() || scene.objects[selected].id!=id) {
                issue->setText("Select "+label+" again before applying.");
                return;
            }
            if(scene.objects[selected].prefab!=original || prefabOverrides(scene.objects[selected])!=overrides) {
                issue->setText("This prop changed. Cancel and reopen Linked Properties.");
                return;
            }
            const auto op=choice->currentData().toString();
            if(updatePart(op,op=="unlink"?QString():key->currentData().toString(),
                          op=="refresh"?file->text():QString(),issue))tool->accept();
        });
        tool->present();
        choice->setFocus();
    });
    meshCommands.append(actions.prefabs);
    auto *buildMenu = new QMenu("Build",this);
    actions.checkDevice=buildMenu->addAction("Check Game Compatibility",this,[this]{buildApp(BuildTarget::Check);});
    actions.install=buildMenu->addAction("Install on PicoCalc…", this, [this] { buildApp(BuildTarget::Device); });
    buildMenu->addAction("Test Installed Game…",this,[this]{buildApp(BuildTarget::Test);});
    actions.package=buildMenu->addAction("Package Game…", this, [this] { buildApp(BuildTarget::Package); });
    buildMenu->addSeparator();
    actions.buildApp=buildMenu->addAction("Build Picoware App…", this, [this] { buildApp(); });
    buildMenu->addAction(exportAction);
    buildMenu->addSeparator();
    actions.output=buildMenu->addAction("Build Output");

    auto *editMenu = menuBar()->addMenu("&Edit");
    history.setUndoLimit(100);
    undo = history.createUndoAction(this);
    redo = history.createRedoAction(this);
    for(auto *action:{undo,redo}) {
        disconnect(action,&QAction::triggered,&history,nullptr);
        connect(action,&QAction::triggered,this,[this,action]{
            const auto issue=stepHistory(action==undo);
            if(!issue.isEmpty())statusBar()->showMessage(issue,8000);
        });
    }
    undo->setShortcuts(QKeySequence::Undo);
    redo->setShortcuts(QKeySequence::Redo);
    editMenu->addActions({undo, redo});
    editMenu->addSeparator();
    duplicateAction = editMenu->addAction("Duplicate", QKeySequence("Ctrl+D"), this,
                                          [this] { duplicateSelection(false); });
    auto *previewCopy=editMenu->addAction("Preview Duplicate…",this,[this] {
        QJsonObject plan;
        if(duplicateSelection(false,&plan)<0)return;
        QMessageBox review(QMessageBox::Information,"Preview Duplicate",
            QString("Duplicate %1 props and add %2 rules? Existing props and rules stay in place.")
                .arg(selection.size()).arg(plan["added"].toArray().size()),
            QMessageBox::Ok|QMessageBox::Cancel,this);
        review.setDefaultButton(QMessageBox::Cancel);
        const auto ids=plan["ids"].toObject();
        QStringList props;
        for(int i=0;i<scene.objects.size();++i) {
            const auto &obj=scene.objects[i];
            if(!ids.contains(obj.id.toString(QUuid::WithoutBraces)))continue;
            auto text=QString("%1 #%2").arg(obj.instanceName.isEmpty()?obj.asset:obj.instanceName).arg(i+1);
            if(!obj.event.trigger.isEmpty())text+=" · "+obj.event.trigger+" "+obj.event.prompt;
            if(!obj.event.openTarget.isNull())text+=QString(" → open #%1%2").arg(scene.objectIndex(obj.event.openTarget)+1)
                .arg(ids.contains(obj.event.openTarget.toString(QUuid::WithoutBraces))?" (copy)":" (original)");
            props<<text;
        }
        review.setDetailedText(props.join('\n')+"\n"+behaviorDetails(scene,plan));
        auto chosen=selection;
        if(review.exec()==QMessageBox::Ok && revision==plan["revision"].toInt() && selection==chosen)
            duplicateAction->trigger();
    });
    connect(duplicateAction,&QAction::enabledChanged,previewCopy,&QAction::setEnabled);
    meshCommands<<previewCopy;
    deleteAction = editMenu->addAction("Delete", QKeySequence::Delete, this, [this] { remove->click(); });
    deleteAction->setShortcutContext(Qt::WidgetShortcut);
    connect(&history, &QUndoStack::cleanChanged, this, [this](bool clean) { setWindowModified(!clean || (nodeEditor && (nodeEditor->pending() || nodeEditor->designerPending() || nodeEditor->cuts->pending()))); });

    auto *terrainMenu = menuBar()->addMenu("&Terrain");
    meshCommands << terrainMenu->menuAction();
    terrainMenu->addAction("Terrain Editor…");
    auto *city = menuBar()->addMenu("&City");
    meshCommands << city->menuAction();
    city->addAction("Open full PicoGTA map…", this, &Editor::openCityWorld);
    city->addAction("Generate PicoGTA block…", this, [this] { cityDialog(CityTool::Block); });
    city->addAction("Add road segment…", this, [this] { cityDialog(CityTool::Road); });
    city->addAction("Add building lot…", this, [this] { cityDialog(CityTool::Lot); });
    editGrid = city->addAction("Edit grid placement…", this, [this] {
        const auto &p = scene.objects[selected].placement;
        cityDialog(p->kind == pico_studio::GridKind::Road ? CityTool::Road : CityTool::Lot, selected);
    });
    city->addSeparator();
    city->addAction("Import PicoGTA models…", this, [this] { importCityModels(); });

    using R=SceneRibbon;
    ribbon=new R(this);
    viewChoice=ribbon->view;
    auto *bar=ribbon->quick;
    auto *createGroup=ribbon->group(R::Design,"Create");
    auto *modifyGroup=ribbon->group(R::Design,"Modify");
    auto *selectGroup=ribbon->group(R::Design,"Select");
    auto *addAsset=new QAction(viewportIcon(ViewportIcon::AddAsset),"Add Asset",this);
    addAsset->setToolTip("Open the Asset Library to place a model in the scene.");
    auto *assetEditor=new QAction(author::icon(author::Icon::Pencil),"Asset Editor",this);
    assetEditor->setToolTip("Edit the selected prop or create an asset.");
    connect(assetEditor,&QAction::triggered,this,[this] {
        if(selection.size()==1 && selected>=0 && !scene.objects[selected].placement)
            openAsset(scene.objects[selected].asset,selected);
        else openAsset();
    });
    meshCommands<<addAsset<<assetEditor;
    createGroup->action(addAsset,{}, {},true);
    createGroup->action(assetEditor);
    editBlender=new QToolButton;
    editBlender->setIcon(author::blenderIcon());
    editBlender->setText("Blender…");
    editBlender->setAccessibleName("Edit in Blender…");
    editBlender->setEnabled(false);
    createGroup->add(editBlender);
    connect(editBlender,&QToolButton::clicked,this,[this]{
        openAsset(scene.objects.at(selected).asset,selected,AssetTool::Blender);
    });
    auto *transformTools = new QButtonGroup(this);
    auto areaButton = [&](const QString &label, SelectTool tool, const QString &hint) {
        auto *button = new QPushButton(label);
        button->setCheckable(true);
        button->setFocusPolicy(Qt::NoFocus);
        button->setToolTip(hint);
        transformTools->addButton(button);
        button->setParent(ribbon); button->hide();
        connect(button, &QPushButton::clicked, this, [this, tool, button] {
            lastSelectionTool = button;
            layoutView->setSelectTool(tool);
            for (auto *view : sceneViews) view->setSelectTool(tool);
            updateContextTools();
        });
        return button;
    };
    auto *boxSelect = areaButton("Box Select", SelectTool::Box, "Drag a box. Shift adds, Ctrl subtracts. B toggles selection mode.");
    lastSelectionTool = boxSelect;
    auto *lassoSelect = areaButton("Lasso Select", SelectTool::Lasso, "Draw a loop. Shift adds, Ctrl subtracts. Ctrl + right-drag adds from any tool.");
    auto *selectTools = new QToolButton;
    auto *selectMenu = new QMenu(selectTools);
    selectTools->setCheckable(true);
    selectTools->setText("Select"); selectTools->setMenu(selectMenu);
    selectTools->setPopupMode(QToolButton::InstantPopup);
    for (auto *b : {boxSelect,lassoSelect}) {
        auto *choice=selectMenu->addAction(b->text(),b,&QPushButton::click);
        choice->setCheckable(true);
        connect(b,&QPushButton::toggled,choice,&QAction::setChecked);
        connect(b,&QPushButton::toggled,selectTools,[this,selectTools,b](bool checked) {
            selectTools->setChecked(checked);
            ribbon->updateLayout();
            selectTools->setText(checked ? b->text() : "Select");
            selectTools->setIcon(viewportIcon(checked && b->text() == "Lasso Select" ? ViewportIcon::Lasso : ViewportIcon::Box));
        });
    }
    selectTools->setIcon(viewportIcon(ViewportIcon::Box));
    selectTools->setToolTip("Choose Box Select or Lasso Select. B toggles the last tool.");
    selectTools->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    selectGroup->add(selectTools);
    addSelectionMenus(editMenu, selectMenu);
    auto toolButton = [&](const QString &name, TransformTool tool, const QString &hint) {
        auto *button = new CompactCommand(viewportIcon(tool == TransformTool::Move ? ViewportIcon::Move :
                                     tool == TransformTool::Rotate ? ViewportIcon::Rotate : ViewportIcon::Scale), name);
        button->setCheckable(true);
        button->setChecked(tool == TransformTool::Move);
        gizmoButtons.append(button);
        if (tool == TransformTool::Move) lastTransformTool = button;
        button->setToolTip(name + " · " + hint);
        button->setAccessibleDescription(hint);
        transformTools->addButton(button);
        modifyGroup->add(button);
        connect(button, &QPushButton::clicked, this, [this, tool, button] {
            lastTransformTool = button;
            layoutView->setSelectTool(SelectTool::Pointer);
            layoutView->gizmo.setTool(tool);
            layoutView->update();
            for (auto *view : sceneViews) {
                view->setSelectTool(SelectTool::Pointer);
                view->gizmo.setTool(tool);
                view->update();
            }
            updateContextTools();
        });
    };
    toolButton("Move", TransformTool::Move, "Drag an axis to move. Ctrl-drag an object to move a copy of the selection.");
    toolButton("Rotate", TransformTool::Rotate, "Drag an axis ring to rotate. For Player start, drag the gold arrow to aim.");
    toolButton("Scale", TransformTool::Scale, "Drag a colored square to scale one local axis, or drag the center to scale uniformly");
    toggleSelection = new QAction(this);
    toggleSelection->setShortcut(Qt::Key_B);
    addAction(toggleSelection);
    toggleSelection->setAutoRepeat(false);
    connect(toggleSelection, &QAction::triggered, this, [this] {
        auto *next = lastSelectionTool->isChecked() ? lastTransformTool : lastSelectionTool;
        next->click();
    });

    play = new QToolButton;
    play->setText("Play Scene");
    play->setToolTip("Play Scene · F5 starts or pauses this room. Use the arrow for other playback options.");
    play->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    play->setIcon(author::icon(author::Icon::Play, true));
    play->setObjectName("play");
    stop = new QPushButton("Stop");
    bar->addWidget(play);
    windowPlayAction = new QAction(style()->standardIcon(QStyle::SP_TitleBarNormalButton),
                                   "Play in Separate Window", this);
    windowPlayAction->setShortcut(QKeySequence(Qt::Key_F6));
    windowPlayAction->setToolTip("Play in Separate Window (F6)");
    connect(windowPlayAction, &QAction::triggered, this, &Editor::openPlayWindow);
    auto *playMenu = new QMenu(play);
    playMenu->addAction(playGameAction);
    playRoomAction=playMenu->addAction("Play Scene",this,[this]{if (!stop->isEnabled()) play->click();});
    playMenu->addAction(windowPlayAction);
    play->setMenu(playMenu); play->setPopupMode(QToolButton::MenuButtonPopup);
    bar->addWidget(stop);
    auto *build = new QToolButton;
    build->setIcon(studio_icons::glyph(studio_icons::Mark::Build));
    build->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    build->setText("Build ▾"); build->setMenu(buildMenu); build->setPopupMode(QToolButton::InstantPopup);
    bar->addWidget(build);
    auto *commands = addToolBar("Scene tools");
    commands->setObjectName("SceneTools");
    commands->setMovable(false);
    auto *workspaceBar=new QWidget;
    auto *bands=new QVBoxLayout(workspaceBar);
    bands->setContentsMargins(0,0,0,0);bands->setSpacing(0);
    bands->addWidget(ribbon);
    explorer=new ProjectExplorer(this);
    bands->addWidget(explorer->strip);
    workspaceBar->setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Preferred);
    commands->addWidget(workspaceBar);
    setDockNestingEnabled(true);
    auto makeDock = [this](const QString &title, const QString &id, QWidget *content, Qt::DockWidgetArea area) {
        auto *panel = new QDockWidget(title, this);
        panel->setObjectName(id);
        panel->setWidget(content);
        addDockWidget(area, panel);
        return panel;
    };
    auto *objectsPanel = new QWidget;
    auto *objectsLayout = new QVBoxLayout(objectsPanel);
    objectsLayout->setSpacing(3);
    auto *side = new QWidget;
    auto *tools = new QVBoxLayout(side);
    tools->setContentsMargins(5, 3, 5, 3);
    tools->setSpacing(3);
    objectHeading = heading("Scene objects");
    objectsLayout->addWidget(objectHeading);
    list = new QListWidget;
    list->setObjectName("sceneObjects");
    list->setSelectionMode(QAbstractItemView::ExtendedSelection);
    objectsLayout->addWidget(list, 1);
    list->addAction(deleteAction);
    list->setMinimumHeight(36);
    auto *panel = new QWidget;
    auto *catalog = new QVBoxLayout(panel);
    catalog->setContentsMargins(6, 8, 6, 8);
    assetBrowser = new AssetCatalog;
    assets = assetBrowser->assets;
    catalog->addWidget(assetBrowser, 1);
    catalog->setSpacing(4);
    auto *importButton = new CompactCommand(author::icon(author::Icon::Import), "Import assets…");
    addToScene = new QPushButton;
    auto *newAsset = new CompactCommand(author::icon(author::Icon::New), "New Asset…");
    auto *editAsset = new CompactCommand(author::icon(author::Icon::Pencil), "Edit Asset…");
    auto *blender = new CompactCommand(author::blenderIcon(), "Edit in Blender…");
    blender->setObjectName("LibraryBlender");
    addToScene->setIcon(viewportIcon(ViewportIcon::AddAsset));
    for (auto *button : {newAsset, editAsset, blender, importButton})
        button->setStyleSheet("padding: 4px 3px;");
    catalog->addWidget(new LibraryCommands(newAsset, editAsset, blender, importButton));
    connect(newAsset, &QPushButton::clicked, this, [this] { openAsset(); });
    connect(editAsset, &QPushButton::clicked, this, [this] {
        if (assets->currentItem()) openAsset(assets->currentKey());
    });
    connect(assets, &QListWidget::currentItemChanged, editAsset,
            [this,editAsset](QListWidgetItem *item){
                editAsset->setEnabled(item != nullptr);
                editAsset->setText(item && library.value(assets->currentKey()).terrain ? "Place and Edit…" : "Edit Asset…");
                editAsset->setToolTip(editAsset->text());
            });
    connect(blender, &QPushButton::clicked, this, [this] {
        if (assets->currentItem()) openAsset(assets->currentKey(), -1, AssetTool::Blender);
    });
    connect(assets, &QListWidget::currentItemChanged, blender, [this, blender](QListWidgetItem *item) {
        const auto asset = library.constFind(assets->currentKey());
        const bool mesh = item && asset != library.cend() && !asset->terrain && asset->billboard.isEmpty();
        blender->setEnabled(mesh && !asset->animatedMesh);
        blender->setToolTip(!mesh ? "Edit in Blender… · Select a model."
                            : asset->animatedMesh ? Blender::staticMeshHint
                            : "Edit in Blender… · Review the returned model in the Asset Editor.");
    });
    libraryPanel = new CanvasPanel(this, "Asset Library", "AssetLibrary", panel, CanvasPanel::Position::Library,
                                   addToScene);
    auto menuButtonAction = [](QMenu &menu, QPushButton *button) {
        auto *action = menu.addAction(button->icon(), button->text(), button, &QPushButton::click);
        action->setEnabled(button->isEnabled());
        action->setToolTip(button->toolTip());
        return action;
    };
    assetBrowser->enableMenu(library, [this, editAsset, blender, generateAsset, menuButtonAction](QMenu &menu, const QString &key) {
        menu.setDefaultAction(menuButtonAction(menu, addToScene));
        menuButtonAction(menu, editAsset);
        if(library.contains(key) && !library.value(key).terrain && library.value(key).billboard.isEmpty())
            menu.addAction("Edit UVs…",this,[this,key]{openAsset(key,-1,AssetTool::UV);});
        menuButtonAction(menu, blender);
        if(!library.value(key).terrain && library.value(key).billboard.isEmpty())
            menu.addAction("Create 2D animation…",this,[this,key]{sprites::start(this,library,{},key);});
        QSet<int> matches;
        for (int i = 0; i < scene.objects.size(); ++i)
            if (scene.objects[i].asset == key && scene.objects[i].selectable()) matches.insert(i);
        auto *select = menu.addAction(QString("Select in Scene (%1)").arg(matches.size()), this, [this, matches] {
            changeSelection(matches, SelectOperation::Replace);
            if (layoutView->isVisible()) layoutView->frameSelection();
            for (auto *view : sceneViews) if (view->isVisible()) view->frameSelection();
        });
        select->setEnabled(!matches.isEmpty());
        menu.addAction(generateAsset);
    }, [newAsset, importButton, generateAsset, menuButtonAction](QMenu &menu, const QString &) {
        menuButtonAction(menu, newAsset);
        menu.addAction(generateAsset);
        menuButtonAction(menu, importButton);
    });
    auto *viewMenu = menuBar()->addMenu("&View");
    viewMenu->addAction(windowPlayAction);
    toolShelf=new ToolShelf(this);
    spriteShelf=new ToolShelf(this,"Sprite Animator","SpritePanel");
    auto *newSpriteTab=new QToolButton(spriteShelf);
    newSpriteTab->setText("+ New");
    newSpriteTab->setAccessibleName("New sprite");
    newSpriteTab->setToolTip("Create a sprite in a new tab");
    spriteShelf->setCornerWidget(newSpriteTab);
    connect(newSpriteTab,&QToolButton::clicked,this,&Editor::newSprite);
    auto *inspector=sceneInspectorPage=new QWidget;
    auto *inspection=inspectionPages=new QStackedWidget;
    inspection->addWidget(inspector);
    playInspector=new CanvasPanel(this,"Play Inspector","PlayInspector",inspection,CanvasPanel::Position::Help);
    inspector->setWindowTitle("Play Inspector");
    inspector->resize(340,390);
    auto *inspectLayout=new QVBoxLayout(inspector);
    auto *report=new QPlainTextEdit;
    report->setReadOnly(true);
    auto *filter=new QLineEdit;
    filter->setPlaceholderText("Watch a variable, item or event");
    filter->setClearButtonEnabled(true);
    auto *stopAt=new QSpinBox;
    stopAt->setRange(0,9999);
    stopAt->setPrefix("Break before rule #");
    stopAt->setSpecialValueText("Breakpoint off");
    stopAt->setAccessibleName("Breakpoint");
    connect(stopAt,&QSpinBox::valueChanged,inspector,[this](int n){debugger.breakpoint=n;});
    inspectLayout->addWidget(stopAt);
    auto counterEditor=[](QVBoxLayout *layout,std::function<PlayState*()> active) {
        auto *fields=new QHBoxLayout;
        auto *name=new QLineEdit;
        name->setPlaceholderText("Counter name");
        auto *number=new QSpinBox;
        number->setRange(-999999,999999);
        auto *set=new QPushButton("Set value");
        fields->addWidget(name);fields->addWidget(number);fields->addWidget(set);
        layout->addLayout(fields);
        auto *feedback=new QLabel;
        layout->addWidget(feedback);
        QObject::connect(set,&QPushButton::clicked,set,[=]{
            auto *state=active();
            if(!state) {feedback->setText("Start a level to edit counters.");return;}
            auto issue=state->setDebugCounter(name->text().trimmed(),number->value());
            feedback->setText(issue.isEmpty()?"Set "+name->text().trimmed():issue);
        });
    };
    counterEditor(inspectLayout,[this]{return tileWorkspace ? tileWorkspace->liveState() : playView()->liveState();});
    debugger.inspect=[this,counterEditor,stopAt,inspection](PlayState &state,int row,const QString &line) {
        QWidget pause;
        pause.setObjectName("PausedInspector");
        QEventLoop wait;
        QVBoxLayout layout(&pause);
        auto *label=new QLabel(QString("Paused before rule #%1   ·   %2").arg(row).arg(line));
        label->setTextFormat(Qt::PlainText);label->setWordWrap(true);
        layout.addWidget(label);
        auto *values=new QPlainTextEdit;
        values->setReadOnly(true);
        layout.addWidget(values);
        auto refresh=[&]{
            QStringList lines;
            for(auto i=state.counters.cbegin();i!=state.counters.cend();++i)
                lines<<i.key()+" = "+QString::number(i.value());
            lines<<""<<"Recent events"<<state.recent;
            if(values->toPlainText()!=lines.join('\n')) values->setPlainText(lines.join('\n'));
        };
        QTimer poll;
        connect(&poll,&QTimer::timeout,&pause,refresh);poll.start(100);refresh();
        counterEditor(&layout,[&]{return &state;});
        QDialogButtonBox buttons;
        auto *step=buttons.addButton("Step",QDialogButtonBox::ActionRole);
        auto *clear=buttons.addButton("Clear breakpoint",QDialogButtonBox::ResetRole);
        auto *resume=buttons.addButton("Resume",QDialogButtonBox::AcceptRole);
        connect(step,&QPushButton::clicked,&pause,[&]{debugger.step=true;wait.quit();});
        connect(clear,&QPushButton::clicked,&pause,[&]{stopAt->setValue(0);wait.quit();});
        connect(resume,&QPushButton::clicked,&wait,&QEventLoop::quit);
        layout.addWidget(&buttons);
        QPointer<QWidget> priorFocus=QApplication::focusWidget();
        inspection->addWidget(&pause);
        inspection->setCurrentWidget(&pause);
        playInspector->open();
        resume->setFocus();
        // The interpreter owns references into the live level until it returns.
        // Only the paused inspector may edit that state at a breakpoint.
        class PauseInput final : public QObject {
          public:
            QWidget *page;
            QEventLoop *loop;
            bool eventFilter(QObject *target,QEvent *event) override {
                if(event->type()==QEvent::KeyPress && static_cast<QKeyEvent*>(event)->key()==Qt::Key_Escape) {
                    loop->quit();return true;
                }
                if(event->type()==QEvent::Close && target==page->window()) {
                    event->ignore();loop->quit();return true;
                }
                if(event->type()==QEvent::Shortcut) return true;
                if(event->isInputEvent() || event->type()==QEvent::ContextMenu || event->type()==QEvent::Drop)
                    if(auto *w=qobject_cast<QWidget*>(target)) return w!=page && !page->isAncestorOf(w);
                return false;
            }
        } gate;
        gate.page=&pause;
        gate.loop=&wait;
        qApp->installEventFilter(&gate);
        breakRow=row;
        breakState=&state;
        breakDescription=line;
        breakCommand=[=](const QString &op){
            (op=="step" ? step : op=="clear" ? clear : resume)->click();
        };
        wait.exec();
        breakCommand={};
        breakState=nullptr;
        breakRow=0;
        breakDescription.clear();
        qApp->removeEventFilter(&gate);
        inspection->removeWidget(&pause);
        if(priorFocus) priorFocus->setFocus();
    };
    inspectLayout->addWidget(filter);
    inspectLayout->addWidget(report,1);
    setupDebug(inspector,inspectLayout);
    auto *watch=new QTimer(inspector);
    auto refreshState=[this,report,filter] {
        if(kingWorkspace)return;
        auto text=tileWorkspace ? tileWorkspace->inspectPlay() : playView()->inspectPlay();
        if (text.isEmpty()) text="Start Play Scene with F5 or F6 to inspect counters, inventory and recent events.";
        if (!filter->text().isEmpty()) text=text.split('\n').filter(filter->text(),Qt::CaseInsensitive).join('\n');
        if (text!=report->toPlainText()) report->setPlainText(text);
    };
    connect(filter,&QLineEdit::textChanged,inspector,refreshState);
    connect(watch,&QTimer::timeout,inspector,refreshState);
    actions.inspector=playInspector->toggleAction();
    viewMenu->addAction(actions.inspector);
    connect(playInspector->toggleAction(),&QAction::toggled,watch,[watch,refreshState](bool on) {
        if(on) {refreshState();watch->start(150);} else watch->stop();
    });
    viewMenu->addAction(toolShelf->panel->toggleAction());
    viewMenu->addSeparator();
    viewMenu->addAction(libraryPanel->toggleAction());
    quad = viewMenu->addAction("Quad View");
    quad->setCheckable(true);
    quad->setShortcut(QKeySequence("Ctrl+Alt+Q"));
    quad->setToolTip("Toggle Top, Left, Front and 3D views (Ctrl+Alt+Q)");
    menuBar()->addMenu(buildMenu);
    auto *options = menuBar()->addMenu("&Options");
    auto *preferences = options->addAction("Editor Settings…");
    preferences->setShortcut(QKeySequence("Ctrl+,"));
    auto *renderer = options->addMenu("3D Renderer");
    auto *rendererGroup = new QActionGroup(renderer);
    for (bool gpu : {false, true}) {
#ifdef Q_OS_MACOS
        if (gpu) continue;
#endif
        auto *action = renderer->addAction(gpu ? "GPU (OpenGL)" : "CPU");
        rendererGroup->addAction(action);
        action->setProperty("preferencePath","display/gpu");
        action->setProperty("preferenceValue",gpu);
        action->setCheckable(true);
        action->setChecked(gpu == GpuRaster::enabled());
        connect(action, &QAction::triggered, this, [this, gpu] {
            GpuRaster::setEnabled(gpu);
            for (auto *view : sceneViews) if (view->isVisible()) view->refreshFrame();
            statusBar()->showMessage(GpuRaster::instance().status(), 8000);
        });
    }
    renderer->addSeparator();
    auto *rendererStatus = renderer->addAction(QString());
    rendererStatus->setEnabled(false);
    connect(renderer, &QMenu::aboutToShow, this, [rendererStatus] {
        rendererStatus->setText(GpuRaster::instance().status());
    });
    options->addAction("Pie Menu Editor…", this, [this] { editPieMenus(this); });
    auto *help = menuBar()->addMenu("&Help");
    auto *reader=createHelpReader(this);
    helpPanel=new CanvasPanel(this,"Help","SceneStudioHelp",reader,CanvasPanel::Position::Help);
    helpPanel->installEventFilter(this);
    firstSteps = help->addAction("Scene Studio Guide", QKeySequence(Qt::Key_F1), this, [this,reader] {
        helpPanel->open();
        reader->setFocus();
    });
    walkthrough={
            {"Open an example","Choose Beacon Run in Examples, choose a parent folder and create a copy. Already in a 3D game? Skip ahead.","Examples…",[this]{exampleGames->trigger();}},
            {"Place a prop","Search for crate. Drag one into a clear spot near the player. Select it to see its transform controls. Ctrl+Z undoes placement.","Add Asset",[this]{openLibrary();}},
            {"Check the placement","Find your crate from above and from the side. Use the same command again to return to a single view.","Toggle Quad View",[this]{quad->trigger();}},
            {"Make a pickup","Search for Collectible. Click Use on prop… and choose the new crate. Check its Touch and Give item nodes.","Node Library",[this]{nodePanel->open();nodeEditor->showLibrary();}},
            {"Try the game","Walk into the crate with Up. Look for the pickup message. Press Esc to stop before continuing.","Play / Pause",[this]{togglePlayAction->trigger();}},
            {"Check the build","Look for Build check passed in Build Output. Resolve any warnings, then save. When ready, use Build → Install on PicoCalc… separately.","Check Game Compatibility",[this]{buildApp(BuildTarget::Check);}}
    };
    walkthroughAction=help->addAction("First game walkthrough…",this,[this] {
        if(currentTour) {
            currentTour->show();currentTour->raise();currentTour->activateWindow();return;
        }
        auto *tour=new FirstGame(this,walkthrough);
        currentTour=tour;
        tour->complete=[this,played=false,crate=QUuid(),hadQuad=false,priorBuild=buildReports.value(0)](int step) mutable {
            if(step==0)return !project.isEmpty();
            if(selected>=0 && selected<scene.objects.size() && scene.objects[selected].asset=="crate")
                crate=scene.objects[selected].id;
            const auto index=scene.objectIndex(crate);
            if(step==1)return index>=0;
            if(step==2){hadQuad|=quad->isChecked();return hadQuad;}
            if(step==3)return index>=0 && scene.objects[index].event.trigger=="touch" && !scene.objects[index].event.give.isEmpty();
            if(step==4){played|=stop->isEnabled();return played && !stop->isEnabled();}
            return priorBuild!=buildReports.value(0) && buildLog.contains("Build check passed");
        };
        tour->show();
    });
    StudioLog::addMenuActions(help);
    help->addAction("About Pico Scene Studio",this,[this] {
        QMessageBox::about(this,"About Pico Scene Studio",QString(
            "<h3>Pico Scene Studio %1</h3>Qt %2 · Pico Game Engine c2461ca4"
            "<p>GNU General Public License v3. See LICENSE and THIRD_PARTY.md in the distribution.</p>")
            .arg(QApplication::applicationVersion(),qVersion()));
    });
    auto *autosave = new QTimer(this);
    autosave->setObjectName("RecoveryTimer");
    connect(autosave,&QTimer::timeout,this,[this] {
        const auto draft=nodeEditor->draftData();
        if (history.isClean() && !recovered && draft.isEmpty()) { recoveryRevision=-1;recovery.clear(); return; }
        if (!recovery.snapshot(file,project,serialize(scene,library),draft))
            statusBar()->showMessage("Recovery copy failed. Save your scene manually.",10000);
        else {recoveryRevision=revision;refreshHealth();}
    });
    autosave->start(60000);
    connect(assets, &QListWidget::currentItemChanged, this, [this](QListWidgetItem *item) {
        addToScene->setEnabled(item && libraryTarget.has_value());
    });
    connect(assets, &QListWidget::itemActivated, addToScene, &QPushButton::click);
    connect(libraryPanel->toggleAction(), &QAction::toggled, this, [this](bool visible) {
        if (!visible) setLibraryTarget();
    });
    connect(importButton, &QPushButton::clicked, this, [this] {
        const auto files = QFileDialog::getOpenFileNames(this, "Import assets", {},
            "Scene assets (*.sprite3d *.uv *.rgb565 *.bin *.billboard)");
        importFiles(files);
    });
    refreshAssets("house");
    auto *transformHeader = new QHBoxLayout;
    positionScope = heading("Position");
    positionScope->setWordWrap(true);
    transformHeader->addWidget(positionScope, 1);
    resetButton = new QToolButton;
    resetButton->setText("Reset");
    resetButton->setAccessibleName("Reset transform");
    resetButton->setPopupMode(QToolButton::InstantPopup);
    resetMenu = new QMenu("Reset transform", resetButton);
    auto resetAction = [this](const QString &label, ResetPart part, QKeySequence shortcut = {}) {
        auto *action = resetMenu->addAction(resetIcon(part), label);
        const QString command = "Reset " + label.toLower();
        action->setIconText(command);
        action->setToolTip(part==ResetPart::Position ? "Move the selection back to the origin." :
                           part==ResetPart::Rotation ? "Clear the selected rotation angles." :
                           part==ResetPart::Scale ? "Return the local scale factors to 1." :
                           "Reset position, rotation and scale together.");
        action->setShortcut(shortcut);
        addAction(action);
        connect(action, &QAction::triggered, this, [this, part] { resetTransform(part); });
    };
    resetAction("Position", ResetPart::Position, QKeySequence("Alt+G"));
    resetAction("Rotation", ResetPart::Rotation, QKeySequence("Alt+R"));
    resetAction("Scale", ResetPart::Scale, QKeySequence("Alt+S"));
    resetMenu->addSeparator();
    resetAction("All transforms", ResetPart::All);
    resetButton->setMenu(resetMenu);
    transformHeader->addWidget(resetButton);
    tools->addLayout(transformHeader);
    auto *form = new QFormLayout;
    form->setVerticalSpacing(3);
    x = field(-worldRadius, worldRadius, 0.25);
    z = field(-worldRadius, worldRadius, 0.25);
    angle = field(-360, 360, 15);
    rotationX = field(-360, 360, 15);
    rotationZ = field(-360, 360, 15);
    for (auto *box : {rotationX, angle, rotationZ})
        box->setSuffix("°");
    y = field(-heightLimit, heightLimit, 0.25);
    form->addRow("X", x);
    form->addRow("Y (height)", y);
    form->addRow("Z", z);
    activeTransform = heading("");
    activeTransform->setWordWrap(true);
    form->addRow(activeTransform);
    form->addRow("Rotation X", rotationX);
    form->addRow("Rotation Y", angle);
    form->addRow("Rotation Z", rotationZ);
    for (int axis = 0; axis < 3; ++axis) {
        scale[axis] = field(0.1, 8, 0.1);
        form->addRow(QString("Scale %1").arg(QStringLiteral("XYZ")[axis]), scale[axis]);
    }
    for(int i=0;i<3;++i) {
        const auto axis=QString("XYZ").at(i);
        scale[i]->setToolTip(QString("Scale %1 · Resize the active prop on its local %1 axis. Right-click to copy, paste or reset.").arg(axis));
    }
    x->setToolTip("X · Move across the ground on the X axis. Selected objects move together.");
    z->setToolTip("Z · Move across the ground on the Z axis. Selected objects move together.");
    rotationX->setToolTip("Rotation X · Tilt the active mesh forward or back in degrees.");
    angle->setToolTip("Rotation Y · Turn the selected prop or set the player’s starting heading in degrees.");
    rotationZ->setToolTip("Rotation Z · Roll the active mesh around its local Z axis in degrees.");
    tools->addLayout(form);
    objectNodes=new QPushButton("Object Nodes");

    connect(objectNodes,&QPushButton::clicked,this,&Editor::openNodes);
    remove = new QPushButton("Remove object");
    remove->setToolTip("Delete the selection from the scene. The source assets stay in the library.");
    objectsLayout->addWidget(remove);
    auto *browser = new CanvasPanel(this, "Scene Objects", "SceneObjects", objectsPanel, CanvasPanel::Position::Browser);
    propertiesPanel=new ObjectInspector(*this,side);
    inspectorPanel = new CanvasPanel(this, "Object Properties", "TransformInspector", propertiesPanel, CanvasPanel::Position::Inspector);
    nodeEditor = NodeEditor::create(scene,library);
    editMenu->addAction(nodeEditor->findProjectNodes);
    nodeEditor->revealPanel=[this]{
        nodePanel->open();
        if(nodeEditor->codePending())statusBar()->showMessage("Apply Code or Cancel before searching the project.",5000);
    };
    nodeEditor->currentRoom=[this]{return relativeProjectScene(project,file);};
    nodeEditor->revealRoom=[this](const QString &room){
        if(room!=relativeProjectScene(project,file)) {
            openRoom(room);
        }
        if(room!=relativeProjectScene(project,file))return false;
        nodePanel->open();
        return true;
    };
    auto *liveNodes=options->addAction("Live node updates");
    liveNodes->setCheckable(true);
    liveNodes->setProperty("preferencePath","gameplay/liveNodes");
    liveNodes->setToolTip("Apply valid scene rules immediately and check Game Flow edits. Save separately.");
    liveNodes->setChecked(QSettings("PicoGameEngine","SceneStudio").value("gameplay/liveNodes",false).toBool());
    connect(liveNodes,&QAction::toggled,this,[this](bool on) {
        QSettings("PicoGameEngine","SceneStudio").setValue("gameplay/liveNodes",on);
        nodeEditor->setLiveUpdates(on);
        statusBar()->showMessage(on ? "Live node updates on · Save to keep changes." :
                                      "Live node updates off · Use Apply for scene rules.",5000);
    });
    nodeEditor->setBreakpoint=[stopAt](int row){stopAt->setValue(row);};
    nodePanel = new CanvasPanel(this, "Node Editor", "NodeEditor", nodeEditor, CanvasPanel::Position::Nodes);
    connect(nodeEditor->expandGraph,&QAction::toggled,nodePanel,&CanvasPanel::expandWorkspace);
    audio=audio_studio::Workspace::create();
    audioPanel=new CanvasPanel(this,"Audio Studio","AudioPanel",audio,CanvasPanel::Position::Studio);
    designerPanel=new CanvasPanel(this,"UI Designer","InterfacePanel",nodeEditor->interfaceDesigner(),CanvasPanel::Position::Studio);
    auto *cuts=nodeEditor->cuts;
    cutscenePanel=new CanvasPanel(this,"Cutscene Editor","CutscenePanel",cuts,CanvasPanel::Position::Studio);
    cuts->show();
    cuts->projectLocation=[this]{return qMakePair(project,relativeProjectScene(project,file));};
    cuts->showPanel=[this]{cutscenePanel->open();};
    cuts->hidePanel=[this]{cutscenePanel->toggleAction()->setChecked(false);};
    cuts->modified=[this]{
        setWindowModified(recovered || !history.isClean() || nodeEditor->pending() ||
                          nodeEditor->designerPending() || nodeEditor->cuts->pending());
    };
    // Load the selected node before switching away from Scene rules.
    connect(cutscenePanel->toggleAction(),&QAction::toggled,this,[this](bool on){
        if(!on || (dock_groups::groupOf(cutscenePanel) && nodeEditor->cuts->pending()))return;
        if(kingWorkspace)kingWorkspace->openCutscene(-1,-1);
        else nodeEditor->editCutscene();
    });
    // Keep each workspace alive while another one occupies the bottom dock.
    for (auto *panel:{nodePanel,audioPanel,cutscenePanel,designerPanel}) {
        connect(panel->toggleAction(),&QAction::toggled,this,[this,panel](bool on) {
            if(!on) return; // Hiding a dock pauses editing. Only Apply or Cancel ends a node draft.
            for(auto *other:{nodePanel,audioPanel,cutscenePanel,designerPanel})
                if(other!=panel && !dock_groups::groupOf(other) && !dock_groups::groupOf(panel))
                    other->toggleAction()->setChecked(false);
            if(panel==audioPanel) audio->setFocus();
            if(panel==designerPanel) nodeEditor->prepareDesigner();
        });
    }
    nodeEditor->openDesigner=[this]{designerPanel->open();};
    nodeEditor->returnToGraph=[this]{
        nodeEditor->showSceneRules();
        nodePanel->open();
        nodeEditor->setFocus();
    };
    audio->shared=[this](auto clip,auto source){showSharedClips(clip,source);};
    audio->dismiss=[this]{audioPanel->toggleAction()->setChecked(false);};
    audio->back=[this]{nodePanel->open();nodeEditor->setFocus();};
    audio->add=[this](audio_studio::Clip clip) {
        nodePanel->open();
        nodeEditor->insertAudio(clip.value,clip.effect);
    };
    audio->sourceFor=[this](const QString &clip,bool fx){
        const auto source=project_assets::audioSource(project,clip,fx);
        return source.isEmpty()?scene.audioSources.value(project_assets::audioKey(clip,fx)).toObject():source;
    };
    audio->selectedTrigger=[this]() -> QString {
        if(scene.tiles || scene.arena || selected<0 || selected>=scene.objects.size()) return {};
        const auto &obj=scene.objects[selected];
        if(!obj.selectable() || obj.event.trigger.isEmpty()) return {};
        return "success:"+properties::key(obj);
    };
    audio->saveScene=[this]{return save(false);};
    audio->publish=[this](const audio_studio::Clip &clip,const QJsonObject &source,const QString &action) -> QString {
        if(nodeEditor->pending() || nodeEditor->designerPending()) return "Apply or revert the graph draft first.";
        if(stop->isEnabled() || projectPlayer) return "Stop Play before editing.";
        const auto kind=scene.tiles?GameKind::Tiles:scene.arena?GameKind::Arena:GameKind::Room;
        auto rows=scene.tiles?scene.tiles->rules:scene.rules;
        auto graph=logic::sceneGraph(scene.nodeLayout,rows,kind);
        QString trigger=clip.effect?(scene.arena?"hit":"pickup"):"start";
        if(action=="object") {
            trigger=audio->selectedTrigger();
            if(trigger.isEmpty()) return "Select a prop with a Touch or Interact event first.";
        }
        int dest=-1;
        auto issue=logic::setClip(graph,kind,clip.value,clip.effect,trigger,action=="once",true,dest);
        if(issue.isEmpty() && graph.size()>4096) issue="Too many nodes.";
        if(issue.isEmpty()) issue=logic::compile(graph,kind,rows);
        if(issue.isEmpty()) issue=scene.checkTargets(rows);
        if(issue.isEmpty()) issue=audio->storeSource(project,clip.value,clip.effect,source);
        if(!issue.isEmpty()) return issue;
        issue=project_assets::retainClipLinks(project,file,logic::encode(graph));
        if(!issue.isEmpty())return issue;
        commitGameplay(rows,logic::encode(graph),scene.arena);
        if(!source.isEmpty() && project_assets::projectId(project).isEmpty())
            scene.audioSources[project_assets::audioKey(clip.value,clip.effect)]=source;
        nodeEditor->reload();
        if(!save(false)) return "Applied but unsaved. Retry Save or Undo.";
        return {};
    };
    nodeEditor->editInput=[this](const QString &name){editInputs(name);};
    nodeEditor->editAudio=[this](audio_studio::Clip clip,audio_studio::ApplyTrack apply) {
        if(!project.isEmpty() && !clip.target.isEmpty() && !project_assets::linkedClip(file,clip.target).isEmpty()) {
            showSharedClips(clip);
            return;
        }
        if(apply) audio->editNode(clip,std::move(apply));
        else audio->openTrack(clip);
        audioPanel->open();
        audio->setFocus();
    };
    auto *traceTimer=new QTimer(nodeEditor);
    connect(traceTimer,&QTimer::timeout,nodeEditor,[this] {
        if (!kingWorkspace && nodeEditor->isVisible()) nodeEditor->trace(tileWorkspace ? tileWorkspace->traceRow() : playView()->traceRow(),
            tileWorkspace ? tileWorkspace->liveState() : playView()->liveState(),debugger.breakpoint);
    });
    traceTimer->start(80);
    auto *flowPanel=nodeEditor->flowEditor;
    flowPanel->playGame=[this]{playGame();};
    flowPanel->assetImage=[this](const QString &key)->QImage{
        const auto asset=library.constFind(key);
        if (asset==library.cend()) return {};
        if (!asset->billboard.isEmpty()) return author::Document::fromAsset(*asset).sheet.frames.value(0);
        if (!asset->texture.isEmpty()) return author::readTexture(asset->texture);
        return {};
    };
    flowPanel->openLevel=[this](const QString &relative){
        const auto path=QFileInfo(project).absoluteDir().filePath(relative);
        if (relative.isEmpty() || relativeProjectScene(project,path)!=relative) {
            QMessageBox::warning(this,"Open Level","Choose a saved scene inside the project.");
            return;
        }
        if (!applyNodes(false)) return;
        QScopedValueRollback<bool> switching(openingFlowLevel,true);
        if (QFileInfo(file)!=QFileInfo(path)) openScene(path,project);
        if (QFileInfo(file)==QFileInfo(path)) {
            nodePanel->toggleAction()->setChecked(false);
            ribbon->tabs->setCurrentIndex(R::Design);
            if (tileWorkspace) tileWorkspace->setFocus();
            else if (layoutView->isVisible()) layoutView->setFocus();
            else preview->setFocus();
        }
    };
    flowPanel->check=[this](const QJsonObject &graph,bool save)->QString{
        Library assets=library;
        PlayWorld world;
        const auto error=flow::load(project,file,scene,assets,world,&graph);
        if (!error.isEmpty()) return error;
        if (!save) {
            const auto start=checkPlayerStarts(world,assets,true);
            if (!start.isEmpty()) return "Links checked. Play Game blocked · "+start;
        }
        if (save && !updateManifest(project,"flow",graph)) return "Could not save Game Flow.";
        return {};
    };
    flowPanel->describeLevels=[this](const QStringList &paths){
        QJsonObject result;
        for (const auto &path:paths) {
            const auto full=QFileInfo(project).absoluteDir().filePath(path);
            if (path.isEmpty() || relativeProjectScene(project,full)!=path) continue;
            Scene room;
            if (QFileInfo(file)==QFileInfo(full)) room=scene;
            else {
                Library assets=library;
                if (!readSceneFile(full,assets,room).isEmpty()) continue;
            }
            result[path]=flow::describe(room);
        }
        return result;
    };
    nodeEditor->commitHud = [this](const ItemIndicator &hud) {
        auto issue=applyHud(hud);
        if(!issue.isEmpty()) QMessageBox::warning(this,"Project",issue);
        return issue.isEmpty();
    };
    nodeEditor->commit = [this](const QJsonArray &rules, const QJsonArray &layout,
                                const std::optional<ArenaRules> &arena) {
        // Applying a draft during pause must preserve the player and current room.
        const bool sameArena=!arena || (scene.arena && arena->json()==scene.arena->json());
        if (tileWorkspace ? tileWorkspace->paused() : playView()->isPaused() && sameArena) {
            beforeEdit("edit gameplay");
            scene.nodeLayout=layout;
            if (scene.tiles) setTileRules(rules);
            else {scene.rules=rules;playView()->updateRules();}
        } else commitGameplay(rules,layout,arena);
    };
    nodeEditor->publishRules = [this](const QJsonArray &rules,const QJsonArray &layout) {
        beforeEdit("edit gameplay");
        scene.nodeLayout=layout;
        if (scene.tiles) {
            setTileRules(rules);
            if (tileWorkspace) tileWorkspace->updateRules();
        } else {
            scene.rules=rules;
            playView()->updateRules();
        }
    };
    nodeEditor->setLiveUpdates(liveNodes->isChecked());
    nodeEditor->selectObject = [this](int i) {
        if (i<0 || i>=scene.objects.size() || !scene.objects.at(i).selectable()) return;
        select(i);
        list->scrollToItem(list->item(i+1));
    };
    nodeEditor->inspectObjects=[this](QList<QUuid> ids) {
        auto open=[this,rev=revision](const QUuid &id) {
            const int i=scene.objectIndex(id);
            if(rev!=revision || i<0 || !scene.objects.at(i).selectable()) {
                statusBar()->showMessage("Object changed, hidden or locked. Reopen its menu.",5000);
                return;
            }
            nodeEditor->selectObject(i);
            propertiesPanel->openFromPie();
        };
        if(ids.size()==1){open(ids.first());return;}
        auto *menu=new QMenu(this);
        menu->setAttribute(Qt::WA_DeleteOnClose);
        for(const auto &id:ids) {
            const int i=scene.objectIndex(id);
            if(i<0)continue;
            menu->addAction("Properties · "+list->item(i+1)->text().replace("&","&&"),
                this,[open,id]{open(id);})->setEnabled(scene.objects.at(i).selectable());
        }
        if(menu->isEmpty()){delete menu;return;}
        menu->popup(QCursor::pos());
    };
    nodeEditor->frameTarget = [this] {
        if (layoutView->isVisible()) layoutView->frameSelection();
        for (auto *view:sceneViews) if (view->isVisible()) view->frameSelection();
    };
    nodeEditor->pasteBehavior=[this](int i,ObjectEvent event,QUuid source,QJsonArray rules,QJsonArray layout,QJsonObject *plan) {
        if(i!=selected || !objectNodes->isEnabled()) return QString("Select the target prop again.");
        return pasteBehavior({i},event,source,rules,plan!=nullptr,layout,plan);
    };
    nodeEditor->commitObject = [this](int index,const ObjectEvent &event,bool continuing,bool rename) {
        if (index==selected && objectNodes->isEnabled()) changeObjectEvent(index,event,continuing,rename);
    };
    nodeEditor->shareMovement=[this](QString key,int index){showTileProject(false,key,index);};
    nodeEditor->projectGroupSaved = [this] { ++revision; };
    nodeEditor->pendingChanged = [this] {
        nodeEditor->cuts->modified();
        if (nodeEditor->graphChanged) nodeEditor->graphChanged();
    };
    sharedPanels={nodePanel,audioPanel,cutscenePanel,designerPanel,playInspector,toolShelf->panel,spriteShelf->panel,helpPanel};
    panels = {browser, libraryPanel, inspectorPanel};
    panels.append(sharedPanels);
    libraryPanel->installEventFilter(this);
    layoutView = new LayoutView(scene, library);
    preview = new Preview(scene, library);
    preview->debugger=&debugger;
    sceneViews = {new Preview(scene, library, Preview::Pane::Top),
                  new Preview(scene, library, Preview::Pane::Left),
                  new Preview(scene, library, Preview::Pane::Front), preview};
    auto *previewPanel = new QWidget;
    auto *previewColumn = new QVBoxLayout(previewPanel);
    auto *grid = new QGridLayout;
    grid->setColumnStretch(0, 1);
    grid->setColumnStretch(1, 1);
    grid->setRowStretch(0, 1);
    auto *mapPanel = new QWidget;
    auto *mapColumn = new QVBoxLayout(mapPanel);
    mapColumn->setContentsMargins(0, 0, 0, 0);

    auto *mapTools = new QToolBar("2D map tools");
    mapTools->setAccessibleName(mapTools->windowTitle());
    mapTools->setIconSize(QSize(22, 22));
    mapTools->setToolButtonStyle(Qt::ToolButtonIconOnly);
    mapTools->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Preferred);
    mapTools->addAction(viewportIcon(ViewportIcon::ZoomIn), "Zoom In", layoutView, [this] { layoutView->zoomBy(1.25); });
    mapTools->addAction(viewportIcon(ViewportIcon::ZoomOut), "Zoom Out", layoutView, [this] { layoutView->zoomBy(1 / 1.25); });
    frameMapSelection = mapTools->addAction(viewportIcon(ViewportIcon::Selection), "Frame Selection", layoutView, &LayoutView::frameSelection);
    auto *mapScene = mapTools->addAction(zoomToSceneIcon(), "Frame Scene", layoutView, &LayoutView::frameContents);
    auto *mapBounds = mapTools->addAction(viewportIcon(ViewportIcon::Bounds), "Full Map", layoutView, &LayoutView::fit);
    mapTools->addSeparator();
    auto *showGrid = mapTools->addAction(viewportIcon(ViewportIcon::Grid), "Show Grid");
    showGrid->setCheckable(true);
    showGrid->setChecked(true);
    connect(showGrid, &QAction::toggled, layoutView, &LayoutView::setGridVisible);
    auto *mapDisplay = new QMenu("2D Display", mapTools);
    addShadingChoices(mapDisplay, "layout/shading", true, [this](auto mode) { layoutView->setShading(mode); });
    mapTools->removeAction(showGrid);
    mapDisplay->addSeparator();
    mapDisplay->addAction(showGrid);
    mapTools->addWidget(menuButton("Display", mapDisplay));
    mapColumn->addWidget(layoutView, 1);
    mapDock = makeDock("2D Layout", "LayoutMap", mapPanel, Qt::RightDockWidgetArea);
    previewDock = makeDock("3D View", "SceneViewport", previewPanel, Qt::RightDockWidgetArea);
    splitDockWidget(mapDock, previewDock, Qt::Horizontal);
    viewMenu->insertAction(quad, browser->toggleAction());
    viewMenu->insertAction(quad, inspectorPanel->toggleAction());
    viewMenu->insertAction(quad, nodePanel->toggleAction());
    // Keep the original command name for existing pins and shortcuts.
    indexCommand(cutscenePanel->toggleAction(),"Gameplay › Cutscene Editor");
    viewMenu->insertAction(quad,cutscenePanel->toggleAction());
    viewMenu->insertAction(quad, audioPanel->toggleAction());
    viewMenu->insertAction(quad, designerPanel->toggleAction());
    viewMenu->insertAction(quad, helpPanel->toggleAction());
    for (auto *panelDock : {mapDock, previewDock})
        viewMenu->insertAction(quad, panelDock->toggleViewAction());
    viewMenu->insertSeparator(quad);

    auto *viewTools = new QToolBar("3D view tools");
    viewTools->setAccessibleName(viewTools->windowTitle());
    viewTools->setIconSize(QSize(22, 22));
    viewTools->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Preferred);
    viewTools->setToolButtonStyle(Qt::ToolButtonIconOnly);
    auto *snapMenu = new QMenu("Snapping", this);
    auto *steps = new QActionGroup(this);
    auto *snap = new QAction("Snap: Off", this);
    snap->setIcon(author::icon(author::Icon::Snap));
    snap->setMenu(snapMenu);
    snap->setToolTip("Snap movement and placement to the world grid, and axis rotations to 15°");
    for (double step : {0., .25, .5, 1., 5., 10.}) {
        auto *choice = snapMenu->addAction(step ? QString::number(step) + (step == 1 ? " unit" : " units") : QString("Off"));
        steps->addAction(choice);
        choice->setCheckable(true);
        choice->setChecked(!step);
        connect(choice, &QAction::triggered, this, [this, step, snap] {
            snapStep = step;
            snap->setText(step ? QString("Snap: %1").arg(step) : QString("Snap: Off"));
            layoutView->gizmo.angleStep = step ? 15. : 0.;
            for (auto *view : sceneViews) view->gizmo.angleStep = layoutView->gizmo.angleStep;
        });
    }
    auto *snapButton = new QToolButton;
    connect(snap,&QAction::changed,ribbon,&SceneRibbon::updateLayout);
    snapButton->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    snapButton->setDefaultAction(snap); snapButton->setPopupMode(QToolButton::InstantPopup);
    modifyGroup->add(snapButton);
    viewNavigation = viewTools;
    editorCameraActions = new QActionGroup(this);
    editorCameraActions->setExclusive(false);
    auto cameraAction = [&](const QIcon &icon, const QString &name, auto apply) {
        auto *action = viewTools->addAction(icon, name, this, [this, apply] {
            for (auto *view : sceneViews) if (view != windowView) apply(*view);
            preview->setFocus();
        });
        editorCameraActions->addAction(action);
        return action;
    };
    cameraAction(viewportIcon(ViewportIcon::ZoomIn), "Zoom In", [](Preview &view) { view.zoomBy(.8); });
    cameraAction(viewportIcon(ViewportIcon::ZoomOut), "Zoom Out", [](Preview &view) { view.zoomBy(1.25); });
    frame3DSelection = cameraAction(viewportIcon(ViewportIcon::Selection), "Frame Selection",
                                    [](Preview &view) { view.frameSelection(); });
    auto *viewScene = cameraAction(zoomToSceneIcon(), "Frame Scene", [](Preview &view) { view.frameScene(); });
    viewScene->setToolTip(QString("Frame Scene · Double-click middle mouse\n") + view_nav::hint + "\nAlt+right-drag to look around");
    auto *viewBounds = cameraAction(viewportIcon(ViewportIcon::Bounds), "Frame World", [](Preview &view) { view.frameWorld(); });
    viewTools->addSeparator();
    auto *viewGrid = viewTools->addAction(viewportIcon(ViewportIcon::Grid), "Show Grid");
    viewGrid->setCheckable(true);
    viewGrid->setChecked(true);
    editorCameraActions->addAction(viewGrid);
    connect(viewGrid, &QAction::toggled, this, [this](bool on) {
        for (auto *view : sceneViews) view->setGridVisible(on);
    });
    QPixmap shadowIcon(24, 24);
    shadowIcon.fill(Qt::transparent);
    {
        QPainter p(&shadowIcon);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor("#819297"));
        p.drawEllipse(QRectF(8, 15, 15, 5));
        p.setBrush(QColor("#8ad6b8"));
        p.drawEllipse(QRectF(3, 4, 12, 12));
    }
    groundShadows = new QAction(editorToolIcon(shadowIcon), "Ground Shadows", this);
    groundShadows->setCheckable(true);
    connect(groundShadows, &QAction::triggered, this, [this](bool on) {
        beforeEdit("ground shadows");
        scene.shadows = on;
        for (auto *view : sceneViews)
            view->refreshFrame();
    });
    resetMenu->setIcon(resetIcon(ResetPart::All));
    resetButton->setIcon(resetMenu->icon());
    resetButton->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    QPixmap quadIcon(24, 24);
    quadIcon.fill(Qt::transparent);
    {
        QPainter p(&quadIcon);
        p.setPen(QPen(QColor("#edf3f1"), 1.5));
        p.drawRect(3, 4, 18, 16);
        p.drawLine(12, 4, 12, 20);
        p.drawLine(3, 12, 21, 12);
        p.fillRect(13, 13, 7, 6, QColor("#8ad6b8"));
    }
    quad->setIcon(editorToolIcon(quadIcon));
    auto *displayMenu = new QMenu("Display", viewTools);
    displayMenu->addSection("Viewport shading");
    addShadingChoices(displayMenu, "viewport/shading", false, [this](auto mode) {
        editShading = *mode;
        for (auto *view : sceneViews) view->setShading(*mode);
    });
    displayMenu->addSeparator();
    projection = displayMenu->addAction("Switch to Perspective", preview, [this] {
        preview->toggleProjection();
        preview->setFocus();
    });
    editorCameraActions->addAction(projection);
    displayMenu->addAction(viewGrid);
    viewTools->removeAction(viewGrid);
    displayMenu->addAction(groundShadows);
    auto rememberGrid = [this](QAction *action, const QString &key) {
        action->setProperty("preferencePath",key);
        action->setChecked(QSettings("PicoGameEngine", "SceneStudio").value(key, true).toBool());
        connect(action, &QAction::toggled, this, [key](bool checked) {
            QSettings("PicoGameEngine", "SceneStudio").setValue(key, checked);
        });
    };
    rememberGrid(viewGrid, "viewport/grid");
    rememberGrid(showGrid, "layout/grid");
    preferenceFlags.insert("grid3D",viewGrid);
    preferenceFlags.insert("grid2D",showGrid);
    preferenceFlags.insert("liveNodes",liveNodes);
    preferenceFlags.insert("snapLayers",nodeEditor->snapLayers);
    preferenceChoices={{"renderer",renderer},{"shading",displayMenu},{"layout",mapDisplay}};
    preferences->setObjectName("EditorSettingsAction");
    connect(preferences, &QAction::triggered, this, [this] {
        editorSettings().show(this);
    });
    auto *displayButton = new QToolButton;
    displayButton->setText("Display"); displayButton->setMenu(displayMenu);
    displayButton->setPopupMode(QToolButton::InstantPopup);
    viewTools->addWidget(displayButton);
    auto viewCommands = [&](QDockWidget *dock, QMenu *display, QList<QAction *> frames) {
        auto *row = ribbon->group(R::View, dock->windowTitle());
        row->showWhen(!dock->isHidden());
        connect(dock,&QDockWidget::visibilityChanged,ribbon,[row](bool on){row->showWhen(on);});
        auto *frameMenu = new QMenu("Frame", ribbon);
        frameMenu->addActions(frames);
        row->add(menuButton("Frame", frameMenu, zoomToSceneIcon()));
        row->add(menuButton("Display", display, studio_icons::glyph(studio_icons::Mark::Eye)));
    };
    viewCommands(mapDock, mapDisplay, {frameMapSelection, mapScene, mapBounds});
    viewCommands(previewDock, displayMenu, {frame3DSelection, viewScene, viewBounds});
    auto *panelMenu = new QMenu("Panels", ribbon);
    for (auto *panel : panels) panelMenu->addAction(panel->toggleAction());
    auto *workspaceGroup=ribbon->group(R::View,"Workspace");
    workspaceGroup->add(menuButton("Panels",panelMenu,author::icon(author::Icon::Panels)),true);
    previewColumn->setContentsMargins(0,0,0,0);
    previewColumn->addLayout(grid,1);
    grid->setContentsMargins(0,0,0,0);
    grid->addWidget(preview,0,0,1,2);
    contextMap = makeContextTool(layoutView);
    context3D = makeContextTool(preview);
    canvasOverlays(layoutView, contextMap, mapTools);
    canvasOverlays(preview, context3D, viewTools);
    const QStringList names{"Top", "Left", "Front", "3D"};
    QLabel *freeLabel = nullptr;
    for (int i = 0; i < 4; ++i) {
        auto *view = sceneViews[i];
        view->setAccessibleName(names[i] + " view");
        auto *label = new QLabel(names[i], view);
        label->setAttribute(Qt::WA_TransparentForMouseEvents);
        label->setObjectName("ViewLabel");
        label->adjustSize();
        label->move(6, 6);
        if (view == preview) {
            freeLabel = label;
            static_cast<QGridLayout *>(view->layout())->addWidget(label, 2, 0, Qt::AlignLeft | Qt::AlignBottom);
            label->hide();
        } else {
            grid->addWidget(view, i / 2, i % 2);
            view->hide();
        }
    }
    connect(quad, &QAction::toggled, this, [=](bool enabled) {
        grid->removeWidget(preview);
        if (enabled) {
            grid->addWidget(preview, 1, 1);
            restoreMapAfterQuad = !mapDock->isHidden() && !mapDock->isFloating() && !previewDock->isFloating();
            if (restoreMapAfterQuad) mapDock->hide();
            previewDock->show();
            previewDock->raise();
        } else {
            grid->addWidget(preview, 0, 0, 1, 2);
            if (restoreMapAfterQuad) mapDock->show();
            restoreMapAfterQuad = false;
        }
        grid->setRowStretch(1, enabled ? 1 : 0);
        syncViewChoice();
        freeLabel->setVisible(enabled);
        for (auto *view : sceneViews)
            if (view != preview && view != windowView)
                view->setVisible(enabled);
        grid->activate();
        for (auto *view : sceneViews)
            if (view != preview && view != windowView)
                view->syncFixedPane();
        preview->setFocus();
    });

    connect(viewChoice,&QComboBox::activated,this,&Editor::changeView);
    for (auto *d : {mapDock,previewDock})
        connect(d,&QDockWidget::visibilityChanged,this,[this] { syncViewChoice(); });
    // Clicking the same row after closing the dock emits no selection change.
    connect(list, &QListWidget::itemClicked, this, [this](QListWidgetItem *item) {
        if (list->row(item)==selected+1 && !nodePanel->toggleAction()->isChecked())
            revealSelectionGraph();
    });
    connect(list, &QListWidget::itemDoubleClicked, this, [this](QListWidgetItem *item) {
        if (list->row(item)==selected+1 && objectNodes->isEnabled()) openNodes();
    });
    connect(list, &QListWidget::itemSelectionChanged, this, [this] {
        QSet<int> rows;
        for (const auto *item : list->selectedItems()) {
            const int index = list->row(item) - 1;
            if (index >= 0 && scene.objects.at(index).selectable()) rows.insert(index);
        }
        if (rows.isEmpty()) {
            select(list->item(0)->isSelected() ? -1 : -2);
        } else {
            const int current = list->currentRow() - 1;
            selection = rows;
            showSelection(rows.contains(current) ? current : *std::max_element(rows.begin(), rows.end()),true);
        }
    });
    connect(addToScene, &QPushButton::clicked, this, [this] {
        if (assets->currentItem() && libraryTarget)
            placeAsset(assets->currentKey(), *libraryTarget);
    });
    connect(remove, &QPushButton::clicked, this, [this] {
        if (selected < 0)
            return;
        layoutView->cancelDrag();
        const bool removingLand=std::any_of(selection.cbegin(),selection.cend(),[&](int i){return bool(scene.objects.at(i).terrain);});
        if (removingLand && QMessageBox::question(this,"Remove Terrain",
            "Remove the selected objects, including terrain? Grounded props will resnap. Library assets are kept.",
            QMessageBox::Yes|QMessageBox::Cancel,QMessageBox::Cancel)!=QMessageBox::Yes) return;
        const auto issue=removeProps(false);
        if(!issue.isEmpty())QMessageBox::information(this,"Remove object",issue);
    });
    layoutView->select = [this](int index) {
        if (selection.contains(index)) showSelection(index,true);
        else select(index);
    };
    layoutView->assetMenu = [this](int index, QPoint global) { showPie(index,global,layoutView); };
    layoutView->move = [this](QPointF p) {
        if (selected == -1) {
            if (p.x() != scene.spawn.x()) p.setX(snapped(p.x()));
            if (p.y() != scene.spawn.y()) p.setY(snapped(p.y()));
            if (p == scene.spawn) return;
            beforeEdit("move player start", true);
            scene.spawn = p;
            select(-1);
            edit();
        } else if (selected >= 0) {
            moveSelection(selected, p, scene.objects[selected].height);
        }
    };
    layoutView->gizmo.apply = [this](int index, const Object &updated) {
        if (index==-1) {
            if (selected!=-1 || scene.heading==updated.angle) return;
            beforeEdit("rotate player start",true);
            scene.heading=updated.angle;
            showSelection(-1);
            edit();
            return;
        }
        if (updated.position != scene.objects[index].position || updated.height != scene.objects[index].height)
            moveSelection(index, updated.position, updated.height);
        else
            applyTransform(index, updated);
    };
    assets->previewDrag=[this,flowPanel](const QString &key) {
        layoutView->previewAsset(key);
        for(auto *view:sceneViews)view->previewAsset(key);
        flowPanel->previewAsset(key);
    };
    setupSelection(layoutView);
    auto *frameMap = new QShortcut(QKeySequence(Qt::Key_F), layoutView);
    frameMap->setContext(Qt::WidgetShortcut);
    connect(frameMap, &QShortcut::activated, layoutView, &LayoutView::frameSelection);
    for (auto *view : sceneViews) setupPreview(view);
    auto positionField = [this](QDoubleSpinBox *field) {
        connect(field, &QDoubleSpinBox::valueChanged, this, [this, field](double value) {
            if (selected == -2) return;
            QPointF target = selected == -1 ? scene.spawn : scene.objects.at(selected).position;
            if (field == x) target.setX(value);
            if (field == z) target.setY(value);
            if (selected == -1) {
                auto draft=scene;
                draft.spawn=target;
                if(field==y)draft.eyeHeight=value;
                propertiesPanel->setPlayerStart(draft);
            } else {
                const double height = field == y ? value : scene.objects.at(selected).height;
                moveSelection(selected, target, height, false);
            }
        });
    };
    positionField(x);
    positionField(y);
    positionField(z);
    connect(rotationX, &QDoubleSpinBox::valueChanged, this, [this](double v) {
        beforeEdit("edit transform",false,scene.objects.at(selected).terrain?-1:selected);
        scene.objects[selected].rotationX = v;
        edit();
    });
    connect(rotationZ, &QDoubleSpinBox::valueChanged, this, [this](double v) {
        beforeEdit("edit transform",false,scene.objects.at(selected).terrain?-1:selected);
        scene.objects[selected].rotationZ = v;
        edit();
    });
    connect(angle, &QDoubleSpinBox::valueChanged, this, [this](double v) {
        if(selected<0) {
            if(selected==-1) {auto draft=scene;draft.heading=v;propertiesPanel->setPlayerStart(draft);}
            return;
        }
        beforeEdit("edit transform",false,scene.objects.at(selected).terrain?-1:selected);
        const Scene old=scene;
        scene.objects[selected].angle=v;
        const bool terrain=selected>=0 && scene.objects.at(selected).terrain;
        if (terrain) resnap(old);
        edit(terrain);
    });
    for (int axis = 0; axis < 3; ++axis)
        connect(scale[axis], &QDoubleSpinBox::valueChanged, this, [this,axis](double v) {
            beforeEdit("edit transform",false,scene.objects.at(selected).terrain?-1:selected);
            const Scene old=scene;
            auto &values=scene.objects[selected].scale;
            if(propertiesPanel->linkScale) {
                double ratio=v/values[axis];
                for(double n:values) ratio=std::clamp(ratio,.1/n,8./n);
                for(int i=0;i<3;++i) {
                    const QSignalBlocker guard(scale[i]);
                    values[i]=qBound(.1,values[i]*ratio,8.);
                    scale[i]->setValue(values[i]);
                }
            } else values[axis]=v;
            const bool terrain=bool(scene.objects.at(selected).terrain);
            if (terrain) resnap(old);
            edit(terrain);
        });
    auto toggle = [this] {
        if (kingWorkspace) { king::playProject(this,project,scene.adventure,true); return; }
        audio->stop();
        if (tileWorkspace) {tileWorkspace->togglePlay();return;}
        if (!playView()->isPlaying() && !applyNodes(false,"Play Scene")) return;
        changeMode(playView()->isPlaying() ? Preview::Paused : Preview::Playing);
    };
    connect(play, &QToolButton::clicked, this, toggle);
    togglePlayAction = new QAction(this);
    togglePlayAction->setShortcut(Qt::Key_F5);
    addAction(togglePlayAction);
    connect(togglePlayAction, &QAction::triggered, this, toggle);
    connect(stop, &QPushButton::clicked, this, [this] {
        debugger.step=false;
        if (tileWorkspace) tileWorkspace->stop(); else changeMode(Preview::Editing);
    });
    preview->changed = [this] {
        projection->setText(preview->isPlaying() ? "Game Camera" :
                            preview->isOrthographic() ? "Switch to Perspective" : "Switch to Orthographic");
        projection->setEnabled(!preview->isPlaying());
        const auto &camera = playView()->isPlaying() ? playView()->view() : preview->view();
        if (layoutView->eye != camera.eye || layoutView->heading != camera.heading) {
            layoutView->eye = camera.eye;
            layoutView->heading = camera.heading;
            layoutView->update();
        }
    };
    connect(previewDock, &QDockWidget::visibilityChanged, this, [this](bool visible) {
        if (visible || !preview->isPlaying()) return;
        // Floating or re-docking can hide the panel briefly during reparenting.
        QTimer::singleShot(0, this, [this] {
            if (!previewDock->isVisible() && preview->isPlaying()) changeMode(Preview::Paused);
        });
    });
    setupTerrain();
    resetScene();
    title();
    // Both scene views are docks. Qt redistributes a resize across tool
    // panels too, so restore at the size where the splitters were saved.
    auto settings = workspaceSettings();
    const auto savedSize = settings.value("canvas/size").toSize();
    resize(savedSize.isEmpty() ? QSize(1320, 700) : savedSize);
    mapDock->hide();
    previewDock->installEventFilter(this);
    mapDock->installEventFilter(this);
    commands->installEventFilter(this);
    const auto defaultLayout = saveState(1);
    viewMenu->addSeparator();
    defaultLayoutAction=viewMenu->addAction("Restore Default Layout", this, [this, defaultLayout] {
        quad->setChecked(false);
        dock_groups::clear(this);
        restoreState(defaultLayout, 1);
        initializedSplit = false;
        for (auto *panel : panels) panel->resetPanel();
        arrangePanels();
    });
    auto restoreWorkspace = [this](const QByteArray &state, bool four, bool restoreMap, bool migratePanels) {
        quad->setChecked(false);
        if (!restoreState(state, 1)) return;
        // Qt can recover the visibility and floating window of each old dock by its saved name.
        if (migratePanels) {
            for (auto *panel : panels) {
                QDockWidget oldDock(this);
                oldDock.setObjectName(panel->objectName());
                if (restoreDockWidget(&oldDock)) {
                    const bool visible = !oldDock.isHidden();
                    const auto geometry = oldDock.isFloating() ? oldDock.saveGeometry() : QByteArray();
                    removeDockWidget(&oldDock);
                    panel->restoreDock(visible, geometry);
                }
            }
        }
        const bool mapHidden=mapDock->isHidden(), previewHidden=previewDock->isHidden();
        quad->setChecked(four);
        mapDock->setHidden(mapHidden); previewDock->setHidden(previewHidden);
        restoreMapAfterQuad=restoreMap;
        syncViewChoice();
    };
    if (settings.contains("workspace/docks")) {
        viewMenu->addAction("Restore Previous Layout",this,[restoreWorkspace,settingsState=settings.value("workspace/docks").toByteArray(),
            four=settings.value("workspace/quad").toBool(),map=settings.value("workspace/restoreMap").toBool()] {
            restoreWorkspace(settingsState,four,map,true);
        });
    }
    for (auto *action : viewMenu->actions())
        if (action != windowPlayAction && action != actions.inspector &&
            std::none_of(sharedPanels.cbegin(),sharedPanels.cend(),[action](auto *panel){return action==panel->toggleAction();}))
            meshCommands << action;
    meshCommands << duplicateAction << deleteAction << toggleSelection;
    setupProblems(viewMenu);
    setupCommands(files,projects,editMenu,viewMenu,options,buildMenu,playGameAction);
    actions.add=addAsset;actions.editAsset=assetEditor;actions.generate=generateAsset;actions.live=liveNodes;
    actions.nodes=nodes;actions.library=nodeLibrary;actions.flow=gameFlow;actions.gameSettings=settingsNodes;
    actions.game=playGameAction;actions.exportCpp=exportAction;
    setupRibbon(city,terrainMenu,workspaceGroup);
    for (auto *panel : panels)
        panel->restore(settings.value("panels/" + panel->objectName()).toMap());
    dock_groups::restore(this,settings.value("canvas/groups").toList());
    if (settings.contains("canvas/docks")) {
        startupLayout = settings.value("canvas/docks").toByteArray();
        restoreWorkspace(startupLayout,settings.value("canvas/quad").toBool(),
                         settings.value("canvas/restoreMap").toBool(), !settings.contains("panels/SceneObjects"));
    }
    for(auto *panel:panels) panel->syncDock();
    toolShelf->panel->toggleAction()->setChecked(false);
    spriteShelf->panel->toggleAction()->setChecked(false);
    syncViewChoice();
    arrangePanels();
}
void Editor::arrangePanels() {
    if(dashboardView && dashboardView->isVisible()) return;
    if (auto *workspace = findChild<QWidget *>("AssetWorkspace", Qt::FindDirectChildrenOnly);
        workspace && workspace->isVisible()) return;
    // Raising a child changes QObject child order. Preserve the stacking order chosen by the user.
    if (!panels.isEmpty()) {
        auto *browser = panels.first();
        const bool compact = width() <= 1100 && browser->isCanvasOverlay() && libraryPanel->isExpandedOverlay();
        browser->setCompactLibraryOpen(compact);
    }
    const auto stacked = children();
    for (auto *child : stacked) {
        auto *panel = dynamic_cast<CanvasPanel *>(child);
        if (panel && !panel->isWindow() && !panel->isHidden()) {
            panel->fitToCanvas();
            panel->raise();
        }
    }
}

void Editor::showEvent(QShowEvent *event) {
    QMainWindow::showEvent(event);
    if (!startupLayout.isEmpty() && windowHandle())
        windowHandle()->installEventFilter(this);
}

bool Editor::eventFilter(QObject *watched, QEvent *event) {
    if(watched==gestureView && gestureEdit &&
       (event->type()==QEvent::ShortcutOverride || event->type()==QEvent::KeyPress) &&
       static_cast<QKeyEvent*>(event)->key()==Qt::Key_Escape) {
        event->accept();
        if(event->type()==QEvent::KeyPress) {
            graphAfterGesture=false;
            auto cancelled=std::move(gestureEdit);
            cancelled->undo();
            statusBar()->showMessage("Edit cancelled",2500);
        }
        return true;
    }
    // Button style metrics and the window manager can both change the available
    // dock area during show(). Replay the original split once, before painting.
    if (event->type() == QEvent::Expose && watched == windowHandle() && windowHandle()->isExposed()) {
        watched->removeEventFilter(this);
        const auto saved = std::exchange(startupLayout, {});
        if (!tileWorkspace && !editLayout && restoreState(saved, 1)) {
            for(auto *panel:sharedPanels) panel->syncDock();
            syncViewChoice();
            arrangePanels();
        }
    }
    // Let Escape dismiss the guide without stopping a tile playtest behind it.
    if (watched==helpPanel && (event->type()==QEvent::ShortcutOverride || event->type()==QEvent::KeyPress)
        && static_cast<QKeyEvent *>(event)->key()==Qt::Key_Escape) {
        event->accept();
        if (event->type()==QEvent::KeyPress) helpPanel->toggleAction()->setChecked(false);
        return true;
    }
    if (event->type() == QEvent::Show || event->type() == QEvent::Hide || event->type() == QEvent::ZOrderChange ||
        ((event->type() == QEvent::Resize || event->type() == QEvent::Move) &&
         (qobject_cast<QToolBar *>(watched) || qobject_cast<QDockWidget *>(watched) || watched == libraryPanel)))
    {
        if (!arrangePending) {
            arrangePending = true;
            QTimer::singleShot(0, this, [this] {
                // Raising overlays sends more ZOrderChange events synchronously.
                arrangePanels();
                arrangePending = false;
            });
        }
    }
    return QMainWindow::eventFilter(watched, event);
}

void Editor::resizeEvent(QResizeEvent *event) {
    QMainWindow::resizeEvent(event);
    arrangePanels();
}

void Editor::addSelectionMenus(QMenu *editMenu, QMenu *selectMenu) {
    auto *arrangeMenu = editMenu->addMenu("Arrange");
    visibilityMenu = editMenu->addMenu("Visibility");
    selectMenu->addSeparator();
    for (auto *menu : {arrangeMenu, visibilityMenu}) {
        selectMenu->addMenu(menu);
        meshCommands << menu->menuAction();
    }
    using C = arrangement::Command;
    auto add = [&](QString label, C command) {
        return arrangeMenu->addAction(label, this, [this, command] { arrange(command); });
    };
    alignActions={add("Align X to Active", C::AlignX),add("Align Y to Active", C::AlignY),
                  add("Align Z to Active", C::AlignZ)};
    arrangeMenu->addSeparator();
    distributeActions={add("Distribute along X", C::DistributeX),add("Distribute along Y", C::DistributeY),
                       add("Distribute along Z", C::DistributeZ)};
    arrangeMenu->addSeparator();
    groupTransform=add("Transform Group…", C::Transform);
    connect(arrangeMenu,&QMenu::aboutToShow,this,&Editor::updateArrangeActions);

    auto visibility = [&](QString label, Visibility command) {
        visibilityActions[command]=visibilityMenu->addAction(label,this,[this,command]{setVisibility(command);});
    };
    connect(visibilityMenu,&QMenu::aboutToShow,this,&Editor::updateVisibilityActions);
    visibility("Hide Selection", Visibility::Hide);
    visibility("Isolate Selection", Visibility::Isolate);
    visibility("Show All", Visibility::ShowAll);
    visibilityMenu->addSeparator();
    visibility("Lock Selection", Visibility::Lock);
    visibility("Unlock All", Visibility::UnlockAll);
}

void Editor::updateArrangeActions() {
    const bool group=selection.size()>=2 && allFreeProps();
    groupTransform->setEnabled(group);
    for (auto *action:alignActions) action->setEnabled(group);
    for (auto *action:distributeActions) action->setEnabled(group && selection.size()>=3);
}

void Editor::updateVisibilityActions() {
    for (auto command:{Visibility::Hide,Visibility::Isolate,Visibility::Lock})
        visibilityActions.value(command)->setEnabled(!selection.isEmpty());
    visibilityActions.value(Visibility::ShowAll)->setEnabled(std::any_of(scene.objects.cbegin(),scene.objects.cend(),
        [](const Object &o){return o.editor->hidden;}));
    visibilityActions.value(Visibility::UnlockAll)->setEnabled(std::any_of(scene.objects.cbegin(),scene.objects.cend(),
        [](const Object &o){return o.editor->locked;}));
}

bool Editor::allFreeProps() const {
    return !selection.isEmpty() && std::all_of(selection.begin(), selection.end(), [this](int i) {
        const auto &obj = scene.objects.at(i);
        return !obj.placement && obj.selectable();
    });
}

QString Editor::applyArrangement(arrangement::Command command,QVector<Object> draft) {
    using C=arrangement::Command;
    const bool distribute=arrangement::distributes(command);
    for (int i : selection) if (draft.at(i).terrain && (draft.at(i).height<0 || draft.at(i).height>terrainBaseLimit)) {
        return "Terrain base height must stay between 0 and 16.";
    }
    const bool changed = std::any_of(selection.begin(), selection.end(), [&](int i) {
        const auto &a = scene.objects.at(i), &b = draft.at(i);
        return a.position != b.position || a.height != b.height || a.angle != b.angle ||
               a.rotationX != b.rotationX || a.rotationZ != b.rotationZ || a.scale != b.scale;
    });
    if (!changed) return {};
    beforeEdit(command == C::Transform ? "transform group" : distribute ? "distribute objects" : "align objects");
    const Scene old=scene;
    scene.objects = std::move(draft);
    showSelection(selected);
    if (scene.hasTerrain()) {
        resnap(old,selection);
        edit(true);
    } else for (auto *view : sceneViews) view->updateObjects(selection);
    layoutView->invalidateSurface();
    return {};
}

void Editor::arrange(arrangement::Command command) {
    using C = arrangement::Command;
    const bool distribute = arrangement::distributes(command);
    if (selection.size() < (distribute ? 3 : 2) || !allFreeProps()) return;
    auto apply=[this,command](auto draft) {
        auto error=applyArrangement(command,std::move(draft));
        if(!error.isEmpty()) statusBar()->showMessage(error,4000);
    };
    if (command == C::Transform) {
        auto &dialog=*new ToolForm(this);
        dialog.setWindowTitle("Transform Group");
        auto &form=*new QFormLayout(&dialog);
        form.addRow(new QLabel(QString("Rotate and resize %1 props around their average position.").arg(selection.size())));
        const bool canTilt = std::all_of(selection.begin(), selection.end(), [this](int i) {
            return !scene.objects.at(i).terrain && library.constFind(scene.objects.at(i).asset)->billboard.isEmpty();
        });
        auto angleField = [&](const QString &label, bool enabled) {
            auto *box = field(-360, 360, 15);
            box->setSuffix("°");
            box->setEnabled(enabled);
            form.addRow(label, box);
            return box;
        };
        auto *pitch = angleField("Rotation X", canTilt);
        auto *yaw = angleField("Rotation Y", true);
        auto *roll = angleField("Rotation Z", canTilt);
        if (!canTilt) form.addRow(new QLabel("Groups with billboards can rotate only around Y."));
        auto *factor = field(.01, 80., .1);
        factor->setValue(1.);
        form.addRow("Scale factor", factor);
        auto &buttons=dialog.control<QDialogButtonBox>(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
        form.addRow(&buttons);
        connect(&buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
        connect(&buttons, &QDialogButtonBox::accepted, &dialog, [=,&dialog,group=selection,original=serialize(scene,library)] {
            if(selection!=group || original!=serialize(scene,library) || !allFreeProps()) {
                statusBar()->showMessage("Scene or selection changed. Reopen Transform Group.",5000);
                return;
            }
            auto draft = scene.objects;
            const auto error = arrangement::transform(draft, selection, pitch->value(), yaw->value(),
                                                      roll->value(), factor->value());
            if (!error.isEmpty()) QMessageBox::information(&dialog, dialog.windowTitle(), error);
            else {dialog.accept();apply(std::move(draft));}
        });
        dialog.present();
    } else {
        auto draft=scene.objects;
        arrangement::lineUp(draft, selection.values(), selected, command);
        apply(std::move(draft));
    }

}

void Editor::setVisibility(Visibility command) {
    if (selection.isEmpty() && command != Visibility::ShowAll && command != Visibility::UnlockAll) return;
    layoutView->cancelDrag();
    for (int i = 0; i < scene.objects.size(); ++i) {
        auto &state = *scene.objects.at(i).editor;
        switch (command) {
        case Visibility::Hide: if (selection.contains(i)) state.hidden = true; break;
        case Visibility::Isolate: state.hidden = !selection.contains(i); break;
        case Visibility::ShowAll: state.hidden = false; break;
        case Visibility::Lock: if (selection.contains(i)) state.locked = true; break;
        case Visibility::UnlockAll: state.locked = false; break;
        }
    }
    layoutView->invalidateSurface();
    for (auto *view : sceneViews) {
        view->syncVisibility();
        view->refreshFrame();
    }
    refreshList(selection);
    if(explorer->isVisible())explorer->refreshLevel(scene,library);
}

void Editor::setupSelection(SelectionView *view) {
    view->installEventFilter(this);
    view->editingScene=[this]{return !stop->isEnabled();};
    view->selectionHint=[this](int index)->QString{
        if(index < -1 || index>=scene.objects.size())return {};
        auto *item=list->item(index+1);
        return item?item->text():QString();
    };
    view->addAction(deleteAction);
    view->setAcceptDrops(true);
    view->snapPlacement=[this](QPointF p){return placementXZ(p);};
    view->placementIssue=[this](const QString &key)->QString {
        if(stop->isEnabled() || projectPlayer || scene.tiles)return "Place assets in a 3D level in Edit mode";
        if(!library.contains(key) || key=="terrain" || assets->removed.contains(key))return "Choose an available library asset";
        if(scene.objects.size()>=objectLimit)return "Scene object limit reached";
        if(library.constFind(key)->terrain && (scene.arena || scene.tiles))return "Place terrain in a 3D room";
        if(scene.arena && key=="humanoid" && std::count_if(scene.objects.cbegin(),scene.objects.cend(),
            [](const Object &o){return o.asset=="humanoid";})>=5)return "Arena limit · five opponents";
        return {};
    };
    view->place = [this](const QString &key, QVector3D point) { return placeAsset(key, point); };
    view->duplicate = [this] { return duplicateSelection(true); };
    view->editingGesture = [this, view](bool active) {
        if (active || gestureView == view) {
            dragSurfaces.clear();
            gestureView = active ? view : nullptr;
            if(gestureEdit)history.push(gestureEdit.release());
            // Opening a dock during mouse-down changes the projection used by the drag.
            if (active) graphAfterGesture = false;
            else if (std::exchange(graphAfterGesture,false)) revealSelectionGraph();
        }
    };
    view->selectRegion = [this](const QSet<int> &hits, SelectOperation op) { changeSelection(hits, op); };
}

void Editor::setupPreview(Preview *view) {
    view->setShading(editShading);
    setupSelection(view);
    auto *frame = new QShortcut(QKeySequence(Qt::Key_F), view);
    frame->setContext(Qt::WidgetShortcut);
    connect(frame, &QShortcut::activated, view, &Preview::frameSelection);
    view->select = layoutView->select;
    view->pickRuleTarget = [this](int i){return nodeEditor && nodeEditor->pickTarget(i);};
    view->moveStart = layoutView->move;
    view->assetMenu = [this,view](int index,QPoint global) { showPie(index,global,view); };
    view->gizmo.apply = layoutView->gizmo.apply;
    view->moveObject = [this](int index, QPointF p, double h) { moveSelection(index, p, h); };
}

void Editor::openPlayWindow() {
    if (kingWorkspace) { king::playProject(this,project,scene.adventure,true); return; }
    if (!stop->isEnabled() && !applyNodes(false,"Play in Separate Window")) return;
    if (tileWorkspace) { tileWorkspace->separatePlay(); return; }
    if (playWindow) {
        if (playWindow->isMinimized()) playWindow->showNormal();
        playWindow->raise();
        playWindow->activateWindow();
        windowView->setFocus();
        return;
    }
    playWindow = new QDialog(this, Qt::Window);
    playWindow->setWindowTitle("Play — Pico Scene Studio");
    playWindow->resize(640, 690);
    auto *column = new QVBoxLayout(playWindow);
    windowView = new Preview(scene, library);
    windowView->debugger=&debugger;
    windowView->setAccessibleName("Game view");
    column->addWidget(windowView, 1);
    auto *controls = new QHBoxLayout;
    windowPause = new QPushButton("Pause");
    auto *end = new QPushButton("Stop");
    windowPause->setAutoDefault(false);
    end->setAutoDefault(false);
    controls->addStretch();
    controls->addWidget(windowPause);
    controls->addWidget(end);
    column->addLayout(controls);
    setupPreview(windowView);
    windowView->setSelectTool(preview->selectTool());
    windowView->gizmo.setTool(preview->gizmo.currentTool());
    windowView->gizmo.angleStep = preview->gizmo.angleStep;
    windowView->resetScene();
    pickedInPlayWindow = false;
    playRecovery = nullptr;
    connect(&history, &QUndoStack::indexChanged, windowView, [this] { playRecovery = nullptr; });
    windowView->setSelected(-2, {});
    windowView->select = [this](int index) {
        if (pickedInPlayWindow && selection.contains(index)) showSelection(index);
        else select(index);
        pickedInPlayWindow = index >= 0;
        windowView->setSelected(selected, selection);
    };
    windowView->selectRegion = [this](const QSet<int> &hits, SelectOperation operation) {
        if (!pickedInPlayWindow && operation == SelectOperation::Subtract) return;
        changeSelection(hits, pickedInPlayWindow ? operation : SelectOperation::Replace);
        pickedInPlayWindow = !selection.isEmpty();
        windowView->setSelected(selected, selection);
    };
    sceneViews.append(windowView);
    connect(windowPause, &QPushButton::clicked, togglePlayAction, &QAction::trigger);
    playWindow->addActions({togglePlayAction, toggleSelection});
    windowView->removeAction(deleteAction);
    for (QAction *command : {deleteAction, duplicateAction, undo, redo}) {
        auto *shortcut = new QShortcut(windowView);
        shortcut->setKeys(command->shortcuts());
        shortcut->setContext(Qt::WidgetShortcut);
        connect(shortcut, &QShortcut::activated, windowView, [this, command] {
            if ((!pickedInPlayWindow && playRecovery != command) || windowView->visiting() || !command->isEnabled())
                return;
            const int prior = history.index();
            command->trigger();
            // The deleted object can no longer be selected. Keep its immediate Undo/Redo available.
            if (prior != history.index()) playRecovery = command == undo ? redo : undo;
        });
    }
    connect(end, &QPushButton::clicked, playWindow, &QDialog::reject);
    connect(playWindow, &QDialog::finished, this, [this] { changeMode(Preview::Editing); });
    connect(new QShortcut(QKeySequence(Qt::Key_Escape), playWindow), &QShortcut::activated,
            playWindow, &QDialog::reject);
    windowView->changed = preview->changed;
    changeMode(Preview::Playing);
    if (windowView && windowView->isPlaying()) {
        playWindow->show();
        playWindow->activateWindow();
        windowView->setFocus();
    }
}

void Editor::releasePlayWindow() {
    if (!playWindow) return;
    sceneViews.removeOne(windowView);
    if (gestureView == windowView) {gestureView = nullptr; dragSurfaces.clear();}
    windowView->endSession();
    playWindow->hide();
    playWindow->deleteLater();
    playWindow = nullptr;
    windowView = nullptr;
    windowPause = nullptr;
}

void Editor::openAsset(QString key, int instance, AssetTool tool) {
    if (tool==AssetTool::UV && (!library.contains(key)||library.value(key).terrain||!library.value(key).billboard.isEmpty()))return;
    if (tileWorkspace || !applyNodes()) return;
    if (playView()->isPlaying() || playView()->isPaused()) changeMode(Preview::Editing);
    if (instance >= scene.objects.size()) {
        statusBar()->showMessage("The selected object no longer exists.", 5000);
        return;
    }
    if (instance >= 0 && scene.arena && key == "humanoid") instance = -1;
    if (key=="terrain" || library.value(key).terrain) {
        if (scene.arena || tool==AssetTool::Blender) return;
        if (instance<0) {
            if (!placeAsset(key,libraryTarget.value_or(QVector3D()))) return;
            instance=selected;
        }
        select(instance);
        showTerrain();
        return;
    }
    author::Workspace workspace(this, library, key, instance);
    if (instance >= 0) {
        workspace.targetCurrent = [this, key, instance, original=project, id=scene.objects.at(instance).id] {
            const int row = scene.objectIndex(id);
            return project == original && row == instance && scene.objects.at(row).asset == key &&
                   !scene.objects.at(row).placement && scene.objects.at(row).selectable();
        };
    }
    workspace.session = &generatorSession;
    const auto target = instance>=0 ? scene.objects.at(instance).id : QUuid{};
    workspace.validateAssignment = [this,key,target,stamp=revision](bool all,bool billboard) -> QString {
        if (stamp!=revision) return "The scene changed. Save as a new asset or reopen the original object.";
        QList<int> rows;
        return modelTargets(key,target,all,billboard,rows);
    };
    if (!kingWorkspace && !scene.tiles && scene.adventure.isEmpty()) {
        workspace.placeGenerated = [this, &workspace, original=project, stamp=revision](const Asset &asset, bool drag) {
            if (project != original || stamp != revision || tileWorkspace || kingWorkspace ||
                scene.objects.size() >= objectLimit || assets->removed.contains(asset.key())) return false;
            const auto key = asset.key();
            const bool added = !library.contains(key);
            if (added) library.insert(key, asset);
            bool placed = false;
            if (drag) {
                auto *operation = new QDrag(this);
                auto *data = new QMimeData;
                data->setData(sceneAssetMime, key.toUtf8());
                data->setImageData(AssetList::render(asset));
                operation->setMimeData(data);
                const auto before = scene.objects.size();
                workspace.hide();
                assets->previewDrag(key);
                operation->exec(Qt::CopyAction);
                assets->previewDrag({});
                placed = scene.objects.size() > before && scene.objects.last().asset == key;
                if (!placed) {
                    workspace.show();
                    workspace.raise();
                }
            } else {
                placed = placeAsset(key, libraryTarget.value_or(QVector3D()));
            }
            if (!placed && added) library.remove(key);
            return placed;
        };
    }
    if (tool == AssetTool::UV) QTimer::singleShot(0, &workspace, &author::Workspace::openUV);
    if (tool == AssetTool::Generate) QTimer::singleShot(0, &workspace, &author::Workspace::startGenerator);
    if (tool == AssetTool::Blender) QTimer::singleShot(0, &workspace, &author::Workspace::editInBlender);
    const auto saved = workspace.run(library);
    arrangePanels();
    if (saved.isEmpty()) {
        refreshAssets();
        return;
    }
    storeModels(workspace.companionKey.isEmpty()?QStringList{saved}:QStringList{saved,workspace.companionKey});
    refreshAssets(saved);
    if (workspace.scope == author::LibraryOnly || instance < 0 || saved == key) {
        if (libraryPanel->isHidden()) openLibrary();
        else libraryPanel->open();
        return;
    }
    if (!workspace.targetCurrent()) {
        statusBar()->showMessage("Saved to library only. The original object changed.", 6000);
        return;
    }
    QList<int> rows;
    auto issue=modelTargets(key,target,workspace.scope==author::All,!library.value(saved).billboard.isEmpty(),rows);
    if (!issue.isEmpty()) { statusBar()->showMessage("Saved to library only. "+issue,6000); return; }
    assignModel(saved,rows);
}

QString Editor::modelTargets(const QString &key, QUuid target, bool all, bool billboard, QList<int> &rows) const {
    int index=scene.objectIndex(target);
    if (index<0 || scene.objects[index].asset!=key || scene.objects[index].placement ||
        !scene.objects[index].selectable() || (scene.arena && key=="humanoid"))
        return "Choose an unlocked instance of this model.";
    for (int i=0;i<scene.objects.size();++i) {
        const auto &o=scene.objects.at(i);
        if ((!all && i!=index) || o.placement || o.editor->locked || o.asset!=key) continue;
        if (billboard && (o.rotationX || o.rotationZ)) return "Clear pitch and roll before assigning a billboard.";
        rows << i;
    }
    return {};
}

void Editor::assignModel(const QString &saved,const QList<int> &rows) {
    beforeEdit("edit asset");
    for (int i:rows) scene.objects[i].asset=saved;
    refreshList(selection);
    edit(true);
}

void Editor::storeModels(const QStringList &keys) {
    if (project_assets::projectId(project).isEmpty()) return;
    project_assets::Store store(QFileInfo(project).absoluteDir());
    for (const auto &key:keys) {
        const auto error=store.addModel(library.value(key));
        if (!error.isEmpty()) {QMessageBox::warning(this,"Project Assets",error);return;}
    }
}

void Editor::importFiles(const QStringList &files) {
    if (files.isEmpty())
        return;
    QStringList errors, warnings;
    const auto keys = importAssets(files, library, errors, &warnings);
    qInfo() << "Asset import:" << files.size() << "files," << keys.size() << "assets,"
            << errors.size() << "errors," << warnings.size() << "warnings";
    if (!keys.isEmpty()) {
        storeModels(keys);
        refreshAssets(keys.first());
        statusBar()->showMessage(QString("%1 asset(s) available in the library").arg(keys.size()), 4000);
    }
    errors.append(warnings);
    if (!errors.isEmpty())
        QMessageBox::warning(this, "Asset import", errors.join("\n"));
}
void Editor::changeView(int i) {
    const bool enteringSplit = i == 2 && (mapDock->isHidden() || previewDock->isHidden() || quad->isChecked());
    quad->setChecked(i==3);
    if (i != 3) mapDock->setVisible(i == 1 || i == 2);
    previewDock->setVisible(i!=1);
    if (enteringSplit && !initializedSplit && !mapDock->isFloating() && !previewDock->isFloating()) {
        initializedSplit = true;
        const int half = (mapDock->width() + previewDock->width()) / 2;
        resizeDocks({mapDock, previewDock}, {half, half}, Qt::Horizontal);
    }
    (i==1 ? static_cast<QWidget*>(layoutView) : static_cast<QWidget*>(preview))->setFocus();
    syncViewChoice();
}

void Editor::syncViewChoice() {
    const bool map = !mapDock->isHidden(), mesh = !previewDock->isHidden();
    int index = -1;
    if (mesh) index = quad->isChecked() ? 3 : (map ? 2 : 0);
    else if (map) index = 1;
    const QSignalBlocker guard(viewChoice);
    viewChoice->setCurrentIndex(index);
}

QToolButton *Editor::makeContextTool(QWidget *view) {
    auto *button=new QToolButton(view);
    button->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    button->setObjectName("CanvasContext");
    button->setToolTip("Edit exact values, properties and events for the selection");
    connect(button,&QToolButton::clicked,this,[this,button] {
        QMenu menu(button);
        if (layoutView->selectTool() != SelectTool::Pointer) {
            menu.addAction("Return to " + lastTransformTool->text(), lastTransformTool, &QPushButton::click);
            menu.exec(button->mapToGlobal(QPoint(0,button->height())));
            return;
        }
        if (selected < -1) return;
        const bool grid=selected>=0 && scene.objects[selected].placement.has_value();
        if (grid) menu.addAction(editGrid);
        else {
            auto *panel = new QWidget;
            auto *form = new QFormLayout(panel);
            const auto tool=preview->gizmo.currentTool();
            const auto fields=tool==TransformTool::Move || (selected<0 && tool!=TransformTool::Rotate)
                ? std::array<QDoubleSpinBox*,3>{x,y,z}
                : tool==TransformTool::Rotate ? std::array<QDoubleSpinBox*,3>{rotationX,angle,rotationZ} : scale;
            for (int i=0;i<3;++i) {
                auto *source=fields[i];
                if (selected==-1 && tool==TransformTool::Rotate && source!=angle) continue;
                auto *input=field(source->minimum(),source->maximum(),source->singleStep());
                input->setValue(source->value()); input->setEnabled(source->isEnabled());
                form->addRow(source==angle ? "Rotation Y" : QStringLiteral("XYZ").mid(i,1),input);
                connect(input,&QDoubleSpinBox::valueChanged,source,&QDoubleSpinBox::setValue);
            }
            auto *values=new QWidgetAction(&menu);
            values->setDefaultWidget(panel); menu.addAction(values);
            if (objectNodes->isEnabled()) {
                menu.addAction("Nodes",this,&Editor::openNodes);
            }
        }
        menu.addAction("Show Object Properties",this,[this]{ inspectorPanel->open(); });
        menu.exec(button->mapToGlobal(QPoint(0,button->height())));
    });
    return button;
}

void Editor::updateContextTools() {
    for (auto *button : {contextMap, context3D}) {
        const bool selecting = layoutView->selectTool() != SelectTool::Pointer;
        button->setVisible((selecting || selected >= -1) && (button != context3D || !preview->isPlaying()));
        if (selecting) {
            button->setIcon(viewportIcon(lastSelectionTool->text()=="Box Select"?ViewportIcon::Box:ViewportIcon::Lasso));
            button->setText(lastSelectionTool->text() + (selection.isEmpty() ? QString() :
                            QString("  ·  %1 selected").arg(selection.size())));
            button->setToolTip(lastSelectionTool->toolTip());
            continue;
        }
        button->setIcon(lastTransformTool->icon());
        button->setToolTip("Edit exact values, properties and events for the selection");
        if (selected < -1) continue;
        QString tool = preview->gizmo.currentTool()==TransformTool::Rotate ? "Rotate" : "Position", item = "Player start";
        if (selected >= 0) {
            const auto &active = scene.objects[selected];
            tool = active.placement ? "Placement" : lastTransformTool->text();
            item = active.instanceName.isEmpty()?library.constFind(active.asset)->name:active.instanceName;
            if (selection.size() > 1 && !active.placement && preview->gizmo.currentTool() == TransformTool::Move)
                item = QString("%1 selected").arg(selection.size());
        }
        button->setText(tool + "  ·  " + button->fontMetrics().elidedText(item, Qt::ElideRight, 140) + "  ▾");
    }
}

void Editor::showPie(int index, QPoint global, SelectionView *view) {
    auto *camera = dynamic_cast<Preview *>(view);
    if (camera && camera->visiting()) return;

    using C = PieCommand;
    QMenu commands;
    QHash<C, QAction *> actions;
    // Both views report -1 for Player start and -2 for empty space.
    if (index>=-1) {
        if (view==windowView) windowView->select(index);
        else if (selection.contains(index)) showSelection(index);
        else select(index);
    }
    const auto context = index==-2 ? PieContext::Canvas : index==-1 ? PieContext::Start :
        selection.size()>1 ? PieContext::Multiple :
        scene.objects[index].placement ? PieContext::Placement : PieContext::Object;
    const bool canFrame = !camera || !camera->isPlaying();
    auto *frame = commands.addAction("Frame", view, [this,camera] {
        if (camera) camera->frameSelection();
        else layoutView->frameSelection();
    });
    frame->setEnabled(canFrame && (camera ? camera->hasFrameSelection() : selected != -2));
    actions[C::Frame] = frame;
    if (context!=PieContext::Canvas) {
        actions[C::Properties] = commands.addAction("Properties", propertiesPanel, &ObjectInspector::openFromPie);
        const std::array tools{C::Move, C::Rotate, C::Scale};
        for (size_t i = 0; i < tools.size(); ++i) {
            auto *button = gizmoButtons.at(i);
            actions[tools[i]] = commands.addAction(button->text(), view, [view,button] {
                button->click();
                view->setFocus();
            });
        }
    }
    if (context==PieContext::Start) {
        actions[C::ResetDirection]=commands.addAction("Reset Direction",this,[this]{angle->setValue(0);});
    } else if (index>=0) {
        actions[C::Duplicate] = duplicateAction;
        updateVisibilityActions();
        actions[C::Hide]=visibilityActions.value(Visibility::Hide);
        actions[C::Lock]=visibilityActions.value(Visibility::Lock);
        actions[C::Isolate]=visibilityActions.value(Visibility::Isolate);
        if (context==PieContext::Multiple) {
            updateArrangeActions();
            actions[C::Move]->setEnabled(!scene.objects[index].placement);
            actions[C::TransformGroup]=groupTransform;
            auto axes=[&](C cmd,const QList<QAction *> &choices) {
                actions[cmd]=commands.addAction(cmd==C::Align?"Align":"Distribute",this,[this,global,choices]{
                    QMenu menu(this);
                    menu.addActions(choices);
                    menu.exec(global);
                });
                actions[cmd]->setEnabled(choices.first()->isEnabled());
            };
            axes(C::Align,alignActions);
            axes(C::Distribute,distributeActions);
        } else if (context == PieContext::Placement) {
            actions[C::Placement] = editGrid;
        } else {
            actions[C::Nodes] = commands.addAction("Nodes", this, &Editor::openNodes);
            actions[C::EditAsset] = commands.addAction(scene.objects[index].terrain ? "Terrain Editor…" : "Edit Asset…", this, [this,index] {
                openAsset(scene.objects[index].asset, index);
            });
            actions[C::Nodes]->setEnabled(objectNodes->isEnabled());
            actions[C::Nodes]->setStatusTip(objectNodes->toolTip());
            actions[C::ResetRotation] = commands.addAction("Reset rotation", this, [this] { resetTransform(ResetPart::Rotation); });
        }
        actions[C::Remove] = deleteAction;
        actions[C::More] = commands.addAction("More…", this, [this,index,global] { showAssetMenu(index,global); });
    } else {
        // Resolve the original click before the wheel opens or a dock resizes the view.
        const auto ground = view->groundAt(view->mapFromGlobal(global));
        actions[C::AddAsset] = commands.addAction("Add Asset", this, [this, ground] {
            openLibrary(ground);
        });
        actions[C::FrameScene] = commands.addAction("Frame Scene", view, [this,camera] {
            if (camera) camera->frameScene();
            else layoutView->frameContents();
        });
        actions[C::FrameScene]->setEnabled(canFrame);
        actions[C::Quad] = quad;
        actions[C::More] = commands.addAction("More…", this, [this,frame,global] {
            QMenu menu(this);
            menu.addAction(libraryPanel->toggleAction());
            menu.addAction(frame);
            menu.addMenu(visibilityMenu);
            menu.addAction(quad);
            menu.exec(global);
        });
        actions[C::Select] = commands.addAction(lastSelectionTool->text(), lastSelectionTool, &QPushButton::click);
        actions[C::SceneNodes]=commands.addAction("Scene Nodes",this,[this]{
            nodeEditor->showSceneRules();
            nodePanel->open();
            nodeEditor->setFocus();
        });
        actions[C::View]=commands.addAction("View",this,[this,global]{
            QMenu menu(this);
            for (int i=0;i<viewChoice->count();++i) {
                auto *action=menu.addAction(viewChoice->itemText(i),this,[this,i]{changeView(i);});
                action->setCheckable(true);
                action->setChecked(i==viewChoice->currentIndex());
            }
            menu.exec(global);
        });
        updateVisibilityActions();
        actions[C::ShowAll]=visibilityActions.value(Visibility::ShowAll);
        actions[C::UnlockAll]=visibilityActions.value(Visibility::UnlockAll);
    }
    showPieMenu(view, global, context, actions, index >= 0 ? selection.size() : 1);
}

void Editor::showAssetMenu(int index, QPoint global) {
    if (selection.contains(index)) showSelection(index);
    else select(index);
    QMenu menu(this);
    if (selection.size() > 1) {
        auto *duplicate = menu.addAction(QString("Duplicate %1 objects").arg(selection.size()), duplicateAction, &QAction::trigger);
        duplicate->setEnabled(duplicateAction->isEnabled());
        menu.addMenu(visibilityMenu);
        menu.addAction(remove->text(), remove, &QPushButton::click);
        menu.exec(global);
        return;
    }
    if (scene.objects[index].placement) {
        menu.addAction(editGrid);
        menu.addAction("Remove", remove, &QPushButton::click);
        menu.exec(global);
        return;
    }
    auto *transform = menu.addAction("Edit transform…");
    const bool terrain=bool(scene.objects[index].terrain);
    menu.addAction(terrain ? "Terrain Editor…" : "Edit Asset…",this,[this,index]{openAsset(scene.objects[index].asset,index);});
    if(!terrain && library.value(scene.objects[index].asset).billboard.isEmpty())
        menu.addAction("Edit UVs…",this,[this,index]{openAsset(scene.objects[index].asset,index,AssetTool::UV);});
    if(!terrain && library.value(scene.objects[index].asset).billboard.isEmpty())
        menu.addAction("Create 2D animation…",this,[this,key=scene.objects[index].asset]{sprites::start(this,library,{},key);});
    if (terrain) menu.addAction("Save Terrain to Library…",terrainPanel,&TerrainPanel::promptSave);
    menu.addAction("Nodes",this,&Editor::openNodes)->setEnabled(objectNodes->isEnabled());
    menu.addMenu(resetMenu);
    menu.addMenu(visibilityMenu);
    auto *replace = menu.addMenu("Replace sprite");
    replace->menuAction()->setVisible(!terrain);
    for (const QString &asset : library.keys()) {
        if (terrain || asset=="terrain" || library.constFind(asset)->terrain || assets->removed.contains(asset)) continue;
        auto *action = replace->addAction(library.constFind(asset)->name);
        action->setData(asset);
        action->setCheckable(true);
        action->setChecked(asset == scene.objects[index].asset);
    }
    menu.addSeparator();
    menu.addAction(duplicateAction);
    auto *erase = menu.addAction("Remove");
    auto *choice = menu.exec(global);
    if (!choice)
        return;
    if (choice == transform) {
        editTransform(index);
    } else if (choice == erase) {
        remove->click();
    } else if (choice->data().isValid() &&
               choice->data().toString() != scene.objects[index].asset) {
        if (choice->data().toString()=="humanoid" && !canAddRivals(1)) return;
        beforeEdit("replace asset");
        scene.objects[index].asset = choice->data().toString();
        refreshList();
        edit(true);
    }
}
static void followGround(Object &o, const Scene &old, const Scene &room, QPointF previous) {
    if (!o.terrain && !o.placement && !o.editor->locked && std::abs(o.height-old.ground(previous))<.001)
        o.height=room.ground(o.position);
}

static QString prepareTerrain(const Scene &room,int index,Terrain &next,bool stroke) {
    if (index<0) {
        gradeCity(next,Object{"terrain"},room.objects);
        return {};
    }
    const auto &obj=room.objects.at(index);
    gradeCity(next,obj,room.objects,stroke ? obj.terrain.get() : nullptr);
    if (stroke && next.heights==obj.terrain->heights && next.paint==obj.terrain->paint)
        return "No samples changed. Roads and lots protect these samples.";
    return {};
}

// Only cells incident to an edited sample can change a prop's height.
static QRectF strokeBounds(const Object &surface,const Terrain &next) {
    const auto &old=*surface.terrain;
    int x0=next.cells,x1=0,z0=next.cells,z1=0;
    for (int j=1;j<next.cells;++j) for (int i=1;i<next.cells;++i) {
        const int k=next.index(i,j);
        if (next.heights[k]==old.heights[k]) continue;
        x0=qMin(x0,i-1); x1=qMax(x1,i+1);
        z0=qMin(z0,j-1); z1=qMax(z1,j+1);
    }
    const double dx=double(next.width)/next.cells,dz=double(next.depth)/next.cells;
    return surface.terrainTransform().mapRect(QRectF(x0*dx-next.width*.5,z0*dz-next.depth*.5,
                                                      (x1-x0)*dx,(z1-z0)*dz));
}

static void snapGrounded(const Scene &previous,Scene &room,const QSet<int> &skip={},
                         const QRectF &bounds={},QSet<int> *moved=nullptr) {
    const TerrainSampler before(previous), after(room);
    for (int i=0;i<room.objects.size();++i) {
        const auto &o=room.objects.at(i);
        if (o.terrain || o.placement || o.editor->locked || skip.contains(i)) continue;
        if (!bounds.isEmpty() && !bounds.contains(o.position)) continue;
        if (std::abs(o.height-before.ground(o.position))<.001) {
            const double height=after.ground(o.position);
            if (o.height!=height) {
                room.objects[i].height=height;
                if (moved) moved->insert(i);
            }
        }
    }
}

void Editor::resnap(const Scene &previous, const QSet<int> &skip) {
    // Regrade only a new or transformed surface. Each step of a drag uses
    // the original surface so roads crossed en route do not leave trenches.
    if (std::any_of(scene.objects.cbegin(),scene.objects.cend(),[](const Object &o){return bool(o.placement);})) {
        for (int i=0;i<scene.objects.size();++i) {
            const auto &o=scene.objects.at(i);
            if (!o.terrain || o.editor->locked) continue;
            const int prior=i<previous.objects.size() && previous.objects.at(i).id==o.id ? i : previous.objectIndex(o.id);
            if (prior>=0) {
                const auto &old=previous.objects.at(prior);
                if (old.position==o.position && old.angle==o.angle && old.scale==o.scale && old.height==o.height) continue;
            }
            auto source=o.terrain;
            if (gestureView && gestureEdit) {
                if (!dragSurfaces.contains(o.id)) dragSurfaces.insert(o.id,source);
                source=dragSurfaces.value(o.id);
            }
            Terrain next=*source;
            if (gradeCity(next,o,scene.objects)) source=std::make_shared<Terrain>(std::move(next));
            if (o.terrain!=source) scene.objects[i].terrain=source;
        }
    }
    snapGrounded(previous,scene,skip);
}

void Editor::showTerrain() {
    terrainPanel->sync(selected);
    terrainPanel->show();
    terrainPanel->raise();
    if (!dock_groups::groupOf(terrainPanel) && !terrainPanel->isFloating()) resizeDocks({terrainPanel},{300},Qt::Horizontal);
}

void Editor::setupTerrain() {
    terrainPanel = new TerrainPanel(this,scene,library);
    splitDockWidget(previewDock,terrainPanel,Qt::Horizontal);
    terrainPanel->setAllowedAreas(Qt::LeftDockWidgetArea | Qt::RightDockWidgetArea);
    dock_groups::install(this,terrainPanel);
    terrainPanel->hide();
    terrainPanel->watch(layoutView);
    for (auto *view : sceneViews) terrainPanel->watch(view);
    terrainPanel->select = [this](int i) { select(i); };
    terrainPanel->saveAsset = [this](QString name)->QString {
        const int i=terrainPanel->current();
        if (i<0) return "Choose an editable terrain.";
        QString key;
        auto issue=saveTerrain(i,name,key);
        if(!issue.isEmpty()) return issue;
        libraryPanel->open();
        statusBar()->showMessage("Saved a reusable terrain. Placed copies can be sculpted independently.",5000);
        return {};
    };
    terrainPanel->add = [this](Terrain next) {
        if (scene.arena || scene.tiles || scene.objects.size()>=objectLimit) {
            statusBar()->showMessage("Choose a 3D room with room for another object.",4000);
            return;
        }
        prepareTerrain(scene,-1,next,false);
        addTerrain(std::move(next));
    };
    terrainPanel->replace = [this](Terrain next,bool stroke,bool frame) {
        const int index=terrainPanel->current();
        if (index<0) return;
        if (!next.active()) {
            select(index);
            remove->click();
            return;
        }
        const auto issue=prepareTerrain(scene,index,next,stroke);
        if (!issue.isEmpty()) {
            statusBar()->showMessage(issue,4000);
            return;
        }
        replaceTerrain(index,std::move(next),stroke,frame,stroke);
    };
    terrainPanel->snap = [this](bool align) {
        QSet<int> props;
        for (int i : selection) {
            const auto &obj=scene.objects.at(i);
            if (!obj.terrain && !obj.placement && obj.selectable()) props.insert(i);
        }
        QJsonArray result;
        auto issue=snapTerrain(props,align,false,result);
        if (!issue.isEmpty()) statusBar()->showMessage(issue,4000);
    };
    terrainPanel->bake = [this](int col,int row,QString name) {
        QString key;
        auto issue=bakeTerrain(terrainPanel->current(),col,row,name,false,key);
        if (issue.isEmpty()) {
            libraryPanel->open();
            statusBar()->showMessage("Saved a static terrain mesh. The walkable surface stays in the scene.",5000);
        }
        return issue;
    };
    terrainPanel->scatter = [this](bool category,int seed,int count,double low,double high,double slope) {
        const int index=terrainPanel->current();
        if (index<0) return;
        QJsonObject report;
        auto issue=scatterTerrain(index,assets->currentKey(),category,seed,count,low,high,slope,false,report);
        statusBar()->showMessage(issue.isEmpty()?report["summary"].toString():issue,14000);
    };
}

void Editor::addTerrain(Terrain next) {
    const Scene previous=scene;
    beforeEdit("generate terrain");
    Object object{"terrain"};
    object.terrain=std::make_shared<Terrain>(std::move(next));
    selected=scene.objects.size();
    scene.objects.append(object);
    snapGrounded(previous,scene);
    refreshList();
    edit(true);
    layoutView->frameContents();
    for (auto *view : sceneViews) if (view->isVisible()) view->frameScene();
}

QString Editor::snapTerrain(const QSet<int> &props,bool align,bool preview,QJsonArray &result) {
    if (props.isEmpty() || !scene.hasTerrain()) return "Choose terrain and one or more unlocked free props.";
    const TerrainSampler ground(scene);
    auto draft=scene.objects;
    QSet<int> changed;
    auto indices=props.values();
    std::sort(indices.begin(),indices.end());
    for (int i : indices) {
        if (i<0 || i>=draft.size()) return "Unknown prop ID.";
        auto &obj=draft[i];
        if (!obj.selectable() || obj.terrain || obj.placement) return "Choose unlocked free props.";
        obj.height=ground.ground(obj.position);
        if (align && library.constFind(obj.asset)->billboard.isEmpty()) {
            const auto tilt=QQuaternion::rotationTo({0,1,0},ground.normal(obj.position));
            obj.setOrientation(tilt*QQuaternion::fromAxisAndAngle(0,1,0,-obj.angle));
        }
        const auto &old=scene.objects.at(i);
        if (old.height!=obj.height || old.angle!=obj.angle || old.rotationX!=obj.rotationX || old.rotationZ!=obj.rotationZ)
            changed.insert(i);
        result.append(QJsonObject{{"id",obj.id.toString(QUuid::WithoutBraces)},{"y",obj.height},
            {"yaw",obj.angle},{"pitch",obj.rotationX},{"roll",obj.rotationZ},{"changed",changed.contains(i)}});
    }
    if (!preview && !changed.isEmpty()) {
        beforeEdit(align ? "align to slope" : "snap to terrain");
        scene.objects=std::move(draft);
        showSelection(selected);
        layoutView->invalidateSurface();
        for (auto *view : sceneViews) view->updateObjects(changed);
    }
    return {};
}

QString Editor::bakeTerrain(int index,int col,int row,const QString &name,bool preview,QString &key) {
    if (index<0 || index>=scene.objects.size() || !scene.objects.at(index).selectable() || !scene.objects.at(index).terrain)
        return "Choose an editable terrain.";
    if (name.trimmed().isEmpty() || name.size()>255) return "Choose a name of 1–255 characters.";
    const auto &land=*scene.objects.at(index).terrain;
    const int across=land.cells/Terrain::chunkCells;
    if (!land.active() || col<0 || row<0 || col>=across || row>=across) return "Choose a column and row inside the terrain.";
    Asset section;
    section.faces=land.chunks[row*across+col];
    try {
        auto doc=author::Document::fromAsset(section);
        QVector3D center(((col+.5)/across-.5)*land.width,0,((row+.5)/across-.5)*land.depth);
        for (auto &face : doc.mesh) for (auto &v : face.v) v.p-=center;
        auto asset=doc.compile(name,false);
        key=asset.key();
        if (preview) return {};
        QString error;
        const bool fresh=!library.contains(key);
        if (!storeAsset(asset,library,error)) return error;
        if (fresh) assets->categories.assign(key,"Terrain");
        if (!project_assets::projectId(project).isEmpty()) {
            auto issue=project_assets::Store(QFileInfo(project).absoluteDir()).addModel(library.value(key));
            if (!issue.isEmpty()) return "Saved in the library only. "+issue;
        }
        refreshAssets(key);
        return {};
    } catch (const QString &error) { return error; }
}

void Editor::replaceTerrain(int index,Terrain next,bool stroke,bool frame,bool gesture) {
    const Scene previous=scene;
    const bool heightsChanged=next.heights!=scene.objects.at(index).terrain->heights;
    beforeEdit(stroke ? "sculpt terrain" : "regenerate terrain",gesture);
    scene.objects[index].terrain=std::make_shared<Terrain>(std::move(next));
    if (!stroke) {
        snapGrounded(previous,scene);
        selected=index;
        refreshList();
        edit(true);
    } else {
        QSet<int> moved{index};
        if (heightsChanged) {
            const auto bounds=strokeBounds(previous.objects.at(index),*scene.objects.at(index).terrain);
            snapGrounded(previous,scene,{},bounds,&moved);
        }
        if (!gesture && (selected!=index || selection.size()!=1)) select(index);
        layoutView->invalidateSurface();
        for (auto *view : sceneViews) view->updateObjects(moved);
    }
    if (frame) {
        layoutView->frameContents();
        for (auto *view : sceneViews) if (view->isVisible()) view->frameScene();
    }
}

QString Editor::saveTerrain(int i,const QString &name,QString &key) {
    if (name.trimmed().isEmpty() || name.size()>255) return "Choose a name of 1–255 characters.";
    Asset asset;
    asset.name=name;
    asset.terrain=scene.objects.at(i).terrain;
    key=asset.key();
    const bool fresh=!library.contains(key);
    QString error;
    if(!storeAsset(asset,library,error)) return error;
    if(fresh) assets->categories.assign(key,"Terrain");
    if(!project_assets::projectId(project).isEmpty()) {
        auto issue=project_assets::Store(QFileInfo(project).absoluteDir()).addModel(library.value(key));
        if(!issue.isEmpty()) return "Saved in the library only. "+issue;
    }
    if(scene.objects.at(i).asset!=key) {
        beforeEdit("save terrain instance");
        scene.objects[i].asset=key;
        scene.objects[i].terrain=library.value(key).terrain;
        refreshList(selection);
    }
    refreshAssets(key);
    return {};
}

QString Editor::scatterTerrain(int index,const QString &key,bool category,int seed,int count,double low,double high,
                               double slope,bool preview,QJsonObject &report) {
    const auto surface=scene.objects.at(index);
    const auto &land=*surface.terrain;
    QStringList pool;
    const auto group=assets->categories.get(key);
    for (auto it=library.cbegin();it!=library.cend();++it) {
        if (it.key()=="terrain" || it->terrain || assets->removed.contains(it.key()) || it->roadSurface() || it->blankBillboard) continue;
        if (category ? !group.isEmpty() && assets->categories.get(it.key())==group : it.key()==key)
            pool.append(it.key());
    }
    if (pool.isEmpty() || low>high) {
        return low>high ? "Min height exceeds Max height." : "Choose a library asset with a valid source category.";
    }
    Scene draft=scene;
    QRandomGenerator random(seed);
    // Repeating a seeded scatter after Undo should reproduce the same scene.
    // Reserve dangling links as well, so replacing a deleted prop cannot bind them.
    QSet<QUuid> reserved;
    for (const auto &obj:std::as_const(scene.objects)) {
        reserved.insert(obj.id);
        reserved.insert(obj.event.openTarget);
    }
    QSet<int> placed;
    int outside=0,water=0,elevation=0,steep=0,spawn=0,crowded=0;
    const double minUp=std::cos(qDegreesToRadians(slope));
    const TerrainSampler ground(scene);
    const auto world=surface.terrainTransform();
    QHash<QPoint,QVector<QPointF>> occupied;
    auto bucket=[](QPointF p){return QPoint(qFloor(p.x()/1.5),qFloor(p.y()/1.5));};
    for (const auto &obj : std::as_const(scene.objects))
        if (!obj.terrain) occupied[bucket(obj.position)].append(obj.position);
    auto overlaps=[&](QPointF p) {
        const auto cell=bucket(p);
        for (int z=-1;z<=1;++z) for (int x=-1;x<=1;++x) {
            const auto it=occupied.constFind(cell+QPoint(x,z));
            if (it==occupied.cend()) continue;
            for (auto other : *it) if (QLineF(p,other).length()<1.5) return true;
        }
        return false;
    };
    for (int attempt=0;attempt<count*30 && placed.size()<count && draft.objects.size()<objectLimit;++attempt) {
        double u=random.generateDouble(), v=random.generateDouble();
        QPointF local((u-.5)*land.width,(v-.5)*land.depth);
        QPointF p=world.map(local);
        double h=surface.height+land.height(local)*surface.scale[1];
        if (std::abs(p.x())>worldRadius || std::abs(p.y())>worldRadius || ground.ground(p)>h+.001) {++outside;continue;}
        auto color=land.paint[int(v*land.cells)*land.cells+int(u*land.cells)];
        if(color==5 || (!color && land.water && h==surface.height)) {++water;continue;}
        if(h<low || h>high) {++elevation;continue;}
        if(ground.normal(p).y()<minUp) {++steep;continue;}
        if(QLineF(p,scene.spawn).length()<2) {++spawn;continue;}
        if (overlaps(p)) {++crowded;continue;}
        occupied[bucket(p)].append(p);
        Object obj{pool.at(random.bounded(int(pool.size()))),p};
        const auto keyData=QByteArray::number(seed)+"/"+QByteArray::number(attempt)+"/"+obj.asset.toUtf8();
        obj.id=QUuid::createUuidV5(surface.id,keyData);
        while (reserved.contains(obj.id)) obj.id=QUuid::createUuidV5(obj.id,keyData);
        reserved.insert(obj.id);
        obj.angle=random.generateDouble()*360;
        obj.height=h;
        placed.insert(draft.objects.size());
        draft.objects.append(obj);
    }
    report={{"placed",placed.size()},{"requested",count},{"bounds",outside},{"water",water},{"height",elevation},
            {"slope",steep},{"start",spawn},{"spacing",crowded}};
    if (!preview && !placed.isEmpty()) {
        beforeEdit("scatter terrain assets");
        scene.objects=std::move(draft.objects);
        selected=scene.objects.size()-1;
        refreshList(placed);
        edit(true);
    }
    report["summary"]=QString("Placed %1/%2 · rejected attempts · bounds %3 · water %4 · height %5 · slope %6 · start %7 · spacing %8")
        .arg(placed.size()).arg(count).arg(outside).arg(water).arg(elevation).arg(steep).arg(spawn).arg(crowded)
        +((preview?draft:scene).objects.size()>=objectLimit?" · object limit reached":"");
    return {};
}

void Editor::beforeEdit(const QString &label, bool gesture, int singleObject) {
    // Keep an in-progress transformation out of Undo until release. Escape
    // restores its snapshot without destroying a previously available Redo.
    if(gesture && gestureView && gestureEdit)return;
    if(gestureEdit)history.push(gestureEdit.release());
    // A single prop transform cannot change its neighbors. Avoid retaining
    // a detached copy of every other prop for each such history entry.
    std::function<void()> swapEdit;
    if(singleObject>=0)
        swapEdit=[this,singleObject,saved=scene.objects.at(singleObject)]() mutable {
            std::swap(scene.objects[singleObject],saved);
        };
    else swapEdit=[this,saved=scene]() mutable {std::swap(scene,saved);};
    auto command=std::make_unique<SceneEdit>(label, [this, swapEdit=std::move(swapEdit), active = selected, items = selection]() mutable {
        swapEdit();
        if (kingWorkspace) {
            kingWorkspace->refresh();
            if(explorer->isVisible()) explorer->refreshLevel(scene,library);
            return;
        }
        if (scene.tiles) scene.tiles->saveFile=file;
        terrainPanel->sync();
        nodeEditor->sync();
        if (tileWorkspace) tileWorkspace->updateRules();
        else playView()->updateRules();
        std::swap(selected, active);
        std::swap(selection, items);
        gestureView = nullptr;
        dragSurfaces.clear();
        gestureEdit.reset();
        layoutView->cancelDrag();
        groundShadows->setChecked(scene.shadows);
        if (tileWorkspace) tileWorkspace->refresh();
        else { edit(true); refreshList(selection); }
    });
    if(gesture && gestureView)gestureEdit=std::move(command);
    else history.push(command.release());
}

bool Editor::canAddRivals(int count) {
    if (!scene.arena || !count) return true;
    const auto existing=std::count_if(scene.objects.cbegin(),scene.objects.cend(),
                                     [](const Object &o){return o.asset=="humanoid";});
    if (existing+count<=5) return true;
    statusBar()->showMessage("An arena supports up to five humanoid opponents.",4000);
    return false;
}

bool Editor::placeAsset(const QString &key, QVector3D point) {
    if (key=="humanoid" && !canAddRivals(1)) return false;
    if (key=="terrain" || !library.contains(key) || assets->removed.contains(key)) return false;
    const auto land=library.constFind(key)->terrain;
    if (land && (scene.arena || scene.tiles)) {
        statusBar()->showMessage("Place terrain in a 3D room.",4000);
        return false;
    }
    if (scene.objects.size() >= objectLimit) {
        statusBar()->showMessage("Scene object limit reached", 3000);
        return false;
    }
    setLibraryTarget();
    const Scene previous=scene;
    beforeEdit("place asset");
    Object object{key,placementXZ({point.x(),point.z()})};
    object.height = std::clamp(snapped(point.y()), -double(heightLimit), double(heightLimit));
    if (land) {
        object.terrain=land;
        object.height=0;
    } else if (scene.hasTerrain() && point.y()>=-.001 && point.y() <= scene.ground({point.x(),point.z()})+.001)
        object.height=scene.ground(object.position);
    scene.objects.append(object);
    if (land) resnap(previous);
    selected = scene.objects.size() - 1;
    refreshList();
    edit(true);
    return true;
}

int Editor::duplicateSelection(bool dragging,QJsonObject *preview) {
    if (!duplicateAction->isEnabled()) {
        statusBar()->showMessage("Copy free objects within the scene object limit.", 3000);
        return -1;
    }
    if (scene.arena && !canAddRivals(std::count_if(selection.cbegin(),selection.cend(),
                [&](int i){return scene.objects.at(i).asset=="humanoid";}))) return -1;
    const Scene &previous=scene;
    Scene draft=scene;
    auto indices = selection.values();
    std::sort(indices.begin(), indices.end());
    double offset = snapStep ? snapStep : 1.;
    if (dragging) offset = 0.;
    if (std::any_of(indices.begin(), indices.end(), [&](int i) {
            return scene.objects.at(i).position.x() + offset > worldRadius;
        })) offset = -offset;
    for (int i : indices)
        offset = std::clamp(offset, -worldRadius - scene.objects.at(i).position.x(),
                            worldRadius - scene.objects.at(i).position.x());
    QSet<int> copies;
    const int original = selected;
    QMap<QUuid,QUuid> newIds;
    for (int i : indices) newIds.insert(previous.objects[i].id,QUuid::createUuid());
    int active=-1;
    QSet<QUuid> members;
    for (int i : indices) {
        Object copy = scene.objects.at(i);
        members.insert(copy.id);
        copy.editor = std::make_shared<Object::EditorState>();
        copy.id=newIds.value(copy.id);
        copy.event.openTarget=newIds.value(copy.event.openTarget,copy.event.openTarget);
        if (!copy.event.id.isEmpty()) copy.event.id=QUuid::createUuid().toString(QUuid::WithoutBraces);
        copy.position.rx() += offset;
        if (previous.hasTerrain()) followGround(copy,previous,draft,previous.objects.at(i).position);
        if (i == original) active = draft.objects.size();
        copies.insert(draft.objects.size());
        draft.objects.append(copy);
    }
    QJsonArray layout;
    const auto rules=ownedRules(previous,members,true,&layout);
    if(!rules.isEmpty()) {
        if(nodeEditor->pending() || nodeEditor->designerPending()) {
            statusBar()->showMessage("Apply or discard pending edits before duplicating logic.",5000);
            return -1;
        }
        const auto kind=scene.arena?GameKind::Arena:GameKind::Room;
        auto graph=logic::sceneGraph(previous.nodeLayout,previous.rules,kind);
        auto reserved=callbackNames(previous.rules);
        auto issue=appendInstance(graph,rules,layout,newIds,reserved,kind);
        if(issue.isEmpty())issue=logic::compile(graph,kind,draft.rules);
        if(issue.isEmpty())issue=draft.checkTargets();
        if(!issue.isEmpty()) {statusBar()->showMessage(issue,6000);return -1;}
        draft.nodeLayout=logic::encode(graph);
    }
    if(preview) {
        QJsonObject ids;
        for(auto it=newIds.begin();it!=newIds.end();++it)
            ids[it.key().toString(QUuid::WithoutBraces)]=it.value().toString(QUuid::WithoutBraces);
        QJsonArray added;
        for(int i=scene.rules.size();i<draft.rules.size();++i)added.append(draft.rules[i]);
        *preview={{"ids",ids},{"added",added},{"revision",revision}};
        return active;
    }
    const bool terrain=std::any_of(indices.cbegin(),indices.cend(),[&](int i){return bool(previous.objects[i].terrain);});
    beforeEdit("duplicate selection", dragging);
    const auto old=scene;
    scene=std::move(draft);
    selected=active;
    if(terrain) resnap(old,copies);
    refreshList(std::move(copies));
    edit(true);
    if(!rules.isEmpty())nodeEditor->reload();
    return selected;
}

void Editor::applyTransform(int index, const Object &updated) {
    if (index != selected || index < 0 || index >= scene.objects.size())
        return;
    auto &object = scene.objects[index];
    if (object.position == updated.position && object.angle == updated.angle &&
        object.rotationX == updated.rotationX && object.rotationZ == updated.rotationZ &&
        object.height == updated.height && object.scale == updated.scale)
        return;
    if (object.terrain && (updated.rotationX || updated.rotationZ || updated.height<0 || updated.height>terrainBaseLimit)) return;
    commitObject(index,updated,true,object.height==updated.height);
}

void Editor::commitObject(int index,Object updated,bool gesture,bool follow) {
    const Scene old=scene;
    beforeEdit(gesture?"transform object":"edit object properties",gesture,updated.terrain?-1:index);
    scene.objects[index]=updated;
    if(updated.terrain) resnap(old);
    else if(follow && scene.hasTerrain()) followGround(scene.objects[index],old,scene,old.objects.at(index).position);
    if(gesture) showSelection(index);
    else refreshList(selection);
    edit(bool(updated.terrain) || !gesture);
}

void Editor::resetTransform(ResetPart part) {
    if (selected < 0 || selected >= scene.objects.size())
        return;
    Object updated = scene.objects[selected];
    if (part == ResetPart::Position || part == ResetPart::All) {
        updated.position = {};
        updated.height = 0;
    }
    if (part == ResetPart::Rotation || part == ResetPart::All)
        updated.rotationX = updated.angle = updated.rotationZ = 0;
    if (part == ResetPart::Scale || part == ResetPart::All)
        updated.scale = {1, 1, 1};
    applyTransform(selected, updated);
}

void Editor::editTransform(int index) {
    auto &dialog=*new ToolForm(this);
    dialog.setWindowTitle("Edit transform · " + library.constFind(scene.objects[index].asset)->name);
    auto *form = new QFormLayout(&dialog);
    auto addField = [&](const QString &name, const QDoubleSpinBox *source) {
        auto *box = field(source->minimum(), source->maximum(), source->singleStep());
        box->setEnabled(source->isEnabled());
        box->setSuffix(source->suffix());
        box->setValue(source->value());
        form->addRow(name, box);
        return box;
    };
    auto *posX = addField("X", x);
    auto *posY = addField("Y (height)", y);
    auto *posZ = addField("Z", z);
    auto *pitch = addField("Rotation X", rotationX);
    auto *rotation = addField("Rotation Y", angle);
    auto *roll = addField("Rotation Z", rotationZ);
    std::array<QDoubleSpinBox *, 3> sizes;
    for (int axis = 0; axis < 3; ++axis)
        sizes[axis] = addField(QString("Scale %1").arg(QStringLiteral("XYZ")[axis]), scale[axis]);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    form->addRow(buttons);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    connect(&dialog,&QDialog::accepted,this,[=,original=serialize(scene,library)] {
        if(selected!=index || original!=serialize(scene,library)) {
            statusBar()->showMessage("Scene or selection changed. Reopen Edit transform.",5000);
            return;
        }
        if (posX->value() == x->value() && posY->value() == y->value() && posZ->value() == z->value() &&
            pitch->value() == rotationX->value() && roll->value() == rotationZ->value() &&
            rotation->value() == angle->value() &&
            std::equal(sizes.begin(), sizes.end(), scale.begin(), [](auto a, auto b){ return a->value() == b->value(); }))
            return;
        const Scene old=scene;
        beforeEdit("edit transform",false,scene.objects.at(index).terrain?-1:index);
        auto &object = scene.objects[index];
        if (posX->value() != x->value())
            object.position.setX(posX->value());
        if (posZ->value() != z->value())
            object.position.setY(posZ->value());
        if (posY->value() != y->value())
            object.height = posY->value();
        if (pitch->value() != rotationX->value())
            object.rotationX = pitch->value();
        if (roll->value() != rotationZ->value())
            object.rotationZ = roll->value();
        if (rotation->value() != angle->value())
            object.angle = rotation->value();
        for (int axis = 0; axis < 3; ++axis)
            if (sizes[axis]->value() != scale[axis]->value()) object.scale[axis] = sizes[axis]->value();
        if (object.terrain) resnap(old);
        select(index);
        edit(bool(object.terrain));
    });
    dialog.present();
}
bool Editor::importCityModels() {
    const QString path = QFileDialog::getExistingDirectory(this, "Choose PicoGTA’s src/assets folder");
    if (path.isEmpty()) return false;
    importFiles(cityFiles(QDir(path)));
    return true;
}

QStringList Editor::cityFiles(const QDir &dir) const {
    QStringList files;
    for (const QString &name : {"house", "shop", "office", "garage", "warehouse", "road-flat-straight",
                                "road-flat-bend", "road-flat-hill-0"})
        files << dir.filePath(name + ".sprite3d");
    return files;
}
void Editor::openCityWorld() {
    Scene world;
    QString error = generateCityWorld(world, assets->available(library));
    if (!error.isEmpty()) {
        if (!importCityModels()) return;
        error = generateCityWorld(world, assets->available(library));
        if (!error.isEmpty()) {
            QMessageBox::information(this, "Open full PicoGTA map", error);
            return;
        }
    }
    if (!canReplace()) return;
    replaceCity(std::move(world));
}

void Editor::replaceCity(Scene world) {
    scene = std::move(world);
    project.clear();
    file.clear();
    layoutView->frameContents();
    resetScene();
    history.resetClean();
    title();
    statusBar()->showMessage(QString("PicoGTA map · %1 objects · Save as a .picoscene to keep your edits.")
                             .arg(scene.objects.size()));
}
void Editor::cityDialog(CityTool tool, int index) {
    using namespace pico_studio;
    const bool road = tool == CityTool::Road;
    const bool block = tool == CityTool::Block;
    CityPlacement p{road ? GridKind::Road : GridKind::Lot, 0, 0, 0};
    if (index >= 0) p = *scene.objects[index].placement;
    auto &dialog=*new ToolForm(this);
    dialog.setWindowTitle(block ? "Generate PicoGTA block" : road ? "Road segment" : "Building lot");
    auto &form=*new QFormLayout(&dialog);
    auto spin = [&](QString label, int low, int high, int value) {
        auto *box = new QSpinBox;
        box->setRange(low, high);
        box->setValue(value);
        form.addRow(label, box);
        return box;
    };
    auto &axis=dialog.control<QComboBox>();
    auto &choice=dialog.control<QComboBox>();
    axis.setVisible(road);choice.setVisible(!block);
    axis.addItems({"Along Z", "Along X"});
    if (road) {
        axis.setCurrentIndex(p.index);
        form.addRow("Street direction", &axis);
    }
    auto *col = spin("Grid column (X)", -5, road && p.index == 0 ? 5 : 4, p.col);
    auto *row = spin("Grid row (Z)", -5, road && p.index == 1 ? 5 : 4, p.row);
    connect(&axis, &QComboBox::currentIndexChanged, &dialog, [=](int direction) {
        col->setMaximum(direction == 0 ? 5 : 4);
        row->setMaximum(direction == 1 ? 5 : 4);
    });
    QSpinBox *slot = nullptr;
    if (!block) {
        if (road) choice.addItems({"PicoGTA default", "Straight", "Bend (+)", "Bend (−)", "Hill"});
        else {
            slot = spin("Lot (1–20)", 1, 20, p.index+1);
            choice.addItems({"PicoGTA default", "House", "Shop", "Office", "Warehouse", "Garage"});
        }
        choice.setCurrentIndex(p.choice);
        form.addRow(road ? "Road profile" : "Building model", &choice);
    }
    auto &impact=dialog.control<QLabel>();
    impact.setTextFormat(Qt::PlainText);
    impact.setWordWrap(true);
    form.addRow(&impact);
    auto &buttons=dialog.control<QDialogButtonBox>(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    form.addRow(&buttons);
    connect(&buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    auto review=[=,&axis,&choice,&impact,&dialog,original=index>=0 ? serialize(scene,library) : QByteArray{}](bool apply) mutable {
        if (index>=0 && (index>=scene.objects.size() || original!=serialize(scene,library) || !scene.objects.at(index).selectable())) {
            impact.show();
            impact.setText("Scene or selection changed. Reopen Edit grid placement.");
            return;
        }
        p.col = col->value();
        p.row = row->value();
        p.index = road ? axis.currentIndex() : slot ? slot->value()-1 : 0;
        p.choice = block ? 0 : choice.currentIndex();
        int last=-1;
        Scene updated=scene;
        auto issue=placeCity(updated,assets->available(library),p,block,index,last);
        QJsonArray affected;
        if (issue.isEmpty() && last<0) issue="This block is already present.";
        if (issue.isEmpty()) issue=gradePlacement(updated,index<0 ? scene.objects.size() : index,
                                                   index<0 ? updated.objects.size() : index+1,affected);
        QStringList details;
        for (const auto &item : affected) {
            const auto o=item.toObject();
            details << QString("Terrain #%1 · %2 samples will be leveled").arg(o["object"].toInt()).arg(o["samples"].toInt());
        }
        const auto text=issue.isEmpty() ? details.join("\n") : issue;
        const bool current=text==impact.text();
        impact.setText(text);
        impact.setVisible(!text.isEmpty());
        if (!apply || !issue.isEmpty() || !current) return;
        applyCity(std::move(updated),last,block);
        dialog.accept();
    };
    auto preview=[review]() mutable {review(false);};
    for (auto *spin : {col,row,slot}) if (spin) connect(spin,&QSpinBox::valueChanged,&dialog,preview);
    for (auto *combo : {&axis,&choice}) connect(combo,&QComboBox::currentIndexChanged,&dialog,preview);
    connect(&buttons,&QDialogButtonBox::accepted,&dialog,[review]() mutable {review(true);});
    preview();
    dialog.present();
}
void Editor::applyCity(Scene updated,int last,bool block) {
    if (updated.hasTerrain()) snapGrounded(scene,updated);
    beforeEdit("edit city placement");
    scene = std::move(updated);
    selected = last;
    refreshList();
    edit(true);
    if (block) {
        layoutView->frameContents();
        for (auto *view : sceneViews) if (view->isVisible() && !view->isPlaying()) view->frameScene();
    }
}

void Editor::refreshList(QSet<int> objects) {
    if (selected >= scene.objects.size()) selected = -2;
    if (terrainPanel) terrainPanel->sync(selected);
    const QSignalBlocker guard(list);
    list->clear();
    list->addItem("Player start");
    const auto contacts=physicalRuleTargets(scene.rules);
    for (const auto &obj : std::as_const(scene.objects)) {
        const auto name = obj.terrain && obj.asset=="terrain" ?
            Terrain::presets().at(obj.terrain->preset)+" terrain" : library.constFind(obj.asset)->name;
        const auto label = obj.placement ? cityLabel(*obj.placement) + " · " + name :
                           scene.arena && obj.asset=="humanoid" ? name+" · Rival" : name;
        QString text = QString("%1  #%2").arg(obj.instanceName.isEmpty()?label:obj.instanceName).arg(list->count());
        if (obj.editor->hidden) text += " · Hidden";
        if (obj.editor->locked) text += " · Locked";
        auto *item = new QListWidgetItem(text, list);
        if (!obj.event.trigger.isEmpty() || contacts.contains(obj.id)) item->setIcon(viewportIcon(ViewportIcon::Nodes));
        if (!obj.selectable()) item->setFlags(Qt::NoItemFlags);
    }
    if (selected >= 0) objects.insert(selected);
    objects.removeIf([this](int i) {
        return i < 0 || i >= scene.objects.size() || !scene.objects.at(i).selectable();
    });
    // Group controls need an active member even after opening another level.
    if (!objects.isEmpty() && !objects.contains(selected))
        selected = *std::max_element(objects.begin(), objects.end());
    else if (objects.isEmpty() && selected >= 0)
        selected = -2;
    selection = std::move(objects);
    showSelection(selected);
    nodeEditor->refreshObjects();
}
void Editor::select(int index) {
    if (index >= 0 && !scene.objects.at(index).selectable()) index = -2;
    selection.clear();
    if (index >= 0) selection.insert(index);
    showSelection(index,true);
}
void Editor::changeSelection(const QSet<int> &hits, SelectOperation operation) {
    if (operation == SelectOperation::Replace) selection = hits;
    else if (operation == SelectOperation::Add) selection.unite(hits);
    else selection.subtract(hits);
    const int active = selection.isEmpty() ? -2 : selection.contains(selected)
        ? selected : *std::max_element(selection.begin(), selection.end());
    showSelection(active,true);
}
void Editor::moveSelection(int active, QPointF position, double height, bool useGrid) {
    const auto &anchor = scene.objects[active];
    if (useGrid && position.x() != anchor.position.x()) position.setX(snapped(position.x()));
    if (useGrid && position.y() != anchor.position.y()) position.setY(snapped(position.y()));
    if (useGrid && height != anchor.height) height = snapped(height);
    QPointF delta = position - anchor.position;
    double lift = height - anchor.height;
    for (int i : selection) {
        const auto &obj = scene.objects[i];
        if (obj.placement) continue;
        delta.setX(std::clamp(delta.x(), -worldRadius-obj.position.x(), worldRadius-obj.position.x()));
        delta.setY(std::clamp(delta.y(), -worldRadius-obj.position.y(), worldRadius-obj.position.y()));
        lift = obj.terrain ? std::clamp(lift,-obj.height,terrainBaseLimit-obj.height)
                           : std::clamp(lift,-heightLimit-obj.height,heightLimit-obj.height);
    }
    if (delta.isNull() && lift == 0) {
        if (!useGrid) showSelection(active);
        return;
    }
    const Scene old=scene;
    bool landMoved=false;
    beforeEdit("move selection", useGrid,selection.size()==1 && selection.contains(active) && !anchor.terrain ? active : -1);
    QSet<int> moved;
    for (int i : selection) {
        auto &obj = scene.objects[i];
        if (obj.placement) continue;
        auto previous = obj.position;
        obj.position += delta;
        obj.height += lift;
        if (obj.terrain) landMoved=true;
        else if (lift==0 && old.hasTerrain()) followGround(obj,old,old,previous);
        moved.insert(i);
    }
    if (landMoved) {
        resnap(old,selection);
        for (int i=0;i<scene.objects.size();++i)
            if (scene.objects.at(i).height!=old.objects.at(i).height) moved.insert(i);
    }
    showSelection(active);
    for (auto *view : sceneViews) view->updateObjects(moved);
    layoutView->invalidateSurface();
}
void Editor::showSelection(int index, bool followGraph) {
    propertiesPanel->schedule();
    if (layoutView->selected != index || layoutView->selectedObjects != selection)
        pickedInPlayWindow = false;
    if (layoutView->selected != index)
        layoutView->gizmo.release();
    selected = index;
    if (terrainPanel) terrainPanel->choose(index);
    const QSignalBlocker b0(list), b1(x), b2(z), b3(angle), b5(y), b6(rotationX), b7(rotationZ);
    list->setCurrentRow(index + 1, QItemSelectionModel::NoUpdate);
    for (int row = 0; row < list->count(); ++row) {
        const bool highlight = row == 0 ? index == -1 : selection.contains(row - 1);
        if (list->item(row)->isSelected() != highlight) list->item(row)->setSelected(highlight);
    }
    objectHeading->setText(QString("%1 selected").arg(index == -1 ? 1 : selection.size()));
    const bool group = selection.size() > 1;
    const int movable = std::count_if(selection.begin(), selection.end(),
        [this](int i) { return !scene.objects.at(i).placement; });
    objectHeading->setVisible(group);
    remove->setVisible(index >= 0);
    positionScope->setText(group ? QString("Position · %1 movable").arg(movable) : "Position");
    activeTransform->setVisible(group);
    if (group)
        activeTransform->setText(QString("Rotation, scale and reset · %1").arg(list->item(index + 1)->text()));
    const auto p = index < 0 ? scene.spawn : scene.objects[index].position;
    x->setValue(p.x());
    const bool grid = index >= 0 && scene.objects[index].placement.has_value();
    editGrid->setEnabled(grid);
    const bool terrain = index>=0 && scene.objects.at(index).terrain;
    const bool opponent = index >= 0 && scene.arena && scene.objects[index].asset == "humanoid";
    objectNodes->setEnabled(index >= 0 && !grid && !group && !opponent && !terrain);
    objectNodes->setToolTip(opponent ? "Use Gameplay → Game Settings for opponent settings." :
                            objectNodes->isEnabled() ? "Open this prop in the Node Editor." : "Select one free prop.");
    const bool hasEvent = index >= 0 && hasBehavior(scene,scene.objects[index]);
    if (index>=0) {
        auto *item=list->item(index+1);
        if (hasEvent && item->icon().isNull()) item->setIcon(viewportIcon(ViewportIcon::Nodes));
        if (!hasEvent && !item->icon().isNull()) item->setIcon(QIcon());
        item->setToolTip(!objectNodes->isEnabled() ? QString() :
                         hasEvent ? "Select to view object logic" : "Double-click to edit object logic");
    }
    nodeEditor->target(objectNodes->isEnabled() ? index : -1,
                       index>=0 ? list->item(index+1)->text() : QString(),project);
    frameMapSelection->setEnabled(index != -2);
    frame3DSelection->setEnabled(index != -2);
    x->setEnabled(!grid && index != -2);
    z->setEnabled(!grid && index != -2);
    angle->setEnabled(!grid && index != -2);
    y->setRange(index == -1 ? .3 : terrain ? 0 : -heightLimit, index == -1 ? 3.0 : terrain ? terrainBaseLimit : heightLimit);
    y->setEnabled(index != -2 && !grid);
    y->setToolTip(index == -1 ? "First-person eye height above the ground" : "Object height above the ground");
    y->setValue(index >= 0 ? scene.objects[index].height : scene.eyeHeight);
    z->setValue(p.y());
    const auto model = index >= 0 ? library.constFind(scene.objects[index].asset) : library.cend();
    const bool mesh = !terrain && !grid && model != library.cend() && model->billboard.isEmpty();
    const bool editable = mesh && !group && !opponent && scene.objects[index].selectable();
    editBlender->setEnabled(editable && !model->animatedMesh);
    editBlender->setToolTip(editBlender->isEnabled() ? "Edit in Blender…" :
                            editable ? Blender::staticMeshHint :
                            "Edit in Blender… · Select one unlocked, free-standing mesh.");
    rotationX->setEnabled(mesh);
    rotationZ->setEnabled(mesh);
    rotationX->setValue(index >= 0 ? scene.objects[index].rotationX : 0);
    rotationZ->setValue(index >= 0 ? scene.objects[index].rotationZ : 0);
    angle->setValue(index < 0 ? scene.heading : scene.objects[index].angle);
    for (int axis = 0; axis < 3; ++axis) {
        const QSignalBlocker guard(scale[axis]);
        scale[axis]->setMaximum(grid ? 32 : 8);
        scale[axis]->setValue(index < 0 ? 1 : scene.objects[index].scale[axis]);
        scale[axis]->setEnabled(index >= 0 && !grid);
    }
    remove->setText(selection.size() > 1 ? QString("Remove %1 objects").arg(selection.size()) : QString("Remove object"));
    remove->setEnabled(index >= 0);
    deleteAction->setEnabled(index >= 0);
    duplicateAction->setEnabled(index >= 0 && scene.objects.size() + selection.size() <= objectLimit &&
        allFreeProps());
    resetButton->setEnabled(index >= 0 && !grid);
    resetMenu->menuAction()->setEnabled(index >= 0 && !grid);
    for (auto *action : resetMenu->actions())
        action->setEnabled(index >= 0 && !grid);
    for (auto *view : sceneViews) {
        if (view == windowView && !pickedInPlayWindow) view->setSelected(-2, {});
        else view->setSelected(index, selection);
    }
    layoutView->selectedObjects = selection;
    layoutView->selected = index;
    if(syncRibbon)syncRibbon();
    updateContextTools();
    layoutView->update();
    if (followGraph) {
        if (gestureView) graphAfterGesture = true;
        else revealSelectionGraph();
    }
}

void Editor::revealSelectionGraph() {
    if (!objectNodes->isEnabled() || tileWorkspace || stop->isEnabled()) return;
    const auto &prop=scene.objects.at(selected);
    if (hasBehavior(scene,prop)) {
        nodeEditor->target(selected,list->item(selected+1)->text(),project,true);
        nodePanel->open();
    } else if (const int rule=nodeEditor->ruleForProp(prop.id); rule>=0) {
        nodePanel->open();
        nodeEditor->locateNode(rule,prop.id);
    }
}
void Editor::edit(bool objectsChanged) {
    preview->markBlocker(-1);layoutView->markBlocker(-1);
    if (objectsChanged && windowView) {
        pickedInPlayWindow = false;
        windowView->setSelected(-2, {});
    }
    layoutView->invalidateSurface();
    for (auto *view : sceneViews) {
        if (objectsChanged)
            view->rebuild(scene);
        else if (selected >= 0)
            view->updateObjects({selected});
        else view->update();
    }
}
QString Editor::editAdventure(const QJsonObject &draft,bool preview) {
    if(!kingWorkspace || draft["id"]!=scene.adventure["id"]) return "Choose the current adventure room.";
    if(draft.contains("story") || scene.adventure.contains("story") ||
       draft.contains("intro")!=scene.adventure.contains("intro")) {
        const bool original=projectInfo(project)["king"].toBool();
        if(original || draft.contains("intro")!=draft.contains("story"))
            return "Keep the opening story in its original room.";
        if(draft.contains("story")) {
            auto checked=king::projectCommand(project,draft,{{"operation","check"}},{});
            if(checked.contains("error"))return checked["error"].toString();
        }
    }
    auto issue=king::validateRoom(draft);
    if(issue.isEmpty()) issue=king::checkClips(project,draft);
    if(issue.isEmpty()) {
        auto rooms=king::roomList(project,issue);
        if(issue.isEmpty()) issue=king::checkExits(draft,rooms);
        if(issue.isEmpty()) king::background(project,draft,issue);
        for(auto raw:draft["props"].toArray()) {
            if(!issue.isEmpty()) break;
            king::propImage(project,raw.toArray().at(0).toString(),issue);
        }
    }
    if(!issue.isEmpty() || preview || draft==scene.adventure) return issue;
    beforeEdit("Edit adventure room");
    scene.adventure=draft;
    kingWorkspace->refresh();
    if(explorer->isVisible()) explorer->refreshLevel(scene,library);
    return {};
}

void Editor::newSprite() {
    if(kingWorkspace)kingWorkspace->createSprite();
    else if(selection.size()==1 && selected>=0 && selected<scene.objects.size() &&
            !scene.objects[selected].placement && !scene.objects[selected].terrain &&
            library.value(scene.objects[selected].asset).billboard.isEmpty())
        sprites::start(this,library,{},scene.objects[selected].asset);
    else sprites::start(this,library);
}

void Editor::setUpWorkspace() {
    // Switching documents also discards any play session and its snapshot.
    const bool wasTiles = tileWorkspace || kingWorkspace;
    const bool adventure = !scene.adventure.isEmpty();
    backgroundAction->setVisible(adventure);
    for(auto *action:adventureCommands)action->setVisible(adventure);
    auto *plus=explorer->strip->findChild<QToolButton*>("NewLevel");
    plus->setText(adventure?"New Room":"");
    plus->setToolButtonStyle(adventure?Qt::ToolButtonTextBesideIcon:Qt::ToolButtonIconOnly);
    plus->setAccessibleName(adventure?"New Room":"New level");
    plus->setToolTip(adventure?"New Room…":"New level…");
    play->setToolTip(adventure?"Play this room with empty pockets (F5). Play Game starts at the opening (F9).":
                              "Play Scene · F5 starts or pauses this room. Use the arrow for other playback options.");
    QList<QPair<CanvasPanel *, QSize>> dockSizes;
    if (scene.tiles) {
        for (auto *panel : sharedPanels)
            if (panel->toggleAction()->isChecked()) dockSizes.append({panel, panel->size()});
    }
    if(kingWorkspace) {
        delete kingWorkspace->debugger;
        kingWorkspace->debugger=nullptr;
        inspectionPages->addWidget(sceneInspectorPage);
        nodeEditor->setAdventure(nullptr);
    }
    if (wasTiles) {
        if(tileWorkspace) tileWorkspace->stop();
        delete takeCentralWidget();
        kingWorkspace = nullptr;
        tileWorkspace = nullptr;
    }
    // Stopping the old tile session refreshes the shared Play button.
    play->setText(adventure?"Play Room":"Play Scene");
    playRoomAction->setText(play->text());
    const bool tiles = adventure || scene.tiles.has_value();
    if (wasTiles || tiles) {
        ribbon->setTiles(tiles,adventure);
        ribbon->tabs->setTabVisible(SceneRibbon::Gameplay,!adventure);
        for(auto *panel:sharedPanels)
            panel->setWorkspaceActive(!adventure || panel==helpPanel || panel==playInspector || panel==nodePanel || panel==cutscenePanel || panel==spriteShelf->panel || panel==toolShelf->panel);
        if(adventure) nodePanel->toggleAction()->setChecked(false);
    }
    if (!tiles) {
        // Both 3D views live in right-area docks. Qt needs a center that
        // can grow vertically to give space back when a top or bottom dock
        // shrinks. Keep its width zero so the views still fill the canvas.
        if (!centralWidget()) {
            auto *center = new QWidget;
            center->setFixedWidth(0);
            center->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Expanding);
            setCentralWidget(center);
        }
        if (wasTiles) {
            for (auto *action : hiddenCommands) action->setVisible(true);
            hiddenCommands.clear();
            ribbon->updatePins();
            for (auto *panel : panels) panel->setWorkspaceActive(true);
            const bool showExplorer=!roomsDock->isHidden();
            restoreState(meshLayout, 1);
            roomsDock->setVisible(showExplorer);
            for(auto *panel:sharedPanels) panel->syncDock();
            syncViewChoice();
            statusBar()->showMessage("Editing");
        }
        return;
    }
    if (!wasTiles) {
        meshLayout = saveState(1);
        meshSize = size();
        for (auto *panel : panels) if (!sharedPanels.contains(panel)) panel->setWorkspaceActive(false);
        for (auto *dock : {static_cast<QDockWidget *>(terrainPanel),problems})
            if (dock_groups::groupOf(dock)) dock->hide();
        for (auto *dock : findChildren<QDockWidget *>(QString(), Qt::FindDirectChildrenOnly))
            if (dock!=roomsDock && !dock->objectName().startsWith("PanelGroup") && std::none_of(sharedPanels.cbegin(),sharedPanels.cend(),[dock](auto *panel){return panel->ownsDock(dock);})) dock->hide();
        for (auto *action : meshCommands) {
            if (action->isVisible()) { action->setVisible(false); hiddenCommands.append(action); }
        }
    }
    ribbon->updatePins();
    if(adventure) {
        kingWorkspace=new king::Workspace(scene.adventure,project,[this](const auto &draft){
            return editAdventure(draft);
        },this);
        kingWorkspace->spriteModels=&library;
        auto *debug=kingWorkspace->debugger=king::Debugger::create(project,scene.adventure,kingWorkspace->stage);
        // Keep the taller scene inspector from forcing a scroll in the adventure dock.
        inspectionPages->removeWidget(sceneInspectorPage);
        inspectionPages->addWidget(debug);
        inspectionPages->setCurrentWidget(debug);
        debug->reveal=[this]{
            if(nodeEditor->expandGraph->isChecked())nodeEditor->expandGraph->setChecked(false);
            openNodes();
            playInspector->open();
        };
        debug->locate=[this](int index){
            if(!nodePanel->toggleAction()->isChecked())openNodes();
            nodeEditor->locateNode(index);
        };
        debug->edit=[this](int index){
            openNodes();
            nodeEditor->openNodeEditor(index);
        };
        debug->trace=[this](int last,int stop,QString text){
            nodeEditor->trace(last+1,nullptr,stop+1);
            if(!text.isEmpty())statusBar()->showMessage(text,6000);
            else statusBar()->clearMessage();
        };
        kingWorkspace->roomChanged=[debug]{debug->refreshRoom();};
        kingWorkspace->debugAction=[this,debug](int spot,int rule){
            for(auto raw:king::graph(scene.adventure,kingWorkspace->rooms())["nodes"].toArray()) {
                auto row=raw.toObject();
                if(row["spot"]==spot && row["rule"]==rule && row["field"]==0) {
                    debug->start(row["index"].toInt());
                    return;
                }
            }
        };
        nodeEditor->setAdventure(kingWorkspace);
        kingWorkspace->openNodes=[this]{openNodes();};
        kingWorkspace->openCutscene=[this](int s,int r){
            if(!cutscenePanel->toggleAction()->isChecked()) {
                cutscenePanel->open();
                if(s<0)return;
            }
            nodeEditor->cuts->editAdventure(project,scene.adventure,[this,base=scene.adventure,path=file](const auto &draft){
                if(file!=path || scene.adventure!=base)return QString("The original room changed. Undo the change or cancel this draft.");
                return editAdventure(draft);
            },s,r);
        };
        setCentralWidget(kingWorkspace);
        auto fitGraph=[this]{
            bool open=nodePanel->toggleAction()->isChecked();
            kingWorkspace->graphVisible(open,nodeEditor->expandGraph->isChecked());
            if(open)QTimer::singleShot(0,kingWorkspace,[this]{
                auto dock=findChild<QDockWidget*>("Dock_NodeEditor");
                if(!dock || dock->isFloating() || dock->isHidden())return;
                auto edge=dockWidgetArea(dock);
                if(edge!=Qt::TopDockWidgetArea && edge!=Qt::BottomDockWidgetArea)return;
                int extent=nodeEditor->expandGraph->isChecked()?height():qBound(268,height()*2/5,344);
                if(dock->height()<extent)nodePanel->restoreDockExtent({dock->width(),extent});
            });
        };
        connect(nodePanel->toggleAction(),&QAction::toggled,kingWorkspace,fitGraph);
        connect(nodeEditor->expandGraph,&QAction::toggled,kingWorkspace,fitGraph);
        kingWorkspace->toolChanged=[this](const QString &name){
            if(kingWorkspace->debugger->active())playInspector->toggleAction()->setChecked(false);
            for(auto *action:adventureCommands)
                if(action->isCheckable())action->setChecked(action->text()==name);
        };
        kingWorkspace->toolChanged("Select");
        ribbon->updateLayout();
        statusBar()->showMessage("Adventure  ·  F5 plays this room  ·  F7 debugs  ·  F9 plays from the opening");
        return;
    }
    tileWorkspace = new TileWorkspace(*scene.tiles, [this]{ beforeEdit("edit tile game"); }, this, tileCommands);
    tileWorkspace->projectTools=[this](bool actors){showTileProject(actors);};
    tileWorkspace->editFlight=[this]{nodeEditor->editFlight();};
    tileWorkspace->applyTileDraft=[this](const TileGame &draft,bool commit)->QString {
        if(nodeEditor->pending() || nodeEditor->designerPending() || nodeEditor->cuts->pending())
            return "Apply or cancel the pending gameplay draft before editing pits or composites.";
        auto layout=scene.nodeLayout;
        const bool changed=draft.rules!=scene.tiles->rules;
        if(changed) {
            if(auto issue=rebindTileLayout(layout,scene.tiles->rules,draft.rules);!issue.isEmpty())return issue;
        }
        if(commit && draft.json()!=scene.tiles->json()) {
            beforeEdit("edit tile game");
            *scene.tiles=draft;
            scene.nodeLayout=layout;
            if(changed)nodeEditor->reload();
        }
        return {};
    };
    tileWorkspace->debugWith(&debugger);
    tileWorkspace->screen=[this]{return GameTarget::read(projectInfo(project));};
    tileWorkspace->changeBeat=[this](TileGame &game,const QJsonObject &options,bool commit){return changeBeat(game,options,commit);};
    tileWorkspace->openBeatAudio=[this](QString event){return openBeatAudio(event);};
    tileWorkspace->applyNodes=[this]{return applyNodes(false,"Play Scene");};
    setCentralWidget(tileWorkspace);
    // Removing the view docks can stretch a shared panel to the tile map's
    // minimum size. Restore the user's dividers after the new layout settles.
    QTimer::singleShot(0, tileWorkspace, [dockSizes] {
        for (const auto &[panel, size] : dockSizes) panel->restoreDockExtent(size);
    });
    tileWorkspace->controlsChanged = [this](const QString &label, bool active, bool allowWindow, const QString &hint) {
        if(scene.tiles)ribbon->tabs->setTabText(SceneRibbon::Design,scene.tiles->beatmap.isEmpty()?"Tile Map":"Rhythm");
        statusBar()->showMessage(hint);
        ribbon->setPlayingTiles(!allowWindow);
        play->setText(active?label:QString("Play Scene")); stop->setVisible(active);
        play->setIcon(author::icon(label=="Pause" ? author::Icon::Pause : author::Icon::Play, true));
        stop->setEnabled(active); windowPlayAction->setEnabled(allowWindow);refreshHealth();
    };
    tileWorkspace->refresh();
    connect(new QShortcut(QKeySequence(Qt::Key_Escape), tileWorkspace), &QShortcut::activated,
            tileWorkspace, [this]{
                if(stop->isEnabled())tileWorkspace->stop();
                else tileWorkspace->deselect();
            });
}

void Editor::bindAudio() {
    audio->setProject(project,file);
    nodeEditor->checkLinkedAudio={};
    if(!project.isEmpty() && project_assets::hasClipLinks(file))
        nodeEditor->checkLinkedAudio=[this](const QJsonArray &layout) {
            return project_assets::retainClipLinks(project,file,layout);
        };
}

void Editor::resetScene() {
    // Removing the central map temporarily gives its space to the adjacent docks.
    // Keep the live splitter position even when restoring the previous 3D layout.
    auto *owner=dock_groups::groupOf(roomsDock);
    if(!owner)owner=roomsDock;
    const auto extent=owner && owner->isVisible() && !owner->isFloating() ? owner->size() : QSize();
    if(propertiesPanel) propertiesPanel->resetTarget();
    cutscenePanel->toggleAction()->setChecked(false);
    nodeEditor->cuts->clear();
    toolShelf->clearTools();
    audio->stop();
    audio->finishNode();
    audio->setArena(scene.arena.has_value());
    bindAudio();
    preview->markBlocker(-1);layoutView->markBlocker(-1);
    lastFailure.clear();externalFailure=false;retryCommand={};issues.clear();
    if (retryButton) retryButton->hide();
    ++revision;
    recovery.clear();
    recovered = false;
    dragSurfaces.clear();
    terrainPanel->resetDrafts();
    terrainPanel->sync();
    if (scene.arena || scene.tiles || !scene.adventure.isEmpty()) terrainPanel->hide();
    layoutView->cancelDrag();
    setLibraryTarget();
    layoutView->invalidateSurface();
    releasePlayWindow();
    history.clear();
    gestureView = nullptr;
    gestureEdit.reset();
    groundShadows->setChecked(scene.shadows);
    selected = -2;
    for (auto *view : sceneViews)
        view->resetScene();
    refreshList();
    changeMode(Preview::Editing);
    setUpWorkspace();
    if(!extent.isEmpty()) QTimer::singleShot(0,centralWidget(),[this,owner=QPointer<QDockWidget>(owner),extent] {
        if(owner && !owner->isFloating())dock_groups::restoreExtent(this,owner,extent);
    });
    if (!openingFlowLevel) nodeEditor->flowEditor->reset(project);
    nodeEditor->reload();
    nodeEditor->prepareDesigner(true);
    updateRooms();
    if(syncRibbon)syncRibbon();
    refreshHealth();
    if (problems && (problems->isVisible() || QSettings("PicoGameEngine","SceneStudio").value("checks/auto",true).toBool())) reviewDelay.start();
}
void Editor::changeMode(Preview::Mode next) {
    if(next!=Preview::Playing && focusGame) focusGame->setChecked(false);
    if (next == Preview::Editing) releasePlayWindow();
    auto *view = playView();
    auto warnBlocked = [this](const QString &message) {
        blocked("Play Scene",message,[this]{if(!playView()->isPlaying()) togglePlayAction->trigger();});
        QMessageBox::warning(playWindow ? static_cast<QWidget *>(playWindow) : this,
                             "Cannot start Play", message);
    };
    if (next==Preview::Playing && !view->isPlaying() && !view->isPaused()) {
        PlayWorld world;
        auto error=loadPlayWorld(project,file,scene,file,scene,library,world);
        // setMode checks the current room and selects its blocker in the editor.
        if (error.isEmpty()) error = checkPlayerStarts(world, library, false);
        if (!error.isEmpty()) {
            releasePlayWindow();
            blocked("Play Scene",error,[this]{if(!stop->isEnabled())togglePlayAction->trigger();});
            QMessageBox::warning(this,"Play",error);
            return;
        }
        view->world=std::move(world);
    }
    if (const auto blocker = view->setMode(next)) {
        if (!view->previewError.isEmpty()) {
            statusBar()->showMessage(view->previewError,8000);
            return;
        }
        if (*blocker<0) {
            warnBlocked("The paused player overlaps a spawned object. Stop and reposition Player start.");
            return;
        }
        if (view->isPaused() && view->currentRoom!=view->world.entry) {
            const auto &room = view->world.rooms.constFind(view->currentRoom).value();
            warnBlocked(QString("The paused player overlaps %1 in the destination room. Stop and edit that room.")
                            .arg(room.objects.at(*blocker).asset));
            return;
        }
        const QString name = list->item(*blocker + 1)->text();
        if (!scene.objects.at(*blocker).selectable()) {
            if (!playView()->isPaused()) releasePlayWindow();
            warnBlocked(QString("The player overlaps %1. Use Edit → Visibility to show or unlock it, then move it before playing.").arg(name));
        } else if (playView()->isPaused()) {
            select(*blocker);
            warnBlocked(QString("Paused player overlaps %1. Move the object or stop and reposition Player start.").arg(name));
        } else {
            releasePlayWindow();
            select(-1);
            warnBlocked(QString("Player start overlaps %1. Move Player start to open ground and press Play.").arg(name));
        }
        return;
    }
    if (next != Preview::Editing) {
        terrainPanel->stopBrush();
        if (terrainPanel->isVisible()) {
            reopenTerrain=true;
            terrainPanel->hide();
        }
    } else if (reopenTerrain) {
        reopenTerrain=false;
        if (!scene.arena && !scene.tiles && scene.adventure.isEmpty()) terrainPanel->show();
    }
    const bool canEditTerrain=next==Preview::Editing && !scene.arena && !scene.tiles && scene.adventure.isEmpty();
    terrainPanel->setEnabled(canEditTerrain);
    terrainPanel->toggleViewAction()->setEnabled(canEditTerrain);
    // Only change the workspace once the player has passed the clearance check.
    if (next == Preview::Playing && !windowView) {
        editLayout = EditLayout{!mapDock->isHidden(), !previewDock->isHidden(), quad->isChecked(), restoreMapAfterQuad};
        if (QSettings("PicoGameEngine", "SceneStudio").value("play/expand", true).toBool()) {
            quad->setChecked(false);
            if (!mapDock->isFloating() && !previewDock->isFloating()) mapDock->hide();
        }
        previewDock->show();
        previewDock->raise();
        if (previewDock->isFloating()) previewDock->activateWindow();
        preview->setFocus();
    } else if (editLayout) {
        quad->setChecked(editLayout->quadEnabled);
        restoreMapAfterQuad = editLayout->restoreMap;
        mapDock->setVisible(editLayout->mapVisible);
        previewDock->setVisible(editLayout->previewVisible);
        editLayout.reset();
    }
    syncViewChoice();
    preview->changed();
    viewNavigation->setVisible(!preview->isPlaying());
    updateContextTools();
    play->setText(next == Preview::Playing ? "Pause" : next == Preview::Paused ? "Resume" : "Play Scene");
    play->setIcon(author::icon(next==Preview::Playing ? author::Icon::Pause : author::Icon::Play, true));
    stop->setVisible(next != Preview::Editing);
    stop->setEnabled(next != Preview::Editing);
    if (windowPause) {
        windowPause->setText(play->text());
        windowPause->setIcon(studio_icons::commandIcon(play->text()));
    }
    windowPlayAction->setEnabled(windowView || next == Preview::Editing);
    editorCameraActions->setEnabled(!preview->isPlaying());
    if(syncRibbon)syncRibbon();
    refreshHealth();
    if(next==Preview::Playing && retryLabel.startsWith("Play") && retryCommand) {
        lastFailure.clear();retryCommand={};retryButton->hide();scanProblems();
    }
    statusBar()->showMessage(next == Preview::Playing ? "Playing" : next == Preview::Paused ? "Paused" : "Editing");
}
void Editor::title() {
    openingSceneAction->setEnabled(!project.isEmpty());
    for (auto *action : projectActions) action->setEnabled(!project.isEmpty());
    const bool managed=!project_assets::projectId(project).isEmpty();
    projectAssetsAction->setEnabled(managed);
    upgradeAction->setEnabled(!project.isEmpty() && !managed);
    setWindowTitle((project.isEmpty() ? QString() : QFileInfo(project).completeBaseName() + " / ") +
                   (file.isEmpty() ? QString("Untitled") : QFileInfo(file).fileName()) +
                   "[*] — Pico Scene Studio");
}
QString Editor::graphDraftIssue() const {
    return nodeEditor->pending() ? QStringLiteral("Apply or revert the graph draft first.") : QString();
}

bool Editor::applyNodes(bool includeFlow,QString task) {
    if(nodeEditor->cuts->pending()) {
        cutscenePanel->open();
        statusBar()->showMessage("Apply or Cancel the cutscene draft first.",6000);
        return false;
    }
    if(task.startsWith("Play"))cutscenePanel->toggleAction()->setChecked(false);
    if (nodeEditor->apply()) {
        if (!includeFlow || nodeEditor->flowEditor->apply()) return true;
        nodeEditor->showFlow();
    }
    nodePanel->open();
    nodeEditor->setFocus();
    const auto issue=nodeEditor->blockingIssue();
    if (!issue.isEmpty()) {
        std::function<void()> retry;
        if(task=="Play Scene") retry=[this]{if(!stop->isEnabled())togglePlayAction->trigger();};
        if(task=="Play Game") retry=[this]{playGame();};
        if(task=="Play in Separate Window") retry=[this]{openPlayWindow();};
        if(task=="Save") retry=[this]{save(false);};
        if(task=="Save as") retry=[this]{save(true);};
        if(task=="Build") retry=[this]{buildApp(BuildTarget::Check);};
        blocked(task.isEmpty()?"Apply":task,issue,retry);
    }
    return false;
}

// A manual music edit from the graph or Audio Studio must survive the
// next chart edit. Layout-only edits and unrelated actions retain the link.
void Editor::setTileRules(const QJsonArray &rules) {
    auto &game=*scene.tiles;
    if(game.beatmap.value("linked").toBool()) {
        for(QString event:{"start","signal:Shift"})
            if(rhythm::clip(game.rules,event)!=rhythm::clip(rules,event))game.beatmap["linked"]=false;
    }
    game.rules=rules;
}

QString Editor::openBeatAudio(QString event) {
    if(!scene.tiles || nodeEditor->pending() || nodeEditor->designerPending())return "Apply or revert the graph draft first.";
    const auto graph=logic::sceneGraph(scene.nodeLayout,scene.tiles->rules,GameKind::Tiles);
    int dest=-1;
    auto issue=logic::clipDestination(graph,event,false,dest);
    if(!issue.isEmpty())return issue;
    if(dest<0) {
        audioPanel->open();audio->setFocus();
        return {};
    }
    const auto &node=graph[dest];
    nodeEditor->editAudio({node.value,false,node.id.toString(),node.op=="musicOnce"},
        [this,event,rev=revision,path=file](const QString &value){
            if(path!=file || revision!=rev || !scene.tiles)return false;
            auto draft=*scene.tiles;
            auto error=changeBeat(draft,{{event=="start"?"startClip":"shiftClip",value}},true);
            if(error.isEmpty() && project.isEmpty()) {
                const auto key=project_assets::audioKey(value,false);
                if(audio->stagedSources.contains(key))scene.audioSources[key]=audio->stagedSources.take(key);
            }
            if(!error.isEmpty())statusBar()->showMessage(error,5000);
            return error.isEmpty();
        });
    return {};
}

// Work on copies until the chart, both music destinations and the compiled
// graph pass validation. The editor, loop preview and MCP share this path.
QString Editor::changeBeat(TileGame &draft,const QJsonObject &options,bool commit) {
    if(!scene.tiles || stop->isEnabled() || projectPlayer)return "Stop Play before editing.";
    const auto &original=*scene.tiles;
    auto &chart=draft.beatmap;
    if(!chart.isEmpty()) {
        auto issue=rhythm::validate(chart);
        if(!issue.isEmpty())return issue;
    }
    const bool manual=options.contains("startClip") || options.contains("shiftClip");
    const bool derive=options["fromMusic"].toBool();
    if((manual || derive) && chart.isEmpty())return "Choose a beatmap first.";
    if(derive && options.contains("song"))return "Choose music or a MIDI song, not both.";
    if(manual || derive)chart["linked"]=false;
    else if(!chart.isEmpty() && !chart.contains("linked") && rhythm::linked(original))chart["linked"]=true;
    const bool sync=chart.value("linked").toBool();
    const bool remove=chart.isEmpty() && original.beatmap["linked"].toBool();
    auto layout=scene.nodeLayout;
    if(sync || remove || manual) {
        auto graph=logic::sceneGraph(layout,original.rules,GameKind::Tiles);
        bool modified=false;
        for(bool late:{false,true}) {
            const QString event=late?"signal:Shift":"start",field=late?"shiftClip":"startClip";
            if(manual && !options.contains(field))continue;
            const auto prior=rhythm::clip(original.rules,event);
            const auto name=prior.isEmpty()?QString(late?"Shift":"Beat"):prior.section('|',0,0);
            QString value=options[field].toString();
            if(manual) {
                if(!audio_studio::audible(value))return "Choose an audible music clip.";
                if(late && !chart.value("shift").toInt())return "Set a Shift step first.";
            } else {
                auto issue=rhythm::generate(chart,late,name,value);
                if(!issue.isEmpty())return issue+" Shorten the score or unlink music.";
                if(!prior.isEmpty() && prior!=value && !options["replaceMusic"].toBool()) {
                    QString expected;
                    if(!original.beatmap["linked"].toBool() ||
                       !rhythm::generate(original.beatmap,late,name,expected).isEmpty() || prior!=expected)
                        return "Music differs from the chart. Unlink it or confirm Replace existing music.";
                }
            }
            if(value==prior && value.isEmpty())continue;
            int dest=-1;
            auto issue=logic::clipDestination(graph,event,false,dest);
            if(!issue.isEmpty())return issue;
            if((dest<0)!=prior.isEmpty() || (dest>=0 && graph[dest].value!=prior))
                return "Open the music branch in the Node Editor first.";
            if(dest>=0 && !project.isEmpty() && !project_assets::linkedClip(file,graph[dest].id.toString()).isEmpty())
                return "Detach shared music in Project Assets before changing this track.";
            if(value==prior)continue;
            if(value.isEmpty()) {
                QSet<int> drop{dest};
                issue=studio_nodes::removalPlan(graph,drop);
                if(issue.isEmpty())studio_nodes::removeNodes(graph,drop);
            } else {
                const bool once=dest>=0 && graph[dest].op=="musicOnce";
                issue=logic::setClip(graph,GameKind::Tiles,value,false,event,once,true,dest);
            }
            if(!issue.isEmpty())return issue;
            modified=true;
        }
        if(modified) {
            if(nodeEditor->pending() || nodeEditor->designerPending())return "Apply or revert the graph draft first.";
            if(graph.size()>4096)return "Too many nodes.";
            auto issue=logic::compile(graph,GameKind::Tiles,draft.rules);
            if(issue.isEmpty())issue=scene.checkTargets(draft.rules);
            if(!issue.isEmpty())return issue;
            layout=logic::encode(graph);
        }
    }
    if(derive) {
        auto issue=rhythm::fromMusic(draft.rules,chart);
        if(!issue.isEmpty())return issue;
    }
    TileGame checked;
    if(!TileGame::read(draft.json(),checked))return "Check the chart, title, sprites and music.";
    if(commit && draft.json()!=original.json()) {
        const bool reload=layout!=scene.nodeLayout;
        beforeEdit("edit beatmap");
        *scene.tiles=draft;
        scene.nodeLayout=layout;
        if(reload)nodeEditor->reload();
        tileWorkspace->refresh();
    }
    return {};
}

void Editor::commitGameplay(const QJsonArray &rules, const QJsonArray &layout,
                            const std::optional<ArenaRules> &arena) {
    if (tileWorkspace) tileWorkspace->stop();
    else if (playView()->isPlaying() || playView()->isPaused()) changeMode(Preview::Editing);
    beforeEdit("edit gameplay");
    scene.nodeLayout=layout;
    if (scene.tiles) setTileRules(rules);
    else { scene.rules=rules; scene.arena=arena; }
    if(!audio->stagedSources.isEmpty()) {
        for(auto item:rules) {
            const auto row=item.toArray();
            for(int i=3;i+1<row.size();i+=2) {
                const auto op=row[i].toString();
                if(!logic::musicClip(op) && !logic::effectClip(op)) continue;
                const auto key=project_assets::audioKey(row[i+1].toString(),logic::effectClip(op));
                if(audio->stagedSources.contains(key)) scene.audioSources[key]=audio->stagedSources.take(key);
            }
        }
    }
    statusBar()->showMessage("Gameplay updated. Press F5 to test.",4000);
}

QDialog *Editor::pendingRoomTool() const {
    for(int i=0;i<toolShelf->count();++i) {
        auto *tab=toolShelf->form(i);
        if(tab->property("workspaceTool").toBool())continue;
        if(tab->property("roomDraft").toBool())return tab;
        for(auto *field:tab->findChildren<QPlainTextEdit*>())
            if(!field->isReadOnly() && field->document()->isModified())return tab;
    }
    return nullptr;
}

bool Editor::canReplace() {
    if(auto *tab=pendingRoomTool()) {
        toolShelf->showForm(tab);
        statusBar()->showMessage("Apply or cancel "+tab->windowTitle()+" before switching rooms.",6000);
        return false;
    }
    if (!isWindowModified() || (openingFlowLevel && history.isClean() && !recovered && !nodeEditor->cuts->pending()))
        return true;
    const auto answer = QMessageBox::question(
        this, "Save scene", "Save your changes?",
        QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel, QMessageBox::Save);
    return answer == QMessageBox::Discard || (answer == QMessageBox::Save && save(false));
}
void Editor::playGame() {
    if (kingWorkspace && !king::usesFlow(project) && !nodeEditor->flowEditor->draft()) { king::playProject(this,project,scene.adventure,false); return; }
    if (project.isEmpty() || !applyNodes(false,"Play Game")) return;
    if (stop->isEnabled()) stop->click();
    PlayWorld world;
    Library assets=library;
    auto error=flow::load(project,file,scene,assets,world,nodeEditor->flowEditor->draft());
    if (error.isEmpty()) error=checkPlayerStarts(world,assets,true);
    if (!error.isEmpty()) {
        blocked("Play Game",error,[this]{playGame();});
        QMessageBox::warning(this,"Play Game",error);return;
    }
    health->setText("Playing project · Problems");
    ribbon->problems->setText("Playing Game");
    flow::play(this,world,assets);
    refreshHealth();
}

void Editor::openNodes() {
    if(kingWorkspace) {
        nodeEditor->showSceneRules();
        nodeEditor->sync();
        nodePanel->open();
        nodeEditor->setFocus();
        return;
    }
    nodeEditor->target(objectNodes->isEnabled() ? selected : -1,
                       selected>=0 ? list->item(selected+1)->text() : QString(),project,true);
    nodePanel->open();
    nodeEditor->setFocus();
}

QString Editor::updateStart(const Scene &draft,bool previewOnly) {
    if(qAbs(draft.spawn.x())>worldRadius || qAbs(draft.spawn.y())>worldRadius || qAbs(draft.heading)>360 ||
       draft.eyeHeight<.3 || draft.eyeHeight>3)return "Invalid player transform.";
    if(draft.spawn==scene.spawn && draft.heading==scene.heading && draft.eyeHeight==scene.eyeHeight)return {};
    const auto issue=playerStartError(draft,library);
    if(!issue.isEmpty() || previewOnly)return issue;
    beforeEdit("move player start");
    scene.spawn=draft.spawn;scene.heading=draft.heading;scene.eyeHeight=draft.eyeHeight;
    showSelection(selected);edit();
    return {};
}

QString Editor::assetIssue(const Object &o,const QString &asset) const {
    if(!o.selectable() || o.terrain || o.placement || asset=="terrain" || !library.contains(asset) ||
        library.constFind(asset)->terrain || assets->removed.contains(asset))return "Choose an available model for a free prop.";
    if(scene.arena && (o.asset=="humanoid" || asset=="humanoid"))return "Arena rivals cannot be swapped.";
    if(!library.constFind(asset)->billboard.isEmpty() && (o.rotationX || o.rotationZ))
        return "Reset pitch and roll before switching to a billboard.";
    return {};
}

QString Editor::removeComponent(int index,const QString &key,bool previewOnly) {
    if(index<0 || index>=scene.objects.size() || scene.tiles)return "Select a free prop.";
    const auto &o=scene.objects.at(index);
    if(!o.selectable() || o.placement || o.terrain || (scene.arena && o.asset=="humanoid"))return "Select a free prop.";
    if(nodeEditor->pending() || nodeEditor->cuts->pending())return "Finish pending node or cutscene edits first.";
    for(const auto &c:properties::components) {
        if(c.key!=key)continue;
        const auto old=properties::componentBinding(scene,o,c);
        if(old.op.isEmpty())return "This component is not present.";
        if(c.ops.isEmpty()) {
            auto draft=scene;
            auto &event=draft.objects[index].event;
            if(key=="chime")event.sound=false;
            else {
                if(!properties::consumers(scene,index).isEmpty())return "Other props require this item. Change their requirements first.";
                event={};
            }
            auto issue=draft.checkTargets();
            if(!issue.isEmpty() || previewOnly)return issue;
            select(index);
            changeObjectEvent(index,event,false,false);
            return {};
        }
        QJsonArray rows,layout;
        auto issue=properties::patch(scene,old,{},rows,layout);
        if(issue.isEmpty() && nodeEditor->checkLinkedAudio)issue=nodeEditor->checkLinkedAudio(layout);
        if(!issue.isEmpty() || previewOnly)return issue;
        commitGameplay(rows,layout,scene.arena);
        nodeEditor->sync();playView()->updateRules();
        return {};
    }
    return "Unknown component. See object.inspect for available components.";
}

void Editor::changeObjectEvent(int index,const ObjectEvent &next,bool continuing,bool rename) {
    if (scene.objects.at(index).terrain) return;
    if (playView()->isPlaying() || playView()->isPaused()) changeMode(Preview::Editing);
    const auto previous=scene.objects.at(index).event;
    if (!continuing || objectTextEdit!=history.index() || history.isClean()) {
        beforeEdit("edit object logic");
        objectTextEdit=history.index();
        itemConsumers.clear();
        originalItem=previous.give;
        // Capture references once. Intermediate keystrokes may be empty or
        // coincide with another pickup name and must never capture its doors.
        if(rename && previous.give!=next.give)itemConsumers=properties::consumers(scene,index);
    }
    const bool membershipChanged=previous.trigger.isEmpty()!=next.trigger.isEmpty();
    if (rename && !next.trigger.isEmpty() && QSettings("PicoGameEngine","SceneStudio").value("checks/relink",true).toBool()) {
        if(!itemConsumers.isEmpty()) {
            QStringList names;for(int i:itemConsumers) names<<list->item(i+1)->text();
            statusBar()->showMessage("Updating item references · "+names.join(", ")+" · Undo restores the group",8500);
        }
        const auto &item=next.give.isEmpty() ? originalItem : next.give;
        for (int i:itemConsumers) scene.objects[i].event.required=item;
    }
    scene.objects[index].event=next;
    propertiesPanel->schedule();
    if (membershipChanged) edit(true);
    if (membershipChanged || !continuing) showSelection(index);
}

static QString writeBytesToFile(const QString &path, const QByteArray &bytes) {
    QSaveFile f(path);
    if (bytes.isEmpty()) return "There is no data to write.";
    if (!f.open(QIODevice::WriteOnly) || f.write(bytes) != bytes.size() || !f.commit())
        return f.errorString();
    return {};
}

void Editor::editInputs(const QString &action) {
    if(project.isEmpty()) {
        statusBar()->showMessage("Create or open a project to define game keys.",5000);
        return;
    }
    game_input::edit(this,project,action,[this,path=project](QJsonObject settings)->QString {
        if(project!=path) return "The active project changed. Reopen Input Manager.";
        auto issue=writeManifest(path,"game",settings);
        if(issue.isEmpty()) statusBar()->showMessage("Game controls saved · Applies on next Play",5000);
        return issue;
    });
}

QString Editor::writeManifest(const QString &manifest, const QString &key, QJsonValue value) {
    QFile f(manifest);
    if (!f.open(QIODevice::ReadOnly)) return f.errorString();
    auto header=QJsonDocument::fromJson(f.readAll()).object();
    if (header["version"]!=1) return "Invalid project manifest.";
    f.close();
    if (key=="flow" && header.contains("assetProject")) {
        auto graph=value.toObject();
        const auto issue=project_assets::Store(QFileInfo(manifest).absoluteDir()).encodeFlow(graph);
        if (!issue.isEmpty()) return issue;
        value=graph;
    }
    header[key]=value;
    const auto bytes = QJsonDocument(header).toJson();
    if (bytes.size()>flow::manifestLimit) return "The project manifest is too large.";
    auto issue=writeBytesToFile(manifest,bytes);
    if(!issue.isEmpty()) return issue;
    ++revision;
    if(key=="game" && nodeEditor && nodeEditor->refreshInputs) nodeEditor->refreshInputs();
    return {};
}

bool Editor::updateManifest(const QString &manifest,const QString &key,QJsonValue value) {
    auto issue=writeManifest(manifest,key,value);
    if(!issue.isEmpty()) QMessageBox::warning(this,"Project",issue);
    return issue.isEmpty();
}

void Editor::newProject(bool useCurrent, Starter starter, QString folder, const QJsonObject &metadata) {
    if(useCurrent && nodeEditor->designerPending()) {
        designerPanel->open();
        statusBar()->showMessage("Use layers or Cancel in UI Designer before creating the project.",6000);
        return;
    }
    if (folder.isEmpty()) folder = QFileDialog::getSaveFileName(this,
        useCurrent ? "Create project from current level — name a new folder" : "Name the new project folder");
    if (folder.isEmpty() || !(useCurrent ? applyNodes() : canReplace())) return;
    QString manifest, error;
    if(!useCurrent && starter==Starter::Adventure) {
        error=createAdventure(folder,manifest,metadata);
        if(error.isEmpty()) openDocument(manifest);
        else QMessageBox::warning(this,"Create adventure",error);
        return;
    }
    PlayWorld source;
    if (!useCurrent) source = starterWorld(starter);
    else error=currentWorld(source,library);
    if (error.isEmpty()) error = createProject(folder, source, library, manifest, metadata);
    if (!error.isEmpty()) {
        QMessageBox::warning(this, "Create project", error);
        return;
    }
    setDocument(source.rooms.take(source.entry), QDir(folder).absoluteFilePath(source.entry), manifest);
}

QString Editor::currentWorld(PlayWorld &source,Library &assets) const {
    if(!project.isEmpty()) return loadPlayWorld(project,file,scene,file,scene,assets,source);
    source.entry="scenes/main.picoscene";
    source.hud=scene.hud;
    source.rooms.insert(source.entry,scene);
    return {};
}

// Scope source parts to their file. A project can move as a unit.
QUuid Editor::prefabKey(const QString &path,QUuid part) const {
    auto key=QFileInfo(path).canonicalFilePath();
    if(!project.isEmpty()) {
        auto relative=QFileInfo(project).absoluteDir().relativeFilePath(key);
        if(!relative.startsWith("../") && !QDir::isAbsolutePath(relative))key=relative;
    }
    return QUuid::createUuidV5(part,key.toUtf8());
}

QString Editor::preparePrefab(const QString &path,bool linked,Scene &next,Library &assets,QSet<int> &added) {
    Scene part;
    auto issue=readSceneFile(path,assets,part);
    const auto anchor=selected>=0 && selected<scene.objects.size()?scene.objects[selected].position:scene.spawn;
    if(issue.isEmpty()) issue=insertPrefab(next,part,anchor+QPointF(2,0),added,linked);
    if(issue.isEmpty() && linked)for(int i:added) {
        auto &link=next.objects[i].prefab;
        link["source"]=prefabKey(path,QUuid(link["source"].toString())).toString();
    }
    if(issue.isEmpty()) issue=validateRules(next.rules,GameKind::Room);
    return issue;
}

void Editor::applyPrefab(Scene next,Library assets,const QSet<int> &added) {
    if(stop->isEnabled()) stop->click();
    beforeEdit("insert prop prefab");
    selected=scene.objects.size();
    library=std::move(assets);
    scene=std::move(next);
    refreshList(added);edit(true);nodeEditor->reload();
}

QString Editor::prepareLinked(Scene &draft,const QString &operation,int &count,const QString &property,const QString &path) {
    if(selected<0 || selected>=draft.objects.size() || draft.objects[selected].prefab.isEmpty())
        return "Select a prop created with Insert Linked Prefab.";
    auto &prop=draft.objects[selected];
    const QUuid source(prop.prefab["source"].toString());
    QJsonObject refresh;
    if(operation=="refresh") {
        if(!path.endsWith(".picoprefab",Qt::CaseInsensitive))return "Choose the original .picoprefab file.";
        Scene part;
        Library assets=library;
        auto issue=readSceneFile(path,assets,part);
        if(!issue.isEmpty())return issue;
        for(const auto &o:part.objects)if(prefabKey(path,o.id)==source)refresh=inheritedProps(o,source);
        if(refresh.isEmpty())return "This file does not contain the linked source part.";
    } else if(operation=="unlink") {
        if(!property.isEmpty())return "Unlink applies to the whole prop.";
        prop.prefab={};count=1;return {};
    } else if(operation!="apply" && operation!="revert")return "Choose apply, revert, refresh or unlink.";
    count=updateLinked(draft,selected,operation=="revert",property,refresh);
    if(!count)return "Unknown linked property.";
    QString issue;
    Scene checked;
    Library assets=library;
    if(!deserialize(serialize(draft,library),assets,checked,issue))
        return issue.isEmpty()?QString("Invalid linked prop."):issue;
    return {};
}

void Editor::applyLinked(Scene draft) {
    beforeEdit("edit linked props");
    scene=std::move(draft);refreshList(selection);edit(true);nodeEditor->reload();
}

QString Editor::applyHud(const ItemIndicator &hud) {
    if(project.isEmpty()) {beforeEdit("edit HUD");scene.hud=hud;}
    else {
        const auto issue=writeManifest(project,"hud",hud.json());
        if(!issue.isEmpty()) return issue;
    }
    playView()->world.hud=hud;
    playView()->update();
    return {};
}

void Editor::applyWorldMap(Scene draft) {
    if(stop->isEnabled()) stop->click();
    beforeEdit("edit world map");
    scene=std::move(draft);
    refreshList(selection);edit(true);nodeEditor->reload();
}

void Editor::chooseOpeningScene() {
    const auto start = QFileInfo(project).absoluteDir().filePath("scenes");
    const auto path = QFileDialog::getOpenFileName(this, "Choose the project's opening scene", start,
                                                  "Pico scenes (*.picoscene)");
    if (path.isEmpty()) return;
    if (relativeProjectScene(project, path).isEmpty()) {
        QMessageBox::information(this, "Opening scene", "Save the scene inside this project's folder first.");
        return;
    }
    openScene(path, project, true);
}

void Editor::openDocument(const QString &path) {
    if (!path.endsWith(".picoproject", Qt::CaseInsensitive)) { openScene(path, !project.isEmpty() && !relativeProjectScene(project,path).isEmpty() ? project : QString()); return; }
    QString opening;
    auto error = project_assets::recoverPublish(path);
    if(error.isEmpty()) error = projectOpeningScene(path, opening);
    if (!error.isEmpty()) { QMessageBox::warning(this, "Open project", error); return; }
    openScene(opening, path);
}

void Editor::recoverScene(SceneRecovery copy,Scene incoming,const QString &original,const QString &manifest,const QJsonObject &draft) {
    refreshAssets();
    setDocument(std::move(incoming),original,manifest);
    recovery = std::move(copy);
    if (!draft.isEmpty()) {
        nodeEditor->restoreDraft(draft);
        if(nodeEditor->designerPending())designerPanel->open();
        else nodePanel->open();
    }
    recovered = true;
    history.resetClean();
    statusBar()->showMessage(!scene.adventure.isEmpty() && !project.isEmpty()
        ? "Recovered room. Use Project → Archive Project… to keep a playable copy with its artwork."
        : "Recovered unsaved scene. Save to choose where to keep it.");
}

QString Editor::reviewRecovery(const QString &target,const QString &root,const QJsonObject &ticket,QJsonObject &report) {
    SceneRecovery copy;
    auto assets=library;
    Scene incoming;
    QString original,manifest,issue,digest;
    QJsonObject draft;
    if(!copy.claim(target,original,manifest,assets,incoming,issue,&draft,root,&digest)) return issue;
    auto readable=[](const QJsonValue &layout) {
        return layout.isArray() && logic::decode(layout.toArray(),true).size()==layout.toArray().size();
    };
    if(draft.contains("graph") && !readable(draft["graph"])) return "Damaged graph draft.";
    if(draft.contains("designer")) {
        const auto designer=draft["designer"].toObject();
        if(!readable(designer["nodes"]) || !readable(designer["base"])) return "Damaged layer draft.";
    }
    if(draft.contains("flow") && (manifest.isEmpty() || !draft["flow"].toObject().contains("start")))
        return "Cannot recover this Game Flow without its project.";
    if(draft.contains("settings") && (incoming.tiles || !draft["settings"].isObject()))
        return "Cannot recover Game Settings for this scene.";
    if(ticket.isEmpty()) {
        const auto doc=QJsonDocument::fromJson(serialize(incoming,assets)).object();
        auto diskLibrary=library;
        Scene saved;
        const bool found=!original.isEmpty() && readSceneFile(original,diskLibrary,saved).isEmpty();
        QStringList changes;
        QJsonObject details;
        if(found) {
            const auto base=QJsonDocument::fromJson(serialize(saved,diskLibrary)).object();
            auto note=[&](QString key,QJsonValue oldValue,QJsonValue newValue) {
                changes<<key;
                if(oldValue.isArray() && newValue.isArray() && oldValue.toArray().size()!=newValue.toArray().size())
                    details[key]=QString("%1 → %2").arg(oldValue.toArray().size()).arg(newValue.toArray().size());
                else if(key=="spawn") {
                    auto point=[](QJsonObject pos) {
                        return QString("(%1, %2)").arg(pos["x"].toDouble()).arg(pos["z"].toDouble());
                    };
                    if(point(oldValue.toObject())!=point(newValue.toObject()))
                        details[key]=point(oldValue.toObject())+" → "+point(newValue.toObject());
                } else if((oldValue.isString() && newValue.isString() && oldValue.toString().size()<=60 &&
                           newValue.toString().size()<=60) || (oldValue.isDouble() && newValue.isDouble()))
                    details[key]=oldValue.toVariant().toString()+" → "+newValue.toVariant().toString();
            };
            auto keys=base.keys()+doc.keys();
            keys.removeDuplicates();
            for(const auto &key:keys) {
                if(base[key]==doc[key])continue;
                if(key=="tiles" || key=="adventure") {
                    const auto a=base[key].toObject(),b=doc[key].toObject();
                    auto fields=a.keys()+b.keys();
                    fields.removeDuplicates();
                    for(const auto &field:fields)if(a[field]!=b[field])note(field,a[field],b[field]);
                } else note(key,base[key],doc[key]);
            }
        }
        report={{"revision",revision},{"path",target},{"digest",digest},{"scene",original},
            {"project",manifest},{"drafts",draft},{"document",doc},{"savedSceneAvailable",found},
            {"changes",QJsonArray::fromStringList(changes)},{"details",details}};
        return {};
    }
    if(ticket["revision"].toInt(-1)!=revision || ticket["digest"].toString()!=digest)
        return "The snapshot or scene changed. Preview again.";
    if(isWindowModified() || !history.isClean() || nodeEditor->pending() || nodeEditor->designerPending() ||
       pendingRoomTool() || stop->isEnabled() || projectPlayer)
        return "Stop Play and finish active edits before recovery.";
    library=std::move(assets);
    recoverScene(std::move(copy),std::move(incoming),original,manifest,draft);
    return {};
}

void Editor::welcome(bool startup) {
    const auto copies = SceneRecovery::available();
    if (startup && copies.isEmpty() && !QSettings("PicoGameEngine","SceneStudio").value("files/welcome",false).toBool()) return;
    auto review=[this](const QString &path,const QString &destination,const QJsonObject &ticket,QJsonObject &report) -> QString {
        if(destination.isEmpty())return reviewRecovery(path,{},ticket,report);
        if(!ticket.isEmpty() && (isWindowModified() || pendingRoomTool() || stop->isEnabled() || projectPlayer))
            return "Stop Play and finish active edits before opening a copy.";
        return project_assets::restoreArchive(path,destination,library,ticket["digest"].toString(),!ticket.isEmpty(),report);
    };
    welcomeScreen(this,copies,review,[this](StartChoice choice){
        switch (choice.action) {
        case StartAction::NewGame: startGame->trigger(); break;
        case StartAction::Examples: exampleGames->trigger(); break;
        case StartAction::Open: openFile->trigger(); break;
        case StartAction::Recent: openDocument(choice.path); break;
        case StartAction::Guide: firstSteps->trigger(); break;
        case StartAction::Close: break;
        }
    });
}

QString Editor::shareGraph(const QJsonObject &request,QJsonObject &result) {
    if(project.isEmpty() || stop->isEnabled() || projectPlayer || isWindowModified() ||
       nodeEditor->pending() || nodeEditor->designerPending() || nodeEditor->flowEditor->pending())
        return "Stop Play and save the project and all drafts before sharing rules.";
    const auto issue=project_assets::shareRules(project,relativeProjectScene(project,file),request,result);
    if(issue.isEmpty() && !request["preview"].toBool()) ++revision;
    return issue;
}

void Editor::shareGraphDialog() {
    if(scene.tiles)return showTileProject(false);
    const auto current=relativeProjectScene(project,file);
    auto rooms=projectScenes(project);
    rooms.removeAll(current);
    if(current.isEmpty() || rooms.isEmpty()) {
        statusBar()->showMessage("Open a shared project with two or more 3D rooms.",6000);
        return;
    }
    QFile manifest(project);
    if(!manifest.open(QIODevice::ReadOnly)) return;
    const auto previous=QJsonDocument::fromJson(manifest.readAll()).object()["sharedGraph"].toObject();
    const auto saved=previous["source"]==current?previous["targets"].toObject():QJsonObject();
    auto &d=*new ToolForm(this);
    d.setWindowTitle("Share Scene Rules");
    auto &layout=*new QVBoxLayout(&d);
    auto *hint=new QLabel("Publish the saved graph from "+current+". Choose rooms and optional Start counters (Speed=3, Height=50). Each publish replaces the selected graphs. The original files go to recovery.");
    hint->setWordWrap(true);
    layout.addWidget(hint);
    auto *list=new QTreeWidget;
    list->setHeaderLabels({"Replace scene rules in","Start counters"});
    list->setMinimumSize(420,180);
    for(const auto &room:rooms) {
        auto *row=new QTreeWidgetItem(list,{room});
        row->setCheckState(0,saved.contains(room)?Qt::Checked:Qt::Unchecked);
        auto params=saved[room].toObject();
        QStringList values;
        for(auto key:params.keys()) values<<key+"="+QString::number(params[key].toInt());
        auto *input=new QLineEdit(values.join(", "));
        input->setAccessibleName(room+" Start counters");
        list->setItemWidget(row,1,input);
    }
    list->resizeColumnToContents(0);
    layout.addWidget(list);
    auto &buttons=d.control<QDialogButtonBox>(QDialogButtonBox::Cancel);
    layout.addWidget(&buttons);
    connect(&buttons,&QDialogButtonBox::rejected,&d,&QDialog::reject);
    connect(buttons.addButton("Preview…",QDialogButtonBox::ActionRole),&QPushButton::clicked,&d,[this,&d,list,hint,original=project,path=file]{
        if(project!=original || file!=path){hint->setText("Return to the original project and source level first.");return;}
        QJsonObject targets,result;
        for(int i=0;i<list->topLevelItemCount();++i) {
            auto *row=list->topLevelItem(i);
            if(row->checkState(0)!=Qt::Checked) continue;
            QJsonObject params;
            for(auto pair:static_cast<QLineEdit *>(list->itemWidget(row,1))->text().split(',',Qt::SkipEmptyParts)) {
                bool ok=false;
                int value=pair.section('=',1).toInt(&ok);
                auto key=pair.section('=',0,0).trimmed();
                if(!ok || key.isEmpty() || params.contains(key)) {
                    hint->setText("Use each counter once, for example Speed=3.");return;
                }
                params[key]=value;
            }
            targets[row->text(0)]=params;
        }
        QJsonObject request{{"targets",targets},{"preview",true}};
        auto issue=shareGraph(request,result);
        if(!issue.isEmpty()) {hint->setText(issue);return;}
        QStringList rows;
        for(auto v:result["rooms"].toArray()) {
            auto row=v.toObject();
            rows<<QString("%1 · %2 → %3 rules").arg(row["room"].toString()).arg(row["before"].toInt()).arg(row["after"].toInt());
        }
        QMessageBox box(QMessageBox::Question,"Replace saved rules?","Review the affected rooms in Details.",QMessageBox::Apply|QMessageBox::Cancel,&d);
        box.setDefaultButton(QMessageBox::Cancel);
        box.setDetailedText(rows.join('\n'));
        if(box.exec()!=QMessageBox::Apply) return;
        request["preview"]=false;
        request["confirm"]=true;
        request["digest"]=result["digest"];
        issue=shareGraph(request,result);
        if(!issue.isEmpty()) {hint->setText(issue);return;}
        statusBar()->showMessage("Original scenes saved in "+result["backup"].toString());
        d.accept();
    });
    d.present();
    list->setFocus();
}

QString Editor::manageAsset(const QString &source,const QJsonObject &request,QJsonObject &result) {
    const bool current=!project.isEmpty() && QFileInfo(project).canonicalPath()==QFileInfo(source).canonicalPath();
    if(stop->isEnabled() || projectPlayer)return "Stop Play first.";
    const bool replace=request["operation"]=="replace";
    if(current && (replace || request["operation"]=="removeSource" || request["operation"]=="cleanup") && (nodeEditor->flowEditor->pending() || isWindowModified() || nodeEditor->pending() || nodeEditor->designerPending()))
        return "Save scene and editor drafts before replacing references.";
    auto issue=project_assets::manage(source,request,result);
    if(!issue.isEmpty() || request["preview"].toBool())return issue;
    if(current) {
        ++revision;
        if(replace && result["files"].toArray().contains(relativeProjectScene(project,file))) {
            Scene level;
            auto assets=library;
            issue=readSceneFile(file,assets,level);
            if(!issue.isEmpty())return "Saved. Reload failed. "+issue;
            library=std::move(assets);
            refreshAssets();
            setDocument(std::move(level),file,project);
        } else if(replace || (request["operation"]=="restore" && !nodeEditor->flowEditor->pending()))
            nodeEditor->flowEditor->reset(project);
    }
    return {};
}

void Editor::showProjectAssets(const QString &source,QString preferred) {
    project_assets::browse(this,source,[this,source](const project_assets::Entry &entry,const QJsonValue &data) {
        if (source!=project) return;
        if (entry.kind=="sprite" && data.isString()) {
            if(tileWorkspace && scene.tiles->beatmap.isEmpty())tileWorkspace->openLibrary(project,data.toString());
            else statusBar()->showMessage("Open a tile map to use this artwork.",5000);
        } else if (studio_tracker::isSequence(entry.path)) {
            audioPanel->open();
            audio->openMidi(QFileInfo(project).absoluteDir().filePath(entry.path),data=="sound");
        } else if (entry.kind=="music" || entry.kind=="sound") {
            audio->openTrack({data.toString(),entry.kind=="sound"});
            audioPanel->open();
        } else if (entry.kind=="group" || entry.kind=="behavior") {
            nodePanel->open();
            nodeEditor->showLibrary();
        } else {
            Asset asset;
            QString error;
            if (!unpackAsset(data.toObject(),asset,error)) {QMessageBox::warning(this,"Project Assets",error);return;}
            library.insert(asset.key(),asset);
            refreshAssets(asset.key());
            openLibrary();
            assetBrowser->findAsset(asset.name);
        }
    },[this,source](const QJsonObject &request,QJsonObject &result)->QString {
        if(request["operation"]=="sharedClips") {
            if(source!=project)return "Open this project first.";
            QJsonValue data;
            auto issue=project_assets::Store(QFileInfo(source).absoluteDir()).read(request["id"].toString(),data);
            if(!issue.isEmpty())return issue;
            currentClipId.clear();
            showSharedClips({data.toString(),request["kind"]=="sound"});
            return {};
        }
        return manageAsset(source,request,result);
    },preferred);
}

void Editor::upgradeProject() {
    if (project.isEmpty() || !project_assets::projectId(project).isEmpty()) return;
    if (isWindowModified() || nodeEditor->pending() || pendingRoomTool() || stop->isEnabled()) {
        statusBar()->showMessage("Stop Play and finish current edits before upgrading the saved project.",6000);
        return;
    }
    const auto source=QFileInfo(project).absoluteDir();
    const auto folder=QFileDialog::getSaveFileName(this,"Upgrade Project · Name a new project folder",
        source.absolutePath()+"-upgraded");
    if (folder.isEmpty()) return;
    QString manifest;
    const auto error=project_assets::upgrade(project,folder,library,manifest);
    if (!error.isEmpty()) {QMessageBox::warning(this,"Upgrade Project",error);return;}
    openDocument(manifest);
    if (project==manifest) statusBar()->showMessage("Opened the upgraded copy. The original project is still available.",6000);
}

QString Editor::writeProjectArchive(const QString &path,const QStringList &files,bool includeRecovery,bool preview) {
    if(project.isEmpty() || !path.endsWith(".zip",Qt::CaseInsensitive))return "Choose a project and a ZIP file.";
    if(!includeRecovery) {
        if(recovered || isWindowModified())return "Save the project or include the recovered room first.";
        return GamePackage::archiveProject(path,project,files,{},{},preview);
    }
    if(!recovered || scene.adventure.isEmpty())return "Recover an adventure room first.";
    if(QFileInfo::exists(path) || QFileInfo(path).isSymLink())return "Choose a new ZIP for the recovered game.";
    if(!nodeEditor->draftData().isEmpty() || nodeEditor->cuts->pending())
        return "Apply or discard pending editor drafts before archiving the recovered room.";
    const auto owner=project_assets::projectId(project);
    const auto room=relativeProjectScene(project,file);
    if(owner.isEmpty() || owner!=recovery.projectId() || !files.contains(room))
        return "The original project or room has changed. Check the recovery source.";
    QFile source(file);
    if(!source.open(QIODevice::ReadOnly) || source.size()>32*1024*1024)return "Cannot read the original room.";
    const auto saved=QJsonDocument::fromJson(source.readAll()).object();
    if(saved["assetProject"]!=owner || saved["sceneVersion"]!=12 ||
       saved["adventure"].toObject()["id"]!=scene.adventure["id"])
        return "The original room has been replaced.";
    // Adventure scenes store their graph inline. Encode only the room in memory.
    // The archive streams the other rooms and artwork from their original paths.
    auto bytes=serialize(scene,library);
    const auto error=project_assets::Store(QFileInfo(project).absoluteDir()).encodeScene(bytes,owner,QFileInfo(file).completeBaseName());
    if(!error.isEmpty())return error;
    return GamePackage::archiveProject(path,project,files,room,bytes,preview);
}

void Editor::archiveProject() {
    const bool includeRecovery=recovered && !scene.adventure.isEmpty();
    if (!includeRecovery && isWindowModified()) {
        if (QMessageBox::question(this,"Archive Project","Save the current scene before archiving the project?",
            QMessageBox::Save|QMessageBox::Cancel)!=QMessageBox::Save || !save(false) || project.isEmpty()) return;
    }
    const auto files = projectScenes(project);
    const QFileInfo source(project);
    if(!includeRecovery) {
        const auto extras=project_assets::projectId(project).isEmpty() ? QStringList{} : project_assets::sources(source.absoluteDir());
        QMessageBox confirm(QMessageBox::Question,"Archive Project",
            QString("Include %1, %2 saved scenes and %3 source files?").arg(source.fileName()).arg(files.size()).arg(extras.size()),
            QMessageBox::Save|QMessageBox::Cancel,this);
        confirm.setTextFormat(Qt::PlainText);
        confirm.setDetailedText((files+extras).join('\n'));
        if (confirm.exec()!=QMessageBox::Save) return;
    }
    const auto path = chooseSavePath(this,"Archive Project",
        source.absoluteDir().filePath(source.completeBaseName()+(includeRecovery?"-recovered.zip":"-project.zip")),"Editable project (*.zip)");
    if (path.isEmpty()) return;
    const auto error = writeProjectArchive(path,files,includeRecovery);
    lastOutput = error.isEmpty() ? path : QString();
    buildLog = error.isEmpty() ? "Editable project archived\n"+path+"\n"+files.join('\n') :
                                 "Archive failed\n"+error;
    showBuildOutput();
}

void Editor::openWorldMap() {
    if(!applyNodes()) return;
    editWorld(this,project,file,scene,library,selected,[this,original=serialize(scene,library)](Scene draft){
        if(original!=serialize(scene,library) || nodeEditor->pending()) {
            statusBar()->showMessage("Scene changed. Reopen World Map to edit the updated scene.",6000);
            return;
        }
        if(serialize(draft,library)==original) return;
        applyWorldMap(std::move(draft));
    });
}

QString Editor::removeProps(bool preview) {
    if(scene.tiles || selection.isEmpty() || selected<0 || nodeEditor->pending() || nodeEditor->designerPending())
        return "Select objects and apply or revert pending edits first.";
    auto draft=scene;
    auto indices=selection.values();
    std::sort(indices.begin(),indices.end(),std::greater<int>());
    bool removingLand=false;
    for(int i:indices) {
        if(i<0 || i>=draft.objects.size() || !draft.objects.at(i).selectable())return "Select unlocked objects.";
        removingLand|=bool(draft.objects.at(i).terrain);
        draft.objects.removeAt(i);
    }
    const auto issue=draft.checkTargets();
    if(!issue.isEmpty())return "Remove or retarget dependent rules and events first. "+issue;
    if(preview)return {};
    const Scene previous=scene;
    beforeEdit("delete selection");
    scene.objects=std::move(draft.objects);
    if(removingLand)resnap(previous);
    selected=std::min(selected,int(scene.objects.size())-1);
    refreshList();
    edit(true);
    return {};
}

QString Editor::removeLevel(const QString &relative,bool preview,QJsonObject &result) {
    auto protectedRoom=king::removeIssue(project,relative);
    if(!protectedRoom.isEmpty() && !project_assets::projectId(project).isEmpty()) return protectedRoom;
    if(project.isEmpty() || stop->isEnabled() || projectPlayer || isWindowModified() || nodeEditor->pending() ||
       nodeEditor->cuts->pending() || nodeEditor->designerPending() || nodeEditor->flowEditor->pending())return "Stop Play and save the project first.";
    if(relative==relativeProjectScene(project,file))return "Open a different level before removing this one.";
    auto issue=project_assets::moveUnused(project,relative,true,preview,result);
    if(issue.isEmpty() && !preview) {
        ++revision;
        levelViews.remove(relative);
        nodeEditor->flowEditor->reset(project);
        updateRooms();
    }
    return issue;
}

void Editor::openProjectBrowser() {
    roomsDock->show();
    roomsDock->raise();
    explorer->setFocus();
}

QJsonObject Editor::reviewCheckpoint(const QJsonObject &args,const QString &root) {
    if(project.isEmpty())return studio_mcp::error("Open a Game Flow project first.");
    if(nodeEditor->pending() || nodeEditor->codePending() || nodeEditor->cuts->pending())
        return studio_mcp::error("Apply or cancel pending node edits first.");
    PlayWorld world;
    auto assets=library;
    auto issue=flow::load(project,file,scene,assets,world,nodeEditor->flowEditor->draft());
    if(!issue.isEmpty())return studio_mcp::error(issue);
    if(world.flow.isEmpty())return studio_mcp::error("Save a Game Flow first.");
    return checkpoint::review(projectInfo(project)["appId"].toString(),checkpoint::schema(world),args,root);
}

void Editor::showBuildOutput() {
    if (!buildWindow) {
        buildWindow = new ToolForm(this);
        connect(buildWindow,&QDialog::finished,this,[this]{buildWindow=nullptr;});
        buildWindow->setObjectName("output");
        buildWindow->setWindowTitle("Build Output");
        auto *layout = new QVBoxLayout(buildWindow);
        buildHistory=new QComboBox;
        buildHistory->setAccessibleName("Build history");
        buildHistory->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        layout->addWidget(buildHistory);
        connect(buildHistory,&QComboBox::currentIndexChanged,buildWindow,[this](int i) {
            buildText->setPlainText(i<=0?buildLog:buildReports.value(i-1));
            outputFolder->setEnabled(i==0 && !lastOutput.isEmpty());
        });
        buildText = new QPlainTextEdit;
        buildText->setReadOnly(true);
        buildText->setPlaceholderText("Build an app or package a game to see its output here.");
        layout->addWidget(buildText);
        auto *review=checkpoint::panel(buildWindow,[this](const QJsonObject &args) {
            const auto paths=QCoreApplication::arguments();
            const auto root=paths.value(1).startsWith("--mcp")?QDir(paths.value(2)).canonicalPath():QString();
            return reviewCheckpoint(args,root);
        });
        layout->addWidget(review);
        auto *toggle=review->findChild<QToolButton *>("CheckpointReview");
        connect(toggle,&QToolButton::toggled,buildHistory,&QWidget::setHidden);
        connect(toggle,&QToolButton::toggled,buildText,&QWidget::setHidden);
        auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close);
        auto *diagnose=buttons->addButton("Problems",QDialogButtonBox::ActionRole);
        connect(diagnose,&QPushButton::clicked,buildWindow,[this]{buildWindow->reject();toolsForRibbon.check->trigger();});
        auto *budget=buttons->addButton("Budget",QDialogButtonBox::ActionRole);
        connect(budget,&QPushButton::clicked,buildWindow,[this]{showBudget();});
        outputFolder = buttons->addButton("Open output folder", QDialogButtonBox::ActionRole);
        connect(outputFolder,&QPushButton::clicked,this,[this] {
            QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(lastOutput).absolutePath()));
        });
        connect(buttons,&QDialogButtonBox::rejected,buildWindow,&QDialog::reject);
        layout->addWidget(buttons);
        connect(toggle,&QToolButton::toggled,buttons,&QWidget::setHidden);
    }
    if(!attempt.isEmpty())buildWindow->findChild<QToolButton *>("CheckpointReview")->setChecked(false);
    if(!buildLog.isEmpty() && !attempt.isEmpty()) {
        if((retryLabel=="Build" || retryLabel=="Install") &&
          (buildLog.contains("Build check passed") || buildLog.contains("Installed and verified") ||
           buildLog.contains("Package ready") || buildLog.contains("App built"))) {
            retryCommand={};lastFailure.clear();externalFailure=false;retryButton->hide();scanProblems();
        }
        buildReports.prepend(attempt+"\n"+buildLog);
        if(buildReports.size()>25) buildReports.removeLast();
        attempt.clear();
    }
    {
        const QSignalBlocker guard(buildHistory);
        buildHistory->clear();
        buildHistory->addItem("Latest result");
        for (const auto &report:buildReports) buildHistory->addItem(report.section('\n',0,0));
    }
    buildText->setPlainText(buildLog);
    outputFolder->setEnabled(!lastOutput.isEmpty());
    toolShelf->showForm(buildWindow);
}

static QStringList buildRooms(const PlayWorld &world,const Library &assets) {
    QStringList report;
    if (!world.flow.isEmpty()) report << QString("Game Flow   %1 nodes").arg(world.flow.size());
    report << "Opening scene   " + world.entry;
    for (auto room=world.rooms.cbegin(); room!=world.rooms.cend(); ++room) {
        const auto &level = room.value();
        const QString content = level.tiles && !level.tiles->beatmap.isEmpty() ? rhythm::summary(*level.tiles) : level.tiles
            ? QString("%1 × %2 tiles, %3 gems").arg(level.tiles->rows.first().size()).arg(level.tiles->rows.size()).arg(level.tiles->gemCount())
            : QString("%1 objects").arg(level.objects.size());
        report << QString("  %1   (%2)").arg(room.key(), content);
        if(level.tiles) {
            const auto check=level.tiles->check(level.tiles->rules);
            if(!check.warning.isEmpty()) report<<"  Warning · "+check.warning;
        } else report<<resourceBudget(level,assets);
    }
    return report;
}

// Include the controls of the reachable levels, even when the opening
// scene belongs to a different engine.
static QJsonObject packageInfo(const QString &project,const PlayWorld &world) {
    auto info=projectInfo(project);
    bool adventure=false,tiles=false,rooms=false;
    int lanes=0;
    for(const auto &level:world.rooms) {
        if(!level.adventure.isEmpty())adventure=true;
        else if(level.tiles) {
            if(level.tiles->beatmap.isEmpty())tiles=true;
            else lanes=qMax(lanes,rhythm::laneCount(level.tiles->beatmap));
        } else rooms=true;
    }
    if(lanes)info["rhythmLanes"]=lanes;
    if(!world.flow.isEmpty()) {
        info["adventure"]=adventure;
        info["hasTileLevels"]=tiles;
        info["has3DLevels"]=rooms;
    }
    return info;
}

void Editor::adventureBuildResult(const QJsonObject &result,bool check,const QString &path) {
    lastOutput.clear();
    if(result.contains("error")) {
        checkRevision=-1;
        buildLog="Build failed\n"+result.value("error").toString();
    } else if(check) {
        checkRevision=revision;
        buildLog=QString("Build check passed\nAdventure rooms   %1\nImages   %2\nPlayer .mpy   %3 bytes")
            .arg(result["rooms"].toInt()).arg(result["images"].toInt()).arg(result["moduleBytes"].toInt());
    } else {
        lastOutput=packagePath=path;
        packageRevision=revision;
        buildLog="Package ready\n"+path;
    }
    if(result.contains("app")) {
        buildLog+="\nGames entry   "+result["app"].toString()+"\nPlayer   "+result["sdPath"].toString()
                  +"\nData   "+result["dataPath"].toString()+"\nSave   "+result["savePath"].toString();
    }
}

void Editor::buildApp(BuildTarget targetKind) {
    if(kingWorkspace && !king::usesFlow(project) && !nodeEditor->flowEditor->draft()) {
        bool check=targetKind==BuildTarget::Check;
        if(!check && targetKind!=BuildTarget::Package) {
            lastOutput.clear();
            buildLog="Use Package Game to build this PicoCalc adventure.";
            showBuildOutput();
            return;
        }
        QString path;
        if(!check) {
            GamePackage::Build preview;
            preview.extension=".mpy";
            preview.standaloneAdventure=true;
            path=chooseSavePath(this,"New PicoCalc package",QFileInfo(project).completeBaseName()+".zip","ZIP (*.zip)",false,
                                preview.paths(projectInfo(project)["appId"].toString()).join('\n'));
            if(path.isEmpty()) return;
        }
        recordBuild(check ? "Check" : "Package");
        auto result=king::projectCommand(project,scene.adventure,{{"operation",check?"check":"build"},{"confirm",true}},path);
        adventureBuildResult(result,check,path);
        if(result.contains("error")) {
            blocked("Build",result["error"].toString(),[this,targetKind]{buildApp(targetKind);});
        }
        statusBar()->showMessage(buildLog.section('\n',0,0)+" · See Build Output",6000);
        showBuildOutput();
        return;
    }
    if(targetKind==BuildTarget::Check) checkRevision=-1;
    recordBuild(targetKind==BuildTarget::Test ? "Device Play" : targetKind==BuildTarget::Check ? "Check" : targetKind==BuildTarget::Device ? "Install" :
        targetKind==BuildTarget::Package ? "Package" : "App");
    if (!applyNodes(false,"Build")) {
        const auto quick=quickPackage;
        retryCommand=[this,targetKind,quick]{QScopedValueRollback<bool> use(quickPackage,quick);buildApp(targetKind);};
        lastOutput.clear();
        const auto issue=nodeEditor->blockingIssue();
        buildLog="Build did not run\n"+(issue.isEmpty() ? QString("Review pending node changes.") : issue);
        showBuildOutput();
        return;
    }
    const bool package = targetKind == BuildTarget::Package;
    const QFileInfo source(project.isEmpty() ? file : project);
    QString name = source.completeBaseName();
    if (name.isEmpty())
        name = targetKind == BuildTarget::AppFile ? QStringLiteral("OneRoom") : QStringLiteral("Untitled");
    const auto settings=projectInfo(project);
    const auto appId=project.isEmpty()?GamePackage::appName(name):settings["appId"].toString();
    const auto targetInfo=GameTarget::read(settings);
    QStringList report{QString("Target   %1").arg(targetInfo.label()),
                       "Source   " + (source.fileName().isEmpty() ? "Current scene" : source.fileName())};
    auto fail = [&](const QString &reason) {
        const bool quick=quickPackage;
        blocked("Build",reason,[this,targetKind,quick]{QScopedValueRollback<bool> use(quickPackage,quick);buildApp(targetKind);});
        qWarning().noquote() << "Build failed:" << reason;
        report << "" << "Build failed" << reason;
        lastOutput.clear();
        buildLog = report.join('\n');
        statusBar()->showMessage("Build failed · See Build Output");
        showBuildOutput();
    };
    QString error;
    Library assets = library;
    PlayWorld world;
    error=project.isEmpty() ? loadPlayWorld({},file,scene,file,scene,assets,world)
                            : flow::load(project,file,scene,assets,world,nodeEditor->flowEditor->draft());
    if (!error.isEmpty()) { fail(error); return; }
    const auto &opening=world.rooms.constFind(world.entry).value();
    report<<buildRooms(world,assets);
    if (targetKind == BuildTarget::Check) {
        report << "" << "Current scene" << sceneStats(scene,library,playView()->lastRenderMs);
        if (!project.isEmpty() && !world.rooms.contains(relativeProjectScene(project,file)))
            report << "The current scene is unreachable from the opening scene and will be omitted.";
    }
    const auto warning = largeRoomWarning(world,assets);
    if (!warning.isEmpty()) {
        report << "" << "Device memory warning" << warning;
        if (targetKind==BuildTarget::Check) {
            report<<"Check incomplete · App generation skipped. Inspect Budget and reduce the active scene.";
            lastOutput.clear();
            buildLog = report.join('\n');
            showBuildOutput();
            return;
        }
        if (QMessageBox::warning(this,"Device memory warning",warning+"\nContinue building anyway?",
            QMessageBox::Yes|QMessageBox::Cancel,QMessageBox::Cancel)!=QMessageBox::Yes) return;
    }
    QStringList bakedAssets;
    const auto game = buildGame(world,assets,error,&bakedAssets,targetKind==BuildTarget::AppFile);
    if (!error.isEmpty()) { fail(error); return; }
    if(!GamePackage::validAppId(appId)) {fail("Invalid app ID. Check Project Settings.");return;}
    if(targetKind!=BuildTarget::AppFile)report<<game.paths(appId);
    report<<game.budget;
    if (!bakedAssets.isEmpty()) {
        report << "" << "Textures baked to face colors" << bakedAssets;
        qInfo().noquote() << "PicoCalc textures baked to face colors:" << bakedAssets.join(", ");
    }
    qInfo() << "Picoware app generated," << game.size() << "bytes";
    if (targetKind == BuildTarget::Check) {
        lastOutput.clear();
        checkRevision=revision;
        report << "" << "Build check passed" << QString("SD app size   %1 bytes").arg(game.size())
               << "Device heap and frame time require testing on hardware.";
        buildLog = report.join('\n');
        showBuildOutput();
        return;
    }
    if (targetKind == BuildTarget::Device || targetKind == BuildTarget::Test) {
        if (!world.target.automatic && world.target.display.id!=3) {
            fail("Install on PicoCalc requires PicoCalc (Pico 2 W) or Automatic. Use Package Game for another board.");
            return;
        }
        const auto app=appId;
        if(targetKind==BuildTarget::Test) {
            if(QCoreApplication::arguments().contains("--mcp") || QCoreApplication::arguments().contains("--mcp-ui")) { fail("Device access is disabled.");return; }
            bool ok=false;
            const auto keys=QInputDialog::getText(this,"Test Installed Game",
                "Enter device keys separated by spaces, e.g. enter j right:500 wait:250. Type colon for the colon key.\n"
                "End with back to test desktop return and relaunch with desktop network checks off.\n"
                "Studio verifies the SD copy, runs it, captures the screen and restarts Picoware.\n"
                "Playing can change game saves.",QLineEdit::Normal,"wait:250",&ok);
            if(!ok) return;
            QString issue;
            const auto ports=picoCalcPorts(issue);
            if(!issue.isEmpty()) { fail(issue);return; }
            const auto port=QInputDialog::getItem(this,"Test Installed Game","Run "+app+" and restart this PicoCalc?",ports,0,false,&ok);
            if(!ok) return;
            const auto digest=game.digest();
            QJsonObject result;
            issue=testInstalledGame(this,app,game,{{"keys",keys},{"port",port},{"digest",digest},{"confirm",true},{"capture",true}},result);
            if(!issue.isEmpty()) {fail(issue);return;}
            report<<"Device Play · "+port<<QString::fromUtf8(QJsonDocument(result["stats"].toObject()).toJson());
            buildLog=report.join('\n');
            lastOutput.clear();
            showBuildOutput();
            QPixmap image;
            image.loadFromData(QByteArray::fromBase64(result["png"].toString().toLatin1()));
            QMessageBox box(QMessageBox::Information,"PicoCalc screen","Device timings are in Build Output.",QMessageBox::Ok,this);
            box.setIconPixmap(image);
            box.exec();
            return;
        }
        if(QCoreApplication::arguments().contains("--mcp") || QCoreApplication::arguments().contains("--mcp-ui")) {
            fail("Device access is disabled.");return;
        }
        const auto install = installOnPicoCalc(this,app,game);
        if (install.cancelled) {attempt.clear();return;}
        if (!install.device.isEmpty()) report << "Device   " + install.device;
        lastOutput.clear();
        if (install.error.isEmpty()) {
            report << "" << "Installed and verified" << "Both SD checksums matched. Use Build → Test Installed Game… for a separate launch check." << "SD game   " + QString::fromLatin1(GamePackage::gamesDir) + app + game.extension + " and " + app + ".dat"
                   << "Open " + app + " under Applications → Games.";
            statusBar()->showMessage("Installed. Open " + app + " under Applications → Games.");
        } else {
            qWarning().noquote() << "Device install failed:" << install.error;
            report << "" << "Install incomplete" << install.error;
            blocked("Install",install.error,[this]{buildApp(BuildTarget::Device);});
            statusBar()->showMessage("Install incomplete · See Build Output");
        }
        buildLog = report.join('\n');
        showBuildOutput();
        return;
    }
    const auto suggested = package ? name + ".zip" : appId + ".py";
    QString output;
    if(quickPackage && package) {
        QSettings prefs("PicoGameEngine","SceneStudio");prefs.beginGroup("packages");
        auto profile=prefs.value("active").toString();
        auto path=prefs.value(studio_commands::key(profile)).toString();
        if(!profile.isEmpty() && QDir(path).exists()) {
            output=QDir(path).filePath(suggested);
            if(QFileInfo::exists(output) && QMessageBox::question(this,"Replace package","Replace "+output+"?\n"+game.paths(appId).join('\n'),QMessageBox::Yes|QMessageBox::Cancel,QMessageBox::Cancel)!=QMessageBox::Yes)return;
            report<<"Profile   "+profile;
        }
    }
    auto builds=project_assets::directory(project,"builds");
    if(output.isEmpty()) output = chooseSavePath(this, (package ? "Package Game — " : "Build app — ")+world.target.label(),
        (builds.isEmpty() ? source.absoluteDir() : QDir(builds)).filePath(suggested), package ? "Game packages (*.zip)" : "Picoware apps (*.py)", !package,package?game.paths(appId).join('\n'):QString());
    if (output.isEmpty()) {attempt.clear();return;}
    const QFileInfo target(output);
    const QString app = package ? appId : target.completeBaseName();
    error = package ? GamePackage::write(output,app,game,opening.tiles.has_value(),opening.arena.has_value(),packageInfo(project,world),!world.flow.isEmpty()) : writeBytesToFile(output,game.module);
    if (!error.isEmpty()) { fail("Cannot write "+output + ": " + error); return; }
    report << "" << (package ? "Package ready" : "App built")
           << QString("SD game   %1%2%3 (%4 bytes)").arg(GamePackage::gamesDir,app,game.extension).arg(game.module.size());
    if (package) report << "SD data   "+app+".dat" << "Install instructions   README.txt";
    report << "Saved to   " + QDir::toNativeSeparators(output);
    lastOutput = output;
    if(package) {packageRevision=revision;packagePath=output;}
    if(package && quickPackage && !QDesktopServices::openUrl(QUrl::fromLocalFile(target.absolutePath())))
        report<<"Could not open the folder. Use the saved path above.";
    buildLog = report.join('\n');
    statusBar()->showMessage((package ? "Packaged " : "Built ") + output);
    showBuildOutput();
}

void Editor::openScene(const QString &path, const QString &manifest, bool changeOpening) {
    if(changeOpening) {
        auto issue=king::openingIssue(manifest,relativeProjectScene(manifest,path));
        if(!issue.isEmpty()) {QMessageBox::information(this,"Opening scene",issue);return;}
    }
    if (changeOpening && QFileInfo(file) == QFileInfo(path)) {
        if (applyNodes() && updateManifest(manifest, "openingScene", relativeProjectScene(manifest, path)))
            nodeEditor->flowEditor->reset(project);
        return;
    }
    // Saving a modified scene while reopening it must happen before the file is read.
    const bool reopening = QFileInfo(file) == QFileInfo(path);
    if (reopening && !canReplace()) return;
    Scene incoming;
    Library incomingLibrary = library;
    QString assetManifest;
    const auto error = readSceneFile(path, incomingLibrary, incoming,&assetManifest);
    if (!error.isEmpty()) {
        if(!assetManifest.isEmpty() && error.contains("project asset",Qt::CaseInsensitive)) {
            QMessageBox box(QMessageBox::Warning,"Open scene",error,QMessageBox::Cancel,this);
            auto *repair=box.addButton("Project Assets…",QMessageBox::ActionRole);
            box.exec();
            if(box.clickedButton()==repair)showProjectAssets(assetManifest);
        } else QMessageBox::warning(this, "Open scene", error);
        return;
    }
    if (!reopening && !canReplace())
        return;
    if (changeOpening && !updateManifest(manifest, "openingScene", relativeProjectScene(manifest, path))) return;
    library = std::move(incomingLibrary);
    refreshAssets();
    const auto owner=assetManifest.isEmpty() ? manifest : assetManifest;
    if (!assetManifest.isEmpty()) {
        const auto issue=project_assets::prepare(QFileInfo(assetManifest).absoluteDir());
        if (!issue.isEmpty()) statusBar()->showMessage(issue,6000);
    }
    setDocument(std::move(incoming), path, owner);
    qInfo().noquote() << "Scene opened:" << QFileInfo(path).fileName();
}
static QByteArray sceneFileHash(const QString &path) {
    if(path.isEmpty())return {};
    QFile disk(path);
    QCryptographicHash hash(QCryptographicHash::Sha256);
    if(!disk.open(QIODevice::ReadOnly) || disk.size()>32*1024*1024 || !hash.addData(&disk))return {};
    return hash.result();
}

bool Editor::sceneChangedOnDisk() const {
    return !file.isEmpty() && !recovered && sceneFileHash(file)!=savedSceneHash;
}

void Editor::setDocument(Scene incoming, const QString &path, const QString &manifest) {
    if(!manifest.isEmpty() && manifest==project)rememberView();
    else levelViews.clear();
    audio->stagedSources={};
    scene = std::move(incoming);
    layoutView->frameContents();
    file = path;
    savedSceneHash=sceneFileHash(file);
    if (scene.tiles) scene.tiles->saveFile=file;
    project = manifest;
    rememberDocument(project.isEmpty() ? file : project);
    resetScene();
    restoreView();
    setWindowModified(nodeEditor->pending() || nodeEditor->designerPending());
    title();
}
bool Editor::save(bool choose,QString *failure) {
    auto fail=[&](QString message) {
        if(failure)*failure=message;
        else blocked("Save",message,[this]{save(true);});
        return false;
    };
    const auto conflict=QStringLiteral("Cannot write this scene because the file changed on disk. Use Save as… to keep both copies.");
    if(!choose && sceneChangedOnDisk())return fail(conflict);
    if(nodeEditor->designerPending()) {
        designerPanel->open();
        statusBar()->showMessage("Choose Use layers or Cancel in UI Designer before saving.",6000);
        return false;
    }
    if (!applyNodes(!openingFlowLevel,choose?"Save as":"Save")) return false;
    QString path = file;
    if(recovered && !path.isEmpty()) {
        const QFileInfo original(path);
        path=original.absoluteDir().filePath(original.completeBaseName()+"-recovered.picoscene");
    }
    if (choose || recovered || path.isEmpty())
        path = chooseSavePath(this, "Save scene", path, "Pico scenes (*.picoscene)");
    if (path.isEmpty())
        return false;
    if(recovered && (QFileInfo::exists(path) || QFileInfo(path).isSymLink() || QFileInfo(path)==QFileInfo(file))) {
        statusBar()->showMessage("Choose a new file for the recovered scene.",6000);
        return false;
    }
    const bool current=!file.isEmpty() && (path==file || QFileInfo(path)==QFileInfo(file));
    if(current && sceneChangedOnDisk())return fail(conflict);
    auto bytes = serialize(scene, library);
    const auto id=project_assets::projectId(project);
    if (!id.isEmpty()) {
        const auto root=QFileInfo(project).absoluteDir();
        const auto directory=QFileInfo(path).absoluteDir().canonicalPath();
        const auto relative=QDir(root.canonicalPath()).relativeFilePath(directory);
        if (!directory.isEmpty() && relative!=".." && !relative.startsWith("../") && !QDir::isAbsolutePath(relative)) {
            auto error=project_assets::Store(root).encodeScene(bytes,id,QFileInfo(path).completeBaseName());
            if(error.isEmpty() && current)error=project_assets::retainClipLinks(project,file,scene.nodeLayout,&bytes);
            if (!error.isEmpty()) return fail(error);
        }
    }
    if (bytes.size() > 32 * 1024 * 1024)return fail("The embedded scene exceeds 32 MiB.");
    auto issue=writeBytesToFile(path,bytes);
    if(!issue.isEmpty())return fail("Cannot write "+path+". "+issue);
    qInfo().noquote() << "Scene saved:" << QFileInfo(path).fileName() << bytes.size() << "bytes";
    finishSave(path);
    return true;
}
void Editor::finishSave(const QString &path) {
    if (!project.isEmpty() && relativeProjectScene(project, path).isEmpty()) {
        project.clear();
        audio->setProject({});
        toolShelf->clearTools();
        nodeEditor->flowEditor->reset({});
        // Rebind the available destinations and clipboard without discarding the graph.
        showSelection(selected);
    }
    file = path;
    savedSceneHash=sceneFileHash(file);
    if (scene.tiles) scene.tiles->saveFile=file;
    bindAudio();
    recovered = false;
    recovery.clear();
    rememberDocument(project.isEmpty() ? file : project);
    if(gestureEdit)history.push(gestureEdit.release());
    history.setClean();
    setWindowModified(false);
    title();
    refreshHealth();
    updateRooms();
    if(retryLabel.startsWith("Save")) {
        lastFailure.clear();retryCommand={};externalFailure=false;retryButton->hide();scanProblems();
    }
    statusBar()->showMessage("Scene saved", 2000);
}
void Editor::exportHeader() {
    const QString task="Export C++ header";
    if (const auto issue=graphDraftIssue(); !issue.isEmpty()) {
        nodePanel->open();
        blocked(task,issue,[this]{exportHeader();});
        return;
    }
    if (retryLabel==task && retryCommand) {
        lastFailure.clear();retryCommand={};externalFailure=false;retryButton->hide();scanProblems();
    }
    QString path =
        chooseSavePath(this, task, "level.hpp", "C++ header (*.hpp)");
    if (path.isEmpty())
        return;
    const QFileInfo target(path);
    QString error;
    HeaderStats stats;
    const auto bytes=generateHeader(scene,library,target.completeBaseName(),&stats);
    if (bytes.isEmpty()) error="Could not generate the 3D scene header.";
    else if (writeMaterials(target.absolutePath(), scene, library, error))
        error = writeBytesToFile(path, bytes);
    if (error.isEmpty()) {
        lastOutput = path;
        buildLog = "C++ header exported\n" + stats.summary() + "\nSaved to   " + QDir::toNativeSeparators(path);
        qInfo().noquote() << "C++ header exported:" << target.fileName();
        statusBar()->showMessage("Exported " + target.fileName(), 3000);
    } else {
        lastOutput.clear();
        buildLog = "C++ header export failed\n" + path + "\n" + error;
        qWarning().noquote() << "C++ header export failed:" << error;
        statusBar()->showMessage("Export failed · See Build Output");
    }
    showBuildOutput();
}
#include "editor_shared_audio.hpp"
#include "editor_tile_project.hpp"
#ifndef STUDIO_TESTS
#include "editor_mcp.hpp"
int main(int argc, char **argv) {
    QApplication app(argc, argv);
    app.setApplicationName("Pico Scene Studio");
    app.setApplicationVersion(STUDIO_VERSION);
    app.setWindowIcon(QIcon(":/packaging/studio.png"));
    const auto paths = app.arguments().mid(1);
    if (paths == QStringList{"--version"}) {
        QTextStream(stdout) << "Pico Scene Studio " << app.applicationVersion() << Qt::endl;
        return 0;
    }
    StudioLog::start(QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation));
    if (paths == QStringList{"--king"}) {
        king::open(nullptr);
        return 0;
    }
    Editor editor;
    if (paths.value(0)=="--mcp" || paths.value(0)=="--mcp-ui" || paths.value(0)=="--mcp-device") {
        const auto root=QDir(paths.value(1)).canonicalPath();
        if(paths.size()!=2 || paths.value(1).isEmpty() || root.isEmpty() || QDir(root).isRoot() || !QFileInfo(root).isDir()) {
            std::fprintf(stderr,"Usage: pico-scene-studio (--mcp|--mcp-ui|--mcp-device) WORKSPACE_DIRECTORY\n");
            return 2;
        }
        editor.mcpDevice=paths.first()=="--mcp-device";
        const bool interactive=paths.first()=="--mcp-ui";
        editor.mcpLocal=interactive;
        editor.show();
        editor.statusBar()->showMessage("MCP workspace · "+root);
        studio_mcp::serve(&editor,[&](const QString &name,const QJsonObject &args){
            auto result=editor.tool(name,args,root);
            editor.statusBar()->showMessage("MCP · "+name+(result.contains("error")?" · "+result["error"].toString():""),3000);
            return result;
        },interactive);
        return app.exec();
    }
    if (paths == QStringList{"--check-rtmidi"})
        return studio_midi::rtMidiReady(studio_midi::ports()) ? 0 : 1;
    if (paths == QStringList{"--check-install"}) {
        QString error;
        const auto game = buildPicoCalcApp(starterWorld(Starter::Exploration),readLibrary(),error);
        return game.isEmpty() || !error.isEmpty() || !QFile::exists(":/help/00-start.html") ||
               !QFile::exists(":/packaging/studio.png") || !QFile::exists(":/scene/bridge.zip") ||
               !QFile::exists(":/scene/blender_session.py") ? 1 : 0;
    }
    if (paths.size() == 1 && (paths.first().endsWith(".picoscene", Qt::CaseInsensitive) ||
                              paths.first().endsWith(".picoproject", Qt::CaseInsensitive)))
        editor.openDocument(paths.first());
    else if (!paths.isEmpty())
        editor.importFiles(paths);
    editor.show();
    if (paths.isEmpty()) QTimer::singleShot(0,&editor,[&editor]{editor.welcome(true);});
    return app.exec();
}
#endif
