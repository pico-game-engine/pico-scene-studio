#pragma once
#include "cutscene.hpp"
#include "gameplay.hpp"

// Resolve only typed operands. UUIDs in messages or clip names are not references.
namespace prop_refs {
inline QList<QUuid> targets(const QString &op,const QString &value) {
    QList<QUuid> ids;
    auto add=[&](const QString &key){
        const QUuid id(key);
        if(!id.isNull() && !ids.contains(id))ids.append(id);
    };
    if(op=="cutscene") {
        for(const auto &key:cutscene::Plan(value).tracks.keys())add(key);
    } else if(op=="watch") {
        add(value.section('|',0,0));add(value.section('|',2,2));
    } else if(op=="collision" || op=="attach") {
        add(value.section('|',0,0));add(value.section('|',1,1));
    } else if(op=="contact" || interactionTrigger(op) || objectAction(op))
        add(value.section('|',0,0));
    return ids;
}
inline bool references(const QJsonArray &row,const QUuid &id) {
    const auto event=row[0].toString();
    if(targets(event.section(':',0,0),event.section(':',1)).contains(id))return true;
    for(int j=3;j+1<row.size();j+=2)
        if(targets(row[j].toString(),row[j+1].toString()).contains(id))return true;
    return false;
}
}
