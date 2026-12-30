#include "sprite_grid.hpp"
#include "asset_generator.hpp"
#include "sprite_file.hpp"
#include "sprite_studio.hpp"
#include "sprite_drafts.hpp"
#include "item_shortcuts.hpp"
#include "sprite_panel.hpp"
#include <QJsonDocument>
#include <QUuid>
#include "asset_icons.hpp"
#include "canvas_feedback.hpp"
#include <QActionGroup>
#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QColorDialog>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDrag>
#include <QDragEnterEvent>
#include <QFileDialog>
#include <QFormLayout>
#include <QImageReader>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QStatusBar>
#include <QMimeData>
#include <QMouseEvent>
#include <QPushButton>
#include <QSaveFile>
#include <QScreen>
#include <QShortcut>
#include <QSpinBox>
#include <QTimer>
#include <QTextBrowser>
#include <QScrollBar>
#include <QRegularExpression>
#include <QtMath>
#include <QtEndian>
#include "ribbon.hpp"
#include "project_assets.hpp"
#include "studio_icons.hpp"
#include <QSettings>
#include <QToolButton>
#include <QVBoxLayout>

namespace sprites {
namespace {
using author::Icon;

class Timeline final : public QListWidget {
    int from=-1,to=-1;
    QPoint pointer;
public:
    std::function<void(int,int)> reorder;
    Timeline() {
        setAccessibleName("Animation frames");setObjectName("SpriteFrames");
        setViewMode(IconMode);setFlow(LeftToRight);setWrapping(false);setMovement(Static);
        setHorizontalScrollMode(ScrollPerPixel);setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        setIconSize({48,48});setGridSize({106,77});setFixedHeight(101);
    }
private:
    void startDrag(Qt::DropActions) override {
        from=currentRow();
        if(from<0)return;
        QDrag drag(this);
        auto *mime=new QMimeData;
        mime->setData("application/x-studio-sprite-frame","1");
        drag.setMimeData(mime);drag.setPixmap(currentItem()->icon().pixmap(38,38));
        viewport()->update();
        drag.exec(Qt::MoveAction);
        from=to=-1;viewport()->update();
    }
    void dragEnterEvent(QDragEnterEvent *e) override {
        if(e->source()==this && from>=0)e->acceptProposedAction();
    }
    void dragMoveEvent(QDragMoveEvent *e) override {
        pointer=e->position().toPoint();
        if(pointer.x()<16 || pointer.x()>viewport()->width()-16) {
            auto *scroll=horizontalScrollBar();
            scroll->setValue(scroll->value()+(pointer.x()<16?-32:32));
        }
        to=row(itemAt(pointer));viewport()->update();
        if(to<0 || to==from)e->ignore();else e->acceptProposedAction();
    }
    void dragLeaveEvent(QDragLeaveEvent *) override {to=-1;viewport()->update();}
    void dropEvent(QDropEvent *e) override {
        int index=row(itemAt(e->position().toPoint()));
        if(e->source()!=this || index<0 || index==from || from<0){e->ignore();return;}
        reorder(from,index);e->acceptProposedAction();
    }
    void paintEvent(QPaintEvent *e) override {
        QListWidget::paintEvent(e);
        QPainter p(viewport());
        for(int i=0;i<count();++i) {
            auto box=visualItemRect(item(i)).adjusted(1,2,-1,-2);
            if(i==currentRow())canvas_feedback::border(p,box);
            else if(from>=0)canvas_feedback::destination(p,box,i==to);
        }
        if(from>=0 && to>=0 && to!=from)
            canvas_feedback::hint(p,viewport()->rect(),pointer,QString("Move to frame %1").arg(to+1));
    }
};
}


namespace {


struct State {Sequence seq;int index;};
class Animator final : public SpritePage {
    Apply apply;
    Sequence seq;
    int index=0,pose=0;
    QList<State> past,future;
    Grid *grid=new Grid;
    Timeline *strip=new Timeline;
    QLabel *preview=new QLabel,*caption=new QLabel,*status=new QLabel,*counter=new QLabel;
    QSpinBox *duration=new QSpinBox,*brush=new QSpinBox;
    SceneRibbon *ribbon=new SceneRibbon(this,{"Animate","Draw","Frames","Sheet"},"sprite/");
    QList<QPointer<QAction>> actions;
    void group(int tab,const QString &label,std::initializer_list<QAction*> commands,QAction *primary=nullptr) {
        auto *g=ribbon->group(tab,label);
        for(auto *a:commands)g->action(a,{},a->icon(),a==primary);
    }
    QPushButton *play=new QPushButton;
    QMenu *commands=new QMenu(this),*frameMenu=new QMenu("Frames",commands);
    QAction *undo,*redo,*duplicate,*add,*remove,*earlier,*later,*pencil,*reverse;
    QDialogButtonBox *footer=new QDialogButtonBox;
    QToolButton *color=new QToolButton;
    QTimer timer,backup;
    QString draftId=QUuid::createUuid().toString(QUuid::WithoutBraces);
    bool saved=false;
    int serial=0;
    int first=-1,last=-1;
    QComboBox *layers=new QComboBox;
    QAction *upLayer=nullptr,*downLayer=nullptr,*removeLayer=nullptr,*showLayer=nullptr,*clearRange=nullptr;
    bool ranged() const {return first>=0 && last>=first && last<seq.frames.size();}
    void resetRange(){first=last=-1;}
    QPointer<QWidget> options;
    void closeOptions() {
        grid->stamp={};grid->dismiss={};
        if(options){options->hide();options->deleteLater();options=nullptr;}
        grid->setFocus();
    }
    QHBoxLayout *inlineBar() {
        closeOptions();
        options=new QWidget(this);
        auto *row=new QHBoxLayout(options);
        row->setContentsMargins(0,0,0,0);
        static_cast<QVBoxLayout*>(layout())->insertWidget(1,options);
        auto *cancel=new QPushButton("Cancel");
        row->addWidget(cancel);
        connect(cancel,&QPushButton::clicked,this,[this]{closeOptions();});
        auto *escape=new QShortcut(QKeySequence(Qt::Key_Escape),options);
        escape->setContext(Qt::WidgetWithChildrenShortcut);
        connect(escape,&QShortcut::activated,cancel,&QPushButton::click);
        return row;
    }
    void rangeDialog() {
        auto *row=inlineBar();
        auto *a=new QSpinBox,*b=new QSpinBox;
        a->setAccessibleName("First frame");b->setAccessibleName("Last frame");
        for(auto *box:{a,b})box->setRange(1,seq.frames.size());
        a->setValue(ranged()?first+1:index+1);b->setValue(ranged()?last+1:seq.frames.size());
        row->insertWidget(0,new QLabel("Frames"));row->insertWidget(1,a);
        row->insertWidget(2,new QLabel("to"));row->insertWidget(3,b);
        auto *use=new QPushButton("Set range");
        row->insertWidget(4,use);
        use->setToolTip("Drawing, transforms and Hold affect every highlighted frame");
        connect(use,&QPushButton::clicked,this,[this,a,b]{
            first=qMin(a->value(),b->value())-1;last=qMax(a->value(),b->value())-1;
            closeOptions();index=first;refresh();
        });
        for(auto *box:{a,b}) {
            auto *enter=new QShortcut(QKeySequence(Qt::Key_Return),box);
            enter->setContext(Qt::WidgetWithChildrenShortcut);
            connect(enter,&QShortcut::activated,use,&QPushButton::click);
        }
        a->setFocus();a->selectAll();
    }
    const bool compact=screen()->availableGeometry().height()<680 || spriteShelf(parentWidget());
    int previewSize=compact?76:132;
    using Run=std::function<void()>;
    QAction *action(QMenu *menu,QString text,QString key,Run run,QIcon icon={}) {
        auto *a=new QAction(icon,text,this);
        a->setProperty("commandName",text);
        actions.append(a);
        a->setShortcutContext(Qt::WidgetShortcut);
        if(!key.isEmpty())a->setShortcut(QKeySequence(key));
        grid->addAction(a);strip->addAction(a);
        a->setToolTip(text+(key.isEmpty()?QString():" · "+key));
        connect(a,&QAction::triggered,this,[this,run]{
            if(grid->drawing)grid->cancel();
            grid->setFocus();
            run();
        });
        menu->addAction(a);
        return a;
    }
    void checkpoint() {
        ++serial;
        if(past.size()>=64)past.removeFirst();
        past.append({seq,index});future.clear();saved=false;backup.start();
    }
    void history(bool forwards) {
        auto &source=forwards?future:past;
        if(source.isEmpty())return;
        (forwards?past:future).append({seq,index});
        ++serial;
        auto state=source.takeLast();
        seq=state.seq;index=state.index;resetRange();saved=false;backup.start();refresh();
    }
    void change(Obj operation) {
        const QString op=operation["action"].toString();
        const bool structure=QStringList{"blank","duplicate","reverse","moveFrame","remove"}.contains(op);
        const bool batch=!structure && !op.endsWith("Layer") && !operation.contains("ticks");
        int i=batch && ranged()?first:index;
        if(batch && ranged())operation["through"]=last;
        if(batch && !grid->selection.isEmpty() && !operation.contains("hold"))operation["region"]=grid->region();
        auto next=seq;
        auto error=next.modify(i,operation);
        if(!error.isEmpty()){status->setText(error);return;}
        if(next.frames==seq.frames && next.holds==seq.holds && next.layers==seq.layers && next.marks==seq.marks && i==index)return;
        checkpoint();seq=next;
        if(structure){resetRange();index=i;}
        refresh();
    }
    void command(QString op){change({{"action",op}});}
    int neighbor(int step) const {
        return (index+step+seq.frames.size())%seq.frames.size();
    }
    bool sameGroup(int i) const {
        return i>=0 && i<seq.frames.size() && (seq.prop || seq.groups.isEmpty() || seq.groups.at(i)==seq.groups.at(index));
    }
    void showPose() {
        preview->setPixmap(thumbnail(seq.frames[pose],previewSize));
        counter->setText(QString("%1 / %2   ·   %3 ms").arg(pose+1).arg(seq.frames.size()).arg(seq.holds[pose]*120));
        if(isVisible() && play->isChecked() && seq.frames.size()>1)timer.start(seq.holds[pose]*120);else timer.stop();
    }
    void select(int i) {
        if(i<0 || i>=seq.frames.size())return;
        if(index!=i && grid->stamp)closeOptions();
        grid->cancel();index=pose=i;
        if(ranged() && (i<first || i>last)){resetRange();refresh();return;}
        grid->frame=seq.cell(i);
        grid->mark=seq.marks.at(i).toObject();
        grid->writable=seq.layers.isEmpty() || seq.layers[seq.layer].visible;
        grid->before=sameGroup(i-1)?seq.frames[i-1]:QImage();
        grid->after=sameGroup(i+1)?seq.frames[i+1]:QImage();
        grid->update();showPose();
        QSignalBlocker block(duration);
        duration->setValue(seq.holds[i]);
        caption->setText(QString("Frame %1    ·    %2    ·    %3 × %4 px").arg(i+1).arg(seq.names[i])
                         .arg(grid->frame.width()).arg(grid->frame.height()));
        if(ranged())caption->setText(QString("Editing %1–%2  ·  Frame %3").arg(first+1).arg(last+1).arg(i+1));
        auto clip=grid->mark["clip"].toString();
        auto event=grid->mark["event"].toString();
        caption->setWordWrap(true);
        if(!clip.isEmpty())caption->setText(caption->text()+" · "+clip);
        if(!event.isEmpty())caption->setText(caption->text()+" · "+event);
        caption->setToolTip(QString::fromUtf8(QJsonDocument(grid->mark).toJson(QJsonDocument::Compact)));
        earlier->setEnabled(i>0);later->setEnabled(i+1<seq.frames.size());
    }
    void refresh() {
        if(options)closeOptions();
        if(auto *notice=findChild<QLabel*>("SpriteNotice"))notice->hide();
        QSignalBlocker block(strip);
        strip->clear();
        clearRange->setEnabled(ranged());
        if(!seq.tile) {
            QSignalBlocker updating(layers);
            layers->clear();
            if(seq.layers.isEmpty())layers->addItem("1 · Base");
            for(int n=0;n<seq.layers.size();++n) {
                const auto &item=seq.layers[n];
                layers->addItem(QString::number(n+1)+" · "+item.name+(item.visible?"":" (hidden)"));
            }
            layers->setCurrentIndex(seq.layer);
            layers->setToolTip(layers->currentText()+" · Right-click for layer commands");
            upLayer->setEnabled(seq.layer+1<seq.layers.size());
            downLayer->setEnabled(seq.layer>0);
            removeLayer->setEnabled(seq.layers.size()>1);
            removeLayer->setToolTip(removeLayer->isEnabled()?"Remove this layer across the animation":"Keep one layer");
            showLayer->setChecked(seq.layers.isEmpty() || seq.layers[seq.layer].visible);
        }
        for(int i=0;i<seq.frames.size();++i) {
            auto text=QString("%1 · %2").arg(i+1).arg(seq.prop?QString::number(seq.holds[i]*120)+" ms":seq.names[i]);
            auto *item=new QListWidgetItem(thumbnail(seq.frames[i],48),QString::number(i+1),strip);
            auto m=seq.marks.at(i).toObject();
            for(auto k:{"clip","event"})if(m.contains(k))text+=" · "+m[k].toString();
            item->setData(Qt::AccessibleTextRole,text);
            if(ranged() && i>=first && i<=last){item->setBackground(QColor("#32695f"));item->setForeground(Qt::white);}
            item->setToolTip(text+(seq.prop?" · Drag to reorder. Right-click for frame commands.":" · Fixed gameplay pose"));
        }
        strip->setCurrentRow(index);strip->scrollToItem(strip->currentItem());
        undo->setEnabled(!past.isEmpty());redo->setEnabled(!future.isEmpty());
        add->setEnabled(seq.expandable() && seq.frames.size()<16);duplicate->setEnabled(add->isEnabled());
        remove->setEnabled(seq.prop && seq.frames.size()>1);reverse->setEnabled(remove->isEnabled());
        remove->setToolTip(remove->isEnabled()?"Remove frame · Delete":"Keep at least one frame");
        select(index);
    }
    void setInk(QColor c) {
        if(!c.isValid())return;
        grid->ink=c;
        QPixmap swatch(26,18);swatch.fill(c);color->setIcon(swatch);
        color->setToolTip(c.name(QColor::HexArgb)+" · Shift-click to sample");
        if(grid->tool=="erase" || grid->tool=="pick")pencil->trigger();
        grid->setFocus();
    }
    void save(bool single) {
        const auto image=single?seq.frames[index]:seq.strip();
        pickFile(this,single?"Export frame":"Export sprite sheet","PNG (*.png)",seq.title+".png",
                 [this,image](const QString &path){
            QSaveFile file(path);
            if(!file.open(QIODevice::WriteOnly) || !image.save(&file,"PNG") || !file.commit()) {
                status->setText("Cannot save this PNG.");return;
            }
            status->setText("Saved "+QFileInfo(path).fileName());
        });
    }
    void importFrame() {
        pickFile(this,"Import frame","PNG (*.png)",{},[this,at=index,layer=seq.layer,version=serial,
                 area=grid->selection,start=first,end=last](const QString &path){
            if(serial!=version || index!=at || seq.layer!=layer || grid->selection!=area || first!=start || last!=end) {
                status->setText("Frame target changed. Import again.");return;
            }
            QFile file(path);
            if(!file.open(QIODevice::ReadOnly) || file.size()>384*1024) {
                status->setText("Choose a PNG up to 384 KB.");return;
            }
            change({{"png",QString::fromLatin1(file.readAll().toBase64())}});
        });
    }
    void setupLayers(QHBoxLayout *details) {
        if(seq.tile){layers->setParent(this);layers->hide();return;}
        auto *menu=commands->addMenu("Layers");
        layers->setAccessibleName("Active layer");
        layers->setFixedWidth(compact?116:150);
        layers->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        details->addWidget(layers);
        connect(layers,&QComboBox::currentIndexChanged,this,[this](int n){
            if(n<0 || n>=seq.layers.size())return;
            seq.layer=n;refresh();grid->setFocus();
        });
        auto *addLayer=action(menu,"Add layer","Ctrl+Shift+N",[this]{command("addLayer");},author::icon(Icon::New));
        auto *copyLayer=action(menu,"Duplicate layer",{},[this]{command("duplicateLayer");},author::icon(Icon::Duplicate));
        removeLayer=action(menu,"Remove layer…",{},[this]{
            if(QMessageBox::question(this,"Remove layer",QString("Remove %1 across %2 frames?").arg(layers->currentText()).arg(seq.frames.size()),
               QMessageBox::Yes|QMessageBox::Cancel,QMessageBox::Cancel)==QMessageBox::Yes)command("removeLayer");
        },author::icon(Icon::Delete));
        showLayer=action(menu,"Show layer",{},[this]{change({{"action","showLayer"},{"visible",showLayer->isChecked()}});});
        showLayer->setCheckable(true);
        auto *rename=action(menu,"Rename layer…","F2",[this]{
            auto *row=inlineBar();
            auto *name=new QLineEdit(seq.layers.isEmpty()?QString("Base"):seq.layers[seq.layer].name);
            name->setAccessibleName("Layer name");name->setMaxLength(64);
            auto *use=new QPushButton("Rename");
            row->insertWidget(0,name,1);row->insertWidget(1,use);
            connect(name,&QLineEdit::returnPressed,use,&QPushButton::click);
            connect(use,&QPushButton::clicked,this,[this,name]{
                if(name->text().trimmed().isEmpty()){name->setFocus();return;}
                change({{"action","renameLayer"},{"name",name->text()}});closeOptions();
            });
            name->selectAll();name->setFocus();
        });
        upLayer=action(menu,"Raise layer",{},[this]{change({{"action","moveLayer"},{"to",seq.layer+1}});});
        downLayer=action(menu,"Lower layer",{},[this]{change({{"action","moveLayer"},{"to",seq.layer-1}});});
        group(1,"Layers",{addLayer,removeLayer,copyLayer,rename});
        group(1,"Stack",{upLayer,downLayer,showLayer});
        layers->setContextMenuPolicy(Qt::CustomContextMenu);
        auto open=[this,menu]{menu->exec(layers->mapToGlobal(QPoint(0,layers->height())));};
        connect(layers,&QWidget::customContextMenuRequested,this,[open]{open();});
        for(auto key:{QKeySequence(Qt::Key_Menu),QKeySequence("Shift+F10")}) {
            auto *sc=new QShortcut(key,layers);sc->setContext(Qt::WidgetShortcut);
            connect(sc,&QShortcut::activated,this,open);
        }
        auto *popup=new QToolButton;
        popup->setAccessibleName("Layer commands");popup->setToolTip("Add, remove, reorder and show layers");
        popup->setText("Layers");popup->setMenu(menu);popup->setPopupMode(QToolButton::InstantPopup);
        details->addWidget(popup);
    }
    void setupDrawing(QVBoxLayout *tools) {
        auto *exclusive=new QActionGroup(this);
        auto *paint=ribbon->group(1,"Tools");
        auto *menu=commands->addMenu("Drawing");
        auto tool=[&](QString label,QString id,QString key,QIcon icon) {
            auto *a=action(menu,label,key,[this,id]{grid->tool=id;},icon);
            a->setCheckable(true);exclusive->addAction(a);
            paint->action(a,label,icon);
            auto *b=new QToolButton;
            b->setDefaultAction(a);b->setAccessibleName(label);
            b->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
            b->setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Preferred);
            tools->addWidget(b);
            return a;
        };
        pencil=tool("Pencil","pencil","B",author::icon(Icon::Pencil));pencil->setChecked(true);
        tool("Eraser","erase","E",author::icon(Icon::Eraser));
        tool("Fill","fill","G",author::icon(Icon::Fill));
        tool("Sample","pick","I",author::icon(Icon::Picker));
        tool("Line","line","L",author::icon(Icon::Line));
        tool("Rectangle","rect","R",author::icon(Icon::Rectangle));
        QPixmap circle(24,24);circle.fill(Qt::transparent);
        QPainter p(&circle);p.setRenderHint(QPainter::Antialiasing);p.setPen(QPen(palette().text().color(),2));p.drawEllipse(3,5,18,14);p.end();
        tool("Ellipse","ellipse","O",circle);
        tool("Move","shift","V",author::icon(Icon::Pan))->setToolTip("Move pixels in this frame · V · Edges crop");
        tool("Select","select","M",author::icon(Icon::UV))->setToolTip("Drag a rectangle · M · Escape clears selection");
        action(menu,"Deselect","Ctrl+Shift+D",[this]{grid->selection={};grid->update();});
        auto *solid=new QCheckBox("Filled");
        connect(solid,&QCheckBox::toggled,this,[this](bool on){grid->filled=on;grid->setFocus();});
        tools->addWidget(solid);
        auto *fill=action(menu,"Filled shapes","Shift+G",[solid]{solid->click();});
        fill->setCheckable(true);
        connect(solid,&QCheckBox::toggled,fill,&QAction::setChecked);
        solid->setToolTip("Fill rectangles and ellipses · Shift+G");
        auto *ink=action(menu,"Paint color…","C",[this]{color->click();},author::icon(Icon::Brush));
        ink->setVisible(!seq.tile);
        group(1,"Color and shapes",{ink,fill});
        brush->setRange(1,16);brush->setSuffix(" px");brush->setPrefix("Size  ");
        brush->setAccessibleName("Brush size");brush->setToolTip("Brush size · [ and ]");
        tools->addWidget(brush);
        connect(brush,&QSpinBox::valueChanged,this,[this](int n){grid->brush=n;});
        auto *smaller=action(menu,"Smaller brush","[",[this]{brush->stepDown();});
        auto *larger=action(menu,"Larger brush","]",[this]{brush->stepUp();});
        group(1,"Brush size",{smaller,larger});
        tools->addStretch();
    }
    void setupPreview(QVBoxLayout *side) {
        preview->setAlignment(Qt::AlignCenter);preview->setFixedSize(previewSize+2,previewSize+2);
        side->addWidget(preview,0,Qt::AlignCenter);
        counter->setAlignment(Qt::AlignCenter);side->addWidget(counter);
        play->setCheckable(true);play->setAutoDefault(false);play->setAccessibleName("Play animation");
        side->addWidget(play);
        connect(play,&QPushButton::toggled,this,[this](bool playing){
            play->setIcon(author::icon(playing?Icon::Pause:Icon::Play));
            play->setText(playing?"Pause":"Play animation");
            pose=index;showPose();grid->setFocus();
        });
        play->setChecked(true);
        connect(&timer,&QTimer::timeout,this,[this]{
            if(!play->isChecked() || grid->drawing)return;
            auto name=seq.marks.at(index).toObject()["clip"].toString();
            if(!name.isEmpty()) {
                do {pose=(pose+1)%seq.frames.size();}while(seq.marks.at(pose).toObject()["clip"]!=name);
            } else if(sameGroup(pose+1))++pose;
            else while(sameGroup(pose-1))--pose;
            showPose();
        });
        color->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        color->setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Preferred);
        color->setAccessibleName("Paint color");
        color->setText(seq.tile?"Tile palette":"Color…");
        color->setEnabled(!seq.tile);
        side->addWidget(color);
        connect(color,&QToolButton::clicked,this,[this]{
            if(SpritePage::resume(this,"color"))return;
            auto *tab=new SpritePage(this);
            tab->setWindowTitle("Paint color");
            auto *picker=new QColorDialog(grid->ink,tab);
            picker->setOptions(QColorDialog::DontUseNativeDialog|QColorDialog::ShowAlphaChannel);
            picker->setWindowFlags(Qt::Widget);
            (new QVBoxLayout(tab))->addWidget(picker);
            connect(picker,&QColorDialog::colorSelected,tab,[this,tab](QColor c){tab->accept();setInk(c);});
            connect(picker,&QDialog::rejected,tab,&QDialog::reject);
            tab->openTab("color");picker->show();
        });
        auto *swatches=new QGridLayout;swatches->setSpacing(3);
        auto colors=seq.tile?tileColors():QList<QColor>{Qt::white,Qt::black,QColor("#56667c"),QColor("#b1c2cc"),
            QColor("#942b47"),QColor("#f45e54"),QColor("#ffa34d"),QColor("#ffe475"),
            QColor("#29543b"),QColor("#63bb55"),QColor("#74e6bd"),QColor("#a3e6ff"),
            QColor("#35316a"),QColor("#4488d9"),QColor("#a66eda"),QColor("#ff96bd")};
        for(int i=0;i<colors.size();++i) {
            auto c=colors[i];
            auto *b=new QToolButton;
            b->setFixedSize(compact?20:29,compact?14:20);
            QString label=c.alpha()?c.name():"Transparent";
            b->setAccessibleName(label);b->setToolTip(label);
            b->setStyleSheet("background:"+label+";border:1px solid #718189;border-radius:3px;");
            if(!c.alpha())b->setText("×");
            connect(b,&QToolButton::clicked,this,[this,c]{setInk(c);});
            swatches->addWidget(b,i/4,i%4);
        }
        side->addLayout(swatches);
        side->addStretch();setInk(colors[seq.tile?1:0]);
        grid->pick=[this](QColor c){setInk(c);};
    }


    void frameMarker(QString field) {
        auto *bar=inlineBar();
        const bool point=field=="points", spatial=point || field=="pivot";
        auto *name=new QComboBox;
        name->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Fixed);
        name->setAccessibleName(point?"Attachment name":field);
        name->setEditable(true);name->setInsertPolicy(QComboBox::NoInsert);
        name->lineEdit()->setMaxLength(24);
        name->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        name->setMinimumContentsLength(5);
        name->lineEdit()->setPlaceholderText(point?"Point name":field+" name");
        if(point)name->addItems(grid->mark["points"].toObject().keys());
        else {
            for(auto v:seq.marks) {
                auto text=v.toObject()[field].toString();
                if(!text.isEmpty() && name->findText(text)<0)name->addItem(text);
            }
            name->setEditText(grid->mark[field].toString());
        }
        bar->insertWidget(0,name,1);
        name->setVisible(field!="pivot");
        auto *set=new QPushButton(spatial?"Click pixel":"Set");
        set->setEnabled(!spatial);
        bar->insertWidget(1,set);
        set->setVisible(!point);
        auto *clear=new QPushButton("Remove");
        clear->setAccessibleName("Remove "+field);
        bar->insertWidget(2,clear);
        const int target=index;
        auto update=[=](bool remove,QPoint xy={}) {
            if(index!=target){closeOptions();status->setText("Select the frame and reopen the command.");return;}
            auto label=name->currentText().trimmed();
            if((point || !spatial) && label.isEmpty() && (!remove || point)){name->setFocus();return;}
            QJsonValue value=spatial?QJsonValue(Array{xy.x(),xy.y()}):QJsonValue(label);
            if(remove)value=QJsonValue::Null;
            if(point) {
                Obj points{{label,value}};
                value=points;
            }
            change({{"action","mark"},{"merge",true},{"mark",Obj{{field,value}}}});
            closeOptions();
        };
        connect(clear,&QPushButton::clicked,this,[update]{update(true);});
        connect(set,&QPushButton::clicked,this,[update]{update(false);});
        if(spatial) {
            grid->stamp=[update](QPoint xy){update(false,xy);};
            grid->dismiss=[this]{closeOptions();};
            status->setText("Click the pixel grid to place the marker. Esc cancels.");
        } else connect(name->lineEdit(),&QLineEdit::returnPressed,set,&QPushButton::click);
        if(field=="pivot")grid->setFocus();else {name->setFocus();name->lineEdit()->selectAll();}
    }
    void setupFrames() {
        commands->addMenu(frameMenu);
        auto *range=action(frameMenu,"Edit range…","Ctrl+R",[this]{rangeDialog();});
        clearRange=action(frameMenu,"End range","Ctrl+Shift+R",[this]{resetRange();refresh();});
        group(2,"Frame range",{range,clearRange});
        if(!seq.tile && (seq.prop || seq.frames.first().size()!=QSize(320,240))) {
            auto marker=[this](QString title,QString field){
                return action(frameMenu,title,{},[this,field]{frameMarker(field);});
            };
            group(2,"Markers",{marker("Name clip…","clip"),marker("Set pivot…","pivot"),
                               marker("Attachment point…","points"),marker("Frame event…","event")});
        }
        auto *timing=action(frameMenu,"Frame duration","D",[this]{duration->setFocus();duration->selectAll();});
        timing->setVisible(seq.prop);
        if(seq.prop) {
            duration->setToolTip("Edit frame duration · D · Enter returns to drawing");
        }
        auto operation=[this](QString text,QString key,Icon icon,QString op) {
            auto *a=action(frameMenu,text,key,[this,op]{command(op);},author::icon(icon));
            return a;
        };
        add=operation("Blank frame","Alt+N",Icon::New,"blank");
        duplicate=operation("Duplicate frame","Ctrl+D",Icon::Duplicate,"duplicate");
        remove=operation("Remove frame","Delete",Icon::Delete,"remove");
        auto move=[this](int step){change({{"action","moveFrame"},{"to",index+step}});};
        earlier=action(frameMenu,"Move earlier","Alt+Left",[move]{move(-1);},author::icon(Icon::Previous));
        later=action(frameMenu,"Move later","Alt+Right",[move]{move(1);},author::icon(Icon::Next));
        reverse=action(frameMenu,"Reverse frames",{},[this]{command("reverse");});
        group(0,"Frames",{duplicate,add,remove},duplicate);
        setupView();
        group(2,"Order",{earlier,later,reverse,timing});
        for(auto *a:{add,duplicate,remove,earlier,later,reverse})a->setVisible(seq.prop);
        strip->setDragEnabled(seq.prop);strip->setAcceptDrops(seq.prop);
        strip->reorder=[this](int from,int to){
            if(index==from)change({{"action","moveFrame"},{"to",to}});
        };
        frameMenu->addSeparator();
        auto *prev=action(frameMenu,"Previous frame",",",[this]{strip->setCurrentRow(neighbor(-1));},author::icon(Icon::Previous));
        auto *next=action(frameMenu,"Next frame",".",[this]{strip->setCurrentRow(neighbor(1));},author::icon(Icon::Next));
        prev->setShortcuts({QKeySequence(","),QKeySequence(Qt::Key_Left)});
        next->setShortcuts({QKeySequence("."),QKeySequence(Qt::Key_Right)});
        group(0,"Step",{prev,next});
        group(2,"Navigate",{prev,next});
        auto *copy=action(frameMenu,"Copy frame","Ctrl+C",[this]{QApplication::clipboard()->setImage(grid->selection.isEmpty()?seq.cell(index):seq.cell(index).copy(grid->selection));});
        auto *paste=action(frameMenu,"Paste frame","Ctrl+V",[this]{
            auto image=QApplication::clipboard()->image();
            if(image.size()!=(grid->selection.isEmpty()?grid->frame.size():grid->selection.size())){status->setText("Copy a frame of the same size.");return;}
            change({{"png",encode(image)}});
        });
        auto *previous=action(frameMenu,"Copy previous",{},[this]{change({{"copyFrom",neighbor(-1)}});});
        group(2,"Clipboard",{copy,paste,previous});
        auto *clear=action(frameMenu,"Clear frame","Shift+Delete",[this]{command("clear");});
        auto *reset=action(frameMenu,"Reset frame",{},[this]{command("reset");});
        auto *import=action(frameMenu,"Import frame…","Ctrl+I",[this]{importFrame();},author::icon(Icon::Import));
        auto *single=action(frameMenu,"Export frame…","Ctrl+Shift+E",[this]{save(true);},author::icon(Icon::ImageSave));
        group(2,"Pixels",{clear,reset});
        group(3,"Single frame",{import,single});
        strip->setContextMenuPolicy(Qt::CustomContextMenu);
        auto context=[this](QListWidgetItem *item){
            if(!item)return;
            strip->setCurrentItem(item);
            QMenu menu(this);
            menu.addAction("Edit frame "+item->text(),grid,[this]{grid->setFocus();});
            menu.addActions(frameMenu->actions());
            menu.exec(strip->viewport()->mapToGlobal(strip->visualItemRect(item).center()));
        };
        connect(strip,&QWidget::customContextMenuRequested,this,[this,context](QPoint p){context(strip->itemAt(p));});
        for(auto *target:QList<QWidget*>{strip,grid})
        for(auto key:{QKeySequence(Qt::Key_Menu),QKeySequence("Shift+F10")}) {
            auto *shortcut=new QShortcut(key,target);
            shortcut->setContext(Qt::WidgetShortcut);
            connect(shortcut,&QShortcut::activated,this,[this,context]{context(strip->currentItem());});
        }
        connect(strip,&QListWidget::currentRowChanged,this,[this](int i){select(i);});
        connect(strip,&QListWidget::itemActivated,this,[this]{grid->setFocus();});
    }
    void setupView() {
        auto *menu=commands->addMenu("View and playback");
        auto *line=action(menu,"Grid","H",[this]{grid->lines=!grid->lines;grid->update();});
        line->setCheckable(true);line->setChecked(true);
        auto *skin=action(menu,"Onion skin","N",[this]{grid->onion=!grid->onion;grid->update();});
        skin->setToolTip("Show previous frame in blue and next in pink · N");
        skin->setCheckable(true);
        auto *toggle=action(menu,"Play / pause","Space",[this]{play->click();},play->icon());
        toggle->setCheckable(true);toggle->setChecked(play->isChecked());
        connect(play,&QPushButton::toggled,toggle,[this,toggle](bool on){toggle->setChecked(on);toggle->setIcon(play->icon());});
        group(0,"Preview",{toggle,skin,line},toggle);
        auto *out=action(menu,"Zoom out","-",[this]{grid->changeZoom(-1,grid->rect().center());});
        auto *in=action(menu,"Zoom in","+",[this]{grid->changeZoom(1,grid->rect().center());});
        in->setShortcuts({QKeySequence("+"),QKeySequence("=")});
        auto *fit=action(menu,"Fit","F",[this]{grid->fit();});
        group(0,"Zoom",{fit,out,in});
        auto *transform=commands->addMenu("Transform frame");
        auto *mirror=action(transform,"Flip horizontal","X",[this]{command("flipX");},author::icon(Icon::Mirror));
        auto *vertical=action(transform,"Flip vertical","Y",[this]{command("flipY");});
        auto *rotate=action(transform,"Rotate 90°",{},[this]{command("rotate");});
        rotate->setEnabled(seq.frames[0].width()==seq.frames[0].height());
        group(2,"Transform",{mirror,vertical,rotate});
    }
    void search() {
        auto *row=inlineBar();
        auto *query=new QLineEdit;
        query->setAccessibleName("Find sprite command");
        query->setPlaceholderText("Tool or shortcut");
        auto *choices=new QListWidget;
        choices->setMaximumHeight(110);
        row->insertWidget(0,query,1);row->insertWidget(1,choices,2);
        for(auto a:actions)if(a && a->isVisible()) {
            auto *item=new QListWidgetItem(a->icon(),a->text()+"    "+a->shortcut().toString(QKeySequence::NativeText),choices);
            item->setData(Qt::UserRole,actions.indexOf(a));
            if(!a->isEnabled())item->setFlags(Qt::NoItemFlags);
        }
        auto filter=[choices](QString text){
            choices->setCurrentRow(-1);
            for(int i=0;i<choices->count();++i) {
                auto *item=choices->item(i);
                item->setHidden(!item->text().contains(text.trimmed(),Qt::CaseInsensitive));
                if(!item->isHidden() && item->flags().testFlag(Qt::ItemIsEnabled) && choices->currentRow()<0)
                    choices->setCurrentRow(i);
            }
        };
        auto run=[this,choices]{
            if(!choices->currentItem())return;
            auto a=actions[choices->currentItem()->data(Qt::UserRole).toInt()];
            closeOptions();
            if(a && a->isEnabled())a->trigger();
        };
        connect(query,&QLineEdit::textChanged,options,filter);
        connect(query,&QLineEdit::returnPressed,options,run);
        connect(choices,&QListWidget::itemActivated,options,run);
        for(auto key:{Qt::Key_Down,Qt::Key_Up}) {
            auto *step=new QShortcut(QKeySequence(key),query);
            step->setContext(Qt::WidgetShortcut);
            connect(step,&QShortcut::activated,options,[choices,key]{
                QKeyEvent e(QEvent::KeyPress,key,Qt::NoModifier);
                QApplication::sendEvent(choices,&e);
            });
        }
        filter({});query->setFocus();
    }
    void shortcuts() {customizeKeys(this,actions);}
    void saveDocument(bool finish=false) {
        pickFile(this,"Save editable sprite","Sprite document (*.picosprite)",seq.title+".picosprite",
                 [this,finish](const QString &path){
            QSaveFile file(path);
            auto bytes=QJsonDocument(seq.document()).toJson(QJsonDocument::Compact);
            if(!file.open(QIODevice::WriteOnly) || file.write(bytes)!=bytes.size() || !file.commit()){
                status->setText("Could not save this sprite document.");return;
            }
            saved=true;status->setText("Saved "+QFileInfo(path).fileName());
            if(finish)accept();
        });
    }
    void recover() {
        chooseDraft(this,[this](const Obj &entry){
            auto next=seq;
            auto kind=seq.tile?"tile":seq.prop?"prop":seq.frames.first().size()==QSize(320,240)?"background":"character";
            if(entry["kind"]!=kind) {
                status->setText("Open the matching sprite type first.");return;
            }
            if(seq.prop && !apply)next={};
            auto issue=next.restore(entry["document"].toObject());
            if(!issue.isEmpty()){status->setText(issue);return;}
            checkpoint();seq=next;index=qBound(0,entry["frame"].toInt(),int(next.frames.size())-1);
            resetRange();grid->selection={};grid->fit();refresh();
        });
    }
    void resizeEvent(QResizeEvent *event) override {
        SpritePage::resizeEvent(event);
        if(auto *bar=findChild<QWidget*>("DrawingShortcuts"))
            bar->setVisible(width()>=460 && height()>=420);
        if(auto *all=findChild<QToolButton*>("SpriteCommands"))
            all->setToolButtonStyle(width()<365?Qt::ToolButtonIconOnly:Qt::ToolButtonTextBesideIcon);
        if(compact) {
            const bool small=height()<395;
            previewSize=small?46:76;
            preview->setFixedSize(previewSize+2,previewSize+2);
            strip->setGridSize(small?QSize(70,43):QSize(76,55));
            strip->setIconSize(small?QSize(24,24):QSize(34,34));
            strip->setFixedHeight(small?65:79);
            if(!seq.frames.isEmpty() && pose<seq.frames.size())showPose();
        }
    }
    void report(const QString &message) {
        auto *notice=findChild<QLabel*>("SpriteNotice");
        if(!notice) {
            notice=new QLabel(this);
            notice->setObjectName("SpriteNotice");
            notice->setWordWrap(true);
            static_cast<QVBoxLayout*>(layout())->insertWidget(1,notice);
        }
        notice->setTextFormat(Qt::PlainText);
        notice->setText(message);
        notice->show();
    }
    void acceptDraft() {
        if(!apply) {
            if(saved)accept();else saveDocument(true);
            return;
        }
        auto issue=apply(seq);
        if(issue.isEmpty())accept();
        else report(issue);
    }
    bool eventFilter(QObject *watched,QEvent *event) override {
        // Claim the focused sprite tool's bindings before window-wide scene
        // actions, especially Save, Undo, Delete and command search.
        if((watched==grid || watched==strip) &&
           (event->type()==QEvent::ShortcutOverride || event->type()==QEvent::KeyPress)) {
            auto *key=static_cast<QKeyEvent*>(event);
            const QKeySequence code(key->keyCombination());
            const bool find=code==QKeySequence("Ctrl+Shift+P");
            QAction *match=nullptr;
            for(auto a:actions)if(a && a->isVisible() && a->shortcuts().contains(code)){match=a;break;}
            if(match || find) {
                event->accept();
                if(event->type()==QEvent::KeyPress) {
                    if(find)search();else if(match->isEnabled())match->trigger();
                }
                return true;
            }
        }
        return SpritePage::eventFilter(watched,event);
    }
    void reject() override {
        if(!apply && !saved && !past.isEmpty() &&
           QMessageBox::question(this,"Discard sprite edits?","Close without saving the editable sprite?",
                                 QMessageBox::Discard|QMessageBox::Cancel,QMessageBox::Cancel)!=QMessageBox::Discard)return;
        QDialog::reject();
    }
public:
    void focusFrame(int i){if(i>=0 && i<seq.frames.size())strip->setCurrentRow(i);}
    const auto &spriteActions() const {return actions;}
    SceneRibbon *commandRibbon() const {return ribbon;}
    Animator(QWidget *parent,Sequence draft,Apply fn,int initial)
        :SpritePage(parent),apply(std::move(fn)),seq(std::move(draft)),index(initial),pose(initial) {
        setWindowTitle(seq.title);setObjectName("SpriteAnimatorPage");
        auto *outer=new QVBoxLayout(this);
        outer->setContentsMargins(2,2,2,2);
        outer->setSpacing(2);
        auto *scroll=new QScrollArea;
        scroll->setFrameShape(QFrame::NoFrame);
        scroll->setWidgetResizable(true);
        scroll->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Ignored);
        auto *content=new QWidget;
        auto *layout=new QVBoxLayout(content);layout->setSpacing(compact?2:5);
        scroll->setWidget(content);
        outer->addWidget(scroll,1);
        if(compact) {
            layout->setContentsMargins(5,5,5,5);
            setStyleSheet("QToolButton,QPushButton { padding:0px 3px; }");
            strip->setIconSize({34,34});strip->setGridSize({76,55});strip->setFixedHeight(79);
        }
        ribbon->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Fixed);
        layout->addWidget(ribbon);
        ribbon->problems->hide();
        ribbon->search->setToolTip("Search sprite commands · Ctrl+Shift+P");
        connect(ribbon->search,&QToolButton::clicked,this,[this]{search();});
        grid->installEventFilter(this);strip->installEventFilter(this);
        visibility=[this](bool visible){
            if(!visible){timer.stop();grid->cancel();return;}
            loadKeys(actions);
            showPose();
            grid->setFocus();
        };
        auto *all=new QToolButton;
        all->setObjectName("SpriteCommands");
        all->setIcon(studio_icons::glyph(studio_icons::Mark::More));
        all->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        all->setText("Commands");all->setAccessibleName("Sprite commands");
        all->setPopupMode(QToolButton::InstantPopup);all->setMenu(commands);
        all->setToolTip("All sprite commands · F10 shows ribbon key tips");
        ribbon->quick->addWidget(all);
        undo=action(commands,"Undo","Ctrl+Z",[this]{history(false);},author::icon(Icon::Undo));
        redo=action(commands,"Redo","Ctrl+Shift+Z",[this]{history(true);},author::icon(Icon::Redo));
        redo->setShortcuts({QKeySequence("Ctrl+Shift+Z"),QKeySequence("Ctrl+Y")});
        group(0,"History",{undo,redo});
        auto *body=new QHBoxLayout;
        auto *bar=new QWidget;
        auto *tools=new QVBoxLayout(bar);
        tools->setContentsMargins(0,0,0,0);
        tools->setSpacing(compact?1:3);
        setupDrawing(tools);
        body->addWidget(bar);
        bar->setObjectName("DrawingShortcuts");
        body->addWidget(grid,1);
        auto *side=new QVBoxLayout;side->setSpacing(compact?2:5);setupPreview(side);body->addLayout(side);
        layout->addLayout(body,1);
        auto *details=new QHBoxLayout;
        caption->setObjectName("PanelHeading");
        caption->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
        details->addWidget(caption,1);
        setupLayers(details);
        if(seq.prop) {
            duration->setRange(1,30);duration->setSuffix(" × 120 ms");
            duration->setAccessibleName("Frame duration");duration->setKeyboardTracking(false);
            details->addWidget(new QLabel("Hold"));details->addWidget(duration);
            auto *allTimes=new QPushButton("Set all");
            allTimes->setToolTip("Use this frame's duration for the entire animation");
            details->addWidget(allTimes);
            connect(duration,&QSpinBox::valueChanged,this,[this](int n){change({{"hold",n}});});
            connect(allTimes,&QPushButton::clicked,this,[this]{change({{"ticks",duration->value()}});grid->setFocus();});
        } else {
            duration->setParent(this);duration->hide();
            auto *hint=new QLabel(seq.tile?"Fixed tile slots":"Fixed gameplay poses");
            hint->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
            hint->setToolTip(hint->text());
            details->addWidget(hint,1);
            if(compact)hint->hide();
        }
        if(compact && seq.prop) {
            // Keep the layer picker and timing fields reachable independently.
            auto *timing=new QHBoxLayout;
            timing->addStretch();
            while(details->count()>3)timing->addItem(details->takeAt(3));
            layout->addLayout(details);
            layout->addLayout(timing);
        } else layout->addLayout(details);
        layout->addWidget(strip);
        setupFrames();
        auto *exportSheet=action(commands,"Export sheet…","Ctrl+E",[this]{save(false);},author::icon(Icon::Export));
        auto *saveDraft=action(commands,apply?"Apply":"Save sprite…","Ctrl+S",[this]{acceptDraft();});
        auto *keys=action(commands,"Shortcuts…","F1",[this]{shortcuts();});
        saveDraft->setIcon(author::icon(Icon::Save));
        group(3,"Animation",{exportSheet,saveDraft},exportSheet);
        auto *recoverDraft=action(commands,"Recover draft…",{},[this]{recover();});
        auto *document=action(commands,"Save editable copy…","Ctrl+Shift+S",[this]{saveDocument();},author::icon(Icon::Save));
        document->setVisible(seq.expandable());
        group(3,"Draft",{document,recoverDraft});
        group(3,"Help",{keys});
        backup.setSingleShot(true);backup.setInterval(300);
        connect(&backup,&QTimer::timeout,this,[this]{
            if(!saveDraftFile(draftId,seq,index))status->setText("Could not save recovery copy");
        });
        connect(this,&QDialog::finished,this,[this]{backup.stop();discardDraft(draftId);});
        loadKeys(actions);
        ribbon->finish(actions);
        if(screen()->availableGeometry().height()<680 && !QSettings("PicoGameEngine","SceneStudio").contains("sprite/ribbon/state"))
            ribbon->setMode(SceneRibbon::Collapsed);
        auto *help=footer->addButton("Shortcuts…",QDialogButtonBox::HelpRole);
        connect(help,&QPushButton::clicked,keys,&QAction::trigger);
        footer->addButton(QDialogButtonBox::Cancel);
        auto *ok=footer->addButton(QDialogButtonBox::Apply);
        ok->setText(saveDraft->text());
        connect(ok,&QPushButton::clicked,saveDraft,&QAction::trigger);
        connect(footer,&QDialogButtonBox::rejected,this,&QDialog::reject);
        auto *bottom=new QHBoxLayout;
        status->setText("Right erases · Shift picks · Wheel zooms");
        status->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
        bottom->addWidget(status,1);bottom->addWidget(footer);
        outer->addLayout(bottom);
        // F1 and Commands retain the shortcut list when the dock is narrow.
        if(compact)help->hide();
        grid->info=[this](QString s){status->setText(s);};
        grid->preview=[this](const QImage &frame){preview->setPixmap(thumbnail(frame,previewSize));};
        grid->composite=[this](const QImage &image){return seq.composite(index,image);};
        grid->commit=[this](const QImage &frame){
            auto next=seq;
            if(ranged()) {
                for(auto step:grid->steps) {
                    int i=first;
                    auto op=step.toObject();op["through"]=last;
                    auto error=next.modify(i,op);
                    if(!error.isEmpty()){select(index);status->setText(error);return;}
                }
            } else if(seq.layers.isEmpty())next.frames[index]=frame;
            else {
                next.layers[next.layer].cells[index]=frame;
                next.frames[index]=next.composite(index);
            }
            if(next.frames==seq.frames && next.layers==seq.layers)return;
            checkpoint();seq=next;refresh();
        };
        for(auto *b:findChildren<QPushButton*>())b->setAutoDefault(false);
        for(auto *spin:{brush,duration})for(auto key:{Qt::Key_Return,Qt::Key_Enter}) {
            auto *done=new QShortcut(QKeySequence(key),spin);
            done->setContext(Qt::WidgetWithChildrenShortcut);
            connect(done,&QShortcut::activated,this,[this,spin]{spin->interpretText();grid->setFocus();});
        }
        refresh();
        resize(QSize(1020,724).boundedTo(screen()->availableGeometry().size()-QSize(30,60)));
        grid->setFocus();
    }
};
}

QString shortcutCommand(const Obj &args,Obj &result) {
    Sequence seq;
    auto issue=create(seq,{},{});
    if(!issue.isEmpty())return issue;
    Animator editor(nullptr,seq,[](const Sequence &){return QString();},0);
    auto request=args;
    if(request.value("command")=="Save sprite…")request["command"]="Apply";
    return configureKeys(editor.spriteActions(),request,result);
}
QString ribbonSettings(const Obj &args,Obj &result) {
    Sequence seq;
    auto issue=create(seq,{},{});
    if(!issue.isEmpty())return issue;
    Animator editor(nullptr,seq,[](const Sequence &){return QString();},0);
    return editor.commandRibbon()->settingsCommand(args,result);
}

void edit(QWidget *parent,Sequence seq,Apply apply,int index,QString target) {
    if(SpritePage::resume(parent,target)) {
        auto *shelf=spriteShelf(parent);
        if(auto *page=dynamic_cast<Animator*>(shelf->form(shelf->currentIndex())))page->focusFrame(index);
        return;
    }
    if(parent && apply) {
        apply=[owner=QPointer<QWidget>(parent),apply](const Sequence &draft) {
            if(!owner || owner->property("spriteClosed").toBool())
                return QString("Original target closed. Reopen it before applying.");
            return apply(draft);
        };
        if(auto *form=qobject_cast<QDialog*>(parent))
            QObject::connect(form,&QDialog::finished,form,[form]{form->setProperty("spriteClosed",true);});
    }
    const bool tile=seq.tile;
    auto *editor=new Animator(parent,std::move(seq),std::move(apply),index);
    editor->openTab(target,true);
    if(tile) {
        // The tile form owns its working copy. Give the painter its space
        // while it is active and reveal the same form on return.
        auto *shelf=spriteShelf(editor);
        auto *host=shelf?qobject_cast<QMainWindow*>(shelf->window()):nullptr;
        auto *tools=host?host->findChild<QTabWidget*>("StudioTools"):nullptr;
        if(!tools || !tools->isAncestorOf(parent))return;
        auto *other=static_cast<ToolShelf*>(tools)->panel;
        auto *a=qobject_cast<QDockWidget*>(shelf->panel->parentWidget());
        auto *b=qobject_cast<QDockWidget*>(other->parentWidget());
        if(!a || !b || host->dockWidgetArea(a)!=host->dockWidgetArea(b) || !other->isVisible())return;
        auto *toggle=shelf->panel->toggleAction();
        other->toggleAction()->setChecked(false);
        QObject::connect(toggle,&QAction::toggled,editor,[other,owner=QPointer<QWidget>(parent)](bool open){
            if(!owner || !other->toggleAction()->isEnabled())return;
            if(!open)other->open();
            else other->toggleAction()->setChecked(false);
        });
        QObject::connect(editor,&QDialog::finished,parent,[other]{if(other->toggleAction()->isEnabled())other->open();});
    }
}

static void chooseSource(QWidget *parent,const Library &library,Apply apply,QString asset,
                         const author::Document *original,int pose,const QString &sheetPath) {
    auto &d=*new SpritePage(parent);
    d.setObjectName("SpriteSource");d.setWindowTitle("New sprite");
    // Draft models and temporary asset libraries may disappear before the next preview.
    const auto *model=original?&d.keep<author::Document>(*original):nullptr;
    auto *layout=new QVBoxLayout(&d);
    const bool small=d.screen()->availableGeometry().height()<680;
    if(small)layout->setContentsMargins(6,6,6,6);
    auto *intro=new QLabel(apply?"Create an editable sprite":"Create an animation or open an existing sprite");
    intro->setObjectName("PanelHeading");intro->setWordWrap(true);
    layout->addWidget(intro);
    auto *body=new QHBoxLayout;layout->addLayout(body,1);
    auto *form=new QFormLayout;
    if(small)form->setVerticalSpacing(2);
    form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    body->addLayout(form,1);
    auto *source=new QComboBox;
    source->addItems({"Blank canvas","PNG sprite sheet","3D model","GIF or APNG","Sprite document","Recover draft"});
    source->setAccessibleName("Start with");
    auto *name=new QLineEdit("Sprite");name->setMaxLength(36);name->setAccessibleName("Sprite name");
    form->addRow("Start &with",source);form->addRow("&Name",name);
    auto *load=new QPushButton("Choose PNG…");
    form->addRow("Source",load);
    auto spin=[&](QString label,int low,int high,int n) {
        auto *box=new QSpinBox;
        box->setRange(low,high);box->setValue(n);
        box->setAccessibleName(label);box->setKeyboardTracking(false);
        form->addRow(label,box);return box;
    };
    auto *w=spin("Frame width",1,128,32),*h=spin("Frame height",1,128,32);
    auto *mesh=new QComboBox;
    mesh->setMinimumContentsLength(12);mesh->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    mesh->setAccessibleName("3D asset");
    for(auto it=library.cbegin();it!=library.cend();++it) {
        if(it.key()=="terrain" || it->terrain || !it->billboard.isEmpty())continue;
        mesh->addItem(it->name==it.key()?it.key():it->name+"  ·  "+it.key(),it.key());
    }
    if(!asset.isEmpty())mesh->setCurrentIndex(mesh->findData(asset));
    else if(mesh->findData("crate")>=0)mesh->setCurrentIndex(mesh->findData("crate"));
    form->addRow("Model",mesh);
    auto *generate=new QPushButton("Generate 3D model…");
    form->addRow(generate);
    auto *mode=new QComboBox;
    mode->setAccessibleName("Render mode");
    mode->addItem("Turntable","turntable");mode->addItem("Animation poses","poses");mode->addItem("Still","still");
    mode->addItem("Directional poses","directions");

    form->addRow("Render",mode);
    auto *size=spin("Render size",8,128,32);
    auto *count=spin("Frames",1,16,1);
    auto *sample=spin("Pose",1,1,1);
    auto *first=spin("First frame",1,512,1),*last=spin("Last frame",1,512,1);
    auto *front=new QComboBox;
    front->addItems({"+X","+Z","−X","−Z"});front->setAccessibleName("Front");
    form->addRow("Front",front);
    auto *elevation=spin("Elevation",-45,75,15);
    elevation->setSuffix("°");
    auto *outline=new QCheckBox("Outline"),*limited=new QCheckBox("Pixel palette");
    form->addRow(outline);form->addRow(limited);
    auto *side=new QVBoxLayout;body->addLayout(side);
    auto *preview=new QLabel;
    preview->setFixedSize(168,168);preview->setAlignment(Qt::AlignCenter);
    auto *summary=new QLabel;
    summary->setAlignment(Qt::AlignCenter);summary->setWordWrap(true);
    summary->setFixedWidth(168);
    side->addWidget(preview);side->addWidget(summary);side->addStretch();
    auto *hint=new QLabel;hint->setWordWrap(true);hint->setMinimumWidth(320);
    layout->addWidget(hint);
    auto *buttons=new QDialogButtonBox(QDialogButtonBox::Ok|QDialogButtonBox::Cancel);
    layout->addWidget(buttons);
    auto *ok=buttons->button(QDialogButtonBox::Ok);
    ok->setText("Edit frames");ok->setDefault(true);
    auto &png=d.keep<QString>(),&animated=d.keep<QString>();
    auto &document=d.keep<Obj>(),&recovered=d.keep<Obj>();
    auto &draft=d.keep<Sequence>();
    auto &animation=d.keep<QTimer>(),&debounce=d.keep<QTimer>();
    debounce.setSingleShot(true);
    auto &current=d.keep<int>();
    auto show=[=,&current,&draft,&animation,&d]{
        if(draft.frames.isEmpty())return;
        preview->setPixmap(thumbnail(draft.frames[current],168));
        if(d.isVisible() && draft.frames.size()>1)animation.start(120*draft.holds[current]);
    };
    d.visibility=[show,&animation](bool visible){if(visible)show();else animation.stop();};
    QObject::connect(&animation,&QTimer::timeout,&d,[show,&draft,&current]{
        if(draft.frames.size()>1){current=(current+1)%draft.frames.size();show();}
    });
    auto build=[=,&animation,&current,&draft,&png,&animated,&document,&recovered]{
        animation.stop();current=0;
        Obj spec{{"name",name->text()}};
        int kind=source->currentIndex();
        if(kind<2) {
            spec["width"]=w->value();spec["height"]=h->value();
            if(kind==1)spec["sheet"]=png;
            else spec["count"]=count->value();
        } else if(kind==3) {
            spec["animation"]=animated;
            spec["first"]=first->value()-1;spec["last"]=last->value()-1;
        } else if(kind>=4) {
            auto doc=kind==4?document:recovered;
            doc["name"]=name->text();
            spec=Obj{{"document",doc}};
        } else {
            if(mode->currentData()=="poses" || mode->currentData()=="directions") {
                spec["first"]=first->value()-1;spec["last"]=last->value()-1;
            }
            if(!model) {
                if(mesh->currentData().canConvert<Obj>())spec["recipe"]=mesh->currentData().toJsonObject();
                else spec["asset"]=mesh->currentData().toString();
            }
            spec["mode"]=mode->currentData().toString();
            spec["size"]=size->value();spec["count"]=count->value();
            spec["pose"]=sample->value()-1;spec["front"]=front->currentIndex();
            spec["elevation"]=elevation->value();spec["outline"]=outline->isChecked();spec["palette"]=limited->isChecked();
        }
        auto issue=create(draft,spec,library,kind==2?model:nullptr);
        if(kind==1 && png.isEmpty())issue="Choose a PNG. Set the size of one cell to slice a sheet from left to right, then top to bottom.";
        if(kind==4 && document.isEmpty())issue="Choose an editable .picosprite file.";
        if(kind==5 && recovered.isEmpty())issue="Choose a draft. Recover fixed gameplay poses from Sheet in the matching editor.";
        ok->setEnabled(issue.isEmpty());
        if(!issue.isEmpty()) {
            draft={};preview->clear();summary->clear();hint->setText(issue);return;
        }
        auto frame=draft.frames.first();
        summary->setText(QString("%1 × %2 pixels\n%3 frame%4").arg(frame.width()).arg(frame.height())
                         .arg(draft.frames.size()).arg(draft.frames.size()==1?"":"s")+
                         QString("\n%1 KiB RGBA").arg(frame.width()*frame.height()*draft.frames.size()/256.,0,'f',1));
        hint->setText(kind==3?"Durations round to 120 ms ticks. Import up to 16 consecutive frames.":
                      kind>=4?"Continue drawing with the original layers and frame holds.":kind==2?"The render uses a copy of the model. Edit individual frames after rendering.":
                      kind==1?"Set the dimensions of one frame. Cells are read left to right across each row.":
                              "Start with transparent frames. Add or duplicate frames as you draw.");
        show();
    };
    auto changed=[=,&debounce,&animation]{
        animation.stop();
        const int kind=source->currentIndex();
        const bool three=kind==2,turn=mode->currentData()=="turntable";
        form->setRowVisible(load,kind==1 || kind>=3);
        load->setText(kind==3?"Choose animation…":kind==4?"Open sprite…":kind==5?"Recover draft…":"Choose PNG…");
        form->setRowVisible(w,kind<2);form->setRowVisible(h,kind<2);
        bool multi=mode->currentData()=="directions" || mode->currentData()=="walk";
        bool showRange=kind==3 || (three && (mode->currentData()=="poses" || mode->currentData()=="directions"));
        form->setRowVisible(generate,!model && (!kind || three));
        auto *countLabel=qobject_cast<QLabel*>(form->labelForField(count));
        countLabel->setText(three && multi?"Directions":"Frames");
        count->setAccessibleName(countLabel->text());
        form->setRowVisible(first,showRange);form->setRowVisible(last,showRange);
        form->setRowVisible(mesh,three && !model);
        for(QWidget *control:QList<QWidget*>{mode,size,front,elevation,outline,limited})form->setRowVisible(control,three);
        form->setRowVisible(sample,three && !multi && mode->currentData()!="poses");
        form->setRowVisible(count,!kind || (three && (turn || multi)));
        ok->setEnabled(false);debounce.start(100);
    };
    QObject::connect(&debounce,&QTimer::timeout,&d,build);
    auto chooseModel=[=]{
        if(source->currentIndex()!=2)return;
        try {
            auto recipe=mesh->currentData().toJsonObject();
            auto doc=model?*model:!recipe.isEmpty()?author::generate(recipe):
                     author::Document::fromAsset(library.value(mesh->currentData().toString()));
            const int n=doc.clip.poses.size();
            sample->setMaximum(qMax(1,n));sample->setValue(model?pose+1:1);
            first->setMaximum(qMax(1,n));last->setMaximum(qMax(1,n));
            first->setValue(1);last->setValue(qBound(1,n,16));
            const bool walking=author::canWalk(doc.generator);
            if(walking && mode->findData("walk")<0)mode->addItem("Walk cycle","walk");
            if(!walking && mode->findData("walk")>=0)mode->removeItem(mode->findData("walk"));
            mode->setCurrentIndex(walking?mode->findData("walk"):n>1?1:!recipe.isEmpty()?2:0);
            front->setCurrentIndex(walking || !recipe.isEmpty()?1:doc.clip.front);
            elevation->setValue(qRound(doc.clip.elevation));
            if(!name->isModified() && !model) {
                auto title=mesh->currentText().section("  ·  ",0,0).left(36);
                name->setText(title.replace(QRegularExpression(R"([\/:.])"),"_"));
            }
        } catch(const QString &) { /* The preview reports the model error. */ }
        changed();
    };
    auto readSheet=[=,&animated,&document,&png,&draft,&animation,&debounce](const QString &path){
        QFile f(path);
        if(f.fileName().isEmpty())return;
        // A failed replacement must never offer Edit frames for the old file.
        debounce.stop();animation.stop();draft={};
        if(source->currentIndex()==4)document={};
        else if(source->currentIndex()==3)animated.clear();
        else png.clear();
        ok->setEnabled(false);preview->clear();summary->clear();load->setToolTip({});
        if(source->currentIndex()==4) {
            if(!f.open(QIODevice::ReadOnly) || f.size()>16*1024*1024) {
                hint->setText("Choose a sprite up to 16 MB.");return;
            }
            document=QJsonDocument::fromJson(f.readAll()).object();
            name->setText(document["name"].toString());changed();return;
        }
        if(!f.open(QIODevice::ReadOnly) || f.size()>3*1024*1024) {
            hint->setText("Choose an image up to 3 MB.");return;
        }
        if(source->currentIndex()==3) {
            const auto bytes=f.readAll();
            animated=QString::fromLatin1(bytes.toBase64());
            QImageReader reader(f.fileName(),"gif");
            int count=bytes.startsWith("GIF")?reader.imageCount():0;
            int pos=bytes.indexOf("acTL");
            if(!count && pos>=0 && pos+8<=bytes.size())count=int(qMin(512u,qFromBigEndian<quint32>(bytes.constData()+pos+4)));
            for(auto *field:{first,last})field->setMaximum(qBound(1,count,512));
            first->setValue(1);last->setValue(qBound(1,count,16));
            if(!name->isModified())name->setText(QFileInfo(f).completeBaseName().left(36));
            changed();return;
        }
        png=QString::fromLatin1(f.readAll().toBase64());
        QImageReader reader(f.fileName(),"png");
        auto dims=reader.size();
        int cells=reader.text("StudioHolds").split(',',Qt::SkipEmptyParts).size();
        if(cells>0 || dims.width()<=128)w->setValue(dims.width()/qMax(1,cells));
        if(dims.height()<=128)h->setValue(dims.height());
        if(!name->isModified())name->setText(QFileInfo(f).completeBaseName().left(36));
        load->setToolTip(f.fileName());changed();
    };
    QObject::connect(load,&QPushButton::clicked,&d,[=,&d,&recovered]{
        int kind=source->currentIndex();
        if(kind==5) {
            chooseDraft(&d,[=,&recovered](const Obj &row){
                if(source->currentIndex()!=5) {
                    hint->setText("Source type changed. Choose the draft again.");return;
                }
                if(row["kind"]!="prop") {
                    hint->setText("Open the matching gameplay sprite and choose Sheet → Recover draft…");return;
                }
                recovered=row["document"].toObject();name->setText(recovered["name"].toString());changed();
            });
            return;
        }
        pickFile(&d,"Open sprite",kind==4?"Sprite document (*.picosprite)":
                 kind==3?"Animation (*.gif *.apng *.png)":"PNG (*.png)",{},[=](QString path){
            if(source->currentIndex()==kind)readSheet(path);
            else hint->setText("Source type changed. Choose the file again.");
        });
    });
    QObject::connect(generate,&QPushButton::clicked,&d,[=,&d,&animation,showPreview=show] {
        animation.stop();
        auto recipe=author::pickGenerator(&d,library);
        if(recipe.isEmpty()) {showPreview();return;}
        auto base=recipe["kind"].toString()+" "+QString::number(recipe["seed"].toInt());
        auto label=base;
        for(int i=2;mesh->findText(label)>=0;++i)label=base+QString(" (%1)").arg(i);
        mesh->addItem(label,recipe);
        mesh->setCurrentIndex(mesh->count()-1);
        source->setCurrentIndex(2);
    });
    QObject::connect(mesh,&QComboBox::currentIndexChanged,&d,chooseModel);
    QObject::connect(mode,&QComboBox::currentIndexChanged,&d,changed);
    QObject::connect(front,&QComboBox::currentIndexChanged,&d,changed);
    QObject::connect(name,&QLineEdit::textChanged,&d,changed);
    for(auto *box:{w,h,size,count,sample,elevation,first,last})QObject::connect(box,&QSpinBox::valueChanged,&d,changed);
    for(auto *box:{outline,limited})QObject::connect(box,&QCheckBox::toggled,&d,changed);
    QObject::connect(source,&QComboBox::currentIndexChanged,&d,[=,&animated]{
        count->setValue(source->currentIndex()==2?8:1);
        if(source->currentIndex()==3) {
            first->setMaximum(512);last->setMaximum(512);first->setValue(1);last->setValue(1);
            animated.clear();
        }
        chooseModel();changed();
    });
    QObject::connect(buttons,&QDialogButtonBox::accepted,&d,&QDialog::accept);
    QObject::connect(buttons,&QDialogButtonBox::rejected,&d,&QDialog::reject);
    if(!sheetPath.isEmpty()) {
        const auto suffix=QFileInfo(sheetPath).suffix().toLower();
        source->setCurrentIndex(suffix=="picosprite"?4:suffix=="gif" || suffix=="apng"?3:1);
        readSheet(sheetPath);
    } else if(!asset.isEmpty() || model)source->setCurrentIndex(2);
    changed();debounce.stop();build();d.resize(QSize(560,370).boundedTo(d.screen()->availableGeometry().size()-QSize(30,60)));
    QObject::connect(&d,&QDialog::accepted,&d,[=,&draft,&animation,&debounce]{
        animation.stop();debounce.stop();
        edit(parent,draft,apply);
    });
    d.openTab();
    name->selectAll();name->setFocus();
}
void start(QWidget *parent,const Library &library,Apply apply,QString asset,const author::Document *model,int pose) {
    chooseSource(parent,library,apply,asset,model,pose,{});
}
void openProjectModel(QWidget *parent,const QDir &root,const QString &id) {
    QJsonValue data;
    Asset mesh;
    auto issue=project_assets::Store(root).read(id,data);
    if(!issue.isEmpty() || !unpackAsset(data.toObject(),mesh,issue) || mesh.terrain || !mesh.billboard.isEmpty()) {
        for(auto *w=parent;w;w=w->parentWidget()) {
            if(auto *host=qobject_cast<QMainWindow*>(w)) {
                host->statusBar()->showMessage(issue.isEmpty()?"Choose a mesh model.":issue,8000);
                break;
            }
        }
        return;
    }
    start(parent,{{mesh.key(),mesh}},{},mesh.key());
}
void openSheet(QWidget *parent,const QString &path) {
    chooseSource(parent,{}, {},{},nullptr,0,path);
}
}
