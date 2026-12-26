#include "prop_trigger_editor.hpp"
#include "node_commands.hpp"
#include "tool_form.hpp"
#include <QComboBox>
#include <QFormLayout>
#include <QSpinBox>
#include <QCheckBox>
#include <QDialogButtonBox>
#include <QLineEdit>
#include <QLabel>
#include <QPushButton>

namespace studio_nodes {
using namespace prop_trigger;
QJsonArray triggerChoices() {
    QJsonArray rows;
    for(const auto &d:catalog()) {
        auto fields=defaults({},d).json();
        fields.remove("objectId");
        if(d.fields&Partner)fields["partnerId"]="";
        if(d.fields&Name)fields["name"]="";
        rows.append(QJsonObject{{"label",d.label},{"group",d.group},{"defaults",fields}});
    }
    return rows;
}
QString setTrigger(Graph &graph,const Scene &scene,int index,QUuid owner,
                   const QJsonObject &settings,const QString &action,const QString &argument) {
    if(scene.tiles || !scene.canOpen(-1,scene.objectIndex(owner)))return "Choose a free prop in a 3D room.";
    Spec spec;
    auto issue=create(owner.toString(QUuid::WithoutBraces),settings,spec);
    if(!issue.isEmpty())return issue;
    const auto value=spec.value();
    if(index>=0 && (index>=graph.size() || graph[index].op!="watch" || graph[index].type!=Trigger))
        return "Choose an Object trigger.";
    if(index<0 && !Catalog(GameKind::Room).actionsFor("watch").contains(action))return "Choose an action for this trigger.";
    const auto row=QJsonArray{"watch:"+value,"always","",index<0?action:QString("chime"),
                              index<0?stepValue(action,owner,argument):QString()};
    const QJsonArray rows{row};
    issue=validateRules(rows,GameKind::Room);
    if(issue.isEmpty())issue=scene.checkTargets(rows);
    if(!issue.isEmpty())return issue;
    if(index<0)appendGroup(graph,fromRules(rows));
    else graph[index].value=value;
    return {};
}

void triggerEditor(QWidget *parent,const Scene &scene,const Library &library,QUuid owner,
                   const Graph &graph,int index,std::function<QString(Graph)> apply) {
    auto *dialog=new ToolForm(parent);
    dialog->setObjectName("ObjectTriggerEditor");
    dialog->setWindowTitle(index<0?"Add Trigger":"Edit object trigger");
    const auto original=graph;
    const auto initial=index<0?defaults(owner.toString(QUuid::WithoutBraces),catalog().first()):Spec::read(graph[index].value);
    auto *form=new QFormLayout(dialog);
    form->setRowWrapPolicy(QFormLayout::WrapLongRows);
    auto combo=[&](QString label){
        auto *box=new QComboBox;
        box->setAccessibleName(label);
        box->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        box->setMinimumContentsLength(16);
        form->addRow(label,box);
        return box;
    };
    auto *target=combo("Object");
    auto *kind=combo("Trigger");
    kind->setObjectName("ObjectTriggerKind");
    for(const auto &d:catalog())kind->addItem(d.group+" · "+d.label,d.key);
    kind->setCurrentIndex(qMax(0,kind->findData(initial.kind)));
    auto *partner=combo("Other prop");
    for(int i=0;i<scene.objects.size();++i)if(scene.canOpen(-1,i)) {
        const auto &obj=scene.objects[i];
        const auto text=QString("%1 · #%2").arg(obj.instanceName.isEmpty()?library.value(obj.asset).name:obj.instanceName).arg(i+1);
        target->addItem(text,obj.id.toString(QUuid::WithoutBraces));
        if(owner.isNull() || obj.id!=QUuid(initial.owner))partner->addItem(text,obj.id.toString(QUuid::WithoutBraces));
    }
    target->setCurrentIndex(target->findData(initial.owner));
    target->setEnabled(index>=0 && owner.isNull());
    partner->setPlaceholderText("Choose another prop");
    partner->setCurrentIndex(partner->findData(initial.arg));
    auto *name=combo("Name");
    name->setEditable(true);
    name->lineEdit()->setMaxLength(20);
    auto number=[&](QString label,int low,int high,int v,QString unit){
        auto *box=new QSpinBox;
        box->setAccessibleName(label);box->setRange(low,high);box->setValue(v);box->setSuffix(unit);
        form->addRow(label,box);
        return box;
    };
    auto *cm=number("Distance",1,100000,initial.cm," cm");
    auto *angle=number("View cone",1,360,initial.angle,"°");
    auto *ms=number("Hold / repeat",50,3600000,initial.ms," ms");
    auto *cooldown=number("Cooldown",0,3600000,initial.cooldown," ms");
    auto *once=new QCheckBox("Run once");
    once->setChecked(initial.once);form->addRow(once);
    auto *action=combo("First action");
    action->setObjectName("TriggerAction");
    for(const auto &op:QStringList{"message","chime","give","emit","setFlag","add","hide","show","destroy","toggleVisible","toggleSolid","toggleEnabled"})
        action->addItem(caption(op),op);
    auto *arg=new QLineEdit;
    arg->setObjectName("TriggerValue");
    form->addRow("Value",arg);
    auto changeAction=[=]{
        const auto op=action->currentData().toString();
        arg->setText(objectAction(op)?QString():defaultValue(op));
        form->setRowVisible(arg,index<0 && !objectAction(op) && needsValue(op));
    };
    form->setRowVisible(action,index<0);
    QObject::connect(action,&QComboBox::currentIndexChanged,dialog,changeAction);
    changeAction();
    auto changeKind=[=] {
        auto d=definition(kind->currentData().toString());
        auto s=d.key==initial.kind?initial:defaults({},d);
        form->setRowVisible(cm,d.fields&Range);cm->setValue(s.cm);
        form->setRowVisible(angle,d.fields&Cone);angle->setValue(s.angle);
        form->setRowVisible(ms,d.fields&Duration);ms->setValue(s.ms);
        form->setRowVisible(partner,d.fields&Partner);
        form->setRowVisible(name,d.fields&Name);
        if(d.fields&Name) {
            name->clear();
            auto offer=[&](QString text){if(!text.isEmpty() && name->findText(text)<0)name->addItem(text);};
            for(const auto &n:original) {
                if(d.key=="signal" && (n.op=="signal" || n.op=="emit"))offer(n.value);
                if(d.key=="timer" && (n.op=="timer" || n.op=="after" || n.op=="every"))offer(n.value.section('=',0,0));
                if(d.key.startsWith("state") && n.op=="machine" && n.value.section('|',0,0)==target->currentData().toString()) {
                    auto rows=n.value.section('|',1).split(';');
                    offer(rows.takeFirst());
                    for(auto r:rows){offer(r.section(',',0,0));offer(r.section(',',2,2));}
                }
            }
            name->setCurrentText(s.arg);
        }
    };
    QObject::connect(kind,&QComboBox::currentIndexChanged,dialog,changeKind);
    QObject::connect(target,&QComboBox::currentIndexChanged,dialog,changeKind);
    changeKind();
    auto *info=new QLabel("Use Scene rules for conditions, Else and more actions.");
    info->setTextFormat(Qt::PlainText);
    info->setWordWrap(true);form->addRow(info);
    auto *buttons=new QDialogButtonBox(QDialogButtonBox::Apply|QDialogButtonBox::Cancel);
    form->addRow(buttons);
    QObject::connect(buttons,&QDialogButtonBox::rejected,dialog,&QDialog::reject);
    QObject::connect(buttons->button(QDialogButtonBox::Apply),&QPushButton::clicked,dialog,[=,&scene]{
        const auto d=definition(kind->currentData().toString());
        Spec s=defaults(target->currentData().toString(),d);
        if(d.fields&Range)s.cm=cm->value();
        if(d.fields&Cone)s.angle=angle->value();
        if(d.fields&Duration)s.ms=ms->value();
        if(d.fields&Name)s.arg=name->currentText().trimmed();
        if(d.fields&Partner)s.arg=partner->currentData().toString();
        s.cooldown=cooldown->value();s.once=once->isChecked();
        Graph next=original;
        auto issue=setTrigger(next,scene,index,QUuid(s.owner),s.json(),action->currentData().toString(),arg->text().trimmed());
        if(issue.isEmpty())issue=apply(next);
        if(issue.isEmpty())dialog->accept();
        else info->setText(issue);
    });
    dialog->present();
}
}
