#pragma once
#include "play_media.hpp"
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QSettings>
#include <QSpinBox>
#include <QVBoxLayout>

namespace studio_nodes {
class HudPreview final : public QWidget {
  public:
    PlayState sample;
    QSet<QString> items;
    std::function<void(QPoint)> place;
    HudPreview() { setFixedSize(320,320);setCursor(Qt::CrossCursor); }
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.fillRect(rect(),QColor("#253a48"));
        p.setPen(QColor("#39515f"));
        for (int i=0;i<320;i+=20) {p.drawLine(i,0,i,320);p.drawLine(0,i,320,i);}
        drawWidgets(p,rect(),sample,items);
    }
    void mousePressEvent(QMouseEvent *e) override {place(e->pos());}
    void mouseMoveEvent(QMouseEvent *e) override {if (e->buttons()&Qt::LeftButton) place(e->pos());}
};

inline QString designValue(QWidget *parent,const Graph &graph,int index) {
    const auto &node=graph[index];
    const bool hud=node.op=="hud";
    QDialog d(parent);
    d.setWindowTitle(hud ? "Design HUD" : "Track manager");
    auto *layout=new QVBoxLayout(&d);
    auto *form=new QFormLayout;
    layout->addLayout(form);
    auto *name=new QLineEdit;
    name->setMaxLength(20);
    const auto f=node.value.split('|');
    name->setText(f.value(0));
    auto *hint=new QLabel;
    hint->setWordWrap(true);
    auto *buttons=new QDialogButtonBox(QDialogButtonBox::Ok|QDialogButtonBox::Cancel);
    layout->addWidget(hint);
    layout->addWidget(buttons);
    QObject::connect(buttons,&QDialogButtonBox::rejected,&d,&QDialog::reject);
    std::function<QString()> value;
    TrackPlayer player;
    QSettings settings("PicoGameEngine","SceneStudio");
    auto valid=[&] {
        auto error=validateRules(QJsonArray{QJsonArray{"start","always","",node.op,value()}},GameKind::Room);
        if (!error.isEmpty()) hint->setText(error);
        return error.isEmpty();
    };
    if (hud) {
        auto *type=new QComboBox;
        for (auto k:QStringList{"bar","health","counter","item","icon","text"})
            type->addItem(QMap<QString,QString>{{"bar","Health bar"},{"health","Health value"},{"counter","Counter"},
                {"item","Item count"},{"icon","Item icon"},{"text","Text"}}.value(k),k);
        type->setCurrentIndex(qMax(0,type->findData(f.value(1))));
        auto *key=new QLineEdit(f.value(2));
        key->setMaxLength(22);
        auto *x=new QSpinBox,*y=new QSpinBox;
        for (auto *spin:{x,y}) spin->setRange(0,300);
        x->setValue(f.value(3).toInt());y->setValue(f.value(4).toInt());
        auto *coords=new QHBoxLayout;
        coords->addWidget(x);coords->addWidget(y);
        form->addRow("Label",name);form->addRow("Display",type);form->addRow("Text or variable",key);
        form->addRow("X / Y",coords);
        auto *preview=new HudPreview;
        layout->insertWidget(0,preview);
        layout->insertSpacing(1,10);
        d.setMinimumHeight(596);
        value=[=]{return QStringList{name->text(),type->currentData().toString(),key->text(),
                    QString::number(x->value()),QString::number(y->value())}.join('|');};
        preview->place=[=](QPoint p){x->setValue(p.x());y->setValue(p.y());};
        auto refresh=[=,&graph,&value] {
            auto &state=preview->sample;
            state.hp=72;
            state.hud.clear();
            preview->items.clear();
            auto add=[&](QString v){
                auto fields=v.split('|');
                if (fields.size()!=5) return;
                state.hud[fields[0]]=v;preview->items.insert(fields[2]);state.counters[fields[2]]=3;
            };
            for (int i=0;i<graph.size();++i) if (i!=index && graph[i].op=="hud") add(graph[i].value);
            add(value());
            preview->update();
        };
        for (auto *spin:{x,y}) QObject::connect(spin,&QSpinBox::valueChanged,&d,refresh);
        for (auto *line:{key,name}) QObject::connect(line,&QLineEdit::textChanged,&d,refresh);
        QObject::connect(type,&QComboBox::currentIndexChanged,&d,refresh);
        hint->setText("Drag on the 320 × 320 preview to place this element. Values are examples.");
        refresh();
    } else {
        auto *library=new QComboBox;
        library->addItem("Choose a track");
        for (auto song:QStringList{"Coin|80|784,1047","Step|80|196,131","Meadow|180|392,494,587,0,494,440,392,0"})
            library->addItem(song.section('|',0,0),song);
        settings.beginGroup("gameplay/tracks");
        for (auto label:settings.childKeys()) library->addItem(label,settings.value(label));
        auto *ms=new QSpinBox;
        ms->setRange(40,2000);ms->setValue(f.value(1).toInt());
        auto *notes=new QLineEdit(f.value(2));
        form->addRow("Library",library);form->addRow("Name",name);form->addRow("Note length (ms)",ms);form->addRow("Notes (Hz)",notes);
        QObject::connect(library,&QComboBox::activated,&d,[=](int i){
            if (i<=0) return;
            auto song=library->itemData(i).toString().split('|');
            name->setText(song.value(0));ms->setValue(song.value(1).toInt());notes->setText(song.value(2));
        });
        value=[=]{return QStringList{name->text(),QString::number(ms->value()),notes->text()}.join('|');};
        auto *row=new QHBoxLayout;
        form->addRow(row);
        auto *listen=new QPushButton("Preview");
        auto *save=new QPushButton("Save track");
        row->addWidget(listen);row->addWidget(save);
        QObject::connect(listen,&QPushButton::clicked,&d,[&]{
            if (!valid()) return;
            player.preview(value());
            hint->setTextFormat(Qt::PlainText);
            hint->setText(TrackPlayer::status());
        });
        QObject::connect(save,&QPushButton::clicked,&d,[&,library,hint,name]{
            if (!valid()) return;
            settings.setValue(name->text(),value());
            int i=library->findText(name->text());
            if (i<0) library->addItem(name->text(),value());else library->setItemData(i,value());
            hint->setText("Saved to this computer. Each node keeps its own copy.");
        });
        hint->setText("Enter up to 32 frequencies separated by commas. Use 0 for a rest.");
        d.setMinimumWidth(380);
    }
    QObject::connect(buttons,&QDialogButtonBox::accepted,&d,[&]{if (valid()) d.accept();});
    return d.exec()==QDialog::Accepted ? value() : QString();
}
}
