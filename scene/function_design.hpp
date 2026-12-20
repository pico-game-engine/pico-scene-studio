#pragma once
#include "tool_form.hpp"
#include "node_graph.hpp"
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QVBoxLayout>

namespace studio_nodes {
inline void functionDialog(QWidget *parent,const logic::Graph &graph,int index, std::function<void(QString)> apply) {
    const auto &node=graph[index];
    const bool entry=node.op=="function";
    const auto parts=node.value.split('|');
    auto &d=*new ToolForm(parent);
    d.setWindowTitle(entry?"Function parameters":"Call arguments");
    d.setMinimumWidth(420);
    auto &layout=*new QVBoxLayout(&d);
    auto &form=*new QFormLayout;
    layout.addLayout(&form);
    auto &function=d.control<QComboBox>();auto &result=d.control<QComboBox>();
    function.setEditable(entry);
    if(entry) function.setEditText(parts.value(0));
    else {
        for(auto &n:graph) if(n.op=="function" && function.findData(n.value)<0)
            function.addItem(n.value.section('|',0,0),n.value);
        function.setCurrentIndex(qMax(0,function.findText(parts.value(0))));
    }
    form.addRow("Function",&function);
    auto &output=d.control<QLineEdit>(parts.value(2));
    result.addItems({"int","bool"});
    result.setCurrentText(parts.value(2));
    QList<QLineEdit*> fields;
    QList<QComboBox*> types;
    QList<QLabel*> labels;
    for(int i=0;i<4;++i) {
        auto *line=new QLineEdit;
        auto *type=new QComboBox;
        auto *label=new QLabel(QString("Parameter %1").arg(i+1));
        type->addItems({"int","bool"});
        if(entry) {
            line->setPlaceholderText("Optional name");
            auto param=parts.value(1).split(',').value(i);
            line->setText(param.section(':',0,0));type->setCurrentText(param.section(':',1));
        } else {
            line->setText(parts.value(1).split(',').value(i));
            line->setPlaceholderText("Integer or expression");
        }
        auto *row=new QHBoxLayout;
        row->addWidget(line);row->addWidget(type);
        form.addRow(label,row);
        fields<<line;types<<type;labels<<label;
        type->setVisible(entry);
    }
    result.setVisible(entry);output.setVisible(!entry);
    if(entry) form.addRow("Return type",&result);
    else form.addRow("Result counter",&output);
    auto &hint=d.control<QLabel>();
    hint.setWordWrap(true);hint.setMinimumHeight(44);
    layout.addWidget(&hint);
    auto &buttons=d.control<QDialogButtonBox>(QDialogButtonBox::Ok|QDialogButtonBox::Cancel);
    layout.addWidget(&buttons);
    auto refresh=[entry,fields,labels,&function,&hint,&form,&output,&buttons] {
        if(entry) {
            hint.setText("Leave all names blank for a plain function. For typed parameters, connect Return value and use arg.name in expressions.");
            return;
        }
        auto signature=function.currentData().toString();
        const auto params=signature.section('|',1,1).split(',',Qt::SkipEmptyParts);
        for(int i=0;i<4;++i) {
            fields[i]->setVisible(i<params.size());
            labels[i]->setVisible(i<params.size());
            labels[i]->setText(params.value(i));
        }
        form.setRowVisible(&output,!params.isEmpty());
        buttons.button(QDialogButtonBox::Ok)->setEnabled(!signature.isEmpty());
        hint.setText(signature.isEmpty()?"Add a Function entry first.":params.isEmpty()?"This function has no return value.":
            "Returns "+signature.section('|',2)+". Boolean inputs use 0 for false and nonzero for true.");
    };
    QObject::connect(&function,&QComboBox::currentIndexChanged,&d,refresh);
    auto &value=d.keep<QString>();
    QObject::connect(&buttons,&QDialogButtonBox::accepted,&d,[entry,fields,types,&function,&result,&output,&value,&hint,&d]{
        QStringList args;
        QString signature=function.currentData().toString();
        if(entry) {
            for(int i=0;i<4;++i) if(!fields[i]->text().trimmed().isEmpty())
                args<<fields[i]->text().trimmed()+":"+types[i]->currentText();
            signature=function.currentText().trimmed();
            if(!args.isEmpty()) signature+="|"+args.join(',')+"|"+result.currentText();
        }
        value=signature;
        const bool typed=signature.contains('|');
        QJsonArray rows{QJsonArray{"function:"+signature,"always","",typed?"return":"chime",typed?"0":""}};
        if(!entry) {
            value=signature.section('|',0,0);
            if(typed) {
                for(int i=0;i<4;++i) if(!fields[i]->isHidden()) args<<fields[i]->text().trimmed();
                value+="|"+args.join(',')+"|"+output.text().trimmed();
            }
            rows.append(QJsonArray{"start","always","","call",value});
        }
        auto error=validateRules(rows,GameKind::Room);
        if(!error.isEmpty()) {hint.setText(error);return;}
        d.accept();
    });
    QObject::connect(&buttons,&QDialogButtonBox::rejected,&d,&QDialog::reject);
    refresh();
    QObject::connect(&d,&QDialog::accepted,&d,[apply,&value]{apply(value);});
    d.present();
}
}
