#pragma once
#include "node_canvas.hpp"
#include <QDialog>
#include <QLabel>
#include "node_design.hpp"
#include "room_design.hpp"
#include <QCheckBox>

namespace studio_nodes {
// Edit a copy of the graph. Every layer is an ordinary action, including
// conditional actions. Their original wires and execution order stay intact.
class InterfacePreview final : public QWidget {
public:
    PlayState sample;
    QSet<QString> items;
    QRect handle;
    QPoint offset;
    std::function<void(QPoint)> moveLayer;
    InterfacePreview() { setFixedSize(320,320);setCursor(Qt::OpenHandCursor); }
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        auto font=p.font();font.setPixelSize(12);p.setFont(font);
        p.fillRect(rect(),QColor("#1a303c"));
        p.setPen(QColor("#264452"));
        for(int i=0;i<320;i+=16) {p.drawLine(i,0,i,320);p.drawLine(0,i,320,i);}
        drawWidgets(p,rect(),sample,items);
        sample.room.draw(p,sample,items);
        if(handle.isValid()) {
            p.setPen(QPen(QColor("#f5bf67"),1,Qt::DashLine));p.setBrush(Qt::NoBrush);
            p.drawRect(handle.adjusted(0,0,-1,-1));
        }
    }
    void mousePressEvent(QMouseEvent *e) override {
        offset=handle.contains(e->pos()) ? e->pos()-handle.topLeft() : QPoint();
        if(e->button()==Qt::LeftButton) moveLayer(e->pos()-offset);
    }
    void mouseMoveEvent(QMouseEvent *e) override {
        if(e->buttons()&Qt::LeftButton) moveLayer(e->pos()-offset);
    }
};

inline bool designInterface(QWidget *parent,Graph &graph,GameKind kind,int &selected) {
    Graph draft=graph;
    QDialog d(parent);d.setWindowTitle("UI Designer");
    QVBoxLayout layout(&d);
    QHBoxLayout tools,body;
    layout.addLayout(&tools);layout.addLayout(&body);
    QComboBox type,event;
    type.addItem("Health bar","hud");type.addItem("Counter","counter");type.addItem("Text","text");
    if(kind==GameKind::Room) for(auto name:QStringList{"Menu","Dialogue","Inventory","Shop"}) type.addItem(name,name.toLower());
    event.addItem("Game starts","start");
    if(kind==GameKind::Room) event.addItem("Interact","interact");
    event.addItem("Signal received","signal");
    QLineEdit signal;signal.setPlaceholderText("Signal name");signal.setMaxLength(20);signal.setEnabled(false);
    QPushButton add("Add layer"),edit("Edit layer…");
    tools.addWidget(&type);tools.addWidget(&event);tools.addWidget(&signal);tools.addWidget(&add);
    QObject::connect(&event,&QComboBox::currentIndexChanged,&d,[&]{signal.setEnabled(event.currentData()=="signal");});
    InterfacePreview preview;
    body.addWidget(&preview);
    QVBoxLayout sidebar;body.addLayout(&sidebar);
    QHBoxLayout position;
    sidebar.addWidget(new QLabel("Layers in execution order"));
    QListWidget layers;layers.setMinimumWidth(255);sidebar.addWidget(&layers);
    sidebar.addWidget(&edit);
    QSpinBox x,y;
    x.setPrefix("X   ");y.setPrefix("Y   ");
    position.addWidget(&x);position.addWidget(&y);sidebar.addLayout(&position);
    QCheckBox snap("Snap to 8 px");sidebar.addWidget(&snap);
    QCheckBox isolate("Solo selected layer");sidebar.addWidget(&isolate);
    QLabel hint;hint.setWordWrap(true);hint.setMaximumWidth(620);hint.setMinimumHeight(40);layout.addWidget(&hint);
    QDialogButtonBox buttons(QDialogButtonBox::Ok|QDialogButtonBox::Cancel);
    layout.addWidget(&buttons);
    auto current=[&](){return layers.currentItem()?layers.currentItem()->data(Qt::UserRole).toInt():-1;};
    auto refresh=[&] {
        int i=current();
        edit.setEnabled(i>=0);x.setEnabled(i>=0);y.setEnabled(i>=0);
        auto &state=preview.sample;
        state.hp=72;state.hud.clear();state.room.panel.clear();preview.items={"Coin","Key","Pass"};
        QStringList warnings;
        QMap<int,QRect> boxes;
        for(int j=0;j<draft.size();++j) {
            const auto &node=draft[j];
            if(node.op!="hud")continue;
            const auto fields=node.value.split('|');
            if(fields.size()!=5) continue;
            const auto width=fields[1]=="icon"?18:fields[1]=="bar"?104:qMax(20,8*int(fields[2].size()));
            boxes[j]=QRect(fields[3].toInt(),fields[4].toInt(),width,20);
            if(isolate.isChecked() && j!=i) continue;
            state.hud[fields[0]]=node.value;state.counters[fields[2]]=3;
            if(fields[1]=="icon" || fields[1]=="item") preview.items.insert(fields[2]);
        }
        preview.handle={};
        if(i>=0) {
            const auto &node=draft[i];
            bool panel=node.op=="panel";
            const auto f=node.value.split('|');
            if(panel) state.room.panel=node.value;
            else if(f.size()==5) state.hud[f[0]]=node.value;
            const QSignalBlocker bx(x),by(y);
            x.setRange(0,panel ? 56 : f.value(1)=="bar" ? 216 : 300);
            y.setRange(0,panel ? 102 : 300);
            x.setValue(f.value(panel?2:3).toInt());y.setValue(f.value(panel?3:4).toInt());
            preview.handle=boxes.value(i,QRect(x.value(),y.value(),264,218));
            if(!QRect(0,0,320,320).contains(preview.handle))warnings<<"May clip at screen edge";
            for(auto it=boxes.cbegin();it!=boxes.cend();++it) if(it.key()!=i && it.value().intersects(preview.handle))
                warnings<<"Possible overlap with "+draft[it.key()].value.section('|',0,0);
            QSet<int> seen;
            for(int j=node.input;j>=0 && j<draft.size() && !seen.contains(j);j=draft[j].input) {
                seen<<j;
                warnings<<draft[j].op+" "+draft[j].value;
            }
        }
        hint.setText(i<0 ? "Choose an element and trigger, then add a layer." :
            "Drag to move. Play follows the connected conditions. "+warnings.join(" · "));
        hint.setTextFormat(Qt::PlainText);
        preview.update();
    };
    QObject::connect(&isolate,&QCheckBox::toggled,&d,refresh);
    auto populate=[&](int chosen) {
        QSignalBlocker block(layers);
        layers.clear();
        for(int i=0;i<draft.size();++i) {
            const auto &node=draft[i];
            if(node.op!="panel" && node.op!="hud") continue;
            auto f=node.value.split('|');
            auto text=node.op=="panel" ? f.value(0)+" · "+f.value(1) : f.value(1)+" · "+f.value(0);
            auto *item=new QListWidgetItem(text,&layers);
            item->setData(Qt::UserRole,i);
            if(i==chosen) layers.setCurrentItem(item);
        }
        if(layers.currentRow()<0 && layers.count()) layers.setCurrentRow(0);
        refresh();
    };
    preview.moveLayer=[&](QPoint p){
        int i=current();if(i<0) return;
        auto &node=draft[i];auto f=node.value.split('|');
        if(f.size()<5) return;
        const int j=node.op=="panel"?2:3;
        auto align=[&](int value,int limit){return qBound(0,snap.isChecked()?qRound(value/8.)*8:value,limit);};
        f[j]=QString::number(align(p.x(),x.maximum()));f[j+1]=QString::number(align(p.y(),y.maximum()));
        node.value=f.join('|');refresh();
    };
    for(auto *spin:{&x,&y}) QObject::connect(spin,&QSpinBox::valueChanged,&d,[&]{preview.moveLayer({x.value(),y.value()});});
    QObject::connect(&layers,&QListWidget::currentRowChanged,&d,refresh);
    QObject::connect(&edit,&QPushButton::clicked,&d,[&]{
        int i=current();if(i<0) return;
        auto &n=draft[i];
        auto v=n.op=="panel"?panelDialog(&d,n.value):designValue(&d,draft,i);
        if(!v.isEmpty()) {n.value=v;populate(i);}
    });
    QObject::connect(&layers,&QListWidget::itemDoubleClicked,&edit,&QPushButton::click);
    QObject::connect(&add,&QPushButton::clicked,&d,[&] {
        QString trigger=event.currentData().toString();
        if(trigger=="signal") trigger+=":"+signal.text().trimmed();
        auto mode=type.currentData().toString();
        const bool panel=type.currentIndex()>=3;
        QString label;
        int n=0;
        do label="layer"+QString::number(++n);
        while(std::any_of(draft.cbegin(),draft.cend(),[&](const auto &node){return node.op=="hud" && node.value.startsWith(label+"|");}));
        QString value=label+"|"+(mode=="hud" ? "bar|HP" : mode=="counter" ? "counter|points" : "text|Objective")+"|8|"+QString::number(8+(n-1)%12*24);
        if(panel) value=mode+"|"+type.currentText()+"|28|51|-"+(mode=="inventory"?"":"|Close=-");
        QJsonArray rows{QJsonArray{trigger,"always","",panel?"panel":"hud",value}};
        auto issue=validateRules(rows,kind);
        if(!issue.isEmpty()) {hint.setText(issue);return;}
        const auto origin=draft.isEmpty()?QPointF():bounds(draft).bottomLeft()+QPointF(0,50);
        const int base=draft.size();
        for(auto node:fromRules(rows)) {
            if(node.input>=0) node.input+=base;
            node.pos+=origin;draft.append(node);
        }
        populate(draft.size()-1);
    });
    QObject::connect(&buttons,&QDialogButtonBox::accepted,&d,&QDialog::accept);
    QObject::connect(&buttons,&QDialogButtonBox::rejected,&d,&QDialog::reject);
    populate(selected);
    if(d.exec()!=QDialog::Accepted || encode(graph)==encode(draft)) return false;
    graph=draft;selected=current();return true;
}
}
