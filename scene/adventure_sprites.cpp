#include "king.hpp"
#include "king_animation.hpp"
#include "king_workspace.hpp"
#include <QBuffer>
#include <QTreeWidget>
#include <QMenu>
#include <QShortcut>
#include <QColorDialog>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QImageReader>
#include <QLabel>
#include <QListWidget>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPushButton>
#include <QScopedValueRollback>
#include <QSpinBox>
#include <QTimer>
#include <QToolBar>
#include <QVBoxLayout>

namespace king {
namespace {
using namespace animation;
using Obj=QJsonObject;
using Array=QJsonArray;

QString encode(const QImage &frame) {
    QBuffer bytes;
    bytes.open(QIODevice::WriteOnly);
    frame.save(&bytes,"PNG");
    return QString::fromLatin1(bytes.data().toBase64());
}

QImage decode(const QString &png,QSize size={}) {
    if(png.size()>512*1024)return {};
    QBuffer bytes;
    bytes.setData(QByteArray::fromBase64(png.toLatin1(),QByteArray::AbortOnBase64DecodingErrors));
    bytes.open(QIODevice::ReadOnly);
    QImageReader reader(&bytes,"png");
    const auto dimensions=reader.size();
    if(dimensions.isEmpty() || dimensions.width()>320 || dimensions.height()>240 ||
       (size.isValid() && dimensions!=size))return {};
    return reader.read().convertToFormat(QImage::Format_ARGB32);
}

struct Clip {
    QString key;
    QList<QImage> base,frames;
    QStringList names;
    int ticks=1;
    bool prop=false;

    QString load(const QString &manifest,const Obj &room,QString id) {
        key=id;
        QString issue;
        Graphics local;
        QScopedValueRollback<Graphics*> scope(graphics,&local);
        auto loadArt=[&](QString type,int from,int count) {
            for(int i=from;i<from+count;++i) {
                auto file=type+QString::number(i)+".png";
                QString problem;
                auto image=readGraphic(manifest,file,problem);
                if(image.isNull()) image=QImage(":/examples/King/assets/graphics/"+file);
                local.images.insert(file,image);
            }
        };
        if(key=="player") {
            loadArt("cast",0,6);
            loadArt("action",0,8);
            base=playerFrames();
            for(int i=0;i<base.size();++i)
                names<<(i<4?"Walk right":i<6?"Idle":i<10?"Walk left":i<14?"Pick up":i<18?"Talk":
                       i<22?"Pick up left":i<26?"Talk left":i<30?"Breathe":i<38?"Reaction":"Reaction left");
        } else {
            auto kind=key.section(':',0,0);
            int i=key.section(':',1).toInt();
            prop=kind=="props";
            auto row=room[kind].toArray().at(i).toArray();
            if((!prop && kind!="cast") || i<0 || key!=kind+":"+QString::number(i) || row.size()!=3)
                return "Select an existing cast or props placement.";
            if(prop) {
                base.append(propImage(manifest,row[0].toString(),issue));
                if(!issue.isEmpty())return issue;
            } else {
                int actorId=row[0].toInt();
                if(actorId<6 || actorId>15)return "Unknown character.";
                loadArt("cast",actorId,1);
                if(actorId==7 || actorId==8 || actorId==12)loadArt("walk",actorId==8?0:actorId==7?4:8,4);
                base=actor(actorId,0,0).frames;
                names={"Idle","Breathe","Blink","Talk","Talk"};
                while(names.size()<base.size()-8)names<<"Walk";
                for(auto mood:{"Shock","Angry","Worried","Happy"}) names<<mood<<QString(mood)+" talking";
            }
        }
        auto clips=room["clips"].toObject();
        const auto clip=clips.value(key).toObject();
        auto overrides=clip["frames"].toArray();
        ticks=clip.value("ticks").toInt(clip.contains("ticks")?0:1);
        if(ticks<1 || ticks>30 || (!prop && ticks!=1) ||
           (clips.contains(key) && (overrides.isEmpty() || (prop?overrides.size()>16:overrides.size()!=base.size()))))
            return "Check the animation length and frame timing.";
        if(prop && overrides.size()>1 && (base.first().width()>128 || base.first().height()>128))
            return "Use a prop up to 128 × 128 for animation.";
        for(int i=0;i<qMax(base.size(),overrides.size());++i) {
            auto frame=base.at(prop?0:i).convertToFormat(QImage::Format_ARGB32);
            auto png=overrides.at(i);
            if(!png.isUndefined() && !png.isString())return "Invalid sprite frame.";
            if(!png.toString().isEmpty())frame=decode(png.toString(),frame.size());
            if(frame.isNull())return "Check the PNG and dimensions for "+key;
            frames.append(frame);
            if(prop) names<<"Loop";
        }
        return {};
    }

    void store(Obj &room) const {
        auto clips=room["clips"].toObject();
        bool changed=frames.size()!=base.size() || ticks!=1;
        Array values;
        for(int i=0;i<frames.size();++i) {
            bool painted=frames[i]!=base[prop?0:i].convertToFormat(QImage::Format_ARGB32);
            values.append(painted?encode(frames[i]):QString(""));
            changed|=painted;
        }
        if(changed) clips[key]=Obj{{"frames",values},{"ticks",ticks}};
        else clips.remove(key);
        if(clips.isEmpty())room.remove("clips");
        else room["clips"]=clips;
    }

    QString modify(int &i,const Obj &args) {
        auto action=args["action"].toString();
        if(args.contains("ticks")) {
            ticks=args["ticks"].toInt();
            if(!prop || ticks<1 || ticks>30)return "Set prop timing from 1 to 30 ticks.";
        }
        if(action=="duplicate") {
            if(!prop || frames.size()>=16 || frames[0].width()>128 || frames[0].height()>128)
                return "Use up to 16 frames for props up to 128 × 128.";
            auto copy=frames[i];
            frames.insert(++i,copy);
            names<<"Loop";
        } else if(action=="remove") {
            if(!prop || frames.size()==1)return "Keep the last frame and all character poses.";
            frames.removeAt(i);
            names.removeLast();
            i=qMin(i,int(frames.size())-1);
        } else if(action=="reset")frames[i]=base[prop?0:i].convertToFormat(QImage::Format_ARGB32);
        else if(!action.isEmpty())return "Choose duplicate, remove or reset.";
        if(args.contains("copyFrom")) {
            int from=args["copyFrom"].toInt(-1);
            if(from<0 || from>=frames.size())return "Choose a source frame.";
            frames[i]=frames[from];
        }
        if(args.contains("png")) {
            auto frame=decode(args["png"].toString(),frames[i].size());
            if(frame.isNull())return "Import a PNG with the frame dimensions.";
            frames[i]=frame;
        }
        if(args.contains("pixels") && !args["pixels"].isArray())return "Provide an array of pixels.";
        for(auto raw:args["pixels"].toArray()) {
            auto pixel=raw.toArray();
            QPoint p(pixel.at(0).toInt(-1),pixel.at(1).toInt(-1));
            QColor color(pixel.at(2).toString());
            if(pixel.size()!=3 || !frames[i].rect().contains(p) || !color.isValid())return "Check the pixel and color.";
            frames[i].setPixelColor(p,color);
        }
        return {};
    }
};
}

QImage firstFrame(const Obj &room,const QString &key,QImage fallback) {
    auto png=room["clips"].toObject()[key].toObject()["frames"].toArray().at(0).toString();
    auto image=png.isEmpty()?QImage():decode(png);
    return image.isNull()?fallback:image;
}
QString animation::loadClips(const QString &manifest,const Obj &room,Graphics &target) {
    if(room.contains("clips") && !room["clips"].isObject())return "Invalid sprite animations.";
    int animated=0;
    for(auto key:room["clips"].toObject().keys()) {
        Clip clip;
        auto issue=clip.load(manifest,room,key);
        if(!issue.isEmpty())return issue;
        if(clip.prop && clip.frames.size()>1 && ++animated>8)return "Use up to eight animated props per room.";
        target.clips[room["id"].toInt()].insert(key,clip.frames);
    }
    return {};
}
QString checkClips(const QString &manifest,const Obj &room) {
    Graphics target;
    return loadClips(manifest,room,target);
}
QString spriteCommand(const QString &manifest,Obj &room,const Obj &args,Obj &result) {
    auto key=args["kind"].toString();
    if(key!="player")key+=":"+QString::number(args["index"].toInt(-1));
    Clip clip;
    auto issue=clip.load(manifest,room,key);
    if(!issue.isEmpty())return issue;
    int frame=args["frame"].toInt(args.contains("frame")?-1:0);
    if(frame<0 || frame>=clip.frames.size())return "Select an existing frame.";
    if(args["operation"]=="editSprite") {
        issue=clip.modify(frame,args);
        if(!issue.isEmpty())return issue;
        clip.store(room);
    }
    const auto &image=clip.frames[frame];
    result={{"key",key},{"frames",Array::fromStringList(clip.names)},{"frame",frame},{"ticks",clip.ticks},
            {"width",image.width()},{"height",image.height()},{"png",encode(image)}};
    return {};
}

}

namespace king {
namespace {
class PaintGrid final : public QWidget {
public:
    QImage frame;
    QColor ink=Qt::white;
    bool erase=false;
    std::function<void()> checkpoint,changed;
    std::function<void(QColor)> pick;
    PaintGrid() {
        setMinimumSize(180,160);
        setObjectName("AdventurePixels");
        setFocusPolicy(Qt::StrongFocus);
        setAccessibleName("Sprite pixels");
        setToolTip("Draw with the left button. Right erases. Shift-click samples a color.");
    }
private:
    QPoint last{-1,-1};
    int zoom() const {return qMax(1,qMin(width()/frame.width(),height()/frame.height()));}
    QPoint origin() const {return rect().center()-QRect(QPoint(),frame.size()*zoom()).center();}
    void paintEvent(QPaintEvent *) override {
        if(frame.isNull())return;
        QPainter p(this);
        auto scale=zoom();
        p.translate(origin());
        QRect area(QPoint(),frame.size()*scale);
        p.setClipRect(area);
        p.fillRect(area,QColor("#54576a"));
        for(int y=0;y<area.height();y+=8)
            for(int x=(y/8%2)*8;x<area.width();x+=16)p.fillRect(x,y,8,8,QColor("#626678"));
        p.drawImage(area,frame);
        if(scale>=7) {
            p.setPen(QColor(0,0,0,48));
            for(int x=0;x<area.width();x+=scale)p.drawLine(x,0,x,area.height());
            for(int y=0;y<area.height();y+=scale)p.drawLine(0,y,area.width(),y);
        }
    }
    void stroke(QMouseEvent *e,bool begin) {
        auto pos=e->position().toPoint()-origin();
        QPoint at(pos.x()/zoom(),pos.y()/zoom());
        if(pos.x()<0 || pos.y()<0 || !frame.rect().contains(at))return;
        if(e->modifiers()&Qt::ShiftModifier) {pick(frame.pixelColor(at));last={-1,-1};return;}
        if(begin || last.x()<0) {checkpoint();last=at;}
        QPainter p(&frame);
        p.setCompositionMode(QPainter::CompositionMode_Source);
        p.setPen(erase || e->buttons()&Qt::RightButton?QColor(Qt::transparent):ink);
        p.drawLine(last,at);
        p.drawPoint(at);
        p.end();
        last=at;
        changed();
        update();
    }
    void mousePressEvent(QMouseEvent *e) override {last={-1,-1};stroke(e,true);}
    void mouseMoveEvent(QMouseEvent *e) override {stroke(e,false);}
};
}

void Workspace::editSprite(bool player) {
    auto mode=section->currentIndex();
    if(!player && (mode<2 || mode>3 || !tree->currentItem()))return;
    auto key=player?QString("player"):QString(mode==2?"cast:":"props:")+QString::number(tree->indexOfTopLevelItem(tree->currentItem()));
    Clip clip;
    auto issue=clip.load(manifest,room,key);
    if(!issue.isEmpty()){QMessageBox::warning(this,"Sprite",issue);return;}
    QDialog dialog(this);
    dialog.setWindowTitle("Sprite and animation · "+(player?QString("Player"):tree->currentItem()->text(0)));
    auto layout=new QVBoxLayout(&dialog);
    auto bar=new QToolBar;
    bar->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    bar->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Fixed);
    layout->addWidget(bar);
    auto body=new QHBoxLayout;
    layout->addLayout(body,1);
    auto grid=new PaintGrid;
    body->addWidget(grid,1);
    auto side=new QVBoxLayout;
    body->addLayout(side);
    auto preview=new QLabel;
    preview->setFixedSize(144,144);
    preview->setAlignment(Qt::AlignCenter);
    preview->setStyleSheet("background:#27283b;");
    side->addWidget(preview);
    auto play=new QPushButton("Play animation");
    play->setCheckable(true);
    play->setChecked(true);
    side->addWidget(play);
    auto ticks=new QSpinBox;
    ticks->setRange(1,30);
    ticks->setValue(clip.ticks);
    ticks->setSuffix(" × 120 ms");
    ticks->setAccessibleName("Frame duration");
    ticks->setVisible(clip.prop);
    side->addWidget(ticks);
    auto size=clip.frames.first().size();
    side->addWidget(new QLabel(QString("%1 × %2 pixels").arg(size.width()).arg(size.height())));
    side->addStretch();
    auto strip=new QListWidget;
    strip->setAccessibleName("Animation frames");
    strip->setFlow(QListView::LeftToRight);
    strip->setViewMode(QListView::IconMode);
    strip->setWrapping(false);
    strip->setMovement(QListView::Static);
    strip->setIconSize({55,55});
    strip->setFixedHeight(110);
    layout->addWidget(strip);
    auto note=new QLabel("Left draws · Right erases · Shift-click picks a color. Apply changes only this placement in this room.");
    note->setWordWrap(true);
    layout->addWidget(note);
    auto buttons=new QDialogButtonBox(QDialogButtonBox::Apply|QDialogButtonBox::Cancel);
    layout->addWidget(buttons);
    int index=0,pose=0;
    QList<QPair<Clip,int>> history;
    auto undo=bar->addAction("Undo");
    undo->setEnabled(false);
    grid->checkpoint=[&]{
        if(history.size()>=48)history.removeFirst();
        history.append({clip,index});
        undo->setEnabled(true);
    };
    auto color=bar->addAction("Color…");
    color->setToolTip("Choose paint color · Shift-click a pixel to sample");
    auto erase=bar->addAction("Eraser");
    erase->setCheckable(true);
    connect(erase,&QAction::toggled,&dialog,[&](bool on){grid->erase=on;});
    grid->pick=[&](QColor c){
        if(!c.isValid())return;
        grid->ink=c;
        erase->setChecked(false);
        QPixmap swatch(18,18);
        swatch.fill(c);
        color->setIcon(swatch);
    };
    grid->pick(Qt::white);
    connect(color,&QAction::triggered,&dialog,[&]{grid->pick(QColorDialog::getColor(grid->ink,&dialog));});
    auto showPose=[&]{
        preview->setPixmap(QPixmap::fromImage(clip.frames[pose]).scaled(140,140,Qt::KeepAspectRatio,Qt::FastTransformation));
    };
    auto select=[&](int i){
        if(i<0)return;
        index=pose=i;
        grid->frame=clip.frames[i];
        grid->setMinimumSize(size.expandedTo({180,160}));
        grid->update();
        showPose();
    };
    connect(strip,&QListWidget::currentRowChanged,&dialog,select);
    grid->changed=[&]{
        clip.frames[index]=grid->frame;
        strip->item(index)->setIcon(QPixmap::fromImage(grid->frame));
        pose=index;
        showPose();
    };
    auto duplicate=bar->addAction("Duplicate frame");
    auto remove=bar->addAction("Remove frame");
    duplicate->setVisible(clip.prop);
    remove->setVisible(clip.prop);
    auto refresh=[&]{
        QSignalBlocker block(strip);
        strip->clear();
        for(int i=0;i<clip.frames.size();++i)
            new QListWidgetItem(QPixmap::fromImage(clip.frames[i]),QString::number(i+1)+" · "+clip.names[i],strip);
        strip->setCurrentRow(index);
        select(index);
        remove->setEnabled(clip.frames.size()>1);
        remove->setToolTip(remove->isEnabled()?"Remove this frame":"Keep one frame for the sprite.");
        duplicate->setEnabled(clip.frames.size()<16 && size.width()<=128 && size.height()<=128);
        duplicate->setToolTip("Up to 16 frames for props up to 128 × 128.");
    };
    connect(undo,&QAction::triggered,&dialog,[&]{
        if(history.isEmpty())return;
        auto prev=history.takeLast();
        clip=prev.first;
        index=prev.second;
        undo->setEnabled(!history.isEmpty());
        refresh();
    });
    auto change=[&](Obj args){
        auto draft=clip;
        int i=index;
        auto error=draft.modify(i,args);
        if(!error.isEmpty()){QMessageBox::warning(&dialog,"Frame",error);return;}
        grid->checkpoint();
        clip=draft;
        index=i;
        refresh();
    };
    connect(duplicate,&QAction::triggered,&dialog,[&]{change({{"action","duplicate"}});});
    connect(remove,&QAction::triggered,&dialog,[&]{change({{"action","remove"}});});
    bar->addAction("Copy previous",&dialog,[&]{change({{"copyFrom",(index+clip.frames.size()-1)%clip.frames.size()}});});
    bar->addAction("Reset frame",&dialog,[&]{change({{"action","reset"}});});
    bar->addAction("Import frame…",&dialog,[&]{
        QFile f(QFileDialog::getOpenFileName(&dialog,"Import frame",{},"PNG (*.png)"));
        if(!f.open(QIODevice::ReadOnly))return;
        change({{"png",QString::fromLatin1(f.read(512*1024).toBase64())}});
    });
    strip->setContextMenuPolicy(Qt::CustomContextMenu);
    auto context=[&](QPoint p){
        auto item=strip->itemAt(p);
        if(!item)return;
        strip->setCurrentItem(item);
        QMenu menu(&dialog);
        menu.addAction("Edit "+item->text(),grid,[grid]{grid->setFocus();});
        menu.addActions(bar->actions());
        menu.exec(strip->viewport()->mapToGlobal(p));
    };
    connect(strip,&QListWidget::customContextMenuRequested,&dialog,context);
    for(auto key:{QKeySequence(Qt::Key_Menu),QKeySequence("Shift+F10")}) {
        auto shortcut=new QShortcut(key,strip);
        shortcut->setContext(Qt::WidgetShortcut);
        connect(shortcut,&QShortcut::activated,&dialog,[&]{context(strip->visualItemRect(strip->currentItem()).center());});
    }
    refresh();
    QTimer timer;
    connect(&timer,&QTimer::timeout,&dialog,[&]{
        if(!play->isChecked())return;
        // Preview a motion independently of the surrounding runtime poses.
        int first=index,last=index;
        auto group=[&](int i){
            if(clip.prop)return 0;
            if(player)return i<4?0:i<6?1:i<10?2:i<26?3+(i-10)/4:i<30?7:8+(i-30)/2;
            int mood=clip.frames.size()-8;
            return i<5?0:i<mood?1+(i-5)/4:3+(i-mood)/2;
        };
        while(first>0 && group(first-1)==group(index))--first;
        while(last+1<clip.frames.size() && group(last+1)==group(index))++last;
        pose=pose>=last?first:pose+1;
        showPose();
    });
    connect(play,&QPushButton::toggled,&dialog,[&]{select(index);});
    connect(ticks,&QSpinBox::valueChanged,&dialog,[&](int n){timer.start(n*120);});
    timer.start(ticks->value()*120);
    connect(buttons,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);
    connect(buttons->button(QDialogButtonBox::Apply),&QPushButton::clicked,&dialog,[&]{
        auto draft=room;
        clip.ticks=ticks->value();
        clip.store(draft);
        auto error=apply(draft);
        if(error.isEmpty())dialog.accept();
        else QMessageBox::warning(&dialog,"Sprite",error);
    });
    dialog.resize(700,560);
    dialog.exec();
}
}
