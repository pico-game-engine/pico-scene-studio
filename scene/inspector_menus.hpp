#pragma once

inline void ObjectInspector::contextMenu(QWidget *w,std::function<void(QMenu*)> populate) {
    auto show=[this,w,populate](QPoint point) {
        if(!current() || !single())return;
        auto *menu=new QMenu(w);
        menu->setAttribute(Qt::WA_DeleteOnClose);
        populate(menu);
        if(menu->isEmpty()) {delete menu;return;}
        menu->popup(w->mapToGlobal(point));
    };
    w->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(w,&QWidget::customContextMenuRequested,this,show);
    for(auto key:{QKeySequence(Qt::Key_Menu),QKeySequence(Qt::SHIFT|Qt::Key_F10)}) {
        auto *shortcut=new QShortcut(key,w);
        shortcut->setContext(Qt::WidgetWithChildrenShortcut);
        connect(shortcut,&QShortcut::activated,this,[w,show]{show(w->rect().center());});
    }
}

inline void ObjectInspector::referenceMenu(QComboBox *box,bool asset) {
    auto offer=[this,box,asset](QMenu *menu,int row){
        if(row<0)return;
        const auto key=box->itemData(row).toString();
        if(key.isEmpty())return;
        if(asset && e.library.contains(key) && !e.library.value(key).terrain && e.library.value(key).billboard.isEmpty())
            menu->addAction("Edit UVs…",this,[this,box,key,id=bound,rev=e.revision]{
                if(e.revision!=rev || !current() || !single() || bound!=id)return;
                box->hidePopup();
                e.openAsset(key,key==object().asset?e.selected:-1,Editor::AssetTool::UV);
            });
        const auto label=(asset?"Edit asset · ":"Object Properties · ")+box->itemText(row);
        menu->addAction(label,this,[this,box,key,asset,id=bound,rev=e.revision]{
            if(e.revision!=rev || !current() || !single() || bound!=id)return;
            box->hidePopup();
            if(asset) {
                if(e.library.contains(key) && !e.assets->removed.contains(key) && !e.library.value(key).terrain)
                    e.openAsset(key,key==object().asset?e.selected:-1);
            } else {
                const int target=e.scene.objectIndex(QUuid(key));
                if(!e.scene.canOpen(e.selected,target) || !e.scene.objects.at(target).selectable()) {
                    message("Show or unlock the target before opening it.");return;
                }
                e.select(target);openFromPie();
            }
        });
    };
    contextMenu(box,[box,offer](QMenu *m){offer(m,box->currentIndex());});
    auto *view=box->view();
    auto show=[this,view,offer](QModelIndex index){
        if(!index.isValid() || !current() || !single())return;
        auto *menu=new QMenu(view);
        menu->setAttribute(Qt::WA_DeleteOnClose);
        offer(menu,index.row());
        if(menu->isEmpty()){delete menu;return;}
        menu->popup(view->viewport()->mapToGlobal(view->visualRect(index).center()));
    };
    view->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(view,&QWidget::customContextMenuRequested,this,[view,show](QPoint p){show(view->indexAt(p));});
    // The drop-down is a separate popup window. Handle keys on its view
    // before QComboBox forwards them to the closed selector's shortcut.
    struct PopupKeys final : QObject {
        QAbstractItemView *view;
        std::function<void(QModelIndex)> show;
        PopupKeys(QAbstractItemView *v,std::function<void(QModelIndex)> fn)
            :QObject(v),view(v),show(std::move(fn)) {view->installEventFilter(this);}
        bool eventFilter(QObject *,QEvent *event) override {
            if(event->type()!=QEvent::ShortcutOverride && event->type()!=QEvent::KeyPress)return false;
            auto *key=static_cast<QKeyEvent*>(event);
            if(key->key()!=Qt::Key_Menu && !(key->key()==Qt::Key_F10 && key->modifiers()==Qt::ShiftModifier))return false;
            key->accept();
            if(event->type()==QEvent::KeyPress && !key->isAutoRepeat())show(view->currentIndex());
            return true;
        }
    };
    new PopupKeys(view,show);
}

inline void ObjectInspector::removalMenu(QMenu *menu,QStringList keys) {
    if(!current() || !freeProp())return;
    for(const auto &c:properties::components) {
        if(!keys.isEmpty() && !keys.contains(c.key))continue;
        const auto binding=properties::componentBinding(e.scene,object(),c);
        if(binding.op.isEmpty())continue;
        const auto issue=e.removeComponent(e.selected,c.key,true);
        const auto label="Remove "+c.label;
        if(!issue.isEmpty()) {
            auto *action=menu->addAction(label+" · "+issue);
            action->setEnabled(false);continue;
        }
        menu->addAction(label+"…",this,[this,c,id=bound,rev=e.revision] {
            auto validTarget=[&]{return current() && freeProp() && id==bound && rev==e.revision;};
            if(!validTarget())return;
            const auto question=QString("Remove %1 from %2? Other uses and source assets stay available.")
                .arg(c.label,e.list->item(e.selected+1)->text());
            if(QMessageBox::question(this,"Remove component",question,QMessageBox::Yes|QMessageBox::Cancel,
                                      QMessageBox::Cancel)==QMessageBox::Yes && validTarget())clearComponent(c.key);
        });
    }
    if(menu->isEmpty() && keys.isEmpty())menu->addAction("No components to remove")->setEnabled(false);
}

inline void ObjectInspector::openRule(int index) {
    if(!current() || !room() || index<0 || index>=graph.size())return;
    if(e.nodeEditor->pending() || e.nodeEditor->cuts->pending() ||
       graphRows!=e.scene.rules || graphLayout!=e.scene.nodeLayout) {
        message("Finish pending edits and reopen the rule.");return;
    }
    if(logic::effectClip(graph[index].op)) {
        for(auto it=effects.cbegin();it!=effects.cend();++it) {
            const auto b=rule({"sound","soundIdle"},it.key()+":"+properties::key(object()));
            if(!b.ambiguous && b.index>=0 && properties::actionIndex(graph,b.index)==index) {
                it.value()->click();return;
            }
        }
    }
    e.nodeEditor->sync();e.nodePanel->open();
    e.nodeEditor->locateNode(index,bound);
    if(!logic::designerLabel(graph[index]).isEmpty())e.nodeEditor->openNodeEditor(index);
}

// Enumerate branches, including Else, instead of guessing the last matching action.
inline void ObjectInspector::ruleMenu(QMenu *menu,const QStringList &ops,const QString &event) {
    if(!current() || !room())return;
    for(int i=0;i<graph.size();++i) {
        const auto &n=graph[i];
        if(n.type!=logic::Action && n.type!=logic::Else)continue;
        if(!ops.isEmpty() && !ops.contains(n.op))continue;
        int root=n.input;
        while(root>=0 && graph[root].type!=logic::Trigger)root=graph[root].input;
        if(root<0)continue;
        const auto &when=graph[root];
        if(!event.isEmpty() && when.op!=event)continue;
        if(!prop_refs::targets(n.op,n.value).contains(bound) &&
           !prop_refs::targets(when.op,when.value).contains(bound))continue;
        auto task=logic::designerLabel(n);
        if(task.isEmpty())task="Show "+logic::caption(n.op)+" in Scene rules";
        const auto label=QString("%1 · %2%3 · node %4").arg(task,logic::caption(when.op),
            n.type==logic::Else?" · Else":"").arg(i+1);
        menu->addAction(label,this,[this,i,id=bound,node=n.id,rev=e.revision]{
            if(id==bound && rev==e.revision && i<graph.size() && graph[i].id==node)openRule(i);
        });
    }
}

inline void ObjectInspector::editBinding(const QStringList &ops) {
    if(!current() || !room())return;
    const auto b=rule(ops);
    if(!b.ambiguous) {openRule(properties::actionIndex(graph,b.index));return;}
    auto *menu=new QMenu(this);
    menu->setAttribute(Qt::WA_DeleteOnClose);
    ruleMenu(menu,ops,"start");
    if(menu->isEmpty()) {delete menu;return;}
    auto *focus=QApplication::focusWidget();
    menu->popup(focus?focus->mapToGlobal(focus->rect().center()):QCursor::pos());
}

inline void ObjectInspector::triggerEntries(QMenu *menu,bool remove) {
    if(!current() || !room())return;
    for(int i=0;i<graph.size();++i) {
        const auto &n=graph[i];
        if(n.op!="watch")continue;
        const auto spec=prop_trigger::Spec::read(n.value);
        if(QUuid(spec.owner)!=bound)continue;
        QString label=spec.label();
        if(prop_trigger::definition(spec.kind).fields&prop_trigger::Partner) {
            int other=e.scene.objectIndex(QUuid(spec.arg));
            if(other>=0)label+=" · "+e.list->item(other+1)->text();
        }
        menu->addAction((remove?"Remove ":"Edit ")+label+" · node "+QString::number(i+1),this,
            [this,i,remove,id=bound,rev=e.revision]{
                if(!current() || !room() || bound!=id || rev!=e.revision)return;
                if(!remove){openRule(i);return;}
                if(e.nodeEditor->pending() || e.nodeEditor->cuts->pending() ||
                   graphRows!=e.scene.rules || graphLayout!=e.scene.nodeLayout) {
                    message("Finish pending edits and reopen the trigger.");return;
                }
                e.nodeEditor->sync();
                e.nodeEditor->removeObjectTrigger(i);
            });
    }
}

inline void ObjectInspector::setupMenus() {
    auto bind=[this](Section *s,const QStringList &ops,const QStringList &keys) {
        auto populate=[this,s,ops,keys](QMenu *menu) {
            if(s==interaction && freeProp())
                menu->addAction("Open Object Nodes",this,[this,id=bound]{if(current() && freeProp() && id==bound)e.openNodes();});
            if(s==interaction && room()) {
                menu->addAction("Add Trigger…",this,[this,id=bound]{if(bound==id)addTrigger();});
                triggerEntries(menu,false);
                triggerEntries(menu,true);
            }
            if(s==animation || s==appearance)
                menu->addAction("Edit asset…",this,[this,id=bound]{if(current() && single() && id==bound)e.toolsForRibbon.editAsset->trigger();});
            if(s==behaviour || s==interaction) {
                for(int i=0;i<e.scene.objects.size();++i) {
                    const auto &p=e.scene.objects.at(i);
                    if(object().event.openTarget!=p.id && p.event.openTarget!=bound)continue;
                    const auto label=(object().event.openTarget==p.id?"Inspect target · ":"Inspect opener · ")+e.list->item(i+1)->text();
                    menu->addAction(label,this,[this,key=p.id,id=bound]{
                        const int i=e.scene.objectIndex(key);
                        if(current() && id==bound && i>=0 && e.scene.objects.at(i).selectable()) {e.select(i);openFromPie();}
                    })->setEnabled(p.selectable());
                }
            }
            if(s!=appearance && s!=interaction)ruleMenu(menu,ops);
            if(!keys.isEmpty())removalMenu(menu,keys);
        };
        s->heading->setToolTip("Right-click or press Menu or Shift+F10 for editors and component actions.");
        contextMenu(s->heading,populate);
        for(auto *w:s->body->findChildren<QComboBox*>())
            if(w->contextMenuPolicy()!=Qt::CustomContextMenu)contextMenu(w,populate);
        if(s==collision || s==movement)
            for(auto *w:s->body->findChildren<QDoubleSpinBox*>())contextMenu(w,populate);
        for(auto *w:s->body->findChildren<QPushButton*>()) {
            if(w->contextMenuPolicy()==Qt::CustomContextMenu)continue;
            if(s==behaviour || s==movement || s==animation || s==collision || w==e.objectNodes || w->objectName()=="PropertyAddTrigger")
                contextMenu(w,populate);
        }
    };
    bind(appearance,{},{});
    bind(interaction,{},{"interaction"});
    bind(behaviour,{},{"machine"});
    bind(collision,{"box","solid","passable","toggleSolid"},{"box","blocking"});
    bind(movement,properties::motions,{"motion"});
    bind(animation,{"timeline","cutscene"},{"timeline"});
    bind(audio,{"sound","soundIdle"},{"object","success","denied","contact","chime"});
}
