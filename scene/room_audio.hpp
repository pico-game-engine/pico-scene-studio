#pragma once
#include "project.hpp"
#include <QJsonDocument>

namespace room_audio {
inline bool toneAction(const QString &op) {
    return op=="music" || op=="musicOnce" || op=="sound" || op=="soundIdle";
}

// Repeated literals share a seekable record even when authored as independent
// copies. A unique tone stays inline, so ordinary levels need no extra seeks.
inline QMap<QString,int> writeClips(QByteArray &app,const PlayWorld &world) {
    QMap<QString,int> clips;
    QSet<QString> seen;
    for(const auto &room:world.rooms)for(auto value:room.tiles?room.tiles->rules:room.rules) {
        const auto row=value.toArray();
        for(int i=3;i+1<row.size();i+=2)if(toneAction(row[i].toString())) {
            const auto clip=row[i+1].toString();
            if(clip.isEmpty() || clip.startsWith("arg."))continue;
            if(seen.contains(clip))clips.insert(clip,0);
            seen.insert(clip);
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
