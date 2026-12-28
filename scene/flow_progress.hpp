#pragma once
#include "project.hpp"
#include "adventure_items.hpp"
#include <QRegularExpression>
#include <QCryptographicHash>
#include <QJsonDocument>

namespace flow {
// Source names are taken from the actual level, including unsaved edits.
// The inspector and flow.inspect expose the same exact, case-sensitive IDs.
inline QJsonObject describe(const Scene &scene) {
    QStringList doors,entries;
    auto add=[&](QString kind,QString value) {
        static const QRegularExpression id("^[A-Za-z_][A-Za-z0-9_]{0,19}$");
        if(kind=="item" ? value.isEmpty() || value.size()>28 || value.contains(',') || value.contains(':')
                        : !id.match(value).hasMatch())return;
        entries.append(kind+":"+value);
    };
    for(const auto &obj:scene.objects) {
        if(!obj.event.destination.isEmpty())doors.append(obj.event.destination);
        add("item",obj.event.give);
        add("item",obj.event.required);
    }
    const auto &room=scene.adventure;
    for(const auto &name:king::inventoryOf(room)+king::inventoryUses(room))add("item",name);
    for(auto raw:room["spots"].toArray())for(auto rule:raw.toObject()["rules"].toArray()) {
        for(int i:{1,2})for(auto word:rule.toArray().at(i).toString().split(' ',Qt::SkipEmptyParts)) {
            if(word.startsWith('-') || word.startsWith('!'))word.remove(0,1);
            if(word!="end" && !king::itemToken(word))add("flag",word);
        }
    }
    for(auto raw:scene.tiles?scene.tiles->rules:scene.rules) {
        auto row=raw.toArray();
        for(int i=1;i+1<row.size();i+=2) {
            const auto op=row.at(i).toString(),v=row.at(i+1).toString();
            const auto key=v.section('=',0,0);
            if(op=="give" || op=="take" || op=="has" || op=="lacks")add("item",v);
            if(op=="grant" || op=="consume" || op=="count")add("item",key);
            if(op=="flag" || op=="setFlag" || op=="clearFlag")add("flag",v);
            if(op=="quest" || op=="stage" || op=="trackQuest")add("quest",key.section('|',0,0));
            if(op=="set" || op=="add" || op=="equals" || op=="atleast" || op=="below")add("counter",key);
        }
    }
    entries.removeDuplicates();entries.sort();
    return {{"engine",scene.tiles?"tiles":room.isEmpty()?"room":"adventure"},
            {"doors",QJsonArray::fromStringList(doors)},{"progress",QJsonArray::fromStringList(entries)}};
}

// This slot restarts a level at its entrance. It never contains actor indices,
// rule stacks, asset offsets or pointers into the previous level's renderer.
inline QByteArray progressId(const PlayWorld &world) {
    auto graph=world.flow;
    for(auto i=graph.begin();i!=graph.end();++i) {
        auto n=i.value().toObject();
        for(auto key:{"x","y","art","title","clip"})n.remove(key);
        i.value()=n;
    }
    QJsonArray schema{"flow-entry-1",graph};
    for(auto i=world.rooms.cbegin();i!=world.rooms.cend();++i) {
        if(i->tiles)schema.append(QJsonArray{i.key(),"tiles",i->tiles->saveSchema()});
        else if(!i->adventure.isEmpty())schema.append(QJsonArray{i.key(),"adventure",
            i->adventure["id"],i->adventure["spots"],i->adventure["props"]});
        else {
            QJsonArray events;
            for(const auto &obj:i->objects)if(!obj.event.trigger.isEmpty())events.append(obj.event.json());
            schema.append(QJsonArray{i.key(),"room",i->rules,events});
        }
    }
    return QCryptographicHash::hash(QJsonDocument(schema).toJson(QJsonDocument::Compact),QCryptographicHash::Sha256).toHex();
}
}
