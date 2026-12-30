#include "studio_icons.hpp"
#include "canvas_panel.hpp"
#include "canvas_feedback.hpp"
#include <QAction>
#include <QApplication>
#include <QCloseEvent>
#include <QLabel>
#include <QDockWidget>
#include <QMenu>
#include <QPointer>
#include <QRubberBand>
#include <QMainWindow>
#include <QMenuBar>
#include <QMouseEvent>
#include <QPainter>
#include <QScrollArea>
#include <QStatusBar>
#include <QTimer>
#include <QToolBar>
#include <QToolButton>
#include <QVBoxLayout>
#include <QWindow>
#include <algorithm>

namespace {
constexpr int dockBand=28;
class DockGuide final : public QRubberBand {
public:
    explicit DockGuide(QWidget *owner):QRubberBand(Rectangle,owner) {}
    Qt::DockWidgetArea active=Qt::NoDockWidgetArea;
    QSize extent;
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        const auto bounds=rect().adjusted(2,2,-2,-2);
        for(auto edge:{Qt::LeftDockWidgetArea,Qt::RightDockWidgetArea,Qt::TopDockWidgetArea,Qt::BottomDockWidgetArea}) {
            if(edge==active)continue;
            const bool side=edge==Qt::LeftDockWidgetArea || edge==Qt::RightDockWidgetArea;
            auto band=side?bounds.adjusted(0,dockBand,0,-dockBand):bounds.adjusted(dockBand,0,-dockBand,0);
            if(side)band.setWidth(dockBand-3);else band.setHeight(dockBand-3);
            if(edge==Qt::RightDockWidgetArea)band.moveRight(bounds.right());
            if(edge==Qt::BottomDockWidgetArea)band.moveBottom(bounds.bottom());
            canvas_feedback::destination(p,band,false);
        }
        if(active==Qt::NoDockWidgetArea)return;
        auto target=bounds;
        const int w=qMin(extent.width(),bounds.width()/3),h=qMin(extent.height(),bounds.height()/3);
        if(active==Qt::LeftDockWidgetArea)target.setWidth(w);
        if(active==Qt::RightDockWidgetArea)target.setLeft(bounds.right()-w+1);
        if(active==Qt::TopDockWidgetArea)target.setHeight(h);
        if(active==Qt::BottomDockWidgetArea)target.setTop(bounds.bottom()-h+1);
        canvas_feedback::destination(p,target,true);
        canvas_feedback::hint(p,target,target.center()-QPoint(54,0),"Dock here");
    }
};

// Older Transform panels can be narrower than the new Object Properties title.
// Let the Dock icon stand alone when the full label would clip the title.
class PanelHeader final : public QWidget {
  public:
    QToolButton *compactDock = nullptr;
    void resizeEvent(QResizeEvent *event) override {
        QWidget::resizeEvent(event);
        if (!compactDock) return;
        const int full = compactDock->fontMetrics().horizontalAdvance(compactDock->text()) + 28;
        const int room = width() - layout()->sizeHint().width() + compactDock->width();
        const bool compact = room < full;
        compactDock->setToolButtonStyle(compact ? Qt::ToolButtonIconOnly : Qt::ToolButtonTextBesideIcon);
        compactDock->setFixedWidth(compact ? 22 : full);
    }
};

// The Qt splitter stops at the panel border. Give the visible edge its
// own grab area, separate from the title used for moving the panel.
class DockGrip final : public QWidget {
    CanvasPanel *panel;
    Qt::DockWidgetArea area;
    bool side;
    QPoint start;
    QSize original;
    static constexpr int thickness = 6;

    void resizePanel(QPoint point) {
        const auto delta = point - start;
        QSize size = original;
        if (side) size.rwidth() += area == Qt::LeftDockWidgetArea ? delta.x() : -delta.x();
        else size.rheight() += area == Qt::TopDockWidgetArea ? delta.y() : -delta.y();
        panel->restoreDockExtent(size.expandedTo({1, 1}));
    }

  public:
    DockGrip(QDockWidget *dock, CanvasPanel *panel, Qt::DockWidgetArea area)
        : QWidget(dock), panel(panel), area(area),
          side(area == Qt::LeftDockWidgetArea || area == Qt::RightDockWidgetArea) {
        setObjectName("DockGrip");
        setCursor(side ? Qt::SplitHCursor : Qt::SplitVCursor);
        setAccessibleName(side ? "Resize panel width" : "Resize panel height");
        setToolTip(side ? "Drag left or right to resize the panel" : "Drag up or down to resize the panel");
        panel->layout()->setContentsMargins(area == Qt::RightDockWidgetArea ? thickness : 2,
                                            area == Qt::BottomDockWidgetArea ? thickness : 2,
                                            area == Qt::LeftDockWidgetArea ? thickness : 2,
                                            area == Qt::TopDockWidgetArea ? thickness : 2);
        dock->installEventFilter(this);
    }
    bool eventFilter(QObject *, QEvent *event) override {
        if (event->type() == QEvent::Resize || event->type() == QEvent::Show) {
            const auto size = parentWidget()->size();
            setGeometry(area == Qt::LeftDockWidgetArea ? size.width() - thickness : 0,
                        area == Qt::TopDockWidgetArea ? size.height() - thickness : 0,
                        side ? thickness : size.width(), side ? size.height() : thickness);
            raise();
        }
        return false;
    }
    void paintEvent(QPaintEvent *) override {
        QPainter painter(this);
        painter.setPen(Qt::NoPen);
        painter.setBrush(underMouse() || !original.isEmpty() ? palette().highlight() : palette().mid());
        painter.translate(rect().center());
        if (side) painter.rotate(90);
        painter.drawRoundedRect(-30,-1,60,3,1.5,1.5);
    }
    void enterEvent(QEnterEvent *) override { update(); }
    void leaveEvent(QEvent *) override { update(); }
    void mousePressEvent(QMouseEvent *event) override {
        if (event->button() != Qt::LeftButton) return;
        start = event->globalPosition().toPoint();
        original = parentWidget()->size();
    }
    void mouseMoveEvent(QMouseEvent *event) override {
        if (!original.isEmpty() && event->buttons().testFlag(Qt::LeftButton))
            resizePanel(event->globalPosition().toPoint());
    }
    void mouseReleaseEvent(QMouseEvent *event) override {
        if (event->button() != Qt::LeftButton || original.isEmpty()) return;
        resizePanel(event->globalPosition().toPoint());
        original = {};
        update();
    }
};
}

CanvasPanel::CanvasPanel(QMainWindow *host, const QString &title, const QString &id, QWidget *body, Position position,
                         QWidget *footer)
    : QFrame(host), host(host), position(position), footer(footer) {
    setObjectName(id);
    setWindowTitle(title);
    setAttribute(Qt::WA_StyledBackground);
    setProperty("canvasPanel", true);
    auto *outer = new QVBoxLayout(this);
    outer->setContentsMargins(2, 2, 2, 2);
    outer->setSpacing(0);
    auto *header = new PanelHeader;
    header->setObjectName("PanelHeader");
    auto *row = new QHBoxLayout(header);
    row->setContentsMargins(3, 2, 3, 2);
    row->setSpacing(2);
    handle = new QLabel(title);
    handle->setObjectName("PanelHandle");
    handle->setCursor(Qt::OpenHandCursor);
    handle->setToolTip("Drag to move. Release at a highlighted editor edge to dock.");
    handle->installEventFilter(this);
    row->addWidget(handle, 1);
    using M=studio_icons::Mark;
    auto button = [&](const QString &symbol, const QString &hint,M mark) {
        auto *b = new QToolButton;
        b->setObjectName("PanelButton");
        // Header clicks should leave keyboard focus on the active editor.
        // The same controls remain reachable with Tab.
        b->setFocusPolicy(Qt::TabFocus);
        b->setText(symbol);
        b->setIcon(studio_icons::glyph(mark));
        b->setIconSize({14,14});
        b->setFixedSize(22, 22);
        b->setToolTip(hint);
        b->setAccessibleName(hint);
        row->addWidget(b);
        return b;
    };
    collapseButton = button("▴", "Collapse panel",M::Up);
    auto *dockButton = button("Dock", "Dock panel",M::Dock);
    if (id=="TransformInspector") header->compactDock = dockButton;
    dockButton->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    dockButton->setFixedWidth(dockButton->fontMetrics().horizontalAdvance(dockButton->text())+28);
    auto *menu = new QMenu(dockButton);
    for (auto entry : {std::pair{"Dock Left", Qt::LeftDockWidgetArea}, {"Dock Right", Qt::RightDockWidgetArea},
                       {"Dock Top", Qt::TopDockWidgetArea}, {"Dock Bottom", Qt::BottomDockWidgetArea}}) {
        menu->addAction(entry.first, this, [this, area = entry.second] { dockAt(area); });
    }
    dockButton->setMenu(menu);
    dockButton->setPopupMode(QToolButton::InstantPopup);
    indicator = new DockGuide(host);
    indicator->setAttribute(Qt::WA_TransparentForMouseEvents);
    detachButton = button("↗", "Detach window",M::Expand);
    auto *close = button("×", "Close panel",M::Close);
    outer->addWidget(header);
    content = new QScrollArea;
    content->setFrameShape(QFrame::NoFrame);
    content->setWidgetResizable(true);
    content->setWidget(body);
    outer->addWidget(content, 1);
    if (footer) {
        auto *actions = new QHBoxLayout;
        actions->setContentsMargins(6, 0, 6, 0);
        actions->addWidget(footer);
        outer->addLayout(actions);
    }
    grip = new QLabel("◢");
    grip->setFixedSize(15, 13);
    grip->setAlignment(Qt::AlignCenter);
    grip->setCursor(Qt::SizeFDiagCursor);
    grip->setToolTip("Drag to resize this panel");
    grip->installEventFilter(this);
    outer->addWidget(grip, 0, Qt::AlignRight);
    toggle = new QAction(title, this);
    toggle->setCheckable(true);
    toggle->setProperty("panelToggle",true);
    connect(toggle, &QAction::toggled, this, [this](bool visible) {
        if (visible && firstOpen) {
            firstOpen = false;
            dockAt(this->position == Position::Tools ? Qt::LeftDockWidgetArea :
                   this->position == Position::Help ? Qt::RightDockWidgetArea : Qt::BottomDockWidgetArea);
        } else {
            // A hidden dock has no reliable QWidget size after restoreState.
            if (dock && !visible && !dock->isHidden()) hiddenDockSize = dock->size();
            if (dock && visible && !hiddenDockSize.isEmpty()) {
                const QSize previous = hiddenDockSize;
                hiddenDockSize = {};
                QTimer::singleShot(0, dock, [this, owner=dock, previous] {
                    if (dock == owner && toggle->isChecked()) restoreDockExtent(previous);
                });
            }
            syncVisibility();
        }
    });
    connect(toggle,&QAction::toggled,this,[this](bool visible){
        if(!visible || collapsed || !active)return;
        auto *field=content->focusWidget();
        if(field && field->isEnabled() && field->isVisibleTo(this))
            field->setFocus(Qt::OtherFocusReason);
    });
    connect(close, &QToolButton::clicked, this, [this] { toggle->setChecked(false); });
    connect(collapseButton, &QToolButton::clicked, this, [this] { setCollapsed(!collapsed); });
    connect(detachButton, &QToolButton::clicked, this, [this] { setDetached(!isWindow() && !dock); });
    connect(qApp, &QApplication::focusChanged, this, [this](QWidget *, QWidget *now) {
        if (now && isAncestorOf(now) && !isWindow() && !dock) raise();
    });
    resetPanel();
}

QRect CanvasPanel::workspaceBounds() const {
    QRect area = host->rect();
    // menuBar() would replace a custom menu widget while measuring the window.
    const auto *menu = host->menuWidget();
    int top = menu && !menu->isHidden() ? menu->geometry().bottom() : 0;
    for (auto *bar : host->findChildren<QToolBar *>(QString(), Qt::FindDirectChildrenOnly))
        if (!bar->isHidden() && host->toolBarArea(bar) == Qt::TopToolBarArea)
            top = qMax(top, bar->geometry().bottom());
    area.setTop(top + 6);
    area.setBottom(host->statusBar()->geometry().top() - 5);
    return area.adjusted(8, 0, -8, 0);
}

QRect CanvasPanel::canvasBounds() const {
    QRect views;
    if (auto *canvas = host->centralWidget(); canvas && canvas->objectName() == "AssetCanvas")
        views = canvas->geometry().adjusted(0, 0, 0, -56); // Keep the navigation bar clear.
    for (auto *view : host->findChildren<QDockWidget *>(QString(), Qt::FindDirectChildrenOnly)) {
        if ((view->objectName() == "SceneViewport" || view->objectName() == "LayoutMap") &&
            !view->isFloating() && !view->isHidden())
            views = views.united(view->geometry());
    }
    const QRect workspace = workspaceBounds();
    return views.isEmpty() ? workspace : workspace.intersected(views.adjusted(8, 0, -8, 0));
}

Qt::DockWidgetArea CanvasPanel::dropArea(QPoint global) const {
    const QRect bounds = workspaceBounds();
    const QPoint point = host->mapFromGlobal(global);
    if (!bounds.adjusted(-8, -4, 8, 4).contains(point)) return Qt::NoDockWidgetArea;
    const int left = point.x() - bounds.left(), right = bounds.right() - point.x();
    const int top = point.y() - bounds.top(), bottom = bounds.bottom() - point.y();
    const int distance = std::min({left, right, top, bottom});
    if (distance > dockBand) return Qt::NoDockWidgetArea;
    if (distance == left) return Qt::LeftDockWidgetArea;
    if (distance == right) return Qt::RightDockWidgetArea;
    return distance == top ? Qt::TopDockWidgetArea : Qt::BottomDockWidgetArea;
}

void CanvasPanel::previewDock(Qt::DockWidgetArea area) {
    if(!dragging || !moved){indicator->hide();return;}
    auto *guide=static_cast<DockGuide*>(indicator);
    guide->active=area;
    guide->extent=panelSize;
    guide->setGeometry(workspaceBounds());
    guide->show();
    // Some styles mask the interior of a native rubber band.
    guide->clearMask();
    guide->raise();
    guide->update();
}

void CanvasPanel::dockAt(Qt::DockWidgetArea area, bool restoreLayout) {
    if (dock && host->dockWidgetArea(dock) == area) return;
    setDetached(false);
    requestedArea = area;
    dock = new QDockWidget(windowTitle(), host);
    dock->setObjectName("Dock_" + objectName());
    if (position==Position::Help || position==Position::Tools) dock->setMinimumSize(264,184);
    // The scroll area keeps the controls reachable on short windows.
    if ((position==Position::Nodes || position==Position::Studio) && (area==Qt::TopDockWidgetArea || area==Qt::BottomDockWidgetArea))
        dock->setMinimumHeight(objectName()=="AudioPanel" ?
            qBound(160,content->widget()->minimumSizeHint().height()+44,300) : 160);
    dock->setFeatures(QDockWidget::NoDockWidgetFeatures);
    dock->toggleViewAction()->setVisible(false);
    auto *emptyTitle = new QWidget;
    // Give the hidden native title a valid minimum size hint during docking.
    auto *titleLayout = new QVBoxLayout(emptyTitle);
    titleLayout->setContentsMargins(0, 0, 0, 0);
    emptyTitle->setFixedHeight(0);
    dock->setTitleBarWidget(emptyTitle);
    dock->setWidget(this);
    new DockGrip(dock, this, area);
    // Both scene views are native right-area docks. Put the tool beside them.
    QDockWidget *neighbor = nullptr;
    if (area == Qt::RightDockWidgetArea) {
        for (auto *other : host->findChildren<QDockWidget *>(QString(), Qt::FindDirectChildrenOnly)) {
            if (other == dock || host->dockWidgetArea(other) != area || other->isFloating()) continue;
            if (host->centralWidget() && other->isHidden()) continue;
            if (other->objectName().startsWith("Dock_")) { neighbor = other; break; }
            if (!neighbor || (!other->isHidden() && (neighbor->isHidden() || other->x() > neighbor->x())))
                neighbor = other;
        }
    }
    if (neighbor)
        host->splitDockWidget(neighbor, dock, neighbor->objectName().startsWith("Dock_") ? Qt::Vertical : Qt::Horizontal);
    else
        host->addDockWidget(area, dock);
    detachButton->setIcon(studio_icons::glyph(studio_icons::Mark::Return));
    detachButton->setText("↙");
    detachButton->setToolTip("Return to canvas");
    detachButton->setAccessibleName(detachButton->toolTip());
    collapseButton->hide();
    setCollapsed(false);
    syncVisibility();
    if (!restoreLayout) {
        const bool side = area == Qt::LeftDockWidgetArea || area == Qt::RightDockWidgetArea;
        const QRect bounds = workspaceBounds();
        int extent = side ? qMin(panelSize.width(), bounds.width()/3) : qMin(panelSize.height(), bounds.height()/3);
        if (position == Position::Nodes)
            extent = side ? bounds.width()*2/5 : qBound(284, bounds.height()/2, 340);
        if (position == Position::Studio)
            extent = side ? bounds.width()*2/5 : qBound(330, bounds.height()/2, 480);
        if (position == Position::Help || position == Position::Tools)
            extent = side ? qBound(310, bounds.width()*3/8, 480) : qBound(220, bounds.height()/2, 350);
        if (objectName()=="SpritePanel")
            extent=side?qBound(440,bounds.width()/2,800):qBound(300,bounds.height()*2/3,620);
        // The views also live in docks. Give them the remaining space explicitly.
        QList<QDockWidget *> docks{dock};
        QList<int> sizes{qMax(1, extent)};
        QList<QDockWidget *> views;
        int remaining = (side ? host->width() : bounds.height()) - extent;
        for (auto *other : host->findChildren<QDockWidget *>(QString(), Qt::FindDirectChildrenOnly)) {
            if (other == dock || other->isHidden() || other->isFloating()) continue;
            if (other->objectName() == "SceneViewport" || other->objectName() == "LayoutMap")
                views.append(other);
            else if (other->objectName().startsWith("Dock_")) {
                const auto edge = host->dockWidgetArea(other);
                if (side == (edge == Qt::LeftDockWidgetArea || edge == Qt::RightDockWidgetArea)) {
                    const int size = side ? other->width() : other->height();
                    docks.append(other);
                    sizes.append(size);
                    remaining -= size;
                }
            }
        }
        for (auto *view : views) {
            docks.append(view);
            sizes.append(qMax(1, remaining / (side ? int(views.size()) : 1)));
        }
        host->resizeDocks(docks, sizes, side ? Qt::Horizontal : Qt::Vertical);
        // A tile canvas can claim all spare height on the first layout pass.
        if (position == Position::Studio && !side)
            QTimer::singleShot(0, dock, [this, owner=dock, extent] {
                if (dock == owner && toggle->isChecked()) restoreDockExtent({width(), extent});
            });
    }
}

void CanvasPanel::restoreDockExtent(QSize size) {
    if (!dock || dock->isHidden() || size.isEmpty()) return;
    const bool side = requestedArea == Qt::LeftDockWidgetArea || requestedArea == Qt::RightDockWidgetArea;
    const auto minimum = dock->minimumSize();
    const auto maximum = dock->maximumSize();
    const auto required = minimum.expandedTo(dock->minimumSizeHint());
    const auto spare = (host->size() - host->minimumSizeHint()).expandedTo(QSize(0, 0));
    const auto target = size.expandedTo(required).boundedTo(required + spare).boundedTo(maximum);
    // Both scene views are also docks. resizeDocks alone can distribute
    // the requested change across them and restore only half the distance.
    // Constrain the splitter for one layout pass, then let it move freely.
    if (side) dock->setFixedWidth(target.width());
    else dock->setFixedHeight(target.height());
    host->layout()->activate();
    dock->setMinimumSize(minimum);
    dock->setMaximumSize(maximum);
}

void CanvasPanel::syncDock() {
    // Restoring the 3D workspace can revive an older dock location or visibility.
    if (dock) dockAt(requestedArea);
    syncVisibility();
}

void CanvasPanel::leaveDock() {
    if (!dock) return;
    setParent(host, Qt::Widget);
    host->removeDockWidget(dock);
    dock->setObjectName({});
    dock->deleteLater();
    dock = nullptr;
    layout()->setContentsMargins(2, 2, 2, 2);
    hiddenDockSize = {};
    requestedArea = Qt::NoDockWidgetArea;
    collapseButton->show();
}

void CanvasPanel::setDefaultSize(QSize size) {
    if (placed || dock || isWindow() || panelSize == size) return;
    panelSize = size;
    fitToCanvas();
}

void CanvasPanel::expandWorkspace(bool expand) {
    if(fullCanvas==expand)return;
    fullCanvas=expand;
    open();
    if(expand)normalExtent=dock ? dock->size() : size();
    auto *floating=dock && dock->isFloating() ? static_cast<QWidget*>(dock) : isWindow() ? this : nullptr;
    if(floating) {
        if(expand)floating->showMaximized();
        else floating->showNormal();
    } else if(dock) restoreDockExtent(expand ? host->size() : normalExtent);
    else fitToCanvas();
}

void CanvasPanel::fitToCanvas() {
    if (isWindow() || dock) return;
    const QRect area = canvasBounds();
    if (area.width() <= 0 || area.height() <= 0) return;
    if(fullCanvas && !collapsed) {setGeometry(area);return;}
    int w = qMin(panelSize.width(), area.width());
    const bool compactLibrary = position == Position::Library && host->width() <= 1100;
    // On short canvases stack the collapsed Scene Objects bar directly below
    // the viewport title. Keep room for the library controls and navigation.
    const int browserTop = area.height() < 460 && (compactLibrary || compactLibraryOpen) ? 24 : 56;
    const int libraryTop = compactLibrary ? browserTop + 36 : 56;
    if (!placed && compactLibrary)
        w = qMin(w, qMax(226, host->width() / 4 - 14));
    if (!placed)
        w = qMin(area.width(), qMax(w, handle->parentWidget()->sizeHint().width() + 6));
    int available = area.height();
    if (!placed && host->centralWidget() && host->centralWidget()->objectName() == "AssetCanvas")
        available = qMax(110, available - (position == Position::Inspector ? 92 : 56));
    if (!placed && position == Position::Library)
        available = qMax(110, available - libraryTop - 56);
    const int h = qMin(collapsed ? layout()->minimumSize().height() : panelSize.height(), available);
    const int dx = area.width() - w, dy = area.height() - h;
    int x = qRound(dx * anchor.x()), y = qRound(dy * anchor.y());
    if (!placed) {
        // Leave the selected-object tool and orientation gizmo reachable above the panels.
        x = position == Position::Inspector ? dx : 0;
        if (position == Position::Library) {
            auto *browser = host->findChild<QFrame *>("SceneObjects", Qt::FindDirectChildrenOnly);
            x = qMin(dx, qMax(238, browser ? browser->width() + 10 : 0));
        }
        y = qMin(dy, position == Position::Inspector ? 92 : browserTop);
        if (position == Position::Nodes || position == Position::Studio) { x = dx / 2; y = dy; }
        if (position == Position::Help) { x = dx; y = dy / 2; }
        if (compactLibrary) {
            // Leave the map center available as a drop target below the browser header.
            x = 0;
            y = qMin(dy, libraryTop);
        }
    }
    setGeometry(QRect(area.topLeft() + QPoint(x, y), QSize(w, h)));
}

void CanvasPanel::resetPanel() {
    setDetached(false);
    placed = false;
    firstOpen = position == Position::Nodes || position == Position::Studio || position == Position::Help || position == Position::Tools;
    panelSize = position == Position::Browser ? QSize(228, 244) :
                position == Position::Nodes ? QSize(990, 510) :
                position == Position::Studio ? QSize(1100, 420) :
                (position == Position::Help || position == Position::Tools) ? QSize(880, 630) :
                position == Position::Library ? QSize(296, 486) : QSize(320, 680);
    setCollapsed(false);
    toggle->setChecked(position == Position::Browser);
    syncVisibility();
}

void CanvasPanel::setCompactLibraryOpen(bool open) {
    if (compactLibraryOpen == open) return;
    compactLibraryOpen = open;
    if (open && !collapsed) {
        setCollapsed(true);
        autoCollapsed = true;
    } else if (!open && autoCollapsed) {
        setCollapsed(false);
    }
}

void CanvasPanel::setCollapsed(bool value) {
    autoCollapsed = false;
    collapsed = value;
    content->setVisible(!value);
    if (footer) footer->setVisible(!value);
    grip->setVisible(!value && !dock);
    collapseButton->setIcon(studio_icons::glyph(value?studio_icons::Mark::Down:studio_icons::Mark::Up));
    collapseButton->setText(value ? "▾" : "▴");
    const QString hint = value ? "Expand panel" : "Collapse panel";
    collapseButton->setToolTip(hint);
    collapseButton->setAccessibleName(hint);
    if (isWindow()) resize(panelSize.width(), value ? layout()->minimumSize().height() : panelSize.height());
    else fitToCanvas();
}

void CanvasPanel::setDetached(bool detached) {
    if (!dock && isWindow() == detached) return;
    QPointer<QWidget> field=content->focusWidget();
    const QPoint global = mapToGlobal(QPoint());
    leaveDock();
    setParent(host, detached ? Qt::Tool | Qt::FramelessWindowHint : Qt::Widget);
    const QString hint = detached ? "Return to canvas" : "Detach window";
    detachButton->setIcon(studio_icons::glyph(detached?studio_icons::Mark::Return:studio_icons::Mark::Expand));
    detachButton->setText(detached ? "↙" : "↗");
    detachButton->setToolTip(hint);
    detachButton->setAccessibleName(hint);
    if (detached) move(global);
    setCollapsed(collapsed);
    syncVisibility();
    if(field && field->isVisible() && field->isEnabled())field->setFocus(Qt::OtherFocusReason);
}

void CanvasPanel::setWorkspaceActive(bool value) {
    active = value;
    syncVisibility();
}

void CanvasPanel::open() {
    setCollapsed(false);
    toggle->setChecked(true);
    syncVisibility();
    if (dock) dock->raise();
    QWidget *target = window();
    if (target->isMinimized()) target->showNormal();
    if (!target->isActiveWindow()) {
        target->raise();
        target->activateWindow();
    }
}

void CanvasPanel::syncVisibility() {
    fitToCanvas();
    const bool visible = active && toggle->isChecked();
    if (position == Position::Tools && visible && dock && requestedArea == Qt::LeftDockWidgetArea)
        host->setCorner(Qt::BottomLeftCorner, Qt::LeftDockWidgetArea);
    // Qt caches the dock's maximum size when it joins the layout. Show its
    // contents first so switching panels doesn't pin an empty dock to its minimum.
    if (dock && !visible) dock->hide();
    setVisible(visible);
    if (dock && visible) dock->show();
    if (visible && !dock) raise();
}

bool CanvasPanel::eventFilter(QObject *watched, QEvent *event) {
    if (watched != handle && watched != grip) return false;
    if(event->type()==QEvent::UngrabMouse || event->type()==QEvent::Hide)indicator->hide();
    if (event->type() == QEvent::MouseButtonPress) {
        auto *mouse = static_cast<QMouseEvent *>(event);
        if (mouse->button() != Qt::LeftButton) return false;
        raise();
        dragStart = mouse->globalPosition().toPoint();
        dragGeometry = geometry();
        handleOffset = dragStart - mapToGlobal(QPoint());
        dragging = true;
        moved = false;
        if (watched == handle && isWindow() && QGuiApplication::platformName().startsWith("wayland") && windowHandle() && windowHandle()->startSystemMove())
            dragging = false;
        return true;
    }
    if (event->type() == QEvent::MouseButtonRelease && dragging) {
        const auto *mouse = static_cast<QMouseEvent *>(event);
        dragging = false;
        previewDock(Qt::NoDockWidgetArea);
        if (QWidget::mouseGrabber() == handle) handle->releaseMouse();
        const auto area = dropArea(mouse->globalPosition().toPoint());
        if (moved && watched == handle && area != Qt::NoDockWidgetArea) dockAt(area);
        return true;
    }
    if (event->type() != QEvent::MouseMove || !dragging) return false;
    auto *mouse = static_cast<QMouseEvent *>(event);
    if (!(mouse->buttons() & Qt::LeftButton)) return false;
    const QPoint delta = mouse->globalPosition().toPoint() - dragStart;
    if (watched == handle) {
        if (!moved && delta.manhattanLength() < QApplication::startDragDistance()) return true;
        moved = true;
        if (dock) {
            setDetached(false);
            handle->grabMouse();
            dragGeometry.moveTopLeft(host->mapFromGlobal(dragStart - handleOffset));
        }
        previewDock(dropArea(mouse->globalPosition().toPoint()));
    }
    if (watched == grip) {
        panelSize = (dragGeometry.size() + QSize(delta.x(), delta.y())).expandedTo(QSize(180, 110));
        if (isWindow()) { resize(panelSize); return true; }
    } else if (isWindow()) {
        move(dragGeometry.topLeft() + delta);
        return true;
    }
    const QRect area = canvasBounds();
    const QPoint local = dragGeometry.topLeft() - area.topLeft() + (watched == handle ? delta : QPoint());
    if (watched == grip)
        panelSize = panelSize.boundedTo(QSize(area.width() - local.x(), area.height() - local.y()));
    const int dx = qMax(1, area.width() - panelSize.width());
    const int dy = qMax(1, area.height() - (collapsed ? height() : panelSize.height()));
    anchor = {qBound(0., double(local.x()) / dx, 1.), qBound(0., double(local.y()) / dy, 1.)};
    placed = true;
    fitToCanvas();
    return true;
}

void CanvasPanel::closeEvent(QCloseEvent *event) {
    toggle->setChecked(false);
    event->accept();
}

QVariantMap CanvasPanel::state() const {
    QVariantMap values{{"visible", toggle->isChecked()}, {"size", panelSize}, {"anchor", anchor}, {"placed", placed},
                       {"dockArea", int(dock ? host->dockWidgetArea(dock) : Qt::NoDockWidgetArea)},
                       {"collapsed", collapsed && !autoCollapsed}, {"window", isWindow() ? saveGeometry() : QByteArray()}};
    if (firstOpen) values.insert("firstOpen",true);
    if (dock && !hiddenDockSize.isEmpty()) values.insert("hiddenDockSize", hiddenDockSize);
    return values;
}

void CanvasPanel::restore(const QVariantMap &values) {
    if (values.isEmpty()) return;
    firstOpen = values.value("firstOpen").toBool();
    panelSize = values.value("size", panelSize).toSize().expandedTo(QSize(180, 110));
    anchor = values.value("anchor").toPointF();
    placed = values.value("placed").toBool();
    if (!placed && position == Position::Library && panelSize == QSize(248, 354))
        panelSize = QSize(296, 486);
    const bool savedCollapsed = values.value("collapsed").toBool();
    if (autoCollapsed || collapsed != savedCollapsed) setCollapsed(savedCollapsed);
    const int area = values.value("dockArea").toInt();
    if (area == Qt::LeftDockWidgetArea || area == Qt::RightDockWidgetArea ||
        area == Qt::TopDockWidgetArea || area == Qt::BottomDockWidgetArea) {
        toggle->setChecked(values.value("visible").toBool());
        dockAt(Qt::DockWidgetArea(area), true);
        hiddenDockSize = values.value("hiddenDockSize").toSize();
    } else {
        restoreDock(values.value("visible").toBool(), values.value("window").toByteArray());
    }
}

void CanvasPanel::restoreDock(bool visible, const QByteArray &floatingGeometry) {
    setDetached(!floatingGeometry.isEmpty());
    if (isWindow()) restoreGeometry(floatingGeometry);
    toggle->setChecked(visible);
    syncVisibility();
}
