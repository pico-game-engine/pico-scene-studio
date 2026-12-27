#pragma once
#include "tool_form.hpp"
#include <QShowEvent>
#include <QHideEvent>

namespace sprites {
// Keep the tab's target separate from its visual parent. Docking reparents the
// page, and the original room or tool may disappear while a draft is open.
inline ToolShelf *spriteShelf(QWidget *from) {
    for(auto *w=from;w;w=w->parentWidget()) {
        auto *host=qobject_cast<QMainWindow*>(w);
        if(!host)continue;
        auto *tabs=host->findChild<QTabWidget*>("SpritePanelTabs");
        if(!tabs)tabs=host->findChild<QTabWidget*>("StudioTools");
        if(tabs)return static_cast<ToolShelf*>(tabs);
    }
    return nullptr;
}

class SpritePage : public ToolForm {
public:
    QPointer<QWidget> target;
    std::function<void(bool)> visibility;
    explicit SpritePage(QWidget *owner):ToolForm(owner),target(owner) {}
    static bool resume(QWidget *owner,const QString &key,ToolShelf *shelf=nullptr) {
        if(!shelf)shelf=spriteShelf(owner);
        if(!shelf || key.isEmpty())return false;
        for(int i=0;i<shelf->count();++i) {
            auto *page=dynamic_cast<SpritePage*>(shelf->form(i));
            if(page && page->target==owner && page->property("spriteTarget")==key) {
                shelf->showForm(page);
                return true;
            }
        }
        return false;
    }
    void openTab(QString key={},bool keepDraft=false,ToolShelf *shelf=nullptr) {
        setProperty("spriteTarget",key);
        if(!keepDraft && target) {
            connect(target,&QObject::destroyed,this,&QDialog::reject);
            if(auto *form=qobject_cast<QDialog*>(target.data()))
                connect(form,&QDialog::finished,this,&QDialog::reject);
        }
        if(!shelf)shelf=spriteShelf(target);
        if(shelf) {
            shelf->showForm(this);
        } else {
            // Standalone component tests have no Studio host.
            setAttribute(Qt::WA_DeleteOnClose);
            show();
        }
    }
protected:
    void showEvent(QShowEvent *e) override {
        ToolForm::showEvent(e);
        if(visibility)visibility(true);
    }
    void hideEvent(QHideEvent *e) override {
        if(visibility)visibility(false);
        ToolForm::hideEvent(e);
    }
    void keyPressEvent(QKeyEvent *e) override {
        // Escape cancels a gesture or leaves a field. Only explicit Cancel closes a draft.
        if(e->key()==Qt::Key_Escape){e->accept();return;}
        QWidget::keyPressEvent(e);
    }
};
}
