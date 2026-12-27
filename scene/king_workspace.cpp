#include "king_workspace.hpp"
#include "sprite_file.hpp"
#include <QCheckBox>
#include "sprite_studio.hpp"
#include "king.hpp"
#include "canvas_feedback.hpp"
#include <QComboBox>
#include <QListWidget>
#include <QToolBar>
#include <QDragEnterEvent>
#include <QMimeData>
#include <QDir>
#include <QImageReader>
#include <QFileDialog>
#include <QShortcut>
#include <QToolButton>
#include "studio_tools.hpp"
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QJsonArray>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSpinBox>
#include <QSplitter>
#include <QTextBrowser>
#include <QTreeWidget>
#include <QTimer>

namespace king {
namespace {
using Array=QJsonArray;
enum Section { Interactions, Scenery, Cast, Props, Story };
const QStringList actors={"King Reginald","King Reginald","Fumbleworth","Sir Render","Nigel",
    "Bernard","Keith","Royal dog","Dr Mortis","Lady of the Lake"};
QString actorLabel(bool blank,int id,bool variant=false) {
    if(blank)return QString("Character %1").arg(id-5);
    auto label=actors.value(id-6);
    if(variant && (id==6 || id==7))label+=id==6?" · living":" · skeleton";
    return label;
}
QString castLabel(bool blank,const Array &row,bool distinguish=false) {
    auto fallback=actorLabel(blank,row.at(0).toInt());
    auto name=row.at(3).toString();
    if(name.isEmpty() || !blank)return fallback;
    return distinguish?name+" · "+fallback:name;
}
QImage actorPreview(const QString &manifest,bool blank,int id) {
    if(blank) {
        // An editor-only handle keeps undrawn characters draggable.
        QImage image(44,56,QImage::Format_ARGB32);
        image.fill(QColor(21,34,48,150));
        QPainter p(&image);
        p.setPen(QPen(QColor("#99daca"),1,Qt::DashLine));
        p.drawRect(0,0,43,55);
        p.drawText(image.rect(),Qt::AlignCenter,QString::number(id-5));
        return image;
    }
    QString issue;
    const auto file=QString("cast%1.png").arg(id);
    auto sprite=readGraphic(manifest,file,issue);
    return sprite.isNull()?QImage(":/examples/King/assets/graphics/"+file):sprite;
}
const QStringList keys={"spots","look","cast","props","hints"};
QString identity(int mode,int i) {return keys[mode]+":"+QString::number(i);}
void updatePlacement(QJsonObject &draft,int mode,int index,bool removing=false) {
    auto key=identity(mode,index);
    auto spots=draft["spots"].toArray();
    for(int s=0;s<spots.size();++s) {
        auto spot=spots[s].toObject();
        auto owner=spot.value("owner").toString();
        int i=owner.section(':',1).toInt();
        if(owner==key) {
            if(removing) spot.remove("owner");
            else spot["x"]=qBound(12,draft[keys[mode]].toArray().at(index).toArray().at(1).toInt(),308);
        } else if(removing && owner.startsWith(keys[mode]+":") && i>index)spot["owner"]=identity(mode,i-1);
        spots[s]=spot;
    }
    draft["spots"]=spots;
    if(!removing || !draft.contains("clips"))return;
    auto clips=draft.value("clips").toObject();
    clips.remove(key);
    for(int i=index+1;i<=draft[keys[mode]].toArray().size();++i)
        if(clips.contains(identity(mode,i))) clips[identity(mode,i-1)]=clips.take(identity(mode,i));
    draft["clips"]=clips;
}
QString describeTokens(QString codes,bool effects,const QJsonArray &rooms) {
    QStringList result;
    for(auto word:codes.split(' ',Qt::SkipEmptyParts)) {
        if(word=="end") {result<<"Complete level";continue;}
        if(word.startsWith('@')) {
            QString name="missing room";
            for(auto raw:rooms) if(raw.toObject()["id"]==word.mid(1).toInt()) name=raw.toObject()["name"].toString();
            result<<"Go to "+name;
            continue;
        }
        bool negative=word.startsWith('-') || word.startsWith('!');
        if(negative) word.remove(0,1);
        bool item=word[0].isUpper();
        QString verb=effects ? (item ? (negative?"Remove ":"Give ") : (negative?"Clear flag ":"Set flag "))
                             : (item ? (negative?"Without ":"Carrying ") : (negative?"Flag off · ":"Flag on · "));
        result<<verb+word.replace('_',' ');
    }
    return result.isEmpty() ? (effects ? "No change" : "Always available") : result.join("  ·  ");
}
QString action(QString s) {
    return s.startsWith('*') ? "Use "+s.mid(1).replace('_',' ') : s;
}
QString html(QString s) {
    return s.toHtmlEscaped().replace('|',"<br>");
}
}

class Map final : public QWidget {
    QImage background;
    QList<QPair<QImage,QPoint>> characters;
    int propCount=0;
    QRect frame() const {
        auto size=QSize(320,240).scaled(this->size(),Qt::KeepAspectRatio);
        return QRect(QPoint((width()-size.width())/2,(height()-size.height())/2),size);
    }
    QPoint pixel(QPoint p) const {
        auto f=frame();
        return f.topLeft()+QPoint(p.x()*f.width()/320,p.y()*f.height()/240);
    }
    QRect spriteRect(const QImage &image,QPoint at) const {
        return QRect(pixel(at),pixel(at+QPoint(image.width(),image.height())));
    }
    void paintDrop(QPainter &p) const {
        if(!placing)return;
        const auto zone=castDrop?QRect(pixel({16,96}),pixel({304,234})):frame().adjusted(2,2,-2,-2);
        const bool valid=over && frame().contains(pointer);
        canvas_feedback::destination(p,zone,valid);
        if(!over)return;
        if(valid) {
            const auto feet=placement(pointer);
            const auto at=feet-QPoint(ghost.width()/2,ghost.height());
            p.save();
            p.setClipRect(frame());
            if(!ghost.isNull()) {
                const auto box=spriteRect(ghost,at);
                p.setOpacity(.72);p.drawImage(box,ghost);p.setOpacity(1);
                canvas_feedback::border(p,box,canvas_feedback::target);
            }
            p.setBrush(QColor("#162338"));p.setPen(QPen(canvas_feedback::target,2));
            p.drawEllipse(pixel(feet),5,5);
            p.restore();
        }
        canvas_feedback::hint(p,rect(),pointer,valid?"Place "+dragName:"Drop inside the room",valid);
    }
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.fillRect(rect(),QColor("#171720"));
        p.drawImage(frame(),background);
        p.save();
        p.setClipRect(frame());
        for(auto &[image,at]:characters)
            p.drawImage(spriteRect(image,at),image);
        if(!walking && selectedSprite>=0 && selectedSprite<characters.size()) {
            const auto &[image,at]=characters.at(selectedSprite);
            auto box=spriteRect(image,at).adjusted(-2,-2,2,2).intersected(frame().adjusted(2,2,-2,-2));
            canvas_feedback::border(p,box);
        }
        p.restore();
        p.setRenderHint(QPainter::Antialiasing);
        QFont font=p.font();
        font.setBold(true);
        font.setPixelSize(12);
        p.setFont(font);
        if(walking) {
            QRect band(pixel({0,walk[0].toInt()}),pixel({319,walk[1].toInt()}));
            p.fillRect(band,QColor(70,235,191,70));
            p.setPen(QPen(QColor("#84f5ed"),3));
            p.drawRect(band);
            QPoint start=pixel({walk[2].toInt(),walk[3].toInt()});
            p.setBrush(QColor("#102539"));
            p.drawEllipse(start,10,10);
            p.drawText(start+QPoint(15,4),"Start");
            return;
        }
        for(int i=0;i<points.size();++i) {
            auto pos=pixel(points[i]);
            bool on=i==selected;
            p.setPen(QPen(on ? QColor("#fff2bd") : QColor("#84f5ed"),2));
            p.setBrush(on ? QColor("#ffcf66") : QColor("#162338"));
            p.drawEllipse(pos,11,11);
            p.setPen(on ? QColor("#23152e") : Qt::white);
            p.drawText(QRect(pos-QPoint(11,11),QSize(22,22)),Qt::AlignCenter,QString::number(i+1));
        }
        if(selected>=0 && selected<points.size() && !selectionName.isEmpty()) {
            auto label=fontMetrics().elidedText(selectionName,Qt::ElideRight,frame().width()/2);
            auto at=pixel(points[selected]);
            int w=fontMetrics().horizontalAdvance(label)+12;
            QRect tag(qBound(frame().left(),at.x()-w/2,qMax(frame().left(),frame().right()-w)),
                      qMax(frame().top(),at.y()-38),w,21);
            p.fillRect(tag,QColor("#162338"));p.setPen(Qt::white);
            p.drawText(tag,Qt::AlignCenter,label);
        }
        paintDrop(p);
    }
public:
    QString selectionName;
    int selectedSprite=-1;
    bool placing=false,castDrop=false,over=false;
    QImage ghost;
    QPoint pointer;
    QString dragName;
    QPoint placement(QPoint pos) const {
        const auto at=logical(pos);
        return castDrop?QPoint(qBound(16,at.x(),304),qBound(96,at.y(),234)):
                        QPoint(qBound(0,at.x(),319),qBound(0,at.y(),239));
    }
    bool inside(QPoint p) const {return frame().contains(p);}
    void clearDrop(){placing=over=false;ghost={};update();}
    bool walking=false,blank=false;
    Array walk;
    QList<QPoint> points;
    int selected=-1;
    Map() {
        setMinimumSize(180,135);
        setObjectName("AdventureCanvas");
        setFocusPolicy(Qt::StrongFocus);
        setMouseTracking(true);
        setToolTip("Drag a sprite or marker. Click empty space to place an entry. Right-click for actions. Escape cancels a drag.");
    }
    void load(const QString &manifest,const QJsonObject &room) {
        blank=projectInfo(manifest)["blankAdventure"].toBool();
        characters.clear();
        walk=room["walk"].toArray();
        if(walk.isEmpty()) walk={191,234,42,215};
        QString issue;
        background=king::background(manifest,room,issue);
        auto resolved=room;
        sprites::resolveLinks(manifest,resolved);
        auto props=room["props"].toArray();
        propCount=props.size();
        for(auto raw:props) {
            auto row=raw.toArray();
            auto image=propImage(manifest,row[0].toString(),issue);
            image=firstFrame(resolved,identity(Props,characters.size()),image);
            characters.append({image,{row[1].toInt()-image.width()/2,row[2].toInt()-image.height()}});
        }
        for(auto raw:room["cast"].toArray()) {
            auto sprite=actorPreview(manifest,blank,raw.toArray()[0].toInt());
            sprite=firstFrame(room,identity(Cast,characters.size()-propCount),sprite);
            characters.append({sprite,{}});
        }
        position(room["cast"].toArray());
    }
    QPoint logical(QPoint at) const {
        auto f=frame();
        return {qRound((at.x()-f.x())*320.0/f.width()),qRound((at.y()-f.y())*240.0/f.height())};
    }
    QList<int> actorsAt(QPoint mouse) const {
        QList<int> found;
        for(int i=characters.size()-1;i>=0;--i) {
            const auto &sprite=characters[i];
            auto p=logical(mouse)-sprite.second;
            if(sprite.first.rect().contains(p) && qAlpha(sprite.first.pixel(p))>64)found<<i;
        }
        return found;
    }
    int spriteMode(int i) const {return i<propCount?Props:Cast;}
    int spriteIndex(int i) const {return i<propCount?i:i-propCount;}
    void moveActor(int mode,int i,QPoint pos) {
        auto &sprite=characters[i+(mode==Cast?propCount:0)];
        sprite.second=pos-QPoint(sprite.first.width()/2,sprite.first.height());
    }
    void position(Array cast) {
        for(int i=0;i<cast.size();++i) {
            auto row=cast[i].toArray();
            auto &sprite=characters[i+propCount];
            sprite.second={row[1].toInt()-sprite.first.width()/2,row[2].toInt()-sprite.first.height()};
        }
    }
    QList<int> hits(QPoint mouse) const {
        QList<int> result;
        for(int i=0;i<points.size();++i)
            if(QLineF(mouse,pixel(points[i])).length()<=13) result<<i;
        return result;
    }
};

Workspace::Workspace(const QJsonObject &source,const QString &manifest,Apply commit,QWidget *parent)
    :QWidget(parent),room(source),apply(std::move(commit)),manifest(manifest) {
    auto split=new QSplitter(this);
    auto layout=new QVBoxLayout(this);
    layout->setContentsMargins(6,6,6,6);
    layout->addWidget(split);
    auto left=new QWidget(split);
    auto column=new QVBoxLayout(left);
    column->setContentsMargins(0,0,0,0);
    map=new Map;
    map->installEventFilter(this);
    map->setAcceptDrops(true);
    column->addWidget(map,3);
    detail=new QTextBrowser;
    detail->setAccessibleName("How this works");
    column->addWidget(detail,1);
    detail->setMinimumHeight(72);
    auto *artwork=new canvas_feedback::Source<QListWidget>;
    palette=artwork;
    artwork->previewDrag=[this](bool starting){
        map->clearDrop();
        auto *item=palette->currentItem();
        if(!starting || !item || !(item->flags()&Qt::ItemIsEnabled))return;
        map->placing=true;
        map->castDrop=section->currentIndex()==Cast;
        map->dragName=item->text();
        map->ghost=item->data(Qt::UserRole+1).value<QImage>();
        map->update();
    };
    palette->setAccessibleName("Room artwork");
    palette->setFlow(QListView::LeftToRight);
    palette->setViewMode(QListView::IconMode);
    palette->setWrapping(false);
    palette->setMovement(QListView::Static);
    palette->setDragEnabled(true);
    palette->setDragDropMode(QAbstractItemView::DragOnly);
    palette->setIconSize({52,52});
    palette->setGridSize({110,78});
    palette->setFixedHeight(104);
    palette->hide();
    column->addWidget(palette);
    auto right=new QWidget(split);
    column=new QVBoxLayout(right);
    column->setContentsMargins(0,0,0,0);
    section=new QComboBox;
    section->setAccessibleName("Room contents");
    section->addItems({"Interactions","Look around","Characters","Prop sprites"});
    if(room.contains("intro")) section->addItem("Opening, endings and hints");
    column->addWidget(section);
    tree=new QTreeWidget;
    tree->setHeaderHidden(true);
    tree->setExpandsOnDoubleClick(false);
    tree->setIndentation(16);
    tree->setAccessibleName("Room entries");
    tree->setToolTip("Select an entry to see how it works. Double-click or press Shift+F10 to edit.");
    tree->setMinimumWidth(170);
    tree->installEventFilter(this);
    tree->viewport()->installEventFilter(this);
    column->addWidget(tree);
    entryButtons=new QWidget;
    column->addWidget(entryButtons);
    compactBar=new QToolBar("Room entries");
    compactBar->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Fixed);
    compactBar->hide();
    column->addWidget(compactBar);
    column=new QVBoxLayout(entryButtons);
    column->setContentsMargins(0,0,0,0);
    auto row=new QHBoxLayout;
    add=new QPushButton("Add…");
    remove=new QPushButton("Remove…");
    row->addWidget(add);
    row->addWidget(remove);
    column->addLayout(row);
    addActionButton=new QPushButton("Add action…");
    column->addWidget(addActionButton);
    spriteButton=new QPushButton("Sprite and animation…");
    interactionButton=new QPushButton("Interaction and nodes…");
    column->addWidget(spriteButton);
    column->addWidget(interactionButton);
    connect(spriteButton,&QPushButton::clicked,this,[this]{editSprite();});
    connect(interactionButton,&QPushButton::clicked,this,&Workspace::interaction);
    auto options=[this](QPoint p){
        auto item=palette->itemAt(p);
        if(!item || !(item->flags()&Qt::ItemIsEnabled))return;
        palette->setCurrentItem(item);
        QMenu m(this);
        m.addAction("Place "+item->toolTip()+"…",this,[this]{place({160,190});});
        m.exec(palette->viewport()->mapToGlobal(p));
    };
    palette->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(palette,&QWidget::customContextMenuRequested,this,options);
    for(auto key:{QKeySequence(Qt::Key_Menu),QKeySequence("Shift+F10")}) {
        auto shortcut=new QShortcut(key,palette);
        shortcut->setContext(Qt::WidgetShortcut);
        connect(shortcut,&QShortcut::activated,this,[this,options]{options(palette->visualItemRect(palette->currentItem()).center());});
    }
    connect(palette,&QListWidget::itemActivated,this,[this]{place({160,190});});
    connect(add,&QPushButton::clicked,this,[this]{addEntry({160,180});});
    connect(addActionButton,&QPushButton::clicked,this,[this]{addEntry({},true);});
    connect(remove,&QPushButton::clicked,this,&Workspace::removeEntry);
    auto button=new QPushButton("Edit selected…");
    column->addWidget(button);
    for(auto *b:{add,remove,button,addActionButton,spriteButton,interactionButton}) {
        auto *action=new QAction(b->text(),b);
        connect(action,&QAction::triggered,b,&QPushButton::click);
        compactBar->addAction(action);
    }
    {
        if(auto *more=compactBar->findChild<QToolButton*>("qt_toolbar_ext_button")) {
            more->setToolTip("More "+compactBar->windowTitle().toLower());
            more->setAccessibleName(more->toolTip());
            more->setArrowType(Qt::RightArrow);
            more->setFocusPolicy(Qt::StrongFocus);
        }
    }
    split->setChildrenCollapsible(false);
    split->setSizes({680,310});
    connect(button,&QPushButton::clicked,this,&Workspace::edit);
    connect(tree,&QTreeWidget::itemActivated,this,[this]{edit();});
    connect(section,&QComboBox::currentIndexChanged,this,[this]{
        currentTool.clear();
        palette->hide();
        map->walking=false;
        if(toolChanged)toolChanged({});
        tree->clear();
        refresh();
    });
    connect(tree,&QTreeWidget::currentItemChanged,this,[this,button]{
        button->setEnabled(tree->currentItem()!=nullptr);
        describe();
    });
    refresh();
    tool("Select");
}
void Workspace::refresh() {
    int mode=section->currentIndex();
    auto old=tree->currentItem();
    const bool first=!old;
    int index=old ? tree->indexOfTopLevelItem(old->parent()?old->parent():old) : 0;
    int child=old && old->parent() ? old->parent()->indexOfChild(old) : -1;
    tree->clear();
    drag=-1;
    QString issue;
    destinations=roomList(manifest,issue);
    map->load(manifest,room);
    add->setVisible(mode!=Story);
    add->setText(mode==Props?"Add sprite…":mode==Cast?"Add actor…":mode==Scenery?"Add look…":"Add spot…");
    remove->setVisible(mode!=Story);
    addActionButton->setVisible(mode==Interactions);
    map->points.clear();
    auto values=room[keys[mode]].toArray();
    if(mode==Story) {
        new QTreeWidgetItem(tree,{"Opening spell"});
        for(auto ending:{"Restoration","Royal trousers","King Keith"}) new QTreeWidgetItem(tree,{ending});
    }
    for(int i=0;i<values.size();++i) {
        auto row=values[i].toArray();
        auto spot=values[i].toObject();
        auto item=new QTreeWidgetItem(tree);
        QString name;
        if(mode==Interactions) {
            name=spot["name"].toString();
            for(auto raw:spot["rules"].toArray()) {
                auto result=raw.toArray().at(2).toString();
                if(result.contains('@') || result.split(' ').contains("end")){name+="  →";break;}
            }
            map->points.append({spot["x"].toInt(),qBound(map->walk[0].toInt(),217,map->walk[1].toInt())});
            for(auto r:spot["rules"].toArray()) {
                auto rule=r.toArray();
                auto entry=new QTreeWidgetItem(item,{action(rule[0].toString())});
                entry->setToolTip(0,describeTokens(rule[1].toString(),false,destinations)+"\n"+describeTokens(rule[2].toString(),true,destinations));
            }
            item->setExpanded(true);
        } else if(mode==Scenery) {
            name=row[2].toString();
            map->points.append({row[0].toInt(),row[1].toInt()});
        } else if(mode==Cast || mode==Props) {
            name=mode==Cast?castLabel(map->blank,row,true):QFileInfo(row[0].toString()).completeBaseName();
            map->points.append({row[1].toInt(),row[2].toInt()});
        } else name="Hint · "+row[1].toString();
        item->setText(0,QString::number(i+1)+"   "+name);
        item->setToolTip(0,name);
    }
    auto item=tree->topLevelItem(qMin(index,tree->topLevelItemCount()-1));
    if(first && mode==Interactions) child=room.contains("intro") ? 1 : 0;
    tree->setCurrentItem(item && child>=0 && child<item->childCount() ? item->child(child) : item);
    describe();
}
void Workspace::describe() {
    auto item=tree->currentItem();
    int mode=section->currentIndex();
    int index=tree->indexOfTopLevelItem(item && item->parent()?item->parent():item);
    map->selected=index;
    map->selectionName=mode==Cast && map->blank && tree->currentItem()?tree->currentItem()->toolTip(0):QString();
    map->selectedSprite=-1;
    if(index>=0 && (mode==Cast || mode==Props))
        map->selectedSprite=index+(mode==Cast?room["props"].toArray().size():0);
    if(index>=0 && mode==Interactions) {
        const auto owner=room["spots"].toArray().at(index).toObject()["owner"].toString();
        if(owner.startsWith("cast:") || owner.startsWith("props:"))
            map->selectedSprite=owner.section(':',1).toInt()+(owner.startsWith("cast:")?room["props"].toArray().size():0);
    }
    remove->setEnabled(item && (!item->parent() || item->parent()->childCount()>1));
    remove->setToolTip(remove->isEnabled()?"Remove the selected entry from this room":"Keep one action per interaction. Remove the parent to remove the whole interaction.");
    bool placed=mode==Cast || mode==Props;
    for(auto button:{spriteButton,interactionButton}) {
        button->setVisible(placed);
        button->setEnabled(item!=nullptr);
    }
    addActionButton->setEnabled(item);
    for(auto *action:compactBar->actions()) {
        auto *button=qobject_cast<QPushButton*>(action->parent());
        if(!button)continue;
        action->setText(button->text());
        action->setVisible(!button->isHidden());
        action->setEnabled(button->isEnabled());
        action->setToolTip(button->toolTip().isEmpty()?button->text():button->toolTip());
    }
    if(selectionChanged && (item || !tree->topLevelItemCount()))selectionChanged();
    map->update();
    auto text="<b>"+html(room["name"].toString())+" &nbsp; / &nbsp; ";
    if(!item) {
        const bool start=map->blank && mode==Interactions && room["background"].toString().isEmpty()
            && room["cast"].toArray().isEmpty() && room["props"].toArray().isEmpty() && room["clips"].toObject().isEmpty();
        detail->setHtml(text+section->currentText()+"</b><p>"+(start ?
            "Choose <b>Background</b> to import a room image or <b>Player animation</b> to draw your first character. Press F5 to play this room." :
            "Click in the room to place an entry. Drag it to adjust its position.")+"</p>");
        return;
    }
    text+=html(item->text(0))+"</b>";
    auto value=mode==Story && index<4 ? QJsonValue() : room[keys[mode]].toArray().at(mode==Story?index-4:index);
    auto row=value.toArray();
    if(mode==Interactions) {
        auto spot=value.toObject();
        text+=" &nbsp; · &nbsp; "+html(spot["name"].toString())+" &nbsp; · &nbsp; X "+QString::number(spot["x"].toInt());
        if(item->parent()) {
            auto rule=spot["rules"].toArray()[item->parent()->indexOfChild(item)].toArray();
            text+="<br><b>Requires</b> &nbsp; "+html(describeTokens(rule[1].toString(),false,destinations))+
                "<br><b>Result</b> &nbsp; "+html(describeTokens(rule[2].toString(),true,destinations))+"<br>"+html(rule[3].toString());
        } else text+="<p>Enter targets the nearest interaction within 24 pixels. Select an action below this entry to see what it changes.</p>";
    } else if(mode==Scenery) {
        text+="<br>";
        text+="<b>Look</b> &nbsp; "+html(row[3].toString());
        if(row.size()>4) text+="<p><b>Look again</b> &nbsp; "+html(row[4].toString())+"</p>";
    } else if(mode==Cast) {
        if(!map->blank)text+=QString("<br>cast%1.png").arg(row[0].toInt());
        text+=QString("<br>Feet at %1, %2<p>Drag to move. Choose Sprite and animation to paint poses, or Interaction and nodes to add speech.</p>")
            .arg(row[1].toInt()).arg(row[2].toInt());
    } else if(mode==Props) text+="<br>"+html(row[0].toString())+"<p>Drag the image to move it. Use Interaction and nodes to add a walk-up action.</p>";
    else if(index<4) text+="<br>"+html(index?room["endings"].toArray()[index-1].toString():room["intro"].toString());
    else text+="<br>"+html(describeTokens(row[0].toString(),false,destinations))+"<p>"+html(row[1].toString())+"<br>"+html(row[2].toString())+"</p>";
    detail->setHtml(text);
}
void Workspace::choose(int index) {
    tree->setCurrentItem(tree->topLevelItem(index));
}
void Workspace::menu(QPoint screen) {
    auto item=tree->currentItem();
    if(!item) return;
    QMenu menu(this);
    menu.addAction("Edit "+QString(item->text(0)).replace("&","&&")+"…",this,&Workspace::edit);
    if(section->currentIndex()==Cast || section->currentIndex()==Props) {
        menu.addAction("Edit sprite and animation…",spriteButton,&QPushButton::click);
        menu.addAction("Interaction and nodes…",interactionButton,&QPushButton::click);
    }
    if(section->currentIndex()==Interactions) menu.addAction("Add action…",addActionButton,&QPushButton::click);
    if(section->currentIndex()==Interactions) menu.addAction("Edit action nodes",this,[this]{showNodes();});
    if(section->currentIndex()!=Story && remove->isEnabled()) menu.addAction("Remove entry…",this,&Workspace::removeEntry);
    menu.exec(screen);
}
bool Workspace::eventFilter(QObject *obj,QEvent *event) {
    if(obj==map && event->type()==QEvent::DragLeave) {
        map->over=false;map->update();return true;
    }
    if(obj==map && (event->type()==QEvent::DragEnter || event->type()==QEvent::DragMove || event->type()==QEvent::Drop)) {
        auto drop=static_cast<QDropEvent*>(event);
        if(drop->source()!=palette || !map->placing)return false;
        map->pointer=drop->position().toPoint();
        map->over=true;
        map->update();
        const bool valid=map->inside(map->pointer);
        // Accept entry through the letterbox so subsequent movement into the room arrives.
        if(valid || event->type()==QEvent::DragEnter) {
            drop->setDropAction(Qt::CopyAction);
            drop->accept();
        } else drop->ignore();
        if(event->type()==QEvent::Drop) {
            auto at=map->placement(map->pointer);
            map->clearDrop();
            if(valid)place(at);
        }
        return true;
    }
    if(obj==map && map->walking && (event->type()==QEvent::MouseButtonPress ||
       (handle>=0 && (event->type()==QEvent::MouseMove || event->type()==QEvent::MouseButtonRelease)))) {
        auto mouse=static_cast<QMouseEvent*>(event);
        auto at=map->logical(mouse->position().toPoint());
        auto &w=map->walk;
        if(event->type()==QEvent::MouseButtonPress) {
            if(mouse->button()!=Qt::LeftButton)return false;
            map->setFocus();
            handle=QLineF(at,QPoint(w[2].toInt(),w[3].toInt())).length()<13?2:
                   qAbs(at.y()-w[0].toInt())<qAbs(at.y()-w[1].toInt())?0:1;
            return true;
        }
        if(handle==0)w[0]=qBound(56,at.y(),w[1].toInt()-1);
        if(handle==1)w[1]=qBound(w[0].toInt()+1,at.y(),234);
        if(handle==2)w[2]=qBound(22,at.x(),298);
        w[3]=qBound(w[0].toInt(),handle==2?at.y():w[3].toInt(),w[1].toInt());
        map->update();
        if(event->type()==QEvent::MouseButtonRelease) {
            auto draft=room;
            draft["walk"]=w;
            handle=-1;
            commit(draft);
        }
        return true;
    }
    if(event->type()==QEvent::KeyPress) {
        auto k=static_cast<QKeyEvent*>(event);
        if(k->key()==Qt::Key_Escape && drag>=0) {refresh();return true;}
        if(k->key()==Qt::Key_Escape){tool("Select");return true;}
        if(k->key()==Qt::Key_Delete && section->currentIndex()!=Story && remove->isEnabled()) {removeEntry();return true;}
        if(k->key()==Qt::Key_Menu || (k->key()==Qt::Key_F10 && k->modifiers()==Qt::ShiftModifier)) {
            menu(tree->viewport()->mapToGlobal(tree->visualItemRect(tree->currentItem()).center()));
            return true;
        }
    }
    if(obj==map && drag>=0 && (event->type()==QEvent::MouseMove || event->type()==QEvent::MouseButtonRelease)) {
        auto point=anchor+map->logical(static_cast<QMouseEvent*>(event)->position().toPoint())-start;
        int mode=section->currentIndex();
        point.setX(qBound(mode==Cast?16:mode==Scenery?14:12,point.x(),mode==Cast?304:mode==Scenery?298:308));
        point.setY(mode==Interactions?anchor.y():qBound(mode==Cast?96:14,point.y(),mode==Cast?234:218));
        if(mode==Props) {
            point=anchor+map->logical(static_cast<QMouseEvent*>(event)->position().toPoint())-start;
            point={qBound(0,point.x(),319),qBound(0,point.y(),239)};
        }
        if(mode==Cast || mode==Props) map->moveActor(mode,drag,point);
        map->points[drag]=point;
        map->update();
        if(event->type()==QEvent::MouseButtonRelease) {
            auto draft=room;
            auto list=draft[keys[mode]].toArray();
            if(mode==Interactions) {
                auto spot=list[drag].toObject();
                spot["x"]=point.x();
                list[drag]=spot;
            } else {
                auto row=list[drag].toArray();
                int offset=mode==Scenery?0:1;
                row[offset]=point.x();
                row[offset+1]=point.y();
                list[drag]=row;
            }
            draft[keys[mode]]=list;
            if(mode==Cast || mode==Props)updatePlacement(draft,mode,drag);
            drag=-1;
            if(point!=anchor) commit(draft);
        }
        return true;
    }
    if(event->type()==QEvent::MouseButtonPress) {
        auto mouse=static_cast<QMouseEvent*>(event);
        auto pos=mouse->position().toPoint();
        auto screen=mouse->globalPosition().toPoint();
        bool right=mouse->button()==Qt::RightButton;
        if(obj==map) {
            auto hits=map->hits(pos);
            auto at=map->logical(pos);
            if(!QRect(0,0,320,240).contains(at)) return true;
            if(!right && !currentTool.isEmpty() && currentTool!="Select") {
                place(at);
                return true;
            }
            if(hits.isEmpty()) {
                auto sprites=map->actorsAt(pos);
                int actor=sprites.isEmpty()?-1:sprites.first();
                if(actor>=0 && !right) {
                    auto prior=currentTool;
                    section->setCurrentIndex(map->spriteMode(actor));
                    if(prior=="Select")tool(prior);
                    hits<<map->spriteIndex(actor);
                } else if(right) {
                    QMenu choices(this);
                    for(int sprite:sprites) {
                        auto mode=map->spriteMode(sprite);
                        int i=map->spriteIndex(sprite);
                        auto row=room[keys[mode]].toArray().at(i).toArray();
                        auto name=mode==Cast?castLabel(map->blank,row,true):QFileInfo(row[0].toString()).fileName();
                        choices.addAction(QString("Edit %1 · %2…").arg(i+1).arg(name.replace("&","&&")),
                            this,[this,mode,i]{section->setCurrentIndex(mode);choose(i);edit();});
                        choices.addAction("Edit sprite and animation · "+name+"…",this,[this,mode,i]{section->setCurrentIndex(mode);choose(i);editSprite();});
                        choices.addAction("Interaction and nodes · "+name+"…",this,[this,mode,i]{section->setCurrentIndex(mode);choose(i);interaction();});
                        choices.addAction("Remove "+name+"…",this,[this,mode,i]{section->setCurrentIndex(mode);choose(i);removeEntry();});
                    }
                    for(int i=0;i<4;++i) choices.addAction("Place "+section->itemText(i)+"…",this,[this,i,at]{section->setCurrentIndex(i);addEntry(at);});
                    choices.addAction("New sprite here…",this,[this,at]{createSprite(at);});
                    choices.addAction("Change background…",this,&Workspace::editBackground);
                    choices.exec(screen);
                    return true;
                } else if(currentTool.isEmpty() && section->currentIndex()!=Story) {addEntry(at);return true;}
            }
            if(hits.size()>1) {
                QMenu choices(this);
                for(int i:hits) choices.addAction((right?"Edit ":"Inspect ")+tree->topLevelItem(i)->text(0),
                    this,[this,i,right]{choose(i);if(right)edit();});
                choices.exec(screen);
            } else if(!hits.isEmpty()) {
                choose(hits.first());
                if(right) menu(screen);
                else {
                    if(section->currentIndex()==Interactions) {
                        auto owner=room["spots"].toArray().at(hits.first()).toObject()["owner"].toString();
                        if(!owner.isEmpty()) {
                            section->setCurrentIndex(owner.startsWith("cast:")?Cast:Props);
                            hits={owner.section(':',1).toInt()};
                            choose(hits.first());
                        }
                    }
                    drag=hits.first();
                    start=at;
                    anchor=map->points[drag];
                    map->setFocus();
                }
            }
            return true;
        }
        if(obj==tree->viewport() && right) {
            if(auto item=tree->itemAt(pos)) { tree->setCurrentItem(item);menu(screen); }
            return true;
        }
    }
    return QWidget::eventFilter(obj,event);
}
QJsonArray entries(const QJsonObject &room,const QString &manifest) {
    const bool blank=projectInfo(manifest)["blankAdventure"].toBool();
    Array result;
    for(int mode=Interactions;mode<=Props;++mode) {
        auto list=room[keys[mode]].toArray();
        for(int i=0;i<list.size();++i) {
            auto value=list.at(i);
            auto name=mode==Interactions ? value.toObject()["name"].toString() :
                      mode==Scenery ? value.toArray()[2].toString() : mode==Props ? QFileInfo(value.toArray()[0].toString()).completeBaseName() : castLabel(blank,value.toArray(),true);
            result.append(QJsonObject{{"mode",mode},{"index",i},{"name",name}});
        }
    }
    return result;
}

void Workspace::openEntry(const QJsonObject &entry) {
    for(auto raw:entries(room,manifest)) {
        auto value=raw.toObject();
        if(value["mode"]==entry["mode"] && value["index"]==entry["index"] && value["name"]==entry["name"]) {
            section->setCurrentIndex(value["mode"].toInt());
            choose(value["index"].toInt());
            if(entry["editor"]=="sprite")editSprite();
            else if(entry["editor"]=="interaction")interaction();
            else if(entry["editor"]=="nodes") {
                if(entry.contains("rule")) {
                    auto row=tree->currentItem()->child(entry["rule"].toInt());
                    if(row)tree->setCurrentItem(row);
                }
                showNodes();
            }
            else if(entry["editor"]=="remove")removeEntry();
            else edit();
            return;
        }
    }
    detail->setPlainText("The entry changed. Refresh Project Explorer.");
}

void Workspace::commit(QJsonObject draft) {
    auto issue=apply(draft);
    if(!issue.isEmpty()) {
        refresh();
        detail->setPlainText(issue);
    }
}

void Workspace::addEntry(QPoint point,bool action) {
    int mode=section->currentIndex();
    if(mode==Story)return;
    auto draft=room;
    auto list=draft[keys[mode]].toArray();
    int index=list.size(), child=-1;
    QString title;
    auto picked=palette->isHidden() || !palette->currentItem()?QVariant():palette->currentItem()->data(Qt::UserRole);
    if(mode==Interactions) {
        Array rule{"Examine","","",""};
        if(action) {
            index=map->selected;
            if(index<0)return;
            auto spot=list[index].toObject();
            auto rules=spot["rules"].toArray();
            child=rules.size();
            rules.append(rule);
            spot["rules"]=rules;
            list[index]=spot;
            title="Add action";
        } else {
            bool exit=currentTool=="Exit";
            if(exit) {
                rule[0]="Go through";
                rule[2]="end";
                for(auto raw:destinations) if(raw.toObject()["id"]!=room["id"]) {
                    rule[2]="@"+QString::number(raw.toObject()["id"].toInt());
                    break;
                }
            }
            list.append(QJsonObject{{"x",point.x()},{"name",exit?"Door":""},{"rules",Array{rule}}});
            title=exit?"Place exit":"Add interaction";
        }
    } else if(mode==Props) {
        list.append(Array{picked.toString(),point.x(),point.y()});
        title="Place prop sprite";
    } else if(mode==Cast) {
        QSet<int> used;
        for(auto raw:list) used.insert(raw.toArray().at(0).toInt());
        int id=6;
        while(used.contains(id)) ++id;
        if(id>15) {detail->setPlainText("All characters are in this room.");return;}
        if(picked.isValid())id=picked.toInt();
        if(used.contains(id)) {
            detail->setPlainText("Each character can appear once in a room. Select the existing character to move it or edit its poses.");
            return;
        }
        list.append(Array{id,point.x(),point.y()});
        title="Place character";
    } else {
        list.append(Array{point.x(),point.y(),"",map->blank?"Player: ":"Pip: "});
        title="Place scenery comment";
    }
    draft[keys[mode]]=list;
    form(draft,mode,index,child,title);

}

void Workspace::removeEntry() {
    auto item=tree->currentItem();
    auto mode=section->currentIndex();
    if(!item || mode==Story || !remove->isEnabled())return;
    auto draft=room;
    auto list=draft[keys[mode]].toArray();
    int index=map->selected;
    if(index<0 || index>=list.size())return;
    auto question="Remove "+item->text(0)+" from this room?";
    if(item->childCount()) question+=QString("\nThis removes its %1 actions.").arg(item->childCount());
    if(mode==Cast || mode==Props) question+="\nThis removes its local animation. Its source image and interactions stay available. Linked actions become independent hotspots.";
    if(QMessageBox::question(this,"Remove entry",question,QMessageBox::Yes|QMessageBox::Cancel,QMessageBox::Cancel)!=QMessageBox::Yes)return;
    if(item->parent()) {
        auto spot=list[index].toObject();
        auto rules=spot["rules"].toArray();
        rules.removeAt(item->parent()->indexOfChild(item));
        spot["rules"]=rules;
        list[index]=spot;
    } else list.removeAt(index);
    draft[keys[mode]]=list;
    if(mode==Interactions) {
        auto layout=draft["nodeLayout"].toObject();
        QJsonObject kept;
        for(auto k:layout.keys()) {
            int s=k.section(':',0,0).toInt(),r=k.section(':',1,1).toInt();
            if(s==index) {
                if(!item->parent())continue;
                int removed=item->parent()->indexOfChild(item);
                if(r==removed)continue;
                if(r>removed)--r;
            } else if(s>index && !item->parent())--s;
            kept[QString::number(s)+":"+QString::number(r)+":"+k.section(':',2)]=layout[k];
        }
        if(!kept.isEmpty())draft["nodeLayout"]=kept;
        else draft.remove("nodeLayout");
    }
    if(mode==Cast || mode==Props)updatePlacement(draft,mode,index,true);
    commit(draft);
}

void Workspace::editBackground() {
    auto &dialog=*new ToolForm(this);
    auto error=new QLabel;
    error->setWordWrap(true);
    error->setTextFormat(Qt::PlainText);
    dialog.setWindowTitle("Room background");
    auto layout=new QVBoxLayout(&dialog);
    auto combo=new QComboBox;
    combo->addItem("No image · studio backdrop","");
    QDir graphics(QFileInfo(manifest).absoluteDir().filePath("assets/graphics"));
    for(auto file:graphics.entryList({"*.png"},QDir::Files|QDir::NoSymLinks)) {
        auto relative="assets/graphics/"+file;
        if(QImageReader(graphics.filePath(file)).size()==QSize(320,240)) combo->addItem(file,relative);
    }
    auto original=room["background"].toString(QString("assets/graphics/room%1.png").arg(room["id"].toInt()));
    combo->setCurrentIndex(combo->findData(original));
    auto preview=new QLabel;
    preview->setFixedSize(320,240);
    auto load=new QPushButton("Import PNG…");
    layout->addWidget(combo);
    layout->addWidget(preview,0,Qt::AlignCenter);
    layout->addWidget(load);
    auto note=new QLabel("Imports are resized to 320 × 240 pixels. Choose No image to detach a background. Project Assets keeps the source.");
    note->setWordWrap(true);
    layout->addWidget(note);
    auto buttons=new QDialogButtonBox(QDialogButtonBox::Apply|QDialogButtonBox::Cancel);
    layout->addWidget(error);
    layout->addWidget(buttons);
    auto update=[=]{
        auto value=combo->currentData().toString();
        QString issue;
        QImage image;
        if(QDir::isAbsolutePath(value)) image=QImage(value).scaled(320,240);
        else image=king::background(manifest,{{"background",value}},issue);
        preview->setPixmap(QPixmap::fromImage(image));
        buttons->button(QDialogButtonBox::Apply)->setEnabled(!image.isNull() && combo->currentIndex()>=0);
    };
    connect(combo,&QComboBox::currentIndexChanged,&dialog,update);
    connect(load,&QPushButton::clicked,&dialog,[=,&dialog]{
        sprites::pickFile(&dialog,"Import room artwork","PNG images (*.png)",{},[=](QString path){
            if(path.isEmpty())return;
            auto draft=room;
            auto issue=importBackground(manifest,path,draft,true);
            if(!issue.isEmpty()) {error->setText(issue);return;}
            combo->addItem("Import · "+QFileInfo(path).fileName(),path);
            combo->setCurrentIndex(combo->count()-1);
        });
    });
    connect(buttons,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);
    connect(buttons->button(QDialogButtonBox::Apply),&QPushButton::clicked,&dialog,[=,&dialog,base=room]{
        if(base.value("background")!=room["background"] || base.value("id")!=room["id"]) {
            error->setText("Background changed. Reopen this tool.");return;
        }
        auto draft=room;
        auto value=combo->currentData().toString();
        QString issue;
        if(QDir::isAbsolutePath(value)) issue=importBackground(manifest,value,draft,false);
        else if(value!=original) draft["background"]=value;
        if(issue.isEmpty()) issue=apply(draft);
        if(issue.isEmpty()) dialog.accept();
        else error->setText(issue);
    });
    update();
    dialog.present();
}

void Workspace::edit() {
    auto item=tree->currentItem();
    if(!item) return;
    auto mode=section->currentIndex();
    auto key=keys[mode];
    int index=tree->indexOfTopLevelItem(item->parent()?item->parent():item);
    form(room,mode,index,item->parent()?item->parent()->indexOfChild(item):-1,"Edit "+item->text(0));
}
void Workspace::form(QJsonObject initial,int mode,int index,int child,QString title) {
    auto &dialog=*new ToolForm(this);
    auto error=new QLabel;
    error->setWordWrap(true);
    error->setTextFormat(Qt::PlainText);
    auto &draft=dialog.keep<QJsonObject>(initial);
    auto key=keys[mode];
    if(mode==Story) {
        key=index==0?"intro":index<4?"endings":"hints";
        index-=index<4?1:4;
    }
    auto &list=dialog.keep<Array>(draft.value(key).toArray());
    auto &row=dialog.keep<Array>(index<0?Array{}:list.at(index).toArray());
    auto &spot=dialog.keep<QJsonObject>(mode==Interactions?list.at(index).toObject():QJsonObject{});
    auto &rules=dialog.keep<Array>(spot.value("rules").toArray());
    if(child>=0) row=rules.at(child).toArray();
    dialog.setWindowTitle(title);
    auto form=new QFormLayout(&dialog);
    form->setRowWrapPolicy(QFormLayout::WrapLongRows);
    auto note=[&](QString text) {
        auto hint=new QLabel(text);
        hint->setWordWrap(true);
        hint->setTextFormat(Qt::PlainText);
        form->addRow(hint);
    };
    QList<std::function<void()>> read;
    auto line=[&](QString title,QJsonValueRef dest) {
        auto field=new QLineEdit(dest.toString());
        form->addRow(title,field);
        read.append([field,dest]() mutable {dest=field->text();});
        return field;
    };
    QToolButton *coordinates=nullptr;
    auto number=[&](QString title,QJsonValueRef dest,int low,int high) {
        if(!coordinates) {
            coordinates=new QToolButton;
            coordinates->setText("Position");
            coordinates->setToolTip("Drag in the room to position the entry, or expand to enter exact coordinates.");
            coordinates->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
            coordinates->setCheckable(true);
            coordinates->setArrowType(Qt::RightArrow);
            form->addRow(coordinates);
        }
        auto field=new QSpinBox;
        field->setRange(low,high);
        field->setValue(dest.toInt());
        form->addRow(title,field);
        form->setRowVisible(field,false);
        connect(coordinates,&QToolButton::toggled,&dialog,[=](bool visible){
            coordinates->setArrowType(visible?Qt::DownArrow:Qt::RightArrow);
            form->setRowVisible(field,visible);
        });
        read.append([field,dest]() mutable {dest=field->value();});
    };
    auto speech=[&](QString title,QJsonValueRef dest) {
        auto field=new QPlainTextEdit(dest.toString().replace('|','\n'));
        field->setMinimumWidth(155);
        field->setMaximumHeight(key=="intro"?350:138);
        form->addRow(title,field);
        read.append([field,dest]() mutable {dest=field->toPlainText().replace('\n','|');});
    };
    QComboBox *source=nullptr;
    auto actionFields=[&]{
        auto target=new QComboBox;
        target->setAccessibleName(title=="Place exit"?"Destination":"Then");
        if(title!="Place exit")target->addItem("Stay here","");
        for(auto value:destinations) {
            auto dest=value.toObject();
            target->addItem(dest["name"].toString()+"  ·  "+dest["path"].toString(),"@"+QString::number(dest["id"].toInt()));
        }
        target->addItem("Complete level / End game","end");
        auto effects=row[2].toString().split(' ',Qt::SkipEmptyParts);
        for(int i=0;i<effects.size();++i) if(effects[i].startsWith('@') || effects[i]=="end") {
            target->setCurrentIndex(target->findData(effects.takeAt(i)));
            break;
        }
        auto original=row[2].toString();
        auto originalIndex=target->currentIndex();
        row[2]=effects.join(' ');
        line("Action",row[0]);
        form->addRow(title=="Place exit"?"Destination":"Then",target);
        auto advanced=new QToolButton;
        advanced->setText("Advanced");
        advanced->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        advanced->setArrowType(Qt::RightArrow);
        advanced->setCheckable(true);
        form->addRow(advanced);
        auto conditions=line("Requires",row[1]);
        auto results=line("Results",row[2]);
        auto show=[=](bool visible){
            advanced->setArrowType(visible?Qt::DownArrow:Qt::RightArrow);
            form->setRowVisible(conditions,visible);
            form->setRowVisible(results,visible);
        };
        connect(advanced,&QToolButton::toggled,&dialog,show);
        show(false);
        if(!row[1].toString().isEmpty() || !effects.isEmpty())
            note(describeTokens(row[1].toString(),false,destinations)+"\n"+
                 describeTokens(row[2].toString(),true,destinations));
        read.append([&,original,originalIndex,effects,target]{
            if(originalIndex==target->currentIndex() && row[2].toString()==effects.join(' ')) row[2]=original;
            else row[2]=(row[2].toString()+" "+target->currentData().toString()).trimmed();
        });
        speech("Dialogue",row[3]);
    };
    if(child>=0) {
        note("Use Node Editor for individual steps. Conditions and results are optional.");
        actionFields();
    } else if(mode==Interactions) {
        line("Name",spot["name"]);
        auto link=new QComboBox;
        link->addItem("Independent hotspot","");
        for(int mode:{Cast,Props}) {
            int i=0;
            for(auto raw:draft.value(keys[mode]).toArray()) {
                auto src=raw.toArray().at(0);
                QString name=mode==Cast?castLabel(map->blank,raw.toArray(),true):QFileInfo(src.toString()).fileName();
                link->addItem(name+" · "+QString::number(i+1),identity(mode,i));
                ++i;
            }
        }
        link->setCurrentIndex(qMax(0,link->findData(spot.value("owner").toString())));
        form->addRow("Moves with",link);
        number("Walk to X",spot["x"],12,308);
        read.append([&,link]{
            auto key=link->currentData().toString();
            if(key.isEmpty())spot.remove("owner");
            else {
                spot["owner"]=key;
                auto row=draft[key.section(':',0,0)].toArray().at(key.section(':',1).toInt()).toArray();
                spot["x"]=qBound(12,row.at(1).toInt(),308);
            }
        });
        if(index>=room["spots"].toArray().size()) {
            child=0;
            row=rules.first().toArray();
            actionFields();
        }
    } else if(mode==Scenery) {
        line("Name",row[2]);
        number("Lens X",row[0],14,298);
        number("Lens Y",row[1],14,218);
        speech("Look",row[3]);
        if(row.size()>4) speech("Look again",row[4]);
    } else if(mode==Props) {
        source=new QComboBox;
        source->setIconSize({42,42});
        QDir folder(QFileInfo(manifest).absoluteDir().filePath("assets/graphics"));
        for(auto file:folder.entryList({"*.png"},QDir::Files|QDir::NoSymLinks)) {
            QString issue;
            auto path="assets/graphics/"+file;
            auto image=propImage(manifest,path,issue);
            if(!image.isNull()) source->addItem(QPixmap::fromImage(image),file,path);
        }
        if(row[0].toString().startsWith("sprite:")) {
            const auto path=row[0].toString();
            auto resolved=room;
            sprites::resolveLinks(manifest,resolved);
            auto image=firstFrame(resolved,identity(Props,index),{});
            source->insertItem(0,QPixmap::fromImage(image),QFileInfo(path).fileName()+" · drawn sprite",path);
        }
        source->setCurrentIndex(source->findData(row[0].toString()));
        form->addRow("Sprite",source);
        if(map->blank) {
            const auto pickup=row.at(3).toObject();
            auto item=new QLineEdit(pickup["item"].toString().replace('_',' '));
            item->setObjectName("AdventureItem");
            item->setPlaceholderText("Optional, e.g. Fuse");
            auto hide=new QCheckBox("Hide while carried");
            hide->setChecked(pickup["hide"].toBool(true));
            auto clear=new QPushButton("Remove item");
            form->addRow("Inventory item",item);
            form->addRow(hide,clear);
            auto toggle=[=]{
                bool on=!item->text().trimmed().isEmpty();
                clear->setEnabled(on);hide->setEnabled(on);
            };
            connect(item,&QLineEdit::textChanged,&dialog,toggle);
            connect(item,&QLineEdit::textChanged,error,&QLabel::clear);
            connect(clear,&QPushButton::clicked,item,&QLineEdit::clear);
            toggle();
            note("The first frame becomes the bag icon. Choose this item in a Give item step. Removing the item keeps the prop.");
            read.append([&row,item,hide]{
                auto name=item->text().simplified().replace(' ','_');
                if(row.size()>3)row.removeAt(3);
                if(name.isEmpty())return;
                name[0]=name.at(0).toUpper();
                row.append(QJsonObject{{"item",name},{"hide",hide->isChecked()}});
            });
        }
        auto load=new QPushButton("Import PNG…");
        form->addRow(load);
        connect(load,&QPushButton::clicked,&dialog,[=,&dialog]{
            sprites::pickFile(&dialog,"Import prop sprite","PNG images (*.png)",{},[=](QString path){
                if(path.isEmpty())return;
                QJsonObject result;
                auto issue=importBackground(manifest,path,result,true,true);
                if(!issue.isEmpty()) {error->setText(issue);return;}
                source->addItem(QPixmap(path),QFileInfo(path).fileName(),path);
                source->setCurrentIndex(source->count()-1);
            });
        });
        number("Centre X",row[1],0,319);
        number("Bottom Y",row[2],0,239);
    } else if(mode==Cast) {
        if(map->blank) {
            auto name=new QLineEdit(row.at(3).toString());
            name->setObjectName("AdventureActorName");
            name->setPlaceholderText("Optional speaker name");
            form->addRow("Name",name);
            read.append([&row,name]{
                if(row.size()>3)row.removeAt(3);
                if(!name->text().trimmed().isEmpty())row.append(name->text().trimmed());
            });
        }
        auto actor=new QComboBox;
        for(int id=6;id<=15;++id)
            actor->addItem(QPixmap::fromImage(actorPreview(manifest,map->blank,id)),actorLabel(map->blank,id,true),id);
        actor->setIconSize({42,48});
        actor->setCurrentIndex(row[0].toInt()-6);
        form->addRow("Character",actor);
        read.append([&,actor]{row[0]=actor->currentData().toInt();});
        number("Centre X",row[1],16,304);
        number("Feet Y",row[2],96,234);
    } else if(key=="intro") {
        note("Keep the 18 pages in sync with the opening animation.");
        speech("Opening",draft["intro"]);
    } else if(key=="endings") speech("Ending",list[index]);
    else {
        line("Requires",row[0]);
        line("First hint",row[1]);
        line("Second hint",row[2]);
    }
    if(dialog.findChild<QPlainTextEdit*>()) note("One page per line, up to 108 printable ASCII characters. Keep speaker names for the talking animation.");
    auto buttons=new QDialogButtonBox(QDialogButtonBox::Apply|QDialogButtonBox::Cancel);
    form->addRow(error);
    form->addRow(buttons);
    connect(buttons,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);
    connect(buttons->button(QDialogButtonBox::Apply),&QPushButton::clicked,&dialog,
            [=,&dialog,&draft,&row,&list,&spot,&rules,base=room]() mutable {
        if(room!=base) {error->setText("Room changed. Reopen this entry before applying.");return;}
        for(auto &get:read) get();
        if(source) {
            auto path=source->currentData().toString();
            if(path.isEmpty()) {error->setText("Choose a sprite.");return;}
            if(QDir::isAbsolutePath(path)) {
                QJsonObject result;
                auto issue=importBackground(manifest,path,result,false,true);
                if(!issue.isEmpty()) {error->setText(issue);return;}
                path=result["source"].toString();
            }
            row[0]=path;
        }
        if(child>=0) {rules[child]=row;spot["rules"]=rules;}
        if(mode==Interactions) list[index]=spot;
        else if(key!="intro" && key!="endings") list[index]=row;
        if(key!="intro") draft[key]=list;
        if(mode==Cast || mode==Props) {
            auto clips=draft.value("clips").toObject();
            auto id=identity(mode,index);
            if(clips.contains(id) && row[0]!=room[key].toArray().at(index).toArray().at(0)) {
                if(QMessageBox::question(&dialog,"Replace sprite","This replaces the local animation for this placement. Continue?",
                    QMessageBox::Yes|QMessageBox::Cancel,QMessageBox::Cancel)!=QMessageBox::Yes)return;
                clips.remove(id);
                draft["clips"]=clips;
            }
            updatePlacement(draft,mode,index);
        }
        auto issue=apply(draft);
        if(!issue.isEmpty()) {error->setText(issue);return;}
        dialog.accept();
        if(mode!=Story) {
            section->setCurrentIndex(mode);
            if(!currentTool.isEmpty())tool("Select");
            if(auto *parent=tree->topLevelItem(index))
                tree->setCurrentItem(child<0?parent:parent->child(child));
            if(mode==Interactions && title=="Add interaction")showNodes();
        }
    });
    dialog.resize(510,dialog.sizeHint().height());
    dialog.present();
}
} // namespace king

namespace king {
void Workspace::tool(QString name) {
    if(drag>=0 || handle>=0){handle=-1;refresh();}
    if(name=="Character")section->setCurrentIndex(Cast);
    if(name=="Object")section->setCurrentIndex(Props);
    if(name=="Hotspot" || name=="Exit")section->setCurrentIndex(Interactions);
    if(name=="Look")section->setCurrentIndex(Scenery);
    currentTool=name;
    if(toolChanged)toolChanged(name);
    map->walking=name=="Walk Area";
    palette->setVisible(name=="Character" || name=="Object");
    if(!palette->isHidden())fillPalette();
    map->setCursor(map->walking?Qt::SizeVerCursor:name=="Select"?Qt::ArrowCursor:Qt::CrossCursor);
    map->setFocus();
    map->update();
    if(map->walking) detail->setText("Drag the top or bottom line to change where the player can walk. Drag Start to set the entry point. Escape returns to Select.");
    else if(name=="Character" && map->blank)
        detail->setText("Drag a numbered character into the room. Choose Sprite and animation to draw its poses. Undrawn characters only appear in the editor.");
    else if(name!="Select")detail->setText(palette->isHidden()?"Click in the room to place "+name+". Escape returns to Select.":"Drag artwork onto the room or select a thumbnail and click to place it. Double-click to place at the center.");
    else describe();
}

void Workspace::fillPalette() {
    palette->clear();
    auto addIcon=[&](QImage image,QString label,QVariant data) {
        auto item=new QListWidgetItem(QPixmap::fromImage(image),label,palette);
        item->setToolTip(label);
        item->setData(Qt::UserRole,data);
        item->setData(Qt::UserRole+1,image);
    };
    if(currentTool=="Character") {
        for(int i=6;i<=15;++i) {
            auto label=actorLabel(map->blank,i,true);
            addIcon(actorPreview(manifest,map->blank,i),label,i);
            for(auto raw:room["cast"].toArray())if(raw.toArray().at(0)==i) {
                auto placed=palette->item(palette->count()-1);
                label=castLabel(map->blank,raw.toArray(),true);
                placed->setText(label);
                placed->setToolTip(label+" · Already in this room");
                placed->setFlags(placed->flags() & ~(Qt::ItemIsEnabled|Qt::ItemIsDragEnabled));
            }
        }
    } else {
        addIcon({},"Import PNG…",QString());
        auto folder=QFileInfo(manifest).absoluteDir();
        folder.cd("assets/graphics");
        for(auto file:folder.entryList({"*.png"},QDir::Files|QDir::NoSymLinks)) {
            QString issue;
            auto path="assets/graphics/"+file;
            auto image=propImage(manifest,path,issue);
            if(!image.isNull() && image.size()!=QSize(320,240))addIcon(image,QFileInfo(file).completeBaseName(),path);
        }
    }
}
void Workspace::place(QPoint point) {
    auto mode=section->currentIndex();
    if(mode==Story)return;
    addEntry(point);
}

QPoint Workspace::actionTarget() const {
    int mode=section->currentIndex();
    auto item=tree->currentItem();
    if(!item)return {-1,-1};
    auto parent=item->parent()?item->parent():item;
    int index=tree->indexOfTopLevelItem(parent);
    if(mode==Interactions)return {index,item->parent()?parent->indexOfChild(item):0};
    if(mode!=Cast && mode!=Props)return {-1,-1};
    auto spots=room["spots"].toArray();
    int match=-1;
    auto id=identity(mode,index);
    for(int s=0;s<spots.size();++s) {
        const auto spot=spots[s].toObject();
        if(spot["owner"]==id)return {s,0};
        if(mode==Cast && !spot.contains("owner") && spot["name"]==item->toolTip(0))
            match=match==-1?s:-2;
    }
    return {match,0};
}

void Workspace::selectAction(int spot,int rule) {
    if(spot<0 || spot>=room["spots"].toArray().size())return;
    section->setCurrentIndex(Interactions);
    auto parent=tree->topLevelItem(spot);
    if(!parent)return;
    tree->setCurrentItem(rule>=0 && rule<parent->childCount()?parent->child(rule):parent);
}

void Workspace::graphVisible(bool open,bool expanded) {
    detail->setVisible(!open);
    entryButtons->setVisible(!open);
    compactBar->setVisible(open);
    map->setMinimumHeight(open?84:135);
    tree->setMinimumHeight(open?44:0);
    // Drop the splitter minimum from the full inspector before sizing the node dock.
    auto *split=findChild<QSplitter*>();
    for(int i=0;i<split->count();++i)split->widget(i)->layout()->activate();
    split->refresh();
    layout()->activate();
    setVisible(!expanded || !open);
    QTimer::singleShot(0,tree,[this]{
        if(tree->isVisible() && tree->currentItem())tree->scrollToItem(tree->currentItem());
    });
}

void Workspace::showNodes() {
    if(openNodes)openNodes();
}

void Workspace::addHotspot() {
    section->setCurrentIndex(Interactions);
    tool("Select");
    addEntry({160,217});
}

void Workspace::addChoice(int spot) {
    selectAction(spot,-1);
    if(actionTarget().x()==spot)addEntry({},true);
}

void Workspace::interaction() {
    int mode=section->currentIndex(),index=tree->indexOfTopLevelItem(tree->currentItem());
    if((mode!=Cast && mode!=Props) || index<0)return;
    auto owner=identity(mode,index);
    auto draft=room;
    auto spots=draft["spots"].toArray();
    int s=0;
    while(s<spots.size() && spots.at(s).toObject()["owner"]!=owner)++s;
    // Legacy rooms have named hotspots, sometimes deliberately off-centre.
    // Offer their existing actions without changing the saved placement.
    if(s==spots.size() && mode==Cast) {
        auto character=castLabel(map->blank,room["cast"].toArray().at(index).toArray());
        QList<int> matches;
        for(int i=0;i<spots.size();++i) {
            auto spot=spots.at(i).toObject();
            if(!spot.contains("owner") && spot["name"]==character)matches.append(i);
        }
        if(matches.size()==1)s=matches.first();
        else if(!matches.isEmpty()) {
            QMenu choices(this);
            for(int i:matches)choices.addAction(QString("Open %1 · %2").arg(i+1).arg(character),this,[&s,i]{s=i;});
            if(!choices.exec(interactionButton->mapToGlobal(QPoint())))return;
        }
    }
    if(s==spots.size()) {
        auto row=room[keys[mode]].toArray().at(index).toArray();
        auto name=mode==Cast?castLabel(map->blank,row):QFileInfo(row[0].toString()).completeBaseName().left(36);
        if(mode==Cast && map->blank) {
            for(auto raw:room["cast"].toArray()) {
                auto other=raw.toArray();
                if(row.at(0)!=other.at(0) && castLabel(true,other)==name) {
                    name+=" #"+QString::number(row.at(0).toInt()-5);
                    break;
                }
            }
        }
        const QStringList speakers={"King","King","Fumbleworth","Render","Nigel","Bernard","Keith","Dog","Mortis","Lady"};
        const bool blank=map->blank;
        const auto speaker=mode==Cast ? (blank?name:speakers.value(row[0].toInt()-6)) : QString(blank?"Player":"Pip");
        Array rule{mode==Cast?"Talk":"Examine","","",speaker+": "};
        spots.append(QJsonObject{{"name",name},{"x",qBound(12,row[1].toInt(),308)},{"owner",owner},{"rules",Array{rule}}});
        draft["spots"]=spots;
        form(draft,Interactions,s,-1,"Add interaction");
        return;
    }
    section->setCurrentIndex(Interactions);
    choose(s);
    showNodes();
}
}
