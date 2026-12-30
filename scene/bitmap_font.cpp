#include "king_workspace.hpp"
#include "king.hpp"
#include "king_animation.hpp"
#include <QScopedValueRollback>
#include "sprite_grid.hpp"
#include "sprite_drafts.hpp"
#include <QUuid>
#include "sprite_panel.hpp"
#include "item_shortcuts.hpp"
#include "desktop_python.hpp"
#include "project_assets.hpp"
#include "studio_tools.hpp"
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFile>
#include <QFormLayout>
#include <QJsonDocument>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPushButton>
#include <QScrollArea>
#include <QSpinBox>
#include <QTextBrowser>
#include <QTimer>
#include <QTabBar>

namespace king {
using Obj=QJsonObject;
using Array=QJsonArray;

QString validateFont(const Obj &font) {
    auto range=[&](QString key,int low,int high){
        int value=font[key].toInt(-1);
        return value>=low && value<=high;
    };
    auto name=font["name"].toString();
    if(font.size()!=6 || name.trimmed().isEmpty() || name.size()>32 ||
       !std::all_of(name.cbegin(),name.cend(),[](QChar c){return c.isPrint();}) ||
       !range("spacing",0,4) || !range("baseline",5,9) || !range("weight",1,2) ||
       !QStringList{"outline","shadow","plain"}.contains(font["style"].toString()) ||
       !font["glyphs"].isObject())return "Check the font name, spacing, baseline, weight and style.";
    const auto glyphs=font["glyphs"].toObject();
    for(auto key:glyphs.keys()) {
        auto cell=glyphs[key].toObject();
        auto rows=cell["rows"].toArray();
        int w=cell["width"].toInt();
        if(key.size()!=1 || key[0].unicode()<32 || key[0].unicode()>126 || cell.size()!=2 ||
           rows.size()!=9 || w<1 || w>8)return "Use printable ASCII, a width of 1–8 and nine rows per glyph.";
        for(auto row:rows)if(row.toInt(-1)<0 || row.toInt()>=(1<<w))return "Glyph ink exceeds its width.";
    }
    return {};
}

namespace {
Obj defaultFont() {
    return {{"name","Dialogue"},{"spacing",0},{"baseline",7},{"weight",2},{"style","outline"},{"glyphs",Obj{}}};
}

// Use the actual player's layout and GS8 rasterizer. Only packaged code runs.
// User text, glyphs and room data travel separately through standard input.
QString render(const Obj &font,const Obj &room,bool blank,QString text,QImage image,Obj &out,const Obj &page,
               std::function<void(QImage &,const Obj &)> drawScene) {
    QString missing;
    for(auto &c:text) {
        if(c.unicode()<32 || c.unicode()>126) {
            if(!missing.contains(c))missing+=c;
            c='?';
        }
    }
    QFile file(":/scene/king.py");
    if(!file.open(QIODevice::ReadOnly))return "Cannot load the dialogue player.";
    auto code=QString::fromUtf8(file.readAll())+R"PY(
import sys
room, font, blank, text, page = json.load(sys.stdin)
g = Game(lambda i: room, '', {'blank':blank, 'king':False, 'lettering':font})
g.title = False
g.menu = []
g.pages = [text]
g.page = page
motion = g.motion() if page else {}
speech = motion.get("speech") or g.speech({})
if not speech:
    g.pages = [g.player+': '+text.split(': ',1)[-1]]
    speech = g.speech({})
seed = {chr(i+32):dict(width=(_advance(r)-2)//2,rows=list(r)+[0]*(9-len(r))) for i,r in enumerate(_ROWS)}
print(json.dumps([seed, speech, [glyph(i).hex() for i in range(95)], motion]))
)PY";
    Obj place{{"cast",room["cast"]},{"spots",Array{}}};
    for(auto k:{"motion","poseMarks"})if(room.contains(k))place[k]=room[k];
    if(room.contains("walk"))place["walk"]=room["walk"];
    DesktopPython script;
    const auto issue=script.launch("Font preview",code.toUtf8(),{},true);
    if(!issue.isEmpty())return issue;
    auto &process=script.proc;
    process.write(QJsonDocument(Array{place,font,blank,text,page}).toJson(QJsonDocument::Compact));
    process.closeWriteChannel();
    if(!process.waitForFinished(4000) || process.exitStatus()!=QProcess::NormalExit || process.exitCode()!=0)
        return script.failure("Font preview");
    auto answer=QJsonDocument::fromJson(process.readAllStandardOutput()).array();
    auto letters=answer.at(2).toArray(),speech=answer.at(1).toArray();
    if(letters.size()!=95 || speech.size()!=4)return "Cannot preview this dialogue.";
    int bytes=0;
    QList<QImage> sprites;
    for(auto raw:letters) {
        auto pixels=QByteArray::fromHex(raw.toString().toLatin1());
        bytes+=pixels.size();
        if(pixels.isEmpty() || pixels.size()%20)return "Incomplete glyph in font preview.";
        int w=pixels.size()/20;
        QImage data(reinterpret_cast<const uchar*>(pixels.constData()),w,20,w,QImage::Format_Indexed8);
        auto glyph=data.copy();
        glyph.setColorTable({0,qRgb(0,0,0),QColor::fromRgb(speech[2].toInt()).rgb()});
        sprites.append(glyph);
    }
    image=image.convertToFormat(QImage::Format_RGB32);
    auto motion=answer.at(3).toObject();
    drawScene(image,motion);
    out["pose"]=motion.value("poses").toArray().at(page["speaker"].toInt());
    QPainter painter(&image);
    int top=speech[1].toInt();
    for(auto line:speech[3].toArray()) {
        auto words=line.toString();
        int w=0;
        for(auto c:words) {
            if(c.unicode()<32 || c.unicode()>126)return "Invalid glyph in font preview.";
            w+=sprites.at(c.unicode()-32).width();
        }
        int x=qBound(4,speech[0].toInt()-w/2,316-w);
        for(auto c:words) {
            const auto &glyph=sprites.at(c.unicode()-32);
            painter.drawImage(x,top,glyph);
            x+=glyph.width();
        }
        top+=20;
    }
    painter.end();
    auto glyphs=font["glyphs"].toObject();
    for(auto key:glyphs.keys()) {
        auto rows=glyphs[key].toObject()["rows"].toArray();
        if(key!=" " && text.contains(key) && std::all_of(rows.cbegin(),rows.cend(),[](QJsonValue v){return v==0;}))missing+=key;
    }
    out["missing"]=missing;
    out["seed"]=answer.at(0);
    out["speech"]=speech;
    out["cacheBytes"]=bytes;
    out["packageBytes"]=QJsonDocument(font).toJson(QJsonDocument::Compact).size()+13;
    out["previewPng"]=sprites::encode(image);
    return {};
}
}

QString fontCommand(const QString &manifest,Obj &room,const Obj &args,Obj &result) {
    if(room.isEmpty())return "Open an adventure room.";
    QString issue;
    auto rooms=roomList(manifest,issue);
    if(!issue.isEmpty())return issue;
    Obj owner;
    QStringList names;
    for(auto entry:rooms) {
        auto info=entry.toObject();
        names<<info["name"].toString();
        if(info["id"]==room.value("id"))info=room;
        if(!info.contains("lettering"))continue;
        if(!owner.isEmpty())return "Keep one shared project font.";
        owner=info;
    }
    bool editable=owner.isEmpty() || owner["id"]==room["id"];
    const auto op=args["operation"].toString();
    if(op!="font" && !editable)return "Edit the font in "+owner["name"].toString();
    Obj font=owner.isEmpty()?defaultFont():owner["lettering"].toObject();
    if(op=="editFont")font=args["font"].toObject();
    if(op=="removeFont") {
        if(owner.isEmpty())return "This game already uses the default font.";
        font=defaultFont();
    }
    issue=validateFont(font);
    if(!issue.isEmpty())return issue;
    auto image=background(manifest,room,issue);
    if(!issue.isEmpty())return issue;
    QString sample=args["text"].toString();
    if(!args.contains("text")) {
        for(auto raw:room["spots"].toArray()) {
            for(auto rule:raw.toObject()["rules"].toArray()) {
                sample=rule.toArray().at(3).toString().section('|',0,0);
                if(!sample.isEmpty())break;
            }
            if(!sample.isEmpty())break;
        }
        if(sample.isEmpty())sample="A light in the window.";
    }
    if(sample.size()>512)return "Preview up to 512 characters.";
    const bool blank=!illustrated(manifest,room);
    // Use the same clip indices, anchor offsets and speech layout as Play.
    auto resolved=room;
    issue=sprites::resolveLinks(manifest,resolved);
    if(!issue.isEmpty())return issue;
    auto page=args["page"].toObject();
    animation::Graphics art;
    art.blank=blank;
    auto id=room.value("id").toInt();
    if(!page.isEmpty()) {
        if(!blank) {
            for(auto prefix:{"cast","action","walk"}) {
                const int count=QString(prefix)=="cast"?6:QString(prefix)=="action"?8:12;
                for(int n=0;n<count;++n) {
                    auto file=prefix+QString::number(n)+".png";
                    art.images.insert(file,readGraphic(manifest,file,issue));
                    if(!issue.isEmpty())return issue;
                }
            }
        }
        issue=animation::loadClips(manifest,resolved,art);
        if(!issue.isEmpty())return issue;
        Array poseMarks;
        for(auto key:art.clips.value(id).keys()) {
            if(key.startsWith("props:"))continue;
            auto marks=resolved.value("clips").toObject()[key].toObject()["artwork"].toObject()["marks"].toArray();
            if(marks.isEmpty())continue;
            auto row=key=="player"?Array{0}:room.value("cast").toArray().at(key.section(':',1).toInt()).toArray();
            auto size=art.clips.value(id).value(key).first().size();
            poseMarks.append(Array{row.at(0),row.at(1).toInt(),row.at(2).toInt(),size.width(),size.height(),marks});
        }
        resolved["poseMarks"]=poseMarks;
    }
    auto scene=[&](QImage &image,const Obj &motion){
        QPainter p(&image);
        const auto props=room.value("props").toArray(),cast=room.value("cast").toArray();
        auto draw=[&](QImage cell,int x,int y,Array pivot={}) {
            if(!cell.isNull())p.drawImage(x-pivot.at(0).toInt(cell.width()/2),y-pivot.at(1).toInt(cell.height()),cell);
        };
        auto objects=[&](bool front) {
            for(int i=0;i<props.size();++i) {
                auto row=props.at(i).toArray();
                auto options=row.at(3).toObject();
                if(options["front"].toBool()!=front)continue;
                auto clip=resolved["clips"].toObject()["props:"+QString::number(i)].toObject();
                auto marks=clip["artwork"].toObject()["marks"].toArray();
                int n=0;
                if(options.contains("clip"))while(n<marks.size() && marks.at(n).toObject()["clip"]!=options["clip"])++n;
                auto cell=sprites::decode(clip["frames"].toArray().at(n).toString());
                if(cell.isNull())cell=propImage(manifest,row.at(0).toString(),issue);
                draw(cell,row.at(1).toInt(),row.at(2).toInt(),marks.at(n).toObject()["pivot"].toArray());
            }
        };
        objects(false);
        QScopedValueRollback guard(animation::graphics,&art);
        auto walk=room.value("walk").toArray();
        QImage portrait;
        for(int i=0;i<=cast.size();++i) {
            bool player=i==cast.size();
            auto row=player?Array{0,walk.at(2).toInt(42),walk.at(3).toInt(215)}:cast.at(i).toArray();
            int actor=row.at(0).toInt();
            auto key=player?QString("player"):"cast:"+QString::number(i);
            auto file="cast"+QString::number(actor)+".png";
            auto base=blank?QImage():readGraphic(manifest,file,issue);
            auto cell=firstFrame(resolved,key,base);
            auto poses=motion["poses"].toArray();
            if(!poses.isEmpty()) {
                auto frames=art.clips.value(id).value(key);
                if(frames.isEmpty() && !blank) {
                    art.images.insert(file,base);
                    frames=player?animation::playerFrames():animation::actor(actor,0,0,false).frames;
                }
                cell=frames.value(poses.at(actor).toInt());
                if(motion["mirrored"].toArray().contains(actor))cell=cell.transformed(QTransform::fromScale(-1,1));
            }
            if(page.value("portrait").toBool() && page.value("speaker")==actor)portrait=cell;
            draw(cell,row.at(1).toInt()+motion["offsets"].toObject()[QString::number(actor)].toInt(),
                 row.at(2).toInt()+motion["rise"].toObject()[QString::number(actor)].toInt());
        }
        objects(true);
        animation::drawFace(p,portrait,motion);
    };
    issue=render(font,resolved,blank,sample,image,result,page,scene);
    if(!issue.isEmpty())return issue;
    if(op=="editFont"){room["lettering"]=font;owner=room;}
    if(op=="removeFont"){room.remove("lettering");owner={};}
    result["owner"]=owner.value("name").toString();
    result["ownerId"]=owner.value("id").toInt(-1);
    result["editable"]=editable;
    result["rooms"]=Array::fromStringList(names);
    result["font"]=font;
    result["text"]=sample;
    if(owner.isEmpty())result["packageBytes"]=0;
    return {};
}
}

namespace king {
namespace {
class FontPage final : public sprites::SpritePage {
    Obj original,font,seed;
    QList<Obj> past,future;
    QListWidget *list=new QListWidget;
    sprites::Grid *grid=new sprites::Grid;
    QLineEdit *title=new QLineEdit,*sample=new QLineEdit;
    QSpinBox *advance=new QSpinBox,*weight=new QSpinBox,*spacing=new QSpinBox,*baseline=new QSpinBox;
    QComboBox *style=new QComboBox;
    QLabel *preview=new QLabel,*status=new QLabel;
    QPushButton *undo=new QPushButton("Undo"),*redo=new QPushButton("Redo"),*reset=new QPushButton("Reset glyph");
    QTimer pending,backup;
    QString draftId=QUuid::createUuid().toString(QUuid::WithoutBraces);
    QTabBar *tabs=new QTabBar;
    QWidget *lettersPane=new QWidget,*paintPane=new QWidget,*proofPane=new QWidget;
    void arrange() {
        const bool compact=width()<655 || height()<540;
        const int page=tabs->currentIndex();
        tabs->setVisible(compact);
        lettersPane->setVisible(!compact || page==0);
        paintPane->setVisible(!compact || page==1);
        proofPane->setVisible(!compact || page==2);
        if(!lettersPane->isHidden() && list->currentItem())
            QTimer::singleShot(0,this,[this]{list->scrollToItem(list->currentItem(),QAbstractItemView::PositionAtCenter);});
    }
    void resizeEvent(QResizeEvent *event) override {
        SpritePage::resizeEvent(event);
        arrange();
    }
    bool updating=false;
    QString key() const {return QString(QChar(32+list->currentRow()));}
    Obj glyph(QString c) const {return font["glyphs"].toObject().value(c).toObject(seed[c].toObject());}
    QImage raster(QString c) const {
        auto cell=glyph(c);
        QImage image(cell["width"].toInt(),9,QImage::Format_ARGB32);
        image.fill(Qt::transparent);
        auto rows=cell["rows"].toArray();
        for(int y=0;y<9;++y)for(int x=0;x<image.width();++x)
            if(rows.at(y).toInt() & (1<<(image.width()-x-1)))image.setPixel(x,y,qRgb(255,255,255));
        return image;
    }
    void refresh() {
        updating=true;
        title->setText(font["name"].toString());
        spacing->setValue(font["spacing"].toInt());
        weight->setValue(font["weight"].toInt());
        baseline->setValue(font["baseline"].toInt());
        style->setCurrentText(font["style"].toString());
        auto image=raster(key());
        grid->cancel();
        if(grid->frame.size()!=image.size())grid->fit();
        grid->frame=image;grid->update();
        tabs->setTabText(1,"Draw "+(key()==" "?QString("SP"):key().replace("&","&&")));
        advance->setValue(grid->frame.width());
        for(int i=0;i<95;++i) {
            QString c(QChar(32+i));
            auto *item=list->item(i);
            item->setIcon(sprites::thumbnail(raster(c),24));
            item->setToolTip((i?c:QString("Space"))+(font["glyphs"].toObject().contains(c)?" · custom":" · built in"));
        }
        undo->setEnabled(!past.isEmpty());redo->setEnabled(!future.isEmpty());
        reset->setEnabled(font["glyphs"].toObject().contains(key()));
        setProperty("roomDraft",font!=original);
        if(font!=original)backup.start();
        else {backup.stop();sprites::discardDraft(draftId);}
        updating=false;
    }
    void change(Obj next) {
        if(updating || next==font)return;
        if(past.size()>=64)past.removeFirst();
        past.append(font);future.clear();font=next;refresh();pending.start();
    }
    void paint(QImage image) {
        auto next=font,glyphs=font["glyphs"].toObject();
        if(image.isNull())glyphs.remove(key());
        else {
            Array rows;
            for(int y=0;y<9;++y) {
                int bits=0;
                for(int x=0;x<image.width();++x)bits=bits*2+(qAlpha(image.pixel(x,y))>0);
                rows.append(bits);
            }
            glyphs[key()]=Obj{{"width",image.width()},{"rows",rows}};
        }
        next["glyphs"]=glyphs;
        change(next);
    }
    void display(const Obj &result) {
        preview->setPixmap(QPixmap::fromImage(sprites::decode(result["previewPng"].toString())));
        QString missing=result["missing"].toString();
        status->setText((missing.isEmpty()?QString():"Missing glyphs · "+missing+"\n")+
            QString("Package +%1 B  ·  Full glyph cache %2 B").arg(result["packageBytes"].toInt()).arg(result["cacheBytes"].toInt()));
    }
public:
    bool eventFilter(QObject *sender,QEvent *event) override {
        if((sender==grid || sender==list) &&
           (event->type()==QEvent::KeyPress || event->type()==QEvent::ShortcutOverride)) {
            auto *key=static_cast<QKeyEvent*>(event);
            bool back=key->matches(QKeySequence::Undo);
            if(back || key->matches(QKeySequence::Redo) || QKeySequence(key->keyCombination())==QKeySequence("Ctrl+Y")) {
                event->accept();
                if(event->type()==QEvent::KeyPress)(back?undo:redo)->click();
                return true;
            }
        }
        return SpritePage::eventFilter(sender,event);
    }
    using Run=std::function<QString(Obj,Obj &,bool)>;
    FontPage(QWidget *owner,Obj data,Run run):SpritePage(owner),original(data["font"].toObject()),font(original),seed(data["seed"].toObject()) {
        setObjectName("BitmapFontDesigner");setWindowTitle("Bitmap Font Designer");
        auto *outer=new QVBoxLayout(this);
        tabs->addTab("Glyphs");tabs->addTab("Draw");tabs->addTab("Preview");
        tabs->setAccessibleName("Font tools");
        outer->addWidget(tabs);
        auto *area=new QScrollArea;
        area->setFrameShape(QFrame::NoFrame);area->setWidgetResizable(true);
        area->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Ignored);
        auto *body=new QWidget;
        auto *stack=new QVBoxLayout(body);
        stack->setContentsMargins(0,0,0,0);
        stack->addWidget(lettersPane,1);
        auto *layout=new QVBoxLayout(lettersPane);
        layout->setContentsMargins(2,2,2,2);
        area->setWidget(body);outer->addWidget(area,1);
        bool editable=data["editable"].toBool();
        QString ownerName=data["owner"].toString();
        auto count=data["rooms"].toArray().size();
        auto *intro=new QLabel(editable?QString("Dialogue font · %1").arg(count==1?"This room":QString("All %1 rooms").arg(count)):
                                      "Linked font · Edit in "+ownerName);
        intro->setWordWrap(true);
        intro->setToolTip(data["rooms"].toVariant().toStringList().join(", "));
        auto *heading=new QHBoxLayout;
        heading->addWidget(intro,1);layout->addLayout(heading);
        if(editable) {
            auto *recover=new QPushButton("Recover draft…");
            heading->addWidget(recover);
            connect(recover,&QPushButton::clicked,this,[this]{
                sprites::chooseDraft(this,[this](const Obj &entry){
                    auto document=entry["document"].toObject();
                    if(entry["kind"]!="font" || !validateFont(document).isEmpty()) {
                        status->setText("Choose a valid font draft.");return;
                    }
                    change(document);
                    list->setCurrentRow(qBound(0,entry["frame"].toInt(),94));
                });
            });
        }
        backup.setInterval(300);backup.setSingleShot(true);
        connect(&backup,&QTimer::timeout,this,[this]{
            if(!sprites::saveArtDraft(draftId,font,"font",list->currentRow()))status->setText("Could not save font recovery copy.");
        });
        connect(this,&QDialog::finished,this,[this]{backup.stop();pending.stop();sprites::discardDraft(draftId);});
        auto *nameRow=new QHBoxLayout;
        title->setMinimumWidth(55);title->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Fixed);
        title->setMaxLength(32);title->setAccessibleName("Font name");
        title->setEnabled(editable);
        nameRow->addWidget(title,1);nameRow->addWidget(undo);nameRow->addWidget(redo);layout->addLayout(nameRow);
        list->setViewMode(QListView::IconMode);list->setMovement(QListView::Static);
        list->setResizeMode(QListView::Adjust);list->setUniformItemSizes(true);
        list->setGridSize({38,49});list->setIconSize({24,24});list->setMinimumHeight(108);
        list->setAccessibleName("Dialogue glyphs");
        for(int i=32;i<=126;++i)list->addItem(i==32?QString("SP"):QString(QChar(i)));
        layout->addWidget(list,1);
        auto *workbench=new QHBoxLayout;
        stack->addLayout(workbench);
        auto *controls=new QVBoxLayout(paintPane);
        controls->setContentsMargins(0,0,0,0);
        workbench->addWidget(paintPane,1);
        auto *fields=new QFormLayout;
        fields->setRowWrapPolicy(QFormLayout::WrapLongRows);
        fields->setVerticalSpacing(3);
        advance->setRange(1,8);spacing->setRange(0,4);weight->setRange(1,2);baseline->setRange(5,9);
        style->addItems({"outline","shadow","plain"});
        fields->addRow("Width",advance);fields->addRow("Spacing",spacing);fields->addRow("Baseline",baseline);
        fields->addRow("Weight",weight);fields->addRow("Style",style);
        auto *draw=new QHBoxLayout;
        draw->addWidget(grid,1);draw->addLayout(fields);controls->addLayout(draw);
        for(auto *spin:{advance,spacing,weight,baseline})spin->setEnabled(editable);
        style->setEnabled(editable);
        grid->setMinimumSize(95,135);grid->setObjectName("GlyphGrid");
        grid->setAccessibleName("Glyph pixels");
        grid->setToolTip("Draw with left, erase with right. Wheel zooms. Middle drag pans. Esc cancels a stroke.");
        grid->writable=editable;
        grid->preview=[](const QImage &){};
        grid->info=[](QString){};
        grid->pick=[](QColor){};
        grid->composite=[](const QImage &image){return image;};
        grid->commit=[this](QImage image){paint(image);};
        auto *tools=new QHBoxLayout;
        auto *brush=new QComboBox;
        brush->setAccessibleName("Glyph tool");brush->addItems({"Pencil","Erase","Line","Fill"});
        tools->addWidget(brush);tools->addWidget(reset);controls->addLayout(tools);
        connect(brush,&QComboBox::currentTextChanged,this,[this](QString text){grid->tool=text.toLower();grid->setFocus();});
        reset->setVisible(editable);
        connect(reset,&QPushButton::clicked,this,[this]{paint({});});
        auto focusGrid=[this]{tabs->setCurrentIndex(1);grid->setFocus();};
        connect(tabs,&QTabBar::currentChanged,this,[this]{arrange();});
        connect(list,&QListWidget::itemActivated,this,focusGrid);
        itemShortcuts(list,[this,editable,focusGrid](auto add,auto *){
            add("Edit glyph "+key(),focusGrid);
            if(editable)add("Reset glyph",[this]{reset->click();})->setEnabled(reset->isEnabled());
        });
        connect(list,&QListWidget::currentRowChanged,this,[this]{refresh();});
        grid->installEventFilter(this);list->installEventFilter(this);
        list->setCurrentRow('A'-32);
        connect(advance,&QSpinBox::valueChanged,this,[this](int width){
            if(updating)return;
            auto cell=grid->frame;
            for(int x=width;x<cell.width();++x)for(int y=0;y<9;++y)if(qAlpha(cell.pixel(x,y))) {
                QSignalBlocker block(advance);advance->setValue(cell.width());
                status->setText("Erase the rightmost ink before reducing width.");return;
            }
            paint(cell.copy(0,0,width,9));
        });
        auto metrics=[this]{
            if(updating)return;
            auto next=font;
            next["name"]=title->text();next["spacing"]=spacing->value();next["weight"]=weight->value();
            next["baseline"]=baseline->value();next["style"]=style->currentText();
            change(next);
        };
        connect(title,&QLineEdit::editingFinished,this,metrics);
        for(auto *spin:{spacing,weight,baseline})connect(spin,&QSpinBox::valueChanged,this,metrics);
        connect(style,&QComboBox::currentIndexChanged,this,metrics);
        for(auto *b:{undo,redo}) {
            connect(b,&QPushButton::clicked,this,[this,b]{
                auto &stack=b==undo?past:future;
                if(stack.isEmpty())return;
                (b==undo?future:past).append(font);font=stack.takeLast();refresh();pending.start();
            });
            b->setToolTip(b==undo?"Undo glyph edit · Ctrl+Z":"Redo glyph edit · Ctrl+Y");
        }
        sample->setText(data["text"].toString());sample->setMaxLength(512);
        sample->setAccessibleName("Dialogue preview");sample->setToolTip("Test a line of dialogue. Replace a printable character such as ~ to draw a custom symbol.");
        auto *proof=new QVBoxLayout(proofPane);
        proof->setContentsMargins(0,0,0,0);
        proof->addWidget(sample);proof->addWidget(preview,0,Qt::AlignCenter);
        workbench->addWidget(proofPane);
        preview->setFixedSize(320,240);preview->setAccessibleName("Dialogue at target size");
        status->setWordWrap(true);status->setTextFormat(Qt::PlainText);outer->addWidget(status);
        display(data);
        pending.setSingleShot(true);pending.setInterval(140);
        connect(sample,&QLineEdit::textChanged,this,[this]{pending.start();});
        auto execute=[this,run,editable](QString op,bool save){
            pending.stop();
            Obj result;
            auto issue=run({{"operation",editable?op:"font"},{"font",font},{"text",sample->text()}},result,save);
            if(!issue.isEmpty())status->setText(issue);
            else if(save)accept();
            else display(result);
        };
        connect(&pending,&QTimer::timeout,this,[execute]{execute("editFont",false);});
        auto *buttons=new QDialogButtonBox(QDialogButtonBox::Cancel);
        if(editable) {
            auto *apply=buttons->addButton(QDialogButtonBox::Apply);
            connect(apply,&QPushButton::clicked,this,[execute,metrics]{metrics();execute("editFont",true);});
            if(!ownerName.isEmpty()) {
                auto *remove=buttons->addButton("Remove font",QDialogButtonBox::DestructiveRole);
                connect(remove,&QPushButton::clicked,this,[this,execute]{
                    if(QMessageBox::question(this,"Remove font","Restore the default dialogue font in all rooms?",
                       QMessageBox::Yes|QMessageBox::Cancel,QMessageBox::Cancel)==QMessageBox::Yes)execute("removeFont",true);
                });
            }
        }
        outer->addWidget(buttons);
        connect(buttons,&QDialogButtonBox::rejected,this,&QDialog::reject);
        for(auto *button:findChildren<QPushButton*>())button->setAutoDefault(false);
        visibility=[this](bool visible){
            if(visible) {
                arrange();
                if(!paintPane->isHidden())grid->setFocus();else if(!lettersPane->isHidden())list->setFocus();else sample->setFocus();
                pending.start();
                QTimer::singleShot(0,this,[this]{list->scrollToItem(list->currentItem(),QAbstractItemView::PositionAtCenter);});
            }
            else {pending.stop();grid->cancel();}
        };
        refresh();
    }
};
}

void Workspace::designFont() {
    auto *host=qobject_cast<QMainWindow*>(window());
    QWidget *owner=host?static_cast<QWidget*>(host):this;
    auto projectId=project_assets::projectId(manifest);
    auto key=manifest+projectId+"#font:"+QString::number(room["id"].toInt());
    if(sprites::SpritePage::resume(owner,key))return;
    Obj data,draft=room;
    auto issue=fontCommand(manifest,draft,{{"operation","font"}},data);
    if(!issue.isEmpty()){detail->setPlainText(issue);return;}
    auto *page=new FontPage(owner,data,[host,owner,projectId,project=manifest,original=room](Obj args,Obj &result,bool save)->QString {
        auto *work=dynamic_cast<Workspace*>(host?host->centralWidget():owner);
        if(!work || work->manifest!=project || project_assets::projectId(project)!=projectId || work->room["id"]!=original.value("id") ||
           work->room["lettering"]!=original.value("lettering"))return "Return to the original room and font before applying.";
        auto next=work->room;
        auto error=fontCommand(project,next,args,result);
        return error.isEmpty() && save?work->apply(next):error;
    });
    page->openTab(key,true);
}
}
