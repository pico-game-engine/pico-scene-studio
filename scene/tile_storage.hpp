#pragma once
#include "room_audio.hpp"
#include "rhythm.hpp"

// Keep map and collision data directly accessible. The player can seek to
// any 8x8 sprite without expanding the rest of the art bank.
inline QJsonObject writeTileData(QByteArray &records,const TileGame &game,const QMap<QString,int> &clips) {
    auto map=game.json();
    if(!game.beatmap.isEmpty())map["beatmap"]=rhythm::timing(game);
    // JSON transports binary rows as base64. Decode once on load so each
    // art cell costs one byte on the device, including IDs above 127.
    if(game.tileCount()>TileGame::legacyTiles) {
        map["tileBytes"]=true;
        for(int i=0;i<2;++i)if(!game.layers[i].isEmpty()) {
            QJsonArray rows;
            for(const auto &row:game.layers[i]) {
                QByteArray ids;
                ids.reserve(row.size());
                for(auto mark:row)ids.append(char(TileGame::tileId(mark)));
                rows.append(QString::fromLatin1(ids.toBase64()));
            }
            map["layer"+QString::number(i)]=rows;
        }
    }
    auto frame=[&](const QJsonValue &value) {
        const auto offset=records.size();
        records+="#@tile "+value.toString().toLatin1()+"\n";
        return qint64(offset);
    };
    for(auto key:{"frames","art"})if(map.contains(key)) {
        auto frames=map.value(key).toArray();
        // Sparse high IDs share a single blank record.
        qint64 blank=-1;
        for(int i=0;i<frames.size();++i) {
            if(game.tileCount()>TileGame::legacyTiles && frames.at(i)==QString(64,'0')) {
                if(blank<0)blank=frame(frames.at(i));
                frames[i]=blank;
            } else frames[i]=frame(frames.at(i));
        }
        map[key]=frames;
    }
    // Placements share the SD frame bank. Only an actor anchor needs live
    // movement state. Local areas have already been compiled to zone rules.
    map.remove("pits"); // Restoration data stays in Studio. The player runs normal zone rules.
    map.remove("sources");
    map.remove("uses");
    if(!game.uses.isEmpty()) {
        QJsonArray bank,pieces;
        QMap<QString,int> indices;
        QSet<QPoint> occupied;
        for(auto it=game.uses.begin();it!=game.uses.end();++it) {
            const auto origin=TileGame::offset(it.value());
            const auto parts=game.spriteSource(it.key())["parts"].toArray();
            int owner=-1;
            for(int i=0;i<game.actors.size();++i)if(game.actors[i].name==it.key())owner=i;
            for(QJsonValue part:parts) {
                auto pixels=part["pixels"].toString();
                if(!indices.contains(pixels)) {
                    indices[pixels]=4+game.art.size()+bank.size();
                    bank.append(frame(pixels));
                }
                auto pos=origin+TileGame::offset(part);
                // Only the first layer may blit an opaque black backdrop.
                pieces.append(QJsonArray{pos.x(),pos.y(),indices[pixels],owner, !occupied.contains(pos)});
                occupied.insert(pos);
            }
        }
        map["pieces"]=pieces;
        map["bank"]=bank;
    }
    if(map.contains("actors")) {
        auto actors=map.value("actors").toArray();
        for(int i=0;i<actors.size();++i) {
            auto actor=actors.at(i).toObject();
            if(game.uses.contains(actor["name"].toString()))actor["pixels"]=-1;
            else actor["pixels"]=frame(actor.value("pixels"));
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
