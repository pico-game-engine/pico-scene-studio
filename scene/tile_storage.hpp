#pragma once
#include "room_audio.hpp"

// Keep map and collision data directly accessible. The player can seek to
// any 8x8 sprite without expanding the rest of the art bank.
inline QJsonObject writeTileData(QByteArray &records,const TileGame &game,const QMap<QString,int> &clips) {
    auto map=game.json();
    auto frame=[&](const QJsonValue &value) {
        const auto offset=records.size();
        records+="#@tile "+value.toString().toLatin1()+"\n";
        return qint64(offset);
    };
    for(auto key:{"frames","art"})if(map.contains(key)) {
        auto frames=map.value(key).toArray();
        for(int i=0;i<frames.size();++i) frames[i]=frame(frames.at(i));
        map[key]=frames;
    }
    if(map.contains("actors")) {
        auto actors=map.value("actors").toArray();
        for(int i=0;i<actors.size();++i) {
            auto actor=actors.at(i).toObject();
            actor["pixels"]=frame(actor.value("pixels"));
            actors[i]=actor;
        }
        map["actors"]=actors;
    }
    if(map.contains("rules")) {
        auto rules=map.value("rules").toArray();
        for(int i=0;i<rules.size();++i) {
            auto row=rules.at(i).toArray();
            room_audio::compact(row,clips);
            rules[i]=row;
        }
        map["rules"]=rules;
    }
    return map;
}
