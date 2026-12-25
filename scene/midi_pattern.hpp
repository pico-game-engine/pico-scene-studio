#pragma once
#include "midi.hpp"
#include <QSet>
#include <QMap>
#include <cmath>

namespace studio_midi {
inline int rampValue(int first,int last,int start,int end,int tick,bool smooth) {
    if(start==end) return first;
    double t=double(tick-start)/(end-start);
    if(smooth) t=t*t*(3-2*t);
    return qRound(first+(last-first)*t);
}

// A range or drum edit takes one immutable snapshot. The caller publishes
// the draft only after the entire selection, including note-offs, validates.
inline QString editPattern(Song &draft,const QJsonObject &args) {
    constexpr int limit=0x0fffffff;
    const int track=args["track"].toInt(-1),channel=args["channel"].toInt(-1);
    const int start=args["start"].toInt(-1),grid=args["grid"].toInt();
    if(track<0 || track>=draft.tracks || grid<1 || grid>65535 || start<0 || start>=limit)
        return "Choose an existing track, a start tick and a grid of 1–65535 ticks.";
    const auto notes=draft.notes();
    QSet<int> remove;
    if(args.contains("hits")) {
        // Only changed cells are submitted. Preserve off-grid hits, velocity,
        // other channels and controller data even inside the displayed bar.
        const auto hits=args["hits"].toArray();
        if(hits.isEmpty() || hits.size()>128 || start>limit-16*grid || channel!=9)
            return "Use 1–128 drum cells on channel 10 within the tick limit.";
        QMap<int,NoteSpan> cells;
        QSet<int> ambiguous,seen;
        for(const auto &n:notes) if(n.track==track && n.channel==9 && n.start>=start &&
            n.start<start+16*grid && (n.start-start)%grid==0) {
            int id=n.key*16+(n.start-start)/grid;
            if(cells.contains(id)) ambiguous.insert(id);
            cells.insert(id,n);
        }
        for(const auto &v:hits) {
            auto hit=v.toArray();
            int key=hit[0].toInt(-1),step=hit[1].toInt(-1),velocity=hit[2].toInt(-1);
            if(hit.size()!=3 || key<0 || key>127 || step<0 || step>=16 || velocity<0 || velocity>127)
                return "Use [key, step 0–15, velocity 0–127] for each changed cell.";
            int id=key*16+step;
            if(ambiguous.contains(id) || seen.contains(id)) return "Edit overlapping strikes in Events first.";
            seen.insert(id);
            if(cells.contains(id)) {
                const auto n=cells.value(id);
                if(velocity) draft.events[n.on].data[2]=char(velocity);
                else {remove.insert(n.on);remove.insert(n.off);}
            } else if(velocity) {
                int at=start+step*grid;
                draft.events.append(Event{track,at,QByteArray(1,char(0x99))+char(key)+char(velocity)});
                draft.events.append(Event{track,at+grid,QByteArray(1,char(0x89))+char(key)+char(0)});
            } else return "No drum hit to remove at this step.";
        }
    } else {
        const int end=args["end"].toInt(-1),strength=args["strength"].toInt(100),swing=args["swing"].toInt();
        const int transpose=args["transpose"].toInt(),velocity=args["velocity"].toInt();
        if(channel< -1 || channel>15 || end<=start || end>limit || strength<0 || strength>100 ||
           swing<0 || swing>75 || transpose< -36 || transpose>36 || velocity<0 || velocity>127)
            return "Check the selected range, channel, strength, swing, pitch and velocity.";
        int changed=0;
        for(const auto &n:notes) {
            if(n.track!=track || (channel>=0 && n.channel!=channel) || n.start<start || n.start>=end) continue;
            const int step=qRound(double(n.start-start)/grid);
            const int target=start+step*grid+(step%2?qRound(grid*swing/100.):0);
            const int delta=qRound((target-n.start)*strength/100.);
            const int key=n.key+transpose;
            if(key<0 || key>127 || n.end+delta>limit) return "A note would exceed the MIDI range.";
            draft.events[n.on].tick+=delta;
            draft.events[n.off].tick+=delta;
            draft.events[n.on].data[1]=draft.events[n.off].data[1]=char(key);
            if(velocity) draft.events[n.on].data[2]=char(velocity);
            ++changed;
        }
        if(!changed) return "No paired notes start in this selection.";
    }
    QList<Event> kept;
    int tail=0;
    for(int i=0;i<draft.events.size();++i) if(!remove.contains(i)) {
        const auto &e=draft.events[i];
        if(e.track==track) tail=qMax(tail,e.tick);
        kept.append(e);
    }
    draft.events=std::move(kept);
    for(auto &e:draft.events) if(e.track==track && e.data==QByteArray::fromHex("ff2f")) e.tick=tail;
    return draft.prepare();
}
}
