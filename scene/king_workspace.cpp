#include "king_workspace.hpp"
#include "king.hpp"
#include <QComboBox>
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

namespace king {
namespace {
using Array=QJsonArray;
enum Section { Interactions, Scenery, Cast, Story };
const QStringList actors={"King Reginald","King Reginald","Fumbleworth","Sir Render","Nigel",
    "Bernard","Keith","Royal dog","Dr Mortis","Lady of the Lake"};
const QStringList areas={"Throne Room","Courtyard","Wizard's Tower","Royal Kitchen",
    "Death Office","Royal Garden","Armoury","Banquet Hall"};
const QStringList keys={"spots","look","cast","hints"};
QString describeTokens(QString codes,bool effects) {
    QStringList result;
    for(auto word:codes.split(' ',Qt::SkipEmptyParts)) {
        if(word.startsWith('@')) { result<<"Go to "+areas.value(word.mid(1).toInt()); continue; }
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
    QRect frame() const {
        auto size=QSize(320,240).scaled(this->size(),Qt::KeepAspectRatio);
        return QRect(QPoint((width()-size.width())/2,(height()-size.height())/2),size);
    }
    QPoint pixel(QPoint p) const {
        auto f=frame();
        return f.topLeft()+QPoint(p.x()*f.width()/320,p.y()*f.height()/240);
    }
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.fillRect(rect(),QColor("#171720"));
        p.drawImage(frame(),background);
        for(auto &[image,at]:characters)
            p.drawImage(QRect(pixel(at),pixel(at+QPoint(image.width(),image.height()))),image);
        p.setRenderHint(QPainter::Antialiasing);
        QFont font=p.font();
        font.setBold(true);
        font.setPixelSize(12);
        p.setFont(font);
        for(int i=0;i<points.size();++i) {
            auto pos=pixel(points[i]);
            bool on=i==selected;
            p.setPen(QPen(on ? QColor("#fff2bd") : QColor("#84f5ed"),2));
            p.setBrush(on ? QColor("#ffcf66") : QColor("#162338"));
            p.drawEllipse(pos,11,11);
            p.setPen(on ? QColor("#23152e") : Qt::white);
            p.drawText(QRect(pos-QPoint(11,11),QSize(22,22)),Qt::AlignCenter,QString::number(i+1));
        }
    }
public:
    QList<QPoint> points;
    int selected=-1;
    Map(const QString &manifest,const QJsonObject &room) {
        setMinimumSize(180,135);
        setToolTip("Click a number to inspect it. Right-click to edit. Use Shift+F10 in the list for keyboard access.");
        QString issue;
        auto read=[&](QString file) { return readGraphic(manifest,file,issue); };
        background=read(QString("room%1.png").arg(room["id"].toInt()));
        for(auto a:room["cast"].toArray())
            characters.append({read(QString("cast%1.png").arg(a.toArray()[0].toInt())),{}});
        if(!issue.isEmpty()) setToolTip(issue);
    }
    void position(Array cast) {
        for(int i=0;i<cast.size();++i) {
            auto row=cast[i].toArray();
            auto &sprite=characters[i];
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
    :QWidget(parent),room(source),apply(std::move(commit)) {
    auto split=new QSplitter(this);
    auto layout=new QVBoxLayout(this);
    layout->setContentsMargins(6,6,6,6);
    layout->addWidget(split);
    auto left=new QWidget(split);
    auto column=new QVBoxLayout(left);
    column->setContentsMargins(0,0,0,0);
    map=new Map(manifest,room);
    map->installEventFilter(this);
    column->addWidget(map,3);
    detail=new QTextBrowser;
    detail->setAccessibleName("How this works");
    column->addWidget(detail,1);
    detail->setMinimumHeight(138);
    auto right=new QWidget(split);
    column=new QVBoxLayout(right);
    column->setContentsMargins(0,0,0,0);
    section=new QComboBox;
    section->setAccessibleName("Room contents");
    section->addItems({"Interactions","Look around","Characters"});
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
    auto button=new QPushButton("Edit selected…");
    column->addWidget(button);
    split->setChildrenCollapsible(false);
    split->setSizes({680,310});
    connect(button,&QPushButton::clicked,this,&Workspace::edit);
    connect(tree,&QTreeWidget::itemActivated,this,[this]{edit();});
    connect(section,&QComboBox::currentIndexChanged,this,[this]{tree->clear();refresh();});
    connect(tree,&QTreeWidget::currentItemChanged,this,[this,button]{
        button->setEnabled(tree->currentItem()!=nullptr);
        describe();
    });
    refresh();
}
void Workspace::refresh() {
    int mode=section->currentIndex();
    auto old=tree->currentItem();
    const bool first=!old;
    int index=old ? tree->indexOfTopLevelItem(old->parent()?old->parent():old) : 0;
    int child=old && old->parent() ? old->parent()->indexOfChild(old) : -1;
    tree->clear();
    map->position(room["cast"].toArray());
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
            map->points.append({spot["x"].toInt(),217});
            for(auto r:spot["rules"].toArray()) {
                auto rule=r.toArray();
                auto entry=new QTreeWidgetItem(item,{action(rule[0].toString())});
                entry->setToolTip(0,describeTokens(rule[1].toString(),false)+"\n"+describeTokens(rule[2].toString(),true));
            }
            item->setExpanded(true);
        } else if(mode==Scenery) {
            name=row[2].toString();
            map->points.append({row[0].toInt(),row[1].toInt()});
        } else if(mode==Cast) {
            name=actors.value(row[0].toInt()-6);
            map->points.append({row[1].toInt(),row[2].toInt()});
        } else name="Hint · "+row[1].toString();
        item->setText(0,QString::number(i+1)+"   "+name);
        item->setToolTip(0,name);
    }
    auto item=tree->topLevelItem(index);
    if(first && mode==Interactions) child=room["id"]==0 ? 1 : 0;
    tree->setCurrentItem(item && child>=0 ? item->child(child) : item);
    describe();
}
void Workspace::describe() {
    auto item=tree->currentItem();
    int mode=section->currentIndex();
    int index=tree->indexOfTopLevelItem(item && item->parent()?item->parent():item);
    map->selected=index;
    map->update();
    auto text="<b>"+html(room["name"].toString())+" &nbsp; / &nbsp; ";
    if(!item) { detail->setHtml(text+"No characters in this room</b>"); return; }
    text+=html(item->text(0))+"</b>";
    auto value=mode==Story && index<4 ? QJsonValue() : room[keys[mode]].toArray().at(mode==Story?index-4:index);
    auto row=value.toArray();
    if(mode==Interactions) {
        auto spot=value.toObject();
        text+=" &nbsp; · &nbsp; "+html(spot["name"].toString())+" &nbsp; · &nbsp; X "+QString::number(spot["x"].toInt());
        if(item->parent()) {
            auto rule=spot["rules"].toArray()[item->parent()->indexOfChild(item)].toArray();
            text+="<br><b>Requires</b> &nbsp; "+html(describeTokens(rule[1].toString(),false))+
                "<br><b>Result</b> &nbsp; "+html(describeTokens(rule[2].toString(),true))+"<br>"+html(rule[3].toString());
        } else text+="<p>Enter targets the nearest interaction within 24 pixels. Select an action below this entry to see what it changes.</p>";
    } else if(mode==Scenery) {
        text+="<br>";
        text+="<b>Look</b> &nbsp; "+html(row[3].toString());
        if(row.size()>4) text+="<p><b>Look again</b> &nbsp; "+html(row[4].toString())+"</p>";
    } else if(mode==Cast) {
        text+=QString("<br>cast%1.png &nbsp; · &nbsp; Feet at %2, %3<p>Position the character here. Its walk-up interaction is set separately under Interactions.</p>")
            .arg(row[0].toInt()).arg(row[1].toInt()).arg(row[2].toInt());
    } else if(index<4) text+="<br>"+html(index?room["endings"].toArray()[index-1].toString():room["intro"].toString());
    else text+="<br>"+html(describeTokens(row[0].toString(),false))+"<p>"+html(row[1].toString())+"<br>"+html(row[2].toString())+"</p>";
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
    menu.exec(screen);
}
bool Workspace::eventFilter(QObject *obj,QEvent *event) {
    if(event->type()==QEvent::KeyPress) {
        auto k=static_cast<QKeyEvent*>(event);
        if(k->key()==Qt::Key_Menu || (k->key()==Qt::Key_F10 && k->modifiers()==Qt::ShiftModifier)) {
            menu(tree->viewport()->mapToGlobal(tree->visualItemRect(tree->currentItem()).center()));
            return true;
        }
    }
    if(event->type()==QEvent::MouseButtonPress) {
        auto mouse=static_cast<QMouseEvent*>(event);
        auto pos=mouse->position().toPoint();
        auto screen=mouse->globalPosition().toPoint();
        bool right=mouse->button()==Qt::RightButton;
        if(obj==map) {
            auto hits=map->hits(pos);
            if(hits.size()>1) {
                QMenu choices(this);
                for(int i:hits) choices.addAction((right?"Edit ":"Inspect ")+tree->topLevelItem(i)->text(0),
                    this,[this,i,right]{choose(i);if(right)edit();});
                choices.exec(screen);
            } else if(!hits.isEmpty()) {choose(hits.first());if(right)menu(screen);}
            return true;
        }
        if(obj==tree->viewport() && right) {
            if(auto item=tree->itemAt(pos)) { tree->setCurrentItem(item);menu(screen); }
            return true;
        }
    }
    return QWidget::eventFilter(obj,event);
}
QJsonArray entries(const QJsonObject &room) {
    Array result;
    for(int mode=Interactions;mode<=Cast;++mode) {
        auto list=room[keys[mode]].toArray();
        for(int i=0;i<list.size();++i) {
            auto value=list.at(i);
            auto name=mode==Interactions ? value.toObject()["name"].toString() :
                      mode==Scenery ? value.toArray()[2].toString() : actors.value(value.toArray()[0].toInt()-6);
            result.append(QJsonObject{{"mode",mode},{"index",i},{"name",name}});
        }
    }
    return result;
}

void Workspace::openEntry(const QJsonObject &entry) {
    for(auto raw:entries(room)) {
        auto value=raw.toObject();
        if(value["mode"]==entry["mode"] && value["index"]==entry["index"] && value["name"]==entry["name"]) {
            section->setCurrentIndex(value["mode"].toInt());
            choose(value["index"].toInt());
            edit();
            return;
        }
    }
    QMessageBox::information(this,"Adventure","The entry changed. Refresh Project Explorer.");
}

void Workspace::edit() {
    auto item=tree->currentItem();
    if(!item) return;
    auto mode=section->currentIndex();
    auto key=keys[mode];
    int index=tree->indexOfTopLevelItem(item->parent()?item->parent():item);
    if(mode==Story) {
        key=index==0?"intro":index<4?"endings":"hints";
        index-=index<4?1:4;
    }
    auto list=room[key].toArray();
    auto row=index<0?Array{}:list.at(index).toArray();
    auto spot=mode==Interactions?list.at(index).toObject():QJsonObject{};
    int child=item->parent()?item->parent()->indexOfChild(item):-1;
    auto rules=spot["rules"].toArray();
    if(child>=0) row=rules.at(child).toArray();
    QDialog dialog(this);
    dialog.setWindowTitle("Edit "+item->text(0));
    auto form=new QFormLayout(&dialog);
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
    };
    auto number=[&](QString title,QJsonValueRef dest,int low,int high) {
        auto field=new QSpinBox;
        field->setRange(low,high);
        field->setValue(dest.toInt());
        form->addRow(title,field);
        read.append([field,dest]() mutable {dest=field->value();});
    };
    auto speech=[&](QString title,QJsonValueRef dest) {
        auto field=new QPlainTextEdit(dest.toString().replace('|','\n'));
        field->setMinimumWidth(310);
        field->setMaximumHeight(key=="intro"?350:138);
        form->addRow(title,field);
        read.append([field,dest]() mutable {dest=field->toPlainText().replace('\n','|');});
    };
    auto draft=room;
    if(child>=0) {
        note("Enter an action label or * followed by an inventory item. A leading ! requires an absent flag or item. A leading - removes it. @0 to @7 travel to rooms 1 to 8.");
        line("Action",row[0]);
        line("Requires",row[1]);
        line("Results",row[2]);
        speech("Dialogue",row[3]);
    } else if(mode==Interactions) {
        line("Name",spot["name"]);
        number("Walk to X",spot["x"],12,308);
    } else if(mode==Scenery) {
        line("Name",row[2]);
        number("Lens X",row[0],14,298);
        number("Lens Y",row[1],14,218);
        speech("Look",row[3]);
        if(row.size()>4) speech("Look again",row[4]);
    } else if(mode==Cast) {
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
    form->addRow(buttons);
    connect(buttons,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);
    connect(buttons->button(QDialogButtonBox::Apply),&QPushButton::clicked,&dialog,[&]{
        for(auto &get:read) get();
        if(child>=0) {rules[child]=row;spot["rules"]=rules;}
        if(mode==Interactions) list[index]=spot;
        else if(key!="intro" && key!="endings") list[index]=row;
        if(key!="intro") draft[key]=list;
        auto issue=apply(draft);
        if(issue.isEmpty()) dialog.accept();
        else QMessageBox::warning(&dialog,"Edit adventure",issue);
    });
    dialog.resize(510,dialog.sizeHint().height());
    dialog.exec();
}
} // namespace king
