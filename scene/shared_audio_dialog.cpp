#include "shared_audio.hpp"
#include "audio_studio.hpp"
#include "item_shortcuts.hpp"
#include <QComboBox>
#include <QDialog>
#include <QHeaderView>
#include "draft_input.hpp"
#include <QJsonArray>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QTreeWidget>
#include <QVBoxLayout>

namespace project_assets {
void sharedAudioDialog(QWidget *parent,ClipCommand command,QString initialRoom,QString initialNode,QString initialClip,
                       QString draft,bool fx,QJsonObject source) {
    using Object=QJsonObject;
    if(ToolForm::resume(parent,"SharedAudio"))return;
    auto &d=*new ToolForm(parent);
    auto &room=d.keep<QString>(initialRoom);
    auto &nodeId=d.keep<QString>(initialNode);
    auto &clipId=d.keep<QString>(initialClip);
    d.setWindowTitle("Shared clips");
    d.setObjectName("SharedAudio");
    d.resize(830,610);
    auto *layout=new QVBoxLayout(&d);
    auto *family=new QComboBox;
    family->setAccessibleName("Clip type");
    family->addItem("Music","music");
    family->addItem("Sound FX","fx");
    family->setCurrentIndex(fx);
    layout->addWidget(family);
    auto tree=[&](QString name,QStringList labels) {
        auto *view=new QTreeWidget;
        view->setObjectName(name);
        view->setAccessibleName(name);
        view->setRootIsDecorated(false);
        view->setHeaderLabels(labels);
        view->header()->setStretchLastSection(false);
        view->header()->setSectionResizeMode(QHeaderView::ResizeToContents);
        view->header()->setSectionResizeMode(0,QHeaderView::Stretch);
        layout->addWidget(view,1);
        return view;
    };
    auto *clips=tree("SharedClipsList",{"Shared clip","Uses","Tone bytes","Source","Clip ID"});
    auto buttons=[&] {
        auto *row=new QHBoxLayout;
        layout->addLayout(row);
        return row;
    };
    auto button=[&](QHBoxLayout *row,QString text,QString tip) {
        auto *b=new QPushButton(text);
        row->addWidget(b);
        b->setAutoDefault(false);
        b->setToolTip(tip);
        return b;
    };
    auto *row=buttons();
    auto *play=button(row,"Preview","Listen to the saved game tones.");
    auto *edit=button(row,"Edit in Audio Studio","Open a draft. Return here to update all linked uses.");
    auto *name=new QLineEdit;
    name->setAccessibleName("Shared clip name");
    name->setPlaceholderText("Shared clip name");
    row->addWidget(name,1);
    auto *rename=button(row,"Rename","Keep the same clip ID and update its linked nodes.");
    auto *duplicate=button(row,"Duplicate","Create another ID with its own future edits.");
    auto *remove=button(row,"Remove unused","Make all uses unique before removing a shared clip.");
    row=buttons();
    auto *draftLabel=new QLabel("Draft · "+draft.section('|',0,0).left(32));
    draftLabel->setTextFormat(Qt::PlainText);
    row->addWidget(draftLabel,1);
    auto *create=button(row,"New from draft","Save an independent shared clip without linking any nodes.");
    auto *update=button(row,"Update from draft","Replace the selected clip and all its linked uses.");
    auto *info=new QLabel;
    info->setWordWrap(true);
    info->setTextFormat(Qt::PlainText);
    layout->addWidget(info);
    auto *nodes=tree("SharedClipUses",{"Saved room","Node","Current sound","Link"});
    row=buttons();
    auto *locate=button(row,"Go to node","Open the selected room and focus this node in Construction Kit.");
    auto *share=button(row,"Share node","Create a shared clip from this independent node and link it.");
    auto *link=button(row,"Link","Use the selected shared clip on this node.");
    auto *unique=button(row,"Make unique","Keep the current tones on this node and unlink it.");
    row=buttons();
    auto *undo=button(row,"Undo clip change","Restore the last shared clip change if the files are unchanged.");
    row->addStretch();
    auto *close=button(row,"Close","Return to the editor.");
    QObject::connect(close,&QPushButton::clicked,&d,&QDialog::reject);
    auto selected=[](QTreeWidget *view) {
        const auto *item=view->currentItem();
        return item?item->data(0,Qt::UserRole).toJsonObject():Object{};
    };
    QObject::connect(clips,&QTreeWidget::currentItemChanged,&d,[=]{
        name->setText(selected(clips)["name"].toString());
    });
    auto state=[=] {
        const auto c=selected(clips),n=selected(nodes);
        const bool ok=!c.isEmpty() && !c.contains("issue");
        const bool saved=n.contains("index"),independent=n.value("clipId").toString().isEmpty();
        const bool ready=saved && !n.value("localShared").toBool();
        const bool matching=family->currentIndex()==int(fx) && audio_studio::audible(draft);
        for(auto *b:{play,edit,rename,duplicate})b->setEnabled(ok);
        create->setEnabled(matching);
        update->setEnabled(matching && ok && draft!=c["clip"]);
        remove->setEnabled(!c.isEmpty() && c["uses"].toArray().isEmpty());
        locate->setEnabled(saved);
        unique->setEnabled(saved && !independent);
        share->setEnabled(ready && independent);
        link->setEnabled(ready && ok && n["clipId"]!=c["clipId"]);
        for(int i=0;i<nodes->topLevelItemCount();++i) {
            auto *item=nodes->topLevelItem(i);
            const auto use=item->data(0,Qt::UserRole).toJsonObject();
            const auto id=use["clipId"].toString();
            item->setText(3,use.contains("issue")?"Missing":use["localShared"].toBool()?"Shared input":
                id.isEmpty()?"Independent":id==c["clipId"]?"✓ Selected clip":id.left(8));
        }
    };
    auto refresh=[=,&room,&nodeId,&clipId] {
        Object data;
        auto issue=command({},data);
        if(!issue.isEmpty()) {info->setText(issue);return false;}
        clips->clear();
        nodes->clear();
        undo->setEnabled(data["canUndo"].toBool());
        const auto kind=family->currentData().toString();
        for(auto v:data["clips"].toArray()) {
            const auto c=v.toObject();
            if(c["family"]!=kind)continue;
            const auto id=c["clipId"].toString();
            auto *item=new QTreeWidgetItem(clips,{c["name"].toString("Missing clip"),QString::number(c["uses"].toArray().size()),
                QString::number(c["bytes"].toInt()),c["editable"].toBool()?"MIDI":"Tones",id.left(8)});
            item->setData(0,Qt::UserRole,c);
            item->setToolTip(0,c["issue"].toString(id));
            if(id==clipId || (clipId.isEmpty() && !clips->currentItem() && c["clip"]==draft))clips->setCurrentItem(item);
        }
        for(auto v:data["nodes"].toArray()) {
            const auto n=v.toObject();
            if(n.contains("family") && n["family"]!=kind)continue;
            auto *item=new QTreeWidgetItem(nodes,{n["room"].toString(),n.contains("index")?
                QString("%1 · %2").arg(n["index"].toInt()+1).arg(n["caption"].toString()):n["nodeId"].toString().left(8),
                n["clip"].toString().section('|',0,0)});
            item->setData(0,Qt::UserRole,n);
            item->setToolTip(0,n["issue"].toString(n["nodeId"].toString()));
            if(n["room"]==room && n["nodeId"]==nodeId)nodes->setCurrentItem(item);
        }
        if(!clips->currentItem())clips->setCurrentItem(clips->topLevelItem(0));
        if(!nodes->currentItem())nodes->setCurrentItem(nodes->topLevelItem(0));
        const auto issues=data["issues"].toArray();
        info->setText(issues.isEmpty()?"Saved nodes · Select a clip above and a node below to link them. Detach shared inputs in Construction Kit first.":
            issues.first().toObject()["room"].toString()+" · "+issues.first().toObject()["issue"].toString());
        state();
        return true;
    };
    refresh();
    QObject::connect(family,&QComboBox::currentIndexChanged,&d,refresh);
    for(auto *view:{nodes,clips})QObject::connect(view,&QTreeWidget::currentItemChanged,&d,state);
    auto run=[=,&d,&room,&nodeId,&clipId](QPushButton *action) {
        const auto n=selected(nodes),c=selected(clips);
        room=n["room"].toString();nodeId=n["nodeId"].toString();clipId=c["clipId"].toString();
        const bool target=action==share || action==link || action==unique || action==locate;
        Object req,result;
        if(target) {req["room"]=room;req["nodeId"]=nodeId;}
        if(action==play || action==edit || action==locate) {
            if(action!=locate)req=c;
            req["operation"]=action==play?"previewTone":action==edit?"editTone":"locate";
            auto issue=command(req,result);
            if(!issue.isEmpty())info->setText(issue);
            else if(action!=play)d.accept();
            return;
        }
        if(action==create || action==share)req["operation"]="create";
        else if(action==undo)req["operation"]="undo";
        else {
            req["clipId"]=action==unique?n["clipId"]:c["clipId"];
            req["operation"]=action==link?"link":action==unique?"unique":action==duplicate?"duplicate":
                action==remove?"remove":"update";
        }
        if(action==rename)req["name"]=name->text().trimmed();
        if(action==create || action==update) {
            req["family"]=family->currentData().toString();
            req["clip"]=draft;
            if(!source.isEmpty())req["source"]=source;
        }
        req["preview"]=true;
        auto issue=command(req,result);
        if(!issue.isEmpty()) {info->setText(issue);return;}
        QStringList details;
        for(auto f:result["files"].toArray())details<<f.toString();
        for(auto v:result["uses"].toArray()) {
            auto u=v.toObject();
            details<<QString("%1 · node %2 · %3").arg(u["room"].toString()).arg(u["index"].toInt()+1)
                .arg(u["clip"].toString().section('|',0,0));
        }
        QMessageBox review(QMessageBox::Question,action->text(),
            action->text()+"  "+result["clip"].toString().section('|',0,0)+"  "+result["clipId"].toString().left(8),
            QMessageBox::Save|QMessageBox::Cancel,&d);
        review.setTextFormat(Qt::PlainText);
        review.setInformativeText(QString("Save %1 file(s) and reload affected rooms? Reload clears scene Undo. Review files and nodes in Details.")
            .arg(result["files"].toArray().size()));
        review.setDetailedText(details.join('\n'));
        review.setDefaultButton(QMessageBox::Cancel);
        if(review.exec()!=QMessageBox::Save)return;
        req.remove("preview");
        req["confirm"]=true;
        req["digest"]=result["digest"];
        d.setProperty("reloadingScene",true);
        issue=command(req,result);
        d.setProperty("reloadingScene",false);
        if(!issue.isEmpty()){info->setText(issue);return;}
        clipId=result["clipId"].toString();
        refresh();
    };
    for(auto *b:{play,edit,rename,duplicate,remove,create,update,share,link,unique,locate,undo})
        QObject::connect(b,&QPushButton::clicked,&d,[run,b]{run(b);});
    auto menu=[](QTreeWidget *view,QList<QPushButton*> actions) {
        itemShortcuts(view,[actions](auto add,auto *) {
            for(auto *b:actions)if(b->isEnabled())add(b->text(),[b]{b->click();});
        });
    };
    menu(clips,{edit,play,rename,duplicate,update,remove});
    menu(nodes,{locate,share,link,unique});
    d.present();
    clips->setFocus();
}
}
