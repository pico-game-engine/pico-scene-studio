#pragma once
#include "tile_game.hpp"
#include <QJsonObject>
#include <QRegularExpression>
#include <QStringList>

// The graph, Properties and MCP use the same seven fields. A zero interval
// requests one volley, so a boss can schedule a shot between other attacks.
namespace tile_projectile {
inline const QStringList keys{"actor","pattern","speed","damage","intervalMs","warningMs","sprite"};
inline const QStringList patterns{"single","burst","spread"};
inline const QString defaults="Shooter,single,5,10,2500,650,0";
inline QJsonObject fields(const QString &value) {
    const auto parts=value.split(',');
    QJsonObject result;
    for(int i=0;i<keys.size();++i)
        result[keys[i]]=i<2 ? QJsonValue(parts.value(i)) : QJsonValue(parts.value(i).toInt());
    return result;
}
inline QString validate(const QString &value) {
    const auto v=value.split(',');
    static const QRegularExpression actor(R"(^[A-Za-z_][A-Za-z0-9_]{0,19}$)");
    if(v.size()!=7 || !actor.match(v[0]).hasMatch() || !patterns.contains(v[1]))
        return "Choose a firing actor and single, burst or spread.";
    auto in=[&](int i,int low,int high){
        const int n=v[i].toInt();
        return QString::number(n)==v[i] && n>=low && n<=high;
    };
    if(!in(2,1,16) || !in(3,1,100) || (!in(4,300,60000) && v[4]!="0") ||
       !in(5,100,5000) || !in(6,0,TileGame::maxTiles))
        return "Use speed 1–16, damage 1–100, interval 0 or 300–60000 ms, warning 100–5000 ms and sprite 0–255.";
    return {};
}
inline QString patch(QString &value,const QJsonValue &change) {
    if(!change.isObject() || change.toObject().isEmpty())return "Supply projectile fields.";
    auto parts=(value.isEmpty()?defaults:value).split(',');
    if(parts.size()!=keys.size())return "Invalid projectile settings.";
    const auto obj=change.toObject();
    for(auto it=obj.begin();it!=obj.end();++it) {
        const int i=keys.indexOf(it.key());
        if(i<0 || (i<2 ? !it.value().isString() : !it.value().isDouble() || it.value().toInt(-1)<0))
            return "Invalid projectile field: "+it.key();
        parts[i]=i<2 ? it.value().toString() : QString::number(it.value().toInt());
    }
    value=parts.join(',');
    return validate(value);
}
}
