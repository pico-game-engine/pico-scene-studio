#pragma once
#include "midi.hpp"
#include "midi_ports.hpp"
#include "play_media.hpp"
#include <QAudioOutput>
#include <QBuffer>
#include <QSet>
#include <algorithm>
#include <QApplication>
#include <QMap>
#include <QElapsedTimer>
#include <QMediaPlayer>

namespace studio_midi {
// One clock and event path for the sequencer and structured live sessions.
class Transport {
protected:
    Song song,playback;
    QSet<int> pedal;
    QString mode;
    int target=0,countIn=0,latency=0,loopTicks=0,playFrom=0;
    int lastBeat=-1;
    struct TempoPoint {double ms,ticksPerMs;int tick;};
    QList<TempoPoint> tempoMap;
    void readTempo(const Song &source) {
        tempoMap.clear();
        if(source.division&32768) {
            const int fps=256-(source.division>>8);
            tempoMap.append({0,(fps==29?30000./1001:fps)*(source.division&255)/1000.,0});
            return;
        }
        tempoMap.append({0,source.division/500.,0});
        for(const auto &e:source.events) if(e.data.size()==5 && e.data.startsWith(QByteArray::fromHex("ff51"))) {
            const int us=quint8(e.data[2])*65536+quint8(e.data[3])*256+quint8(e.data[4]);
            tempoMap.append({e.ms,source.division*1000./us,e.tick});
        }
    }
    qint64 origin=0,lastPulse=-1;
    // This measures host-side polling gaps, not keyboard-to-speaker latency.
    qint64 lastPoll=0,maxPollGap=0;
    int clockLosses=0;
    bool clockPaused=false;
    void monitorTransport() {
        if(!recording) return;
        const auto now=elapsed.elapsed();
        maxPollGap=qMax(maxPollGap,now-lastPoll);lastPoll=now;
        if(!followClock || lastPulse<0 || now-lastPulse<=750 || clockPaused) return;
        clockPaused=true;++clockLosses;
        releaseInput();
    }
    void releaseInput() {
        // A vanished clock must not hold notes indefinitely. Close each
        // pending strike at the last known tick, including across loop wrap.
        closeLoopNotes();
        for(int id:pending.keys()) while(pending.contains(id))
            closeNote(id,positionTick(),QByteArray(1,char(128+id/128))+char(id%128)+char(0));
        held.clear();olderStrikes.clear();pedal.clear();monitorVoices.clear();backingVoices.clear();
    }
    double beatMs=500;
    bool waitKey=false,click=false;
    bool transportStopped=false;
    static bool transportMessage(const QByteArray &msg) {
        if(msg.size()==1)return QList<int>{248,250,251,252}.contains(quint8(msg[0]));
        return msg.size()==3 && quint8(msg[0])==242 && quint8(msg[1])<128 && quint8(msg[2])<128;
    }
    void transport(const QByteArray &msg) {
        if(!recording || !followClock || !transportMessage(msg))return;
        const int command=quint8(msg[0]);
        if(command==248) {if(!transportStopped)pulse();return;}
        releaseInput();
        if(command==250)recordPulses=0;
        if(command==242)recordPulses=6*(int(msg[1])+128*int(msg[2]));
        transportStopped=command==252 || command==242;
        lastPulse=transportStopped?-1:elapsed.elapsed();
        clockPaused=false;backingPass=-1;
    }
    static bool systemExclusive(const QByteArray &msg) {
        if(msg.size()<3 || msg.size()>256 || quint8(msg.front())!=240 || quint8(msg.back())!=247)return false;
        for(int i=1;i<msg.size()-1;++i)if(quint8(msg[i])>=128)return false;
        return true;
    }
    static QStringList targets() {
        return {"","Play","Stop","Record","Loop","Clear","Panic","Rewind","Metronome"};
    }
    static QString controlId(const QByteArray &bytes) {
        int s=quint8(bytes[0]);
        if((s&224)!=128 && (s&240)!=176)return {};
        return QString::number(((s<160?(s|16):s)<<8)+quint8(bytes[1]));
    }
    static bool pressed(const QByteArray &bytes) {
        int s=quint8(bytes[0]);
        return (s>=144 && s<160 && bytes[2]) || (s>=176 && s<192 && bytes[2]>=64);
    }
    QElapsedTimer echoTime;
    QList<QPair<qint64,QByteArray>> echoes;
    bool echo(const QByteArray &msg) {
        if(!echoTime.isValid())echoTime.start();
        const auto now=echoTime.elapsed();
        while(!echoes.isEmpty() && now-echoes.first().first>100)echoes.removeFirst();
        for(int i=0;i<echoes.size();i++)if(echoes[i].second==msg){echoes.removeAt(i);return true;}
        return false;
    }
    bool forward(const QByteArray &msg,bool virtualRoute=false) {
        if(!virtualRoute && !portsIO.send(msg))return false;
        if(!echoTime.isValid())echoTime.start();
        if(echoes.size()>=256)echoes.removeFirst();
        echoes.append({echoTime.elapsed(),msg});
        return true;
    }
    void pulse() {
        if(!recording || !followClock) return;
        monitorTransport();
        if(lastPulse>=0 && !clockPaused && recordPulses<100000000) ++recordPulses;
        clockPaused=false;
        lastPulse=elapsed.elapsed();
    }
    bool missingClock() const {
        return followClock && (lastPulse<0 || elapsed.elapsed()-lastPulse>750);
    }
    int beatsLeft() const {
        return countIn?qMax(0,countIn-int(elapsed.elapsed()/beatMs)):0;
    }
    void metronome() {
        if(!recording || !click || missingClock() || (waitKey && !beatsLeft())) return;
        int beat=beatsLeft()?-beatsLeft():absoluteTick()/song.division;
        if(lastBeat==beat) return;
        lastBeat=beat;
        if(QApplication::platformName()!="offscreen") QApplication::beep();
    }
    Ports portsIO;
    bool recording=false,playing=false,full=false;
    int next=0,pulses=0,recordPulses=0;
    QElapsedTimer elapsed;
    QList<Event> take;
    // Keep indexes into the pending take so the roll and MCP can show the
    // same input without repeatedly sorting or copying the whole song.
    QList<NoteSpan> liveNotes;
    QMap<int,QList<int>> held; // channel * 128 + key -> velocities, oldest first
    // Display a bounded tail of velocities even when an input repeats Note On
    // without Note Off. Count older strikes so releases still pair in order.
    QMap<int,qint64> olderStrikes;
    QMap<int,QList<int>> pending;
    QMap<int,int> passes;
    // Bound the number of desktop voices, independently of captured polyphony.
    KeyMonitor monitorVoices,backingVoices;
    int backingIndex=0,backingPass=-1,backingNotes=0;
    // Drive existing notes from the recorder clock. Never feed them back to capture().
    void monitorBacking(const QString &chip,bool desktop,const QSet<int> &mute) {
        if(!recording || mode!="overdub" || waitKey || beatsLeft() || missingClock()) return;
        const int absolute=absoluteTick(),pass=loopTicks?absolute/loopTicks:0;
        const int tick=loopTicks?absolute%loopTicks:absolute;
        if(pass!=backingPass) {
            backingVoices.clear();backingIndex=0;backingPass=pass;
        }
        while(backingIndex<song.events.size() && song.events[backingIndex].tick<=tick) {
            const auto &e=song.events[backingIndex++];
            const int s=quint8(e.data[0]);
            if((s&224)!=128 || mute.contains(e.track)) continue;
            const int id=(e.track*16+(s&15))*128+quint8(e.data[1]);
            if(s>=144 && e.data[2]) {
                ++backingNotes;
                if(desktop) backingVoices.press(id,quint8(e.data[2]),chip);
            } else backingVoices.release(id);
        }
    }
    void monitorInput(const QByteArray &bytes,const QString &chip,bool enabled) {
        const int s=quint8(bytes[0]),channel=s&15,id=channel*128+bytes[1];
        if((s&240)==176 && (bytes[1]==120 || bytes[1]==123 || (bytes[1]==64 && bytes[2]<64))) {
            for(int key=channel*128;key<(channel+1)*128;++key) if(!held.contains(key)) monitorVoices.release(key);
        }
        if((s&224)!=128) return;
        if(s>=144 && bytes[2]) {
            if(enabled && !playing) monitorVoices.press(id,bytes[2],chip);
        } else if(!held.contains(id) && !pedal.contains(channel)) monitorVoices.release(id);
    }
    int pendingCount=0;
    bool followClock=false;
    int absoluteTick() const {
        if(waitKey || beatsLeft()) return 0;
        if(followClock) return qRound(qMin(268435455.,recordPulses*(song.division/24.)));
        return qRound(tickAt(qMax<qint64>(0,elapsed.elapsed()-origin-latency)));
    }
    int positionTick() const {
        int t=absoluteTick();
        return loopTicks?t%loopTicks:t;
    }
    int playbackTick() const {
        return playFrom+qRound(tickAt(elapsed.elapsed()));
    }
    void clearTake() {
        take.clear();liveNotes.clear();pending.clear();passes.clear();pendingCount=0;followClock=false;
    }
    std::unique_ptr<QAudioOutput> audio;
    QBuffer pcm;
    std::unique_ptr<QMediaPlayer> player;

    static bool channelEvent(const QByteArray &bytes) {
        if(bytes.isEmpty()) return false;
        int s=quint8(bytes[0]);
        if(s<128 || s>=240 || bytes.size()!=((s&224)==192?2:3)) return false;
        for(int i=1;i<bytes.size();++i) if(quint8(bytes[i])>=128) return false;
        return true;
    }
    double tickAt(double ms) const {
        const auto it=std::upper_bound(tempoMap.cbegin(),tempoMap.cend(),ms,
            [](double time,const TempoPoint &p){return time<p.ms;});
        if(it==tempoMap.cbegin()) return 0;
        const auto &p=*(it-1);
        return qBound(0.,p.tick+(ms-p.ms)*p.ticksPerMs,double(0x0fffffff));
    }
    qint64 recordedMs() const {
        return !recording || waitKey?0:qMax<qint64>(0,elapsed.elapsed()-origin);
    }
    QString beginRecording(const QJsonObject &args={}) {
        mode=args["mode"].toString("new");
        target=mode=="new"?song.tracks:args["track"].toInt(-1);
        if(song.division&32768 || song.format==2 || (mode=="new" && song.tracks>=256))
            return "Choose a format 0 or 1 song with musical ticks and space for the take.";
        if(mode!="new" && ((mode!="replace" && mode!="overdub") || target<0 || target>=song.tracks))
            return "Choose an existing track to replace or overdub.";
        if(song.events.size()>=99999) return "MIDI event limit reached.";
        countIn=args["countIn"].toInt();latency=args["latencyMs"].toInt();
        loopTicks=args["loopTicks"].toInt();
        waitKey=args["firstNote"].toBool();click=args["metronome"].toBool();
        const bool sync=args["clock"].toBool();
        if(countIn<0 || countIn>16 || qAbs(qint64(latency))>500 || loopTicks<0 || loopTicks>0x0fffffff ||
           (sync && (countIn || waitKey || latency)))
            return "Use 0–16 count-in beats, ±500 ms and a valid loop. External clock controls its own start and timing.";
        readTempo(song);
        beatMs=500;
        for(const auto &p:std::as_const(tempoMap)) {
            if(p.tick) break;
            beatMs=song.division/p.ticksPerMs;
        }
        origin=qRound64(countIn*beatMs);lastBeat=-100;lastPulse=-1;recordPulses=0;
        full=false;clearTake();followClock=sync;
        lastPoll=maxPollGap=0;clockLosses=0;clockPaused=false;transportStopped=false;
        backingNotes=0;backingPass=-1;
        elapsed.start();recording=true;metronome();
        return {};
    }
    void closeNote(int id,int tick,const QByteArray &release) {
        auto &n=liveNotes[pending[id].takeFirst()];
        if(pending[id].isEmpty()) pending.remove(id);
        --pendingCount;
        n.end=qMax(tick,n.start+1);n.off=take.size();passes.remove(n.on);
        take.append(Event{target,n.end,release});
    }
    void closeLoopNotes() {
        if(!recording || !loopTicks || !pendingCount) return;
        const int cycle=absoluteTick()/loopTicks;
        for(int id:pending.keys()) while(pending.contains(id) && passes.value(liveNotes[pending[id].first()].on)<cycle)
            closeNote(id,loopTicks,QByteArray(1,char(128+id/128))+char(id%128)+char(0));
    }
    void capture(const QByteArray &bytes) {
        const int status=quint8(bytes[0]),channel=status&15,key=bytes[1],id=channel*128+key;
        const bool note=(status&224)==128,down=note && status>=144 && bytes[2];
        const bool silence=(status&240)==176 && (key==120 || key==123);
        if((status&240)==176 && key==64) {
            if(bytes[2]>=64) pedal.insert(channel);else pedal.remove(channel);
        }
        if(silence) {
            const auto matches=[channel](auto it){return it.key()/128==channel;};
            held.removeIf(matches);
            olderStrikes.removeIf(matches);
        }
        if(down) {
            auto &velocities=held[id];
            if(velocities.size()==128) {
                velocities.removeFirst();
                ++olderStrikes[id];
            }
            velocities.append(int(bytes[2]));
        } else if(note && held.contains(id)) {
            if(olderStrikes.contains(id)) {
                if(!--olderStrikes[id])olderStrikes.remove(id);
            } else {
                held[id].removeFirst();
                if(held[id].isEmpty()) held.remove(id);
            }
        }
        if(!recording || beatsLeft()) return;
        if(waitKey) {
            if(!down) return;
            waitKey=false;origin=elapsed.elapsed();
        }
        closeLoopNotes();
        const bool release=note && !down && pending.contains(id);
        if(missingClock() && !release && !(silence && pendingCount)) return;
        if(note && !down && !release) return;
        const int at=absoluteTick();
        const int tick=loopTicks?at%loopTicks:at;
        if(silence) for(int active:pending.keys()) if(active/128==channel)
            while(pending.contains(active)) closeNote(active,tick,QByteArray(1,char(128+channel))+char(active%128)+char(0));
        // Reserve a release for every strike even at the event limit.
        if(!release && (full || song.events.size()+take.size()+pendingCount+1+int(down)>99999 ||
                        (down && tick==0x0fffffff))) {full=true;return;}
        if(down) {
            pending[id].append(liveNotes.size());++pendingCount;
            liveNotes.append({int(take.size()),-1,target,channel,key,tick,tick});
        } else if(release) {
            closeNote(id,tick,bytes);return;
        }
        if(loopTicks && down) passes.insert(take.size(),at/loopTicks);
        take.append(Event{target,tick,bytes});
    }
    QString finishRecording(Song &draft) const {
        draft=song;
        if(take.isEmpty()) return {};
        if(mode=="new") {
            ++draft.tracks;
            if(draft.format==0) draft.format=1;
        } else if(mode=="replace") {
            draft.events.removeIf([this](const Event &e){return e.track==target && quint8(e.data[0])<240;});
        }
        draft.events+=take;
        const int end=positionTick();
        for(const auto &n:liveNotes) if(n.off<0)
            draft.events.append(Event{n.track,qMax(end,n.start+1),QByteArray(1,char(128+n.channel))+char(n.key)+char(0)});
        if(loopTicks) {
            draft.events.removeIf([this](const Event &e){return e.track==target && e.data==QByteArray::fromHex("ff2f");});
            draft.events.append({target,loopTicks,QByteArray::fromHex("ff2f")});
        }
        return draft.prepare();
    }
    void halt(bool clockOut=false) {
        if(playing && clockOut) portsIO.send(QByteArray(1,char(252)));
        if(playing || recording || !held.isEmpty() || !pedal.isEmpty()) portsIO.panic();
        backingVoices.clear();
        playing=recording=false;held.clear();olderStrikes.clear();pedal.clear();monitorVoices.clear();
        if(player) {player->stop();player->setSourceDevice(nullptr);}
        pcm.close();
        pcm.setData({});
        playback={};
        next=0;
    }
    QString playSong(int track,int channel,const QString &chip,bool desktop,bool clockOut=false,
                     int from=0,const QSet<int> &mute={}) {
        if(song.events.isEmpty() || (song.format==2 && track<0) || track< -1 || track>=song.tracks ||
           channel< -1 || channel>15 || from<0 || from>=0x0fffffff) return "Choose a valid sequence, channel and playback start.";
        Song filtered;
        filtered.format=song.format;
        filtered.tracks=song.tracks;
        filtered.division=song.division;
        bool content=false;
        for(auto e:std::as_const(song.events)) {
            const auto s=quint8(e.data[0]);
            const bool tempo=e.data.startsWith(QByteArray::fromHex("ff51"));
            if((!tempo || song.format==2) && ((track>=0 && track!=e.track) || mute.contains(e.track) ||
               (channel>=0 && s<240 && (s&15)!=channel))) continue;
            if(e.tick<from && (s&224)==128) continue;
            if(e.tick>=from && s<240) content=true;
            e.tick=qMax(0,e.tick-from);
            filtered.events.append(e);
        }
        if(from) for(auto n:song.notes()) if(n.start<from && n.end>from && !mute.contains(n.track) &&
             (track<0 || n.track==track) && (channel<0 || n.channel==channel)) {
            auto e=song.events[n.on];e.tick=0;filtered.events.append(e);content=true;
        }
        if(!content) return "No events to play at this position.";
        auto why=filtered.prepare();
        if(!why.isEmpty()) return why;
        if(desktop) {
            auto bytes=filtered.render(track,channel,chip);
            if(bytes.isEmpty()) return "Select up to three minutes to preview.";
            pcm.setData(bytes);pcm.open(QIODevice::ReadOnly);
            if(!player) {
                audio=std::make_unique<QAudioOutput>();
                player=std::make_unique<QMediaPlayer>();
                player->setAudioOutput(audio.get());
            }
            player->setSourceDevice(&pcm,QUrl("file:///preview.wav"));player->play();
        } else if(clockOut) {
            if(song.division&32768 || qint64(from)*4/song.division>16383 || qint64(from)*4%song.division)
                return "Send clock from a sixteenth-note boundary within the MIDI position range.";
            int pos=int(qint64(from)*4/song.division);
            if(pos && !portsIO.send(QByteArray(1,char(242))+char(pos&127)+char(pos>>7)))return "Cannot send song position.";
            if(!portsIO.send(QByteArray(1,char(pos?251:250))))return "Cannot start MIDI clock.";
        }
        playback=std::move(filtered);
        playFrom=from;
        readTempo(playback);
        next=pulses=0;elapsed.start();playing=true;
        return {};
    }
    template<typename Monitor>
    QString advance(bool external,bool clockOut,Monitor monitor) {
        const auto now=elapsed.elapsed();
        if(external && clockOut && !(song.division&32768)) {
            int due=int(tickAt(now)*24/song.division);
            if(due>pulses+48) pulses=due-48;
            while(pulses<due) {
                if(!portsIO.send(QByteArray(1,char(248))))return "MIDI clock output lost. Refresh ports.";
                ++pulses;
            }
        }
        while(next<playback.events.size() && playback.events[next].ms<=now) {
            const auto &e=playback.events[next++];
            if(quint8(e.data[0])>=240) continue;
            if(external && !portsIO.send(e.data)) return "MIDI output lost. Refresh ports.";
            monitor(e.data);
        }
        return {};
    }
};
}
