#pragma once
#include "cutscene.hpp"
#include "room_tools.hpp"

namespace cutscene {
// Keep only the current sequence. Scrubbing and Play can jump in either
// direction without re-serializing or sorting keyframes for each sample.
struct Playback {
    QJsonObject source;
    QString name;
    int duration=0;
    QMap<QString,QList<KeyPose>> tracks;
    QList<QJsonArray> cues;

    const Playback &load(const QJsonObject &data) {
        if(source==data)return *this;
        source=data;
        name=data["name"].toString();
        duration=data["duration"].toInt();
        tracks.clear();
        cues.clear();
        for(const auto item:data["frames"].toArray()) {
            const auto row=item.toArray();
            const auto key=row[1].toString();
            if(cue(key))cues.append(row);
            else tracks[key].append(KeyPose{row[0].toInt(),{row[2].toDouble(),row[3].toDouble()},
                                            row[4].toDouble(),row[5].toDouble(),row[6].toDouble(),"-"});
        }
        std::stable_sort(cues.begin(),cues.end(),[](const auto &a,const auto &b){return a[0].toInt()<b[0].toInt();});
        for(auto &path:tracks)
            std::stable_sort(path.begin(),path.end(),[](const auto &a,const auto &b){return a.ms<b.ms;});
        return *this;
    }
    int advance(int before,int ms,bool skip) const {
        return skip?duration:qMin(duration,qMax(0,before)+ms);
    }
    template<class State>
    void playCues(State &state,int ms,int before,int at,bool skip,QString &message,QElapsedTimer &timer) const {
        if(ms && (state.audioActive() || !state.effectCooldowns.isEmpty())) state.advance(ms,[](const QString &){});
        if(skip)return;
        for(const auto &cue:cues) if(cue[0].toInt()>before && cue[0].toInt()<=at) {
            const auto value=cue[2].toString();
            if(cue[1]=="message") {message=value;timer.start();}
            else if(cue[1]=="music") state.startMusic(value);
            else {state.requestEffect(value,false);++state.counters[name+"Sounds"];}
        }
    }
    static KeyPose sample(const QList<KeyPose> &path,int at) {
        auto next=std::upper_bound(path.cbegin(),path.cend(),at,[](int t,const KeyPose &k){return t<k.ms;});
        const auto first=next==path.cbegin()?KeyPose{}:*(next-1);
        if(next==path.cend())return first;
        return interpolate(first,*next,at);
    }
    static KeyPose interpolate(const KeyPose &a,const KeyPose &b,int at) {
        if(b.ms<=a.ms)return a;
        const double t=double(at-a.ms)/(b.ms-a.ms);
        return {at,a.point+(b.point-a.point)*t,a.height+(b.height-a.height)*t,
                a.yaw+(b.yaw-a.yaw)*t,a.scale+(b.scale-a.scale)*t,{}};
    }
};
}
