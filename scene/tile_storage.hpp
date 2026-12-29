#pragma once
#include "room_audio.hpp"
#include "rhythm.hpp"

// Keep map and collision data directly accessible. The player can seek to
// any 8x8 sprite without expanding the rest of the art bank.
inline QJsonObject writeTileData(QByteArray &records,const TileGame &game,const QMap<QString,int> &clips) {
    auto map=game.json();
    if(!game.beatmap.isEmpty())map["beatmap"]=rhythm::timing(game);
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
            for(int j=3;j<row.size();j+=2) if(row.at(j)=="cutscene") {
                const cutscene::Plan plan(row.at(j+1).toString());
                QJsonArray paths,cues;
                for(auto it=plan.tracks.begin();it!=plan.tracks.end();++it) {
                    QJsonArray points;
                    for(auto key:it.value().split(';')) {
                        auto parts=key.split(',');
                        points.append(QJsonArray{parts[0].toInt(),parts[1].toDouble(),parts[2].toDouble()});
                    }
                    paths.append(QJsonArray{it.key(),points});
                }
                for(auto cue:plan.cues) {
                    if(room_audio::toneAction(cue.at(1).toString())) cue[2]=clips.value(cue.at(2).toString());
                    cues.append(cue);
                }
                row[j+1]=QJsonArray{plan.name,plan.duration,paths,cues};
            }
            rules[i]=row;
        }
        map["rules"]=rules;
    }
    return map;
}
