#pragma once
#include "gameplay.hpp"
#include <QDialog>
#include <QFormLayout>
#include <QDialogButtonBox>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QComboBox>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QSpinBox>
#include <QTableWidget>
#include <QVBoxLayout>

namespace studio_nodes {
class Diagram final : public QWidget {
public:
    QStringList rows;
    int current=0;
    Diagram() {setMinimumSize(550,154);}
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);p.fillRect(rect(),QColor("#122632"));p.setRenderHint(QPainter::Antialiasing);
        if(rows.isEmpty()) return;
        const int n=qMin(int(rows.size()),4);
        const int first=qMax(0,qMin(current-1,int(rows.size())-n));
        for(int i=0;i<n;++i) {
            const auto v=rows[first+i].split(',');
            int y=i*38+5;
            const bool focus=current==i+first;
            auto color=QColor(focus?"#62dbc2":"#87a5b8");
            if(focus) p.fillRect(0,y-3,width(),36,QColor("#203947"));
            p.setPen(color);p.setBrush(QColor("#163543"));
            p.drawRoundedRect(QRect(10,y,150,29),6,6);
            p.drawRoundedRect(QRect(width()-160,y,150,29),6,6);
            p.drawText(QRect(10,y,150,29),Qt::AlignCenter,v.value(0));
            p.drawText(QRect(width()-160,y,150,29),Qt::AlignCenter,v.value(2));
            p.setPen(QPen(color,1.5));p.drawLine(160,y+21,width()-161,y+21);
            p.drawLine(width()-170,y+16,width()-161,y+21);p.drawLine(width()-170,y+26,width()-161,y+21);
            p.setPen(QColor("#ffcf77"));p.drawText(QRect(160,y,width()-320,20),Qt::AlignCenter,v.value(1));
        }
    }
};
inline QString machineDialog(QWidget *parent,QString arg) {
    QDialog d(parent);d.setWindowTitle("State machine");
    QVBoxLayout layout(&d);
    auto fields=arg.section('|',1).split(';');
    QLineEdit initial(fields.takeFirst());
    initial.setMaxLength(20);
    QFormLayout form;
    form.addRow("Initial state",&initial);layout.addLayout(&form);
    Diagram chart;layout.addWidget(&chart);
    QTableWidget table(0,5);
    table.setHorizontalHeaderLabels({"From","Event","To","Function","Pose"});
    table.horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    table.setSelectionBehavior(QAbstractItemView::SelectRows);
    table.setMinimumSize(570,160);layout.addWidget(&table);
    auto add=[&](QString row) {
        auto parts=row.split(',');
        int i=table.rowCount();table.insertRow(i);
        for(int j=0;j<5;++j) table.setItem(i,j,new QTableWidgetItem(parts.value(j)));
        table.selectRow(i);
    };
    for(auto field:fields) add(field);
    table.selectRow(0);
    QLabel hint("Events include use, touch, hit or a custom name. Pose 0 plays the normal animation.");
    hint.setWordWrap(true);layout.addWidget(&hint);
    QDialogButtonBox buttons(QDialogButtonBox::Ok|QDialogButtonBox::Cancel);
    layout.addWidget(&buttons);
    auto *more=buttons.addButton("Add transition",QDialogButtonBox::ActionRole);
    auto *remove=buttons.addButton("Remove",QDialogButtonBox::ActionRole);
    auto refresh=[&]{
        chart.rows.clear();
        for(int i=0;i<table.rowCount();++i) {
            QStringList row;
            for(int j=0;j<5;++j) row<<(table.item(i,j)?table.item(i,j)->text().trimmed():QString());
            chart.rows<<row.join(',');
        }
        chart.current=table.currentRow();chart.update();
        more->setEnabled(table.rowCount()<16);remove->setEnabled(table.currentRow()>=0);
    };
    QObject::connect(&table,&QTableWidget::cellChanged,&d,refresh);
    QObject::connect(&table,&QTableWidget::currentCellChanged,&d,refresh);
    QObject::connect(more,&QPushButton::clicked,&d,[&]{add(initial.text()+",next,newState,-,0");});
    QObject::connect(remove,&QPushButton::clicked,&d,[&]{table.removeRow(table.currentRow());refresh();});
    QString value;
    QObject::connect(&buttons,&QDialogButtonBox::accepted,&d,[&]{
        refresh();
        value=arg.section('|',0,0)+"|"+initial.text().trimmed()+";"+chart.rows.join(';');
        auto error=validateRules(QJsonArray{QJsonArray{"start","always","","machine",value}},GameKind::Room);
        if(error.isEmpty()) d.accept();else hint.setText(error);
    });
    QObject::connect(&buttons,&QDialogButtonBox::rejected,&d,&QDialog::reject);
    refresh();
    return d.exec()==QDialog::Accepted ? value : QString();
}

class Portrait : public QWidget {
public:
    QString pixels=QString(64,'0');
    int color=2;
    std::function<void()> changed;
    Portrait(){setFixedSize(136,136);setCursor(Qt::CrossCursor);}
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        QColor colors[]={"#203947","#fff2c9","#edb44e","#59bba8"};
        for(int i=0;i<64;i++) p.fillRect(i%8*17,i/8*17,16,16,colors[qBound(0,pixels[i].digitValue(),3)]);
    }
    void mousePressEvent(QMouseEvent *e) override {mouseMoveEvent(e);}
    void mouseMoveEvent(QMouseEvent *e) override {
        if(!rect().contains(e->pos())) return;
        pixels[e->pos().x()/17+8*(e->pos().y()/17)]=QChar('0'+((e->buttons()&Qt::RightButton)?0:color));
        update();changed();
    }
};
class PanelPreview : public QWidget {
public:
    PlayState sample;
    std::function<void(QPoint)> place;
    QPoint offset;
    PanelPreview(){setFixedSize(320,320);setCursor(Qt::OpenHandCursor);}
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        auto font=p.font();font.setPixelSize(12);p.setFont(font);
        p.fillRect(rect(),QColor("#436d88"));p.fillRect(0,160,320,160,QColor("#75896a"));
        sample.room.draw(p,sample,{"Coin","Apple","Pass","Gem","Key"});
    }
    void mousePressEvent(QMouseEvent *e) override {
        auto value=sample.room.panel;
        offset=e->pos()-QPoint(value.section('|',2,2).toInt(),value.section('|',3,3).toInt());
    }
    void mouseMoveEvent(QMouseEvent *e) override {if(e->buttons()&Qt::LeftButton) place(e->pos()-offset);}
};
inline QString panelDialog(QWidget *parent,const QString &arg) {
    auto f=arg.split('|');
    QDialog d(parent);d.setWindowTitle("Design panel");
    QVBoxLayout layout(&d);
    QHBoxLayout body;layout.addLayout(&body);
    PanelPreview preview;body.addWidget(&preview);
    QFormLayout form;body.addLayout(&form);
    QComboBox mode,colors;
    mode.addItems({"menu","inventory","shop","dialogue"});mode.setCurrentText(f.value(0));
    colors.addItems({"Erase","Cream","Gold","Teal"});colors.setCurrentIndex(2);
    QLineEdit title(f.value(1));title.setMaxLength(22);
    form.addRow("Panel",&mode);form.addRow("Title",&title);
    QSpinBox x,y;x.setRange(0,56);y.setRange(0,102);x.setValue(f.value(2).toInt());y.setValue(f.value(3).toInt());
    QHBoxLayout coords;coords.addWidget(&x);coords.addWidget(&y);form.addRow("X / Y",&coords);
    Portrait face;
    if(f.value(4).size()==64) face.pixels=f[4];
    form.addRow("Portrait",&colors);form.addRow(&face);
    QTableWidget buttons(4,2);
    buttons.setHorizontalHeaderLabels({"Button label","Signal or - to close"});
    buttons.horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    buttons.setFixedHeight(154);layout.addWidget(&buttons);
    for(int i=0;i<4;i++) for(int j=0;j<2;j++)
        buttons.setItem(i,j,new QTableWidgetItem(f.value(5+i).section('=',j,j)));
    QLabel hint("Drag the panel to position it. Inventory uses live items. Other panels send signals.");
    layout.addWidget(&hint);
    QDialogButtonBox box(QDialogButtonBox::Ok|QDialogButtonBox::Cancel);layout.addWidget(&box);
    auto refresh=[&]{
        QStringList fields{mode.currentText(),title.text(),QString::number(x.value()),QString::number(y.value()),
                           face.pixels==QString(64,'0')?"-":face.pixels};
        buttons.setEnabled(mode.currentIndex()!=1);
        if(buttons.isEnabled()) for(int i=0;i<4;i++) {
            auto label=buttons.item(i,0)->text().trimmed();
            if(!label.isEmpty()) fields<<label+"="+buttons.item(i,1)->text().trimmed();
        }
        preview.sample.room.panel=fields.join('|');
        preview.sample.room.selected=qMax(0,buttons.currentRow());preview.update();
    };
    preview.place=[&](QPoint p){x.setValue(p.x());y.setValue(p.y());};
    face.changed=refresh;
    QObject::connect(&colors,&QComboBox::currentIndexChanged,&d,[&](int i){face.color=i;});
    QObject::connect(&mode,&QComboBox::currentIndexChanged,&d,refresh);
    QObject::connect(&buttons,&QTableWidget::cellChanged,&d,refresh);
    QObject::connect(&buttons,&QTableWidget::currentCellChanged,&d,refresh);
    QObject::connect(&title,&QLineEdit::textChanged,&d,refresh);
    for(auto *spin:{&x,&y}) QObject::connect(spin,&QSpinBox::valueChanged,&d,refresh);
    QObject::connect(&box,&QDialogButtonBox::accepted,&d,[&]{
        refresh();
        auto error=validateRules(QJsonArray{QJsonArray{"start","always","","panel",preview.sample.room.panel}},GameKind::Room);
        if(error.isEmpty()) d.accept();else hint.setText(error);
    });
    QObject::connect(&box,&QDialogButtonBox::rejected,&d,&QDialog::reject);
    refresh();
    return d.exec()==QDialog::Accepted ? preview.sample.room.panel : QString();
}
}
