#include "sprite_studio.hpp"
#include "sprite_panel.hpp"
#include "king_workspace.hpp"
#include "king.hpp"
#include "item_shortcuts.hpp"
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QListWidget>
#include <QLabel>
#include <QGridLayout>
#include <QMessageBox>
#include <QPushButton>
#include <QTreeWidget>
#include <QComboBox>
#include <QUuid>
#include <QVBoxLayout>

namespace sprites {
namespace {
struct Shared {
    Obj doc;
    int owner=-1;
    QString room;
    QStringList uses;
};
using Catalog=QMap<QString,Shared>;
QString collect(const QString &manifest,const Obj &active,Catalog &catalog) {
    QString issue;
    auto rooms=king::roomList(manifest,issue);
    if(!issue.isEmpty())return issue;
    struct Reference { QString id, label, source, animation; };
    QList<Reference> references;
    for(auto raw:rooms) {
        auto entry=raw.toObject();
        Obj room=active;
        if(entry["id"]!=active["id"]) {
            QFile file(QFileInfo(manifest).absoluteDir().filePath(entry["path"].toString()));
            if(!file.open(QIODevice::ReadOnly))return "Cannot inspect sprite references.";
            room=QJsonDocument::fromJson(file.readAll()).object()["adventure"].toObject();
        }
        if(room.contains("spriteLibrary") && !room["spriteLibrary"].isObject())return "Invalid shared sprite library.";
        auto assets=room.value("spriteLibrary").toObject();
        for(auto it=assets.begin();it!=assets.end();++it) {
            if(QUuid(it.key()).isNull() || catalog.contains(it.key()) || !it.value().isObject())
                return "Invalid or duplicate shared sprite ID.";
            catalog[it.key()]={it.value().toObject(),room["id"].toInt(),room["name"].toString(),{}};
        }
        auto clips=room.value("clips").toObject();
        for(auto it=clips.begin();it!=clips.end();++it) {
            auto clip=it.value().toObject();
            if(!clip.contains("shared"))continue;
            if(clip.size()!=1 || !it.key().startsWith("props:"))return "Only prop placements can link a shared sprite.";
            int index=it.key().section(':',1).toInt();
            if(index<0 || it.key()!="props:"+QString::number(index))return "Invalid linked prop index.";
            references.append(Reference{clip["shared"].toString(),room["name"].toString()+" · "+it.key(),
                room["props"].toArray().at(index).toArray().at(0).toString(),
                room["props"].toArray().at(index).toArray().at(3).toObject()["clip"].toString()});
        }
    }
    QMap<QString,QString> paths;
    for(const auto &ref:std::as_const(references)) {
        auto item=catalog.find(ref.id);
        if(item==catalog.end())return "Missing shared sprite used by "+ref.label+". Detach its placements first.";
        if(!paths.contains(ref.id)) {
            Sequence seq;
            auto error=seq.restore(item->doc);
            if(!error.isEmpty())return error;
            Obj placement;
            error=place(placement,seq,{0,0});
            if(!error.isEmpty())return error;
            paths[ref.id]=placement["props"].toArray().first().toArray().first().toString();
        }
        if(paths.value(ref.id)!=ref.source)return "Shared sprite size or name changed at "+ref.label+". Detach its placement first.";
        auto marks=item->doc.value("marks").toArray();
        if(!ref.animation.isEmpty() && std::none_of(marks.cbegin(),marks.cend(),[&](QJsonValue v){
            return v.toObject()["clip"]==ref.animation;
        }))return "Change the clip on "+ref.label+" before removing "+ref.animation+".";
        item->uses.append(ref.label);
    }
    return {};
}
QString asPlacement(const Obj &doc,Obj &placement) {
    Sequence seq;
    auto error=seq.restore(doc);
    if(!error.isEmpty())return error;
    return place(placement,seq,{0,0});
}
}
QString resolveLinks(const QString &manifest,Obj &room,const Obj &active) {
    Catalog entries;
    auto clips=room.value("clips").toObject();
    const auto props=room["props"].toArray();
    for(auto key:clips.keys()) {
        auto clip=clips[key].toObject();
        if(!clip.contains("shared"))continue;
        if(entries.isEmpty()) {
            auto error=collect(manifest,active.isEmpty()?room:active,entries);
            if(!error.isEmpty())return error;
        }
        Obj placement;
        auto issue=asPlacement(entries.value(clip["shared"].toString()).doc,placement);
        if(!issue.isEmpty())return issue;
        int n=key.section(':',1).toInt();
        if(key!="props:"+QString::number(n) ||
           props.at(n).toArray().at(0)!=placement["props"].toArray().first().toArray().at(0))
            return "Shared sprite size or name changed. Detach placements before replacing the source.";
        clips[key]=placement["clips"].toObject()["props:0"];
    }
    if(!clips.isEmpty())room["clips"]=clips;
    return {};
}
QString validateLinks(const QString &manifest,const Obj &room) {
    Catalog catalog;
    auto issue=collect(manifest,room,catalog);
    if(!issue.isEmpty())return issue;
    for(const auto &item:std::as_const(catalog))if(item.owner==room["id"].toInt()) {
        Obj placement;
        issue=asPlacement(item.doc,placement);
        if(!issue.isEmpty())return issue;
    }
    return {};
}

QString sharedCommand(const QString &manifest,Obj &room,const Obj &args,Obj &result,const Library &library) {
    Catalog catalog;
    auto issue=collect(manifest,room,catalog);
    if(!issue.isEmpty())return issue;
    QString id=args["clip"].toString(),op=args["action"].toString();
    const int owner=room["id"].toInt();
    auto assets=room.value("spriteLibrary").toObject(),clips=room.value("clips").toObject();
    int slot=args["index"].toInt(-1);
    QString key="props:"+QString::number(slot);
    const bool read=args["operation"]=="sprite";
    if(read && !args.contains("clip")) {
        Array rows;
        for(auto it=catalog.begin();it!=catalog.end();++it)rows.append(Obj{
            {"clip",it.key()},{"name",it->doc["name"]},{"room",it->room},{"owner",it->owner},
            {"editable",it->owner==owner},{"uses",Array::fromStringList(it->uses)}});
        result["sprites"]=rows;
        return {};
    }
    if(op=="detach" && !read) {
        id=clips[key].toObject()["shared"].toString();
        if(!catalog.contains(id))return "Select a linked placement.";
        Obj local;
        issue=asPlacement(catalog[id].doc,local);
        if(!issue.isEmpty())return issue;
        clips[key]=local["clips"].toObject()["props:0"];
        room["clips"]=clips;
        result={{"index",slot},{"detached",id}};
        return {};
    }
    Sequence seq;
    if(!read && op=="publish") {
        if(!args["source"].isObject() || !id.isEmpty())return "Supply a new shared sprite source.";
        issue=create(seq,args["source"].toObject(),library);
        id=QUuid::createUuid().toString(QUuid::WithoutBraces);
    } else {
        if(!catalog.contains(id))return "Choose an existing shared sprite.";
        const auto &entry=catalog[id];
        result={{"uses",Array::fromStringList(entry.uses)},{"owner",entry.owner},{"room",entry.room}};
        if(!read && op!="placeShared" && entry.owner!=owner)return "Edit the source in "+entry.room+".";
        if(!read && op=="removeShared") {
            if(!entry.uses.isEmpty())return "Detach or remove these placements first: "+entry.uses.join(", ");
            assets.remove(id);
            if(assets.isEmpty())room.remove("spriteLibrary");else room["spriteLibrary"]=assets;
            result["removed"]=id;
            return {};
        }
        issue=seq.restore(entry.doc);
    }
    if(!issue.isEmpty())return issue;
    int frame=args.value("frame").toInt(args.contains("frame")?-1:0);
    if(frame<0 || frame>=seq.frames.size())return "Choose an existing frame.";
    if(!read && op=="placeShared") {
        slot=room["props"].toArray().size();
        issue=place(room,seq,{args.value("x").toInt(args.contains("x")?-1:160),args.value("y").toInt(args.contains("y")?-1:180)});
        if(!issue.isEmpty())return issue;
        clips["props:"+QString::number(slot)]=Obj{{"shared",id}};
        room["clips"]=clips;
        result["index"]=slot;
    } else if(!read) {
        if(op!="publish" && op!="editShared")return "Choose publish, editShared, placeShared, detach or removeShared.";
        if(op=="editShared" && args.contains("source")) {
            Sequence next;
            issue=create(next,args["source"].toObject(),library);
            if(!issue.isEmpty())return issue;
            if(seq.frames.first().size()!=next.frames.first().size() || seq.title!=next.title)
                return "Keep the shared sprite name and size.";
            seq=next;frame=0;
        }
        issue=seq.edits(frame,args["edits"].toArray());
        if(!issue.isEmpty())return issue;
        Obj check;
        issue=place(check,seq,{0,0});
        if(!issue.isEmpty())return issue;
        assets[id]=seq.document();
        room["spriteLibrary"]=assets;
    }
    const auto description=seq.inspect(frame,true);
    for(auto it=description.begin();it!=description.end();++it)result[it.key()]=it.value();
    result["clip"]=id;
    return {};
}
}

void king::Workspace::sharedSprites(int initial) {
    using namespace sprites;
    const int placement=section->currentIndex()==3?tree->indexOfTopLevelItem(tree->currentItem()):-1;
    const auto link=room.value("clips").toObject()["props:"+QString::number(placement)].toObject()["shared"].toString();
    const auto key="library:"+link+":"+QString::number(placement);
    auto openFrame=[initial,link](SpritePage *page){
        if(initial<0 || link.isEmpty())return;
        auto *list=page->findChild<QListWidget*>();
        auto *edit=page->findChild<QPushButton*>("EditLinked");
        if(!edit || !list)return;
        for(int i=0;i<list->count();++i)if(list->item(i)->data(Qt::UserRole).toJsonObject()["clip"]==link) {
            list->setCurrentRow(i);
            edit->setProperty("initial",initial);edit->click();edit->setProperty("initial",0);
            return;
        }
    };
    if(SpritePage::resume(this,key)){
        auto *shelf=spriteShelf(this);
        if(auto *page=dynamic_cast<SpritePage*>(shelf->form(shelf->currentIndex())))openFrame(page);
        return;
    }
    auto &d=*new SpritePage(this);
    d.setWindowTitle("Shared sprites");
    auto &layout=*new QVBoxLayout(&d);
    auto &intro=d.control<QLabel>("Shared edits affect every linked placement. Save the owner room before switching rooms.");
    intro.setWordWrap(true);layout.addWidget(&intro);
    auto &list=d.control<QListWidget>();list.setAccessibleName("Shared sprites");layout.addWidget(&list);
    auto &detail=d.control<QLabel>();detail.setWordWrap(true);layout.addWidget(&detail);
    auto &add=d.control<QPushButton>("New shared sprite…"),&use=d.control<QPushButton>("Place linked copy");
    auto &edit=d.control<QPushButton>("Edit shared sprite…"),&remove=d.control<QPushButton>("Remove shared sprite…");
    auto &detach=d.control<QPushButton>("Detach selected placement"),&close=d.control<QPushButton>("Close");
    auto &controls=*new QGridLayout;layout.addLayout(&controls);
    int n=0;
    for(auto *b:{&add,&remove,&use,&edit,&detach,&close}) {
        controls.addWidget(b,n/2,n%2);++n;b->setAutoDefault(false);
    }
    const Library models=spriteModels?*spriteModels:Library{};
    auto current=[&list]{return list.currentItem()?list.currentItem()->data(Qt::UserRole).toJsonObject():Obj{};};
    auto update=[current,&use,&edit,&remove,&detail]{
        auto item=current();
        bool local=item.value("editable").toBool();
        use.setEnabled(!item.isEmpty());edit.setEnabled(local);
        remove.setEnabled(local && item["uses"].toArray().isEmpty());
        QStringList names;
        for(auto raw:item.value("uses").toArray())names<<raw.toString();
        detail.setText(item.isEmpty()?"Create a sprite, then place a linked copy.":QString("Owner · %1    Placements · %2\n%3")
            .arg(item["room"].toString()).arg(names.size()).arg(!local?"Open the owner room to edit or remove.":names.isEmpty()?"":names.join(", ")+". Detach before removing."));
    };
    auto reload=[this,models,&list,&detail,update](QString selected={}){
        list.clear();
        Obj result,draft=room;
        auto problem=sharedCommand(manifest,draft,{{"operation","sprite"}},result,models);
        if(!problem.isEmpty()){detail.setText(problem);return;}
        for(auto raw:result["sprites"].toArray()) {
            auto row=raw.toObject();
            auto *item=new QListWidgetItem(row["name"].toString()+"   ·   "+row["room"].toString()+"   ·   "+row["clip"].toString().left(8),&list);
            item->setData(Qt::UserRole,row);
            if(row["clip"]==selected)list.setCurrentItem(item);
        }
        if(!list.currentItem())list.setCurrentRow(0);
        update();
    };
    auto run=[this,models,reload,page=QPointer<QWidget>(&d)](Obj request){
        Obj result,draft=room;
        auto issue=sharedCommand(manifest,draft,request,result,models);
        if(issue.isEmpty())issue=apply(draft);
        if(issue.isEmpty() && page)reload(result["clip"].toString());
        return issue;
    };
    auto report=[&detail](QString issue){if(!issue.isEmpty())detail.setText(issue);};
    detach.setEnabled(!link.isEmpty());
    connect(&list,&QListWidget::currentRowChanged,&d,update);
    connect(&add,&QPushButton::clicked,&d,[this,models,run]{
        sprites::start(this,models,[run](const Sequence &seq){
            return run({{"action","publish"},{"source",Obj{{"document",seq.document()}}}});
        });
    });
    connect(&use,&QPushButton::clicked,&d,[this,current,run,report,&d]{
        int index=room["props"].toArray().size();
        auto issue=run({{"action","placeShared"},{"clip",current()["clip"]}});
        if(!issue.isEmpty()){report(issue);return;}
        section->setCurrentIndex(3);tool("Select");tree->setCurrentItem(tree->topLevelItem(index));d.accept();
    });
    edit.setObjectName("EditLinked");
    connect(&edit,&QPushButton::clicked,&d,[this,current,report,models,run,&edit]{
        auto id=current().value("clip");
        Obj draft=room,result;
        auto issue=sharedCommand(manifest,draft,{{"operation","sprite"},{"clip",id}},result,models);
        Sequence seq;
        if(issue.isEmpty())issue=seq.restore(result["document"].toObject());
        if(!issue.isEmpty()){report(issue);return;}
        sprites::edit(this,seq,[this,id,result,run,models](const Sequence &next){
            Obj check=room,live;
            auto error=sharedCommand(manifest,check,{{"operation","sprite"},{"clip",id}},live,models);
            if(!error.isEmpty())return error;
            if(live["document"]!=result["document"])return QString("Source changed. Reopen this sprite before applying.");
            QStringList uses;
            for(auto raw:live["uses"].toArray())uses<<raw.toString();
            if(!uses.isEmpty() && QMessageBox::question(this,"Update all placements",
                uses.join(", ")+"\nApply these changes to every linked placement?",QMessageBox::Yes|QMessageBox::Cancel,QMessageBox::Cancel)!=QMessageBox::Yes)
                return QString("Shared edits have not been applied.");
            return run({{"action","editShared"},{"clip",id},{"source",Obj{{"document",next.document()}}}});
        },edit.property("initial").toInt(),id.toString());
    });
    connect(&remove,&QPushButton::clicked,&d,[current,report,run,&d]{
        auto item=current();
        if(QMessageBox::question(&d,"Remove shared sprite","Remove "+item["name"].toString()+" from this project?",
            QMessageBox::Yes|QMessageBox::Cancel,QMessageBox::Cancel)==QMessageBox::Yes)
            report(run({{"action","removeShared"},{"clip",item["clip"]}}));
    });
    connect(&detach,&QPushButton::clicked,&d,[this,placement,original=room,run,report,&d]{
        if(room!=original){report("Room changed. Reselect the placement and reopen Shared sprites.");return;}
        if(QMessageBox::question(&d,"Detach sprite","Keep a local copy of this placement and stop following shared changes?",
            QMessageBox::Yes|QMessageBox::Cancel,QMessageBox::Cancel)==QMessageBox::Yes) {
            auto issue=run({{"action","detach"},{"index",placement}});
            if(issue.isEmpty())d.accept();else report(issue);
        }
    });
    itemShortcuts(&list,[&edit,&use,&remove](auto menu,auto *){
        for(auto *b:{&edit,&use,&remove})menu(b->text(),[b]{b->click();})->setEnabled(b->isEnabled());
    });
    connect(&list,&QListWidget::itemActivated,&edit,&QPushButton::click);
    connect(&close,&QPushButton::clicked,&d,&QDialog::reject);
    d.visibility=[current,link,reload](bool visible){
        if(visible)reload(current().value("clip").toString(link));
    };
    d.resize(510,410);d.openTab(key);openFrame(&d);
}
