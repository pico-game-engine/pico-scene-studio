#pragma once
#include "cutscene.hpp"
#include "project.hpp"
#include <QJsonDocument>

namespace room_audio {
inline bool toneAction(const QString &op) {
    return op=="music" || op=="queueMusic" || op=="musicOnce" || op=="sound" || op=="soundIdle";
}

// One seekable record per distinct clip. Unplayed clips need no heap space.
inline QMap<QString,int> writeClips(QByteArray &app,const PlayWorld &world) {
    QMap<QString,int> clips;
    for(const auto &room:world.rooms)for(auto value:room.tiles?room.tiles->rules:room.rules) {
        const auto row=value.toArray();
        for(int i=3;i+1<row.size();i+=2) if(row[i]=="cutscene") {
            const cutscene::Plan plan(row[i+1].toString());
            for(const auto &cue:plan.cues) if(toneAction(cue[1].toString())) clips.insert(cue[2].toString(),0);
        }
        for(int i=3;i+1<row.size();i+=2)if(toneAction(row[i].toString())) {
            const auto clip=row[i+1].toString();
            if(clip.isEmpty() || clip.startsWith("arg."))continue;
            clips.insert(clip,0);
        }
    }
    for(auto it=clips.begin();it!=clips.end();++it) {
        it.value()=app.size();
        app+="#@clip "+QJsonDocument(QJsonArray{it.key()}).toJson(QJsonDocument::Compact)+"\n";
    }
    return clips;
}

inline void compact(QJsonArray &row,const QMap<QString,int> &clips) {
    for(int i=3;i+1<row.size();i+=2)if(toneAction(row.at(i).toString())) {
        const auto clip=clips.constFind(row.at(i+1).toString());
        if(clip!=clips.cend())row[i+1]=clip.value();
    }
}
}
