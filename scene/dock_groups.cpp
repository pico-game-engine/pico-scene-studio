#include "dock_groups.hpp"
#include "canvas_panel.hpp"
#include "canvas_feedback.hpp"
#include "studio_icons.hpp"
#include <QAction>
#include <QApplication>
#include <QDockWidget>
#include <QJsonArray>
#include <QLabel>
#include <QMainWindow>
#include <QMenu>
#include <QMouseEvent>
#include <QPointer>
#include <QScopedValueRollback>
#include <QTabBar>
#include <QToolButton>
#include <QVBoxLayout>
#include <QWindow>

namespace {
using Area = Qt::DockWidgetArea;
const QMap<QString,Area> edges{{"left", Qt::LeftDockWidgetArea}, {"right", Qt::RightDockWidgetArea},
                               {"top", Qt::TopDockWidgetArea}, {"bottom", Qt::BottomDockWidgetArea}};
using Mark = studio_icons::Mark;
QToolButton *button(QWidget *row, const QString &label, Mark icon) {
    auto *b = new QToolButton(row);
    b->setObjectName("PanelButton");
    b->setToolTip(label);
    b->setAccessibleName(label);
    b->setIcon(studio_icons::glyph(icon));
    b->setIconSize({14,14});
    b->setFixedSize(22,22);
    b->setFocusPolicy(Qt::TabFocus);
    row->layout()->addWidget(b);
    return b;
}
QHBoxLayout *header(QWidget *row) {
    row->setObjectName("PanelHeader");
    auto *layout = new QHBoxLayout(row);
    layout->setContentsMargins(2,2,2,2);
    layout->setSpacing(1);
    return layout;
}
QAction *action(QWidget *w) {
    if (auto *p = dynamic_cast<CanvasPanel *>(w)) return p->toggleAction();
    return static_cast<QDockWidget *>(w)->toggleViewAction();
}
Qt::DockWidgetAreas areas(QWidget *w) {
    auto *native = qobject_cast<QDockWidget *>(w);
    return native ? native->allowedAreas() : Qt::AllDockWidgetAreas;
}
void dragHandle(QMainWindow *, QWidget *, QWidget *);
void fillMenu(QMenu *, QMainWindow *, QWidget *);
}

// Members remain the original live editors. Only the group occupies an entry in
// the main-window splitter. Its visible page owns keyboard focus and playback.
class PanelGroup final : public QDockWidget {
public:
    QMainWindow *host;
    QTabBar *bar;
    QToolButton *fold;
    QList<QWidget *> members;
    QSet<QWidget *> opened;
    QPointer<QWidget> current;
    QHash<QWidget *,QPointer<QWidget>> focus;
    bool updating = false, collapsed = false;
    QSize expanded;

    static PanelGroup *of(const QWidget *w) {
        auto *body = w ? w->parentWidget() : nullptr;
        return body ? dynamic_cast<PanelGroup *>(body->parentWidget()) : nullptr;
    }
    static QList<PanelGroup *> groups(QMainWindow *host) {
        QList<PanelGroup *> result;
        for (auto *w : host->findChildren<QDockWidget *>(QString(),Qt::FindDirectChildrenOnly))
            if (auto *g = dynamic_cast<PanelGroup *>(w); g && !g->members.isEmpty()) result << g;
        return result;
    }
    static QMap<QString,QWidget *> panels(QMainWindow *host) {
        QMap<QString,QWidget *> result;
        // A drag only needs top-level panels, never the thousands of controls
        // inside their editors. Do not mix the asset and scene workspaces.
        for (auto *child:host->findChildren<QWidget *>(QString(),Qt::FindDirectChildrenOnly)) {
            if (auto *g=dynamic_cast<PanelGroup *>(child)) {
                for (auto *w:g->members) result.insert(w->objectName(),w);
                continue;
            }
            auto *dock=qobject_cast<QDockWidget *>(child);
            if (dock && dock->property("groupable").toBool()) {
                result.insert(dock->objectName(),dock);
                continue;
            }
            auto *panel=dynamic_cast<CanvasPanel *>(dock ? dock->widget() : child);
            if (panel && panel->host==host) result.insert(panel->objectName(),panel);
        }
        return result;
    }
    static QDockWidget *container(QWidget *w) {
        if (auto *g = of(w)) return g;
        if (auto *p = dynamic_cast<CanvasPanel *>(w)) return p->dock;
        return qobject_cast<QDockWidget *>(w);
    }
    static bool available(QWidget *w) {
        auto *p = dynamic_cast<CanvasPanel *>(w);
        return (!p || p->active) && action(w)->isEnabled();
    }
    static void canvas(CanvasPanel *p, QPoint global) {
        p->setDetached(false);
        p->firstOpen = false;
        const auto bounds = p->canvasBounds();
        const auto pos = p->host->mapFromGlobal(global) - bounds.topLeft();
        p->anchor = {qBound(0.,double(pos.x())/qMax(1,bounds.width()-p->panelSize.width()),1.),
                     qBound(0.,double(pos.y())/qMax(1,bounds.height()-p->panelSize.height()),1.)};
        p->placed = true;
        p->toggle->setChecked(true);
        p->syncVisibility();
    }
    static void dockPanel(CanvasPanel *p,Area side) { p->dockAt(side);p->open(); }
    static void floatPanel(CanvasPanel *p) { p->firstOpen=false;p->setDetached(true);p->open(); }
    static QRect bounds(CanvasPanel *p) { return p->workspaceBounds(); }
    static Area edge(CanvasPanel *p,QPoint global) { return p->dropArea(global); }

    PanelGroup(QMainWindow *host, QString id) : QDockWidget(host), host(host) {
        setObjectName(id);
        setFeatures(QDockWidget::DockWidgetMovable | QDockWidget::DockWidgetFloatable);
        toggleViewAction()->setVisible(false);
        auto *body = new QWidget;
        auto *stack = new QVBoxLayout(body);
        stack->setContentsMargins(0,0,0,0);
        setWidget(body);
        auto *row = new QWidget;
        auto *layout = header(row);
        auto *grip = new QLabel("⠿");
        grip->setObjectName("GroupHandle");
        grip->setFixedWidth(18);
        grip->setAlignment(Qt::AlignCenter);
        grip->setToolTip("Drag to move the whole group");
        grip->setCursor(Qt::OpenHandCursor);
        layout->addWidget(grip);
        dragHandle(host,this,grip);
        bar = new QTabBar;
        bar->setObjectName("DockTabs");
        bar->setAccessibleName("Panel tabs");
        bar->setDrawBase(false);
        bar->setExpanding(false);
        bar->setUsesScrollButtons(true);
        bar->setElideMode(Qt::ElideRight);
        bar->setFocusPolicy(Qt::StrongFocus);
        bar->setMinimumWidth(84);
        bar->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
        layout->addWidget(bar,1);
        dragHandle(host,this,bar);
        connect(bar,&QTabBar::currentChanged,this,[this](int i) {
            if (!updating && i>=0) select(members.at(i),true);
        });
        connect(bar,&QTabBar::tabMoved,this,[this](int from,int to) { members.move(from,to); });
        fold = button(row,"Collapse group",Mark::Up);
        connect(fold,&QToolButton::clicked,this,[this]{setFolded(!collapsed);});
        auto *menuButton = button(row,"Dock group and panel",Mark::Dock);
        auto *menu = new QMenu(menuButton);
        connect(menu,&QMenu::aboutToShow,this,[this,menu]{
            for (auto *child:menu->findChildren<QMenu *>(QString(),Qt::FindDirectChildrenOnly)) delete child;
            menu->clear();
            if (current) fillMenu(menu,this->host,current);
        });
        menuButton->setMenu(menu);
        menuButton->setPopupMode(QToolButton::InstantPopup);
        auto *detach = button(row,"Detach group",Mark::Expand);
        connect(detach,&QToolButton::clicked,this,[this]{setFloating(!isFloating());});
        connect(this,&QDockWidget::topLevelChanged,detach,[detach](bool outside){
            detach->setIcon(studio_icons::glyph(outside?Mark::Return:Mark::Expand));
            detach->setToolTip(outside?"Dock group":"Detach group");
            detach->setAccessibleName(detach->toolTip());
        });
        connect(button(row,"Close panel",Mark::Close),&QToolButton::clicked,this,[this]{
            if (current) select(current,false);
        });
        setTitleBarWidget(row);
    }

    bool eligible(QWidget *w) const { return opened.contains(w) && available(w); }
    void render(bool giveFocus=false) {
        if (updating) return;
        QScopedValueRollback guard(updating,true);
        if (!current || !eligible(current)) {
            current = nullptr;
            for (auto *w:members) if (eligible(w)) { current=w; break; }
        }
        // Uncheck the old ribbon command before checking the new one. Do not
        // close its tab or dispatch the command that created its working copy.
        for (int i=0;i<members.size();++i) {
            auto *w=members.at(i);
            bar->setTabVisible(i,eligible(w));
            if (w!=current || collapsed) {
                if (w->focusWidget()) focus[w]=w->focusWidget();
                w->hide();
                action(w)->setChecked(false);
            }
        }
        if (current) {
            setWindowTitle(current->windowTitle());
            bar->setCurrentIndex(members.indexOf(current));
            if (!collapsed) {
                current->show();
                action(current)->setChecked(true);
            }
        }
        setVisible(current!=nullptr);
        if (giveFocus && current && !collapsed) {
            auto *field=focus.value(current).data();
            if (field && field->isEnabled() && field->isVisibleTo(current)) field->setFocus();
            else bar->setFocus();
        }
    }
    void select(QWidget *w,bool on) {
        if (updating) return;
        if (on) {
            opened.insert(w);
            current=w;
            if (collapsed) setFolded(false);
        } else opened.remove(w);
        render(on);
        if (on && isFloating()) { raise(); activateWindow(); }
    }
    void setFolded(bool value) {
        if (collapsed==value) return;
        collapsed=value;
        if (collapsed) expanded=size();
        fold->setIcon(studio_icons::glyph(value?Mark::Down:Mark::Up));
        fold->setToolTip(value?"Expand group":"Collapse group");
        fold->setAccessibleName(fold->toolTip());
        widget()->setVisible(!value);
        setMaximumHeight(value?titleBarWidget()->sizeHint().height()+4:QWIDGETSIZE_MAX);
        render();
        if (!value && expanded.isValid()) {
            if (isFloating()) resize(expanded);
            else host->resizeDocks({this},{expanded.height()},Qt::Vertical);
        }
    }
    void append(QWidget *w,bool visible) {
        QScopedValueRollback guard(updating,true);
        if (auto *p=dynamic_cast<CanvasPanel *>(w)) {
            p->firstOpen=false;
            p->leaveDock();
            p->setCollapsed(false);
            p->handle->parentWidget()->hide();
            p->grip->hide();
        } else {
            auto *d=static_cast<QDockWidget *>(w);
            // Qt saves a placeholder even for an unnamed dock. Use a stable
            // alternate name so restoreState cannot reclaim a nested page
            // and place() can retire the slot when the panel leaves the group.
            auto id=d->objectName();
            d->setObjectName("Grouped_"+id);
            host->removeDockWidget(d);
            d->setObjectName(id);
            d->titleBarWidget()->hide();
            d->titleBarWidget()->setFixedHeight(0);
        }
        w->setParent(widget(),Qt::Widget);
        widget()->layout()->addWidget(w);
        w->hide();
        members<<w;
        if (visible) opened.insert(w);
        const auto i=bar->addTab(w->windowTitle());
        bar->setTabToolTip(i,w->windowTitle()+" · Drag to rearrange or separate. Right-click for docking.");
        setAllowedAreas(allowedAreas() & areas(w));
        connect(action(w),&QAction::changed,this,&PanelGroup::refreshAvailability,Qt::UniqueConnection);
        if (auto *d=qobject_cast<QDockWidget *>(w)) d->installEventFilter(this);
    }
    void refreshAvailability() {
        if (updating) return;
        for (int i=0;i<members.size();++i)
            if (bar->isTabVisible(i)!=eligible(members.at(i))) {render();break;}
    }
    bool eventFilter(QObject *sender,QEvent *event) override {
        if (event->type()==QEvent::WindowTitleChange) {
            auto *w=static_cast<QWidget *>(sender);
            int i=members.indexOf(w);
            if (i>=0) {
                bar->setTabText(i,w->windowTitle());
                bar->setTabToolTip(i,w->windowTitle()+" · Drag to rearrange or separate. Right-click for docking.");
                if (w==current) setWindowTitle(w->windowTitle());
            }
        }
        if (!updating && (event->type()==QEvent::ShowToParent || event->type()==QEvent::HideToParent)) {
            auto *w=static_cast<QWidget *>(sender);
            if (members.contains(w)) select(w,event->type()==QEvent::ShowToParent);
        }
        return false;
    }
    void take(QWidget *w) {
        QScopedValueRollback guard(updating,true);
        disconnect(action(w),&QAction::changed,this,&PanelGroup::refreshAvailability);
        w->removeEventFilter(this);
        bar->removeTab(members.indexOf(w));
        members.removeOne(w);
        opened.remove(w);
        focus.remove(w);
        if (current==w) current=nullptr;
        widget()->layout()->removeWidget(w);
        w->setParent(host,Qt::Widget);
        if (auto *p=dynamic_cast<CanvasPanel *>(w)) {
            p->handle->parentWidget()->show();
            p->detachButton->setIcon(studio_icons::glyph(Mark::Expand));
            p->detachButton->setText("↗");
            p->detachButton->setToolTip("Detach window");
            p->detachButton->setAccessibleName(p->detachButton->toolTip());
            p->setCollapsed(false);
        } else {
            auto *title=static_cast<QDockWidget *>(w)->titleBarWidget();
            title->setMaximumHeight(QWIDGETSIZE_MAX);
            title->show();
        }
        auto allowed=Qt::DockWidgetAreas(Qt::AllDockWidgetAreas);
        for (auto *member:members) allowed &= areas(member);
        setAllowedAreas(allowed);
    }
    static QDockWidget *place(QMainWindow *host, QWidget *w,Area area,bool visible) {
        if (auto *p=dynamic_cast<CanvasPanel *>(w)) {
            p->dockAt(area,true);
            p->toggleAction()->setChecked(visible);
            p->syncVisibility();
            return p->dock;
        }
        auto *dock=static_cast<QDockWidget *>(w);
        const auto id=dock->objectName();
        const bool returning=host->dockWidgetArea(dock)==Qt::NoDockWidgetArea;
        if (returning) dock->setObjectName("Grouped_"+id);
        host->addDockWidget(area,dock);
        if (returning) dock->setObjectName(id);
        dock->setVisible(visible);
        return dock;
    }
    void finishRemoval() {
        if (members.size()>1) { render(); return; }
        const auto area=host->dockWidgetArea(this);
        if (!members.isEmpty()) {
            auto *last=members.first();
            const bool show=eligible(last);
            take(last);
            auto *replacement=place(host,last,area,show);
            if (isFloating()) {
                replacement->setFloating(true);
                replacement->setGeometry(geometry());
            } else host->splitDockWidget(this,replacement,Qt::Vertical);
        }
        host->removeDockWidget(this);
        setObjectName({});
        deleteLater();
    }
};

namespace {
using Group = PanelGroup;
Area preferred(QWidget *w) {
    if (w->objectName()=="SceneObjects" || w->objectName()=="AssetLibrary" ||
        w->objectName()=="AssetToolsPanel") return Qt::LeftDockWidgetArea;
    return areas(w).testFlag(Qt::RightDockWidgetArea) ? Qt::RightDockWidgetArea : Qt::BottomDockWidgetArea;
}
Area location(QMainWindow *host,QWidget *w) {
    auto *dock=Group::container(w);
    const auto area=dock ? host->dockWidgetArea(dock) : Qt::NoDockWidgetArea;
    return area==Qt::NoDockWidgetArea ? preferred(w) : area;
}
void split(QMainWindow *host,QDockWidget *target,QDockWidget *dock,Area side) {
    const bool horizontal=side==Qt::LeftDockWidgetArea || side==Qt::RightDockWidgetArea;
    const auto axis=horizontal ? Qt::Horizontal : Qt::Vertical;
    host->splitDockWidget(target,dock,axis);
    // Qt only inserts after its reference. Exchange their layout slots for
    // left/top drops without moving any of the other splitters.
    if (side==Qt::LeftDockWidgetArea || side==Qt::TopDockWidgetArea) {
        const auto first=target->objectName(),second=dock->objectName();
        target->setObjectName(second);
        dock->setObjectName(first);
        const auto layout=host->saveState(1);
        target->setObjectName(first);
        dock->setObjectName(second);
        host->restoreState(layout,1);
    }
    host->resizeDocks({target,dock},{1,1},axis);
}
QString nextName(QMainWindow *host) {
    int i=0;
    while (host->findChild<QDockWidget *>("PanelGroup"+QString::number(i),Qt::FindDirectChildrenOnly)) ++i;
    return "PanelGroup"+QString::number(i);
}

// The menu, mouse gestures and MCP all enter here, including validation.
QString arrange(QMainWindow *host,QWidget *source,QString op,QWidget *target=nullptr,
                Area side=Qt::NoDockWidgetArea,int index=-1,bool preview=false,QPoint point={}) {
    if (!source || !Group::available(source)) return "Choose an available panel.";
    auto *group=Group::of(source);
    if (op=="reorder") {
        if (!group || index<0 || index>=group->members.size()) return "Choose a tab index within the group.";
        if (!preview) group->bar->moveTab(group->members.indexOf(source),index);
        return {};
    }
    if (op=="activate" || op=="hide") {
        if (!group) return "Choose a grouped panel.";
        if (!preview) group->select(source,op=="activate");
        return {};
    }
    if (op=="collapse" || op=="expand") {
        if (!group) return "Choose a grouped panel.";
        if (!preview) group->setFolded(op=="collapse");
        return {};
    }
    const bool whole=op=="dockGroup" || op=="detachGroup" || op=="merge" || op=="splitGroup";
    if (whole && !group) return "Choose a grouped panel.";
    const bool join=op=="group" || op=="merge";
    const bool divide=op=="split" || op=="splitGroup";
    const bool edge=op=="dock" || op=="dockGroup";
    const bool detach=op=="detach" || op=="detachGroup";
    if (!join && !divide && !edge && !detach && op!="separate") return "Unknown dock operation.";
    if ((divide || edge) != edges.values().contains(side)) return "Supply an edge only for a split or dock.";
    if ((join || divide) != bool(target)) return "Choose a target only for grouping or splitting.";
    if (target && (source==target || !Group::available(target))) return "Choose another available panel.";
    auto *dest=Group::of(target);
    if (target && group && dest==group && (join || whole)) return "These panels already share a group.";
    if (divide && Group::container(target) && Group::container(target)->isFloating())
        return "Dock the target before splitting it.";
    const auto allowed=whole ? group->allowedAreas() : areas(source);
    auto area=edge ? side : location(host,target ? target : source);
    if (target && !Group::container(target) && !allowed.testFlag(area)) area=preferred(source);
    if (!allowed.testFlag(area)) return "This panel cannot use that dock edge.";
    if (op=="separate" && !group) return "Choose a grouped panel.";
    if (preview) return {};

    if (whole && !join) {
        if (detach) {
            group->setFloating(true);
            if (!point.isNull()) group->move(point);
        } else {
            if (group->isFloating()) group->setFloating(false);
            if (divide) {
                auto *other=Group::container(target);
                if (!other) other=Group::place(host,target,area,true);
                split(host,other,group,side);
            } else if (auto *view=host->findChild<QDockWidget *>("SceneViewport",Qt::FindDirectChildrenOnly);
                       area==Qt::RightDockWidgetArea && view && !view->isHidden()) {
                host->splitDockWidget(view,group,Qt::Horizontal);
            } else host->addDockWidget(area,group);
        }
        group->show();
        return {};
    }
    const auto moving=whole ? group->members : QList<QWidget *>{source};
    const auto visible=whole ? group->opened : QSet<QWidget *>{source};
    if (group) {
        for (auto *w:moving) group->take(w);
        group->finishRemoval();
    }
    if (join) {
        if (!dest) {
            auto *anchor=Group::container(target);
            dest=new Group(host,nextName(host));
            const bool floating=anchor && anchor->isFloating();
            const auto geometry=anchor ? anchor->geometry() : QRect();
            if (anchor && !floating) host->splitDockWidget(anchor,dest,Qt::Vertical);
            else if (auto *view=host->findChild<QDockWidget *>("SceneViewport",Qt::FindDirectChildrenOnly);
                     area==Qt::RightDockWidgetArea && view && !view->isHidden())
                host->splitDockWidget(view,dest,Qt::Horizontal);
            else host->addDockWidget(area,dest);
            dest->append(target,true);
            if (floating) {dest->setFloating(true);dest->setGeometry(geometry);}
        }
        for (auto *w:moving) dest->append(w,visible.contains(w));
        dest->select(source,true);
    } else if (divide) {
        auto *other=Group::container(target);
        if (!other) other=Group::place(host,target,area,true);
        auto *dock=Group::place(host,source,area,true);
        if (dock->isFloating()) dock->setFloating(false);
        split(host,other,dock,side);
    } else if (edge) {
        if (auto *panel=dynamic_cast<CanvasPanel *>(source)) {
            Group::dockPanel(panel,side);
        } else {
            auto *dock=static_cast<QDockWidget *>(source);
            if (dock->isFloating()) dock->setFloating(false);
            Group::place(host,dock,area,true);
        }
    } else if (auto *panel=dynamic_cast<CanvasPanel *>(source)) {
        if (detach) {
            Group::floatPanel(panel);
            if (!point.isNull()) panel->move(point);
        } else Group::canvas(panel,point.isNull() ? host->mapToGlobal(host->rect().center()) : point);
    } else {
        auto *dock=Group::place(host,source,area,true);
        dock->setFloating(true);
        if (!point.isNull()) dock->move(point);
    }
    return {};
}

void fillMenu(QMenu *menu,QMainWindow *host,QWidget *source) {
    auto *g=Group::of(source);
    const auto panels=Group::panels(host);
    auto add=[=](QMenu *parent,QString label,QString op,QWidget *target=nullptr,
                 Area side=Qt::NoDockWidgetArea,int index=-1) {
        auto *a=parent->addAction(label);
        auto issue=arrange(host,source,op,target,side,index,true);
        a->setEnabled(issue.isEmpty());
        if (!issue.isEmpty()) a->setToolTip(issue);
        QObject::connect(a,&QAction::triggered,source,[=] {arrange(host,source,op,target,side,index);});
    };
    auto addEdges=[&](QMenu *parent,QString op,QWidget *target=nullptr) {
        for (auto e:edges.keys()) {
            auto title=e;
            title[0]=title[0].toUpper();
            add(parent,(target?"Split ":"Dock ")+title,op,target,edges[e]);
        }
    };
    auto *join=menu->addMenu("Group with");
    auto *divide=menu->addMenu("Split beside");
    for (auto *other:panels) {
        if (other==source || !Group::available(other)) continue;
        if (!g || g!=Group::of(other)) add(join,other->windowTitle(),"group",other);
        if (!other->isHidden()) addEdges(divide->addMenu(other->windowTitle()),"split",other);
    }
    join->setEnabled(!join->isEmpty());
    divide->setEnabled(!divide->isEmpty());
    if (g) {
        auto *combine=menu->addMenu("Move group into");
        for (auto *other:panels)
            if (!other->isHidden() && Group::of(other)!=g && Group::available(other))
                add(combine,other->windowTitle(),"merge",other);
        combine->setEnabled(!combine->isEmpty());
        menu->addSeparator();
        const int i=g->members.indexOf(source);
        add(menu,"Move tab left","reorder",nullptr,Qt::NoDockWidgetArea,i-1);
        add(menu,"Move tab right","reorder",nullptr,Qt::NoDockWidgetArea,i+1);
        add(menu,"Separate panel","separate");
        addEdges(menu->addMenu("Dock panel"),"dock");
        menu->addSeparator();
        addEdges(menu->addMenu("Dock group"),"dockGroup");
        add(menu,g->collapsed?"Expand group":"Collapse group",g->collapsed?"expand":"collapse");
        add(menu,"Detach group","detachGroup");
    }
}
}

namespace {
struct Drop {
    QString op;
    QWidget *target=nullptr;
    Area side=Qt::NoDockWidgetArea;
    int index=-1;
    QRect rect;
    QString label;
};
class Guide final : public QWidget {
public:
    QRect highlight;
    QString label;
    bool valid=true;
    explicit Guide(QWidget *host):QWidget(host) {
        setObjectName("DockGuide");
        setAttribute(Qt::WA_TransparentForMouseEvents);
        setFocusPolicy(Qt::NoFocus);
    }
    void preview(const Drop &drop,const QString &issue) {
        const auto next=drop.rect.translated(-pos()).intersected(rect().adjusted(2,2,-2,-2));
        const auto text=issue.isEmpty() ? drop.label : issue;
        if (next==highlight && label==text && valid==issue.isEmpty()) return;
        // The edge markers stay fixed. Avoid repainting the entire canvas
        // while moving inside a target or dragging a small preview across it.
        auto dirty=QRegion(highlight.adjusted(-4,-4,4,4)) | next.adjusted(-4,-4,4,4);
        highlight=next;
        label=text;
        valid=issue.isEmpty();
        update(dirty);
    }
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        auto bounds=rect().adjusted(2,2,-2,-2);
        for (auto side:edges) {
            auto r=bounds;
            if (side==Qt::TopDockWidgetArea) r.setHeight(24);
            if (side==Qt::BottomDockWidgetArea) r.setTop(r.bottom()-24);
            if (side==Qt::LeftDockWidgetArea) r.setWidth(24);
            if (side==Qt::RightDockWidgetArea) r.setLeft(r.right()-24);
            canvas_feedback::destination(p,r,false);
        }
        auto r=highlight;
        if (r.isEmpty()) return;
        canvas_feedback::destination(p,r,true,valid);
        canvas_feedback::hint(p,r,r.center()-QPoint(p.fontMetrics().horizontalAdvance(label)/2+30,0),
                              label,valid);
    }
};
Area edgeAt(QRect r,QPoint p,int band) {
    const int l=p.x()-r.left(),t=p.y()-r.top(),b=r.bottom()-p.y(),right=r.right()-p.x();
    const int closest=std::min({l,t,b,right});
    if (closest>band) return Qt::NoDockWidgetArea;
    return closest==l ? Qt::LeftDockWidgetArea : closest==right ? Qt::RightDockWidgetArea :
           closest==t ? Qt::TopDockWidgetArea : Qt::BottomDockWidgetArea;
}
QRect portion(QRect r,Area side,int n) {
    if (side==Qt::LeftDockWidgetArea) r.setWidth(r.width()/n);
    if (side==Qt::RightDockWidgetArea) r.setLeft(r.right()-r.width()/n);
    if (side==Qt::TopDockWidgetArea) r.setHeight(r.height()/n);
    if (side==Qt::BottomDockWidgetArea) r.setTop(r.bottom()-r.height()/n);
    return r;
}
class Drag final : public QObject {
    QMainWindow *host;
    QWidget *item,*handle;
    QPointer<QWidget> source;
    QPoint start,offset;
    QPointer<Guide> guide;
    QPointer<CanvasPanel> canvas;
    bool whole=false;
    void finish() {
        qApp->removeEventFilter(this);
        source=nullptr;
        if (guide) {
            guide->hide();
            guide->deleteLater();
            guide=nullptr;
        }
    }
    Drop hit(QPoint global) const {
        auto *g=Group::of(source);
        auto pos=host->mapFromGlobal(global);
        if (g && handle==g->bar) {
            auto p=g->bar->mapFromGlobal(global);
            if (g->bar->rect().adjusted(0,-5,0,5).contains(p)) {
                int i=g->bar->tabAt(p);
                if (i<0) i=g->members.size()-1;
                return {"reorder",nullptr,Qt::NoDockWidgetArea,i,
                        QRect(g->bar->mapTo(host,g->bar->tabRect(i).topLeft()),g->bar->tabRect(i).size()),"Move tab"};
            }
        }
        for (auto *dest:Group::groups(host)) {
            if (dest==g || !dest->current || !dest->bar->isVisible()) continue;
            if (dest->bar->rect().contains(dest->bar->mapFromGlobal(global)))
                return {whole?"merge":"group",dest->current,Qt::NoDockWidgetArea,-1,
                        QRect(host->mapFromGlobal(dest->mapToGlobal(QPoint())),dest->size()),
                        "Group with "+dest->current->windowTitle()};
        }
        const QRect bounds=guide->geometry();
        if (bounds.adjusted(-8,-4,8,4).contains(pos)) {
            const auto side=canvas ? Group::edge(canvas,global) : edgeAt(bounds,pos,28);
            if (side) return {whole?"dockGroup":"dock",nullptr,side,-1,portion(bounds,side,3),"Dock here"};
        }
        for (auto *w:Group::panels(host)) {
            if (w==source || !w->isVisible() || !Group::available(w)) continue;
            auto *dest=Group::of(w);
            if (whole && dest==g) continue;
            QWidget *box=dest ? static_cast<QWidget *>(dest) : w;
            const QRect rect(host->mapFromGlobal(box->mapToGlobal(QPoint())),box->size());
            if (!rect.contains(pos)) continue;
            auto side=edgeAt(rect,pos,qMin(58,qMin(rect.width(),rect.height())/4));
            if (side) return {whole?"splitGroup":"split",w,side,-1,portion(rect,side,2),"Split "+edges.key(side)};
            if (g && g==dest) return {};
            return {whole?"merge":"group",w,Qt::NoDockWidgetArea,-1,rect,"Group with "+w->windowTitle()};
        }
        if (whole || !bounds.contains(pos) || qobject_cast<QDockWidget *>(source) || source->isWindow())
            return {whole?"detachGroup":"detach"};
        return {g?"separate":"canvas",nullptr,Qt::NoDockWidgetArea,-1,QRect(pos-offset,source->size()),"Return to canvas"};
    }
    QString apply(const Drop &d,QPoint global,bool preview) {
        if (d.op.isEmpty() || !source) return {};
        if (d.op=="canvas") {
            if (!preview) Group::canvas(static_cast<CanvasPanel *>(source.data()),global-offset);
            return {};
        }
        return arrange(host,source,d.op,d.target,d.side,d.index,preview,global-offset);
    }
public:
    Drag(QMainWindow *host,QWidget *panel,QWidget *handle)
        :QObject(handle),host(host),item(panel),handle(handle) {
        handle->installEventFilter(this);
    }
    bool eventFilter(QObject *watched,QEvent *e) override {
        if (source && (e->type()==QEvent::KeyPress || e->type()==QEvent::ShortcutOverride)
                && static_cast<QKeyEvent *>(e)->key()==Qt::Key_Escape) {
            e->accept();
            if (e->type()==QEvent::KeyPress) finish();
            return true;
        }
        if (watched!=handle) return false;
        auto *g=dynamic_cast<Group *>(item);
        if (e->type()==QEvent::KeyPress && g && g->current) {
            auto *key=static_cast<QKeyEvent *>(e);
            if (key->key()==Qt::Key_Menu || (key->key()==Qt::Key_F10 && key->modifiers()==Qt::ShiftModifier)) {
                QMenu menu(handle);
                fillMenu(&menu,host,g->current);
                menu.exec(handle->mapToGlobal(g->bar->tabRect(g->bar->currentIndex()).bottomLeft()));
                return true;
            }
        }
        if (e->type()==QEvent::ContextMenu && g && g->current) {
            auto *event=static_cast<QContextMenuEvent *>(e);
            auto i=g->bar->tabAt(g->bar->mapFromGlobal(event->globalPos()));
            auto *panel=i<0 || event->reason()==QContextMenuEvent::Keyboard ? g->current.data() : g->members.at(i);
            QMenu menu(handle);
            fillMenu(&menu,host,panel);
            menu.exec(event->globalPos());
            return true;
        }
        if (e->type()==QEvent::MouseButtonPress) {
            auto *mouse=static_cast<QMouseEvent *>(e);
            if (mouse->button()!=Qt::LeftButton) return false;
            whole=g && handle!=g->bar;
            if (g && !whole) {
                int i=g->bar->tabAt(mouse->position().toPoint());
                if (i<0) return false;
                g->select(g->members.at(i),true);
            }
            source=g ? g->current.data() : item;
            if (!source) return false;
            if (source->isWindow() && QGuiApplication::platformName().startsWith("wayland")
                    && source->windowHandle() && source->windowHandle()->startSystemMove()) {
                source=nullptr;
                return true;
            }
            start=mouse->globalPosition().toPoint();
            offset=start-(g ? static_cast<QWidget *>(g) : item)->mapToGlobal(QPoint());
            qApp->installEventFilter(this);
            return true;
        }
        if (!source) return false;
        if (e->type()==QEvent::UngrabMouse || e->type()==QEvent::Hide) { finish();return false; }
        if (e->type()==QEvent::MouseMove) {
            auto *mouse=static_cast<QMouseEvent *>(e);
            const auto global=mouse->globalPosition().toPoint();
            if (!mouse->buttons().testFlag(Qt::LeftButton)) {finish();return false;}
            if (!guide && (global-start).manhattanLength()<QApplication::startDragDistance()) return true;
            if (!guide) {
                guide=new Guide(host);
                QRect bounds=host->rect();
                for (auto *w:Group::panels(host)) if (auto *p=dynamic_cast<CanvasPanel *>(w)) {
                    canvas=p;
                    bounds=Group::bounds(p);break;
                }
                guide->setGeometry(bounds);
                guide->show();
                guide->raise();
            }
            const auto drop=hit(global);
            guide->preview(drop,apply(drop,global,true));
            return true;
        }
        if (e->type()==QEvent::MouseButtonRelease) {
            auto *mouse=static_cast<QMouseEvent *>(e);
            if (mouse->button()!=Qt::LeftButton) return false;
            auto global=mouse->globalPosition().toPoint();
            if (guide) {
                auto d=hit(global);
                // Reparenting hides the handle, so release input before moving it.
                auto panel=source;
                finish();
                source=panel;
                apply(d,global,false);
            }
            finish();
            return true;
        }
        return false;
    }
};
void dragHandle(QMainWindow *host,QWidget *panel,QWidget *handle) {
    new Drag(host,panel,handle);
}
}

namespace dock_groups {
void handle(QMainWindow *host,QWidget *panel,QWidget *grip,QMenu *menu) {
    grip->setToolTip("Drag to a panel center to group, its edge to split, or a window edge to dock. Escape cancels.");
    dragHandle(host,panel,grip);
    const auto fixed=menu->actions();
    QObject::connect(menu,&QMenu::aboutToShow,menu,[=] {
        for (auto *a:menu->actions()) if (!fixed.contains(a)) {
            if (auto *child=a->menu()) delete child;
            else delete a;
        }
        menu->addSeparator();
        fillMenu(menu,host,panel);
    });
}
void install(QMainWindow *host,QDockWidget *dock) {
    dock->setProperty("groupable",true);
    auto *row=new QWidget;
    auto *layout=header(row);
    auto *grip=new QLabel(dock->windowTitle());
    grip->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    QObject::connect(dock,&QWidget::windowTitleChanged,grip,&QLabel::setText);
    grip->setObjectName("PanelHandle");
    grip->setCursor(Qt::OpenHandCursor);
    layout->addWidget(grip,1);
    auto *dockButton=button(row,"Dock panel",Mark::Dock);
    auto *menu=new QMenu(dockButton);
    for (auto edge:edges.keys()) if (dock->allowedAreas().testFlag(edges[edge])) {
        auto label=edge;
        label[0]=label[0].toUpper();
        menu->addAction("Dock "+label,dock,[=]{arrange(host,dock,"dock",nullptr,edges[edge]);});
    }
    dockButton->setMenu(menu);
    dockButton->setPopupMode(QToolButton::InstantPopup);
    handle(host,dock,grip,menu);
    auto *pop=button(row,"Detach window",Mark::Expand);
    QObject::connect(pop,&QToolButton::clicked,dock,[dock]{ dock->setFloating(!dock->isFloating()); });
    QObject::connect(dock,&QDockWidget::topLevelChanged,pop,[pop](bool floating){
        pop->setIcon(studio_icons::glyph(floating?Mark::Return:Mark::Expand));
        pop->setToolTip(floating?"Dock window":"Detach window");
        pop->setAccessibleName(pop->toolTip());
    });
    QObject::connect(button(row,"Close panel",Mark::Close),&QToolButton::clicked,dock,&QWidget::close);
    dock->setTitleBarWidget(row);
}
QDockWidget *groupOf(const QWidget *panel) { return Group::of(panel); }
void visibility(QWidget *panel,bool visible) {
    if (auto *g=Group::of(panel)) g->select(panel,visible);
}
void refresh(QWidget *panel) {
    if (auto *g=Group::of(panel)) g->render();
}
void remove(QWidget *panel) {
    if (auto *g=Group::of(panel)) {g->take(panel);g->finishRemoval();}
}
void clear(QMainWindow *host) {
    for (auto *g:Group::groups(host)) {
        const auto members=g->members;
        auto area=location(host,members.first());
        for (auto *w:members) {
            bool visible=g->current==w;
            g->take(w);
            if (auto *d=qobject_cast<QDockWidget *>(w)) Group::place(host,d,area,visible);
        }
        g->finishRemoval();
    }
}
QVariantList save(QMainWindow *host) {
    QVariantList list;
    for (auto *g:Group::groups(host)) {
        QStringList members,visible;
        for (auto *w:g->members) {
            members<<w->objectName();
            if (g->opened.contains(w)) visible<<w->objectName();
        }
        list.append(QVariantMap{{"id",g->objectName()},{"members",members},{"open",visible},
            {"active",g->current?g->current->objectName():QString()},{"collapsed",g->collapsed},
            {"area",int(host->dockWidgetArea(g))},{"expanded",g->expanded},
            {"floating",g->isFloating()?g->saveGeometry():QByteArray()}});
    }
    return list;
}
void restore(QMainWindow *host,const QVariantList &groups) {
    auto panels=Group::panels(host);
    for (auto row:groups) {
        const auto data=row.toMap();
        const auto id=data["id"].toString();
        auto area=Area(data["area"].toInt());
        if (!id.startsWith("PanelGroup") || !edges.values().contains(area)) continue;
        QList<QWidget *> items;
        for (auto name:data["members"].toStringList()) {
            auto *w=panels.value(name);
            if (w && !groupOf(w) && !items.contains(w) && areas(w).testFlag(area)) items<<w;
        }
        if (items.size()<2 || host->findChild<QDockWidget *>(id,Qt::FindDirectChildrenOnly)) continue;
        auto *g=new Group(host,id);
        host->addDockWidget(area,g);
        for (auto *w:items) {
            g->append(w,data["open"].toStringList().contains(w->objectName()));
            if (data["active"].toString()==w->objectName()) g->current=w;
        }
        if (auto geometry=data["floating"].toByteArray();!geometry.isEmpty()) {
            g->setFloating(true);
            g->restoreGeometry(geometry);
        }
        g->render();
        if (data["collapsed"].toBool()) {
            g->setFolded(true);
            g->expanded=data["expanded"].toSize();
        }
    }
}
QJsonObject command(QMainWindow *host,const QJsonObject &args) {
    auto panels=Group::panels(host);
    auto op=args.value("dock").toString();
    auto id=args.value("panel").toString();
    auto target=args.value("target").toString();
    auto edge=args.value("edge").toString();
    bool preview=args.value("preview").toBool();
    auto fail=[](QString message){return QJsonObject{{"error",message}};};
    if (!args.contains("dock") && (args.contains("panel") || args.contains("target") ||
            args.contains("index") || args.contains("edge") || args.contains("preview") || args.contains("confirm")))
        return fail("Supply a dock operation.");
    if (args.contains("dock")) {
        if (op.isEmpty() || (args.contains("edge") && op!="dock" && op!="dockGroup" && op!="split" && op!="splitGroup") || (args.contains("target") && (!panels.contains(target) ||
                !(op=="group" || op=="split" || op=="merge" || op=="splitGroup"))) ||
            (args.contains("edge") && !edges.contains(edge)) ||
            args.contains("index")!=(op=="reorder"))
            return fail("Choose a valid dock operation, target, edge or index.");
        auto issue=arrange(host,panels.value(id),op,panels.value(target),edges.value(edge),
                           args.value("index").toInt(-1),preview);
        if (!issue.isEmpty()) return fail(issue);
    }
    QJsonObject docks;
    for (auto *w:panels) {
        auto *d=Group::container(w);
        auto *g=Group::of(w);
        docks[w->objectName()]=QJsonObject{{"title",w->windowTitle()},{"available",Group::available(w)},
            {"edge",d ? edges.key(host->dockWidgetArea(d)) : QString()},
            {"floating",d ? d->isFloating() : w->isWindow()},{"active",action(w)->isChecked()},
            {"group",g ? g->objectName() : QString()}};
    }
    QJsonArray groups;
    for (auto row:save(host)) {
        auto data=row.toMap();
        data.remove("expanded");
        data["area"]=edges.key(Area(data["area"].toInt()));
        data["floating"]=!data["floating"].toByteArray().isEmpty();
        groups.append(QJsonObject::fromVariantMap(data));
    }
    return {{"docks",docks},{"dockGroups",groups},{"preview",preview}};
}
}
