#include "prop_trigger_editor.hpp"
#include "node_commands.hpp"
#include "node_choices.hpp"
#include "node_wires.hpp"
#include "tool_form.hpp"
#include <QComboBox>
#include <QFormLayout>
#include <QSpinBox>
#include <QCheckBox>
#include <QDialogButtonBox>
#include <QLineEdit>
#include <QLabel>
#include <QMenu>
#include <QPushButton>

namespace studio_nodes {
using namespace prop_trigger;
void triggerMenu(QMenu *menu,std::function<void(QString)> choose) {
    QMap<QString,QMenu*> groups;
    for(const auto &d:catalog()) {
        auto &group=groups[d.group];
        if(!group)group=menu->addMenu(d.group);
        auto *action=group->addAction(d.label,menu,[choose,key=d.key]{choose(key);});
        action->setData(d.key);
        action->setToolTip("Configure "+d.label+" for a 3D prop.");
    }
}

void triggerCombo(QComboBox *box,bool show,const QString &prefix) {
    const auto first=box->findData("watch:"+catalog().first().key);
    if(!show && first>=0) {
        // These entries follow the built-in choices and one separator.
        for(int i=box->count()-1;i>=first-1 && i>=0;--i)box->removeItem(i);
    } else if(show && first<0) {
        box->insertSeparator(box->count());
        for(const auto &d:catalog()) {
            box->addItem(prefix+d.label+" · "+d.group,"watch:"+d.key);
            box->setItemData(box->count()-1,d.group+" · "+d.label,Qt::ToolTipRole);
        }
    }
}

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
    if(scene.tiles || scene.arena || !scene.canOpen(-1,scene.objectIndex(owner)))return "Choose a free prop in a 3D room.";
    Spec spec;
    auto issue=create(owner.toString(QUuid::WithoutBraces),settings,spec);
    if(!issue.isEmpty())return issue;
    const auto value=spec.value();
    if(index>=0 && (index>=graph.size() || graph[index].type!=Trigger))
        return "Choose an Object trigger.";
    if(index<0 && !Catalog(GameKind::Room).actionsFor("watch").contains(action))return "Choose an action for this trigger.";
    const auto row=QJsonArray{"watch:"+value,"always","",index<0?action:QString("chime"),
                              index<0?stepValue(action,owner,argument):QString()};
    const QJsonArray rows{QJsonValue(row)};
    issue=validateRules(rows,GameKind::Room);
    if(issue.isEmpty())issue=scene.checkTargets(rows);
    if(!issue.isEmpty())return issue;
    if(index<0)appendGroup(graph,fromRules(rows));
    else {
        auto &node=graph[index];
        node.op="watch";
        node.sharedValue={};
        node.value=value;
    }
    return {};
}

QString wireTrigger(Graph &graph,const Scene &scene,int input,QUuid owner,
                    const QJsonObject &settings,QPointF position) {
    if(!WireOptions(graph,input,Catalog(GameKind::Room)).inputOperations.value(Trigger).contains("watch"))
        return "Choose a compatible action or condition input.";
    const int root=graph.size();
    graph.append(Node{Trigger,"watch",{},position});
    auto issue=setTrigger(graph,scene,root,owner,settings);
    if(!issue.isEmpty()){graph.removeLast();return issue;}
    graph[input].input=root;
    return {};
}

void triggerEditor(QWidget *parent,const Scene &scene,const Library &library,QUuid owner,
                   const QString &manifest,const Graph &graph,TriggerRequest request,std::function<QString(Graph)> apply) {
    const int index=request.index;
    const bool branch=index<0 && request.input<0;
    auto *dialog=new ToolForm(parent);
    dialog->setObjectName("ObjectTriggerEditor");
    dialog->setWindowTitle(index<0?"Add Trigger":"Edit object trigger");
    const auto original=graph;
    const auto old=index>=0 && graph[index].op=="watch" ? Spec::read(graph[index].value) : Spec{};
    const auto chosen=request.kind.isEmpty()?old.kind:request.kind;
    auto initial=old;
    if(old.kind.isEmpty() || old.kind!=chosen) {
        initial=defaults(old.owner.isEmpty()?owner.toString(QUuid::WithoutBraces):old.owner,
                         chosen.isEmpty()?catalog().first():definition(chosen));
        initial.once=old.once;
        initial.cooldown=old.cooldown;
    }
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
    target->setObjectName("ObjectTriggerTarget");
    target->setPlaceholderText("Choose a prop");
    auto *kind=combo("Trigger");
    kind->setObjectName("ObjectTriggerKind");
    for(const auto &d:catalog())kind->addItem(d.group+" · "+d.label,d.key);
    kind->setCurrentIndex(qMax(0,kind->findData(initial.kind)));
    auto *partner=combo("Other prop");
    for(int i=0;i<scene.objects.size();++i)if(scene.canOpen(-1,i)) {
        const auto &obj=scene.objects[i];
        const auto text=QString("%1 · #%2").arg(obj.instanceName.isEmpty()?library.value(obj.asset).name:obj.instanceName).arg(i+1);
        target->addItem(text,obj.id.toString(QUuid::WithoutBraces));
    }
    target->setCurrentIndex(target->findData(initial.owner));
    target->setEnabled(!request.fixedOwner);
    partner->setPlaceholderText("Choose another prop");
    auto partners=[=](const QString &previous) {
        partner->clear();
        for(int i=0;i<target->count();++i)if(i!=target->currentIndex())
            partner->addItem(target->itemText(i),target->itemData(i));
        partner->setCurrentIndex(partner->findData(previous));
    };
    partners(initial.arg);
    QObject::connect(target,&QComboBox::currentIndexChanged,dialog,[=]{partners(partner->currentData().toString());});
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
    for(const auto &op:Catalog(GameKind::Room).actionsFor("watch")) {
        action->addItem(caption(op),op);
        action->setItemData(action->count()-1,Catalog::description(op),Qt::ToolTipRole);
    }
    auto *choices=combo("Use existing");
    choices->setObjectName("TriggerChoices");
    auto *advanced=new QCheckBox("Advanced");
    form->addRow(advanced);
    auto *arg=new QLineEdit;
    arg->setObjectName("TriggerValue");
    arg->setAccessibleName("Value");
    form->addRow("Value",arg);
    auto showValue=[=]{
        const auto op=action->currentData().toString();
        const bool takes=objectAction(op)?!actorDefault(op).isEmpty():needsValue(op);
        form->setRowVisible(arg,branch && takes && (advanced->isHidden() || advanced->isChecked()));
    };
    auto changeAction=[=,&scene]{
        const auto op=action->currentData().toString();
        const auto value=objectAction(op)?actorDefault(op):needsValue(op)?defaultValue(op):QString();
        arg->setText(value);
        arg->setPlaceholderText(value);
        ValueChoices available;
        if(branch && namedValue(op)) {
            auto graph=original;
            graph.append(Node{Action,op,value});
            available=valueChoices(graph,graph.size()-1,manifest,&scene,true);
        }
        fillChoices(choices,available,value);
        form->setRowVisible(choices,!available.isEmpty());
        const bool serialized=audioValue(op) || value.contains('|') || value.contains(',') || value.contains(';');
        form->setRowVisible(advanced,branch && serialized);
        advanced->setChecked(false);
        showValue();
    };
    QObject::connect(advanced,&QCheckBox::toggled,dialog,showValue);
    QObject::connect(choices,&QComboBox::activated,dialog,[=]{arg->setText(choices->currentData().toString());});
    QObject::connect(arg,&QLineEdit::textEdited,dialog,[=](const QString &text){
        choices->setCurrentIndex(choices->findData(text.trimmed()));
    });
    form->setRowVisible(action,branch);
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
    QObject::connect(target,&QComboBox::currentIndexChanged,dialog,[=]{
        if(kind->currentData().toString().startsWith("state"))changeKind();
    });
    changeKind();
    auto *info=new QLabel("Use Scene rules for conditions, Else and more actions.");
    info->setTextFormat(Qt::PlainText);
    info->setWordWrap(true);form->addRow(info);
    if(!target->count())info->setText("Place a free prop in this 3D room before adding a trigger.");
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
        auto issue=request.input>=0 ?
            wireTrigger(next,scene,request.input,QUuid(s.owner),s.json(),request.position.value()) :
            setTrigger(next,scene,index,QUuid(s.owner),s.json(),action->currentData().toString(),arg->text().trimmed());
        if(issue.isEmpty() && branch && request.position) {
            const auto delta=*request.position-next[original.size()].pos;
            for(int i=original.size();i<next.size();++i)next[i].pos+=delta;
        }
        if(issue.isEmpty())issue=apply(next);
        if(issue.isEmpty())dialog->accept();
        else info->setText(issue);
    });
    dialog->present();
}
}
