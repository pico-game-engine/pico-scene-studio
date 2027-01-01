#include "tile_library.hpp"
#include "project_assets.hpp"
#include "tile_sprite.hpp"
#include "tile_workspace.hpp"
#include "item_shortcuts.hpp"
#include "tool_form.hpp"
#include <QComboBox>
#include <QFile>
#include <QJsonDocument>
#include <QLabel>
#include <QScrollArea>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QDrag>
#include <QDragEnterEvent>
#include "canvas_feedback.hpp"
#include <QApplication>
#include <QMouseEvent>
#include <QVBoxLayout>
#include <algorithm>

namespace tile_library {
bool valid(const QString &art) {
    return art.size()==64 && std::all_of(art.begin(),art.end(),[](QChar c){return c>='0' && c<='7';});
}

QJsonArray catalog(const QString &project) {
    QJsonArray rows;
    auto add=[&](QString group,QString name,QString art) {
        if(valid(art) && art!=QString(64,'0'))
            rows.append(QJsonObject{{"category",group},{"name",name},{"pixels",art}});
    };
    QFile file(":/examples/tile-library.json");
    if(file.open(QIODevice::ReadOnly)) {
        const auto groups=QJsonDocument::fromJson(file.readAll()).object();
        auto names=groups.keys();
        if(names.contains("Ground"))names.move(names.indexOf("Ground"),0);
        for(const auto &group:names) {
            const auto items=groups[group].toObject();
            for(auto it=items.begin();it!=items.end();++it)add(group,it.key(),it.value().toString().remove(' '));
        }
    }
    if(!project.isEmpty()) {
        project_assets::Store store(QFileInfo(project).absoluteDir());
        const auto saved=store.values("sprite");
        for(const auto &[name,value]:saved)add("Project",name,value.toString());
    }
    return rows;
}

QString pixels(const TileGame &game,int slot) {
    static const QString blank(64,'0');
    if(!game.art.isEmpty())return game.art.value(slot+5,blank);
    static const auto defaults=[] {TileGame g;g.initArt();return g.art;}();
    return defaults.value(slot+5,blank);
}

QJsonArray mapTiles(const TileGame &game) {
    QSet<int> reserved;
    for(const auto &pit:game.pits)for(QChar mark:pit.ground)reserved.insert(TileGame::tileId(mark));
    for(QJsonValue source:game.sources)for(QJsonValue wing:source["wings"].toArray())reserved.insert(wing["tile"].toInt());
    for(auto rule:game.rules) {
        const auto row=rule.toArray();
        for(int i=3;i+1<row.size();i+=2)
            if(row[i]=="projectile")reserved.insert(row[i+1].toString().section(',',-1).toInt());
    }
    QJsonArray result;
    std::array<int,TileGame::maxTiles+1> counts{};
    for(int layer:{0,1})for(const auto &row:game.layers[layer])
        for(auto c:row)if(const int id=TileGame::tileId(c);id>0)++counts[id];
    for(int slot=1;slot<=TileGame::maxTiles;++slot) {
        const int uses=counts[slot];
        const auto art=pixels(game,slot);
        const bool free=!reserved.contains(slot) && uses==0 &&
                        (art==QString(64,'0') || art==pixels(TileGame{},slot));
        result.append(QJsonObject{{"slot",slot},{"frame",slot+9},{"pixels",art},{"cells",uses},
                                  {"free",free},{"reserved",reserved.contains(slot)}});
    }
    return result;
}

int available(const TileGame &game,const QString &art) {
    const auto bank=mapTiles(game);
    for(QJsonValue entry:bank)if(entry["pixels"]==art)return entry["slot"].toInt();
    for(QJsonValue entry:bank)if(entry["free"].toBool())return entry["slot"].toInt();
    return 0;
}
}

QJsonObject TileWorkspace::assignTile(const QJsonObject &request,bool preview) {
    auto error=[](QString text){return QJsonObject{{"error",text}};};
    if(!editingMap())return error("Stop Play and open a tile map.");
    const auto art=request["pixels"].toString();
    const int slot=request["slot"].toInt();
    if(slot<1 || slot>TileGame::maxTiles || !tile_library::valid(art) || art==QString(64,'0') ||
       request.size()!=2+request.contains("replace") ||
       (request.contains("replace") && !request["replace"].isBool()))
        return error("Supply slot 1–255, 64 nonblank palette digits and optional replace=true.");
    const auto original=tile_library::mapTiles(game).at(slot-1).toObject();
    const bool changed=original["pixels"]!=art;
    const bool review=changed && !original["free"].toBool();
    if(review && !preview && !request["replace"].toBool())return error("Preview the slot and confirm with replace=true.");
    if(changed) {
        auto draft=game;
        draft.ensureTile(slot);
        draft.art[slot+5]=art;
        const auto issue=applyTileDraft(draft,!preview);
        if(!issue.isEmpty())return error(issue);
        if(!preview)refresh();
    }
    QJsonObject result{{"changed",changed},{"original",original},{"requiresReview",review},{"preview",preview}};
    if(!preview)result["brush"]=selectBrush({{"slot",slot}});
    return result;
}

namespace {
QIcon tileIcon(const QString &art) {
    QPixmap icon(48,48);
    QPainter painter(&icon);
    for(int y=0;y<8;++y)for(int x=0;x<8;++x)
        painter.fillRect(x*6,y*6,6,6,(x+y)%2?QColor("#253a42"):QColor("#314950"));
    tile_art::sprite(painter,icon.rect(),art);
    painter.end();
    return QIcon(icon);
}

void dragTile(QWidget *source,TileWorkspace *workspace,const QString &art,int slot=0) {
    QDrag drag(source);
    drag.setMimeData(new tile_library::Drag(workspace,art,slot));
    drag.setPixmap(tileIcon(art).pixmap(32,32));
    drag.setHotSpot({16,16});
    drag.exec(Qt::CopyAction);
}

class TileList final : public QListWidget {
    TileWorkspace *workspace;
public:
    std::function<void()> restoreBrush;
    explicit TileList(TileWorkspace *owner):workspace(owner) {}
    void startDrag(Qt::DropActions) override {
        QPointer<TileList> alive(this);
        if(auto *item=currentItem())dragTile(this,workspace,item->data(Qt::UserRole).toString());
        if(alive)restoreBrush();
    }
};

class MapButton final : public QToolButton {
    QPoint origin;
    TileWorkspace *workspace;
    int slot;
    bool hovering=false;
    const tile_library::Drag *source(const QDropEvent *e) const {
        auto *drag=dynamic_cast<const tile_library::Drag*>(e->mimeData());
        return drag && !drag->slot && drag->owner==workspace && workspace->editingMap() &&
               tile_library::valid(drag->art) && drag->art!=QString(64,'0') ? drag : nullptr;
    }
    void dragEnterEvent(QDragEnterEvent *e) override {
        if(!source(e))return;
        hovering=true;
        update();
        e->acceptProposedAction();
    }
    void dragLeaveEvent(QDragLeaveEvent *) override {hovering=false;update();}
    void dropEvent(QDropEvent *e) override {
        hovering=false;
        update();
        if(auto *drag=source(e);drag && assign(drag->art,slot))e->acceptProposedAction();
    }
    void paintEvent(QPaintEvent *e) override {
        QToolButton::paintEvent(e);
        if(hovering) {
            QPainter p(this);
            canvas_feedback::destination(p,rect().adjusted(2,2,-2,-2),true);
        }
    }
public:
    std::function<bool(QString,int)> assign;
    QString art;
    MapButton(TileWorkspace *owner,int index):workspace(owner),slot(index) {
        setFocusPolicy(Qt::StrongFocus);
        setAcceptDrops(true);
    }
    void keyPressEvent(QKeyEvent *event) override {
        if(event->key()==Qt::Key_Menu || (event->key()==Qt::Key_F10 && event->modifiers()==Qt::ShiftModifier)) {
            emit customContextMenuRequested(rect().bottomLeft());
            return;
        }
        QToolButton::keyPressEvent(event);
    }
    void mousePressEvent(QMouseEvent *e) override {
        origin=e->pos();
        QToolButton::mousePressEvent(e);
    }
    void mouseMoveEvent(QMouseEvent *e) override {
        if(isDown() && (e->buttons()&Qt::LeftButton) &&
           (origin-e->pos()).manhattanLength()>=QApplication::startDragDistance()) {
            setDown(false);
            dragTile(this,workspace,art,slot);
            return;
        }
        QToolButton::mouseMoveEvent(e);
    }
};
}

class TileLibrary final : public ToolForm {
    TileWorkspace *workspace;
    QLineEdit *search=new QLineEdit;
    QComboBox *category=new QComboBox;
    TileList *assets=new TileList(workspace);
    QLabel *count=new QLabel,*hint=new QLabel;
    QPushButton *clear=new QPushButton("Deselect");
    QComboBox *target=new QComboBox;
    QPushButton *replace=new QPushButton("Use slot");
    QList<MapButton*> buttons;
    QScrollArea *palette=new QScrollArea;
    QGridLayout *grid=new QGridLayout;
    int columns=0;
    bool eventFilter(QObject *obj,QEvent *event) override {
        if(obj==palette->viewport() && event->type()==QEvent::Resize) {
            const int n=qMax(1,palette->viewport()->width()/(buttons.last()->sizeHint().width()+grid->spacing()));
            if(n!=columns) {
                columns=n;
                for(int i=0;i<buttons.size();++i)grid->addWidget(buttons[i],i/n,i%n);
            }
        }
        return ToolForm::eventFilter(obj,event);
    }
    QJsonArray bank,catalog;
    QString review;
    bool direct=false;
    bool assign(QString pixels,int slot) {
        const QJsonObject request{{"slot",slot},{"pixels",pixels}};
        auto result=workspace->assignTile(request,true);
        if(result["requiresReview"].toBool()) {
            workspace->deselect();
            direct=true;
            review=pixels;
            target->setCurrentIndex(slot-1);
            clear->setEnabled(true);
            highlight();
            showReview();
            replace->setFocus();
            return true;
        }
        if(!result.contains("error"))result=workspace->assignTile(request);
        if(result.contains("error"))hint->setText(result["error"].toString());
        return !result.contains("error");
    }
    void filter() {
        const auto terms=search->text().simplified().split(' ',Qt::SkipEmptyParts);
        int matches=0;
        for(int i=0;i<assets->count();++i) {
            auto *item=assets->item(i);
            const auto group=item->data(Qt::UserRole+1).toString();
            const auto text=group+" "+item->text();
            bool visible=!category->currentIndex() || category->currentText()==group;
            for(const auto &term:terms)visible&=text.contains(term,Qt::CaseInsensitive);
            item->setHidden(!visible);
            if(visible)++matches;
        }
        highlight();
        count->setText(QString("%1 / %2").arg(matches).arg(assets->count()));
        assets->setToolTip(matches?"Click a tile to paint. Click again or press Esc to deselect.":"No matches. Clear search or choose All tiles.");
    }
    void showReview() {
        target->setVisible(!review.isEmpty() && !direct);
        replace->setVisible(!review.isEmpty());
        if(review.isEmpty())return;
        const auto row=bank.at(target->currentIndex()).toObject();
        replace->setText(direct?"Replace tile":"Use slot");
        replace->setIcon(tileIcon(review));
        clear->setText("Cancel");
        hint->setText(QString(direct?"Replace Tile %1 now? %2 map cells and all other uses will change.":
                                  "No free slots. Replace Tile %1 on the next stroke? %2 map cells and all other uses will change.")
                      .arg(target->currentIndex()+1).arg(row["cells"].toInt()));
    }
    void choose(QListWidgetItem *item) {
        const auto pixels=item->data(Qt::UserRole).toString();
        if(workspace->brushState()["pixels"]==pixels || review==pixels) {
            review.clear();
            workspace->deselect();
            return;
        }
        auto result=workspace->selectBrush({{"pixels",pixels}});
        if(!result.contains("error"))return;
        workspace->deselect();
        direct=false;
        review=pixels;
        item->setSelected(true);
        clear->setEnabled(true);
        showReview();
        assets->setFocus();
    }
    void highlight() {
        const auto art=review.isEmpty()?workspace->brushState()["pixels"].toString():review;
        assets->clearSelection();
        if(art.isEmpty())return;
        for(int i=0;i<assets->count();++i) {
            auto *item=assets->item(i);
            if(!item->isHidden() && item->data(Qt::UserRole).toString()==art) {
                item->setSelected(true);
                return;
            }
        }
    }
    void edit(int slot) { workspace->settings(slot+9); }
public:
    TileLibrary(TileWorkspace *owner,const QString &project):ToolForm(owner),workspace(owner) {
        setObjectName("tileAssets");
        setWindowTitle("Asset Library");
        setProperty("draftWidth",300);
        auto *layout=new QVBoxLayout(this);
        layout->setContentsMargins(6,6,6,6);
        layout->setSpacing(5);
        auto *top=new QHBoxLayout;
        search->setObjectName("TileSearch");
        search->setPlaceholderText("Search tiles…");
        search->setAccessibleName("Search tiles");
        search->setClearButtonEnabled(true);
        top->addWidget(search,1);
        top->addWidget(count);
        layout->addLayout(top);
        category->setAccessibleName("Tile category");
        layout->addWidget(category);
        assets->setObjectName("TileAssets");
        assets->setAccessibleName("2D tiles");
        assets->setViewMode(QListView::IconMode);
        assets->setResizeMode(QListView::Adjust);
        assets->setMovement(QListView::Static);
        assets->setSelectionMode(QAbstractItemView::SingleSelection);
        assets->setDragDropMode(QAbstractItemView::DragOnly);
        assets->setIconSize({48,48});
        assets->setGridSize({82,assets->fontMetrics().height()+63});
        assets->setMinimumSize(180,92);
        assets->setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Ignored);
        assets->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        assets->setVerticalScrollMode(QListView::ScrollPerPixel);
        layout->addWidget(assets,1);
        assets->restoreBrush=[this]{highlight();};
        reload(project);
        connect(search,&QLineEdit::textChanged,this,[this]{filter();});
        connect(category,&QComboBox::currentIndexChanged,this,[this]{filter();});
        connect(search,&QLineEdit::returnPressed,this,[this]{
            for(int i=0;i<assets->count();++i)if(!assets->item(i)->isHidden()) {
                assets->setCurrentRow(i,QItemSelectionModel::NoUpdate);
                assets->setFocus();
                break;
            }
        });
        connect(assets,&QListWidget::itemClicked,this,[this](QListWidgetItem *item){choose(item);});
        for(auto key:{Qt::Key_Space,Qt::Key_Enter,Qt::Key_Return}) {
            auto *shortcut=new QShortcut(key,assets);
            shortcut->setContext(Qt::WidgetShortcut);
            connect(shortcut,&QShortcut::activated,this,[this]{
                auto *item=assets->currentItem();
                if(item && !item->isHidden())choose(item);
            });
        }
        itemShortcuts(assets,[this](auto add,auto *item){
            const bool active=workspace->brushState()["pixels"]==item->data(Qt::UserRole).toString();
            add(active?"Deselect":"Use as tile brush",[this,item]{choose(item);});
            auto *choices=add("Assign to slot…",[]{});
            auto *menu=new QMenu(assets);
            QObject::connect(choices,&QAction::destroyed,menu,&QObject::deleteLater);
            choices->setMenu(menu);
            QMenu *range=nullptr;
            for(QJsonValue tile:bank) {
                const int slot=tile["slot"].toInt();
                if((slot-1)%16==0)range=menu->addMenu(QString("Tiles %1–%2").arg(slot).arg(qMin(slot+15,TileGame::maxTiles)));
                range->addAction(tileIcon(tile["pixels"].toString()),QString("Tile %1").arg(slot),this,
                                [this,slot,art=item->data(Qt::UserRole).toString()]{assign(art,slot);});
            }
            for(QJsonValue tile:bank)if(tile["pixels"]==item->data(Qt::UserRole).toString()) {
                const int slot=tile["slot"].toInt();
                add(QString("Edit Tile %1 in Game and sprites…").arg(slot),[this,slot]{edit(slot);});
            }
        });
        auto *row=new QHBoxLayout;
        row->addWidget(new QLabel("Map tiles · 255 slots"),1);
        clear->setAutoDefault(false);
        row->addWidget(clear);
        layout->addLayout(row);
        connect(clear,&QPushButton::clicked,this,[this]{review.clear();workspace->deselect();});
        palette->setAccessibleName("Map tiles");
        palette->setWidgetResizable(true);
        palette->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOn);
        palette->setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Ignored);
        palette->setMinimumHeight(82);
        palette->setMaximumHeight(204);
        auto *cells=new QWidget;
        cells->setLayout(grid);
        grid->setContentsMargins(0,0,0,0);
        grid->setSpacing(3);
        palette->setWidget(cells);
        layout->addWidget(palette,1);
        layout->setStretchFactor(assets,2);
        for(int slot=1;slot<=TileGame::maxTiles;++slot) {
            auto *button=new MapButton(workspace,slot);
            buttons<<button;
            button->assign=[this](QString art,int slot){return assign(art,slot);};
            button->setText(QString::number(slot));
            button->setAccessibleName(QString("Tile %1").arg(slot));
            button->setObjectName("MapTile"+QString::number(slot));
            button->setIconSize({24,24});
            button->setCheckable(true);
            button->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
            button->setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Preferred);
            grid->addWidget(button,slot-1,0);
            connect(button,&QToolButton::clicked,this,[this,slot](bool on){
                if(on)workspace->selectBrush({{"slot",slot}});
                else workspace->deselect();
            });
            button->setContextMenuPolicy(Qt::CustomContextMenu);
            auto menu=[this,button,slot] {
                auto *popup=new QMenu(button);
                popup->setAttribute(Qt::WA_DeleteOnClose);
                popup->addAction(QString("Edit Tile %1 in Game and sprites…").arg(slot),this,[this,slot]{edit(slot);});
                popup->popup(button->mapToGlobal(button->rect().bottomLeft()));
            };
            connect(button,&QToolButton::customContextMenuRequested,this,menu);
        }
        palette->viewport()->installEventFilter(this);
        hint->setWordWrap(true);
        hint->setTextFormat(Qt::PlainText);
        layout->addWidget(hint);
        auto *reviewRow=new QHBoxLayout;
        target->setAccessibleName("Tile to replace");
        target->setObjectName("ReplaceTile");
        replace->setObjectName("UseTileSlot");
        reviewRow->addWidget(target,1);
        replace->setAutoDefault(false);
        reviewRow->addWidget(replace);
        layout->addLayout(reviewRow);
        connect(target,&QComboBox::currentIndexChanged,this,[this]{showReview();});
        connect(replace,&QPushButton::clicked,this,[this]{
            if(review.isEmpty())return;
            const QJsonObject request{{"slot",target->currentIndex()+1},{"pixels",review},{"replace",true}};
            auto result=direct?workspace->assignTile(request):workspace->selectBrush(request);
            if(result.contains("error"))hint->setText(result["error"].toString());
        });
    }
    void reload(const QString &project) {
        const auto next=tile_library::catalog(project);
        if(next==catalog)return;
        catalog=next;
        const auto groupName=category->currentText();
        QSignalBlocker block(category);
        assets->clear();
        category->clear();
        category->addItem("All tiles");
        for(QJsonValue row:catalog) {
            const auto group=row["category"].toString(),art=row["pixels"].toString();
            if(category->findText(group)<0)category->addItem(group);
            auto *entry=new QListWidgetItem(tileIcon(art),row["name"].toString(),assets);
            entry->setToolTip(group+" · "+entry->text()+"\nClick to paint. Drag onto the map or a numbered slot. Click again to deselect.");
            entry->setData(Qt::UserRole,art);
            entry->setData(Qt::UserRole+1,group);
        }
        category->setCurrentText(groupName);
        filter();
    }
    void locate(const QString &art) {
        category->setCurrentText("Project");
        search->clear();
        for(int i=0;i<assets->count();++i) {
            auto *item=assets->item(i);
            if(!item->isHidden() && item->data(Qt::UserRole).toString()==art) {
                assets->setCurrentItem(item,QItemSelectionModel::NoUpdate);
                assets->scrollToItem(item);
                assets->setFocus();
                return;
            }
        }
        hint->setText("Choose nonblank 8 × 8 artwork saved in this project.");
    }
    void sync(const TileGame &game,bool editing) {
        setEnabled(editing && game.beatmap.isEmpty());
        const auto state=workspace->brushState();
        const int active=state["slot"].toInt();
        const auto next=tile_library::mapTiles(game);
        if(!review.isEmpty() && !state["active"].toBool() && next==bank && isEnabled())return;
        review.clear();
        clear->setText("Deselect");
        showReview();
        if(next!=bank) {
            bank=next;
            QSignalBlocker block(target);
            for(QJsonValue tile:bank) {
                const int slot=tile["slot"].toInt();
                const auto label=QString("Tile %1").arg(slot);
                if(buttons[slot-1]->art!=tile["pixels"].toString()) {
                    buttons[slot-1]->art=tile["pixels"].toString();
                    const auto icon=tileIcon(buttons[slot-1]->art);
                    if(target->count()<slot)target->addItem(icon,label);
                    else target->setItemIcon(slot-1,icon);
                    buttons[slot-1]->setIcon(icon);
                }
                buttons[slot-1]->setToolTip(label+QString(" · %1 cells\nDrop artwork here. Right-click or Shift+F10 to edit.").arg(tile["cells"].toInt()));
            }
        }
        for(int i=0;i<buttons.size();++i)buttons[i]->setChecked(active==i+1 && !state["pending"].toBool());
        highlight();
        clear->setEnabled(state["active"].toBool() || state.contains("actor"));
        if(active)palette->ensureWidgetVisible(buttons[active-1],0,4);
        if(active)hint->setText(QString("%1 · Tile %2 · %3").arg(state["layer"].toString()).arg(active)
             .arg(state["pending"].toBool()?"Paint to apply. Esc cancels.":"Ready to paint. Esc deselects."));
        else if(state.contains("actor"))hint->setText(state["actor"].toString()+" selected · Use Actors to edit.");
        else hint->setText("Drop a tile onto a numbered slot to assign it, or onto the map to paint.");
    }
    void keyPressEvent(QKeyEvent *event) override {
        if(event->key()==Qt::Key_Escape && clear->isEnabled()) {review.clear();workspace->deselect();return;}
        ToolForm::keyPressEvent(event);
    }
};

void TileWorkspace::openLibrary(const QString &project,const QString &preferred) {
    if(!game.beatmap.isEmpty())return;
    if(!library || !ToolForm::resume(this,"tileAssets")) {
        library=new TileLibrary(this,project);
        library->present();
        syncLibrary();
        library->findChild<QLineEdit*>("TileSearch")->setFocus();
    } else library->reload(project);
    if(!preferred.isEmpty())library->locate(preferred);
}

void TileWorkspace::syncLibrary() {
    if(library)library->sync(game,editingMap());
}
