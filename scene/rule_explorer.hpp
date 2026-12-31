#pragma once
#include "prop_trigger.hpp"
#include "item_shortcuts.hpp"
#include "prop_references.hpp"
#include "node_canvas.hpp"
#include "studio_icons.hpp"
#include "prefabs.hpp"
#include <QGridLayout>
#include <QHeaderView>
#include <QShortcut>
#include <QTabBar>
#include <QToolButton>
#include <QTreeWidget>

namespace studio_nodes {

// A component is the smallest graph that can be shown without cutting a wire.
// Several numbered actions can share one component. Loose work is browsable too.
struct RuleIndex {
    struct Branch {
        QSet<int> nodes;
        QSet<QUuid> props;
        QSet<QString> callbacks;
        QString trigger, heading, keywords;
        int first=-1;
    };
    struct Entry {
        int node;
        QString label;
    };
    QVector<Branch> branches;
    QVector<int> owner;
    QVector<Entry> entries;
    QMap<int,QString> objects;

    const Branch &branch(int node) const { return branches[owner[node]]; }

    // A branch can contain thousands of actions. Search its common text once
    // per query, then test only the remaining words against each entry.
    struct Filter {
        QStringList terms;
        QHash<int,QStringList> remaining;
        explicit Filter(const QString &query) : terms(query.simplified().split(' ',Qt::SkipEmptyParts)) {}
    };
    bool matches(const Entry &entry,Filter &filter) const {
        if(filter.terms.isEmpty())return true;
        const int key=owner[entry.node];
        auto it=filter.remaining.constFind(key);
        if(it==filter.remaining.cend()) {
            QStringList local;
            for(const auto &word:filter.terms)
                if((word.startsWith('#') && word.mid(1).toInt()>0) ||
                   !branches[key].keywords.contains(word,Qt::CaseInsensitive))
                    local<<word;
            it=filter.remaining.insert(key,local);
        }
        for(const auto &word:*it) {
            if(word.startsWith('#') && word.mid(1).toInt()>0) {
                if(!entry.label.startsWith(word+" "))return false;
            } else if(!entry.label.contains(word,Qt::CaseInsensitive))return false;
        }
        return true;
    }
    QJsonArray results(const QString &query) const {
        Filter filter(query);
        QJsonArray found;
        for(auto &entry:entries)if(matches(entry,filter))found.append(entry.node);
        return found;
    }
    RuleIndex(const Graph &graph,const Scene &scene,bool adventure=false) : owner(graph.size(),-1) {
        const auto kind=scene.tiles?GameKind::Tiles:scene.arena?GameKind::Arena:GameKind::Room;
        QVector<QList<int>> links(graph.size());
        for (int i=0;i<graph.size();++i) {
            const int parent=graph[i].input;
            if (parent<0 || parent>=graph.size()) continue;
            links[i]<<parent;
            links[parent]<<i;
        }
        QHash<QString,QList<int>> destinations;
        QVector<QString> labels(graph.size());
        int order=0;
        for (int i=0;i<graph.size();++i) {
            if (owner[i]<0) {
                QList<int> todo{i};
                Branch part;
                while (!todo.isEmpty()) {
                    int j=todo.takeLast();
                    if (owner[j]>=0) continue;
                    owner[j]=branches.size();
                    part.nodes.insert(j);
                    todo.append(links[j]);
                }
                branches.append(part);
            }
            auto &part=branches[owner[i]];
            const auto &n=graph[i];
            QString value=displayValue(n);
            if (propReference(n.op) || n.op=="cutscene") {
                QStringList names;
                if(n.op=="cutscene") names<<value;
                const auto ids=prop_refs::targets(n.op,n.value);
                if(ids.isEmpty() && n.op!="cutscene")names<<"Missing prop";
                for (const auto &id:ids) {
                    const int index=scene.objectIndex(id);
                    if (id.isNull() || index<0) { names<<"Missing prop"; continue; }
                    const auto &obj=scene.objects[index];
                    const auto name=(obj.instanceName.isEmpty()?obj.asset:obj.instanceName)+" #"+QString::number(index+1);
                    part.keywords+=" "+obj.asset;
                    objects[index]=name;
                    names<<name;
                    part.props.insert(id);
                }
                value=names.join(" + ");
                if(n.op=="watch") {
                    const auto spec=prop_trigger::Spec::read(n.value);
                    value=spec.label()+" · "+value;
                    part.keywords+=" "+prop_trigger::definition(spec.kind).group;
                }
            } else if (n.op=="panel") value=value.section('|',1,1);
            labels[i]=adventure ? n.op+" · "+n.value.section('|',0,0) : n.op=="watch"?value:caption(n.op)+(value.isEmpty() ? QString() : " · "+value);
            part.keywords+=" "+n.op+" "+n.value+" "+n.name+" "+labels[i];
            if (n.type==Trigger) {
                part.heading=adventure?n.name+" · "+n.value:labels[i];
                part.trigger=adventure?QString::number(i):n.op+":"+n.value;
                const auto key=adventure?part.trigger:subgraphs::triggerKey(graph,n,kind);
                destinations[key]<<owner[i];
            }
            if(adventure) {
                if(part.first<0)part.first=i;
                entries.append({i,QString("#%1  ").arg(i+1)+labels[i]});
            } else if (n.type!=Trigger) {
                subgraphs::nodeCallbacks(graph,n,kind,part.callbacks);
                if (n.type==Action) {
                    if (part.first<0) part.first=i;
                    entries.append({i,QString("#%1  ").arg(++order)+labels[i]});
                }
            }
        }
        // Propagate ownership through calls, including shared and recursive functions.
        QList<int> queue;
        for (int i=0;i<branches.size();++i) if (!branches[i].props.isEmpty()) queue<<i;
        while (!queue.isEmpty()) {
            const auto &source=branches[queue.takeFirst()];
            for (const auto &key:source.callbacks) {
                if (key.endsWith(':')) continue;
                for (int target:destinations.value(key)) {
                    auto &ids=branches[target].props;
                    const int count=ids.size();
                    ids.unite(source.props);
                    if (ids.size()!=count) queue<<target;
                }
            }
        }
        for (auto &part:branches) {
            for (auto id:part.props) part.keywords+=" "+objects.value(scene.objectIndex(id));
            if (part.heading.isEmpty()) part.heading="Disconnected";
            if (part.first<0) {
                part.first=*std::min_element(part.nodes.begin(),part.nodes.end());
                entries.append({part.first,"Draft · "+labels[part.first]});
            }
        }
    }
};

class RuleExplorer final : public QWidget {
    Canvas &canvas;
    const Scene &scene;
    RuleIndex index;
    QJsonArray lastLayout;
    QTreeWidget *tree=new QTreeWidget;
    QWidget *projectView=nullptr;
    QLineEdit *projectQuery=nullptr;
    QTreeWidget *projectRows=nullptr;
    bool projectScope=false;
    QLineEdit *search=new QLineEdit;
    QTabBar *tabs=new QTabBar;
    QToolButton *path=new QToolButton;
    QToolButton *back=new QToolButton,*forward=new QToolButton,*overview=new QToolButton,*browse=new QToolButton;
    QGridLayout *layout=new QGridLayout(this);
    quint64 generation=0;
    struct Location { int node=-1; QUuid prop; bool definition=false; QString query; };
    Location current;
    QList<Location> past,future;
    QHash<int,Canvas::Camera> views;
    QHash<QUuid,int> lastRule;
    QHash<int,QTreeWidgetItem*> rows;
    QList<int> matches;
    QAction *nextMatch=nullptr,*previousMatch=nullptr;
    void cycle(int delta) {
        if(projectScope) {
            const int count=projectRows->topLevelItemCount();
            if(!count)return;
            const int row=projectRows->indexOfTopLevelItem(projectRows->currentItem());
            projectRows->setCurrentItem(projectRows->topLevelItem((row+delta+count)%count));
            projectRows->scrollToItem(projectRows->currentItem());
            return;
        }
        if(matches.isEmpty())return;
        int pos=matches.indexOf(current.node);
        if(pos<0)pos=delta>0?-1:0;
        pos=(pos+delta+matches.size())%matches.size();
        activate(rows.value(matches[pos]));
        canvas.focusNode(matches[pos]);
        canvas.report(QString("Result %1 of %2 · F3 next · Shift+F3 previous").arg(pos+1).arg(matches.size()));
    }
    QSet<QString> expanded;
    bool compact=false;
    int key(int node) const { return node<0 ? -1 : index.branch(node).first; }

    int viewId() const {
        return current.definition ? -2-subgraphs::entry(canvas.graph,activeFunction()) : key(current.node);
    }
    QSet<int> visibleFor(int node) const {
        if(node<0)return {};
        auto visible=index.branch(node).nodes;
        const auto fn=subgraphs::owner(canvas.graph,node);
        if(current.definition && !fn.isEmpty())for(const auto &part:index.branches)
            if(part.trigger.section('|',0,0)=="function:"+fn)visible.unite(part.nodes);
        return visible;
    }
    void updatePath() {
        QString previous;
        if(!past.isEmpty()) {
            const auto &last=past.last();
            if(last.node<0)previous="Overview";
            else if(last.node<canvas.graph.size()) {
                const auto row=rows.value(last.node);
                previous=row?row->text(0).section(" · ",0,0).simplified():caption(canvas.graph.at(last.node).op);
                if(last.definition)previous=subgraphs::owner(canvas.graph,last.node)+" › "+previous;
            }
        }
        const QString label=previous.isEmpty()?QString("Back"):"Back to "+previous;
        back->setText(fontMetrics().elidedText(label,Qt::ElideRight,145));
        back->setToolTip(label+" (Alt+Left)");
        back->setAccessibleName(label);
        back->setToolButtonStyle(width()>=820?Qt::ToolButtonTextBesideIcon:Qt::ToolButtonIconOnly);
        const auto fn=subgraphs::owner(canvas.graph,current.node);
        path->setVisible(current.definition && !fn.isEmpty() && width()>=390 && !browse->isChecked());
        if(fn.isEmpty())return;
        const auto title="Scene › "+fn;
        path->setText(fontMetrics().elidedText(title,Qt::ElideMiddle,155));
        path->setToolTip(title+"\nReturn to the previous rule or subgraph. Alt+Left also goes back.");
    }
    void showOutline(bool show) {
        const bool listOnly=compact && show;
        search->setVisible(!projectScope && (!compact || show));
        tree->setVisible(!projectScope && (!compact || show));
        if(projectView)projectView->setVisible(projectScope && (!compact || show));
        canvas.setVisible(!listOnly);
        browse->setChecked(listOnly);
        updatePath();
        tabs->setVisible(!listOnly);
        back->setVisible(!listOnly && width()>=320);
        forward->setVisible(!listOnly && width()>=320);
        overview->setVisible(!listOnly && width()>=280);
        layout->setColumnStretch(0,listOnly ? 1 : 0);
        layout->setColumnStretch(1,listOnly ? 0 : 1);
    }
    void resizeEvent(QResizeEvent *event) override {
        const bool narrow=width()<600;
        const bool keepSearch=projectScope && projectView->isAncestorOf(QApplication::focusWidget());
        if (narrow!=compact) {
            compact=narrow;
            browse->setVisible(compact);
            layout->removeWidget(tree);
            layout->addWidget(tree,1,0,1,compact ? 2 : 1);
        }
        const int limit=compact ? QWIDGETSIZE_MAX : qBound(195,width()/4,255);
        tree->setMaximumWidth(limit);
        search->setMaximumWidth(limit);
        if(projectView)projectView->setMaximumWidth(compact ? limit : qBound(235,width()/3,345));
        showOutline(browse->isChecked() || keepSearch);
        QWidget::resizeEvent(event);
    }
    void remember() {
        const int id=viewId();
        if (auto view=canvas.camera()) views[id]=*view;
        else views.remove(id);
        if (current.node>=0) lastRule[current.prop]=current.node;
    }
    void highlight(bool reveal=true) {
        auto *item=rows.value(current.node,rows.value(key(current.node)));
        if (!reveal && item && item->parent()->childCount()>6) item=item->parent();
        tree->setCurrentItem(item);
        if (item && item->parent()) {
            item->parent()->setExpanded(true);
            tree->scrollToItem(item);
        }
        back->setEnabled(!past.isEmpty());
        forward->setEnabled(!future.isEmpty());
        overview->setChecked(current.node<0 && !canvas.graph.isEmpty());
    }
    void populate(bool reveal=true) {
        const QSignalBlocker guard(tree);
        tree->clear();
        rows.clear();
        matches.clear();
        QHash<QString,QTreeWidgetItem*> groups;
        RuleIndex::Filter filter(search->text());
        for (const auto &entry:index.entries) {
            const auto &part=index.branch(entry.node);
            if (!current.prop.isNull() && !part.props.contains(current.prop)) continue;
            if(!index.matches(entry,filter))continue;
            matches<<entry.node;
            auto *&group=groups[part.trigger];
            if (!group) {
                group=new QTreeWidgetItem(tree,{part.heading});
                group->setToolTip(0,part.heading);
                group->setData(0,Qt::UserRole,part.trigger);
                group->setExpanded(!filter.terms.isEmpty() || expanded.contains(part.trigger));
                auto font=group->font(0);
                font.setBold(true);
                group->setFont(0,font);
                group->setTextAlignment(1,Qt::AlignCenter);
            }
            auto *item=new QTreeWidgetItem(group,{entry.label});
            item->setFirstColumnSpanned(true);
            item->setData(0,Qt::UserRole,entry.node);
            item->setToolTip(0,entry.label);
            rows.insert(entry.node,item);
            group->setText(1,QString::number(group->childCount()));
        }
        for(auto *action:{previousMatch,nextMatch})if(action) {
            action->setVisible(!filter.terms.isEmpty());
            action->setEnabled(!matches.isEmpty());
        }
        if (rows.isEmpty()) {
            auto *empty=new QTreeWidgetItem(tree,{index.entries.isEmpty() ? "No rules yet" : "No matching rules"});
            empty->setFlags(Qt::NoItemFlags);
            empty->setFirstColumnSpanned(true);
        }
        highlight(reveal);
    }
    void selectTab() {
        QSignalBlocker guard(tabs);
        for (int i=0;i<tabs->count();++i)
            if (tabs->tabData(i).toUuid()==current.prop) {tabs->setCurrentIndex(i);return;}
        current.prop={};
        tabs->setCurrentIndex(0);
    }
    void navigate(Location next,bool record=true,bool clearSearch=true) {
        canvas.finishEdit();
        remember();
        current.query=search->text();
        if (record && (current.node!=next.node || current.prop!=next.prop || current.definition!=next.definition)) {
            if (past.size()>=100) past.removeFirst();
            past.append(current);
            future.clear();
        }
        if(!clearSearch)next.query=current.query;
        const bool filterChanged=next.prop!=current.prop || next.query!=current.query;
        current=next;
        if (current.node>=0 && !index.branch(current.node).props.contains(current.prop)) current.prop={};
        if (search->text()!=next.query) {QSignalBlocker guard(search);search->setText(next.query);}
        selectTab();
        if (filterChanged || current.prop!=next.prop) populate();
        else highlight();
        showOutline(false);
        canvas.visibleNodes=visibleFor(current.node);
        if (current.node>=0) canvas.selected={current.node};
        const int id=viewId();
        if (views.contains(id)) canvas.restore(views.value(id));
        else canvas.frame();
        canvas.refresh();
    }
    void activate(QTreeWidgetItem *item) {
        if (!item || !item->parent()) return;
        navigate({item->data(0,Qt::UserRole).toInt(),current.prop},true,false);
    }
    void travel(QList<Location> &from,QList<Location> &to) {
        if (from.isEmpty()) return;
        current.query=search->text();
        to.append(current);
        navigate(from.takeLast(),false);
    }
    void rebuildTabs() {
        QSignalBlocker guard(tabs);
        while (tabs->count()) tabs->removeTab(0);
        tabs->addTab(QString("All rules (%1)").arg(index.entries.size()));
        for (auto it=index.objects.cbegin();it!=index.objects.cend();++it) {
            int tab=tabs->addTab(it.value());
            tabs->setTabData(tab,scene.objects[it.key()].id);
            tabs->setTabToolTip(tab,it.value()+" · Show rules and callbacks");
        }
        selectTab();
    }
public:
    RuleExplorer(Canvas &graph,const Scene &source) : canvas(graph),scene(source),index(graph.graph,source) {
        setMinimumSize(180,96);
        setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Ignored);
        layout->setContentsMargins(0,0,0,0);
        layout->setHorizontalSpacing(5);
        layout->setVerticalSpacing(3);
        layout->setRowStretch(1,1);
        layout->setColumnStretch(1,1);
        search->setObjectName("RuleSearch");
        search->setAccessibleName("Find rule");
        search->setClearButtonEnabled(true);
        search->setPlaceholderText("Find rule, prop or #…");
        search->setToolTip("Ctrl+F finds rules and actions. F3 moves to the next result, Shift+F3 to the previous one.");
        auto navigation=[this](QString title,studio_icons::Mark icon,int delta) {
            auto *action=search->addAction(studio_icons::glyph(icon),QLineEdit::TrailingPosition);
            action->setText(title);
            action->setToolTip(title);
            action->setVisible(false);
            connect(action,&QAction::triggered,this,[this,delta]{cycle(delta);});
            return action;
        };
        nextMatch=navigation("Next result (F3)",studio_icons::Mark::Down,1);
        previousMatch=navigation("Previous result (Shift+F3)",studio_icons::Mark::Up,-1);
        tree->setObjectName("RuleExplorer");
        tree->setAccessibleName("Rule Explorer");
        tree->setHeaderHidden(true);
        tree->setColumnCount(2);
        tree->header()->setStretchLastSection(false);
        tree->header()->setSectionResizeMode(0,QHeaderView::Stretch);
        tree->header()->setSectionResizeMode(1,QHeaderView::Fixed);
        tree->setColumnWidth(1,32);
        tree->setIndentation(14);
        tree->setUniformRowHeights(true);
        tree->setExpandsOnDoubleClick(false);
        tree->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        layout->addWidget(search,0,0);
        layout->addWidget(tree,1,0);
        layout->addWidget(&canvas,1,1);
        auto *row=new QHBoxLayout;
        row->setSpacing(3);
        for (auto *button:{back,forward}) {
            const QString title=button==back ? "Back" : "Forward";
            button->setObjectName("Rule"+title);
            button->setAccessibleName(title);
            button->setIcon(studio_icons::commandIcon(title));
            button->setToolTip(button==back ? "Return to the previous rule view (Alt+Left)." : "Reopen the next rule view after going back (Alt+Right).");
            row->addWidget(button);
        }
        path->setObjectName("SubgraphPath");
        path->hide();
        row->addWidget(path);
        connect(path,&QToolButton::clicked,this,[this]{
            if(past.isEmpty())canvas.frameAll();else travel(past,future);
        });
        browse->setText("Rules");
        browse->setCheckable(true);
        browse->hide();
        row->addWidget(browse);
        tabs->setObjectName("CommandTabs");
        tabs->setAccessibleName("Rule objects");
        tabs->setExpanding(false);
        tabs->setUsesScrollButtons(true);
        tabs->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
        row->addWidget(tabs,1);
        overview->setText("Overview");
        overview->setObjectName("RuleOverview");
        overview->setCheckable(true);
        overview->setToolTip("Show the full scene graph (Home)");
        row->addWidget(overview);
        layout->addLayout(row,0,1);
        connect(browse,&QToolButton::clicked,this,[this](bool on){
            showOutline(on);
            if (on) (projectScope ? projectQuery : search)->setFocus();
            else canvas.setFocus();
        });
        connect(search,&QLineEdit::textChanged,this,[this]{populate();});
        connect(search,&QLineEdit::returnPressed,this,[this]{
            if (!rows.isEmpty()) activate(tree->topLevelItem(0)->child(0));
        });
        connect(tree,&QTreeWidget::itemExpanded,this,[this](auto *item){
            if (search->text().isEmpty()) expanded.insert(item->data(0,Qt::UserRole).toString());
        });
        connect(tree,&QTreeWidget::itemCollapsed,this,[this](auto *item){
            expanded.remove(item->data(0,Qt::UserRole).toString());
        });
        connect(tree,&QTreeWidget::itemClicked,this,[this](auto *item){
            if (item->parent()) activate(item);
            else item->setExpanded(!item->isExpanded());
        });
        itemShortcuts(tree,[this](auto add,auto *item){
            if(canvas.chain) {
                if(!item->parent() && !item->childCount())return;
                int i=(item->parent()?item:item->child(0))->data(0,Qt::UserRole).toInt();
                if(!item->parent())while(canvas.graph.at(i).input>=0)i=canvas.graph.at(i).input;
                add("Show in graph",[this,i]{locate(i);});
                add("Edit "+canvas.graph.at(i).op+"…",[this,i]{locate(i);canvas.editNode(i);});
                if(canvas.chain->debug) {
                    add("Debug from this node",[this,i]{canvas.chain->debug(i);});
                    add(canvas.breakpoint==i+1?"Clear breakpoint":"Set breakpoint",
                        [this,i]{canvas.toggleBreakpoint(canvas.breakpoint==i+1?0:i+1);});
                }
                add("Remove "+canvas.graph.at(i).op+"…",[this,i]{canvas.chain->remove(i);});
                return;
            }
            QSet<int> headers;
            auto addHeader=[&](QTreeWidgetItem *row){
                const int root=logic::subgraphs::root(canvas.graph,row->data(0,Qt::UserRole).toInt());
                if(root>=0 && canvas.graph[root].op=="watch")headers.insert(root);
            };
            if(item->parent())addHeader(item);
            else for(int j=0;j<item->childCount();++j)addHeader(item->child(j));
            auto ordered=headers.values();
            std::sort(ordered.begin(),ordered.end());
            for(int root:ordered) {
                const auto label="Edit object trigger · "+prop_trigger::Spec::read(canvas.graph[root].value).label();
                add(label+(ordered.size()>1?QString(" · node %1").arg(root+1):QString()),
                    [this,root,id=canvas.graph[root].id]{
                        if(root<canvas.graph.size() && canvas.graph[root].id==id && canvas.configureTrigger)
                            canvas.configureTrigger({{},root},{});
                    });
            }
            if(!item->parent())return;
            add("Show in graph",[this,item]{activate(item);});
            const int i=item->data(0,Qt::UserRole).toInt();
            if(i<0 || i>=canvas.graph.size()) return;
            if(canvas.appendAction && (canvas.graph[i].type<Action || canvas.extendsOutcome(i)))
                add("Add Action",[this,i,id=canvas.graph.at(i).id]{
                    if(i<canvas.graph.size() && canvas.graph.at(i).id==id)canvas.appendAction(i,{});
                });
            if(canvas.editCode)add("Edit Code",[this,i,id=canvas.graph.at(i).id]{
                if(i<canvas.graph.size() && canvas.graph.at(i).id==id)canvas.editCode(i);
            });
            add("Remove Node",[this,i,id=canvas.graph.at(i).id]{
                if(i<canvas.graph.size() && canvas.graph.at(i).id==id)canvas.removeSelection({i});
            });
            add("Remove Rule…",[this,i,id=canvas.graph.at(i).id]{
                if(i<canvas.graph.size() && canvas.graph.at(i).id==id)canvas.removeSelection({i},"rule");
            });
            auto title=designerLabel(canvas.graph.at(i));
            if(title.isEmpty()) title="Node actions…";
            add(title,[this,item,i]{
                activate(item);
                if(canvas.current()==i && canvas.designer) canvas.designer(i);
            });
        });
        connect(tree,&QTreeWidget::itemActivated,this,[this](auto *item){activate(item);});
        connect(tabs,&QTabBar::currentChanged,this,[this](int tab){
            auto prop=tabs->tabData(tab).toUuid();
            // Inspect the same shared definition with a different caller's state.
            if(current.definition && (prop.isNull() || index.branch(current.node).props.contains(prop))) {
                navigate({current.node,prop,true},false);
                return;
            }
            int node=lastRule.value(prop,-1);
            if (node<0 || (!prop.isNull() && !index.branch(node).props.contains(prop))) {
                for (const auto &entry:index.entries)
                    if (prop.isNull() || index.branch(entry.node).props.contains(prop)) {node=entry.node;break;}
            }
            navigate({node,prop});
        });
        connect(back,&QToolButton::clicked,this,[this]{travel(past,future);});
        connect(forward,&QToolButton::clicked,this,[this]{travel(future,past);});
        canvas.overview=[this]{navigate({});canvas.frame();};
        canvas.openBranch=[this](int node){locate(node);};
        canvas.openDefinition=[this](int i){
            const auto &n=canvas.graph.at(i);
            if(n.op!="call" && n.op!="invoke")return false;
            const auto target=subgraphs::entry(canvas.graph,subgraphs::name(n));
            if(target<0) {
                canvas.report("No definition yet. Use Subgraphs → New subgraph or choose another call.");
                return true;
            }
            auto prop=current.prop;
            const auto root=subgraphs::root(canvas.graph,i);
            if(n.op=="invoke")prop=QUuid(n.value.section('|',0,0));
            else if(root>=0 && propReference(canvas.graph[root].op))
                prop=QUuid(canvas.graph[root].value.section('|',0,0));
            if(current.node>=0 && canvas.shown(i))current.node=i;
            locate(target,prop,true);
            return true;
        };
        connect(overview,&QToolButton::clicked,this,[this]{canvas.frameAll();});
        auto shortcut=[this](QKeySequence sequence,auto fn){
            auto *key=new QShortcut(sequence,this);
            key->setContext(Qt::WidgetWithChildrenShortcut);
            connect(key,&QShortcut::activated,this,fn);
        };
        shortcut(QKeySequence("F3"),[this]{cycle(1);});
        shortcut(QKeySequence("Shift+F3"),[this]{cycle(-1);});
        shortcut(QKeySequence::Find,[this]{findLocal();});
        shortcut(QKeySequence("Alt+Left"),[this]{back->click();});
        shortcut(QKeySequence("Alt+Right"),[this]{forward->click();});
    }

    void installProjectSearch(QWidget *view,QLineEdit *query,QTreeWidget *results) {
        projectView=view;
        projectQuery=query;
        projectRows=results;
        layout->addWidget(view,0,0,2,1);
        view->hide();
        auto *escape=new QShortcut(Qt::Key_Escape,view);
        escape->setContext(Qt::WidgetWithChildrenShortcut);
        connect(escape,&QShortcut::activated,this,[this]{findLocal();});
    }
    void findLocal(bool focus=true) {
        projectScope=false;
        showOutline(focus);
        if(focus){search->setFocus();search->selectAll();}
    }
    void findProject() {
        projectScope=true;
        showOutline(true);
        projectQuery->setFocus();
        projectQuery->selectAll();
    }
    QUuid activeProp() const {return current.prop;}
    QString scopeName() const {
        return current.prop.isNull()?QString("Scene rules"):tabs->tabText(tabs->currentIndex());
    }
    void revealForEdit(int node) {
        if(node==current.node && canvas.shown(node))return;
        const bool sameScope=index.branch(node).props.contains(current.prop) || current.prop.isNull();
        navigate({node,current.prop,current.definition && activeFunction()==subgraphs::owner(canvas.graph,node)},
                 true,!sameScope || !rows.contains(node));
    }
    QString activeFunction() const {return subgraphs::owner(canvas.graph,current.node);}
    void locate(int node,QUuid prop={},bool definition=false) {
        if (node<0 || node>=canvas.graph.size()) {canvas.frameAll();return;}
        navigate({node,prop,definition});
    }
    void reset() {
        expanded.clear();
        {QSignalBlocker guard(search);search->clear();}
        current={};
        search->setPlaceholderText(canvas.chain?"Find action, item or #…":"Find rule, prop or #…");
        showOutline(false);
        sync(encode(canvas.graph),true);
    }
    void refreshObjects() {
        int tab=1;
        for (auto it=index.objects.cbegin();it!=index.objects.cend();++it,++tab) {
            if (it.key()>=scene.objects.size() || scene.objects[it.key()].id!=tabs->tabData(tab).toUuid() ||
                it.value()!=scene.objects[it.key()].asset+" #"+QString::number(it.key()+1)) {
                sync(encode(canvas.graph),false,true);
                return;
            }
        }
    }
    void sync(const QJsonArray &layout,bool reset=false,bool force=false) {
        const auto &graph=canvas.graph;
        const bool changed=reset || force || layout!=lastLayout;
        // A deletion or reorder can reassign indices. Never follow a stale
        // history entry into another rule.
        const auto oldSize=lastLayout.size();
        const bool removed=graph.size()<oldSize;
        const bool reindexed=reset || removed || generation!=canvas.indexGeneration;
        generation=canvas.indexGeneration;
        if (reindexed) {
            views.clear();lastRule.clear();past.clear();future.clear();
        }
        if (changed) {
            lastLayout=layout;
            index=RuleIndex(graph,scene,canvas.chain.has_value());
            rebuildTabs();
        }
        const int chosen=canvas.selected.isEmpty() ? -1 : *std::min_element(canvas.selected.begin(),canvas.selected.end());
        const bool hidden=chosen>=0 && !canvas.shown(chosen);
        const bool added=changed && chosen>=oldSize;
        if (reindexed || hidden || added) {
            // Undoing a value or a connection should keep the same rule in view.
            if (chosen>=0 || reset || removed || current.node>=graph.size()) current.node=chosen;
            if (current.node<0 && !reset && removed && !canvas.visibleNodes.isEmpty()) {
                for (int node:canvas.visibleNodes)
                    if (node<graph.size() && (current.node<0 || node<current.node)) current.node=node;
            }
            if (current.node<0 && !index.entries.isEmpty()) current.node=index.entries.first().node;
            if (current.node<0 || !index.branch(current.node).props.contains(current.prop)) current.prop={};
            if(reset || activeFunction().isEmpty())current.definition=false;
            selectTab();
            canvas.visibleNodes.clear();
            if (current.node>=0) canvas.visibleNodes=visibleFor(current.node);
            for (int node:canvas.selected) canvas.visibleNodes.unite(index.branch(node).nodes);
            canvas.frame();
            if (hidden || added) {
                QSignalBlocker guard(search);
                search->clear();
                showOutline(false);
            }
        } else if (changed && current.node>=0) {
            // Keep both ends visible when a wire is unplugged for reconnection.
            canvas.visibleNodes.unite(visibleFor(current.node));
            for (int node:canvas.selected) canvas.visibleNodes.unite(index.branch(node).nodes);
        }
        if (changed || hidden || reindexed) {updatePath();populate(!reset);}
    }
};
}
