#pragma once
#include <QJsonArray>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSet>

namespace king {
inline bool itemToken(const QString &name) {
    return name.contains(QRegularExpression("^[A-Z][A-Za-z0-9_]{0,27}$"));
}
inline QStringList inventoryOf(const QJsonObject &room) {
    QStringList items;
    for(auto raw:room["props"].toArray()) {
        auto item=raw.toArray().at(3).toObject()["item"].toString();
        if(!item.isEmpty())items.append(item);
    }
    return items;
}
inline QStringList inventoryUses(const QJsonObject &room) {
    QStringList uses;
    for(auto raw:room["spots"].toArray())
        for(auto rule:raw.toObject()["rules"].toArray()) {
            auto row=rule.toArray();
            auto action=row.at(0).toString();
            const auto dialogue=row.at(4).toObject();
            for(auto key:{"pair","result"})if(dialogue.contains(key))uses.append(dialogue[key].toString());
            if(action.startsWith('*'))uses.append(action.mid(1));
            for(int i:{1,2})for(auto word:row.at(i).toString().split(' ',Qt::SkipEmptyParts)) {
                if(word.startsWith('!') || word.startsWith('-'))word.remove(0,1);
                if(itemToken(word))uses.append(word);
            }
        }
    uses.removeDuplicates();
    return uses;
}
inline QStringList projectItems(const QJsonObject &active,const QJsonArray &rooms) {
    auto items=inventoryOf(active);
    for(auto raw:rooms) {
        auto info=raw.toObject();
        if(info["id"]!=active["id"])
            for(auto item:info["items"].toArray())items.append(item.toString());
    }
    items.removeDuplicates();
    return items;
}
}
