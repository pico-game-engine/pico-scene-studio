#include "asset_names.hpp"
#include "saved_items.hpp"
#include "tool_form.hpp"
#include "studio_icons.hpp"
#include "save_path.hpp"
#include "blender.hpp"
#include "studio_log.hpp"
#include "asset_workspace.hpp"
#include "sprite_studio.hpp"
#include "asset_generator.hpp"
#include "generator_nodes.hpp"
#include <QScopedValueRollback>
#include <QSplitter>
#include <QGridLayout>
#include "ribbon.hpp"
#include <QCompleter>
#include <QClipboard>
#include <QJsonDocument>
#include <QJsonArray>
#include <QContextMenuEvent>

#include <QRandomGenerator>
#include <QScrollBar>
#include <QSlider>
#include <QStyleOptionSlider>
#include <QWheelEvent>
#include "command_strip.hpp"
#include "asset_icons.hpp"
#include "mesh_operations.hpp"
#include "asset_catalog.hpp"
#include <QActionGroup>
#include "canvas_panel.hpp"
#include "help_reader.hpp"
#include <QApplication>
#include <QButtonGroup>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDockWidget>
#include <QMenuBar>
#include <QSettings>
#include <QStatusBar>
#include <QCheckBox>
#include <QColorDialog>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QImageReader>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QSaveFile>
#include <QScopeGuard>
#include <QScrollArea>
#include <QStackedWidget>
#include <QTabBar>
#include <QTabWidget>
#include <QVBoxLayout>
#include <QtMath>
#include <cmath>
#include <utility>

namespace author {
namespace {
QHBoxLayout *row(QBoxLayout *parent) {
    auto *r = new QHBoxLayout;
    r->setSpacing(4);
    parent->addLayout(r);
    return r;
}
template <class F> QPushButton *button(QBoxLayout *layout, QString text, F fn) {
    auto *b = new QPushButton(text);
    layout->addWidget(b);
    QObject::connect(b, &QPushButton::clicked, b, fn);
    return b;
}
// Keep the transform labels visible before secondary commands expand.
template <class F> QPushButton *command(QBoxLayout *row, const QIcon &glyph, QString text, int expandAt, F fn) {
    auto *b = new CompactCommand(glyph, text);
    b->setAccessibleName(text);
    if (expandAt) b->setProperty("expandAt", expandAt);
    row->addWidget(b);
    QObject::connect(b, &QPushButton::clicked, b, fn);
    return b;
}
QToolButton *actionButton(QBoxLayout *row, QAction *action) {
    auto *b = new QToolButton;
    b->setDefaultAction(action);
    b->setFocusPolicy(Qt::NoFocus);
    b->setAccessibleName(action->text());
    row->addWidget(b);
    return b;
}
QToolButton *iconMenu(QHBoxLayout *row, QMenu *menu, Icon glyph) {
    auto *b = menuButton(menu->title(), menu, icon(glyph));
    b->setToolButtonStyle(Qt::ToolButtonIconOnly);
    b->setToolTip(menu->title());
    b->setAccessibleName(menu->title());
    row->addWidget(b);
    return b;
}
template <class F> QAction *panelCommand(QMenu *menu, QBoxLayout *row, QString text, F fn) {
    auto *b = button(row, text, fn);
    auto *action = menu->addAction(text, b, &QPushButton::click);
    QObject::connect(action, &QAction::changed, b, [action, b] { b->setEnabled(action->isEnabled()); });
    return action;
}
QLabel *label(QBoxLayout *layout, QString text) {
    auto *l = new QLabel(text);
    l->setWordWrap(true);
    l->setTextFormat(Qt::PlainText);
    layout->addWidget(l);
    return l;
}
void title(QVBoxLayout *layout, QString text) {
    auto *l = label(layout, text);
    auto f = l->font();
    f.setBold(true);
    l->setFont(f);
    l->setContentsMargins(0, 5, 0, 1);
}
QComboBox *combo(QBoxLayout *layout, QStringList items, QString name) {
    auto *c = new QComboBox;
    c->addItems(items);
    layout->addWidget(c);
    c->setAccessibleName(name);
    c->setToolTip(name);
    c->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    c->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    c->setFocusPolicy(Qt::StrongFocus);
    return c;
}
QCheckBox *check(QBoxLayout *layout, QString name, bool active = false) {
    auto *c = new QCheckBox(name);
    layout->addWidget(c);
    c->setChecked(active);
    c->setFocusPolicy(Qt::StrongFocus);
    return c;
}
QDoubleSpinBox *numberBox(QString text, double initial, double min, double max, int decimals) {
    auto *s = new QDoubleSpinBox;
    s->setDecimals(decimals);
    s->setRange(min, max);
    s->setValue(initial);
    s->setSingleStep(decimals ? .1 : 1);
    s->setMinimumWidth(75);
    s->setMaximumWidth(110);
    s->setKeyboardTracking(false);
    s->setAccessibleName(text);
    s->setFocusPolicy(Qt::StrongFocus);
    return s;
}
QDoubleSpinBox *number(QBoxLayout *layout, QString text, double initial = 0, double min = -1000000,
                       double max = 1000000, int decimals = 3) {
    auto *h = row(layout);
    auto *l = label(h, text);
    l->setWordWrap(false);
    h->addStretch();
    auto *s = numberBox(text,initial,min,max,decimals);
    h->addWidget(s);
    return s;
}
QVBoxLayout *panel(QStackedWidget *stack) {
    auto *scroll = new QScrollArea;
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    auto *body = new QWidget;
    scroll->setWidget(body);
    auto *v = new QVBoxLayout(body);
    v->setContentsMargins(9, 5, 9, 9);
    v->setSpacing(5);
    stack->addWidget(scroll);
    return v;
}
const QStringList sides{"8", "16", "32", "64", "96", "128"}, directions{"1", "4", "8"}, axes{"X", "Y", "Z"};
QImage blank(int n) {
    QImage result(n, n, QImage::Format_ARGB32);
    result.fill(Qt::transparent);
    return result;
}
bool confirm(QWidget *host, QString message) {
    return QMessageBox::question(host, "Asset Editor", message, QMessageBox::Yes | QMessageBox::Cancel,
                                 QMessageBox::Cancel) == QMessageBox::Yes;
}
} // namespace
Workspace::Workspace(QWidget *host, const Library &source, QString key, int object)
    : QMainWindow(host), library(source), initialKey(key), instance(object) {
    setWindowFlags(Qt::Widget);
    setObjectName("AssetWorkspace");
    setAutoFillBackground(true);
    setFocusPolicy(Qt::StrongFocus);
    setDockNestingEnabled(true);
    canvas = new Canvas(this);
    setCentralWidget(canvas);
    auto *file = menuBar()->addMenu("&File");
    auto *fresh = file->addAction(icon(Icon::New), "New", this, [this] {
        if (!discard()) return;
        const bool keepGenerator = state.generating();
        load(nullptr);
        if (keepGenerator) {
            state.blankGenerator = true;
            updateUi();
            toolsPanel->open();
            inspector->open();
        }
    });
    auto *generate = file->addAction(icon(Icon::Mesh), "Generate Asset…", this, &Workspace::startGenerator);
    auto *libraryTools=new ToolShelf(this,"Library");
    auto *open = file->addAction(icon(Icon::Open), "Open Library Asset…", this, [this] {
        auto &dialog=*new ToolForm(this);
        dialog.setWindowTitle("Open Library Asset");
        auto *body = new QVBoxLayout(&dialog);
        auto *browser = new AssetCatalog(false, libraryWarnings); // Walkable surfaces use the Terrain Editor.
        body->addWidget(browser);
        browser->assets->setDragEnabled(false);
        browser->refresh(library, currentKey);
        auto *buttons = new QDialogButtonBox(QDialogButtonBox::Open | QDialogButtonBox::Cancel);
        body->addWidget(buttons);
        auto *accept = buttons->button(QDialogButtonBox::Open);
        accept->setAutoDefault(false);
        accept->setEnabled(browser->assets->currentItem() != nullptr);
        if (destination) {
            browser->enableMenu(*destination, [this,&dialog](QMenu &menu, const QString &key) {
                menu.setDefaultAction(menu.addAction(icon(Icon::Open), "Open", &dialog, &QDialog::accept));
                if(key!="terrain" && destination->contains(key) && !destination->value(key).terrain &&
                   destination->value(key).billboard.isEmpty())
                    menu.addAction("Create 2D animation…",&dialog,[this,&dialog,key]{
                        sprites::start(&dialog,*destination,{},key);
                    });
            });
        }
        connect(browser->assets, &QListWidget::currentItemChanged, accept,
                [accept](QListWidgetItem *item) { accept->setEnabled(item != nullptr); });
        connect(browser->assets, &QListWidget::itemActivated, &dialog, &QDialog::accept);
        connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
        connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
        dialog.resize(380, 480);
        browser->focusSearch();
        connect(&dialog,&QDialog::accepted,this,[this,browser]{
            auto it = library.constFind(browser->assets->currentKey());
            if (it != library.cend() && discard()) load(&it.value(), it.key());
        });
        dialog.present();
    });
    open->setEnabled(!library.isEmpty());
    blenderAction = file->addAction(blenderIcon(), "Edit in Blender…", this, &Workspace::editInBlender);
    file->addSeparator();
    projectAction = file->addAction(icon(Icon::Save), "Save Project…", this, [this] { exportFile(true); });
    libraryAction = file->addAction(viewportIcon(ViewportIcon::Library), "Save to Library", this, &Workspace::saveAsset);
    libraryAction->setShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_S));
    exportAction = file->addAction(icon(Icon::Export), "Export…", this, [this] { exportFile(false); });
    file->addSeparator();
    file->addAction("Return to Scene", this, [this] { leave(); });
    auto *edit = menuBar()->addMenu("&Edit");
    undo = edit->addAction(icon(Icon::Undo), "Undo", this, [this] { history(false); });
    redo = edit->addAction(icon(Icon::Redo), "Redo", this, [this] { history(true); });
    undo->setShortcuts(QKeySequence::Undo);
    redo->setShortcuts(QKeySequence::Redo);
    for (auto *action : {undo, redo})
        action->setToolTip(action->text() + " (" + action->shortcut().toString(QKeySequence::NativeText) + ")");
    auto *viewMenu = menuBar()->addMenu("&View");
    auto *help = menuBar()->addMenu("&Help");
    showGuide = help->addAction("Asset Editor Guide", this, [this] {
        if (!guide)
            guide = new CanvasPanel(this, "Help", "AssetHelp", createHelpReader(this, "24-asset-editor.html"),
                                    CanvasPanel::Position::Help);
        guide->open();
    });
    showGuide->setShortcut(QKeySequence::HelpContents);
    StudioLog::addMenuActions(help);
    projectAction->setShortcut(QKeySequence::Save);
    auto *document = new QWidget;
    auto *top = new QHBoxLayout(document);
    top->setContentsMargins(0, 1, 6, 1);
    top->setAlignment(Qt::AlignRight);
    top->setSpacing(3);
    for (auto *action : {fresh, open, projectAction, exportAction, blenderAction})
        actionButton(top, action);
    top->addSpacing(5);
    for (auto *action : {undo, redo})
        actionButton(top, action);
    top->addSpacing(8);
    heading = label(top, "Asset Editor");
    heading->setObjectName("PanelHeading");
    heading->setWordWrap(false);
    heading->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Preferred);
    name = new QLineEdit;
    name->setAccessibleName("Asset name");
    name->setMaxLength(255);
    name->setFixedWidth(185);
    top->addWidget(name);
    apply = combo(top, {"Save as new asset"}, "Apply changes");
    apply->setFixedWidth(fontMetrics().horizontalAdvance("Apply to all matching objects") + 42);
    if (instance >= 0) {
        apply->addItems({"Apply to this object", "Apply to all matching objects"});
        apply->setCurrentIndex(1);
        apply->setToolTip("Only matching unlocked free props in this scene are updated.");
    }
    back = new QToolButton;
    back->setText("Return to Scene");
    back->setToolTip(back->text());
    back->setAccessibleName(back->text());
    back->setIcon(icon(Icon::Return));
    back->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    connect(back, &QToolButton::clicked, this, [this] { leave(); });
    top->addWidget(back);
    menuBar()->setCornerWidget(document);
    auto *root = new QWidget;
    auto *bar = new QHBoxLayout(root);
    bar->setContentsMargins(4, 3, 4, 3);
    bar->setSpacing(3);
    camera = combo(
        bar,
        {"Perspective", "Orthographic", "Top", "Left", "Front", "Quad View", "Right", "Back", "Bottom", "Isometric"},
        "Camera");
    camera->setFixedWidth(fontMetrics().horizontalAdvance("Orthographic") + 35);
    direction = combo(bar, {}, "Billboard direction");
    direction->setFixedWidth(camera->width());
    connect(direction, &QComboBox::currentIndexChanged, this, [this](int i) {
        if (!syncing && i >= 0) {
            state.direction = i;
            updateUi();
        }
    });
    connect(camera, &QComboBox::currentIndexChanged, this, [this](int i) {
        canvas->view = i;
        canvas->imageActive = false;
        canvas->update();
    });
    auto *pages = commandTabs(bar, tabs);
    for (auto text : {"Model", "Texture", "Animation", "Billboard"})
        tabs->addTab(text);
    bar->addStretch();
    bar->addWidget(commandDivider());
    save = new QToolButton;
    save->setObjectName("play");
    connect(save, &QToolButton::clicked, libraryAction, &QAction::trigger);
    save->setIcon(viewportIcon(ViewportIcon::Library, true));
    save->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    bar->addWidget(save);
    bar->addWidget(commandDivider());
    auto *panels = viewMenu->addMenu("Panels");
    panelButton = menuButton("Panels", panels, icon(Icon::Panels));
    panelButton->setToolTip("Panels");
    bar->addWidget(panelButton);
    auto *commands = addToolBar("Asset tools");
    commands->setObjectName("AssetTools");
    commands->setMovable(false);
    commands->addWidget(root);

    auto *toolsBody = new QWidget;
    auto *column = new QVBoxLayout(toolsBody);
    column->setContentsMargins(0, 0, 0, 0);
    column->setSpacing(0);
    colors = new QWidget;
    auto *palette = new QVBoxLayout(colors);
    palette->setContentsMargins(9, 8, 9, 0);
    auto *colorRow = row(palette);
    swatch = button(colorRow, "Color…", [this] {
        auto c = QColorDialog::getColor(QColor::fromRgb(ink), this, "Paint color");
        if (c.isValid()) chooseColor(c.rgb());
    });
    auto *swatches = row(palette);
    swatches->setSpacing(2);
    for (QRgb c : {0x172b38u, 0x596473u, 0xa9bbc0u, 0xffffffu, 0xe45648u, 0xeb9639u, 0xffd25au, 0x8cc954u, 0x2da88du,
                   0x4295deu, 0x644dabu, 0xcb6594u}) {
        auto *b = button(swatches, "", [this, c] { chooseColor(c); });
        b->setAccessibleName(QColor(c).name());
        b->setToolTip(QColor(c).name());
        b->setFixedSize(15, 18);
        b->setStyleSheet("background:" + QColor(c).name() + ";border:1px solid #718189;border-radius:3px;");
    }
    column->addWidget(colors);
    left = new QStackedWidget;
    right = new QStackedWidget;
    column->addWidget(left);
    auto *modelTools = panel(left);
    modelUi(commandPage(pages), modelTools, panel(right));
    pixelsUi(commandPage(pages), panel(left), panel(right), false);
    animationUi(commandPage(pages), panel(left), panel(right));
    pixelsUi(commandPage(pages), panel(left), panel(right), true);
    toolsPanel = new CanvasPanel(this, "Tools", "AssetToolsPanel", toolsBody, CanvasPanel::Position::Browser);
    inspector = new CanvasPanel(this, "Inspector", "AssetInspector", right, CanvasPanel::Position::Inspector);
    for (auto *panel : {toolsPanel, inspector}) {
        panels->addAction(panel->toggleAction());
        connect(panel->toggleAction(), &QAction::toggled, canvas, qOverload<>(&QWidget::update));
    }
    panels->addAction(libraryTools->panel->toggleAction());
    panels->addSeparator();
    panels->addAction("Restore Default Layout", this, &Workspace::resetPanels);
    context = new QToolButton(canvas);
    context->setObjectName("CanvasContext");
    context->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    connect(context, &QToolButton::clicked, this, [this] {
        QMenu menu(context);
        for (auto *panel : {toolsPanel, inspector})
            menu.addAction(panel->windowTitle(), panel, &CanvasPanel::open);
        menu.exec(context->mapToGlobal(QPoint(0, context->height())));
    });
    auto *nav = new QToolBar("Asset view tools");
    nav->setIconSize(QSize(22, 22));
    nav->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Preferred);
    canvasOverlays(canvas, context, nav);
    shapeControls(generate);
    orbit = nav->addAction(icon(Icon::Orbit), "Orbit");
    panView = nav->addAction(icon(Icon::Pan), "Pan");
    auto *navigation = new QActionGroup(this);
    navigation->setExclusionPolicy(QActionGroup::ExclusionPolicy::ExclusiveOptional);
    for (auto *action : {orbit, panView}) {
        action->setCheckable(true);
        navigation->addAction(action);
        viewMenu->addAction(action);
        connect(action, &QAction::toggled, this, [this] {
            // Suspend the edit tool during navigation. Restore it without resetting transform inputs.
            if (orbit->isChecked() || panView->isChecked()) {
                if (orbit->isChecked()) canvas->imageActive = false;
                if (auto *button = tools->checkedButton()) {
                    suspendedTool = tools->checkedId();
                    tools->setExclusive(false);
                    button->setChecked(false);
                    tools->setExclusive(true);
                }
            } else {
                if (!tools->checkedButton() && suspendedTool >= 0) {
                    QSignalBlocker blocker(tools);
                    tools->button(suspendedTool)->setChecked(true);
                }
                suspendedTool = -1;
            }
            updateContext();
            canvas->update();
            canvas->setFocus();
        });
    }
    orbit->setToolTip("Orbit · Left-drag in 3D or hold Shift and middle-drag. Esc returns to editing.");
    panView->setToolTip("Pan · Left-drag or middle-drag. Esc returns to editing.");
    connect(tools, &QButtonGroup::idClicked, this, &Workspace::resetNavigation);
    connect(tools, &QButtonGroup::idToggled, this, [this](int, bool checked) {
        if (checked) resetNavigation();
    });
    nav->addSeparator();
    for (bool in : {true, false}) {
        nav->addAction(viewportIcon(in ? ViewportIcon::ZoomIn : ViewportIcon::ZoomOut), in ? "Zoom In" : "Zoom Out",
                       this, [this, in] { canvas->zoomBy(in ? 1.25 : .8, canvas->imageActive); });
    }
    frameSelection =
        nav->addAction(viewportIcon(ViewportIcon::Selection), "Frame Selection", this, [this] { canvas->fit(true); });
    nav->addAction(zoomToSceneIcon(), "Fit", this, [this] { canvas->fitActive(); });
    nav->addSeparator();
    auto *display = viewMenu->addMenu("Display");
    addShadingChoices(
        display, "assetWorkspace/shading", false,
        [this](auto mode) {
            canvas->shading = *mode;
            canvas->update();
        },
        "textured-edges");
    display->addSeparator();
    connect(display, &QMenu::aboutToShow, this, [this, shading = display->actions()] {
        for (auto *action : shading)
            action->setVisible(mode() != BillboardMode);
    });
    auto option = [this, display](QString name, bool checked = false) {
        auto *action = display->addAction(name);
        action->setCheckable(true);
        action->setChecked(checked);
        connect(action, &QAction::toggled, canvas, qOverload<>(&QWidget::update));
        return action;
    };
    grid = option("Show Grid", true);
    orientation = option("Orientation", true);
    vertexInfo = option("Vertex info");
    normals = option("Normals");
    lengths = option("Edge lengths");
    culling = option("Backface culling");
    uvOverlay = option("UV outlines", true);
    nav->addWidget(menuButton("Display", display));
    connect(xray, &QCheckBox::toggled, canvas, qOverload<>(&QWidget::update));
    connect(name, &QLineEdit::textChanged, this, &Workspace::updateContext);
    status = new QLabel;
    status->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    stats = new QLabel;
    statusBar()->addWidget(status, 1);
    statusBar()->addPermanentWidget(stats);
    auto *playbackBar = new QWidget;
    auto *r = new QHBoxLayout(playbackBar);
    r->setContentsMargins(2, 0, 2, 0);
    strip = nav->insertWidget(nav->actions().first(), playbackBar);

    playback.setTimerType(Qt::PreciseTimer);
    play = button(r, "Play", [this] {
        if (playback.isActive())
            playback.stop();
        else {
            if (mode() == BillboardMode && state.doc.sheet.frames.isEmpty()) return;
            if ((mode() == AnimationMode ? state.pose : state.frame) ==
                (mode() == AnimationMode ? state.doc.clip.poses.size() : state.doc.sheet.count()) - 1)
                setFrame(0);
            playback.start();
        }
        updateUi();
    });
    prev = button(r, "", [this] { step(-1); });
    prev->setIcon(icon(Icon::Previous));
    prev->setAccessibleName("Previous pose");
    prev->setToolTip("Previous pose");
    timeline = label(r, "");
    timeline->setWordWrap(false);
    timeline->setAlignment(Qt::AlignCenter);
    r->setStretchFactor(timeline, 1);
    next = button(r, "", [this] { step(1); });
    next->setIcon(icon(Icon::Next));
    next->setAccessibleName("Next pose");
    next->setToolTip("Next pose");
    connect(&playback, &QTimer::timeout, this, [this] {
        bool a = mode() == AnimationMode;
        if (!(a ? state.doc.clip.loop : state.doc.sheet.loop) &&
            (a ? state.pose : state.frame) + 1 >= (a ? state.doc.clip.poses.size() : state.doc.sheet.count())) {
            playback.stop();
            updateUi();
        } else
            step(1);
    });
    connect(tabs, &QTabBar::currentChanged, this, [this](int) {
        resetNavigation();
        playback.stop();
        canvas->imageActive = mode() == TextureMode || mode() == BillboardMode;
        // An unfinished gesture belongs to the old pane, including its image and frame.
        if ((canvas->gesture == Canvas::MoveUV || canvas->gesture == Canvas::Paint) && canvas->before) {
            state = *canvas->before;
            canvas->before.reset();
            canvas->stopGesture();
        }
        if (lastMode == TextureMode) {
            textureZoom = canvas->zoom;
            texturePan = canvas->pan;
        }
        lastMode = mode();
        canvas->zoom = lastMode == TextureMode ? textureZoom : 1;
        canvas->pan = lastMode == TextureMode ? texturePan : QPointF{};
        chooseColor(ink);
        if (hasTarget) {
            const bool convert = mode() == BillboardMode && library.value(initialKey).billboard.isEmpty();
            apply->setCurrentIndex(convert ? conversionScope : lastScope);
        }
        updateUi();
        if (mode() == TextureMode && state.doc.mapped) reportUVs();
    });
    connect(apply, &QComboBox::activated, this, [this](int index) {
        if (mode() == BillboardMode && library.value(initialKey).billboard.isEmpty()) conversionScope = index;
        else lastScope = index;
    });
    chooseColor(ink);
    generatorUi();
    auto it = library.constFind(key);
    load(it == library.cend() ? nullptr : &it.value(), key);
}
Mode Workspace::mode() const {
    return Mode(tabs->currentIndex());
}
QString Workspace::paintTool() const {
    auto *action = brush->checkedAction();
    return action ? action->text() : suspendedBrush->text();
}
void Workspace::resetNavigation() {
    orbit->setChecked(false);
    panView->setChecked(false);
}
void Workspace::updateContext() {
    // Brush actions are shared with Billboard. Restore the last brush on return to painting.
    const bool editingUVs = mode() == TextureMode && uvTool && uvTool->currentIndex();
    if (editingUVs || orbit->isChecked() || panView->isChecked()) {
        if (auto *action = brush->checkedAction()) {
            suspendedBrush = action;
            action->setChecked(false);
        }
    } else if (suspendedBrush) {
        if (!brush->checkedAction()) suspendedBrush->setChecked(true);
        suspendedBrush = nullptr;
    }
    QString tool = mode() == ModelMode       ? (tools->checkedButton() ? tools->checkedButton()->text() : "Select")
                   : mode() == AnimationMode ? state.doc.clip.parts[state.part].name
                                             : paintTool();
    if (orbit->isChecked() || panView->isChecked()) {
        auto *action=orbit->isChecked() ? orbit : panView;
        tool=action->text();
        context->setIcon(action->icon());
    } else if (mode()==ModelMode) {
        context->setIcon(tools->checkedButton() ? tools->checkedButton()->icon() : viewportIcon(ViewportIcon::Box));
    } else if (mode()==AnimationMode) {
        context->setIcon(icon(Icon::Part));
    } else if (editingUVs) {
        tool = uvTool->currentText();
        context->setIcon(icon(Icon::UV));
    } else {
        context->setIcon((brush->checkedAction() ? brush->checkedAction() : suspendedBrush)->icon());
    }
    context->setText(tool + "  ·  " + fontMetrics().elidedText(name->text(), Qt::ElideRight, 140) + "  ▾");
}
void Workspace::sizePanels() {
    static constexpr int toolHeights[] = {486, 264, 532, 382};
    static constexpr int inspectorHeights[] = {368, 524, 504, 390};
    toolsPanel->setDefaultSize({244, mode()==ModelMode && state.generating()?570:toolHeights[mode()]});
    inspector->setDefaultSize(mode() == ModelMode && state.generating()
                                  ? QSize(282, 522) : QSize(248, inspectorHeights[mode()]));
}
void Workspace::resetPanels() {
    if (guide) guide->resetPanel();
    for (auto *panel : {toolsPanel, inspector}) {
        panel->resetPanel();
        panel->toggleAction()->setChecked(true);
    }
    sizePanels();
}
QString Workspace::run(Library &target) {
    destination = &target;
    auto focus = QPointer<QWidget>(QApplication::focusWidget());
    setGeometry(parentWidget()->rect());
    show();
    raise();
    QSettings settings("PicoGameEngine", "SceneStudio");
    settings.beginGroup("assetWorkspace");
    resetPanels();
    for (auto *panel : {toolsPanel, inspector})
        panel->restore(settings.value(panel->objectName()).toMap());
    restoreState(settings.value("layout").toByteArray(), 1);
    // Qt restores toolbar visibility from the last document, which may have
    // been a different type. The current model owns the active tool set.
    updateUi();
    sizePanels();
    canvas->setFocus();
    qApp->installEventFilter(this);
    // Let the active ribbon handle key tips (including Escape) before the
    // workspace considers leaving the edited document.
    qApp->installEventFilter(generatorRibbon);
    qApp->installEventFilter(meshRibbon);
    loop.exec();
    qApp->removeEventFilter(this);
    playback.stop();
    for (auto *panel : {toolsPanel, inspector})
        settings.setValue(panel->objectName(), panel->state());
    settings.setValue("layout", saveState(1));
    hide();
    if (focus) focus->setFocus();
    return savedKey;
}
void Workspace::resizeEvent(QResizeEvent *event) {
    QMainWindow::resizeEvent(event);
    if (generatorRibbon && !QSettings("PicoGameEngine","SceneStudio").contains("generator/ribbon/state"))
        generatorRibbon->setMode(height() < 700 ? SceneRibbon::Compact : SceneRibbon::Expanded);
    bool compact = width() < 1080;
    heading->setVisible(!compact);
    back->setToolButtonStyle(compact ? Qt::ToolButtonIconOnly : Qt::ToolButtonTextBesideIcon);
    save->setToolButtonStyle(compact ? Qt::ToolButtonIconOnly : Qt::ToolButtonTextBesideIcon);
    panelButton->setToolButtonStyle(width() < 1120 ? Qt::ToolButtonIconOnly : Qt::ToolButtonTextBesideIcon);
    name->setFixedWidth(width() < 1120 ? 128 : 185);
    for (auto *b : findChildren<QPushButton *>()) {
        int expandAt = b->property("expandAt").toInt();
        if (expandAt) b->setMaximumWidth(width() < expandAt ? b->minimumSizeHint().width() : QWIDGETSIZE_MAX);
    }
}
bool Workspace::eventFilter(QObject *o, QEvent *e) {
    if (o == canvas && (e->type() == QEvent::Resize || e->type() == QEvent::Move)) {
        for (auto *panel : {toolsPanel, inspector, guide})
            if (panel) panel->fitToCanvas();
    }
    if ((o == toolsPanel || o == inspector) && (e->type() == QEvent::Resize || e->type() == QEvent::Move))
        canvas->update();
    if (o == parentWidget()) {
        if (e->type() == QEvent::WindowDeactivate && !canvas->before && canvas->gesture != Canvas::Idle)
            canvas->stopGesture();
        if (e->type() == QEvent::Resize) setGeometry(parentWidget()->rect());
        if (e->type() == QEvent::Close) {
            e->ignore();
            if (cancelBlender) cancelBlender->click();
            else leave();
            return true;
        }
    }
    if (!isVisible() || QApplication::activeModalWidget() || QApplication::activePopupWidget()) return false;
    auto *widget = qobject_cast<QWidget *>(o);
    // Sprite pages share this window. Let their controls own drawing and text input.
    for(auto *w=widget;w && w!=this;w=w->parentWidget())
        if(w->property("spriteTarget").isValid())return false;
    if (widget && widget != this && !isAncestorOf(widget) && parentWidget()->isAncestorOf(widget)) {
        if (e->type() == QEvent::MouseButtonPress || e->type() == QEvent::Wheel || e->type() == QEvent::KeyPress)
            return true;
    }
    if (e->type() == QEvent::Shortcut && (!widget || !isAncestorOf(widget))) return true;
    if (e->type() == QEvent::ShortcutOverride && widget && (widget == this || isAncestorOf(widget))) {
        e->accept();
        return true;
    }
    if (e->type() == QEvent::KeyPress && widget && (widget == this || isAncestorOf(widget))) {
        auto *k = static_cast<QKeyEvent *>(e);
        if (mode() == ModelMode && canvas->gesture==Canvas::Idle &&
            QKeySequence(k->keyCombination()) == QKeySequence("Ctrl+Shift+P")) {
            (state.generating() ? searchGenerator : searchMesh)();
            return true;
        }
        if (cancelBlender) {
            if (k->key() != Qt::Key_Escape) return false;
            if (!k->isAutoRepeat()) cancelBlender->click();
            return true;
        }
        if (mode()==ModelMode && state.generating() && k->matches(QKeySequence::Find)) {
            focusGenerators();
            return true;
        }
        if (showingShape() && (widget==shapeAmount || shapeAmount->isAncestorOf(widget)) &&
            (k->key()==Qt::Key_Return || k->key()==Qt::Key_Enter)) {
            shapeAmount->interpretText();
            if (!k->isAutoRepeat()) finishShape(true);
            return true;
        }
        if (pickVertex->isChecked() && k->key()==Qt::Key_Escape) {
            pickVertex->setChecked(false);
            return true;
        }
        if (shape && mode()==ModelMode && k->key()==Qt::Key_Escape && !orbit->isChecked() &&
            !panView->isChecked() && widget->objectName()!="MeshCommandSearch" && !k->isAutoRepeat()) {
            finishShape(false);
            return true;
        }
        if (canvas->before) {
            if (k->key() == Qt::Key_Escape) {
                state = *canvas->before;
                canvas->before.reset();
                canvas->gizmo.release();
                canvas->stopGesture();
                updateUi();
            }
            return true;
        }
        if (k->matches(QKeySequence::Undo) || k->matches(QKeySequence::Redo)) {
            auto *focus = QApplication::focusWidget();
            if (qobject_cast<QLineEdit *>(focus) || qobject_cast<QAbstractSpinBox *>(focus))
                return widget != focus && !focus->isAncestorOf(widget);
        }
        if (k->key() == Qt::Key_Escape && widget->objectName()=="GeneratorNodes") return false;
        if (k->key() == Qt::Key_Escape && widget->objectName().endsWith("CommandSearch")) {
            widget->hide();
            canvas->setFocus();
            return true;
        }
        auto *animator=window()->findChild<QAction *>("SpriteAnimator");
        if (animator && animator->shortcuts().contains(QKeySequence(k->keyCombination())) &&
            !qobject_cast<QLineEdit *>(widget) && !qobject_cast<QAbstractSpinBox *>(widget) &&
            mode()!=BillboardMode && !state.doc.mesh.isEmpty()) {
            if (!k->isAutoRepeat()) sprites::start(this,library,{}, {},&state.doc,state.pose);
            return true;
        }
        if (k->matches(QKeySequence::Undo))
            history(false);
        else if (k->matches(QKeySequence::Redo))
            history(true);
        else if (k->matches(QKeySequence::Save)) {
            if (mode() == BillboardMode)
                message(projectAction->toolTip());
            else
                projectAction->trigger();
        } else if (QKeySequence(k->keyCombination()) == libraryAction->shortcut())
            libraryAction->trigger();
        else if (k->key() == Qt::Key_F1)
            showGuide->trigger();
        else if (k->key() == Qt::Key_Escape) {
            if (guide && guide->isVisible()) {
                guide->toggleAction()->setChecked(false);
                canvas->setFocus();
            } else if (canvas->gesture != Canvas::Idle || orbit->isChecked() || panView->isChecked()) {
                canvas->stopGesture();
                resetNavigation();
            } else if (playback.isActive()) {
                playback.stop();
                updateUi();
            } else
                leave();
        } else
            return false;
        return true;
    }
    return false;
}
QJsonObject pickGenerator(QWidget *parent,Library library) {
    Workspace workspace(parent->window(),library,{},-1);
    QJsonObject result;
    workspace.useRecipe=[&](QJsonObject recipe){result=recipe;};
    workspace.startGenerator();
    workspace.run(library);
    return result;
}

void Workspace::startGenerator() {
    if (!state.generating()) {
        if (!discard()) return;
        load(nullptr);
        if (session && !session->state.doc.generator.isEmpty()) {
            state = session->state;
            savedName = session->name;
            name->setText(savedName);
            canvas->fit();
            updateUi();
        } else {
            state.blankGenerator = true;
            updateUi();
        }
    }
    tabs->setCurrentIndex(ModelMode);
    toolsPanel->open();
    inspector->open();
}

void Workspace::regenerate(QJsonObject recipe) {
    if (syncing || recipe == state.doc.generator) return;
    if (!generatorFor(recipe)) {
        updateUi();
        message("Check the values, ranges and component count. Keep the model under 2,049 triangles.");
        return;
    }
    playback.stop();
    State before = state;
    state = State{};
    state.recipes = before.recipes;
    state.batches = before.batches;
    if (!before.doc.generator.isEmpty())
        state.recipes[before.doc.generator["kind"].toString()] = before.doc.generator;
    state.recipes[recipe["kind"].toString()] = recipe;
    state.doc = generate(recipe);
    if(before.doc.sheet.count()) {
        state.doc.sheet=before.doc.sheet;
        state.baked=before.baked;
        syncSheetControls();
    }
    if(!before.doc.generator.isEmpty())rememberRecipe(recipe);
    state.suggestedName = recipe["kind"].toString() + " " + QString::number(recipe["seed"].toInt());
    displayedPart = -1;
    canvas->fit();
    record(std::move(before), true);
}

#include "generator_workspace.inc"

void Workspace::load(const Asset *asset, QString key) {
    resetNavigation();
    playback.stop();
    shape.reset();
    pickVertex->setChecked(false);
    state = State{};
    displayedPart = -1;
    canvas->before.reset();
    canvas->stopGesture();
    checkedUVs = {};
    textureZoom = 1;
    texturePan = {};
    uvTool->setCurrentIndex(0);
    canvas->zoom = 1;
    canvas->pan = {};
    past.clear();
    future.clear();
    clean = revision = 0;
    if (asset)
        state.doc = Document::fromAsset(*asset);
    apply->setCurrentIndex(key == initialKey && instance >= 0 ? 1 : 0);
    hasTarget = key == initialKey && instance >= 0;
    currentKey = key;
    lastScope = 1;
    conversionScope = 0;
    savedName = asset ? asset_names::suffixed(asset_names::label(key,*asset)," copy") : "New asset";
    state.suggestedName = savedName;
    name->setText(savedName);
    tools->button(0)->setChecked(true);
    for (auto *value : values)
        value->setValue(0);
    projection->setCurrentIndex(0);
    for (auto *value : uvMove) value->setValue(0);
    uvAngle->setValue(0);
    uvScale->setValue(1);
    syncTextureSize();
    syncSheetControls();
    if (state.doc.generator.isEmpty()) state.pick.all(state.doc.mesh);
    tabs->setCurrentIndex(asset && !asset->billboard.isEmpty() ? BillboardMode : ModelMode);
    canvas->fit();
    updateUi();
}
bool Workspace::discard() {
    return (!shape && revision == clean && name->text() == savedName) || confirm(this, "Discard unsaved asset changes?");
}
void Workspace::leave() {
    if ((useRecipe && state.generating()) || discard()) loop.quit();
}
void Workspace::message(const QString &s) {
    status->setTextFormat(Qt::PlainText);
    const QString style = s.startsWith("Blocked") || s.startsWith("Could not") ?
        "color:#ffe0cc;background:#672e2a;padding:4px" : "";
    if (status->styleSheet() != style) status->setStyleSheet(style);
    status->setText(s);
    status->setToolTip(s);
}
void Workspace::record(State before, bool generated) {
    // Painting the output sheet leaves the generator source untouched.
    if (!generated && mode()!=BillboardMode) {
        state.blankGenerator = false;
        state.doc.generator = {};
    }
    else if (generated && name->text() == before.suggestedName) name->setText(state.suggestedName);
    if (!state.doc.texture.isNull()) ensureMapping(state.doc);
    if (before.doc.mesh.size() != state.doc.mesh.size() ||
        (mode() == ModelMode && !before.doc.mesh.isSharedWith(state.doc.mesh))) {
        state.pins.clear();
        state.seams.clear();
        if (before.doc.mesh.size() != state.doc.mesh.size()) state.uvPick.reset();
    }
    if (mode() != BillboardMode) {
        state.modelEdited = true;
        if (state.baked) state.staleBake = true;
    }
    if (clean > revision) clean = -1;
    // A drag previews each change, retaining just its original state for Undo.
    if (!generated || !continuingGeneratorDrag || past.isEmpty() || clean == revision) {
        past << std::move(before);
        if (past.size() > 50) past.removeFirst();
        revision++;
    }
    future.clear();
    updateUi();
    if (state.blankGenerator) return;
    message(QString(useRecipe && generated ? "Edited · %1 faces · %2 undo steps · Generate → Use Model to continue" :
                    "Edited · %1 faces · %2 undo steps · Save to Library to keep changes").arg(state.doc.mesh.size()).arg(past.size()));
}
void Workspace::change(const std::function<void()> &fn) {
    playback.stop();
    State old = state;
    try {
        fn();
        record(old);
    } catch (const QString &error) {
        state = old;
        qWarning().noquote() << "Asset edit cancelled:" << error;
        updateUi();
        message("Blocked · "+error+" · Correct the input and retry.");
    }
}
void Workspace::history(bool forward) {
    if (shape) { finishShape(false); return; }
    playback.stop();
    auto &src = forward ? future : past;
    if (src.isEmpty()) return;
    (forward ? past : future) << state;
    bool generating = state.generating() || src.last().generating();
    if (generating && name->text() == state.suggestedName) name->setText(src.last().suggestedName);
    bool switchOutput=generating && state.baked!=src.last().baked;
    state = src.takeLast();
    if(switchOutput)tabs->setCurrentIndex(state.baked?BillboardMode:ModelMode);
    if (generating) canvas->fit();
    syncTextureSize();
    syncSheetControls();
    displayedPart = -1;
    revision += forward ? 1 : -1;
    if(!state.doc.generator.isEmpty())rememberRecipe(state.doc.generator);
    updateUi();
}
void Workspace::chooseColor(QRgb c) {
    ink = QColor::fromRgb(c).rgb();
    const bool bb = mode() == BillboardMode;
    const int code = bb ? pack332(ink) : pack565(ink);
    QRgb preview = bb ? unpack332(code) : unpack565(code);
    // The paint chip has its own background, independent of the editor theme.
    const QColor foreground(qGray(preview) > 130 ? Qt::black : Qt::white);
    auto paint=icon(Icon::Paint).pixmap(48,48);
    QPainter tint(&paint);
    tint.setCompositionMode(QPainter::CompositionMode_SourceIn);
    tint.fillRect(paint.rect(),foreground);
    tint.end();
    swatch->setIcon(QIcon(paint));
    const QString style = "background:" + QColor(preview).name() + "; color:" + foreground.name() + ";";
    if (swatch->styleSheet() != style) swatch->setStyleSheet(style);
    swatch->setText(QString(bb ? "RGB332 · %1" : "RGB565 · %1").arg(code, bb ? 2 : 4, 16, QChar('0')).toUpper());
    swatch->setToolTip("Choose paint color");
}
Pick &Workspace::currentPick() {
    if (mode() != TextureMode) return state.pick;
    if (!state.uvPick) state.uvPick = Pick{Triangles, {}};
    return *state.uvPick;
}
void Workspace::limitSelection() {
    if (mode() != ModelMode || state.isolation.isEmpty()) return;
    state.pick.items.removeIf(
        [this](int k) { return !state.isolation.contains(state.pick.mode >= Edges ? k / 3 : k); });
}
void Workspace::clearGenerated() {
    if (state.doc.generator.isEmpty()) return;
    auto before = state;
    state = State{};
    state.blankGenerator = true;
    state.recipes = before.recipes;
    state.batches = before.batches;
    state.doc.sheet = before.doc.sheet;
    state.baked = before.baked;
    displayedPart = -1;
    record(std::move(before), true);
    toolsPanel->open();
    inspector->open();
}
#include "asset_shape.inc"

void Workspace::useTool(const QString &type) {
    if (shape && shape->tool == type) {
        finishShape(true);
        return;
    }
    if (state.generating() && type=="Delete") {
        if (state.pick.faces(state.doc.mesh).size()==state.doc.mesh.size()) clearGenerated();
        else message("Use Clear Model to start again or Bake to Mesh to delete individual faces.");
        return;
    }
    if (!state.isolation.isEmpty() &&
        !QStringList{"Paint faces", "Wireframe", "Flip winding", "Recalculate normals"}.contains(type)) {
        message("Show all faces before changing topology.");
        return;
    }
    change([&] { modelTool(state.doc, state.pick, type, amount->value(), axis->currentIndex(), pack565(ink)); });
}

void Workspace::modelUi(QHBoxLayout *page, QVBoxLayout *l, QVBoxLayout *r) {
    auto *create = commandGroup(page, "Create");
    primitiveType = combo(create, primitives, "Primitive");
    primitiveType->setFixedWidth(fontMetrics().horizontalAdvance("Octahedron") + 34);
    primitiveSize = number(create, "Size", 1, .001, 10000);
    primitiveSize->setFixedWidth(78);
    for (bool replace : {false, true}) {
        auto *action = command(create, replace ? icon(Icon::Replace) : viewportIcon(ViewportIcon::AddAsset),
                replace ? "Replace" : "Add", replace ? 1280 : 1180,
                [this, replace] {
                    change([&] {
                        auto &m = state.doc.mesh;
                        require(!state.doc.clip.active(), "Clear parts and poses before adding geometry.");
                        require(state.isolation.isEmpty(), "Show all faces before adding geometry.");
                        if (replace) {
                            m.clear();
                            state.uvPick.reset();
                            state.doc.pivot.reset();
                        }
                        int start = m.size();
                        V origin = replace ? V() : V(values[0]->value(), values[1]->value(), values[2]->value());
                        primitive(m, primitiveType->currentText(), primitiveSize->value(), origin, pack565(ink));
                        state.pick = {Triangles, {}};
                        for (int i = start; i < m.size(); i++)
                            state.pick.items.insert(i);
                        canvas->fit();
                    });
                });
        action->setToolTip(replace ? "Replace the entire model" : "Add at the X, Y, Z values in Inspector");
        if (!replace) addPrimitive = action;
    }
    auto *modify = commandGroup(page, "Modify");
    auto *select = commandGroup(page, "Select");
    tools = new QButtonGroup(this);
    auto addTool = [&](QHBoxLayout *group, int id, const QString &name, ViewportIcon icon) {
        auto *b = new CompactCommand(viewportIcon(icon), name);
        b->setCheckable(true);
        b->setFocusPolicy(Qt::NoFocus);
        tools->addButton(b, id);
        group->addWidget(b);
    };
    addTool(modify, 1, "Move", ViewportIcon::Move);
    addTool(modify, 2, "Rotate", ViewportIcon::Rotate);
    addTool(modify, 3, "Scale", ViewportIcon::Scale);
    addTool(select, 0, "Select", ViewportIcon::Box);
    selection = combo(select, {"Model", "Islands", "Quads", "Triangles", "Edges", "Vertices"}, "Selection mode");
    selection->setToolTip("0 Model · 1 Vertices · 2 Edges · 3 Quads · 4 Triangles · Shift-click to extend");
    selection->setFixedWidth(fontMetrics().horizontalAdvance("Triangles") + 33);
    connect(selection, &QComboBox::currentIndexChanged, this, [this](int i) {
        if (syncing) return;
        resetNavigation();
        state.pick = {Selection(i), {}};
        if (!i) state.pick.all(state.doc.mesh);
        updateUi();
    });
    auto *snap = new QMenu("Snapping", this);
    auto *snapButton = iconMenu(modify, snap, Icon::Snap);
    auto *steps = new QActionGroup(snap);
    for (double step : {0., .01, .1, .25, .5, 1.}) {
        auto *choice =
            snap->addAction(step ? QString::number(step) + " units" : "Off", this, [this, step, snapButton] {
                snapStep = step;
                canvas->gizmo.angleStep = step ? 15 : 0;
                snapButton->setChecked(step > 0);
                snapButton->setToolTip(step ? QString("Snap movement to %1 units and rotation to 15°").arg(step)
                                            : "Snapping");
            });
        choice->setCheckable(true);
        steps->addAction(choice);
        choice->setChecked(!step);
    }
    snapButton->setCheckable(true);
    auto *mesh = new QMenu("Mesh tools", this);
    iconMenu(modify, mesh, Icon::Mesh);
    auto *paintFaces = command(modify, icon(Icon::Paint), "Paint faces", 1360, [this] { useTool("Paint faces"); });
    paintFaces->setToolTip("Paint faces with the color in Tools");
    auto *selectionMenu = mesh->addMenu("Selection");
    title(l, "Selection");
    auto *sel = row(l);
    panelCommand(selectionMenu, sel, "All", [this] {
        state.pick.all(state.doc.mesh);
        updateUi();
    });
    panelCommand(selectionMenu, sel, "None", [this] {
        state.pick.items.clear();
        updateUi();
    });
    panelCommand(selectionMenu, sel, "Invert", [this] {
        auto old = state.pick.items;
        state.pick.all(state.doc.mesh);
        state.pick.items.subtract(old);
        updateUi();
    });
    isolate = button(l, "Isolate selection", [this] {
        if (state.isolation.isEmpty()) {
            state.isolation = state.pick.faces(state.doc.mesh);
            if (state.isolation.isEmpty()) {
                message("Select faces to isolate.");
                return;
            }
        } else
            state.isolation.clear();
        updateUi();
    });
    linked = check(l, "Linked vertices", true);
    xray = check(l, "X-ray selection");
    auto *isolateAction = selectionMenu->addAction(isolate->text(), isolate, &QPushButton::click);
    connect(selectionMenu, &QMenu::aboutToShow, this,
            [this, isolateAction] { isolateAction->setText(isolate->text()); });
    auto *pivotMenu = mesh->addMenu("Pivot");
    pivotMenu->addAction("Show Inspector", this, [this] { inspector->open(); });
    mesh->addSeparator();
    title(l, "Mesh tools");
    operation = combo(l, meshOperationNames(), "Operation");
    addToolBarBreak();
    meshBar = addToolBar("Mesh tools");
    meshBar->setObjectName("AssetMeshBar");
    meshBar->setMovable(false);
    meshRibbon = new SceneRibbon(this, {"Mesh"}, "mesh/");
    meshRibbon->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    meshBar->addWidget(meshRibbon);
    meshRibbon->problems->hide();
    QList<QPointer<QAction>> commands;
    SceneRibbon::Group *group = nullptr;
    for (int i = 0; i < operation->count(); ++i) {
        const auto &spec = meshOperations[i];
        const QString tool = spec.name;
        const auto image = meshIcon(tool);
        if (!group || group->name != spec.group) {
            if (group) mesh->addSeparator();
            group = meshRibbon->group(0, spec.group);
        }
        auto *run = new QAction(image, tool, meshRibbon);
        run->setProperty("commandName", tool);
        run->setToolTip(tool + (*spec.key ? QString(" (%1)").arg(spec.key) : QString()) + " · " + spec.hint);
        if (tool=="Duplicate") run->setToolTip(run->toolTip() + ". Ctrl+D also duplicates.");
        if (interactiveShape(tool)) {
            run->setCheckable(true);
            run->setToolTip(run->toolTip() + (booleanTool(tool) ? ". Enter to apply or Esc to cancel."
                                                                  : ". Drag to adjust, Enter to apply or Esc to cancel."));
        }
        connect(run, &QAction::triggered, this, [this, tool] {
            if (mode()!=ModelMode || canvas->gesture!=Canvas::Idle) return;
            operation->setCurrentText(tool);
            if (interactiveShape(tool)) {
                beginShape(tool);
                syncShape();
            } else useTool(tool);
            canvas->setFocus();
        });
        meshActions.insert(tool, run);
        commands << run;
        group->action(run, tool, image, i < 3);
        operation->setItemIcon(i, image);
        auto *action = mesh->addAction(image, tool, this, [this, i] {
            operation->setCurrentIndex(i);
            toolsPanel->open();
            if (auto *scroll = qobject_cast<QScrollArea *>(left->currentWidget()))
                scroll->ensureWidgetVisible(operation, 0, 110);
            operation->setFocus();
        });
        action->setCheckable(true);
        connect(mesh, &QMenu::aboutToShow, action,
                [this, i, action] { action->setChecked(operation->currentIndex() == i); });
    }
    auto *selectGroup=meshRibbon->group(0,"Selection");
    using Mark=studio_icons::Mark;
    auto extra=[&](SceneRibbon::Group *group, QMenu *menu, const QString &name, Mark mark, const QString &hint) {
        auto *action=new QAction(studio_icons::glyph(mark),name,meshRibbon);
        action->setProperty("commandName",name);
        action->setToolTip(name+" · "+hint);
        menu->addAction(action);
        commands << action;
        group->action(action,name,action->icon());
        return action;
    };
    const Mark marks[]={Mark::Loop,Mark::Link,Mark::Isolate,Mark::Up,Mark::Down};
    const QStringList hints{"Follow an edge through regular vertices","Cross opposite sides of paired quads",
                            "Select open edges","Include adjacent elements","Remove the outer selection layer"};
    for (int i=0;i<meshSelections.size();++i) {
        const auto cmd=meshSelections[i];
        auto *action=extra(selectGroup,selectionMenu,cmd,marks[i],hints[i]);
        connect(action,&QAction::triggered,this,[this,cmd] {
            if (canvas->gesture!=Canvas::Idle) return;
            try {
                extendSelection(state.doc.mesh,state.pick,cmd);
                updateUi();
                if (state.pick.items.isEmpty()) message(cmd+" · No matching geometry.");
                canvas->setFocus();
            } catch (const QString &issue) { message(issue); }
        });
    }
    mesh->addSeparator();
    auto *inspectGroup=meshRibbon->group(0,"Inspect");
    diagnostics=extra(inspectGroup,mesh,"Mesh diagnostics",Mark::Issues,"Highlight defects and separate islands in Model");
    diagnostics->setCheckable(true);
    connect(diagnostics,&QAction::toggled,this,[this](bool on) {
        if (on) {
            toolsPanel->open();
            if (auto *scroll=qobject_cast<QScrollArea *>(left->currentWidget())) scroll->verticalScrollBar()->setValue(0);
        }
        syncMeshInfo();
        canvas->update();
    });
    diagnosticText=label(l,{});
    diagnosticText->setObjectName("MeshReport");
    l->insertWidget(0,diagnosticText);
    auto *precise=extra(inspectGroup,mesh,"Precision",Mark::AlignX,"Set dimensions, align or snap in Inspector");
    connect(precise,&QAction::triggered,this,[this] {
        inspector->open();
        precision->setFocus();
        if (auto *scroll=qobject_cast<QScrollArea *>(right->currentWidget()))
            scroll->ensureWidgetVisible(precision,0,120);
    });
    meshRibbon->finish(commands);
    if (!QSettings("PicoGameEngine","SceneStudio").contains("mesh/ribbon/state"))
        meshRibbon->setMode(SceneRibbon::Compact);
    searchMesh = commandSearch(meshRibbon, l, commands, "Mesh");
    amount = number(l, "Amount", .1, -10000, 10000);
    axis = combo(l, axes, "Mirror plane or duplicate axis");
    auto *hint = label(l, "Select a flat region. Amount is the distance.");
    connect(operation, &QComboBox::currentTextChanged, this, [this, hint](QString op) {
        QString text = "Select faces and apply.";
        if (op == "Extrude" || op == "Inset") text = "Select a flat region. Amount is the distance.";
        if (op == "Duplicate" || op == "Mirror")
            text = op == "Mirror" ? "Amount locates the mirror plane along the axis."
                                  : "Amount offsets the copy along the axis.";
        if (op == "Bevel") text = "Pick one shared edge. Amount is the width.";
        if (op == "Merge Vertices" || op == "Face from vertices") text = "Select vertices. Shift-click to add.";
        if (op == "Bridge" || op == "Fill Hole") text = "Select complete boundary loops using Edges.";
        if (op == "Union" || op == "Intersection" || op == "Difference")
            text = "Select solid A. The remaining faces form B. Difference cuts B from A.";
        if (op=="Decimate") text = "Amount is the percentage to keep.";
        if (shape && shape->tool == op)
            amount->setValue(shapeAmount->value());
        else if (op == "Decimate") amount->setValue(50);
        else if (amount->value() == 50)
            amount->setValue(.1);
        hint->setText(text);
        if (shape) syncShape();
    });
    button(l, "Apply tool", [this] {
        auto op=operation->currentText();
        if ((booleanTool(op) || op=="Decimate") && (!shape || shape->tool!=op)) meshActions[op]->trigger();
        else useTool(op);
    });
    l->addStretch();
    title(r, "Transform selection");

    for (int i = 0; i < 3; i++)
        values[i] = number(r, axes[i]);
    connect(tools, &QButtonGroup::idToggled, this, [this](int i, bool checked) {
        if (!checked) return;
        updateContext();
        if (i) canvas->gizmo.setTool(TransformTool(i - 1));
        for (auto *v : values)
            v->setValue(i == 3 ? 1 : 0);
        canvas->update();
    });
    auto xyz = [this] { return V(values[0]->value(), values[1]->value(), values[2]->value()); };
    button(r, "Apply transform", [this, xyz] {
        change([&] {
            int i = tools->checkedId();
            V v = xyz();
            auto &d = state.doc;
            require(i > 0 && !state.pick.items.isEmpty(), "Select geometry and choose Move, Rotate or Scale.");
            require(i != 3 || (v.x() && v.y() && v.z()), "Scale cannot be zero.");
            transform(d.mesh, state.pick, linked->isChecked(), d.pivot.value_or(state.pick.center(d.mesh)),
                      i == 1 ? v : V(), i == 2 ? QQuaternion::fromEulerAngles(v) : QQuaternion(),
                      i == 3 ? v : V(1, 1, 1));
        });
    });
    title(r, "Precision");
    measurements=label(r,{});
    precision=combo(r,precisionTools,"Precision tool");
    precisionAxis=combo(r,axes,"Dimension or alignment axis");
    precisionValue=number(r,"Value",1,-10000,10000,5);
    pickVertex=button(r,"Pick target vertex",[this]{canvas->setFocus();});
    pickVertex->setCheckable(true);
    connect(pickVertex,&QPushButton::toggled,canvas,qOverload<>(&QWidget::update));
    pickVertex->setToolTip("Click a vertex on the canvas to set its ID. Escape cancels the pick.");
    auto *precisionHint=label(r,{});
    auto explain=[this,precisionHint] {
        const auto cmd=precision->currentText();
        precisionAxis->setEnabled(!cmd.startsWith("Snap"));
        pickVertex->setVisible(cmd=="Snap to vertex");
        pickVertex->setChecked(false);
        precisionHint->setText(cmd=="Snap to vertex" ? "Nearest selected corner to vertex ID. See Display → Vertex info."
            : cmd=="Snap to grid" ? "Move the selection center to a multiple of Value on each axis."
            : cmd=="Set dimension" ? "Resize around the selection center." : "Move the selected bounds to this coordinate.");
    };
    connect(precision,&QComboBox::currentTextChanged,this,explain);
    explain();
    button(r,"Apply precision",[this] {
        pickVertex->setChecked(false);
        change([&] {
            preciseTransform(state.doc,state.pick,linked->isChecked(),precision->currentText(),
                             precisionAxis->currentIndex(),precisionValue->value());
        });
    });
    title(r, "Pivot");
    panelCommand(pivotMenu, r, "Set pivot from XYZ", [this, xyz] { change([&] { state.doc.pivot = xyz(); }); });
    panelCommand(pivotMenu, r, "Use selection center", [this] { change([&] { state.doc.pivot.reset(); }); });
    panelCommand(pivotMenu, r, "Center Object", [this] {
        change([&] {
            auto &d = state.doc;
            require(!d.clip.active(), "Clear animation before centering.");
            Pick all;
            all.all(d.mesh);
            V offset = -all.center(d.mesh);
            transform(d.mesh, all, false, {}, offset, {}, V(1, 1, 1));
            if (d.pivot) *d.pivot += offset;
            canvas->fit();
        });
    });
    r->addStretch();
}

void Workspace::pixelsUi(QHBoxLayout *page, QVBoxLayout *l, QVBoxLayout *r, bool billboard) {
    auto *create = commandGroup(page, "Create");
    auto *paint = commandGroup(page, "Paint");
    auto *images = commandGroup(page, "Image");
    if (!billboard) {
        brush = new QActionGroup(this);
        auto add = [this](Icon glyph, QString text) {
            auto *action = new QAction(icon(glyph), text, this);
            action->setCheckable(true);
            brush->addAction(action);
        };
        add(Icon::Pencil, "Pencil");
        add(Icon::Brush, "Brush");
        add(Icon::Fill, "Fill");
        add(Icon::Line, "Line");
        add(Icon::Rectangle, "Rectangle");
        add(Icon::Picker, "Picker");
        add(Icon::Eraser, "Eraser");
        brush->actions().first()->setChecked(true);
        connect(brush, &QActionGroup::triggered, this, [this] {
            resetNavigation();
            if (mode() == TextureMode) uvTool->setCurrentIndex(0);
            updateContext();
        });
    }
    for (auto *action : brush->actions())
        actionButton(paint, action)->setFixedWidth(29);
    auto *more = new QMenu(billboard ? "Frame" : "UV mapping", this);
    iconMenu(images, more, billboard ? Icon::Frames : Icon::UV);
    more->addAction("Show Inspector", this, [this] { inspector->open(); });
    more->addSeparator();
    auto *size = number(paint, "Size", 3, 1, 32, 0);
    size->setFixedWidth(75);
    page->addStretch();
    if (!billboard) {
        brushSize = size;
        button(l, "Show UV Inspector", [this] { inspector->open(); });
        uvTool = combo(l, {"Paint pixels", "UV faces", "UV vertices", "UV edges", "UV islands"}, "Texture tool");
        uvTool->setToolTip("Left-drag UVs to move. Shift-click to toggle. Right-drag still paints white.");
        auto *toolsMenu = more->addMenu("Texture tool");
        auto *modes = new QActionGroup(toolsMenu);
        for (int i = 0; i < uvTool->count(); ++i) {
            auto *action = toolsMenu->addAction(uvTool->itemText(i), this, [this, i] { uvTool->setCurrentIndex(i); });
            action->setCheckable(true);
            modes->addAction(action);
        }
        modes->actions().first()->setChecked(true);
        connect(uvTool, &QComboBox::currentIndexChanged, this, [this, modes](int i) {
            modes->actions().at(i)->setChecked(true);
            resetNavigation();
            if (i) uvOverlay->setChecked(true);
            if (mode() == TextureMode)
                message(i ? "Drag UVs to move. Shift-click to toggle. Escape cancels a drag."
                          : "Paint in 2D and inspect the result on the model.");
            if (state.uvPick && state.uvPick->mode >= Edges)
                state.uvPick = Pick{Triangles, state.uvPick->faces(state.doc.mesh)};
            updateContext();
            canvas->update();
        });
        title(l, "RGB565 texture");
        textureSize = combo(create, {"64 × 64", "128 × 64", "128 × 128"}, "Texture size");
        textureSize->setItemData(0, QSize(64, 64));
        textureSize->setItemData(1, QSize(128, 64));
        textureSize->setItemData(2, QSize(128, 128));
        textureSize->setFixedWidth(fontMetrics().horizontalAdvance("128 × 128") + 36);
        connect(textureSize, &QComboBox::currentIndexChanged, canvas, qOverload<>(&QWidget::update));
        command(create, icon(Icon::Texture), "New Texture", 0, [this] {
            if (!state.doc.texture.isNull() && !confirm(this, "Replace this texture?")) return;
            change([&] {
                auto &d = state.doc;
                ensureMapping(d);
                d.texture = QImage(textureSize->currentData().toSize(), QImage::Format_ARGB32);
                d.texture.fill(unpack565(pack565(ink)));
            });
            reportUVs();
        });

        title(r, "UV mapping");
        label(r, "Pick on the model or use a UV tool. Shift-click to add. Empty selection maps the whole mesh.");
        projection = combo(r, {"Box", "Planar X", "Planar Y", "Planar Z"}, "Projection");
        panelCommand(more, r, "Project UVs", [this] { editUVs(UVAction::Project); });
        uvMove[0] = number(r, "Move U", 0, -100, 100);
        uvMove[1] = number(r, "Move V", 0, -100, 100);
        uvAngle = number(r, "Rotate °", 0, -360, 360);
        uvScale = number(r, "Scale", 1, .001, 100);
        panelCommand(more, r, "Apply UV transform", [this] { editUVs(UVAction::Transform); });
        panelCommand(more, r, "Check UVs", [this] { reportUVs(); });
        panelCommand(more, r, "Select UV issues", [this] { reportUVs(true); });
        panelCommand(more, r, "Clear face tint", [this] { editUVs(UVAction::ClearTint); });
        title(r, "UV layout");
        panelCommand(more, r, "Snap to texels", [this] { editUVs(UVAction::Snap); });
        panelCommand(more, r, "Unwrap UVs", [this] { editUVs(UVAction::Unwrap); });
        panelCommand(more, r, "Pack UV islands", [this] { editUVs(UVAction::Pack); });
        panelCommand(more, r, "Stitch UV edge", [this] { editUVs(UVAction::Stitch); });
        label(r, "Pins and seams are draft guides. Model edits can clear them.");
        auto *pinRow = row(r);
        panelCommand(more, pinRow, "Pin UVs", [this] { markUVs(false, false); });
        panelCommand(more, pinRow, "Clear pins", [this] { markUVs(false, true); });
        panelCommand(more, r, "Mark UV seam", [this] { markUVs(true, false); });
        panelCommand(more, r, "Clear seams", [this] { markUVs(true, true); });
        title(r, "PicoCalc");
        button(r, "Bake to face colors", [this] { editUVs(UVAction::Bake); })
            ->setToolTip("Replace the draft texture with average face colors. Use Undo to restore it.");
        label(r, "PicoCalc builds bake a copy automatically. This button changes your draft.");
    } else {
        connect(brushSize, &QDoubleSpinBox::valueChanged, size, &QDoubleSpinBox::setValue);
        connect(size, &QDoubleSpinBox::valueChanged, brushSize, &QDoubleSpinBox::setValue);
        title(l, "PWBB billboard");
        label(l, "Pixels per side");
        sheetSize = combo(l, sides, "Pixels per side");
        sheetSize->setCurrentIndex(2);
        label(l, "Directions");
        sheetViews = combo(l, directions, "Directions");
        command(create, icon(Icon::Billboard), "New Billboard", 0, [this] { newSheet(); });
        command(create, icon(Icon::Bake), "Bake from Model…", 1230, [this] { tabs->setCurrentIndex(AnimationMode); });
        title(l, "Direction");
        auto *arrows = row(l);
        for (int d : {-1, 1})
            directionSteps << button(arrows, d < 0 ? "Previous" : "Next", [this, d] {
                int n = state.doc.sheet.views;
                state.direction = (state.direction + d + n) % n;
                updateUi();
            });
        title(r, "Frame");
        duplicatePose = panelCommand(more, r, "Duplicate pose", [this] {
            change([&] {
                auto &b = state.doc.sheet;
                require(b.count() > 0 && b.count() < 8, "Use 1–8 poses.");
                auto copy = b.frames.mid(state.frame * b.views, b.views);
                int k = ++state.frame * b.views;
                for (auto &img : copy)
                    b.frames.insert(k++, img);
            });
        });
        deletePose = panelCommand(more, r, "Delete pose", [this] {
            change([&] {
                auto &b = state.doc.sheet;
                require(b.count() > 1, "Keep one pose.");
                b.frames.remove(state.frame * b.views, b.views);
                state.frame = qMin(state.frame, b.count() - 1);
            });
        });
        auto *copy = row(r);
        copyFrame = panelCommand(more, copy, "Copy", [this] {
            if (!state.doc.sheet.frames.isEmpty())
                clipboard = state.doc.sheet.frames[state.frame * state.doc.sheet.views + state.direction];
            updateUi();
        });
        pasteFrame = panelCommand(more, copy, "Paste", [this] {
            change([&] {
                auto &b = state.doc.sheet;
                require(b.count() && !clipboard.isNull(), "Create a billboard and copy a frame first.");
                b.frames[state.frame * b.views + state.direction] = clipboard.scaled(b.side(), b.side());
            });
        });
        mirrorFrame = panelCommand(more, r, "Mirror frame", [this] {
            change([&] {
                auto &b = state.doc.sheet;
                require(b.count(), "Create a billboard first.");
                auto &img = b.frames[state.frame * b.views + state.direction];
#if QT_VERSION >= QT_VERSION_CHECK(6, 9, 0)
                img.flip(Qt::Horizontal);
#else
            img=img.mirrored(true,false);
#endif
            });
        });
        title(r, "Playback");
        sheetSpeed = number(r, "FPS", 8, .001, 60);
        sheetLoop = check(r, "Loop", true);
        worldHeight = number(r, "Height", 1, .001, 100000);
        facing = number(r, "View zero °", 0, -360, 360);
        auto adjust = [this] {
            if (!syncing)
                change([&] {
                    auto &b = state.doc.sheet;
                    b.fps = sheetSpeed->value();
                    b.loop = sheetLoop->isChecked();
                    b.height = worldHeight->value();
                    b.facing = facing->value();
                });
        };
        for (auto *s : {sheetSpeed, worldHeight, facing})
            connect(s, &QDoubleSpinBox::valueChanged, this, adjust);
        connect(sheetLoop, &QCheckBox::clicked, this, adjust);
    }

    command(images, icon(Icon::Import), "Import image…", 1120, [this] { imageFile(false); });
    (billboard ? saveFrame : saveTexture) =
        command(images, icon(Icon::ImageSave), "Save image…", 1280, [this] { imageFile(true); });
    label(l, billboard ? "Paint RGB332 pixels. Right-drag clears the mask."
                       : "RGB565 has no alpha. Right-drag paints white.");
    label(l, "Wheel to zoom. Middle-drag to pan.");
    l->addStretch();
    r->addStretch();
}
void Workspace::markUVs(bool seam, bool clear) {
    auto &marks = seam ? state.seams : state.pins;
    const auto &pick = currentPick();
    if (clear) marks.clear();
    else {
        if (!state.doc.mapped || pick.items.isEmpty() || (seam && pick.mode != Edges)) {
            message(seam ? "Select an edge with UV edges first." : "Select mapped UVs to pin first.");
            return;
        }
        marks.unite(seam ? pick.items : pick.corners(state.doc.mesh, false));
        uvOverlay->setChecked(true);
    }
    canvas->update();
    message(QString("%1 pinned corners · %2 marked edges").arg(state.pins.size()).arg(state.seams.size()));
}
void Workspace::editUVs(UVAction action) {
    UVEdit edit;
    edit.action = action;
    edit.axis = projection->currentIndex() - 1;
    edit.u = uvMove[0]->value();
    edit.v = uvMove[1]->value();
    edit.degrees = uvAngle->value();
    edit.scale = uvScale->value();
    edit.resolution = textureSize->currentData().toSize();
    edit.pins = state.pins;
    edit.seams = state.seams;
    State old = state;
    try {
        if (applyUVEdit(state.doc, currentPick(), edit)) {
            if (action == UVAction::Stitch) state.seams.subtract(currentPick().items);
            record(std::move(old));
            if (action == UVAction::Bake) tabs->setCurrentIndex(ModelMode);
        }
        if (action != UVAction::Bake && action != UVAction::ClearTint) reportUVs();
    } catch (const QString &error) {
        message("Blocked · " + error);
    }
}
void Workspace::reportUVs(bool select) {
    const auto &doc = state.doc;
    if (doc.mesh.isEmpty() || !doc.mapped) {
        message(!doc.texture.isNull() ? "Texture ready. Add a mesh to map it."
                : doc.mesh.isEmpty() ? "Create a mesh first." : "Choose Project UVs or create a texture first.");
        return;
    }
    if (!checkedUVs.isSharedWith(doc.mesh)) {
        uvReport = inspectUVs(doc.mesh);
        checkedUVs = doc.mesh;
    }
    if (select) {
        QSet<int> ids;
        for (const auto *list : {&uvReport.collapsed, &uvReport.outside, &uvReport.overlap})
            for (int i : *list) ids.insert(i);
        if (!ids.isEmpty()) {
            currentPick() = Pick{Triangles, ids};
            uvOverlay->setChecked(true);
            updateUi();
        }
    }
    message(uvReport.summary());
}
void Workspace::syncTextureSize() {
    textureSize->setCurrentIndex(qMax(0, textureSize->findData(state.doc.texture.size())));
}
void Workspace::syncSheetControls() {
    const auto &sheet = state.doc.sheet;
    sheetSize->setCurrentText(QString::number(sheet.count() ? sheet.side() : 32));
    sheetViews->setCurrentText(QString::number(sheet.views));
}

void Workspace::newSheet() {
    if (!state.doc.sheet.frames.isEmpty() && !confirm(this, "Replace the billboard frames?")) return;
    change([&] {
        state.baked = state.staleBake = false;
        auto &b = state.doc.sheet;
        b.views = sheetViews->currentText().toInt();
        b.frames.fill(blank(sheetSize->currentText().toInt()), b.views);
        state.frame = state.direction = 0;
    });
}

void Workspace::animationUi(QHBoxLayout *page, QVBoxLayout *l, QVBoxLayout *r) {
    auto *parts = commandGroup(page, "Parts");
    auto *poses = commandGroup(page, "Poses");
    auto *motionGroup = commandGroup(page, "Motion");
    auto *bake = commandGroup(page, "Create");
    page->addStretch();
    title(l, "Parts");
    part = combo(l, {}, "Active part");
    connect(part, &QComboBox::currentIndexChanged, this, [this](int i) {
        if (!syncing && i >= 0) setPart(i);
    });
    command(parts, icon(Icon::Part), "Create from selection", 0, [this] {
        change([&] {
            auto &d = state.doc;
            auto &c = d.clip;
            auto ids = state.pick.faces(d.mesh);
            require(!ids.isEmpty() && c.parts.size() < 16, "Select faces in Model. Up to 16 parts are supported.");
            int n = c.parts.size();
            V p = state.pick.center(d.mesh);
            float lo = 1e20, hi = -lo;
            for (int i : ids) {
                require(!d.mesh[i].owner, "Select faces still belonging to Model.");
                d.mesh[i].owner = n;
                for (auto v : d.mesh[i].v) {
                    lo = qMin(lo, v.p.y());
                    hi = qMax(hi, v.p.y());
                }
            }
            p.setY(lo);
            c.parts.append(Part{QString("Part %1").arg(n), 0, p, qMax(.001f, hi - lo)});
            for (auto &pose : c.poses)
                pose.append(Motion{});
            state.part = n;
        });
    });
    partName = new QLineEdit;
    partName->setAccessibleName("Part name");
    l->addWidget(partName);
    label(l, "Attach to");
    parentPart = combo(l, {}, "Parent part");
    for (int i = 0; i < 3; i++)
        pivot[i] = number(l, "Pivot " + axes[i]);
    bendLength = number(l, "Length", 1, .001, 10000);
    button(l, "Update part", [this] {
        change([&] {
            auto &c = state.doc.clip;
            auto &p = c.parts[state.part];
            p.name = partName->text().trimmed();
            require(!p.name.isEmpty() && p.name.toUtf8().size() <= 32, "Use a part name up to 32 bytes.");
            for (int i = 0; i < c.parts.size(); i++)
                require(i == state.part || p.name != c.parts[i].name, "Use a unique part name.");
            int parent = parentPart->currentData().toInt();
            for (int i = parent; i >= 0; i = c.parts[i].parent)
                require(i != state.part, "Part parenting cannot form a cycle.");
            p.parent = parent;
            p.length = bendLength->value();
            for (int j = 0; j < 3; j++)
                p.pivot[j] = pivot[j]->value();
            displayedPart = -1;
        });
    });
    button(l,"Remove Part…",[this] {
        const int index=state.part;
        const auto &clip=state.doc.clip;
        if(index<=0 || index>=clip.parts.size()){message("Choose an animation part. Model is required.");return;}
        const auto parent=clip.parts[clip.parts[index].parent].name;
        int faces=0,children=0;
        for(const auto &face:state.doc.mesh)faces+=face.owner==index;
        for(const auto &p:clip.parts)children+=p.parent==index;
        if(!confirm(this,QString("Remove %1 and its motion? Reassign %2 faces and %3 children to %4.")
            .arg(clip.parts[index].name).arg(faces).arg(children).arg(parent)))return;
        change([&]{state.doc.removePart(index);displayedPart=-1;state.part=0;});
    });
    button(l, "Clear parts and poses", [this] {
        if (!confirm(this, "Reset the animation and all part assignments?")) return;
        change([&] {
            displayedPart = -1;
            state.doc.clip = {};
            state.pose = state.part = 0;
            for (auto &t : state.doc.mesh)
                t.owner = 0;
        });
    });

    command(poses, icon(Icon::Duplicate), "Duplicate", 0, [this] {
        change([&] {
            auto &p = state.doc.clip.poses;
            require(p.size() < 8, "Maximum eight poses.");
            auto copy = p.at(state.pose);
            p.insert(++state.pose, copy);
        });
    });
    command(poses, icon(Icon::Delete), "Delete", 0, [this] {
        change([&] {
            auto &p = state.doc.clip.poses;
            require(p.size() > 1, "Keep one pose.");
            p.removeAt(state.pose);
            state.pose = qMin(state.pose, int(p.size()) - 1);
        });
    });
    fps = number(l, "FPS", 8, .001, 60);
    clipLoop = check(l, "Loop", true);
    title(l, "Motion preset");
    motion = combo(l, {"Sway", "Bend", "Bob", "Spin", "Flap"}, "Motion");
    motionAxis = combo(l, axes, "Motion axis");
    motionAxis->setCurrentIndex(2);
    strength = number(l, "Strength", 20);
    phase = number(l, "Phase °");
    invert = check(l, "Invert motion");
    command(motionGroup, icon(Icon::Motion), "Apply motion", 0, [this] {
        change([&] {
            auto &c = state.doc.clip;
            if (c.poses.size() == 1) {
                auto first = c.poses.first();
                c.poses.fill(first, 8);
            }
            int n = c.poses.size();
            int axis = motionAxis->currentIndex();
            double a = strength->value() * (invert->isChecked() ? -1 : 1);
            for (int i = 0; i < n; i++) {
                double t = double(i) / (c.loop ? n : n - 1),
                       delta = a * sin(2 * M_PI * t + qDegreesToRadians(phase->value()));
                auto &m = c.poses[i][state.part];
                m = {};
                switch (motion->currentIndex()) {
                case 1:
                    m.bend[axis] = delta;
                    break;
                case 2:
                    m.move[axis] = delta;
                    break;
                case 3:
                    m.rotation[axis] = a * t + phase->value();
                    break;
                default:
                    m.rotation[axis] = delta;
                }
            }
        });
    });
    auto *mirrorAxis = combo(l, {"Mirror X", "Mirror Z"}, "Mirror motion axis");
    auto *mirrorTarget = number(l, "To part #", 2, 1, 15, 0);
    auto *offset = number(l, "Pose offset", 0, 0, 7, 0);
    command(motionGroup, icon(Icon::Mirror), "Mirror motion", 1120, [this, mirrorAxis, mirrorTarget, offset] {
        change([&] {
            auto &c = state.doc.clip;
            int axis = mirrorAxis->currentIndex() * 2, to = mirrorTarget->value(), shift = offset->value();
            require(state.part > 0 && to < c.parts.size() && to != state.part,
                    "Choose two different non-root parts.");
            for (int i = 0; i < c.poses.size(); i++) {
                auto m = c.poses[i][state.part];
                m.move[axis] *= -1;
                for (int j = 0; j < 3; j++)
                    if (j != axis) {
                        m.rotation[j] *= -1;
                        m.bend[j] *= -1;
                    }
                c.poses[(i + shift) % c.poses.size()][to] = m;
            }
            c.mirror = {{"source", state.part}, {"target", to}, {"axis", axis}, {"offset", shift}, {"enabled", true}};
        });
    });
    l->addStretch();
    button(r,"Create 2D animation…",[this]{sprites::start(this,library,{}, {},&state.doc,state.pose);})
        ->setToolTip("Render this model or its poses into independent, paintable sprite frames");
    title(r, "Bake billboard");
    auto *resRow = row(r);
    label(resRow, "Pixels");
    resolution = combo(resRow, sides, "Resolution");
    auto *viewsRow = row(r);
    label(viewsRow, "Views");
    views = combo(viewsRow, directions, "Number of views");
    auto *frontRow = row(r);
    label(frontRow, "Front");
    front = combo(frontRow, {"+X", "+Z", "−X", "−Z"}, "Front");
    elevation = number(r, "Elevation °", 15, -45, 75);
    animated = check(r, "All poses", true);
    limited = check(r, "Pixel palette", true);
    outline = check(r, "Outline");
    auto adjust = [this] {
        if (!syncing)
            change([&] {
                auto &c = state.doc.clip;
                c.fps = fps->value();
                c.loop = clipLoop->isChecked();
                c.side = resolution->currentText().toInt();
                c.views = views->currentText().toInt();
                c.front = front->currentIndex();
                c.elevation = elevation->value();
                c.animated = animated->isChecked();
                c.palette = limited->isChecked();
                c.outline = outline->isChecked();
            });
    };
    for (auto *s : {fps, elevation})
        connect(s, &QDoubleSpinBox::valueChanged, this, adjust);
    for (auto *c : {animated, clipLoop, limited, outline})
        connect(c, &QCheckBox::clicked, this, adjust);
    for (auto *c : {resolution, views, front})
        connect(c, &QComboBox::currentIndexChanged, this, adjust);
    command(bake, icon(Icon::Bake), "Bake in Studio", 0, [this] { bakeBillboard(false); });
    command(bake, blenderIcon(), "Bake in Blender…", 0, [this] { bakeBillboard(true); })
        ->setToolTip("Bake in Blender… · Render in the background, up to 64 pixels and 45° elevation.");
    title(r, "Pose transform");
    for (int i = 0; i < 12; i++) {
        bool scale = i >= 6 && i < 9;
        auto *s = number(r, QStringList{"Move ", "Rotate ", "Scale ", "Bend "}[i / 3] + axes[i % 3], scale ? 1 : 0,
                         scale ? .001 : -100000, scale ? 1000 : 100000);
        transforms[i] = s;
        connect(s, &QDoubleSpinBox::valueChanged, this, [this, i](double value) {
            if (syncing) return;
            change([&] {
                auto &m = state.doc.clip.poses[state.pose][state.part];
                V *fields[] = {&m.move, &m.rotation, &m.scale, &m.bend};
                (*fields[i / 3])[i % 3] = value;
            });
        });
    }
    r->addStretch();
}
void Workspace::bakeBillboard(bool blender) {
    playback.stop();
    updateUi();
    if (state.doc.sheet.count() && !confirm(this, "Replace the existing billboard with this bake?")) return;
    std::optional<Asset> rendered;
    if (blender) {
        try {
            rendered = Blender::bake(this, state.doc, state.pose);
            if (!rendered) return;
        } catch (const QString &error) {
            QMessageBox::warning(this, "Bake in Blender", error);
            return;
        }
    }
    QApplication::setOverrideCursor(Qt::WaitCursor);
    change([&] {
        if (rendered) state.doc.sheet = Document::fromAsset(*rendered).sheet;
        else state.doc.bake(state.pose);
        state.baked = true;
        state.staleBake = false;
        state.frame = state.direction = 0;
        syncSheetControls();
        tabs->setCurrentIndex(BillboardMode);
    });
    QApplication::restoreOverrideCursor();
}

bool Workspace::keepStaleBake() {
    if (!state.staleBake) return true;
    playback.stop();
    QMessageBox dialog(QMessageBox::Warning, "Billboard needs review",
        "The model or animation changed after baking. Keep the existing frames, including any painted edits, "
        "or return to Animation to bake again.", QMessageBox::Cancel, this);
    auto *review = dialog.addButton("Review bake", QMessageBox::ActionRole);
    auto *keep = dialog.addButton("Keep existing frames", QMessageBox::AcceptRole);
    dialog.setDefaultButton(review);
    dialog.exec();
    if (dialog.clickedButton() == review) tabs->setCurrentIndex(AnimationMode);
    return dialog.clickedButton() == keep;
}

void Workspace::setPart(int index) {
    state.part = index;
    updateUi();
}
void Workspace::setFrame(int index) {
    (mode() == AnimationMode ? state.pose : state.frame) = index;
    updateUi();
}
void Workspace::step(int delta) {
    bool a = mode() == AnimationMode;
    int n = a ? state.doc.clip.poses.size() : state.doc.sheet.count();
    if (n) setFrame(((a ? state.pose : state.frame) + delta + n) % n);
}
void Workspace::updateUi() {
    syncing = true;
    auto &d = state.doc;
    auto &c = d.clip;
    auto &b = d.sheet;
    bool a = mode() == AnimationMode, bb = mode() == BillboardMode;
    apply->setEnabled(hasTarget && (bb || library.value(initialKey).billboard.isEmpty()));
    camera->setVisible(!bb);
    direction->setVisible(bb);
    if (direction->count() != b.views) {
        direction->clear();
        for (int i = 0; i < b.views; ++i)
            direction->addItem(QString("View %1 / %2").arg(i + 1).arg(b.views));
    }
    direction->setCurrentIndex(state.direction);
    direction->setEnabled(b.count() > 0 && b.views > 1);
    sizePanels();
    apply->setVisible(hasTarget);
    bool generating = mode() == ModelMode && state.generating();
    meshBar->setVisible(mode() == ModelMode && !generating);
    for (auto *action : meshActions) action->setEnabled(!d.mesh.isEmpty());
    colors->setVisible(!a && !generating);
    orbit->setVisible(!bb && (mode() != TextureMode || !d.mesh.isEmpty()));
    frameSelection->setVisible(!bb);
    limitSelection();
    if (shape || mode()!=ModelMode || generating || d.mesh.isEmpty()) pickVertex->setChecked(false);
    const bool lostTarget = shape && !shapeTargetValid();
    if (lostTarget) {
        shape.reset();
        if (canvas->gesture==Canvas::Shape) canvas->stopGesture();
    }
    pickVertex->setEnabled(!shape && !d.mesh.isEmpty());
    emptyBar->setVisible(mode()==ModelMode && !generating && d.mesh.isEmpty());
    frameSelection->setEnabled(!currentPick().items.isEmpty());
    bool frames = b.count() > 0;
    bool playable = (a ? c.poses.size() : b.count()) > 1;
    if (!playable) playback.stop();
    for (auto *button : {play, prev, next})
        button->setEnabled(playable);
    for (auto *button : directionSteps)
        button->setEnabled(frames && b.views > 1);
    duplicatePose->setEnabled(frames && b.count() < 8);
    deletePose->setEnabled(b.count() > 1);
    copyFrame->setEnabled(frames);
    pasteFrame->setEnabled(frames && !clipboard.isNull());
    mirrorFrame->setEnabled(frames);
    saveFrame->setEnabled(frames);
    saveTexture->setEnabled(!d.texture.isNull());
    libraryAction->setEnabled(!shape && (bb ? frames : !d.mesh.isEmpty()));
    save->setVisible(!(useRecipe && generating));
    save->setEnabled(libraryAction->isEnabled());
    exportAction->setEnabled(libraryAction->isEnabled());
    projectAction->setEnabled(!shape && !bb && !d.mesh.isEmpty());
    blenderAction->setEnabled(!shape && !bb && !d.mesh.isEmpty() && !c.active());
    blenderAction->setToolTip(bb || d.mesh.isEmpty() ? "Edit in Blender… · Select a model."
                              : c.active() ? Blender::staticMeshHint : "Edit in Blender…");
    projectAction->setToolTip(bb ? "Use Export… for PWBB or Save Billboard for the library"
                                 : "Save the model, texture and poses as an editable asset project ("
                                   + projectAction->shortcut().toString(QKeySequence::NativeText) + ")");
    uvOverlay->setVisible(mode() == TextureMode);
    for (auto *action : {orientation, vertexInfo, normals, lengths, culling})
        action->setVisible(!bb);
    updateContext();
    left->setCurrentIndex(generating ? 4 : int(mode()));
    right->setCurrentIndex(generating ? (d.generator.isEmpty() ? 5 : 4) : int(mode()));
    if(!generating)libraryAction->setVisible(true);
    syncGenerator(generating);
    strip->setVisible(a || bb);

    undo->setEnabled(shape || !past.isEmpty());
    redo->setEnabled(!shape && !future.isEmpty());

    isolate->setIcon(studio_icons::glyph(state.isolation.isEmpty()?studio_icons::Mark::Isolate:studio_icons::Mark::Eye));
    isolate->setText(state.isolation.isEmpty() ? "Isolate selection" : "Show all faces");
    selection->setCurrentIndex(state.pick.mode);
    // Pending part edits belong to the part, independent of the playback cursor.
    if (displayedPart != state.part) {
        displayedPart = state.part;
        part->clear();
        parentPart->clear();
        if (!state.part) parentPart->addItem("None", -1);
        for (int i = 0; i < c.parts.size(); i++) {
            auto text = QString("%1 · %2").arg(i).arg(c.parts[i].name);
            part->addItem(text);
            if (state.part && i != state.part) parentPart->addItem(text, i);
        }
        part->setCurrentIndex(state.part);
        auto &p = c.parts[state.part];
        partName->setText(p.name);
        parentPart->setCurrentIndex(parentPart->findData(p.parent));
        parentPart->setEnabled(state.part != 0);
        bendLength->setValue(p.length);
        for (int i = 0; i < 3; i++)
            pivot[i]->setValue(p.pivot[i]);
    }
    auto &m = c.poses[state.pose][state.part];
    int field = 0;
    for (auto v : {m.move, m.rotation, m.scale, m.bend})
        for (int i = 0; i < 3; i++)
            transforms[field++]->setValue(v[i]);
    fps->setValue(c.fps);
    clipLoop->setChecked(c.loop);
    resolution->setCurrentText(QString::number(c.side));
    views->setCurrentText(QString::number(c.views));
    front->setCurrentIndex(c.front);
    elevation->setValue(c.elevation);
    animated->setChecked(c.animated);
    limited->setChecked(c.palette);
    outline->setChecked(c.outline);
    sheetSpeed->setValue(b.fps);
    sheetLoop->setChecked(b.loop);
    worldHeight->setValue(b.height);
    facing->setValue(b.facing);

    int ms = qMax(1, qRound(qMin(2147483647., 1000. / (a ? c.fps : b.fps))));
    if (ms != playback.interval()) playback.setInterval(ms);
    play->setIcon(icon(playback.isActive() ? Icon::Pause : Icon::Play));
    play->setText(playback.isActive() ? "Pause" : "Play");
    timeline->setText(a           ? QString("Pose %1 / %2").arg(state.pose + 1).arg(c.poses.size())
                      : b.count() ? QString("Pose %1 / %2    ·    View %3 / %4")
                                        .arg(state.frame + 1)
                                        .arg(b.count())
                                        .arg(state.direction + 1)
                                        .arg(b.views)
                                  : "Empty");
    int bytes = 24 + c.views * (c.animated ? c.poses.size() : 1) * c.side * c.side * 9 / 8;
    auto cost=generating && !d.generator.isEmpty()?budget(d,detailProfile):QJsonObject{};
    stats->setToolTip({});
    stats->setText(generating && d.generator.isEmpty() ? "Empty model" : generating?QString("%1%2 / %3 triangles · %4 KiB")
                     .arg(cost["overTarget"].toBool()?"Over target · ":"").arg(d.mesh.size()).arg(cost["target"].toInt())
                     .arg((cost["geometryBytes"].toInt()+cost["uvBytes"].toInt())/1024.,0,'f',1)
                   : bb  ? QString("%1 px   ·   %2 bytes").arg(b.side()).arg(b.bytes())
                   : a ? QString("Bake · %1 bytes").arg(bytes)
                       : QString("%1 / 2048 triangles   ·   %2 faces selected")
                             .arg(d.mesh.size())
                             .arg(currentPick().faces(d.mesh).size()));
    message(generating && d.generator.isEmpty() ? "Choose a generator or preset in Generate → Generators."
            : useRecipe && generating ? "Choose Generate → Use Model to return to the original draft."
            : generating ? "Right-drag to orbit. Save to keep settings. Manual edits bake the mesh."
            : state.staleBake ? "Source changed since baking. Review the frames or bake again in Animation."
            : bb && hasTarget ? "Choose Save as new asset or apply the billboard to scene objects."
            : bb ? "Save Billboard adds the frames to the library. Export… writes PWBB."
            : a ? "Select faces in Model to make a moving part. Save Project… keeps the poses."
            : mode() == TextureMode && uvTool->currentIndex()
                ? "Drag UVs to move. Shift-click to toggle. Escape cancels a drag."
            : mode() == TextureMode
                ? "Paint in 2D and inspect the result on the model."
                : "Right-drag orbits. Middle-drag pans. F frames the selection.");
    const QString label = bb ? "Save Billboard" : "Save to Library";
    libraryAction->setText(label + " and Return to Scene");
    const QString target = bb ? "Store these billboard frames in the library and return to the scene."
                              : "Store the edited model in the library and return to the scene.";
    libraryAction->setToolTip(target + " (" + libraryAction->shortcut().toString(QKeySequence::NativeText) + ")");
    save->setText(label);
    save->setAccessibleName(label);
    save->setToolTip(libraryAction->toolTip());
    syncShape();
    if (lostTarget) message("Selection or model changed. The previous preview was cancelled.");
    else if (shape && mode()!=ModelMode) message("A shape preview is paused. Return to Model to apply or cancel.");
    canvas->update();
    syncing = false;
}

std::optional<Asset> Workspace::waitForBlender() {
    auto draft = state.doc.compile("Draft", false);
    // Keep the draft stable until the detached editor returns. Leave the host
    // window free to resize, minimize or move behind Blender.
    QList<QPointer<QWidget>> paused;
    for (auto *child : findChildren<QWidget *>(QString(), Qt::FindDirectChildrenOnly)) {
        if (child->isEnabled() && child != statusBar()) {
            paused.append(child);
            child->setEnabled(false);
        }
    }
    auto restore = qScopeGuard([&] {
        cancelBlender = nullptr;
        for (auto &child : paused)
            if (child) child->setEnabled(true);
        canvas->setFocus();
    });
    QDockWidget dock("Blender", this);
    dock.setObjectName("BlenderExchange");
    dock.setFeatures(QDockWidget::NoDockWidgetFeatures);
    dock.toggleViewAction()->setVisible(false);
    auto *title = new QWidget;
    (new QHBoxLayout(title))->setContentsMargins(0, 0, 0, 0);
    title->setFixedHeight(0);
    dock.setTitleBarWidget(title);
    auto *session = new QTabWidget;
    session->setDocumentMode(true);
    session->tabBar()->setObjectName("CommandTabs");
    auto *page = new QWidget;
    auto *line = new QHBoxLayout(page);
    line->setContentsMargins(10, 4, 10, 4);
    auto *progress = new QLabel("Starting Blender…");
    progress->setWordWrap(true);
    line->addWidget(progress, 1);
    if (!draft.texture.isEmpty()) {
        auto *texture = new QLabel("Studio keeps the original texture and imports your edited UVs.");
        texture->setWordWrap(true);
        line->addWidget(texture, 1);
    }
    cancelBlender = new QPushButton("Cancel");
    cancelBlender->setToolTip("Keep this draft and leave Blender open (Esc)");
    line->addWidget(cancelBlender);
    session->addTab(page, blenderIcon(), "Blender");
    dock.setWidget(session);
    addDockWidget(Qt::BottomDockWidgetArea, &dock);
    dock.show();
    cancelBlender->setFocus();
    message("In Blender’s right sidebar (N), choose Studio → Send to Studio. Cancel leaves Blender open.");
    return Blender::edit(std::move(draft), *progress, *cancelBlender);
}

void Workspace::editInBlender() {
    if (cancelBlender) return;
    playback.stop();
    if (state.doc.clip.active()) {
        QMessageBox::information(this, "Edit in Blender",
            "Blender edits static meshes. Save a project copy first, then use Animation → Clear parts and poses.");
        return;
    }
    try {
        auto result = waitForBlender();
        if (!result) {
            message("Blender editing ended. Your draft is unchanged.");
            return;
        }
        change([&] {
            auto edited = Document::fromAsset(*result);
            state.doc.mesh = std::move(edited.mesh);
            state.doc.mapped = edited.mapped;
            state.isolation.clear();
            state.uvPick.reset();
            state.pick.all(state.doc.mesh);
            displayedPart = -1;
        });
        tabs->setCurrentIndex(ModelMode);
        canvas->fit();
        message("Received mesh from Blender. Review the draft or use Undo.");
    } catch (const QString &error) {
        message("Blender editing failed. Your draft is unchanged.");
        QMessageBox::warning(this, "Edit in Blender", error);
    }
}

void Workspace::saveAsset() {
    try {
        bool bb = mode() == BillboardMode;
        companionKey.clear();
        if (!keepStaleBake()) return;
        auto asset = state.doc.compile(name->text(), bb);
        scope = apply->isEnabled() ? Apply(apply->currentIndex()) : LibraryOnly;
        if (scope!=LibraryOnly && validateAssignment) {
            auto issue=validateAssignment(scope==All,bb);
            if (!issue.isEmpty()) throw issue;
        }
        QString error;
        if (bb && (state.baked || state.modelEdited) && !state.doc.mesh.isEmpty()) {
            auto source = state.doc.compile(asset_names::suffixed(asset.name," source"), false);
            if (!storeAsset(source, *destination, error)) throw error;
            companionKey=source.key();
        }
        if (!bb && state.doc.sheet.count() && !state.baked &&
            !confirm(this, "Save only the model and discard the billboard draft?"))
            return;
        if (!bb && state.baked && state.doc.sheet.count()) {
            auto board = state.doc.compile(asset_names::suffixed(asset.name," billboard"), true);
            if (!storeAsset(board, *destination, error)) throw error;
            companionKey=board.key();
        }
        const bool newCopy = !destination->contains(asset.key());
        if (!storeAsset(asset, *destination, error)) throw error;
        savedKey = asset.key();
        if (session && !state.doc.generator.isEmpty()) *session = {state, name->text()};
        qInfo() << "Asset saved to library:" << (bb ? "billboard" : "mesh");
        if (newCopy && !state.doc.generator.isEmpty() && currentKey.isEmpty()) {
            AssetCategories groups;
            groups.assign(savedKey, generatorFor(state.doc.generator)->category);
        } else if (newCopy && !currentKey.isEmpty()) {
            AssetCategories groups;
            groups.reload();
            const auto category = groups.get(currentKey);
            if (!category.isEmpty()) groups.assign(savedKey, category);
        }
        loop.quit();
    } catch (const QString &error) {
        qWarning().noquote() << "Save to Library failed:" << error;
        message("Blocked · "+error+" · Correct the input and retry.");
    }
}
void Workspace::exportFile(bool source) {
    try {
        bool bb = !source && mode() == BillboardMode;
        if (bb && !keepStaleBake()) return;
        auto a = state.doc.compile(name->text(), bb);
        QString filter = bb       ? "PWBB (*.bin)"
                         : source ? "Sprite3D project (*.sprite3d)"
                                  : "Sprite3D mesh (*.sprite3d);;Rest mesh (*.bin)";
        QString suffix = bb ? ".bin" : ".sprite3d";
        auto suggested = a.name;
        suggested.replace('/', '_');
        suggested.replace('\\', '_');
        QString path = chooseSavePath(this, source ? "Save Project" : "Export game asset",
                                                    suggested + suffix, filter);
        if (path.isEmpty()) return;
        QFileInfo info(path);
        require(path.endsWith(suffix, Qt::CaseInsensitive) || (!source && path.endsWith(".bin", Qt::CaseInsensitive)),
                "Use the indicated file extension.");
        QString base = info.dir().filePath(info.completeBaseName());
        require(source || !QFile::exists(path + ".editor"),
                "Use a separate name for game exports. This file has project metadata.");
        const bool uv = QFile::exists(base + ".uv");
        const bool textures = QFile::exists(base + ".rgb565") || QFile::exists(path + ".uv") ||
                              QFile::exists(path + ".rgb565") || QFile::exists(path + ".json");
        const bool materials = uv || textures;
        require(bb || ((!textures || !a.texture.isEmpty()) && (!uv || !a.uv.isEmpty())),
                "Use a separate name to avoid stale texture companions.");
        if (((bb && QFile::exists(path + ".json")) || (!bb && (materials || QFile::exists(path + ".editor")))) &&
            !confirm(this, "Replace matching companion files too?"))
            return;
        auto error = exportAsset(a, path, source);
        if (!error.isEmpty()) throw error;
        if (source && state.doc.sheet.frames.isEmpty()) {
            clean = revision;
            savedName = name->text();
        }
        qInfo().noquote() << "Asset exported:" << info.fileName();
        message("Saved " + path);
    } catch (const QString &error) {
        qWarning().noquote() << "Asset export failed:" << error;
        message("Blocked · "+error+" · Correct the input and retry.");
    }
}
void Workspace::imageFile(bool write) {
    bool bb = mode() == BillboardMode;
    playback.stop();
    updateUi();
    auto &d = state.doc;
    auto current = [&]() -> QImage & {
        return bb ? d.sheet.frames[state.frame * d.sheet.views + state.direction] : d.texture;
    };
    if (write) {
        if (bb ? !d.sheet.count() : d.texture.isNull()) {
            message("Create an image first.");
            return;
        }
        QString path = chooseSavePath(this, "Save image", {},
                                                    bb ? "PNG (*.png)" : "PNG (*.png);;RGB565 (*.rgb565)");
        if (path.isEmpty()) return;
        QSaveFile file(path);
        bool ok = file.open(QIODevice::WriteOnly);
        if (ok && !bb && path.endsWith(".rgb565", Qt::CaseInsensitive)) {
            auto data = textureBytes(current());
            ok = file.write(data) == data.size();
        } else if (ok)
            ok = current().save(&file, "PNG");
        message(ok && file.commit() ? "Saved " + path : "Could not save image. " + file.errorString());
        return;
    }
    auto path =
        QFileDialog::getOpenFileName(this, "Import image", {}, bb ? "PNG (*.png)" : "Images (*.png *.rgb565)");
    if (path.isEmpty()) return;
    const auto before = revision;
    change([&] {
        QImage img;
        if (path.endsWith(".rgb565", Qt::CaseInsensitive)) {
            QFile f(path);
            require(f.open(QIODevice::ReadOnly), "Cannot read texture.");
            img = readTexture(f.read(32769));
        } else {
            QImageReader reader(path, "png");
            img = reader.read();
            require(!img.isNull(), reader.errorString());
        }
        if (bb && !d.sheet.count()) {
            d.sheet.views = sheetViews->currentText().toInt();
            d.sheet.frames.fill(blank(sheetSize->currentText().toInt()), d.sheet.views);
        }
        if (!bb) ensureMapping(d);
        QSize target = bb ? QSize(d.sheet.side(), d.sheet.side())
                       : path.endsWith(".rgb565", Qt::CaseInsensitive)
                           ? img.size()
                           : textureSize->currentData().toSize();
        current() = quantize(img.scaled(target, Qt::IgnoreAspectRatio, Qt::SmoothTransformation), bb);
    });
    if (!bb && revision != before) {
        syncTextureSize();
        reportUVs();
    }
}
} // namespace author
