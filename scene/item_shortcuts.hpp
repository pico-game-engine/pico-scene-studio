#pragma once
#include <QMenu>
#include <QItemSelectionModel>
#include <QShortcut>
#include <QPersistentModelIndex>
#include <functional>

// Keep menus attached to the row under the pointer. The model can be
// repopulated during the nested popup event loop, e.g. by automatic checks.
template<class View, class Populate>
void itemShortcuts(View *view, Populate populate, bool keepSelection=false) {
    auto show=[view,populate,keepSelection](QPoint point) {
        auto *item=view->itemAt(point);
        if(!item) return;
        // A context click within an existing batch acts on that batch.
        // Clicking an unselected item targets only the item under the pointer.
        if(keepSelection)
            view->selectionModel()->setCurrentIndex(view->indexAt(point),
                item->isSelected()?QItemSelectionModel::NoUpdate:QItemSelectionModel::ClearAndSelect);
        else view->setCurrentItem(item);
        QPersistentModelIndex index(view->currentIndex());
        auto *menu=new QMenu(view);
        menu->setAttribute(Qt::WA_DeleteOnClose);
        auto add=[menu,view,index](QString label,std::function<void()> run) {
            if(label.isEmpty())return menu->addSeparator();
            return menu->addAction(label,view,[view,index,run] {
                if(index.isValid() && index==view->currentIndex()) run();
            });
        };
        populate(add,item);
        if(menu->isEmpty()) {delete menu;return;}
        QObject::connect(view->model(),&QAbstractItemModel::modelAboutToBeReset,menu,&QMenu::close);
        QObject::connect(view->model(),&QAbstractItemModel::rowsAboutToBeRemoved,menu,&QMenu::close);
        menu->popup(view->viewport()->mapToGlobal(point));
    };
    view->setContextMenuPolicy(Qt::CustomContextMenu);
    QObject::connect(view,&QWidget::customContextMenuRequested,view,show);
    for(auto key:{QKeySequence(Qt::Key_Menu),QKeySequence(Qt::SHIFT|Qt::Key_F10)}) {
        auto *shortcut=new QShortcut(key,view);
        shortcut->setContext(Qt::WidgetShortcut);
        QObject::connect(shortcut,&QShortcut::activated,view,[view,show] {
            if(auto *item=view->currentItem()) {
                view->scrollToItem(item);
                show(view->visualItemRect(item).intersected(view->viewport()->rect()).center());
            }
        });
    }
}
