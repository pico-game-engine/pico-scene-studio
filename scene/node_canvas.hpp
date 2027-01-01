#pragma once
#include "interaction_fields.hpp"
#include "studio_hints.hpp"
#include "clip_drag.hpp"
#include "node_wires.hpp"
#include "node_navigation.hpp"
#include "node_presets.hpp"
#include "prop_trigger_editor.hpp"
#include "node_choices.hpp"
#include "pie_menu.hpp"
#include <QContextMenuEvent>
#include <QApplication>
#include <QDragEnterEvent>
#include <QKeyEvent>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QWidgetAction>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QResizeEvent>
#include <QVBoxLayout>
#include <algorithm>
#include <functional>

namespace studio_nodes {
using namespace logic;
inline const QStringList titles{"Trigger", "Condition", "Action", "Else"};
inline const QColor colors[]{"#63d6bd", "#f0bf74", "#a9afff","#ffab91"};

inline void showNodePicker(QMenu *menu,QPoint pos,QString hint) {
    auto *entry=new QWidgetAction(menu);
    auto *search=new QLineEdit;
    search->setPlaceholderText(hint);search->setAccessibleName(hint);
    entry->setDefaultWidget(search);
    menu->insertAction(menu->actions().value(0),entry);
    QObject::connect(search,&QLineEdit::textChanged,entry,[menu,entry](const QString &text){
        const auto query=text.trimmed();
        for(auto *a:menu->actions())if(a!=entry)
            a->setVisible(a->isSeparator() ? query.isEmpty() : (a->text()+" "+a->toolTip()).contains(query,Qt::CaseInsensitive));
    });
    QObject::connect(search,&QLineEdit::returnPressed,entry,[menu,search,entry]{
        QAction *first=nullptr;
        for(auto *a:menu->actions())if(a!=entry && a->isVisible() && a->isEnabled() && !a->isSeparator()){
            if(!first)first=a;
            if(a->text().compare(search->text().trimmed(),Qt::CaseInsensitive)==0){first=a;break;}
        }
        if(first){menu->close();first->trigger();}
    });
    menu->popup(pos);search->setFocus();
}

struct WireChoice {
    QString title,detail,hint;
    std::function<void()> run;
};
void showWirePicker(QMenu *menu,QPoint pos,QString hint,QList<WireChoice> rows);

inline const QRectF valueBox(12,59,widthNode-24,25);
class Canvas final : public QWidget, public audio_studio::ClipTarget {
  public:
    std::function<QString(const QString &)> propName;
    QSet<int> executing;
    int pulse=0;
    int breakpoint=0;
    QHash<int,QString> live;
    std::function<void(int)> toggleBreakpoint;
    Graph graph;
    QSet<int> selected;
    // An empty filter shows the whole graph. Indices always refer to the
    // complete draft, including for breakpoints, history and compilation.
    QSet<int> visibleNodes;
    int snapStep=0;
    int dragAnchor=-1;
    QPointF anchorStart;
    bool minimap=false;
    QRectF mapArea;
    QTransform mapTransform;
    quint64 indexGeneration=0;
    bool shown(int i) const { return visibleNodes.isEmpty() || visibleNodes.contains(i); }
    std::function<void()> overview;
    std::function<void(int)> openBranch;
    std::function<bool(int)> openDefinition;
    bool miniature() const { return openBranch && visibleNodes.isEmpty() && zoom<.25; }
    void frameAll() { if (overview) overview(); else frame(); }
    struct Camera { double scale; QPointF center; };
    std::optional<Camera> camera() const {
        if (!manualView) return {};
        return Camera{zoom,world(rect().center())};
    }
    void restore(const std::optional<Camera> &view) {
        if (!view) { frame(); return; }
        manualView=true;
        zoom=view->scale;
        minimumZoom=std::min(.08,zoom);
        offset=rect().center()-view->center*zoom;
        positionEdit();
        update();
    }
    std::function<void(TriggerRequest,std::optional<Preset>)> configureTrigger;
    std::function<void()> changed;
    std::function<void(int)> designer,editCode;
    std::function<void(int,QString)> appendAction;
    bool extendsOutcome(int i) const {
        return appendAction && !chain && i>=0 && i<graph.size() &&
               graph[i].type>=Action && graph[i].input>=0;
    }
    std::function<ValueChoices(int)> choices;
    std::function<void(int)> newName;
    void selectValue(int i,const QString &value) {
        if(i<0 || i>=graph.size() || graph[i].value==value) return;
        checkpoint();
        chooseValue(graph,i,value);
        refresh();
    }
    std::function<void(QMenu &,QHash<PieCommand,QAction *> &,QPoint,int)> addPieCommands;
    std::function<void(QString)> report;
    // A prop is a projection of one ObjectEvent. Its host supplies the
    // legal operations and commits edits directly to scene history.
    struct EventTools {
        std::function<void(int,QPoint)> menu;
        std::function<void(int,QString)> value;
        std::function<void()> remove;
        std::function<bool(int)> projected;
        std::function<void(int,audio_studio::Clip)> dropClip;
        std::function<bool(int)> clipPort;
    };
    std::optional<EventTools> eventTools;
    // Ordered interaction chains use this canvas for hit testing, navigation
    // and wiring. Their commands own validation, layout and Undo.
    struct ChainTools {
        std::function<void(int)> edit,add,remove,debug;
        std::function<void(int,QPoint)> menu;
        std::function<void()> moved;
        std::function<bool(int,int)> accepts;
        std::function<void(int,int)> connect;
        std::function<void(int,QString)> insert;
    };
    std::optional<ChainTools> chain;
    bool generatorGraph=false;
    QPoint fieldCenter(int i) const {return (offset+(graph[i].pos+valueBox.center())*zoom).toPoint();}
    bool outcome(int i) const {
        return eventTools && graph[i].type<Action && graph[i].op!="collision" && graph[i].op!="watch" && eventTools->projected && eventTools->projected(i);
    }
    bool hasField(int i) const {return chain || graph[i].takesValue() || outcome(i);}
    QRectF operationBox(int i) const {
        return hasField(i) ? QRectF(12,31,widthNode-24,25) : QRectF(12,41,widthNode-24,32);
    }
    PresetBrowser *library = nullptr;
    QPointF valueSocket(int i) const {
        return graph[i].pos+QPointF(widthNode/2,heightNode);
    }
    QVector<Graph> undo, redo;
    Catalog catalog{GameKind::Room};
    QPushButton *start = new QPushButton("Add Rule",this);

    Canvas() {
        setProperty("customHoverHelp",true);
        setMinimumSize(180,96);
        setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Expanding);
        setAccessibleName("Gameplay nodes");
        setFocusPolicy(Qt::StrongFocus);
        setMouseTracking(true);
        setAcceptDrops(true);
        auto *layout=new QVBoxLayout(this);
        layout->setContentsMargins(0,34,0,0);
        layout->addWidget(start,0,Qt::AlignCenter);
        edit->hide();
        edit->setAccessibleName("Node value");
        edit->installEventFilter(this);
        connect(edit,&QLineEdit::returnPressed,this,[this]{setFocus();});
        connect(edit,&QLineEdit::textEdited,this,[this](const QString &text){
            if (editing<0) return;
            if (eventTools) return;
            assignValue(graph,editing,text.trimmed());
            changed();
            update();
        });
    }
    // Keep the draft live for Save and Play, but record a whole edit as one undo.
    bool editingValue() const { return editing>=0; }
    void finishEdit(bool cancel=false) {
        if (editing<0) return;
        const int i=editing;
        editing=-1;
        if (eventTools) {
            const auto value=edit->text().trimmed();
            edit->hide();
            if (!cancel && graph[i].value!=value) eventTools->value(i,value);
            return;
        }
        if (cancel) graph=beforeEdit;
        else if (graph[i].value!=beforeEdit[i].value) checkpoint(beforeEdit);
        beforeEdit.clear();
        edit->hide();
        changed();
        update();
    }
    void changeOperation(int i,const QString &op) {
        if(i<0 || i>=graph.size())return;
        if(op=="watch" && configureTrigger) {
            configureTrigger({{},i},{});
            return;
        }
        if(graph[i].op==op)return;
        checkpoint();
        auto &n=graph[i];
        const bool sameTarget=propReference(n.op) && propReference(op);
        const auto id=n.value.section('|',0,0);
        const bool keep=n.takesValue() && valueHint(n)==valueHint(Node{n.type,op});
        if(valueType(n.op)!=valueType(op)) n.sharedValue={};
        n.op=op;
        if (!n.takesValue()) n.value.clear();
        else if(sameTarget && op=="watch")n.value=id+defaultValue(op);
        else if (sameTarget) n.value=id+((op=="collision" || op=="attach") ? "|" : actorDefault(op).isEmpty() ? QString() : "|"+actorDefault(op));
        else if (!keep && n.sharedValue.isNull()) n.value=defaultValue(op);
        refresh();
    }
    int current() const { return selected.size()==1 ? *selected.begin() : -1; }
    // Add Rule selects the complete path. Accept it only when every selected
    // node belongs to a single, unambiguous outcome.
    int actionTarget() const {
        if(selected.size()<=1)return current();
        int outcome=-1;
        for(int i:selected) {
            if(i<0 || i>=graph.size())return -1;
            if(graph[i].type<Action)continue;
            if(outcome>=0)return -1;
            outcome=i;
        }
        int i=outcome;
        for(int count=0;count<selected.size();++count) {
            if(i<0 || i>=graph.size() || !selected.contains(i))return -1;
            i=graph[i].input;
        }
        return i<0?outcome:-1;
    }
    void checkpoint() { if (!eventTools && !chain) checkpoint(graph); }
    void checkpoint(const Graph &before) {
        if (undo.size()>=60) undo.removeFirst();
        undo << before;
        redo.clear();
    }
    void history(bool back) {
        finishEdit();
        auto &from = back ? undo : redo;
        if (from.isEmpty()) return;
        (back ? redo : undo) << graph;
        graph = from.takeLast();
        ++indexGeneration;
        selected.clear();
        refresh();
    }
    void refresh() {
        wiring=false;valueWire=-1;
        picker->hide();
        start->setVisible(graph.isEmpty());
        report({});
        changed();
        update();
    }
    void frame() {
        manualView=false;
        QRectF box;
        for (int i=0;i<graph.size();++i)
            if (shown(i)) box|=QRectF(graph[i].pos,QSizeF(widthNode,heightNode));
        for (const auto &group:groupFrames()) box|=group;
        box.adjust(-18,-10,18,24);
        // Leave a pixel margin even when a long scene scales below one pixel
        // per row of grid dots. QRect::center() rounds down to a whole pixel.
        zoom=std::clamp(std::min(qMax(1,width()-4)/box.width(),qMax(1,height()-4)/box.height()),1.e-7,1.15);
        minimumZoom=std::min(.08,zoom);
        offset = rect().center() - box.center()*zoom;
        positionEdit();
        update();
    }
    void focusNode(int i) {
        if (i<0) return;
        manualView=true;
        zoom=std::min({1.45,width()/(widthNode+24.),height()/(heightNode+18.)});
        offset=rect().center()-(graph[i].pos+QPointF(widthNode/2,heightNode/2))*zoom;
        update();
    }
    void append(Graph part, const QString &name = {}, std::optional<QPointF> drop = {}) {
        if (part.isEmpty()) return;
        checkpoint();
        const int base=graph.size();
        appendGroup(graph,std::move(part),name,drop,catalog.kind);
        selected.clear();
        for(int i=base;i<graph.size();++i)selected.insert(i);
        refresh();
        if (!drop) frame();
        setFocus();
    }
    bool insertClip(const QString &value,bool effect,int target,QPointF position) {
        Graph next=graph;
        auto issue=placeClip(next,catalog.kind,value,effect,target,position);
        if(!issue.isEmpty()) {if(report)report(issue);return false;}
        const int first=graph.size();
        checkpoint();
        graph=std::move(next);
        selected={target};
        if(!visibleNodes.isEmpty())for(int n=first;n<graph.size();++n)visibleNodes.insert(n);
        refresh();
        return true;
    }
    void insertBlock(Type type,const QString &op) {
        const int source=type==Action?actionTarget():current();
        const auto pos=source>=0 ? graph[source].pos+QPointF(222,0) :
            world(rect().center())-QPointF(widthNode/2,heightNode/2);
        addNode(type,op,freePosition(pos),source);
    }
    void addNode(Type type, QString op, QPointF pos, int source, bool upstream=false) {
        if(!upstream && type==Action && extendsOutcome(source)) {
            appendAction(source,op);
            return;
        }
        if(op=="watch" && configureTrigger) {
            configureTrigger({{},-1,upstream?source:-1,pos},{});
            return;
        }
        checkpoint();
        Node n{type,op,{},pos};
        if (n.takesValue()) n.value = defaultValue(op);
        if (upstream) {
            // Dropping a condition onto a direct trigger-to-action link inserts it in the path.
            const int previous=graph[source].input;
            if (previous>=0 && accepts(graph[previous].type,type)) n.input=previous;
            graph[source].input=graph.size();
        }
        else if (source>=0 && accepts(graph[source].type,type)) n.input=source;
        selected = {int(graph.size())};
        if(!visibleNodes.isEmpty())visibleNodes.insert(graph.size());
        graph << n;
        refresh();
        if (!rect().contains(QRectF(offset+pos*zoom,QSizeF(widthNode,heightNode)*zoom).toAlignedRect()))
            frame();
        setFocus();
    }
    void erase() {
        if(chain){chain->remove(current());return;}
        if (selected.isEmpty()) return;
        if (eventTools) {eventTools->remove();return;}
        removeSelection(selected);
    }
    static bool confirmRemoval(QWidget *parent,const Graph &source,QSet<int> &drop,QString scope,QString &issue) {
        const auto snapshot=encode(source);
        issue=removalPlan(source,drop,scope);
        if(!issue.isEmpty() && scope=="node" && issue.contains("Remove Rule")) {
            scope="rule";
            issue=removalPlan(source,drop,scope);
        }
        if(!issue.isEmpty())return false;
        if(scope=="node" && drop.size()==1 && bypassCondition(source,*drop.begin())) {
            const auto &condition=source[*drop.begin()];
            if(QMessageBox::question(parent,"Remove Condition","Remove "+caption(condition.op)+
                " and keep the following steps? They will run without this check.",
                QMessageBox::Yes|QMessageBox::Cancel,QMessageBox::Cancel)!=QMessageBox::Yes)return false;
        }
        if(scope!="node") {
            QStringList names;
            for(int i=0;i<source.size();++i)if(drop.contains(i)) {
                const auto &n=source[i];
                auto label=n.op=="watch"?prop_trigger::Spec::read(n.value).label():caption(n.op);
                if(audioValue(n.op))label+=" · "+clipName(n.value);
                names<<label;
            }
            if(QMessageBox::question(parent,"Review removal",QString("Remove the following nodes?\n%1").arg(names.join(", ")),
                QMessageBox::Yes|QMessageBox::Cancel,QMessageBox::Cancel)!=QMessageBox::Yes)return false;
        }
        return snapshot==encode(source);
    }
    void removeSelection(QSet<int> drop,QString scope="node") {
        QString issue;
        if(!confirmRemoval(this,graph,drop,scope,issue)) {
            if(!issue.isEmpty() && report)report(issue);
            return;
        }
        checkpoint();
        removeNodes(graph,drop,&visibleNodes);
        ++indexGeneration;
        selected.clear();
        refresh();
    }
    int neighbor(int step) const {return nextAction(graph,current(),step);}
    void reorder(int step) {
        const int to=neighbor(step);
        if (to<0) return;
        checkpoint();
        swapActions(graph,current(),to);
        ++indexGeneration;
        selected={to};
        refresh();
    }
    QPointF world(QPointF p) const { return (p-offset)/zoom; }
    QPointF freePosition(QPointF p) const {
        while (std::any_of(graph.cbegin(),graph.cend(),[&](const Node &n) {
            return std::abs(n.pos.x()-p.x())<widthNode+14 && std::abs(n.pos.y()-p.y())<heightNode+14;
        })) p.ry()+=118;
        return p;
    }
  private:
    QMenu *picker = new QMenu(this);
    QLineEdit *edit = new QLineEdit(this);
    int editing=-1;
    Graph beforeEdit;
    bool eventFilter(QObject *obj,QEvent *event) override {
        if (obj==edit && editing>=0) {
            if (event->type()==QEvent::FocusOut &&
                static_cast<QFocusEvent*>(event)->reason()!=Qt::PopupFocusReason) finishEdit();
            if ((event->type()==QEvent::KeyPress || event->type()==QEvent::ShortcutOverride) &&
                static_cast<QKeyEvent*>(event)->key()==Qt::Key_Escape) {
                event->accept();
                if (event->type()==QEvent::KeyPress) {finishEdit(true);setFocus();}
                return true;
            }
        }
        return QWidget::eventFilter(obj,event);
    }
    void positionEdit() {
        if (editing<0) return;
        const auto center=offset+(graph[editing].pos+valueBox.center())*zoom;
        const int w=std::min(width(),std::max(172,int(valueBox.width()*zoom)));
        const int h=edit->sizeHint().height();
        edit->setGeometry(std::clamp(int(center.x())-w/2,0,width()-w),
                          std::clamp(int(center.y())-h/2,0,height()-h),w,h);
    }
    void editValue(int i) {
        if(chain){chain->edit(i);return;}
        if(!eventTools && choices && namedValue(graph[i].op)) {
            if(current()!=i) {selected={i};refresh();}
            const auto node=graph[i];
            const auto valid=[this,i,node]{
                return i<graph.size() && current()==i && graph[i].id==node.id &&
                       graph[i].op==node.op && graph[i].value==node.value;
            };
            clearNodeMenu(picker);
            QString section;
            for(const auto &choice:choices(i)) {
                if(section!=choice.source) picker->addSection(section=choice.source);
                auto *action=picker->addAction(QString(choice.label).replace("&","&&"),this,[this,i,valid,value=choice.value]{
                    if(valid()) selectValue(i,value);
                });
                action->setCheckable(true);action->setChecked(choice.value==node.value);
                action->setToolTip(choice.source+" · "+choice.label);
            }
            picker->addSeparator();
            if(audioValue(node.op) || choiceType(node.op)=="Input") {
                picker->addAction(designerLabel(node),this,[this,i,valid]{if(valid() && designer) designer(i);});
            }
            if(canCreateChoice(node.op)) picker->addAction("New "+choiceType(node.op).toLower()+"…",this,[this,i,valid]{
                if(valid() && newName) newName(i);
            });
            const auto position=mapToGlobal((offset+(node.pos+valueBox.bottomLeft())*zoom).toPoint());
            showNodePicker(picker,position,"Find "+choiceType(node.op).toLower()+"…");
            return;
        }
        if(!eventTools && designer && (graph[i].op=="watch" || graph[i].op=="function" || graph[i].op=="call" ||
           graph[i].op=="cutscene" || graph[i].op=="flight" || graph[i].op=="cameraPath" || graph[i].op=="hud" || graph[i].op=="panel")) {
            selected={i};refresh();designer(i);return;
        }
        if (propName && propReference(graph[i].op)) {
            selected={i};
            refresh();
            return;
        }
        if (eventTools && ((eventTools->projected && eventTools->projected(i)) || graph[i].op=="go" || graph[i].op=="open")) {
            eventTools->menu(i,mapToGlobal(last.toPoint()));
            return;
        }
        if (eventTools) edit->setMaxLength(interaction_fields::capacity(graph[i].op,graph[i].value));
        else beforeEdit=graph;
        editing=i;
        edit->setText(graph[i].value);
        edit->setPlaceholderText(valueHint(graph[i]));
        positionEdit();
        edit->show();
        edit->setFocus();
        edit->selectAll();
    }
    bool manualView=false;
    double zoom=1.,minimumZoom=.08;
    QPointF offset, press, last;
    bool panning=false, moving=false, boxing=false, wiring=false, fromInput=false, pressedNode=false;
    int wire=-1,valueWire=-1;
    int valuePort(QPointF p) const {
        if(chain || eventTools || miniature()) return -1;
        for(int i=graph.size()-1;i>=0;--i) {
            if(!shown(i) || valueType(graph[i].op).isEmpty()) continue;
            const auto d=p-valueSocket(i);
            if(std::abs(d.x())<=std::max(9.,4./zoom) && d.y()>=-5 && d.y()<=std::max(10.,5./zoom)) return i;
        }
        return -1;
    }
    WireOptions targets;
    bool available(int i) const {
        if(chain)return wiring && i>=0 && chain->accepts(fromInput?i:wire,fromInput?wire:i);
        return valueWire>=0 ? targets.values.contains(i) :
            wiring && !eventTools && (fromInput ? targets.inputs : targets.outputs).contains(i);
    }
    int valueTarget(QPointF pt) const {
        const int socket=valuePort(pt);
        return socket<0?hit(pt):socket;
    }
    // Keep an explicit drop on a different socket distinct from empty canvas.
    static constexpr int wrongSocket=-2;
    int wireTarget(QPointF pt) const {
        if(valueWire>=0) {
            if(port(pt,true)>=0 || port(pt,false)>=0)return wrongSocket;
            return valueTarget(pt);
        }
        const int socketIndex=port(pt,!fromInput);
        if(socketIndex>=0)return socketIndex;
        if(!eventTools && (port(pt,fromInput)>=0 || valuePort(pt)>=0))return wrongSocket;
        return hit(pt);
    }
    void shareWith(int from,int to) {
        auto next=graph;
        auto issue=shareValue(next,to,from);
        if(!issue.isEmpty()) {report(issue);return;}
        if(next[to].sharedValue==graph[to].sharedValue){report("Already shared.");return;}
        checkpoint();
        graph=std::move(next);selected={to};
        refresh();
        report(valueType(graph[to].op)+" input shared. Right-click the diamond to make it unique.");
    }
    void finishValueWire() {
        const int from=valueWire,to=wireTarget(world(last));
        valueWire=-1;
        update();report({});
        if(from>=graph.size() || from==to || !rect().contains(last.toPoint()))return;
        if(to==wrongSocket){report("Choose a highlighted diamond.");return;}
        if(to>=0){shareWith(from,to);return;}
        if((last-press).manhattanLength()<QApplication::startDragDistance())return;
        QList<WireChoice> rows;
        const auto type=valueType(graph[from].op);
        int order=0;
        for(int i=0;i<graph.size();++i) {
            const auto &n=graph[i];
            if(n.type==Action)++order;
            if(!shown(i) || !targets.values.contains(i))continue;
            if(!n.sharedValue.isNull() && n.sharedValue==graph[from].sharedValue)continue;
            const auto label=propName && propReference(n.op)?propName(n.value):displayValue(n);
            const auto id=n.type==Action ? QString("#%1").arg(order) : QString("%1 %2").arg(titles[n.type]).arg(i+1);
            rows.append({"Share with "+caption(n.op)+" "+id,label,"Replace "+label+" with this "+type+" value.",
                         [this,from,i]{shareWith(from,i);}});
        }
        if(!targets.linkedActions.isEmpty()) {
            const auto pos=freePosition(world(last)-QPointF(widthNode/2,0));
            for(const auto &op:targets.linkedActions) {
                rows.append({"Add "+caption(op),"Same branch",studio_hints::operation(op),[this,from,op,pos]{
                    auto next=graph;
                    int added=-1;
                    const auto issue=addLinkedAction(next,from,catalog,op,added);
                    if(!issue.isEmpty()){report(issue);return;}
                    next[added].pos=pos;
                    checkpoint();graph=std::move(next);selected={added};
                    if(!visibleNodes.isEmpty())visibleNodes.insert(added);
                    refresh();
                    if(!rect().contains(QRectF(offset+pos*zoom,QSizeF(widthNode,heightNode)*zoom).toAlignedRect()))frame();
                    setFocus();
                }});
            }
        }
        if(rows.isEmpty()){report("No other compatible "+type+" inputs.");return;}
        showWirePicker(picker,mapToGlobal(last.toPoint()),"Find "+type+" connections",std::move(rows));
    }
    void pickOperation(int i) {
        if(chain){chain->edit(i);return;}
        if (eventTools) {eventTools->menu(i,mapToGlobal(last.toPoint()));return;}
        clearNodeMenu(picker);
        const auto &n=graph[i];
        for (const auto &op:catalog.operations(n.type)) {
            auto *action=picker->addAction(caption(op),this,[this,i,op]{changeOperation(i,op);});
            action->setToolTip(studio_hints::operation(op));
            action->setCheckable(true);
            action->setChecked(n.op==op);
        }
        if(n.type==Trigger && catalog.kind==GameKind::Room && configureTrigger)
            triggerMenu(picker->addMenu("Object triggers"),[this,i](QString key){configureTrigger({key,i},{});});
        picker->popup(mapToGlobal((offset+(n.pos+operationBox(i).bottomLeft())*zoom).toPoint()));
    }
    void extendWire(bool clicked,bool actionsOnly=false) {
        QList<WireChoice> rows;
        const int source=wire;
        const bool upstream=fromInput;
        const auto pos=freePosition(clicked ? graph[wire].pos+QPointF(upstream ? -222 : 222,0) :
                                    world(last)-QPointF(upstream ? widthNode : 0,54));
        const WireOptions options(graph,source,catalog);
        QStringList suggestions;
        if(!upstream && options.add.contains(Action)) {
            const auto &n=graph[source];
            const bool object=interactionTrigger(n.op) || n.op=="watch" || n.op=="contact" || n.op=="has";
            suggestions=object ? QStringList{"sound","message","give","particles","rotate"} :
                n.op=="start" ? QStringList{"music","message","after"} : QStringList{"message","sound","add","after"};
            if(n.op=="musicEnd")suggestions.prepend("music");
            for(const auto &op:suggestions) if(options.addOperations.value(Action).contains(op))
                rows.append({caption(op),"Suggested",studio_hints::operation(op),[=]{addNode(Action,op,pos,source);}});
        }
        for (Type type : {Trigger,Condition,Action,Else}) {
            const auto operations=(upstream?options.inputOperations:options.addOperations).value(type);
            if (operations.isEmpty() || (actionsOnly && type!=Action)) continue;
            const bool replace=upstream && graph[source].input>=0 &&
                               !accepts(graph[graph[source].input].type,type);
            const auto detail=(replace ? "Replace input with " : "Add ")+titles[type];
            if(type==Trigger && operations.contains("watch") && configureTrigger)
                for(const auto &d:prop_trigger::catalog())
                    rows.append({d.label,detail+" · Object · "+d.group,"Configure a prop trigger",
                        [=]{configureTrigger({d.key,-1,source,pos},{});}});
            for (const auto &op:operations)if(type!=Action || !suggestions.contains(op))
                rows.append({caption(op),detail,studio_hints::operation(op),[=]{addNode(type,op,pos,source,upstream);}});
        }
        if(rows.isEmpty()){report("Select the Action or Else to extend that outcome.");return;}
        showWirePicker(picker,mapToGlobal(last.toPoint()),"Find compatible nodes",std::move(rows));
    }
    void finishWire() {
        if(!rect().contains(last.toPoint())){refresh();return;}
        const auto pt=world(last);
        const int dest=wireTarget(pt);
        const bool clicked=(last-press).manhattanLength()<QApplication::startDragDistance();
        if(chain) {
            bool valid=available(dest);
            refresh();
            if(clicked || dest==-1) chain->add(wire);
            else if(valid)chain->connect(fromInput?dest:wire,fromInput?wire:dest);
            else if(generatorGraph)report("Connect a parent to a component. Loops are not allowed.");
            else report("Connect a requirement after a trigger or requirement, or an effect after dialogue or another effect.");
            return;
        }
        if (eventTools) {
            refresh();
            if (clicked || dest<0) eventTools->menu(fromInput || (eventTools->projected && eventTools->projected(wire)) ? wire : -1,mapToGlobal(last.toPoint()));
            else report("All actions on this object share the same condition.");
            return;
        }
        if (clicked || dest==-1) {
            refresh();
            extendWire(clicked);
        } else if (dest>=0 && available(dest)) {
            const int from=fromInput ? dest : wire, to=fromInput ? wire : dest;
            if (graph[to].input!=from) {checkpoint();graph[to].input=from;}
            selected={to};
            refresh();
        } else {
            refresh();
            report("Use a highlighted node or drop on empty space to add one.");
        }
    }
    struct DropGuide {
        QString label,clip,op;
        int block=-1;
        bool fromLibrary=false;
        std::optional<QPointF> cursor;
    };
    std::optional<DropGuide> guide;

    void clearDrop() {guide.reset();update();}
    int dropTarget(const DropGuide &g,QPointF pixel) const {
        return !g.clip.isEmpty() && !eventTools?valueTarget(world(pixel)):hit(world(pixel));
    }
    bool canDropBlock(int i,Type type) const {
        return i<0 || accepts(graph[i].type,type) || (type==Action && extendsOutcome(i));
    }
    QString dropIssue(const DropGuide &g,int i) const {
        if(chain) {
            if(g.op!="hotspot" && i<0 && current()<0)return "Choose an action or drop on a step";
        } else if(eventTools) {
            if(!eventTools->clipPort || !eventTools->clipPort(-1))return "No available object outcome";
        } else if(!g.clip.isEmpty())return clipTargetIssue(graph,i,g.clip);
        else if(g.block>=0 && !canDropBlock(i,Type(g.block)))
            return "Drop on a compatible output or empty space";
        return {};
    }
    void paintDrop(QPainter &p) const {
        if(!guide)return;
        const auto &g=*guide;
        p.save();p.resetTransform();
        const int over=g.cursor?dropTarget(g,*g.cursor):-1;
        const bool valid=dropIssue(g,over).isEmpty();
        const bool blank=dropIssue(g,-1).isEmpty();
        if(blank)canvas_feedback::destination(p,rect().adjusted(3,3,-3,-3),g.cursor && over<0);
        const bool specific=chain?g.op!="hotspot":eventTools || g.block>=0 || !g.clip.isEmpty();
        for(int i=0;specific && i<graph.size();++i)if(shown(i)) {
            const bool focus=i==over || (g.cursor && chain && over<0 && i==current());
            const bool ok=dropIssue(g,i).isEmpty();
            if(!focus && (!ok || (eventTools && !eventTools->clipPort(i))))continue;
            QRectF box(offset+graph[i].pos*zoom,QSizeF(widthNode*zoom,heightNode*zoom));
            canvas_feedback::destination(p,box.adjusted(-2,-2,2,2),focus,ok);
        }
        if(g.cursor) {
            QString hint=g.label;
            if(!valid)hint=dropIssue(g,over);
            else if(chain && specific)hint+=" · "+graph[over<0?current():over].name;
            else if(eventTools)hint=over>=0 && eventTools->clipPort(over)?"Add to outcome":"Choose outcome…";
            else if(!g.clip.isEmpty() && over>=0 && graph[over].type>=Action)hint="Replace "+caption(graph[over].op);
            else if(specific && over>=0)hint+=" after "+caption(graph[over].op);
            else if(!chain && g.block>=0) {
                const auto pos=freePosition(world(*g.cursor));
                canvas_feedback::destination(p,QRectF(offset+pos*zoom,QSizeF(widthNode*zoom,heightNode*zoom)),true);
            }
            canvas_feedback::hint(p,rect(),g.cursor->toPoint(),hint,valid);
        } else if(!blank)canvas_feedback::hint(p,rect(),{0,0},dropIssue(g,-1),false);
        p.restore();
    }
public:
    void previewClip(const audio_studio::Clip *clip) override {
        clearDrop();
        if(!clip || chain || (eventTools && !eventTools->dropClip))return;
        guide=DropGuide{clip->effect?"Add sound":"Add music",clip->effect?"sound":"music",{},-1,true,{}};
    }
    void previewPreset(const Preset *preset) {
        clearDrop();
        if(!preset || !preset->available || preset->object())return;
        guide=DropGuide{preset->name,{},preset->op,preset->block,true,{}};
        if(preset->clip())guide->clip=preset->category=="Sound FX clips"?"sound":"music";
    }
private:
    void dragEnterEvent(QDragEnterEvent *e) override {
        if(library && e->source()==library->list)previewPreset(library->current());
        else if(!chain && (!eventTools || eventTools->dropClip)) {
            auto *data=dynamic_cast<const audio_studio::ClipDrag*>(e->mimeData());
            if(!data)return;
            const bool local=guide && guide->fromLibrary;
            previewClip(&data->clip);
            guide->fromLibrary=local;
        } else return;
        if(!guide)return;
        guide->cursor=e->position();update();
        e->setDropAction(Qt::CopyAction);e->accept();
    }
    void dragMoveEvent(QDragMoveEvent *e) override {
        if(!guide)return;
        guide->cursor=e->position();update();
        if(!dropIssue(*guide,dropTarget(*guide,e->position())).isEmpty()){e->ignore();return;}
        e->setDropAction(Qt::CopyAction);e->accept();
    }
    void dragLeaveEvent(QDragLeaveEvent *) override {
        if(guide && guide->fromLibrary){guide->cursor.reset();update();}
        else clearDrop();
    }
    void dropEvent(QDropEvent *e) override {
        if(guide) {
            const auto issue=dropIssue(*guide,dropTarget(*guide,e->position()));
            clearDrop();
            if(!issue.isEmpty()){report(issue);e->ignore();return;}
        }
        auto *data=dynamic_cast<const audio_studio::ClipDrag*>(e->mimeData());
        const auto *preset=library && e->source()==library->list?library->current():nullptr;
        if(chain) {
            if(!preset || !preset->available)return;
            int target=hit(world(e->position()));
            const auto op=preset->op;
            e->acceptProposedAction();
            chain->insert(target<0?current():target,op);
            return;
        }
        if(eventTools && data && eventTools->dropClip) {
            eventTools->dropClip(hit(world(e->position())),data->clip);
            e->setDropAction(Qt::CopyAction);e->accept();return;
        }
        if(!eventTools && (data || (preset && preset->clip()))) {
            audio_studio::Clip clip;
            if(data) clip=data->clip;
            else {
                const auto n=decode(preset->data.toArray()).last();
                clip={n.value,effectClip(n.op)};
            }
            const auto pt=world(e->position());
            if(!insertClip(clip.value,clip.effect,valueTarget(pt),pt-QPointF(widthNode/2,heightNode/2))) {
                e->ignore();
                return;
            }
            e->setDropAction(Qt::CopyAction);e->accept();return;
        }
        if (!preset || !preset->available || preset->object()) return;
        const auto copy=*preset;
        const auto pt=world(e->position());
        if(copy.block>=0) {
            const int i=hit(pt);
            if(!canDropBlock(i,Type(copy.block))) {report("Drop on a compatible output or empty space.");return;}
            if(copy.op=="watch" && configureTrigger) {
                configureTrigger({copy.triggerKind,-1,-1,freePosition(pt)},copy);
                e->acceptProposedAction();
                return;
            }
            addNode(Type(copy.block),copy.op,freePosition(i<0 ? pt : graph[i].pos+QPointF(222,0)),i);
        } else append(decode(copy.data.toArray()),copy.name,pt);
        library->used(copy);
        e->acceptProposedAction();
    }
    QMap<int,QRectF> groupFrames() const {
        QMap<int,QRectF> frames;
        for (int i=0;i<graph.size();++i) {
            const auto &n=graph[i];
            if (shown(i) && n.group) frames[n.group] |= QRectF(n.pos,QSizeF(widthNode,heightNode));
        }
        for (auto &frame:frames) frame.adjust(-20,-36,20,16);
        return frames;
    }
    QPointF socket(int i,bool input) const {
        return graph[i].pos+QPointF(input ? 0 : widthNode,54);
    }
    int port(QPointF p,bool input) const {
        if (miniature()) return -1;
        for (int i=graph.size()-1;i>=0;--i) {
            if (!shown(i)) continue;
            if (input ? graph[i].type==Trigger : !chain && graph[i].type>=Action) continue;
            if (QLineF(p,socket(i,input)).length()<=std::max(11.,6./zoom)) return i;
        }
        return -1;
    }
    int hit(QPointF p) const {
        for (int i=graph.size()-1;i>=0;--i)
            if (shown(i) && QRectF(graph[i].pos,QSizeF(widthNode,heightNode)).contains(p)) return i;
        return -1;
    }
    // Keep the value diamond, socket and breakpoint hit areas free. Notes and
    // live diagnostics keep their existing space under the card.
    bool hasShortcuts(int i) const {
        return editCode && !chain && !eventTools && zoom>=.75 && !live.contains(i) &&
               graph[i].note.isEmpty() && !wiring && valueWire<0 && !moving;
    }
    static QRectF shortcutBox(bool add) { return {add?2.:96.,92,68,16}; }
    int shortcutAt(QPointF point,bool &add) const {
        if(!editCode || miniature())return -1;
        for(int i=graph.size()-1;i>=0;--i) {
            if(!shown(i) || !hasShortcuts(i))continue;
            const auto local=point-graph[i].pos;
            add=shortcutBox(true).contains(local);
            if((add && extendsOutcome(i)) || shortcutBox(false).contains(local))return i;
        }
        return -1;
    }
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.fillRect(rect(),QColor("#151c23"));
        p.setPen(QPen(QColor("#32404b"),1.7,Qt::SolidLine,Qt::RoundCap));
        double gap=(snapStep?snapStep:20)*zoom;
        while (gap<12) gap*=2;
        for (double x=std::fmod(offset.x(),gap);x<width();x+=gap)
            for (double y=std::fmod(offset.y(),gap);y<height();y+=gap) p.drawPoint(QPointF(x,y));
        mapArea={};
        if (graph.isEmpty()) {
            p.setPen(QColor("#e4eef0"));
            QFont f=font(); f.setBold(true); f.setPixelSize(18); p.setFont(f);
            p.drawText(rect().translated(0,-20),Qt::AlignCenter,eventTools ? "Add object logic" : width()<250 ? "First rule" : "Create your first rule");
            paintDrop(p);
            return;
        }
        p.setRenderHint(QPainter::Antialiasing);
        p.translate(offset); p.scale(zoom,zoom);
        // Include socket halos, selection and screen-space drag outlines.
        const auto margin=16.+6./zoom;
        const auto visible=QRectF(world(rect().topLeft()),world(rect().bottomRight()))
            .adjusted(-margin,-margin,margin,margin);
        const auto frames=groupFrames();
        QMap<int,QString> labels;
        for (const auto &n:std::as_const(graph)) if (n.group) labels[n.group]=n.name;
        for (auto it=frames.cbegin();it!=frames.cend();++it) {
            const auto r=it.value();
            p.setBrush(QColor(87,118,144,36));p.setPen(QColor("#53697b"));
            p.drawRoundedRect(r,10,10);
            p.setPen(QColor("#c5d8e6"));
            p.drawText(int(r.left()+14),int(r.top()+23),
                       p.fontMetrics().elidedText(labels[it.key()],Qt::ElideRight,int(r.width()-24)));
        }
        auto link=[&](QPointF a,QPointF b,QColor color,bool active=false) {
            const QPointF tangent(std::max(35.,std::abs(a.x()-b.x())*.5),0);
            // The curve stays inside the bounds of its control points.
            if (!visible.intersects(QRectF(a,b).normalized().adjusted(-tangent.x(),-1,tangent.x(),1))) return;
            QPainterPath path(a);path.cubicTo(a+tangent,b-tangent,b);
            p.setBrush(Qt::NoBrush);p.setPen(QPen(color,miniature() ? 0. : 2.4));p.drawPath(path);
            if(active) {
                QPen pen(QColor("#74ffb6"),3.5);
                pen.setDashPattern({3,5});pen.setDashOffset(-pulse);
                p.setPen(pen);p.drawPath(path);
            }
        };
        const auto pt=world(last);
        const bool sharing=valueWire>=0 && valueWire<graph.size();
        const int dest=sharing || wiring ? wireTarget(pt) : -1;
        const bool drag=sharing || (wiring && !eventTools);
        const int origin=sharing?valueWire:wire;
        const bool snap=drag && available(dest);
        const bool rejected=drag && dest!=-1 && dest!=origin && !snap;
        const int hover=underMouse() && !sharing && !wiring && !moving && !boxing ? hit(pt) : -1;
        QSet<int> connected;
        auto valueLink=[&](QPointF a,QPointF b,QColor color){
            // Run down the outside of vertically stacked nodes.
            if(a.y()>b.y()) std::swap(a,b);
            QPainterPath path(a);
            const double x=std::max(a.x(),b.x())+widthNode/2+13;
            if(std::abs(a.x()-b.x())<widthNode && b.y()-a.y()>heightNode) {
                path.quadTo(a+QPointF(0,16),QPointF(x,a.y()+16));
                path.lineTo(x,b.y()+16);
                path.quadTo(b+QPointF(0,16),b);
            } else path.cubicTo(a+QPointF(0,28),b+QPointF(0,28),b);
            if (!visible.intersects(path.controlPointRect().adjusted(-1,-1,1,1))) return;
            p.setBrush(Qt::NoBrush);
            p.setPen(QPen(color,2,Qt::DashLine));p.drawPath(path);
        };
        QHash<QUuid,int> sources;
        for(int i=0;i<graph.size();++i) if(shown(i) && !graph.at(i).sharedValue.isNull()) {
            auto id=graph.at(i).sharedValue;
            if(sources.contains(id)) valueLink(valueSocket(sources[id]),valueSocket(i),QColor("#73dcd0"));
            sources.insert(id,i);
        }
        if(sharing) valueLink(valueSocket(valueWire),snap?valueSocket(dest):pt,
            QColor(snap?"#83f3c1":rejected?"#ff8e86":"#73dcd0"));
        for (int i=0;i<graph.size();++i) {
            int from=graph.at(i).input;
            if (from<0 || !shown(i) || !shown(from)) continue;
            connected.insert(from);
            auto color=colors[graph.at(i).type==Else ? Else : graph.at(from).type];
            if (drag) color.setAlpha(90);
            link(socket(from,false),socket(i,true),color,executing.contains(from) && executing.contains(i));
        }
        if (wiring) {
            const auto startPoint=socket(wire,fromInput);
            const auto end=snap ? socket(dest,!fromInput) : pt;
            link(fromInput ? end : startPoint,fromInput ? startPoint : end,
                 snap ? QColor("#83f3c1") : rejected ? QColor("#ff8e86") : Qt::white);
        }
        int order=0;
        for (int i=0;i<graph.size();++i) {
            const auto &n=graph.at(i);
            if (n.type==Action) ++order;
            if (!shown(i)) continue;
            const QRectF box(n.pos,QSizeF(widthNode,heightNode));
            if (!visible.intersects(box)) continue;
            const auto family=n.type>=Action ? audioFamily(n.op) : QString();
            const auto color=family=="Music" ? QColor("#77d7ff") : family=="Sound FX" ? QColor("#ffa8dc") : colors[n.type];
            if (miniature()) {
                p.fillRect(box,executing.contains(i) ? QColor("#49f7b2") : color);
                if (selected.contains(i)) {
                    canvas_feedback::border(p,box);
                }
                continue;
            }
            const bool available=drag && this->available(i);
            p.save();
            if(drag && !available && origin!=i && dest!=i)p.setOpacity(.38);
            const bool active=drag && dest==i;
            QColor outline=selected.contains(i) ? QColor("#ffcf83") : QColor("#4b5969");
            if (available) outline=QColor("#83f3c1");
            else if (active && rejected) outline=QColor("#ff8e86");
            else if (drag && i==origin) outline=QColor("#c1defa");
            p.setBrush(active && snap ? QColor("#25453f") : QColor("#252f3a"));
            if (executing.contains(i)) outline=QColor("#49f7b2");
            p.setPen(QPen(outline,executing.contains(i) ? 4. : active ? 3. : available || selected.contains(i) ? 2. : 1.));
            p.drawRoundedRect(box,7,7);
            if(selected.contains(i) && !executing.contains(i))canvas_feedback::border(p,box,canvas_feedback::selected,false,7);
            if(available || (active && rejected)) {
                const double pad=3/zoom;
                canvas_feedback::destination(p,box.adjusted(-pad,-pad,pad,pad),active,available);
            }
            p.save();p.translate(n.pos);
            p.setPen(Qt::NoPen);p.setBrush(QColor(color.red(),color.green(),color.blue(),38));
            p.drawRoundedRect(QRectF(1,1,widthNode-2,27),6,6);
            QFont f=font();f.setPixelSize(12);f.setBold(true);p.setFont(f);
            auto heading=(family.isEmpty()?titles[n.type]:family).toUpper();
            if(outcome(i))heading="OUTCOME";
            if(generatorGraph)heading=i?"COMPONENT":"ROOT";
            if (!eventTools && n.type==Condition) {
                if (n.input>=0 && graph.at(n.input).type==Condition) heading=n.join+" "+heading;
                else if (n.join.endsWith("NOT")) heading="NOT "+heading;
            }
            if(!eventTools && (!graph.source(n).isEmpty() || n.op=="code")) {
                p.setPen(QColor("#83f3c1"));p.drawText(9,19,"</>");
                p.setPen(color);p.drawText(39,19,p.fontMetrics().elidedText(heading,Qt::ElideRight,n.type==Action?58:119));
            } else {p.setPen(color);p.drawText(13,19,heading);}
            if (chain || (n.type==Action && !eventTools)) {
                if(toggleBreakpoint) {
                    const bool armed=(chain?i+1:order)==breakpoint;
                    p.setPen(QPen(armed ? QColor("#ff7066") : QColor("#91a3b4"),1.4));
                    p.setBrush(armed ? QColor("#ff7066") : QColor(Qt::transparent));
                    p.drawEllipse(QPointF(105,14),5,5);
                    p.setPen(color);
                }
                p.drawText(QRect(116,0,38,28),Qt::AlignRight|Qt::AlignVCenter,QString("#%1").arg(generatorGraph?i:chain?i+1:order));
            }
            if(hasShortcuts(i) && !drag) {
                for(bool add:{true,false}) {
                    if(add && !extendsOutcome(i))continue;
                    const auto area=shortcutBox(add);
                    const bool hot=underMouse() && area.contains(pt-n.pos);
                    p.setPen(hot ? QColor("#83f3c1") : QColor("#435c67"));
                    p.setBrush(hot ? QColor("#21463f") : QColor("#1d2b35"));
                    p.drawRoundedRect(area,4,4);
                    p.setPen(add ? QColor("#83f3c1") : QColor("#c2d6e5"));
                    p.drawText(area,Qt::AlignCenter,add ? "+ Action" : "</> Code");
                }
            }
            if(!n.note.isEmpty() && !live.contains(i)) {
                p.setPen(QColor("#ffcf83"));
                p.drawText(QRectF(6,96,widthNode-12,16),Qt::AlignCenter,p.fontMetrics().elidedText(n.note,Qt::ElideRight,widthNode-12));
            }
            if(live.contains(i)) {
                p.setPen(QColor("#49f7b2"));
                p.drawText(QRectF(8,97,150,16),Qt::AlignCenter,live.value(i));
            }
            auto field=[&](QRectF r,QString text,bool dropdown) {
                const bool hot=i==hover && r.contains(pt-n.pos);
                p.setPen(hot ? color : QColor("#3c4b5a"));
                p.setBrush(hot ? QColor("#334557") : QColor("#18222c"));
                p.drawRoundedRect(r,4,4);
                f.setBold(dropdown);f.setPixelSize(13);
                if(n.op=="watch" && dropdown)
                    while(f.pixelSize()>11 && QFontMetrics(f).horizontalAdvance(text)>r.width()-29)
                        f.setPixelSize(f.pixelSize()-1);
                p.setFont(f);
                p.setPen(dropdown ? QColor("#f0f5ff") : QColor("#c6d9ec"));
                const auto label=r.adjusted(7,0,-22,0);
                p.drawText(label,Qt::AlignVCenter,p.fontMetrics().elidedText(text,Qt::ElideRight,int(label.width())));
                const QPointF icon(r.right()-12,r.center().y());
                p.setPen(QPen(color,1.8,Qt::SolidLine,Qt::RoundCap));
                if (dropdown) {
                    p.drawPolyline(QPolygonF{icon+QPointF(-4,-2),icon+QPointF(0,2),icon+QPointF(4,-2)});
                } else {
                    p.drawLine(icon+QPointF(-4,4),icon+QPointF(3,-3));
                    p.drawLine(icon+QPointF(3,-5),icon+QPointF(5,-3));
                }
            };
            const bool watch=n.op=="watch";
            const auto operation=chain ? n.op : watch ? (eventTools?n.value.section(" · ",0,0):
                prop_trigger::definition(n.value.section('|',1,1)).label) : caption(n.op);
            field(operationBox(i),operation,true);
            if(!chain && !eventTools && !valueType(n.op).isEmpty()) {
                const auto c=QPointF(widthNode/2,heightNode);
                const QColor stroke(sharing && available?"#83f3c1":"#73dcd0");
                p.setPen(QPen(stroke,2));
                p.setBrush(n.sharedValue.isNull()?QColor("#151c23"):stroke);
                p.drawPolygon(QPolygonF{c+QPointF(0,-5),c+QPointF(6,0),c+QPointF(0,6),c+QPointF(-6,0)});
            }
            if(chain)field(valueBox,n.value,false);
            else if(outcome(i))
                field(valueBox,"Add action…",true);
            else if(watch && eventTools)field(valueBox,n.value.contains(" · ")?n.value.section(" · ",1):"Edit trigger…",false);
            else if(watch && propName)field(valueBox,propName(n.value.section('|',0,0)),false);
            else if (n.takesValue()) field(valueBox,n.value.isEmpty() ? valueHint(n) :
                propName && propReference(n.op) ? propName(n.value) : displayValue(n),!eventTools && namedValue(n.op));
            p.restore();
            auto drawSocket=[&](bool input,QColor fill,bool loose) {
                const auto center=socket(i,input);
                if (!drag && underMouse() && QLineF(pt,center).length()<11) {
                    p.setBrush(Qt::NoBrush);
                    p.setPen(QPen(fill,2));
                    p.drawEllipse(center,11,11);
                }
                p.setPen(QPen(QColor("#101820"),1.8));
                p.setBrush(loose ? QColor("#ff958a") : fill);
                p.drawEllipse(center,8,8);
                if (!input || loose) {
                    p.drawLine(center-QPointF(3.5,0),center+QPointF(3.5,0));
                    p.drawLine(center-QPointF(0,3.5),center+QPointF(0,3.5));
                }
            };
            if (n.type!=Trigger) drawSocket(true,n.input<0 ? color : colors[graph.at(n.input).type],n.input<0);
            if (chain || n.type<Action) drawSocket(false,color,!connected.contains(i));
            else if(eventTools && connected.contains(i)) {
                p.setPen(Qt::NoPen);p.setBrush(color);p.drawEllipse(socket(i,false),4,4);
            }
            p.restore();
        }
        if(drag) {
            // Paint above the cards at screen scale, including when zoomed out.
            p.save();p.resetTransform();
            const auto ink=QColor("#10212b"),mint=QColor("#83f3c1");
            for(int i=0;i<graph.size();++i)if(shown(i) && available(i)) {
                const auto center=offset+zoom*(sharing?valueSocket(i):socket(i,!fromInput));
                const double r=qBound(6.,zoom*9.,12.)+(i==dest?2:0);
                p.save();p.translate(center);
                p.setPen(QPen(mint,2));p.setBrush(QColor(48,224,164,58));
                p.drawEllipse(QPointF(),r+3,r+3);
                p.setPen(QPen(ink,1.5));p.setBrush(mint);
                if(sharing)p.drawPolygon(QPolygonF{{0,-r},{r,0},{0,r},{-r,0}});
                else p.drawEllipse(QPointF(),r,r);
                p.setPen(QPen(ink,2,Qt::SolidLine,Qt::RoundCap));
                if(i==dest)p.drawPolyline(QPolygonF{{-4,0},{-1,3},{4,-3}});
                else {
                    p.drawLine(-3,0,3,0);p.drawLine(0,-3,0,3);
                }
                p.restore();
            }
            p.restore();
        }
        if(minimap && width()>=340 && height()>=150) {
            QRectF extent;
            for(int i=0;i<graph.size();++i) if(shown(i)) extent|=QRectF(graph.at(i).pos,QSizeF(widthNode,heightNode));
            if(!extent.isEmpty()) {
                p.save();p.resetTransform();
                mapArea=QRectF(width()-148,height()-100,138,90);
                p.setPen(QColor("#687e97"));p.setBrush(QColor(13,23,33,230));p.drawRoundedRect(mapArea,5,5);
                p.setClipRect(mapArea.adjusted(2,2,-2,-2));
                const auto scale=qMin(124./extent.width(),76./extent.height());
                mapTransform=QTransform::fromTranslate(mapArea.center().x(),mapArea.center().y());
                mapTransform.scale(scale,scale);mapTransform.translate(-extent.center().x(),-extent.center().y());
                for(int i=0;i<graph.size();++i)if(shown(i)) {
                    const auto &n=graph.at(i);
                    auto box=mapTransform.mapRect(QRectF(n.pos,QSizeF(widthNode,heightNode)));
                    p.fillRect(box,executing.contains(i)?QColor("#49f7b2"):selected.contains(i)?QColor("#ffffff"):colors[n.type]);
                }
                p.setPen(QColor("#ffcf83"));p.setBrush(QColor(255,207,131,32));
                p.drawRect(mapTransform.mapRect(QRectF(world(rect().topLeft()),world(rect().bottomRight()))));
                p.restore();
            }
        }
        if(drag && rect().contains(last.toPoint()) && (last-press).manhattanLength()>=QApplication::startDragDistance()) {
            QString hint;
            if(rejected)hint=sharing ? "Needs "+valueType(graph.at(origin).op) : "Cannot connect";
            else if(snap && sharing) {
                const auto id=graph.at(origin).sharedValue;
                hint=!id.isNull() && id==graph.at(dest).sharedValue?"Already shared":"Share "+valueType(graph.at(origin).op);
            } else if(snap) {
                const int existing=graph.at(fromInput?origin:dest).input;
                hint=existing<0?"Connect":existing==(fromInput?dest:origin)?"Already connected":"Replace input";
            } else if(dest<0)hint=sharing?"Find "+valueType(graph.at(origin).op)+" connections":"Add node";
            if(!hint.isEmpty()) {
                p.save();p.resetTransform();
                const QColor stroke(rejected?"#ff8e86":snap?"#83f3c1":"#d4e6fb");
                const int w=qMin(width()-8,p.fontMetrics().horizontalAdvance(hint)+20);
                const int h=p.fontMetrics().height()+10;
                const auto pos=last.toPoint();
                QRect badge(qBound(4,pos.x()+14,width()-w-4),pos.y()>h+18?pos.y()-h-14:pos.y()+14,w,h);
                if(dest>=0) {
                    const auto top=(offset+zoom*graph.at(dest).pos).toPoint();
                    const int above=top.y()-h-8,below=top.y()+qRound(heightNode*zoom)+16;
                    if(above>=4 || below+h<=height()-4) {
                        badge.moveLeft(qBound(4,top.x()+(qRound(widthNode*zoom)-w)/2,width()-w-4));
                        badge.moveTop(above>=4?above:below);
                    }
                }
                p.setBrush(QColor("#12202c"));p.setPen(QPen(stroke,1.3));p.drawRoundedRect(badge,6,6);
                p.drawText(badge,Qt::AlignCenter,p.fontMetrics().elidedText(hint,Qt::ElideRight,w-10));
                p.restore();
            }
        }
        paintDrop(p);
        if (boxing) {
            p.setBrush(QColor(120,196,255,36));p.setPen(QPen(QColor("#91c8ff"),1,Qt::DashLine));
            p.drawRect(QRectF(world(press),world(last)).normalized());
        }
    }
    void resizeEvent(QResizeEvent *event) override {
        // A dock can change aspect ratio completely when moved to another edge.
        if (manualView && !eventTools && event->oldSize().isValid()) {
            offset+=rect().center()-QRect(QPoint(),event->oldSize()).center();
            positionEdit();
        } else frame();
    }
    void wheelEvent(QWheelEvent *e) override {
        manualView=true;
        const auto anchor=world(e->position());
        zoom=std::clamp(zoom*std::pow(1.15,e->angleDelta().y()/120.),minimumZoom,2.5);
        offset=e->position()-anchor*zoom;
        positionEdit();
        update();
    }
  public:
    void editNode(int i) {
        if(i<0 || i>=graph.size())return;
        if(editCode && graph[i].op=="code")editCode(i);
        else if(graph[i].takesValue())editValue(i);else pickOperation(i);
    }
    void connectNode(int i,bool fromRibbon=false) {
        if(chain){chain->add(i);return;}
        if(i<0 || i>=graph.size() || eventTools)return;
        if(extendsOutcome(i)){appendAction(i,{});return;}
        if(fromRibbon)last=rect().center();
        // An action has no output. Branch from its source or fill a missing input.
        const bool branch=graph[i].type>=Action && graph[i].input>=0;
        wire=branch?graph[i].input:i;
        fromInput=graph[wire].type>=Action;
        extendWire(true,branch);
    }
    void arrangeSelection() {
        if(eventTools || selected.size()<2)return;
        finishEdit();
        auto indices=selected.values();
        std::sort(indices.begin(),indices.end());
        QPointF anchor=graph[indices.first()].pos;
        auto next=graph;
        for(int i:indices) {
            anchor.setX(qMin(anchor.x(),graph[i].pos.x()));
            anchor.setY(qMin(anchor.y(),graph[i].pos.y()));
        }
        // Keep rule order and links. Place branches on the next free row,
        // leaving unselected nodes exactly where the author put them.
        QSet<int> placed;
        for(int i:indices) {
            int parent=graph[i].input;
            QPointF pos=placed.contains(parent)?next[parent].pos+QPointF(222,0):anchor;
            auto occupied=[&] {
                for(int j=0;j<next.size();++j) {
                    if(selected.contains(j) && !placed.contains(j))continue;
                    auto delta=next[j].pos-pos;
                    if(qAbs(delta.x())<widthNode+14 && qAbs(delta.y())<heightNode+14)return true;
                }
                return false;
            };
            while(occupied())pos.ry()+=120;
            next[i].pos=pos;
            placed.insert(i);
        }
        checkpoint();graph=std::move(next);refresh();frame();
        if(chain)chain->moved();
    }
    void duplicateNodes() {
        if(chain)return;
        if (selected.isEmpty()) return;
        checkpoint();
        selected=studio_nodes::duplicateNodes(graph,selected);
        if(!visibleNodes.isEmpty())visibleNodes.unite(selected);
        refresh();
        frame();
    }
  private:
    void addAt(Type type,QPointF point) {
        clearNodeMenu(picker);
        const auto pos=freePosition(world(point)-QPointF(widthNode/2,heightNode/2));
        for (const auto &op:catalog.operations(type))
            picker->addAction(caption(op),this,[=]{addNode(type,op,pos,-1);})->setToolTip(studio_hints::operation(op));
        if(type==Trigger && catalog.kind==GameKind::Room && configureTrigger)
            for(const auto &d:prop_trigger::catalog())
                picker->addAction("Object · "+d.group+" · "+d.label,this,[=]{configureTrigger({d.key,-1,-1,pos},{});});
        showNodePicker(picker,mapToGlobal(point.toPoint()),"Find nodes");
    }
    void addRuleAt(QPointF point) {
        auto rule=starterRule();
        auto box=bounds(rule);
        box.moveCenter(world(point));
        for (const auto &n:graph)
            if (box.adjusted(-14,-14,14,14).intersects(QRectF(n.pos,QSizeF(widthNode,heightNode)))) {
                append(rule);
                return;
            }
        append(rule,{},box.center());
        if (!rect().contains(QRectF(offset+box.topLeft()*zoom,box.size()*zoom).toAlignedRect())) frame();
    }
    void openPie(int i,QPointF point) {
        if(chain){chain->menu(i,mapToGlobal(point.toPoint()));return;}
        if (wiring || panning || moving || boxing) return;
        last=point;
        if (i<0) selected.clear();
        else if (!selected.contains(i)) selected={i};
        refresh();
        using C=PieCommand;
        QMenu commands;
        QHash<C,QAction *> actions;
        actions[C::FrameAll]=commands.addAction("Frame All",this,&Canvas::frameAll);
        actions[C::FrameAll]->setEnabled(!graph.isEmpty());
        if (i>=0) {
            actions[C::Edit]=commands.addAction("Edit",this,[this,i]{editNode(i);});
            auto *remove=commands.addAction("Delete",this,&Canvas::erase);
            actions[C::Delete]=remove;
            if(eventTools) {
                bool removable=false;
                for(int index:selected) {
                    const auto &n=graph[index];
                    if(n.type==Trigger) {remove->setText("Clear event");removable=true;break;}
                    if(n.op!="always" && n.op!="empty")removable=true;
                }
                remove->setEnabled(removable);
                if(!removable)remove->setStatusTip("This placeholder has no condition or action to remove.");
            }
        }
        if (!eventTools && i>=0) {
            actions[C::Frame]=commands.addAction("Frame",this,[this,i]{focusNode(i);});
            actions[C::Duplicate]=commands.addAction("Duplicate",this,&Canvas::duplicateNodes);
            actions[C::AddConnected]=commands.addAction(extendsOutcome(i)?"Add Action":"Add Connected",this,
                [this,i,id=graph[i].id]{if(i<graph.size() && graph[i].id==id)connectNode(i);});
        } else if (!eventTools) {
            actions[C::AddRule]=commands.addAction("Add Rule",this,[this,point]{addRuleAt(point);});
            actions[C::Trigger]=commands.addAction("Trigger",this,[this,point]{addAt(Trigger,point);});
            actions[C::Condition]=commands.addAction("Condition",this,[this,point]{addAt(Condition,point);});
            actions[C::Action]=commands.addAction("Action",this,[this,point]{addAt(Action,point);});
        }
        const auto global=mapToGlobal(point.toPoint());
        if (addPieCommands) addPieCommands(commands,actions,global,i);
        const auto context=eventTools ? PieContext::ObjectNode : i<0 ? PieContext::Graph : PieContext::SceneNode;
        showPieMenu(this,global,context,actions);
    }
    void keyboardPie() {
        int i=selected.isEmpty() ? -1 : *std::min_element(selected.begin(),selected.end());
        openPie(i,i<0 ? QPointF(rect().center()) : offset+(graph[i].pos+QPointF(widthNode/2,15))*zoom);
    }
    void contextMenuEvent(QContextMenuEvent *e) override {
        if (e->reason()==QContextMenuEvent::Keyboard) keyboardPie();
        e->accept();
    }
    void mousePressEvent(QMouseEvent *e) override {
        setFocus();
        pressedNode=false;
        press=last=e->position();
        if(minimap && mapArea.contains(press) && e->button()==Qt::LeftButton) {
            manualView=true;
            offset=rect().center()-mapTransform.inverted().map(press)*zoom;
            positionEdit();update();return;
        }
        auto pt=world(press);
        if (e->button()==Qt::MiddleButton) {panning=true;setCursor(Qt::ClosedHandCursor);return;}
        if (miniature() && e->button()==Qt::LeftButton && hit(pt)>=0) {
            openBranch(hit(pt));
            return;
        }
        const int value=valuePort(pt);
        if(value>=0 && !wiring && valueWire<0) {
            if(e->button()==Qt::LeftButton) {
                if(graph[value].value.isEmpty()) {report("Set a value before dragging it.");return;}
                valueWire=value;targets=WireOptions(graph,value,catalog);
                report("Drag this "+valueType(graph[value].op)+" value to a matching diamond or empty space. Esc cancels.");
                update();return;
            }
            if(e->button()==Qt::RightButton && !graph[value].sharedValue.isNull()) {
                checkpoint();shareValue(graph,value,-1);selected={value};refresh();
                report("Made this input unique.");return;
            }
        }
        const int in=port(pt,true),out=port(pt,false);
        if (e->button()==Qt::RightButton) {
            if (wiring || valueWire>=0) {refresh();return;}
            if(chain && (in>=0 || out>=0)){chain->menu(in>=0?in:out,mapToGlobal(last.toPoint()));return;}
            if (in<0 && out<0) {openPie(hit(pt),last);return;}
            if (eventTools) {
                if (in>=0) eventTools->menu(in,mapToGlobal(last.toPoint()));
                return;
            }
            if (in>=0 && graph[in].input>=0) {
                checkpoint();graph[in].input=-1;refresh();
            }
            return;
        }
        if (e->button()!=Qt::LeftButton) return;
        if (in>=0 || out>=0) {
            wiring=true;
            fromInput=in>=0;
            wire=fromInput ? in : out;
            if(!chain && !eventTools)targets=WireOptions(graph,wire,catalog);
            if (eventTools) report("Drop on empty space to add an action. Esc cancels.");
            else report("Drop on a highlighted node or empty space to add one. Esc cancels.");
            update();return;
        }
        const int index=hit(pt);
        if(index>=0 && toggleBreakpoint && (chain || graph[index].type==Action) &&
           QRectF(93,1,71,26).contains(pt-graph[index].pos)) {
            int row=chain?index+1:0;
            if(!chain)for(int j=0;j<=index;++j)if(graph[j].type==Action)++row;
            toggleBreakpoint(row==breakpoint ? 0 : row);
            return;
        }
        if (index<0) {
            bool add=false;
            const int target=shortcutAt(pt,add);
            if(target>=0 && e->modifiers()==Qt::NoModifier) {
                if(add)appendAction(target,{});else editCode(target);
                return;
            }
            selected.clear();
            const auto frames=groupFrames();
            for (auto it=frames.cbegin();it!=frames.cend();++it) {
                if (!QRectF(it->topLeft(),QSizeF(it->width(),34)).contains(pt)) continue;
                for (int i=0;i<graph.size();++i)
                    if (shown(i) && graph[i].group==it.key()) selected.insert(i);
                break;
            }
            boxing=selected.isEmpty();
        } else if (e->modifiers() & (Qt::ShiftModifier|Qt::ControlModifier)) {
            if (selected.contains(index)) selected.remove(index);
            else selected.insert(index);
        } else if (!selected.contains(index)) selected={index};
        pressedNode=!selected.isEmpty();
        if(pressedNode) {
            dragAnchor=selected.contains(index)?index:*std::min_element(selected.begin(),selected.end());
            anchorStart=graph[dragAnchor].pos;
        }
        refresh();
    }
    void mouseMoveEvent(QMouseEvent *e) override {
        auto delta=e->position()-last;
        last=e->position();
        if (panning) {manualView=true;offset+=delta;}
        else if (pressedNode && (e->buttons() & Qt::LeftButton) && !selected.isEmpty()) {
            if (!moving) {
                if ((last-press).manhattanLength()<QApplication::startDragDistance()) return;
                checkpoint();
                delta=last-press;
                moving=true;
                setCursor(Qt::ClosedHandCursor);
            }
            // Measure from the press, so sub-grid mouse movements accumulate.
            const auto target=gridPoint(anchorStart+(last-press)/zoom,snapStep);
            const auto translation=target-graph[dragAnchor].pos;
            for (int i:selected) graph[i].pos+=translation;
        } else if (!wiring && valueWire<0 && !boxing) {
            const auto pt=world(last);
            const int i=hit(pt);
            bool add=false;
            const bool field=i<0 ? shortcutAt(pt,add)>=0 : (operationBox(i).contains(pt-graph[i].pos) ||
                (hasField(i) && valueBox.contains(pt-graph[i].pos)));
            setCursor(miniature() && i>=0 ? Qt::PointingHandCursor : valuePort(pt)>=0 || port(pt,true)>=0 || port(pt,false)>=0 ? Qt::CrossCursor :
                      field ? Qt::PointingHandCursor : i>=0 ? Qt::OpenHandCursor : Qt::ArrowCursor);
        }
        update();
    }
    void leaveEvent(QEvent *) override { update(); }
    void mouseDoubleClickEvent(QMouseEvent *e) override {
        const auto point=world(e->position());
        const int i=hit(point);
        if (e->button()==Qt::LeftButton && i>=0 && point.y()-graph[i].pos.y()<=28) {
            selected={i};
            refresh();
            if(openDefinition && openDefinition(i))return;
            focusNode(i);
        } else QWidget::mouseDoubleClickEvent(e);
    }
    void mouseReleaseEvent(QMouseEvent *e) override {
        last=e->position();
        if (panning) {panning=false;unsetCursor();return;}
        if (e->button()!=Qt::LeftButton) return;
        if(valueWire>=0) {finishValueWire();return;}
        if (wiring) {finishWire();return;}
        if (boxing) {
            const auto box=QRectF(world(press),world(last)).normalized();
            for (int i=0;i<graph.size();++i)
                if (shown(i) && box.intersects(QRectF(graph[i].pos,QSizeF(widthNode,heightNode)))) selected.insert(i);
            boxing=false;
            refresh();
        }
        else if (pressedNode && !moving && !(e->modifiers() & (Qt::ShiftModifier|Qt::ControlModifier))) {
            const int i=hit(world(last));
            if (i>=0 && selected.contains(i) && hit(world(press))==i) {
                if (current()!=i) {selected={i};refresh();}
                const auto &n=graph[i];
                const auto pt=world(last)-n.pos;
                if (operationBox(i).contains(pt)) pickOperation(i);
                else if (hasField(i) && valueBox.contains(pt)) editValue(i);
            }
        }
        if (moving) {moving=false;unsetCursor();refresh();if(chain)chain->moved();}
        pressedNode=false;
        update();
    }
    bool event(QEvent *event) override {
        if(event->type()==QEvent::ToolTip) {
            auto *help=static_cast<QHelpEvent*>(event);
            const auto pt=world(help->pos());
            const int value=valuePort(pt);
            if(value>=0) return studio_hints::show(this,help,valueType(graph[value].op)+" value",
                "Drag to a matching diamond or empty space to choose a connection. Editing a shared value changes both. Right-click to make this input unique.");
            const int in=port(pt,true),out=port(pt,false);
            const int i=in>=0?in:out>=0?out:hit(pt);
            if(generatorGraph)return studio_hints::show(this,help,i<0?"Generator nodes":graph[i].op,
                "Drag headers to arrange. Select to edit, click a socket to add a child or drag a wire to change parent. Right-click or Shift+F10 for commands.");
            if(chain)return studio_hints::show(this,help,i<0?"Action nodes":graph[i].op,
                (i<0?QString():graph[i].value+"\n")+"Drag headers to arrange. Click a field to edit or a socket to add a step. Drag a wire to reorder compatible steps. Right-click or Shift+F10 for commands.");
            bool add=false;
            if(i<0 && shortcutAt(pt,add)>=0)
                return studio_hints::show(this,help,add?"Add Action":"Edit Code",
                    add?"Search actions for this outcome. Shift+Enter extends the selection.":
                        "Open the rule, its code and available variables and functions.");
            if(i<0) return studio_hints::show(this,help,eventTools?"Object Nodes":"Scene rules",
                eventTools?"Right-click or press Shift+F10 to add a trigger or action.":"Use Add Node to create a rule. Drag a connection to empty space for compatible nodes.");
            const auto &n=graph[i];
            QString detail=studio_hints::operation(n.op);
            if(in>=0) detail=eventTools?"Right-click this input for object event options.":"Input · Drag from a compatible output to connect this node. Right-click to disconnect.";
            else if(out>=0) detail=eventTools?"Click or drag this output to add another action.":
                "Output · Drag to another node or drop on empty space to add a compatible step.";
            else if(miniature())detail+="\nClick to focus this node.";
            else if(toggleBreakpoint && (chain || n.type==Action) && QRectF(93,1,71,26).contains(pt-n.pos))
                detail="Click to set or clear a breakpoint on this rule for Debug Scene.";
            else if(outcome(i) && valueBox.contains(pt-n.pos))detail="Choose an action for this outcome.";
            else if(n.takesValue() && valueBox.contains(pt-n.pos)) {
                if(!n.value.isEmpty())detail+="\nCurrent value · "+(propName && propReference(n.op)?propName(n.value):displayValue(n)).left(150);
                detail+=!eventTools && namedValue(n.op) ? "\nClick to choose by name." : "\nClick to edit this value.";
            } else if(operationBox(i).contains(pt-n.pos))detail+="\nClick to change the operation.";
            if((n.op=="call" || n.op=="invoke") && in<0 && out<0 && !detail.contains("breakpoint"))
                detail+="\nDouble-click the left side of the header to open this subgraph.";
            if(editCode)detail+="\nRight-click → Edit Code for this node or its level definition.";
            if(!n.note.isEmpty())detail+="\nNote · "+n.note;
            if(n.type==Else)detail.prepend("Runs if the condition fails. ");
            return studio_hints::show(this,help,titles.at(n.type)+" · "+caption(n.op),detail);
        }
        if (event->type()==QEvent::ShortcutOverride) {
            auto *key=static_cast<QKeyEvent*>(event);
            if (((wiring || valueWire>=0) && key->key()==Qt::Key_Escape) ||
                (key->matches(QKeySequence::Undo) && !undo.isEmpty()) ||
                (key->matches(QKeySequence::Redo) && !redo.isEmpty()) ||
                key->matches(QKeySequence::Delete) || key->matches(QKeySequence::SelectAll)) {
                event->accept();
                return true;
            }
        }
        return QWidget::event(event);
    }
    void keyPressEvent(QKeyEvent *e) override {
        if (e->key()==Qt::Key_Menu || (e->key()==Qt::Key_F10 && e->modifiers().testFlag(Qt::ShiftModifier))) {
            if (!e->isAutoRepeat()) keyboardPie();
            return;
        }
        if ((wiring || valueWire>=0) && e->key()==Qt::Key_Escape) {refresh();return;}
        if(chain && (e->key()==Qt::Key_Return || e->key()==Qt::Key_Enter)){chain->edit(current());return;}
        if(chain && (e->matches(QKeySequence::Undo) || e->matches(QKeySequence::Redo))){e->ignore();return;}
        if (e->matches(QKeySequence::Undo)) {history(true);return;}
        if (e->matches(QKeySequence::Redo)) {history(false);return;}
        if (e->matches(QKeySequence::SelectAll)) {
            for (int i=0;i<graph.size();++i) if (shown(i)) selected.insert(i);
            refresh();
        } else if (e->matches(QKeySequence::Delete) || (e->key()==Qt::Key_X && !e->modifiers())) erase();
        else if (e->key()==Qt::Key_F) focusNode(current());
        else if (e->key()==Qt::Key_Home) frameAll();
        else QWidget::keyPressEvent(e);
    }
};
} // namespace studio_nodes
