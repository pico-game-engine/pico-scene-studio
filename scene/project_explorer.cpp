#include "project_explorer.hpp"
#include "sprite_studio.hpp"
#include "canvas_feedback.hpp"
#include <optional>
#include "king_workspace.hpp"
#include "project_assets.hpp"
#include "studio_icons.hpp"
#include "studio_tools.hpp"
#include "game_flow.hpp"
#include "node_graph.hpp"
#include "cutscene.hpp"
#include <QDropEvent>
#include <QDirIterator>
#include "draft_input.hpp"
#include <QJsonDocument>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QShortcut>
#include <QToolButton>
#include <QToolTip>
#include <QVBoxLayout>

namespace {
using Obj=QJsonObject;
using Arr=QJsonArray;
using Mark=studio_icons::Mark;
QStringList groupsOf(const Obj &data) {
    QStringList groups;
    for(auto g:data["groups"].toArray())groups<<g.toString();
    groups.sort(Qt::CaseInsensitive);
    return groups;
}
QString parentOf(const QString &path) {return path.section('/',0,-2);}
QString join(const QString &parent,const QString &name) {return parent.isEmpty()?name:parent+"/"+name;}
bool inside(const QString &path,const QString &group) {return path==group || path.startsWith(group+"/");}
Obj header(const QString &manifest) {
    QFile f(manifest);
    if(manifest.isEmpty() || !f.open(QIODevice::ReadOnly) || f.size()>flow::manifestLimit)return {};
    return QJsonDocument::fromJson(f.readAll()).object();
}
Obj dataOf(QTreeWidgetItem *item) {return item?item->data(0,Qt::UserRole).toJsonObject():Obj{};}
QString openLabel(QString kind) {
    static const QMap<QString,QString> labels{
        {"adventure","Edit adventure entry…"},{"level","Open level"},{"screen","Edit screen"},{"flow","Open Game Flow"},
        {"cutscene","Edit cutscene"},{"actor","Edit actor"},{"composite","Edit composite"},{"prop","Open Object Properties"},
        {"music","Open Audio Studio"},{"sound","Open Audio Studio"},{"model","Edit Asset…"},
        {"prefab","Insert prefab…"},{"assets","Show in Project Assets"}};
    return labels.value(kind);
}
}

// A group is just a path in editor metadata. No file paths or gameplay links change.
QString ProjectExplorer::organize(const Obj &request,Obj &result) {
    const auto op=request["operation"].toString(),room=request["room"].toString();
    const auto group=request["group"].toString(),parent=request["parent"].toString();
    const auto name=request["name"].toString().trimmed();
    auto disk=header(manifest);
    if(disk["version"]!=1 || !matches(projectScenes(manifest),disk))
        return "Project changed. Refresh Project Explorer first.";
    const bool back=op=="undo",forward=op=="redo";
    auto next=layoutData;
    auto groups=groupsOf(next);
    auto levels=next["levels"].toObject();
    if(back || forward) {
        const auto &history=back?undo:redo;
        if(history.isEmpty())return "No more organization changes.";
        next=history.last();
    } else {
        if(op!="addGroup" && op!="rename" && op!="move" && op!="removeGroup")return "Unknown organization operation.";
        if((op=="rename" || op=="addGroup") && (name.isEmpty() || name.size()>80 || name=="." || name==".." ||
           name.contains('/') || name.contains('\\') || name.contains(QChar(0)) || name.contains('\n')))
            return "Use 1–80 characters without path separators.";
        if(!parent.isEmpty() && !groups.contains(parent))return "Choose an existing parent group.";
        if(op=="addGroup") {
            if(!group.isEmpty() || !room.isEmpty())return "Use parent to choose the containing group.";
            groups<<join(parent,name);
        } else if(!room.isEmpty()) {
            if(!group.isEmpty() || op=="removeGroup" || !rooms.contains(room))return "Choose one existing level.";
            auto item=levels[room].toObject();
            if(op=="rename")item["name"]=name;
            else item["group"]=parent;
            levels[room]=item;
        } else {
            if(!groups.contains(group))return "Choose an existing group.";
            if(op=="move" && inside(parent,group))return "A group cannot contain itself.";
            const auto target=op=="removeGroup"?parentOf(group):op=="rename"?join(parentOf(group),name):join(parent,group.section('/',-1));
            auto moved=[&](QString path) {
                if(path==group)return target;
                if(!inside(path,group))return path;
                return join(target,path.mid(group.size()+1));
            };
            if(op=="removeGroup")groups.removeOne(group);
            for(auto &path:groups)path=moved(path);
            for(auto it=levels.begin();it!=levels.end();++it) {
                auto item=it.value().toObject();
                auto old=item["group"].toString();
                if(inside(old,group)){item["group"]=moved(old);it.value()=item;}
            }
        }
        QSet<QString> seen;
        for(const auto &g:groups) {
            if(seen.contains(g.toCaseFolded()))return "A group with that name already exists here.";
            if(g.count('/')>=12)return "Use at most 12 levels of groups.";
            seen.insert(g.toCaseFolded());
        }
        groups.sort(Qt::CaseInsensitive);
        next["groups"]=Arr::fromStringList(groups);next["levels"]=levels;
    }
    const bool preview=request["preview"].toBool();
    result={{"explorer",next},{"preview",preview}};
    if(preview || next==layoutData)return {};
    if(!request["confirm"].toBool())return "Preview first and supply confirm=true to save the organization.";
    auto issue=save(next);
    if(!issue.isEmpty())return issue;
    if(back)undo.removeLast();
    if(forward)redo.removeLast();
    if(!back && !forward)redo.clear();
    auto &stack=back?redo:undo;
    stack.append(layoutData);
    if(stack.size()>40)stack.removeFirst();
    layoutData=next;
    refresh();
    return {};
}

class ProjectExplorer::Tree final : public QTreeWidget {
public:
    ProjectExplorer *owner;
    QTreeWidgetItem *noMatches=nullptr;
    explicit Tree(ProjectExplorer *explorer):owner(explorer) {
        setObjectName("ProjectTree");setAccessibleName("Project contents");
        setHeaderHidden(true);setUniformRowHeights(true);setIndentation(16);
        setStyleSheet("QTreeWidget::item {padding: 2px 0;}");
        setDragDropMode(InternalMove);setDefaultDropAction(Qt::MoveAction);
        setDropIndicatorShown(false);setExpandsOnDoubleClick(true);
    }
    void contextMenuEvent(QContextMenuEvent *e) override {
        auto *item=e->reason()==QContextMenuEvent::Keyboard?currentItem():itemAt(e->pos());
        if(!item)return;
        if(item==noMatches)return;
        setCurrentItem(item);
        owner->showMenu(dataOf(item),e->reason()==QContextMenuEvent::Keyboard?
            viewport()->mapToGlobal(visualItemRect(item).center()):e->globalPos());
    }
    void keyPressEvent(QKeyEvent *e) override {
        if(e->key()==Qt::Key_Menu || (e->key()==Qt::Key_F10 && e->modifiers()==Qt::ShiftModifier)) {
            if(currentItem())owner->showMenu(dataOf(currentItem()),viewport()->mapToGlobal(visualItemRect(currentItem()).center()));
        } else if(e->key()==Qt::Key_F2)owner->command("rename",dataOf(currentItem()));
        else if(e->key()==Qt::Key_Delete)owner->remove->click();
        else QTreeWidget::keyPressEvent(e);
    }
    Obj source;
    QStringList groups;
    std::optional<QPoint> cursor;
    bool available(const Obj &dest) const {
        return (dest["kind"]=="group" || dest["kind"]=="levels") && groups.contains(dest["group"].toString());
    }
    void startDrag(Qt::DropActions actions) override {
        source=dataOf(currentItem());
        if(source["kind"]!="level" && source["kind"]!="group"){source={};return;}
        groups=owner->destinations(source);
        viewport()->update();
        QTreeWidget::startDrag(actions);
        source={};groups.clear();cursor.reset();viewport()->update();
    }
    void paintEvent(QPaintEvent *e) override {
        QTreeWidget::paintEvent(e);
        if(source.isEmpty())return;
        QPainter p(viewport());
        auto *over=cursor?itemAt(*cursor):nullptr;
        for(auto *row=itemAt({1,1});row;row=itemBelow(row)) {
            const auto box=visualItemRect(row);
            if(box.top()>=viewport()->height())break;
            const bool valid=available(dataOf(row));
            if(valid || row==over)
                canvas_feedback::destination(p,box.adjusted(2,2,-3,-2),row==over,valid);
        }
        if(!cursor)return;
        auto dest=dataOf(over);
        const bool valid=available(dest);
        const QString label=valid?"Move to "+over->text(0):
            groups.isEmpty()?"No other group available":"Choose a highlighted group";
        canvas_feedback::hint(p,viewport()->rect(),*cursor,label,valid);
    }
    void dragMoveEvent(QDragMoveEvent *e) override {
        QTreeWidget::dragMoveEvent(e);
        cursor=e->position().toPoint();viewport()->update();
        if(e->source()==this && available(dataOf(itemAt(*cursor)))) {
            e->setDropAction(Qt::MoveAction);e->accept();
        } else e->ignore();
    }
    void dragLeaveEvent(QDragLeaveEvent *e) override {
        cursor.reset();viewport()->update();QTreeWidget::dragLeaveEvent(e);
    }
    void dropEvent(QDropEvent *e) override {
        auto dest=dataOf(itemAt(e->position().toPoint()));
        auto src=source;
        if(e->source()!=this || src.isEmpty() || !available(dest)){e->ignore();return;}
        src["parent"]=dest["group"].toString();
        // Rebuild from the saved model, never let QTreeWidget remove source rows.
        e->ignore();
        owner->command("move",src);
    }
};

ProjectExplorer::ProjectExplorer(QWidget *parent):QWidget(parent) {
    auto *box=new QVBoxLayout(this);box->setContentsMargins(5,5,5,5);box->setSpacing(4);
    startRow=new QWidget;
    auto *start=new QHBoxLayout(startRow);start->setContentsMargins(0,0,0,0);start->setSpacing(3);
    auto *create=new QPushButton("Create project…");
    create->setObjectName("CreateFromLevel");
    create->setToolTip("Save the current level in a new project folder to organize levels and groups.");
    auto *open=new QPushButton("Open…");
    open->setToolTip("Open a project or scene");
    connect(create,&QPushButton::clicked,this,[this]{run("create",{});});
    connect(open,&QPushButton::clicked,this,[this]{run("openFile",{});});
    start->addWidget(create,1);start->addWidget(open);box->addWidget(startRow);
    search=new QLineEdit;search->setObjectName("ProjectSearch");search->setPlaceholderText("Search project…");
    search->setAccessibleName("Search project");search->setClearButtonEnabled(true);
    box->addWidget(search);
    tree=new Tree(this);box->addWidget(tree,1);setFocusProxy(tree);
    auto *bar=new QHBoxLayout;bar->setSpacing(3);box->addLayout(bar);
    add=new QPushButton("Add");remove=new QPushButton("Remove");
    add->setObjectName("ExplorerAdd");remove->setObjectName("ExplorerRemove");
    options=new QToolButton;options->setIcon(studio_icons::glyph(Mark::More));
    options->setAccessibleName("Project actions");options->setToolTip("Project actions · Refresh and organization history");
    bar->addWidget(add,1);bar->addWidget(remove,1);bar->addWidget(options);
    auto *menu=new QMenu(add);add->setMenu(menu);
    addAsset=menu->addAction("Add Asset",this,[this]{run("asset",{});});
    tileAssets=menu->addAction("Asset Library",this,[this]{run("tileAssets",{});});
    for(auto op:{"New level…","New group…"})menu->addAction(op,this,[this,op]{
        command(QString(op).startsWith("New level")?"new":"addGroup",dataOf(tree->currentItem()));
    });
    connect(remove,&QPushButton::clicked,this,[this]{command("remove",dataOf(tree->currentItem()));});
    connect(options,&QToolButton::clicked,this,[this]{showMenu({},options->mapToGlobal(QPoint(0,options->height())));});
    connect(tree,&QTreeWidget::currentItemChanged,this,[this]{updateRemove();});
    connect(tree,&QTreeWidget::itemActivated,this,[this](QTreeWidgetItem *item){
        auto data=dataOf(item);
        if(!openLabel(data["kind"].toString()).isEmpty() && !data["active"].toBool())command("open",data);
    });
    connect(search,&QLineEdit::textChanged,this,[this]{filter();});
    connect(search,&QLineEdit::returnPressed,this,[this]{
        for(QTreeWidgetItemIterator it(tree);*it;++it)if(!(*it)->isHidden() && !openLabel(dataOf(*it)["kind"].toString()).isEmpty()){
            command("open",dataOf(*it));break;
        }
    });
    strip=new QWidget;strip->setObjectName("LevelStrip");
    auto *row=new QHBoxLayout(strip);row->setContentsMargins(4,0,4,0);row->setSpacing(3);
    toggle=new QToolButton;row->addWidget(toggle);
    tabs=new QTabBar;tabs->setObjectName("LevelTabs");tabs->setAccessibleName("Open levels");
    tabs->setExpanding(false);tabs->setUsesScrollButtons(true);tabs->setElideMode(Qt::ElideRight);
    tabs->setDocumentMode(true);tabs->setDrawBase(false);tabs->setFocusPolicy(Qt::StrongFocus);
    tabs->setContextMenuPolicy(Qt::CustomContextMenu);
    tabs->setStyleSheet("QTabBar::tab {padding: 5px 12px; margin-right: 1px; border: 0; border-bottom: 2px solid transparent;} QTabBar::tab:selected {border-bottom: 2px solid #78cfb4; font-weight: bold;}");
    row->addWidget(tabs);
    auto *plus=new QToolButton;plus->setObjectName("NewLevel");plus->setIcon(studio_icons::glyph(Mark::Add));
    plus->setAccessibleName("New level");plus->setToolTip("New level…");row->addWidget(plus);row->addStretch();
    connect(plus,&QToolButton::clicked,this,[this]{command("new",{});});
    connect(tabs,&QTabBar::currentChanged,this,[this](int i){
        if(i<0)return;
        auto room=tabs->tabData(i).toString();
        if(room.isEmpty() || room==current)return;
        {QSignalBlocker guard(tabs);tabs->setCurrentIndex(opened.indexOf(current));}
        run("open",{{"kind","level"},{"room",room}});
    });
    auto tabMenu=[this](int index,QPoint pos){
        if(index<0)return;
        const auto room=tabs->tabData(index).toString();
        showMenu({{"kind","level"},{"room",room},{"name",label(room)},{"group",layoutData.value("levels")[room]["group"]}},tabs->mapToGlobal(pos),true);
    };
    connect(tabs,&QTabBar::customContextMenuRequested,this,[this,tabMenu](QPoint p){tabMenu(tabs->tabAt(p),p);});
    for(auto key:{QKeySequence(Qt::Key_Menu),QKeySequence(Qt::SHIFT|Qt::Key_F10)}) {
        auto *shortcut=new QShortcut(key,tabs);shortcut->setContext(Qt::WidgetShortcut);
        connect(shortcut,&QShortcut::activated,tabs,[this,tabMenu]{tabMenu(tabs->currentIndex(),tabs->tabRect(tabs->currentIndex()).center());});
    }
    strip->hide();
}

QString ProjectExplorer::label(const QString &room) const {
    if(manifest.isEmpty())return standaloneName;
    return layoutData["levels"][room]["name"].toString(QFileInfo(room).completeBaseName());
}
void ProjectExplorer::markActive() {
    const auto i=opened.indexOf(current);
    if(i>=0)tabs->setTabText(i,label(current)+(dirty?"  ●":""));
}
void ProjectExplorer::setDirty(bool value) {dirty=value;markActive();}
QStringList ProjectExplorer::openTabs() const {return opened;}
void ProjectExplorer::closeTab(const QString &room) {
    if(room!=current){opened.removeAll(room);syncTabs();}
}
void ProjectExplorer::syncTabs() {
    QSignalBlocker guard(tabs);
    while(tabs->count())tabs->removeTab(0);
    for(const auto &room:opened) {
        auto i=tabs->addTab(label(room));
        tabs->setTabData(i,room);
        tabs->setTabToolTip(i,(manifest.isEmpty()?standaloneName:room)+" · Right-click or Shift+F10 for level actions");
    }
    tabs->setCurrentIndex(opened.indexOf(current));markActive();
    strip->setVisible(!current.isEmpty());
}

QJsonArray ProjectExplorer::levelItems(const QString &room,const Scene &level,const Library &assets) const {
    Arr items;
    auto addItem=[&](QString section,QString kind,QString name,Obj data){
        data["section"]=section;data["kind"]=kind;data["name"]=name;
        if(manifest.isEmpty())data["standalone"]=true;
        items.append(data);
    };
    if(!level.adventure.isEmpty()) {
        for(auto raw:king::entries(level.adventure,manifest)) {
            auto item=raw.toObject();
            item["room"]=room;
            auto section=QStringList{"Interactions","Look around","Characters","Prop sprites","Opening, endings and hints"}.at(item["mode"].toInt());
            addItem(section,"adventure",item["name"].toString(),item);
        }
        return items;
    }
    const auto graph=logic::sceneGraph(level.nodeLayout,level.tiles?level.tiles->rules:level.rules,level.tiles?GameKind::Tiles:level.arena?GameKind::Arena:GameKind::Room);
    for(int i=0;i<graph.size();++i) {
        const auto &n=graph[i];
        const bool cut=n.op=="cutscene";
        if(!cut && ((!logic::musicClip(n.op) && !logic::effectClip(n.op)) || n.value.startsWith("arg.")))continue;
        const auto text=cut?cutscene::read(n.value)["name"].toString():n.value.section('|',0,0);
        addItem(cut?"Cutscenes":"Music & Sounds",cut?"cutscene":logic::musicClip(n.op)?"music":"sound",
            text.isEmpty()?"Untitled":text,{{"room",room},{"index",i},{"op",n.op},{"nodeId",n.id.toString(QUuid::WithoutBraces)}});
    }
    if(level.tiles)for(auto name:level.tiles->uses.keys())
        addItem(level.tiles->uses.value(name)["actor"].toBool()?"Characters":"Objects","composite",name,{{"room",room}});
    if(level.tiles)for(int i=0;i<level.tiles->actors.size();++i)if(!level.tiles->uses.contains(level.tiles->actors[i].name))
        addItem("Characters","actor",level.tiles->actors[i].name,{{"room",room},{"index",i}});
    for(int i=0;i<level.objects.size();++i) {
        const auto &obj=level.objects[i];
        if(obj.terrain || obj.placement)continue;
        const auto name=obj.instanceName.isEmpty()?assets.value(obj.asset).name:obj.instanceName;
        const bool actor=obj.asset=="humanoid" || obj.tags.contains("character",Qt::CaseInsensitive);
        Obj prop{{"room",room},{"index",i},{"objectId",obj.id.toString(QUuid::WithoutBraces)},
                 {"selectable",obj.selectable()},{"objectNodes",!(level.arena && obj.asset=="humanoid")}};
        if(assets.contains(obj.asset) && assets.value(obj.asset).billboard.isEmpty())prop["renderSprite"]=true;
        if(!obj.selectable())prop["blocked"]=obj.editor->hidden?"Hidden · Show all objects first":"Locked · Unlock objects first";
        addItem(actor?"Characters":"Objects","prop",name,prop);
    }
    return items;
}

// A scene edit only changes the active branch. Avoid rescanning every file on each edit.
void ProjectExplorer::refreshLevel(const Scene &scene,const Library &library) {
    Arr previous,next;
    for(auto value:displayed) {
        const auto item=value.toObject();
        if(item["kind"]!="level" && item["room"]==current)previous.append(value);
        else next.append(value);
    }
    const auto updated=levelItems(current,scene,library);
    if(previous==updated)return;
    const auto selected=dataOf(tree->currentItem());
    for(auto value:updated)next.append(value);
    populate(next);
    if(!selected.isEmpty())for(QTreeWidgetItemIterator it(tree);*it;++it) {
        if(!(*it)->isHidden() && dataOf(*it)==selected){tree->setCurrentItem(*it);break;}
    }
}

QJsonObject ProjectExplorer::inspect(const Scene &scene,const Library &library,const Obj &flowGraph,const QList<project_assets::Entry> *records) const {
    Arr items;
    auto addItem=[&](QString section,QString kind,QString name,Obj data={}) {
        data["section"]=section;data["kind"]=kind;data["name"]=name;
        items.append(data);
    };
    for(const auto &room:rooms) {
        addItem("Levels","level",label(room),{{"room",room},{"group",layoutData["levels"][room]["group"].toString()},
            {"opening",room==opening},{"active",room==current},{"standalone",manifest.isEmpty()}});
    }
    if(manifest.isEmpty()) {
        for(auto item:levelItems(current,scene,library))items.append(item);
    } else {
        auto root=QFileInfo(manifest).absoluteDir();
        for(auto it=flowGraph.begin();it!=flowGraph.end();++it) {
            auto node=it.value().toObject();
            auto kind=node["kind"].toString();
            if(kind=="level" || kind=="start" || kind=="exit" || kind=="branch" || kind=="stopMusic")continue;
            const bool audio=kind=="music" || kind=="sound";
            auto text=audio?node["clip"].toString().section('|',0,0):node["title"].toString().section('\n',0,0);
            addItem(audio?"Music & Sounds":"Screens",audio?kind:"screen",text.isEmpty()?flow::name(kind):text,
                {{"flowId",it.key()},{"type",kind}});
        }
        for(const auto &room:rooms) {
            Scene disk;
            auto assets=library;
            if(room!=current && !readSceneFile(root.filePath(room),assets,disk).isEmpty())continue;
            const Scene &level=room==current?scene:disk;
            for(auto item:levelItems(room,level,assets))items.append(item);
        }
        QDirIterator files(root.path(),{"*.picoprefab"},QDir::Files|QDir::NoSymLinks,QDirIterator::Subdirectories);
        while(files.hasNext()) {
            auto path=files.next();
            addItem("Prefabs","prefab",QFileInfo(path).completeBaseName(),{{"path",root.relativeFilePath(path)}});
        }
        if(!project_assets::projectId(manifest).isEmpty()) {
            QList<project_assets::Entry> local;
            if(!records) {
                project_assets::Store(root).inspect(rooms,local);
                records=&local;
            }
            for(const auto &r:*records) {
                if(!r.issue.isEmpty() || r.id.isEmpty())continue;
                const bool audio=r.kind=="music" || r.kind=="sound";
                if(audio || r.kind=="model" || r.kind=="sprite" || r.kind=="ui" || r.kind=="animation" || r.kind=="group")
                    addItem(audio?"Music & Sounds":"Assets",audio?r.kind:r.kind=="model"?"model":"assets",r.name,
                            {{"assetId",r.id},{"path",r.path},{"type",r.kind}});
            }
        }
        addItem({},"flow","Game Flow");
    }
    Obj levels;
    for(const auto &room:rooms)levels[room]=layoutData["levels"][room].toObject();
    return {{"groups",Arr::fromStringList(groupsOf(layoutData))},{"levels",levels},
            {"tabs",Arr::fromStringList(opened)},{"items",items},{"canUndo",!undo.isEmpty()},{"canRedo",!redo.isEmpty()}};
}

void ProjectExplorer::load(const QString &project,const QString &file,const Scene &scene,const Library &library,
                           const Obj &flowGraph,bool modified) {
    auto doc=header(project);
    auto next=doc["explorer"].toObject();
    // A standalone scene has an in-memory identity only, never a project path.
    const auto title=file.isEmpty()?QString("Untitled"):QFileInfo(file).completeBaseName();
    if(manifest!=project || (project.isEmpty() && title!=standaloneName)) {
        opened.clear();search->clear();tree->clear();
    }
    standaloneName=title;
    const auto files=project.isEmpty()?QStringList{"@current"}:projectScenes(project);
    if(manifest!=project || next!=layoutData || rooms!=files){undo.clear();redo.clear();}
    layoutData=next;
    manifest=project;
    current=manifest.isEmpty()?files.first():relativeProjectScene(manifest,file);
    opening=doc["openingScene"].toString();
    rooms=files;
    opened.removeIf([this](auto room){return !rooms.contains(room);});
    if(!current.isEmpty() && !opened.contains(current))opened<<current;
    dirty=modified;syncTabs();
    startRow->setVisible(manifest.isEmpty());
    adventure=!scene.adventure.isEmpty();
    addAsset->setVisible(!adventure && !scene.tiles && !scene.arena);
    tileAssets->setVisible(scene.tiles && scene.tiles->beatmap.isEmpty());
    add->setToolTip(manifest.isEmpty()?"Add an asset. New levels and groups ask for a project folder first.":"Add to the selected group");
    if(isVisible())populate(inspect(scene,library,flowGraph)["items"].toArray());
}

void ProjectExplorer::populate(const Arr &items) {
    displayed=items;
    QSet<QString> expanded;
    const bool first=tree->topLevelItemCount()==0;
    for(QTreeWidgetItemIterator it(tree);*it;++it) {
        const auto prior=(*it)->data(0,Qt::UserRole+2);
        if(prior.isValid()?prior.toBool():(*it)->isExpanded())expanded.insert((*it)->data(0,Qt::UserRole+1).toString());
    }
    tree->clear();
    remove->setEnabled(false);
    QMap<QString,QTreeWidgetItem*> sections,groups;
    QMap<Mark,QIcon> icons;
    auto row=[&](QTreeWidgetItem *parent,QString name,Obj data,Mark icon){
        auto *item=new QTreeWidgetItem(parent,{name});
        item->setData(0,Qt::UserRole,data);
        if(!icons.contains(icon))icons.insert(icon,QIcon(studio_icons::glyph(icon).pixmap(16,16)));
        item->setIcon(0,icons.value(icon));
        const auto kind=data["kind"].toString();
        auto flags=Qt::ItemIsEnabled|Qt::ItemIsSelectable;
        if(!manifest.isEmpty() && (kind=="level" || kind=="group"))flags|=Qt::ItemIsDragEnabled;
        if(kind=="levels" || kind=="group")flags|=Qt::ItemIsDropEnabled;
        item->setFlags(flags);
        QString tip=data["room"].toString(data["path"].toString(data["group"].toString()));
        if(manifest.isEmpty() && data.contains("room"))tip=standaloneName;
        if(!tip.isEmpty())tip+="\n";
        if(data.contains("blocked"))tip+=data["blocked"].toString()+"\n";
        else if(!openLabel(kind).isEmpty() && !data["active"].toBool())tip+="Double-click to open · ";
        item->setToolTip(0,tip+"Right-click or Shift+F10 for actions");
        return item;
    };
    auto *root=tree->invisibleRootItem();
    for(QString title:{"Levels","Screens","Interactions","Look around","Characters","Prop sprites","Opening, endings and hints","Objects","Cutscenes","Music & Sounds","Prefabs","Assets"}) {
        const auto kind=title=="Levels"?"levels":"section";
        auto *item=row(root,title,{{"kind",kind},{"name",title}},title=="Levels"?Mark::Map:title=="Music & Sounds"?Mark::Audio:Mark::Group);
        sections[title]=item;
        item->setData(0,Qt::UserRole+1,title);
        auto font=item->font(0);font.setBold(true);item->setFont(0,font);
        item->setExpanded(expanded.contains(title) || (first && title=="Levels"));
    }
    groups[{}]=sections["Levels"];
    for(const auto &path:groupsOf(layoutData)) {
        auto *parent=groups.value(parentOf(path),groups.value({}));
        auto *item=row(parent,path.section('/',-1),{{"kind","group"},{"group",path}},Mark::Group);
        item->setData(0,Qt::UserRole+1,"group/"+path);
        item->setExpanded(expanded.contains("group/"+path) || first);
        groups[path]=item;
    }
    QTreeWidgetItem *active=nullptr;
    for(auto raw:items) {
        auto data=raw.toObject();
        auto text=data["name"].toString(),kind=data["kind"].toString(),room=data["room"].toString();
        auto *parent=sections.value(data["section"].toString(),root);
        if(kind=="level") {
            parent=groups.value(data["group"].toString(),groups.value({}));
            if(room==opening)text+="  ·  Opening";
        } else if(kind=="adventure" && data["mode"]==4)text+="  ·  "+label(room);
        else if(!room.isEmpty())text+="  ·  "+label(room)+"  #"+QString::number(data["index"].toInt()+1);
        else if(data.contains("flowId"))text+="  ·  "+data["flowId"].toString();
        else if(data.contains("type"))text+="  ·  "+data["type"].toString();
        auto *item=row(parent,text,data,kind=="level"?Mark::Floor:kind=="flow"?Mark::Link:kind=="music" || kind=="sound"?Mark::Music:Mark::List);
        if(kind=="cutscene")item->setIcon(0,studio_icons::commandIcon("Cutscene Editor"));
        if(kind=="level" && room==current) {
            active=item;
            auto font=item->font(0);font.setBold(true);item->setFont(0,font);
            item->setForeground(0,palette().highlight());
            for(auto *ancestor=item->parent();ancestor;ancestor=ancestor->parent())ancestor->setExpanded(true);
        }
    }
    for(auto *item:sections)if(item->childCount()==0)item->setHidden(true);
    tree->noMatches=new QTreeWidgetItem(tree,{"No matches. Clear the search."});
    tree->noMatches->setFlags(Qt::NoItemFlags);
    tree->setCurrentItem(active);
    filter();
}

void ProjectExplorer::filter() {
    const auto needle=search->text().trimmed();
    std::function<bool(QTreeWidgetItem*,bool)> visit=[&](QTreeWidgetItem *item,bool all){
        bool match=all || item->text(0).contains(needle,Qt::CaseInsensitive) ||
            (!manifest.isEmpty() && dataOf(item)["room"].toString().contains(needle,Qt::CaseInsensitive));
        bool show=match;
        for(int i=0;i<item->childCount();++i)show=visit(item->child(i),match) || show;
        if(!item->childCount() && dataOf(item)["kind"]=="section")show=false;
        item->setHidden(!show);
        if(item->childCount()) {
            const auto prior=item->data(0,Qt::UserRole+2);
            if(!needle.isEmpty()) {
                if(!prior.isValid())item->setData(0,Qt::UserRole+2,item->isExpanded());
                if(show)item->setExpanded(true);
            } else if(prior.isValid()) {
                item->setExpanded(prior.toBool());
                item->setData(0,Qt::UserRole+2,{});
            }
        }
        return show;
    };
    bool found=false;
    for(int i=0;i<tree->topLevelItemCount();++i) {
        auto *item=tree->topLevelItem(i);
        if(item!=tree->noMatches)found=visit(item,false) || found;
    }
    if(tree->topLevelItemCount())tree->noMatches->setHidden(found);
    if(tree->currentItem() && tree->currentItem()->isHidden())tree->setCurrentItem(nullptr);
    if(needle.isEmpty() && !tree->currentItem())for(QTreeWidgetItemIterator it(tree);*it;++it) {
        if(dataOf(*it)["active"].toBool()){tree->setCurrentItem(*it);break;}
    }
    updateRemove();
}
void ProjectExplorer::updateRemove() {
    const auto item=dataOf(tree->currentItem());
    const auto kind=item["kind"].toString(),room=item["room"].toString();
    const bool prop=kind=="prop" && room==current && item["selectable"].toBool();
    const bool level=kind=="level" && !manifest.isEmpty() && room!=current && room!=opening;
    remove->setEnabled(prop || level || kind=="group");
    QString tip="Choose an object in the current level, a group or an unused level.";
    if(prop)tip="Remove this object from the current level. Keep its library asset.";
    else if(kind=="group")tip="Remove the group and keep its contents.";
    else if(level)tip="Move an unused level to recovery.";
    else if(adventure)tip="Keep the opening room. Remove room entries in the Adventure workspace.";
    else if(kind=="level")tip=room==current?"Open another level before removing this one.":"Set another opening scene first.";
    else if(kind=="prop")tip=item["blocked"].toString("Open this object's level first.");
    remove->setToolTip(tip);
}

QStringList ProjectExplorer::destinations(const Obj &item) const {
    const auto group=item["group"].toString();
    const bool movingGroup=item["kind"]=="group";
    QStringList choices{""};
    choices+=groupsOf(layoutData);
    choices.removeAll(movingGroup?parentOf(group):group);
    if(movingGroup) {
        const auto all=groupsOf(layoutData);
        int depth=0;
        for(const auto &path:all)if(inside(path,group))depth=qMax(depth,int(path.count('/')-group.count('/')));
        choices.removeIf([&](const QString &g){
            const auto target=join(g,group.section('/',-1));
            return inside(g,group) || all.contains(target,Qt::CaseInsensitive) || target.count('/')+depth>=12;
        });
    }
    return choices;
}

void ProjectExplorer::showMenu(Obj item,QPoint position,bool tab) {
    QMenu menu(this);
    auto option=[&](QString text,QString action){
        return menu.addAction(text,this,[this,item,action]{command(action,item);});
    };
    const auto kind=item.value("kind").toString(),room=item.value("room").toString();
    const bool standalone=manifest.isEmpty();
    const bool level=kind=="level",group=kind=="group";
    const bool active=room==current;
    if(kind.isEmpty()) {
        if(standalone) {
            option("Create project from current level…","create");
            option("Open scene or project…","openFile");
        } else {
            if(!undo.isEmpty())option("Undo organization","undo");
            if(!redo.isEmpty())option("Redo organization","redo");
        }
        option("Refresh project","refresh");
    } else if(level || group || kind=="levels") {
        if(level && !active)option("Open level","open");
        if(tab && opened.size()>1)option("Close tab","close");
        if(level && active && tileAssets->isVisible())option("Asset Library","tileAssets");
        if(level && active && addAsset->isVisible())option("Add Asset","asset");
        if(standalone) {
            option("Create project from current level…","create");
            option("Open scene or project…","openFile");
        } else if(level || group) {
            if(level)option("Duplicate level…","duplicate");
            if(level && room!=opening && !projectInfo(manifest)["king"].toBool())option("Set as opening scene","opening");
            option("Rename…","rename");
            if(!destinations(item).isEmpty())option("Move to group…","choose");
            if(group)option("Remove group…","remove");
            else if(!active && room!=opening)option("Remove Level…","remove");
        }
        if(!tab) {
            menu.addSeparator();
            option("New level…","new");
            option("New group…","addGroup");
        }
    } else {
        const auto blocked=item.value("blocked").toString();
        if(!blocked.isEmpty())menu.addAction(blocked)->setEnabled(false);
        else if(kind=="prefab" && !addAsset->isVisible())menu.addAction("Open a 3D room to insert a prefab")->setEnabled(false);
        else if(kind=="model" && !addAsset->isVisible())option("Show in Project Assets","assets");
        else if(auto label=openLabel(kind);!label.isEmpty())option(label,"open");
        if(tileAssets->isVisible() && item["type"]=="sprite")option("Open in Asset Library","tileAssets");
        if(kind=="model" && blocked.isEmpty())
            menu.addAction("Create 2D animation…",this,[this,id=item["assetId"].toString()]{
                sprites::openProjectModel(this,QFileInfo(manifest).absoluteDir(),id);
            });
        if(kind=="adventure" && blocked.isEmpty()) {
            auto direct=[&](QString label,QString editor) {
                menu.addAction(label,this,[this,item,editor]() mutable {
                    item["editor"]=editor;
                    command("open",item);
                });
            };
            if(item["mode"]==2 || item["mode"]==3) {
                direct("Edit sprite and animation…","sprite");
                if(item["mode"]==2)direct("Character motion…","motion");
                auto frames=item.value("frames").toArray();
                if(!frames.isEmpty()) {
                    auto *picker=menu.addMenu("Edit frame");
                    for(int i=0;i<frames.size();++i) {
                        auto label=frames.at(i).toString().replace("&","&&");
                        picker->addAction(QString::number(i+1)+(label.isEmpty()?QString():" · "+label),
                            this,[this,item,i]() mutable {
                                item["editor"]="sprite";item["frame"]=i;
                                command("open",item);
                            });
                    }
                }
                direct("Interaction and nodes…","interaction");
            } else if(item["mode"]==0) {
                direct("Edit action nodes","nodes");
                auto *lines=menu.addMenu("Edit dialogue");
                auto *shots=menu.addMenu("Edit cutscene");
                auto labels=item.value("choices").toArray();
                for(int r=0;r<labels.size();++r)
                    shots->addAction(QString::number(r+1)+" · "+labels.at(r).toString().replace("&","&&"),
                        this,[this,item,r]() mutable {
                            item["editor"]="cinematic";item["rule"]=r;command("open",item);
                        });
                for(int r=0;r<labels.size();++r)
                    lines->addAction(QString::number(r+1)+" · "+labels.at(r).toString().replace("&","&&"),
                        this,[this,item,r]() mutable {
                            item["editor"]="dialogue";item["rule"]=r;command("open",item);
                        });
            }
            if(item["mode"]==4)direct("Edit opening and endings…","story");
            direct("Bitmap Font Designer","font");
            if(active && item["mode"]!=4)direct("Remove adventure entry…","remove");
            if(active && item["mode"]==4 && item["index"]!=0)direct("Remove story…","remove");
        }
        if(kind=="prop" && blocked.isEmpty()) {
            if(item.value("objectNodes").toBool())option("Open Node Editor","nodes");
            option("Edit Asset…","editAsset");
            if(item["renderSprite"].toBool())option("Create 2D animation…","renderSprite");
            if(active) {
                menu.addSeparator();
                option("Duplicate object","duplicateProp");
                option("Remove object…","remove");
            }
        }
        if(item.contains("nodeId")) {
            option("Show in Node Editor","locate");
            option("Edit Code","code");
        }
        if(item.contains("flowId"))option("Show in Game Flow","locate");
        if(item.contains("assetId") && kind!="assets" && (kind!="model" || addAsset->isVisible()))
            option("Show in Project Assets","assets");
        if(!room.isEmpty() && !active)option("Open owning level","level");
    }
    if(kind=="section" || kind=="levels" || group) {
        auto *row=tree->currentItem();
        if(row && row->childCount() && dataOf(row)==item) {
            const bool expand=!row->isExpanded();
            menu.addAction(expand?"Expand":"Collapse",this,[this,item,expand]{
                auto *target=tree->currentItem();
                if(target && dataOf(target)==item)target->setExpanded(expand);
            });
        }
    }
    if(!menu.isEmpty())menu.exec(position);
}

void ProjectExplorer::command(QString action,Obj item) {
    auto kind=item["kind"].toString(),room=item["room"].toString(),group=item["group"].toString();
    if(action=="refresh"){refresh();return;}
    if(action=="remove" && kind!="group" && kind!="level" && kind!="prop")return;
    if(action=="remove" && kind=="level" && (room==opening || room==current))return;
    if(action=="rename" || action=="move" || action=="choose" || action=="undo" || action=="redo" ||
       (action=="addGroup" && !manifest.isEmpty()) || (action=="remove" && kind=="group")) {
        if(manifest.isEmpty())return;
    } else {
        run(action,item);
        return;
    }
    if(action!="addGroup" && action!="undo" && action!="redo" && kind!="group" && kind!="level")return;
    auto submit=[this,kind,room,group,project=manifest](QString action,Obj request) mutable ->QString{
        if(project!=manifest)return "Project changed. Reopen this command.";
        if(action=="rename" || action=="move" || action=="removeGroup") {
            if(kind=="group")request["group"]=group;
            else request["room"]=room;
        }
        request["operation"]=action;
        request["confirm"]=true;
        Obj result;
        const auto issue=organize(request,result);
        if(!issue.isEmpty())return issue;
        if(action!="addGroup" && action!="rename" && action!="move")return {};
        if(action=="addGroup" || kind=="group") {
            auto parent=action=="rename"?parentOf(group):request["parent"].toString();
            group=join(parent,action=="move"?group.section('/',-1):request["name"].toString());
            room.clear();
        }
        search->clear();
        for(QTreeWidgetItemIterator it(tree);*it;++it) {
            const auto data=dataOf(*it);
            if(room.isEmpty() ? data["kind"]=="group" && data["group"]==group : data["kind"]=="level" && data["room"]==room) {
                for(auto *p=(*it)->parent();p;p=p->parent())p->setExpanded(true);
                tree->setCurrentItem(*it);
                tree->scrollToItem(*it);
                break;
            }
        }
        return {};
    };
    if(action=="addGroup" || action=="rename") {
        const auto initial=action=="addGroup"?QString():kind=="group"?group.section('/',-1):label(room);
        draft_input::text(this,action=="addGroup"?"New group":"Rename",
            action=="rename" && kind=="level"?"Level display name (keeps the file and links)":"Group name",
            initial,[=](QString text) mutable ->QString{
                if(action=="rename" && kind=="level" && label(room)!=initial)return "Level changed. Reopen Rename.";
                Obj request{{"name",text}};
                if(action=="addGroup")request["parent"]=group;
                return submit(action,request);
            });
        return;
    }
    if(action=="choose") {
        const auto groups=destinations(item);
        if(groups.isEmpty())return;
        QStringList choices;
        for(const auto &g:groups)choices<<(g.isEmpty()?"Levels":"Levels / "+g);
        draft_input::choice(this,"Move to group","Destination",choices,0,[=](QString,int row) mutable ->QString{
            if(!destinations(item).contains(groups[row]))return "Destination changed. Choose another group.";
            return submit("move",{{"parent",groups[row]}});
        });
        return;
    }
    if(action=="remove") {
        if(QMessageBox::question(this,"Remove group","Remove “"+group+"” and move its contents up one level?",
           QMessageBox::Yes|QMessageBox::Cancel,QMessageBox::Cancel)!=QMessageBox::Yes)return;
        action="removeGroup";
    }
    Obj request;
    if(action=="move")request["parent"]=item["parent"];
    const auto issue=submit(action,request);
    if(!issue.isEmpty())QToolTip::showText(tree->mapToGlobal(tree->rect().center()),issue,tree);
}
