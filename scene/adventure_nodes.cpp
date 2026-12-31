#include "king_workspace.hpp"
#include "adventure_motion.hpp"
#include "adventure_dialogue.hpp"
#include "tool_form.hpp"
#include "studio_tools.hpp"
#include "king.hpp"
#include "adventure_items.hpp"
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QJsonArray>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>

namespace king {
namespace {
using Obj=QJsonObject;
using Array=QJsonArray;
struct Operation { const char *op,*title; int field; const char *prefix; };
constexpr Operation catalog[]={
    {"interact","Interact",0,""},{"use","Use item",0,"*"},
    {"has","Require",1,""},{"missing","Require absent",1,"!"},
    {"say","Dialogue",3,""},{"give","Give item or set flag",2,""},
    {"take","Take item or clear flag",2,"-"},{"go","Go to room",2,"@"},
    {"end","Complete level",2,"end"},{"motion","Character motion",2,"~"}
};
QStringList words(QJsonValue v) {return v.toString().split(' ',Qt::SkipEmptyParts);}
QString layoutKey(const Obj &node) {
    return QString("%1:%2:%3:%4").arg(node["spot"].toInt()).arg(node["rule"].toInt())
        .arg(node["field"].toInt()).arg(node["token"].toInt());
}
}
bool compatible(const Obj &from,const Obj &to) {
    if(from.isEmpty() || to.isEmpty() || from["spot"]!=to["spot"] || from["index"]==to["index"])return false;
    int a=from["field"].toInt(),b=to["field"].toInt();
    return (b==1 && a<=1) || (b==2 && a>=2 && from["op"]!="go" && from["op"]!="end");
}
namespace {
void resetLayout(Obj &room,int spot) {
    auto layout=room["nodeLayout"].toObject();
    for(auto key:layout.keys())if(key.startsWith(QString::number(spot)+":"))layout.remove(key);
    if(layout.isEmpty())room.remove("nodeLayout");
    else room["nodeLayout"]=layout;
}
}

Obj graph(const Obj &room,const Array &rooms) {
    Array result,types;
    QHash<int,QString> destinations;
    for(const auto &v:rooms) {
        const auto r=v.toObject();
        if(r["id"].isDouble())destinations.insert(r["id"].toInt(),r["name"].toString());
    }
    for(auto op:catalog) types.append(Obj{{"op",op.op},{"title",op.title},{"field",op.field}});
    const auto spots=room["spots"].toArray();
    for(int s=0;s<spots.size();++s) {
        auto spot=spots[s].toObject();
        auto rules=spot["rules"].toArray();
        QHash<QString,int> speakers;
        QList<QPair<int,QString>> replies;
        const bool royal=rooms.at(0).toObject()["illustrated"].toBool();
        for(int r=0;r<rules.size();++r) {
            auto rule=rules[r].toArray();
            int input=-1,column=0;
            for(int field:{0,1,3,2}) {
                auto values=field==0 || field==3 ? QStringList{rule[field].toString()} : words(rule[field]);
                for(int token=0;token<values.size();++token) {
                    auto value=values[token];
                    int kind=field==0 ? (value.startsWith('*')?1:0) :
                             field==1 ? (value.startsWith('!')?3:2) :
                             field==3 ? 4 : value.startsWith('~')?9:value=="end"?8:value.startsWith('@')?7:value.startsWith('-')?6:5;
                    auto op=catalog[kind];
                    value.remove(0,int(strlen(op.prefix)));
                    auto display=value;
                    if(kind==7)display=destinations.value(value.toInt(),value);
                    if(kind==8) display="Completed";
                    if(kind==4 && display.isEmpty()) display="No speech";
                    int index=result.size();
                    QString title=op.title;
                    if((field==1 || kind==5 || kind==6) && !value.isEmpty()) {
                        bool item=value[0].isUpper();
                        if(kind==5)title=item?"Give item":"Set flag";
                        else if(kind==6)title=item?"Take item":"Clear flag";
                        else if(kind==2)title=item?"Carrying":"Flag on";
                        else title=item?"Without item":"Flag off";
                        if(!item && display.startsWith("flag_"))display.remove(0,5);
                    }
                    if(kind==1 || field==1 || kind==5 || kind==6)display.replace('_',' ');
                    Obj node{{"index",index},{"input",input},{"op",op.op},{"title",title},
                        {"value",value},{"display",display},{"spot",s},{"name",spot["name"]},
                        {"rule",r},{"field",field},{"token",token}};
                    const auto meta=rule.at(4).toObject();
                    if(field==3) {
                        node["dialogue"]=dialogue::read(rule);
                        if(!meta.isEmpty()) {
                            speakers[meta["id"].toString()]=index;
                            auto line=dialogue::summary(room,rule,royal);
                            if(!line.isEmpty())node["display"]=line;
                        }
                    }
                    if(!field && !meta.isEmpty()) {
                        if(meta.contains("parent")) {
                            replies.append({index,meta["parent"].toString()});
                            node["title"]="Reply";
                        }
                        if(meta["verb"]=="Give") {
                            node["title"]="Give";
                            node["display"]=display+" → "+dialogue::speakerName(room,meta["recipient"].toInt(),royal);
                        } else if(meta["verb"]=="Combine") {
                            node["title"]="Combine";
                            node["display"]=display+" + "+meta["pair"].toString()+" → "+meta["result"].toString();
                        }
                        if(meta["once"].toBool())node["title"]=node.value("title").toString()+" once";
                        if(meta["fallback"].toBool())node["title"]="Fallback";
                    }
                    if(kind==9) {
                        auto cue=parseCue(value);
                        node["cue"]=cue;
                        node["display"]=describeCue(room,cue,rooms.at(0).toObject()["illustrated"].toBool());
                    }
                    auto pos=room["nodeLayout"].toObject()[layoutKey(node)].toArray();
                    node["x"]=pos.at(0).toDouble(column++*215);
                    node["y"]=pos.at(1).toDouble(r*132);
                    result.append(node);
                    input=index;
                }
            }
        }
        // Lay out reply branches after the speaker, including nested choices.
        // Leave manually positioned nodes at their saved coordinates.
        for(auto pair:replies) {
            auto trigger=result.at(pair.first).toObject();
            trigger["input"]=speakers.value(pair.second,-1);
            result[pair.first]=trigger;
            int depth=0;
            auto id=pair.second;
            while(speakers.contains(id) && depth<rules.size()) {
                auto parent=result.at(speakers.value(id)).toObject();
                depth+=1;
                id=parent["dialogue"].toObject()["parent"].toString();
            }
            for(int i=pair.first;i<result.size();++i) {
                auto node=result.at(i).toObject();
                if(node["rule"]!=trigger["rule"])break;
                if(!room["nodeLayout"].toObject().contains(layoutKey(node))) {
                    node["x"]=node.value("x").toDouble()+depth*430;
                    result[i]=node;
                }
            }
        }
    }
    types.append(Obj{{"op","reply"},{"title","Add reply…"},{"field",0}});
    return {{"nodes",result},{"catalog",types},{"destinations",rooms}};
}

QString changeNode(Obj &room,const Array &rooms,const QString &operation,const Obj &args) {
    auto list=graph(room,rooms)["nodes"].toArray();
    int index=args["index"].toInt(-1);
    if(index<0 || index>=list.size()) return "Select an adventure node from graph.list.";
    auto node=list[index].toObject();
    int s=node["spot"].toInt(),r=node["rule"].toInt(),field=node["field"].toInt(),token=node["token"].toInt();
    auto spots=room["spots"].toArray();
    auto spot=spots[s].toObject();
    auto rules=spot["rules"].toArray();
    auto row=rules[r].toArray();
    bool add=operation=="graph.add_step",erase=operation=="graph.remove";
    if(!add && !erase && operation!="graph.update_node") return "Unknown adventure graph operation.";
    if(!erase && (args.contains("dialogue") || args["op"]=="reply")) {
        if(!args["dialogue"].isObject() || (add?args["op"]!="reply":field!=3) ||
           args.contains("value") || args.contains("cue") || args.contains("input") || args.contains("x") || args.contains("y"))
            return "Edit a Dialogue node or add a reply with a dialogue object.";
        return dialogue::change(room,rooms,node,args["dialogue"].toObject(),add);
    }
    if(args.contains("cue") && (args.contains("input") || args.contains("x") || args.contains("y")) && !erase)
        return "Edit the motion cue separately from moving the node.";
    if(operation=="graph.update_node" && (args.contains("x") || args.contains("y"))) {
        if(args.contains("input") || args.contains("op") || args.contains("value"))return "Move nodes separately.";
        auto x=args["x"],y=args["y"];
        if(!x.isDouble() || !y.isDouble() || qAbs(x.toDouble())>100000 || qAbs(y.toDouble())>100000)
            return "Use a valid node position.";
        auto layout=room["nodeLayout"].toObject();
        layout[layoutKey(node)]=Array{x,y};
        room["nodeLayout"]=layout;
        return {};
    }
    if(operation=="graph.update_node" && args.contains("input")) {
        auto source=list.at(args["input"].toInt(-1)).toObject();
        if(args.contains("op") || args.contains("value") || !compatible(source,node))return "Choose a compatible upstream step.";
        int other=source["rule"].toInt();
        auto values=words(row[field]);
        auto moving=values.takeAt(token);
        row[field]=values.join(' ');
        rules[r]=row;
        auto target=rules.at(other).toArray();
        auto steps=words(target[field]);
        int after=source["field"]==field?source["token"].toInt()+1:0;
        if(other==r && after>token)--after;
        steps.insert(after,moving);
        target[field]=steps.join(' ');
        rules[other]=target;
        spot["rules"]=rules;
        spots[s]=spot;
        room["spots"]=spots;
        resetLayout(room,s);
        auto issue=validateRoom(room);
        return issue.isEmpty()?checkExits(room,rooms):issue;
    }
    if(erase && field==0)return dialogue::removeAction(room,s,r);
    if(add || (erase && field!=3))resetLayout(room,s);
    auto name=args["op"].toString(node["op"].toString());
    auto value=args["value"].toString(node["value"].toString());
    if(!erase && args.contains("cue")) {
        if(name!="motion" || args.contains("value"))return "Supply a cue only for Character motion.";
        value=cueText(args["cue"].toObject());
    }
    const Operation *type=nullptr;
    for(auto &op:catalog) if(name==op.op) type=&op;
    if(!type || (!add && type->field!=field) || (add && type->field!=1 && type->field!=2))
        return "Choose a compatible adventure operation.";
    field=type->field;
    if(name=="end")value.clear();
    if(!erase && ((field==1 || field==2 || name=="use") && name!="end" &&
        (value.isEmpty() || value.contains(' ') || !value[0].isLetterOrNumber() || value=="end")))
        return "Choose a single flag, item or room.";
    if(!erase && name=="interact" && value.startsWith('*'))return "Choose Use item for inventory triggers.";
    QString encoded=QString::fromLatin1(type->prefix)+value;
    if(field==3 && row.size()>4 && erase) {
        auto meta=row.at(4).toObject();
        meta["pages"]=Array{};meta.remove("repeat");row[4]=meta;
    }
    if(field==0 || field==3) row[field]=erase?QString():encoded;
    else {
        auto values=words(row[field]);
        if(add) {
            // Keep the terminal destination last when another effect is added.
            int at=values.size();
            if(at && field==2 && (values.last().startsWith('@') || values.last()=="end")) --at;
            values.insert(at,encoded);
        }
        else if(erase) values.removeAt(token);
        else values[token]=encoded;
        row[field]=values.join(' ');
    }
    rules[r]=row;
    spot["rules"]=rules;
    spots[s]=spot;
    room["spots"]=spots;
    auto issue=validateRoom(room);
    return issue.isEmpty()?checkExits(room,rooms):issue;
}

void Workspace::applyNodes(Obj draft) {commit(draft);}

void Workspace::removeNode(Obj node) {
    if(node.isEmpty())return;
    if(node["field"]==0) {
        const int s=node["spot"].toInt();
        const int rule=room["spots"].toArray().at(s).toObject()["rules"].toArray().size()>1 ? node["rule"].toInt() : -1;
        selectAction(s,rule);
        removeEntry();
        return;
    }
    if(QMessageBox::question(this,"Remove step","Remove "+node["title"].toString()+" from this action?",
       QMessageBox::Yes|QMessageBox::Cancel,QMessageBox::Cancel)!=QMessageBox::Yes)return;
    Obj draft=room;
    auto issue=changeNode(draft,destinations,"graph.remove",node);
    if(issue.isEmpty())commit(draft);
    else QMessageBox::warning(this,"Node Editor",issue);
}

void Workspace::nodeDialog(Obj node,bool add,QString operation) {
    if((!add && node["op"]=="say") || operation=="reply" || operation=="dialogue") {
        editDialogue(node["spot"].toInt(),node["rule"].toInt(),operation=="reply");return;
    }
    QString issue;
    auto rooms=roomList(manifest,issue);
    auto &dialog=*new ToolForm(this);
    auto error=new QLabel;
    error->setWordWrap(true);
    error->setTextFormat(Qt::PlainText);
    auto valid=[this,base=room,error]{
        if(base==room)return true;
        error->setText("Room changed. Reopen the step before applying.");
        return false;
    };
    dialog.setWindowTitle(add?"Add step":"Edit "+node["title"].toString());
    auto form=new QFormLayout(&dialog);
    auto kind=new QComboBox;
    for(auto op:catalog) if(add ? op.field==1 || op.field==2 : op.field==node["field"].toInt())
        kind->addItem(op.title,op.op);
    if(add && !operation.isEmpty())kind->setCurrentIndex(kind->findData(operation));
    if(!add) kind->setCurrentIndex(kind->findData(node["op"].toString()));
    form->addRow("Operation",kind);
    auto tip=new QLabel("To create a bag item, edit a prop and set Inventory item. Other typed names create flags.");
    tip->setWordWrap(true);
    form->addRow(tip);
    auto value=new QComboBox;
    value->setEditable(true);
    auto text=new QPlainTextEdit;
    form->addRow("Value",value);
    form->addRow("Pages",text);
    auto cue=new CueFields(room,node,illustrated(manifest,room));
    form->addRow(cue);
    const auto items=projectItems(room,rooms);
    const bool blank=!illustrated(manifest,room);
    auto update=[=]{
        auto op=kind->currentData().toString();
        auto original=!add && node["op"]==op ? node["value"].toString() : QString();
        // Inverting a requirement should keep its exact flag or item.
        if((op=="has" || op=="missing") && value->currentIndex()>=0 &&
           value->currentText()==value->itemText(value->currentIndex()))
            original=value->currentData().toString();
        form->setRowVisible(cue,op=="motion");
        tip->setVisible(blank && op!="motion" && op!="say" && op!="interact" && op!="go" && op!="end");
        form->setRowVisible(value,op!="motion" && op!="say" && op!="end");
        form->setRowVisible(text,op=="say");
        text->setPlainText(QString(original).replace('|','\n'));
        value->clear();
        value->setEditable(op=="interact" || op=="has" || op=="missing" || op=="give" || op=="take");
        if(op=="go") {
            for(auto raw:rooms) {
                auto info=raw.toObject();
                value->addItem(info["name"].toString()+"  ·  "+info["path"].toString(),QString::number(info["id"].toInt()));
            }
            value->setCurrentIndex(value->findData(original));
        } else {
            if(op!="interact") {
                auto words=blank?items:flagNames();
                for(auto raw:king::graph(room,rooms)["nodes"].toArray()) {
                    auto name=raw.toObject()["value"].toString();
                    if(name.startsWith("flag_") && !words.contains(name))words.append(name);
                }
                for(auto word:words) {
                    if(word.isEmpty() || word.startsWith('@') || word=="end")continue;
                    bool item=word[0].isUpper();
                    if(op=="use" && !item)continue;
                    auto label=word.startsWith("flag_")?word.mid(5):word;
                    value->addItem((item?"Item · ":"Flag · ")+label.replace('_',' '),word);
                }
                value->setCurrentIndex(value->findData(original));
            }
            if(value->isEditable()) {
                if(op=="interact")value->setEditText(original);
                value->lineEdit()->setPlaceholderText(op=="interact"?"Action name":"Choose an item or flag, or type a new flag name");
            }
        }
    };
    connect(kind,&QComboBox::currentIndexChanged,&dialog,update);
    update();
    auto buttons=new QDialogButtonBox(QDialogButtonBox::Apply|QDialogButtonBox::Cancel);
    if(!add && node["field"]!=0) {
        auto remove=buttons->addButton("Remove step…",QDialogButtonBox::DestructiveRole);
        connect(remove,&QPushButton::clicked,&dialog,[=,&dialog]{
        if(!valid())return;
            if(QMessageBox::question(&dialog,"Remove step","Remove this step from the action?",
                QMessageBox::Yes|QMessageBox::Cancel,QMessageBox::Cancel)!=QMessageBox::Yes)return;
            auto draft=room;
            auto err=changeNode(draft,rooms,"graph.remove",node);
            if(err.isEmpty())err=apply(draft);
            if(err.isEmpty())dialog.accept();
            else error->setText(err);
        });
    }
    form->addRow(error);
    form->addRow(buttons);
    connect(buttons,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);
    connect(buttons->button(QDialogButtonBox::Apply),&QPushButton::clicked,&dialog,[=,&dialog]{
        if(!valid())return;
        auto op=kind->currentData().toString();
        auto v=op=="say"?text->toPlainText().replace('\n','|'):op=="go"?value->currentData().toString():value->currentText();
        if(op=="motion")v=cue->value();
        else if(op!="say" && op!="go" && op!="interact" && op!="end") {
            if(value->currentIndex()>=0 && value->currentText()==value->itemText(value->currentIndex()))v=value->currentData().toString();
            else if(!v.isEmpty() && !v.startsWith("flag_")) {
                v=v.simplified().replace(' ','_');
                if(value->findData(v)<0 && !items.contains(v))v="flag_"+v;
            }
        }
        auto draft=room;
        auto err=changeNode(draft,rooms,add?"graph.add_step":"graph.update_node",
            {{"index",node["index"]},{"op",op},{"value",v}});
        if(err.isEmpty()) err=apply(draft);
        if(err.isEmpty()) dialog.accept();
        else error->setText(err);
    });
    dialog.resize(460,dialog.sizeHint().height());
    dialog.present();
}
} // namespace king
