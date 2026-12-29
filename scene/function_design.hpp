#pragma once
#include "tool_form.hpp"
#include "subgraphs.hpp"
#include "node_presets.hpp"
#include "audio_studio.hpp"
#include <QMenu>
#include <QComboBox>
#include "node_choices.hpp"
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QVBoxLayout>

namespace studio_nodes {
using ClipEditor=std::function<void(audio_studio::Clip,audio_studio::ApplyTrack)>;
inline void functionDialog(QWidget *parent,const logic::Graph &graph,int index,std::function<void(QString)> apply,
                           const QString &manifest={},ClipEditor editAudio={}) {
    const auto &node=graph[index];
    const bool entry=node.op=="function";
    const auto parts=node.value.split('|');
    const int root=logic::subgraphs::root(graph,index);
    const auto caller=root>=0 && graph[root].op=="function"?graph[root].value:QString();
    QStringList choices,items;
    auto remember=[&](QString arg){
        if(!choices.contains(arg)) choices.append(arg);
    };
    if(!entry) {
        for(const auto &n:graph) {
            if(logic::valueType(n.op)=="Item" && !n.value.isEmpty())items<<n.value;
            if((n.op=="grant" || n.op=="count" || n.op=="consume") && !n.value.contains("=arg."))
                items<<n.value.section('=',0,0);
            const auto kind=clip_arg::kind(n.op);
            if(!kind.isEmpty() && n.value.contains('|')) remember(clip_arg::literal(kind,n.value));
            if(n.op=="call") for(auto arg:n.value.section('|',1,1).split(',')) {
                if(arg.startsWith("item@"))items<<arg.mid(5);
                else if(arg.contains('@')) remember(arg);
            }
        }
        items.removeDuplicates();
        for(const auto &p:clipPresets(GameKind::Room,manifest)) {
            const auto clip=logic::decode(p.data.toArray()).last();
            remember(clip_arg::literal(clip_arg::kind(clip.op),clip.value));
        }
    }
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
        type->setObjectName(QString("ArgumentType%1").arg(i+1));
        type->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        if(entry) {
            type->setMinimumContentsLength(9);
            type->addItem("int","int");type->addItem("bool","bool");
            type->addItem("Music","music");type->addItem("Sound FX","fx");
            type->addItem("Item","item");
            line->setPlaceholderText("Optional name");
            auto param=parts.value(1).split(',').value(i);
            line->setText(param.section(':',0,0));type->setCurrentIndex(qMax(0,type->findData(param.section(':',1))));
        } else {
            line->setText(parts.value(1).split(',').value(i));
            line->setPlaceholderText("Integer or expression");
            type->setMinimumContentsLength(20);
            if(editAudio) {
                type->setContextMenuPolicy(Qt::ActionsContextMenu);
                auto *open=type->addAction("Open Audio Studio");
                type->setToolTip("Right-click to edit this clip in Audio Studio.");
                QObject::connect(type,&QComboBox::currentIndexChanged,open,[type,open]{
                    open->setEnabled(clip_arg::type(type->currentData().toString().section('@',0,0)));
                });
                QObject::connect(open,&QAction::triggered,type,[type,editAudio]{
                    const auto old=type->currentData().toString();
                    auto kind=old.section('@',0,0);
                    if(!clip_arg::type(kind)) return;
                    editAudio({clip_arg::unpack(old),kind=="fx"},[box=QPointer<QComboBox>(type),old,kind](const QString &clip) {
                        if(!box || box->currentData().toString()!=old) return false;
                        box->addItem(clipName(clip)+" · Edited",clip_arg::literal(kind,clip));
                        box->setCurrentIndex(box->count()-1);
                        return true;
                    });
                });
            }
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
    auto refresh=[entry,fields,types,labels,choices,items,caller,&function,&hint,&form,&output,&buttons] {
        if(entry) {
            hint.setText("Leave names blank for a plain function. Typed inputs need Return value. For Give quantity use arg.item=arg.quantity with Item and int inputs.");
            return;
        }
        auto signature=function.currentData().toString();
        const auto params=signature.section('|',1,1).split(',',Qt::SkipEmptyParts);
        for(int i=0;i<4;++i) {
            auto kind=params.value(i).section(':',1);
            const bool audio=clip_arg::type(kind);
            const bool item=kind=="item";
            fields[i]->setVisible(i<params.size() && !audio && !item);
            labels[i]->setVisible(i<params.size());
            labels[i]->setText(audio || item ? params[i].section(':',0,0)+(item?" · Item":kind=="fx"?" · Sound FX":" · Music") : params.value(i));
            auto *box=types[i];
            box->setAccessibleName(labels[i]->text());
            box->setVisible(audio || item);
            if(!audio && !item) continue;
            const auto prior=box->currentData().toString();
            box->clear();
            box->setEditable(item);
            box->setInsertPolicy(QComboBox::NoInsert);
            box->setContextMenuPolicy(item?Qt::DefaultContextMenu:Qt::ActionsContextMenu);
            box->setToolTip(item?"Choose an item or type a new name.":"Right-click to edit this clip in Audio Studio.");
            if(item)for(const auto &name:items)
                if(!name.contains(QRegularExpression("[@,|=]")))box->addItem(name,"item@"+name);
            for(auto arg:choices) if(arg.startsWith(kind+"@")) {
                const auto clip=clip_arg::unpack(arg);
                const auto base=clipName(clip);
                auto label=base;
                for(int v=2;box->findText(label)>=0;++v) label=base+QString(" (%1)").arg(v);
                box->addItem(label,arg);
            }
            for(auto param:caller.section('|',1,1).split(',')) if(param.section(':',1)==kind) {
                const auto ref="arg."+param.section(':',0,0);
                box->addItem(item?"Parameter · "+ref:ref,ref);
            }
            int pick=box->findData(prior);
            if(pick<0) pick=box->findData(fields[i]->text());
            box->setCurrentIndex(item?pick:qMax(0,pick));
        }
        form.setRowVisible(&output,!params.isEmpty());
        buttons.button(QDialogButtonBox::Ok)->setEnabled(!signature.isEmpty());
        hint.setText(signature.isEmpty()?"Add a Function entry first.":params.isEmpty()?"This function has no return value.":
            "Returns "+signature.section('|',2)+". Boolean inputs use 0 for false and nonzero for true.");
    };
    QObject::connect(&function,&QComboBox::currentIndexChanged,&d,refresh);
    auto &value=d.keep<QString>();
    QObject::connect(&buttons,&QDialogButtonBox::accepted,&d,[entry,fields,types,caller,&function,&result,&output,&value,&hint,&d]{
        QStringList args;
        QString signature=function.currentData().toString();
        if(entry) {
            for(int i=0;i<4;++i) if(!fields[i]->text().trimmed().isEmpty())
                args<<fields[i]->text().trimmed()+":"+types[i]->currentData().toString();
            signature=function.currentText().trimmed();
            if(!args.isEmpty()) signature+="|"+args.join(',')+"|"+result.currentText();
        }
        value=signature;
        const bool typed=signature.contains('|');
        QJsonArray rows{QJsonValue(QJsonArray{"function:"+signature,"always","",typed?"return":"chime",typed?"0":""})};
        if(!entry) {
            value=signature.section('|',0,0);
            if(typed) {
                for(int i=0;i<4;++i) {
                    if(!fields[i]->isHidden()) args<<fields[i]->text().trimmed();
                    else if(!types[i]->isHidden()) {
                        auto *box=types[i];
                        if(box->isEditable() && box->currentText()!=box->itemText(box->currentIndex())) {
                            const auto name=box->currentText().trimmed();
                            if(name.contains(',') || name.contains('|')) {hint.setText("Item names cannot contain commas or pipes.");return;}
                            args<<"item@"+name;
                        } else args<<box->currentData().toString();
                    }
                }
                value+="|"+args.join(',')+"|"+output.text().trimmed();
            }
            rows.append(QJsonArray{caller.isEmpty()?QString("start"):"function:"+caller,"always","","call",value});
            if(caller.contains('|')) rows.append(QJsonArray{"function:"+caller,"always","","return","0"});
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
