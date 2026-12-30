#pragma once
#include "property_rules.hpp"
#include "prop_trigger_editor.hpp"
#include <QClipboard>
#include <QScrollBar>
#include <QSignalBlocker>
#include <QTimer>
#include <QMimeData>
#include <QAbstractItemView>

// The editor owns the document and all undo commands. These controls are
// projections of that document, including the actual rules used by the game.
class ObjectInspector final : public QWidget {
    using Run=std::function<void()>;
    using Mark=studio_icons::Mark;
    struct Section {
        QToolButton *heading;
        QWidget *body;
        QVBoxLayout *box;
        QString terms;
        bool expanded;
        bool available=true;
    };
    Editor &e;
    QVBoxLayout *layout;
    QLineEdit *search,*name;
    QLabel *image,*kind,*notice,*live;
    QPushButton *add;
    QMenu *components;
    QHash<QString,QPushButton*> effects;
    logic::Graph graph;
    QJsonArray graphRows,graphLayout;
    QStringList sharedSounds(int index) const;
    void setupMenus();
    void contextMenu(QWidget *w,std::function<void(QMenu*)> populate);
    void removalMenu(QMenu *menu,QStringList keys={});
    void ruleMenu(QMenu *menu,const QStringList &ops={},const QString &event={});
    void openRule(int index);
    void editBinding(const QStringList &ops);
    void referenceMenu(QComboBox *box,bool asset);
    void clearComponent(const QString &key) {
        if(!current() || !freeProp())return;
        message(e.removeComponent(e.selected,key,false));schedule();
    }
    QList<Section*> sections;
    QList<Run> bindings;
    QTimer pending;
    bool loading=false, overview=false;
    QUuid bound;
    QString previewKey;
    properties::Bounds bounds;
    Section *transform,*identity,*appearance,*interaction,*collision,*behaviour,*movement,*animation,*audio,*prefab,*performance,*debug;
    bool valid() const { return e.selected>=0 && e.selected<e.scene.objects.size(); }
    const Object &object() const {return e.scene.objects.at(e.selected);}
    bool single() const {return valid() && e.selection.size()==1;}
    bool freeProp() const {return single() && !object().placement && !object().terrain && !(e.scene.arena && object().asset=="humanoid");}
    bool room() const {return freeProp() && !e.scene.arena;}
    bool current() const {return !loading && valid() && object().id==bound;}
    static QLabel *text(QString s={}) {
        auto *l=new QLabel;
        l->setWordWrap(true);
        l->setTextFormat(Qt::PlainText);
        l->setText(s);
        l->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
        return l;
    }
    void message(const QString &s) {
        notice->setText(s);
        notice->setVisible(!s.isEmpty());
        if(!s.isEmpty()) e.statusBar()->showMessage(s,7000);
    }
    void scrollToTop() {
        for(auto *w=parentWidget();w;w=w->parentWidget())
            if(auto *scroll=qobject_cast<QScrollArea*>(w)) {scroll->verticalScrollBar()->setValue(0);break;}
    }
    void filter() {
        const auto term=search->text().trimmed();
        for(auto *s:sections) {
            bool match=(s->heading->text()+" "+s->terms).contains(term,Qt::CaseInsensitive);
            if(s->available && !match) {
                for(auto *b:s->body->findChildren<QAbstractButton*>())
                    if(!b->isHidden() && b->text().contains(term,Qt::CaseInsensitive)) {match=true;break;}
                if(!match)for(auto *l:s->body->findChildren<QLabel*>())
                    if(!l->isHidden() && l->text().contains(term,Qt::CaseInsensitive)) {match=true;break;}
            }
            const bool show=s->available && match;
            s->heading->setVisible(show);
            const bool open=show && (s->heading->isChecked() || !term.isEmpty());
            s->heading->setArrowType(open ? Qt::DownArrow : Qt::RightArrow);
            s->body->setVisible(open);
        }
    }
    // The pie shows a compact overview without changing the saved section choices.
    void setOverview(bool on) {
        if(!on && !overview) return;
        overview=on;
        for(auto *s:sections) {
            const QSignalBlocker block(s->heading);
            s->heading->setChecked(on ? (e.selected==-1 && s==transform) : s->expanded);
        }
        filter();
    }
    Section *section(QString title,QString terms,bool expanded=false) {
        auto *h=new QToolButton;
        h->setObjectName("PropertySection");
        h->setText(title);
        h->setAccessibleName(title);
        h->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        h->setCheckable(true);
        h->setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Fixed);
        h->setCursor(Qt::PointingHandCursor);
        h->setChecked(QSettings("PicoGameEngine","SceneStudio").value("properties/"+title,expanded).toBool());
        auto *body=new QWidget;
        auto *box=new QVBoxLayout(body);
        box->setContentsMargins(5,4,5,6);
        box->setSpacing(5);
        auto *s=new Section{h,body,box,terms,h->isChecked()};
        sections<<s;
        layout->addWidget(h);
        layout->addWidget(body);
        connect(h,&QToolButton::toggled,this,[this,title,s](bool on){
            s->expanded=on;
            QSettings("PicoGameEngine","SceneStudio").setValue("properties/"+title,on);
            filter();
        });
        return s;
    }
    void reveal(Section *s) {
        search->clear();
        s->heading->setChecked(true);
        QTimer::singleShot(20,this,[this,s,id=bound,rev=e.revision]{
            if(e.revision!=rev || id!=bound || !current() || !isVisible())return;
            for(auto *w=parentWidget();w;w=w->parentWidget())
                if(auto *scroll=qobject_cast<QScrollArea*>(w)) {
                    scroll->verticalScrollBar()->setValue(s->heading->mapTo(this,QPoint()).y());break;
                }
        });
    }
    QPushButton *button(QBoxLayout *box,QString title,Run run) {
        auto *b=new QPushButton(title);
        box->addWidget(b);
        connect(b,&QPushButton::clicked,this,[this,run]{if(!loading) run();});
        return b;
    }
    QHBoxLayout *row(Section *s) {
        auto *r=new QHBoxLayout;
        r->setSpacing(4);s->box->addLayout(r);return r;
    }
    void field(Section *s,QString label,QWidget *w,QString id) {
        auto *r=row(s);
        auto *l=new QLabel(label);
        l->setMinimumWidth(75);
        l->setBuddy(w);
        w->setAccessibleName(label);w->setObjectName("Property"+id);
        r->addWidget(l);r->addWidget(w,1);
        s->terms+=" "+label;
    }
    QLineEdit *line(Section *s,QString label,QString id,std::function<void(QString)> write) {
        auto *w=new QLineEdit;w->setMaxLength(100);
        field(s,label,w,id);
        connect(w,&QLineEdit::editingFinished,this,[this,w,write]{
            if(!current() || !w->isModified()) return;
            w->setModified(false);write(w->text().trimmed());
        });
        return w;
    }
    QComboBox *combo(Section *s,QString label,QString id,std::function<void(QString)> write) {
        auto *w=new QComboBox;
        w->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        w->setMinimumContentsLength(4);
        field(s,label,w,id);
        connect(w,&QComboBox::activated,this,[this,w,write](int){if(current()) write(w->currentData().toString());});
        return w;
    }
    QCheckBox *check(Section *s,QString label,QString id,std::function<void(bool)> write) {
        auto *w=new QCheckBox(label);
        w->setObjectName("Property"+id);s->terms+=" "+label;
        s->box->addWidget(w);
        connect(w,&QCheckBox::clicked,this,[this,write](bool on){if(current())write(on);});
        return w;
    }
    void refresh() {
        if(loading || (!isVisible() && !e.layoutView->inspectorBox)) return;
        QScopedValueRollback<bool> lock(loading,true);
        const auto id=valid()?object().id:QUuid();
        const bool changed=id!=bound;
        bound=id;
        if(changed) {
            message({});
            setOverview(false);
            scrollToTop();
        }
        identity->available=valid();
        transform->available=e.selected!=-2;
        appearance->available=single() && !object().placement && !object().terrain;
        interaction->available=audio->available=prefab->available=freeProp();
        movement->available=collision->available=room();
        behaviour->available=freeProp() || (single() && e.scene.arena);
        performance->available=debug->available=single();
        animation->available=room() || appearance->available;
        add->setVisible(freeProp());
        name->setReadOnly(!single());
        image->setVisible(single());
        if(single()) {
            const auto &o=object();
            const auto a=e.library.constFind(o.asset);
            if(a==e.library.cend()) return;
            if(previewKey!=o.asset || changed) {
                previewKey=o.asset;
                const auto thumb=AssetList::render(*a);
                image->setPixmap(thumb.isNull()?studio_icons::glyph(Mark::Terrain).pixmap(32,32):
                    QPixmap::fromImage(thumb).scaled(50,50,Qt::KeepAspectRatio,Qt::SmoothTransformation));
            }
            if(changed || !name->isModified()) name->setText(o.instanceName);
            name->setPlaceholderText(a->name);
            kind->setText((o.terrain ? "Terrain" : o.placement ? "Grid" : e.scene.arena && o.asset=="humanoid" ?
                "Rival" : a->billboard.isEmpty() ? "Mesh" : "Billboard")+QString("  ·  ")+a->name+"  #"+QString::number(e.selected+1));
            bounds=properties::bounds(o,*a);
        } else {
            name->setText(valid()?QString("%1 objects").arg(e.selection.size()):e.selected==-1?"Player start":"No selection");
            kind->setText(valid()?"Shared labels and group position":e.selected==-1?"Position, eye height and heading":"Select an object in the scene.");
        }
        if(room() && (graphRows!=e.scene.rules || graphLayout!=e.scene.nodeLayout)) {
            graphRows=e.scene.rules;graphLayout=e.scene.nodeLayout;
            graph=logic::sceneGraph(graphLayout,graphRows,GameKind::Room);
        }
        for(const auto &sync:std::as_const(bindings)) sync();
        filter();
    }
    void editEvent(std::function<void(ObjectEvent &)> mutate,bool rename=false) {
        if(!current() || !freeProp()) return;
        schedule();
        if(e.nodeEditor->pending() || e.nodeEditor->cuts->pending()) {message("Finish pending node or cutscene edits first.");return;}
        ObjectEvent ev=object().event;
        mutate(ev);
        if(ev.trigger.isEmpty()) ev={};
        else if(ev.id.isEmpty()) ev.id=QUuid::createUuid().toString(QUuid::WithoutBraces);
        if(ev.json()==object().event.json()) return;
        Scene draft=e.scene;
        draft.objects[e.selected].event=ev;
        auto error=draft.checkTargets();
        if(!error.isEmpty()) {message(error);return;}
        message({});
        e.changeObjectEvent(e.selected,ev,false,rename);
    }
    properties::Binding rule(const QStringList &ops,const QString &when="start") const {
        return properties::binding(e.scene.rules,properties::key(object()),ops,when);
    }
    bool writeRule(QStringList ops,QString op,QString arg={},QString when="start") {
        if(!current() || !room()) return false;
        schedule();
        const auto id=properties::key(object());
        if(e.nodeEditor->pending() || e.nodeEditor->cuts->pending()) {
            message("Finish pending node or cutscene edits first.");return false;
        }
        const auto old=rule(ops,when);
        if(when=="start") arg=id+(arg.isEmpty()?QString():"|"+arg);
        QJsonArray rows,nodes;
        auto error=properties::patch(e.scene,old,op.isEmpty()?QJsonArray{}:QJsonArray{when,"always","",op,arg},rows,nodes);
        if(error.isEmpty() && e.nodeEditor->checkLinkedAudio)error=e.nodeEditor->checkLinkedAudio(nodes);
        message(error);
        if(!error.isEmpty()) return false;
        if(rows!=e.scene.rules) {
            e.commitGameplay(rows,nodes,e.scene.arena);
            e.nodeEditor->sync();
            e.playView()->updateRules();
        }
        return true;
    }
    void setupTransform(QWidget *existing);
    void setupIdentity();
    void setupInteraction();
    void addTrigger(QString key={}) {
        if(!current() || !room())return;
        if(e.nodeEditor->pending() || e.nodeEditor->cuts->pending()) {
            message("Apply or revert pending edits before adding a trigger.");return;
        }
        e.nodeEditor->sync();
        e.openNodes();
        e.nodeEditor->addObjectTrigger(bound,key);
    }
    void triggerEntries(QMenu *menu,bool remove);
    void setupCollision();
    void setupLogic();
    void setupMedia();
    void setupDetails();
    void updateRuntime();
public:
    void resetTarget() {
        pending.stop();
        bound={};
        previewKey.clear();
        graph=logic::Graph{};
        graphRows={};
        graphLayout={};
        name->setModified(false);
    }
    void setPlayerStart(const Scene &draft) {
        const auto issue=e.updateStart(draft,false);
        if(!issue.isEmpty())e.showSelection(-1);
        message(issue);
    }
    void openFromPie() {
        e.inspectorPanel->open();
        refresh();
        search->clear();
        setOverview(true);
        scrollToTop();
    }
    void hideEvent(QHideEvent *event) override {
        setOverview(false);
        QWidget::hideEvent(event);
    }
    void showEvent(QShowEvent *event) override {
        QWidget::showEvent(event);schedule();
    }
    bool linkScale=false;
    void schedule() {pending.start(e.gestureView?70:0);}
    ~ObjectInspector() override {qDeleteAll(sections);}
    ObjectInspector(Editor &editor,QWidget *existing):e(editor) {
        setObjectName("ObjectProperties");
        setMinimumWidth(208);
        setStyleSheet(R"(
            QToolButton#PropertySection {text-align:left; font-weight:600; padding:5px 6px; border-radius:3px;}
            QToolButton#PropertySection:checked:enabled {background:palette(highlight); color:palette(highlighted-text);}
            QLineEdit#InstanceName {font-size:14px; font-weight:600;}
            QLabel#PropertyNotice {color:palette(highlight);}
        )");
        layout=new QVBoxLayout(this);
        layout->setContentsMargins(6,5,6,6);layout->setSpacing(4);
        auto *header=new QHBoxLayout;
        layout->addLayout(header);image=new QLabel;image->setFixedSize(52,52);image->setAlignment(Qt::AlignCenter);
        header->addWidget(image);auto *labels=new QVBoxLayout;header->addLayout(labels,1);
        name=new QLineEdit;name->setObjectName("InstanceName");name->setAccessibleName("Object name");name->setMaxLength(80);
        kind=text();labels->addWidget(name);labels->addWidget(kind);
        search=new QLineEdit;search->setObjectName("PropertySearch");search->setPlaceholderText("Search properties…");
        search->setClearButtonEnabled(true);search->addAction(studio_icons::glyph(Mark::Search),QLineEdit::LeadingPosition);
        auto *bar=new QHBoxLayout;
        bar->setSpacing(4);layout->addLayout(bar);bar->addWidget(search,1);
        notice=text();notice->setObjectName("PropertyNotice");notice->hide();layout->addWidget(notice);
        components=new QMenu(this);
        setupTransform(existing);setupIdentity();setupInteraction();setupCollision();setupLogic();setupMedia();setupDetails();
        add=new QPushButton(studio_icons::glyph(Mark::Add),"Add");
        add->setAccessibleName("Add Component");add->setToolTip("Add Component");
        add->setMenu(components);
        auto *actions=new QHBoxLayout;
        layout->insertLayout(2,actions);
        actions->addWidget(add);
        auto *remove=new QPushButton("Remove");
        remove->setObjectName("RemoveComponent");remove->setAccessibleName("Remove Component");
        remove->setToolTip("Remove a component from this prop. The source asset stays available.");
        auto *menu=new QMenu(remove);remove->setMenu(menu);actions->addWidget(remove);
        connect(menu,&QMenu::aboutToShow,this,[this,menu]{menu->clear();removalMenu(menu);});
        bindings<<[this,remove]{remove->setVisible(freeProp());};
        setupMenus();
        layout->addStretch();
        connect(search,&QLineEdit::textChanged,this,[this]{
            filter();
            scrollToTop();
        });
        pending.setSingleShot(true);
        connect(&pending,&QTimer::timeout,this,[this]{refresh();});
        connect(&e.history,&QUndoStack::indexChanged,this,[this]{schedule();});
        auto *watch=new QTimer(this);
        connect(watch,&QTimer::timeout,this,[this]{if(isVisible() && live->isVisible()) updateRuntime();});
        watch->start(300);
    }
};

inline void ObjectInspector::setupTransform(QWidget *existing) {
    transform=section("Transform","position rotation scale X Y Z height reset ground align dimensions copy paste",true);
    transform->box->addWidget(existing);
    auto *link=check(transform,"Link scale axes","LinkScale",[this](bool on){linkScale=on;});
    auto *size=text();transform->box->addWidget(size);
    auto *position=row(transform);
    auto *ground=button(position,"Ground",[this]{
        if(current()) e.moveSelection(e.selected,object().position,e.scene.ground(object().position),false);
    });
    ground->setToolTip("Move the active origin to the terrain surface");
    auto *align=button(position,"Align",[this]{
        if(!current()) return;
        auto o=object();
        const auto rotation=QQuaternion::rotationTo({0,1,0},e.scene.normal(o.position));
        o.setOrientation(rotation*QQuaternion::fromAxisAndAngle(0,1,0,-o.angle));
        e.applyTransform(e.selected,o);
    });
    align->setToolTip("Align the active mesh to the ground normal");
    auto *clip=row(transform);
    auto *copy=button(clip,"Copy pose",[this]{
        if(!current()) return;
        const auto &o=object();
        auto *data=new QMimeData;
        data->setData("application/x-pico-pose",QJsonDocument(QJsonArray{o.position.x(),o.height,o.position.y(),
            o.rotationX,o.angle,o.rotationZ,o.scale[0],o.scale[1],o.scale[2]}).toJson(QJsonDocument::Compact));
        QApplication::clipboard()->setMimeData(data);
    });
    auto *paste=button(clip,"Paste pose",[this]{
        if(!current()) return;
        auto *data=QApplication::clipboard()->mimeData();
        if(!data || !data->hasFormat("application/x-pico-pose")) {message("Copy a pose first.");return;}
        const auto a=QJsonDocument::fromJson(data->data("application/x-pico-pose")).array();
        const QList<QDoubleSpinBox*> fields{e.x,e.y,e.z,e.rotationX,e.angle,e.rotationZ,e.scale[0],e.scale[1],e.scale[2]};
        if(a.size()!=fields.size()) return;
        for(int i=0;i<fields.size();++i)
            if(!a[i].isDouble() || a[i].toDouble()<fields[i]->minimum() || a[i].toDouble()>fields[i]->maximum() ||
               (!fields[i]->isEnabled() && a[i].toDouble()!=0)) {message("Pose is incompatible with this object.");return;}
        auto o=object();o.position={a[0].toDouble(),a[2].toDouble()};o.height=a[1].toDouble();
        o.rotationX=a[3].toDouble();o.angle=a[4].toDouble();o.rotationZ=a[5].toDouble();
        for(int i=0;i<3;++i)o.scale[i]=a[6+i].toDouble();
        message({});e.applyTransform(e.selected,o);
    });
    auto *group=button(transform->box,"Transform Group",[this]{e.groupTransform->trigger();});
    bindings<<[=]{
        const bool editable=valid() && !object().placement;
        link->setVisible(editable);link->setChecked(linkScale);
        group->setVisible(e.selection.size()>1);
        ground->setVisible(editable && !object().terrain);
        align->setVisible(editable && e.rotationX->isEnabled() && !object().terrain);
        copy->setVisible(editable);paste->setVisible(editable);
        size->setVisible(single() && bounds.valid);
        auto d=bounds.size();
        size->setText(QString("Size   %1 × %2 × %3").arg(d.x(),0,'f',2).arg(d.y(),0,'f',2).arg(d.z(),0,'f',2));
    };
    for(auto *w:{e.x,e.y,e.z,e.rotationX,e.angle,e.rotationZ,e.scale[0],e.scale[1],e.scale[2]}) {
        w->setContextMenuPolicy(Qt::CustomContextMenu);
        auto menu=[this,w](QPoint p){
            QMenu m;
            const bool scale=w==e.scale[0] || w==e.scale[1] || w==e.scale[2];
            m.addAction("Copy value",[w]{QApplication::clipboard()->setText(QString::number(w->value()));});
            bool ok=false;
            const auto value=QApplication::clipboard()->text().toDouble(&ok);
            m.addAction("Paste value",[w,value]{w->setValue(value);})
                ->setEnabled(ok && value>=w->minimum() && value<=w->maximum());
            m.addAction("Reset value",[this,w,scale]{w->setValue(scale?1:w==e.y && e.selected==-1?1.4:0);});
            m.exec(w->mapToGlobal(p));
        };
        connect(w,&QWidget::customContextMenuRequested,this,menu);
        for(auto key:{QKeySequence(Qt::Key_Menu),QKeySequence(Qt::SHIFT|Qt::Key_F10)}) {
            auto *shortcut=new QShortcut(key,w);
            shortcut->setContext(Qt::WidgetWithChildrenShortcut);
            connect(shortcut,&QShortcut::activated,w,[w,menu]{menu(w->rect().center());});
        }
    }
}
inline void ObjectInspector::setupIdentity() {
    identity=section("Identity","tags layer name ID hide lock visibility isolate");
    auto write=[this](QString Object::*member,QString value){
        if(!current() || (member==&Object::instanceName && !single())) return;
        bool changed=false;
        for(int i:e.selection) changed|=e.scene.objects.at(i).*member!=value;
        if(!changed) return;
        e.beforeEdit("edit object labels");
        for(int i:e.selection) e.scene.objects[i].*member=value;
        e.refreshList(e.selection);
    };
    connect(name,&QLineEdit::editingFinished,this,[this,write]{
        if(name->isModified()) {name->setModified(false);write(&Object::instanceName,name->text().trimmed());}
    });
    auto *tags=line(identity,"Tags","Tags",[write](QString s){write(&Object::tags,s);});
    auto *layer=line(identity,"Layer","Layer",[write](QString s){write(&Object::layer,s);});
    auto *tools=row(identity);
    button(tools,"Hide",[this]{e.setVisibility(Editor::Visibility::Hide);});
    button(tools,"Lock",[this]{e.setVisibility(Editor::Visibility::Lock);});
    button(tools,"Solo",[this]{e.setVisibility(Editor::Visibility::Isolate);});
    auto *id=button(identity->box,"Copy object ID",[this]{if(current())QApplication::clipboard()->setText(properties::key(object()));});
    identity->box->addWidget(text("Labels, hiding and locking affect the editor only."));
    bindings<<[=]{
        if(!valid()) return;
        auto common=[this](QLineEdit *w,QString Object::*member){
            auto v=object().*member;
            bool mixed=false;
            for(int i:e.selection) mixed|=e.scene.objects.at(i).*member!=v;
            w->setText(mixed?QString():v);w->setPlaceholderText(mixed?"Mixed":w->accessibleName()=="Tags"?"Comma separated":"Default");
        };
        common(tags,&Object::tags);common(layer,&Object::layer);
        id->setVisible(single() && !object().placement && !object().terrain);
        id->setToolTip(properties::key(object()));
    };
    appearance=section("Appearance","model asset source library replace instances visible enabled startup");
    auto *replace=combo(appearance,"Asset","Asset",[this](QString asset){
        if(!freeProp() || asset==object().asset)return;
        auto next=object();
        const auto issue=e.assetIssue(next,asset);
        message(issue);
        if(!issue.isEmpty()) {schedule();return;}
        next.asset=asset;
        e.commitObject(e.selected,next,false,false);
    });
    referenceMenu(replace,true);
    auto *edit=row(appearance);
    button(edit,"Edit asset",[this]{e.toolsForRibbon.editAsset->trigger();});
    button(edit,"Locate",[this]{if(current()){e.assetBrowser->findAsset(object().asset);e.openLibrary();}});
    button(appearance->box,"Select all instances",[this]{
        if(!current())return;
        QSet<int> hits;
        for(int i=0;i<e.scene.objects.size();++i)
            if(e.scene.objects[i].asset==object().asset && e.scene.objects[i].selectable()) hits.insert(i);
        e.changeSelection(hits,SelectOperation::Replace);
    });
    bindings<<[=]{
        if(!appearance->available) return;
        replace->clear();
        QHash<QString,int> names;
        for(const auto &a:std::as_const(e.library))++names[a.name];
        for(auto it=e.library.cbegin();it!=e.library.cend();++it) {
            if(it.key()=="terrain" || it->terrain || e.assets->removed.contains(it.key()) || (e.scene.arena && it.key()=="humanoid" && object().asset!="humanoid"))continue;
            replace->addItem(names[it->name]>1?it->name+" · "+it.key():it->name,it.key());
        }
        replace->setCurrentIndex(replace->findData(object().asset));replace->setEnabled(freeProp());
    };
    for(bool enabled:{false,true}) {
        QStringList ops=enabled ? QStringList{"enable","disable","toggleEnabled"} : QStringList{"show","hide","toggleVisible"};
        auto *w=check(appearance,enabled?"Enabled at start":"Visible at start",enabled?"Enabled":"Visible",[this,ops](bool on){
            writeRule(ops,on ? QString() : ops[1]);
        });
        bindings<<[this,w,ops]{
            w->setVisible(room());if(!room())return;
            auto b=rule(ops);
            w->setChecked(b.op!=ops[1]);w->setEnabled(!b.ambiguous && b.op!=ops.last());
            w->setToolTip(w->isEnabled()?"Applies at Game starts":"Controlled by Scene rules");
        };
    }
}

inline void ObjectInspector::setupInteraction() {
    interaction=section("Interaction","trigger touch interact collectible pickup door prompt destination required reward give item finish open target",true);
    for(const auto &d:prop_trigger::catalog())interaction->terms+=" "+d.group+" "+d.label;
    auto *when=combo(interaction,"Trigger","Trigger",[this](QString s){
        if(s.startsWith("watch:")) {
            auto *box=findChild<QComboBox*>("PropertyTrigger");
            box->setCurrentIndex(box->findData(object().event.trigger));
            addTrigger(s.mid(6));
            return;
        }
        if(s==object().event.trigger)return;
        if(s.isEmpty())clearComponent("interaction");
        else editEvent([s](ObjectEvent &v){v.trigger=s;});
    });
    when->addItem("None","");when->addItem("Touch","touch");when->addItem("Interact","interact");
    when->setToolTip("Choose Touch or Interact for the built-in event. Add a named trigger to keep the current event.");
    auto *actions=interaction->box;
    auto *create=button(actions,"Add Trigger",[this]{addTrigger();});
    create->setObjectName("PropertyAddTrigger");
    auto *remove=new QPushButton("Remove Trigger");
    remove->setAccessibleName("Remove Trigger");
    remove->setObjectName("PropertyRemoveTrigger");
    auto *choices=new QMenu(remove);
    remove->setMenu(choices);
    actions->addWidget(remove);
    connect(choices,&QMenu::aboutToShow,this,[this,choices]{choices->clear();triggerEntries(choices,true);});
    bindings<<[this,create,remove,when]{
        studio_nodes::triggerCombo(when,room(),"Add · ");
        create->setVisible(room());remove->setVisible(room());
        if(!room())return;
        const bool present=std::any_of(graph.cbegin(),graph.cend(),[this](const auto &n){
            return n.op=="watch" && QUuid(n.value.section('|',0,0))==bound;
        });
        remove->setEnabled(present);
        remove->setToolTip(present?"Remove Trigger · choose a branch and review its actions.":"No independent triggers on this prop.");
    };
    auto *details=new QWidget;
    auto *fields=new QVBoxLayout(details);fields->setContentsMargins(0,0,0,0);fields->setSpacing(5);
    interaction->box->addWidget(details);
    auto *outer=interaction->box;interaction->box=fields;
    auto editText=[this](QString label,QString id,QString ObjectEvent::*member){
        auto *w=line(interaction,label,id,[this,member](QString s){
            editEvent([=](ObjectEvent &v){v.*member=s;},member==&ObjectEvent::give);
        });
        const auto key=id.toLower();
        connect(w,&QLineEdit::inputRejected,this,[this,w]{message(QString("Limit · %1 characters").arg(w->maxLength()));});
        bindings<<[this,w,member,key]{
            if(!freeProp())return;
            const auto &value=object().event.*member;
            w->setMaxLength(interaction_fields::capacity(key,value));
            w->setText(value);
        };
        return w;
    };
    auto *prompt=editText("Prompt","Prompt",&ObjectEvent::prompt);
    editText("Requires","Required",&ObjectEvent::required);
    editText("Give item","Give",&ObjectEvent::give);
    auto *links=text();fields->addWidget(links);
    bindings<<[this,links]{
        if(!freeProp())return;
        QStringList names;
        for(int i:properties::consumers(e.scene,e.selected))names<<e.list->item(i+1)->text();
        links->setVisible(!names.isEmpty());
        links->setText((QSettings("PicoGameEngine","SceneStudio").value("checks/relink",true).toBool()?
            "Renaming this item also updates ":"Required by ")+names.join(", "));
    };
    editText("Success","Message",&ObjectEvent::message);
    editText("Failure","Otherwise",&ObjectEvent::otherwise);
    auto *dest=combo(interaction,"Go to","Destination",[this](QString s){
        editEvent([=](ObjectEvent &v){v.destination=s;});
    });
    auto *target=combo(interaction,"Open target","Target",[this](QString s){
        editEvent([=](ObjectEvent &v){v.openTarget=QUuid(s);});
    });
    referenceMenu(target,false);
    auto *duration=new QSpinBox;duration->setRange(1,300);duration->setSuffix(" s");duration->setKeyboardTracking(false);
    field(interaction,"Open for",duration,"OpenSeconds");
    connect(duration,&QSpinBox::valueChanged,this,[this](int n){editEvent([=](ObjectEvent &v){v.openSeconds=n;});});
    auto toggle=[this](QString label,QString id,bool ObjectEvent::*member){
        auto *w=check(interaction,label,id,[this,member](bool on){editEvent([=](ObjectEvent &v){v.*member=on;});});
        bindings<<[this,w,member]{if(freeProp())w->setChecked(object().event.*member);};
        return w;
    };
    toggle("Activate once","Once",&ObjectEvent::once);
    toggle("Remove after activation","Remove",&ObjectEvent::remove);
    auto *finish=toggle("Finish game","Finish",&ObjectEvent::finish);
    interaction->box=outer;
    outer->addWidget(e.objectNodes);
    bindings<<[=]{
        if(!freeProp())return;
        auto &v=object().event;
        interaction->heading->setText(v.trigger.isEmpty()?"Interaction":v.trigger=="touch"?"Interaction   ·   Touch":"Interaction   ·   Interact");
        when->setCurrentIndex(when->findData(v.trigger));
        details->setVisible(!v.trigger.isEmpty());
        prompt->setEnabled(v.trigger=="interact");
        dest->clear();dest->addItem("Stay here","");
        if(!e.project.isEmpty() && !v.trigger.isEmpty())for(const auto &file:projectScenes(e.project))dest->addItem(file,file);
        if(dest->findData(v.destination)<0)dest->addItem("Missing · "+v.destination,v.destination);
        dest->setCurrentIndex(dest->findData(v.destination));
        dest->setEnabled(!v.finish && v.openTarget.isNull() && dest->count()>1);
        target->clear();target->addItem("None","");
        if(!v.trigger.isEmpty())for(int i=0;i<e.scene.objects.size();++i)
            if(e.scene.canOpen(e.selected,i)) target->addItem(e.list->item(i+1)->text(),properties::key(e.scene.objects[i]));
        target->setCurrentIndex(v.openTarget.isNull()?0:target->findData(v.openTarget.toString(QUuid::WithoutBraces)));
        target->setEnabled(!v.finish && v.destination.isEmpty() && target->count()>1);
        duration->setEnabled(!v.openTarget.isNull());duration->setValue(v.openSeconds);
        finish->setEnabled(v.openTarget.isNull() && v.destination.isEmpty());
    };
    auto *pickup=components->addAction("Collectible",[this]{
        editEvent([](ObjectEvent &v){
            v.trigger="touch";v.once=true;v.remove=true;v.sound=true;
            if(v.give.isEmpty())v.give="Key";
        });reveal(interaction);
    });
    auto *use=components->addAction("Interact",[this]{
        editEvent([](ObjectEvent &v){v.trigger="interact";if(v.prompt.isEmpty())v.prompt="Use";});reveal(interaction);
    });
    bindings<<[this,pickup,use]{
        pickup->setEnabled(freeProp() && object().event.trigger.isEmpty());
        use->setEnabled(freeProp() && object().event.trigger.isEmpty());
    };
}
inline void ObjectInspector::setupCollision() {
    collision=section("Collision","solid pass through passable sensor platform box width height depth offset layer mask fit");
    auto *solid=combo(collision,"Blocking","Blocking",[this](QString s){
        if(s==rule({"solid","passable","toggleSolid"}).op)return;
        if(s.isEmpty())clearComponent("blocking");
        else writeRule({"solid","passable","toggleSolid"},s);
    });
    solid->addItem("Automatic","");solid->addItem("Solid","solid");solid->addItem("Pass through","passable");
    auto *mode=combo(collision,"Shape","Shape",[this](QString s){
        const auto old=rule({"box"});
        HitBox box=old.index<0?HitBox():HitBox::parse(old.value);box.kind=s;
        if(s.isEmpty() && old.index<0)return;
        if(s.isEmpty())clearComponent("box");
        else writeRule({"box"},"box",box.text());
    });
    mode->addItem("Model","");mode->addItem("Solid box","solid");mode->addItem("Sensor","sensor");mode->addItem("Platform","platform");
    auto *details=new QWidget;auto *form=new QFormLayout(details);form->setContentsMargins(0,0,0,0);form->setVerticalSpacing(4);
    collision->box->addWidget(details);
    const QStringList labels{"Width","Height","Depth","Y offset","Layer","Mask"};
    for(int i=0;i<labels.size();++i) {
        auto *spin=new QDoubleSpinBox;spin->setObjectName("Box"+labels[i]);spin->setDecimals(i<4?2:0);
        spin->setRange(i==3?-100:i==4?1:i==5?0:.01,i<4?100:255);
        spin->setSingleStep(i<4?.1:1);spin->setKeyboardTracking(false);form->addRow(labels[i],spin);
        connect(spin,&QDoubleSpinBox::valueChanged,this,[this,i](double n){
            if(!current())return;
            auto box=HitBox::parse(rule({"box"}).value);
            switch(i) {
            case 0:box.width=n;break;case 1:box.height=n;break;case 2:box.depth=n;break;
            case 3:box.offset=n;break;case 4:box.layer=int(n);break;default:box.mask=int(n);
            }
            writeRule({"box"},"box",box.text());
        });
        bindings<<[this,spin,i]{
            if(!room())return;
            auto box=HitBox::parse(rule({"box"}).value);
            const double values[]{box.width,box.height,box.depth,box.offset,double(box.layer),double(box.mask)};
            spin->setValue(values[i]);
        };
    }
    auto fit=[this]{
        if(!current() || !room() || !bounds.valid)return;
        auto old=rule({"box"});auto b=old.index<0?HitBox():HitBox::parse(old.value);
        if(b.kind.isEmpty())b.kind="solid";
        b.width=qMax(.01,2.*qMax(qAbs(bounds.low.x()),qAbs(bounds.high.x())));
        b.depth=qMax(.01,2.*qMax(qAbs(bounds.low.z()),qAbs(bounds.high.z())));
        b.offset=bounds.low.y();b.height=qMax(.01,double(bounds.size().y()));
        writeRule({"box"},"box",b.text());
    };
    auto *designer=button(collision->box,"Edit collision box…",[this]{editBinding({"box"});});
    auto *fitButton=button(collision->box,"Fit box to model",fit);
    auto *overlay=check(collision,"Show box in 2D Layout","ShowBox",[this](bool){schedule();});
    auto *hint=text();collision->box->addWidget(hint);
    auto *component=components->addAction("Collision box",[this,fit]{fit();reveal(collision);});
    bindings<<[=]{
        component->setVisible(room());
        if(e.layoutView->inspectorBox) {e.layoutView->inspectorBox.reset();e.layoutView->update();}
        if(!room())return;
        auto b=rule({"box"}),blocking=rule({"solid","passable","toggleSolid"});
        component->setEnabled(b.index<0 && bounds.valid);
        auto box=HitBox::parse(b.value);
        collision->heading->setText(b.ambiguous?"Collision   ·   Rules":b.index>=0?"Collision   ·   "+box.kind:"Collision");
        overlay->setEnabled(!b.ambiguous && b.index>=0);
        if(overlay->isEnabled() && overlay->isChecked()) {e.layoutView->inspectorBox=box;e.layoutView->update();}
        mode->setCurrentIndex(b.ambiguous?-1:mode->findData(box.kind));mode->setEnabled(!b.ambiguous);
        designer->setVisible(b.index>=0);
        fitButton->setEnabled(!b.ambiguous && bounds.valid);
        details->setVisible(b.index>=0 && !b.ambiguous);
        solid->setCurrentIndex(blocking.ambiguous?-1:solid->findData(blocking.op));
        solid->setEnabled(!blocking.ambiguous && blocking.op!="toggleSolid");
        hint->setText(!solid->isEnabled() || b.ambiguous ? "Controlled by Scene rules." :
            object().event.trigger=="touch" ? "Touch is pass-through by default." : "Automatic uses the object's default collision.");
    };
}

#include "inspector_behaviour.hpp"
#include "inspector_menus.hpp"
