#pragma once
#include "room_design.hpp"
#include <QSignalBlocker>
#include <QStackedWidget>

namespace studio_nodes {
// HUD and panel properties edit the same selected layer and share its position.
class LayerProperties final : public QStackedWidget {
    QComboBox display,mode,colors,direction;
    QFormLayout *hudForm;
    QLineEdit name,key,title;
    QTableWidget buttons{4,2};
    Portrait face;
    bool loading=false;

    void edited() {
        if(loading) return;
        showContent();
        buttons.setEnabled(mode.currentText()!="inventory");
        changed();
    }
    void showContent() {
        const bool wind=display.currentData()=="wind";
        hudForm->setRowVisible(&key,!wind);
        hudForm->setRowVisible(&direction,wind);
    }
public:
    std::function<void()> changed;
    void focusLabel() {
        auto &field=currentIndex()==2?title:name;
        field.setFocus(Qt::ShortcutFocusReason);
        field.selectAll();
    }
    LayerProperties() {
        auto *empty=new QLabel("Choose a layer to edit its properties.");
        empty->setAlignment(Qt::AlignCenter);
        addWidget(empty);

        auto *hud=new QWidget;
        auto *form=hudForm=new QFormLayout(hud);
        form->setContentsMargins(0,0,0,0);
        form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
        auto *heading=new QLabel("HUD element");
        heading->setObjectName("PanelHeading");
        form->addRow(heading);
        for(auto id:QStringList{"bar","health","counter","item","icon","text","wind"})
            display.addItem(QMap<QString,QString>{{"bar","Health bar"},{"health","Health value"},{"counter","Counter"},
                {"item","Item count"},{"icon","Item icon"},{"text","Text"},{"wind","Wind"}}.value(id),id);
        name.setMaxLength(20);key.setMaxLength(22);
        name.setObjectName("LayerLabel");key.setObjectName("LayerText");
        form->addRow("Label",&name);
        form->addRow("Display",&display);
        form->addRow("Text or variable",&key);
        direction.addItem("Right","right");
        direction.addItem("Up","up");
        direction.setObjectName("WindDirection");
        form->addRow("Direction",&direction);
        addWidget(hud);

        auto *panel=new QWidget;
        auto *body=new QHBoxLayout(panel);
        body->setContentsMargins(0,0,0,0);
        auto *fields=new QVBoxLayout;
        auto *row=new QHBoxLayout;
        fields->setSpacing(3);
        mode.addItems({"menu","inventory","shop","dialogue"});
        title.setObjectName("PanelTitle");title.setMaxLength(22);
        row->addWidget(new QLabel("Panel"));row->addWidget(&mode);
        row->addWidget(new QLabel("Title"));row->addWidget(&title,1);
        fields->addLayout(row);
        buttons.setObjectName("LayerButtons");
        buttons.setHorizontalHeaderLabels({"Button label","Signal or - to close"});
        buttons.horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
        buttons.verticalHeader()->setDefaultSectionSize(32);
        buttons.setMinimumWidth(276);
        for(int i=0;i<4;i++) for(int j=0;j<2;j++) buttons.setItem(i,j,new QTableWidgetItem);
        fields->addWidget(&buttons,1);
        body->addLayout(fields,1);
        auto *portrait=new QVBoxLayout;
        portrait->setSpacing(3);
        colors.setAccessibleName("Portrait");
        colors.addItems({"Erase","Cream","Gold","Teal"});colors.setCurrentIndex(2);
        colors.setToolTip("Portrait color · Right-click to erase");
        face.setAccessibleName("8 × 8 portrait");
        portrait->addWidget(&colors);portrait->addWidget(&face);portrait->addStretch();
        body->addLayout(portrait);
        addWidget(panel);

        for(auto *field:{&name,&key,&title}) connect(field,&QLineEdit::textChanged,this,&LayerProperties::edited);
        for(auto *choice:{&display,&mode,&direction}) connect(choice,&QComboBox::currentIndexChanged,this,&LayerProperties::edited);
        connect(&buttons,&QTableWidget::cellChanged,this,&LayerProperties::edited);
        connect(&buttons,&QTableWidget::currentCellChanged,this,&LayerProperties::edited);
        connect(&colors,&QComboBox::currentIndexChanged,this,[this](int index){face.color=index;});
        face.changed=[this]{edited();};
    }
    void load(const QString &op,const QString &value) {
        loading=true;
        const auto f=value.split('|');
        setCurrentIndex(op=="panel"?2:op=="hud"?1:0);
        if(op=="panel") {
            mode.setCurrentText(f.value(0));title.setText(f.value(1));
            face.pixels=f.value(4).size()==64 ? f[4] : QString(64,'0');
            face.update();
            buttons.setEnabled(mode.currentText()!="inventory");
            for(int i=0;i<4;i++) for(int j=0;j<2;j++)
                buttons.item(i,j)->setText(f.value(5+i).section('=',j,j));
            buttons.setCurrentCell(0,0);
        } else if(op=="hud") {
            name.setText(f.value(0));key.setText(f.value(2));
            display.setCurrentIndex(qMax(0,display.findData(f.value(1))));
            direction.setCurrentIndex(f.value(1)=="wind" && f.value(2)=="up" ? 1 : 0);
            showContent();
        }
        loading=false;
    }
    int maxX() const {
        if(currentIndex()!=1) return 56;
        return display.currentData()=="bar" ? 216 : display.currentData()=="wind" ? 224 : 300;
    }
    int selectedButton() const {return buttons.isEnabled()?qMax(0,buttons.currentRow()):0;}
    QString value(int x,int y) const {
        const auto left=QString::number(x),top=QString::number(y);
        if(currentIndex()==1)
            return QStringList{name.text(),display.currentData().toString(),
                display.currentData()=="wind" ? direction.currentData().toString() : key.text(),left,top}.join('|');
        QStringList fields{mode.currentText(),title.text(),left,top,face.pixels==QString(64,'0')?"-":face.pixels};
        if(mode.currentText()!="inventory") for(int i=0;i<4;i++) {
            const auto label=buttons.item(i,0)->text().trimmed();
            if(!label.isEmpty()) fields<<label+"="+buttons.item(i,1)->text().trimmed();
        }
        return fields.join('|');
    }
};
}
