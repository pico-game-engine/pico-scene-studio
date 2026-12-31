#pragma once
#include <QAction>
#include "canvas_panel.hpp"
#include "studio_icons.hpp"
#include <QDialog>
#include <QDockWidget>
#include <QToolButton>
#include <QTimer>
#include <QTabBar>
#include <QKeyEvent>
#include <QMainWindow>
#include <QPointer>
#include <QScrollArea>
#include <QTabWidget>
#include <memory>
#include <vector>

// The editor owns the dock. Each tool owns its controls and working copy until
// its tab is accepted or cancelled, even when another tab has focus.
class ToolShelf final : public QTabWidget {
    static void pinDraftButtons(QDialog *tool);
public:
    CanvasPanel *panel;
    explicit ToolShelf(QMainWindow *host,QString title="Tools",QString id="ToolPanel") {
        setObjectName(id=="ToolPanel"?"StudioTools":id+"Tabs");
        setDocumentMode(true);
        tabBar()->setObjectName("CommandTabs");
        setMovable(true);
        setElideMode(Qt::ElideRight);
        setMinimumSize(260,175);
        setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Ignored);
        // The scene and its bottom graph dock share the remaining column.
        host->setCorner(Qt::BottomLeftCorner,Qt::LeftDockWidgetArea);
        panel=new CanvasPanel(host,title,id,this,CanvasPanel::Position::Tools);
        panel->toggleAction()->setEnabled(false);
        connect(this,&QTabWidget::currentChanged,this,[this](int i){
            panel->toggleAction()->setEnabled(i>=0);
            if(i<0) panel->toggleAction()->setChecked(false);
        });
    }
    QDialog *form(int index) const {
        return static_cast<QDialog*>(static_cast<QScrollArea*>(widget(index))->widget());
    }
    // Workspace preferences survive level changes. A shared file operation
    // may also have to reload the current scene while its own tab is active.
    void clearTools() {
        for(int i=count()-1;i>=0;--i) {
            if(i>=count())continue;
            auto *tab=form(i);
            if(!tab->property("workspaceTool").toBool() && !tab->property("reloadingScene").toBool())tab->reject();
        }
    }
    void showForm(QDialog *tool) {
        for(int i=0;i<count();++i) if(form(i)==tool) {
            setCurrentIndex(i);
            panel->open();
            return;
        }
        auto *page=new QScrollArea;
        page->setFrameShape(QFrame::NoFrame);
        page->setWidgetResizable(true);
        tool->setParent(page,Qt::Widget);
        pinDraftButtons(tool);
        page->setWidget(tool);
        auto *close=new QToolButton;
        close->setObjectName("PanelButton");
        close->setIcon(studio_icons::glyph(studio_icons::Mark::Close));
        close->setFixedSize(20,20);
        close->setToolTip("Close "+tool->windowTitle());
        close->setAccessibleName(close->toolTip());
        connect(close,&QToolButton::clicked,tool,&QDialog::reject);
        const int index=addTab(page,tool->windowTitle());
        tabBar()->setTabButton(index,QTabBar::RightSide,close);
        setCurrentWidget(page);
        connect(tool,&QDialog::finished,page,[this,page] {
            removeTab(indexOf(page));
            page->deleteLater();
        });
        panel->open();
        tool->show();
        // Keep the entire tool accessible, leaving at least a third of the scene visible.
        QTimer::singleShot(0,page,[this,tool] {
            auto *host=qobject_cast<QMainWindow*>(panel->window());
            if(!host || !tool->isVisible()) return;
            auto *dock=qobject_cast<QDockWidget*>(panel->parentWidget());
            if(!dock || !(host->dockWidgetArea(dock)&(Qt::LeftDockWidgetArea|Qt::RightDockWidgetArea))) return;
            const int content=qMax(tool->minimumSizeHint().width(),tool->property("draftWidth").toInt());
            int width=qMin(host->width()*2/3,content+32);
            if(width>panel->width()) panel->restoreDockExtent({width,panel->height()});
        });
    }
};

class ToolForm : public QDialog {
    QPointer<QWidget> owner;
    std::vector<std::shared_ptr<void>> state;
public:
    explicit ToolForm(QWidget *parent) : QDialog(parent),owner(parent) {}
    bool event(QEvent *event) override {
        if(event->type()==QEvent::ShortcutOverride &&
           static_cast<QKeyEvent*>(event)->key()==Qt::Key_Escape) {
            event->accept();
            return true;
        }
        return QDialog::event(event);
    }
    template<class T,class... Args> T &keep(Args&&... args) {
        auto item=std::make_shared<T>(std::forward<Args>(args)...);
        state.push_back(item);
        return *item;
    }
    template<class T,class... Args> T &control(Args&&... args) {
        auto *item=new T(std::forward<Args>(args)...);
        item->setParent(this);
        return *item;
    }
    static bool resume(QWidget *owner,const QString &id) {
        for(auto *w=owner;w;w=w->parentWidget()) {
            auto *host=qobject_cast<QMainWindow*>(w);
            if(!host)continue;
            auto *tabs=static_cast<ToolShelf*>(host->findChild<QTabWidget*>("StudioTools"));
            if(!tabs)continue;
            for(int i=0;i<tabs->count();++i) {
                auto *tab=tabs->form(i);
                if(tab->objectName()!=id)continue;
                tabs->showForm(tab);
                if(auto *field=tab->focusWidget())field->setFocus();
                return true;
            }
        }
        return false;
    }
    void present() {
        for(auto *w=parentWidget();w;w=w->parentWidget()) {
            if(auto *host=qobject_cast<QMainWindow*>(w)) {
                if(auto *tabs=host->findChild<QTabWidget*>("StudioTools")) {
                    static_cast<ToolShelf*>(tabs)->showForm(this);
                    if(owner && owner!=host) connect(owner,&QObject::destroyed,this,&QDialog::reject);
                    return;
                }
            }
        }
        // A standalone tool harness has no main window.
        setAttribute(Qt::WA_DeleteOnClose);
        show();
    }
};
