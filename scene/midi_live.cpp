#include "midi_transport.hpp"
#include "chip_audio.hpp"
#include <QMediaDevices>
#include <QAudioDevice>
#include <QTimer>

namespace studio_midi {
namespace {
class Session final : public LiveSession, private Transport {
    QTimer timer;
    QString input,output,chip,lastError;
    QByteArray last;
    int received=0,sent=0;
    QElapsedTimer inputWatch;
    bool disconnected=false;
    bool monitorKeys=false;
    QList<Song> past,future;

    bool external() const {return output!="desktop" && output!="silent";}
    void incoming(const QByteArray &bytes) {
        if(bytes==QByteArray(1,char(248))) {pulse();return;}
        if(!channelEvent(bytes)) return;
        ++received;
        last=bytes;
        capture(bytes);
        monitorInput(bytes,chip,monitorKeys);
    }
    QSet<int> backingMute;
    void poll(int limit=256) {
        monitorTransport();
        if(!disconnected && input!="virtual" && inputWatch.isValid() && inputWatch.elapsed()>=500) {
            inputWatch.restart();
            if(!portsIO.subscribed(input)) {
                disconnected=true;
                lastError="Input disconnected. Stop or cancel the take, then close and reopen the port.";
                if(playing) halt();
                if(recording) releaseInput();
            }
        }
        if(disconnected) return;
        for(int i=0;i<limit;++i) {
            const auto bytes=portsIO.receive();
            if(bytes.isEmpty()) break;
            incoming(bytes);
        }
        closeLoopNotes();metronome();monitorBacking(chip,output=="desktop",backingMute);
        if(!playing) return;
        lastError=advance(external(),false,[this](const QByteArray &msg){++sent;capture(msg);last=msg;});
        if(output=="desktop" && player && player->error()!=QMediaPlayer::NoError) lastError=player->errorString();
        if(!lastError.isEmpty() || next>=playback.events.size()) halt();
    }
    QJsonObject status(bool includeSong=false) const {
        QJsonObject result{{"open",active()},{"input",input},{"output",output},{"chip",chip},
            {"recording",recording},{"playing",playing},{"received",received},{"played",sent},
            {"lastHex",QString::fromLatin1(last.toHex())},{"events",take.size()},{"truncated",full},
            {"lastError",lastError},{"canUndo",!past.isEmpty()},{"canRedo",!future.isEmpty()}};
        QJsonArray keys;
        for(auto it=held.cbegin();it!=held.cend();++it)
            for(int velocity:it.value()) keys.append(QJsonObject{{"channel",it.key()/128},{"key",it.key()%128},{"velocity",velocity}});
        result["held"]=keys;
        result["monitorKeys"]=monitorKeys;
        result["backingNotes"]=backingNotes;
        result["recordedNotes"]=liveNotes.size();
        result["elapsedMs"]=recordedMs();
        result["tick"]=recording?positionTick():playing?playbackTick():0;
        result["inputDisconnected"]=disconnected;
        result["clockLosses"]=clockLosses;
        result["maxPollGapMs"]=maxPollGap;
        result["waitingForClock"]=recording && missingClock();
        result["waitingForNote"]=recording && waitKey;
        result["beatsLeft"]=recording?beatsLeft():0;
        result["pass"]=recording && loopTicks?1+absoluteTick()/loopTicks:0;
        result["recordTrack"]=recording?target:-1;
        result["velocityPeak"]=last.size()==3 && (quint8(last[0])&240)==144?int(last[2]):0;
        QJsonArray sustained;
        for(int ch:pedal) sustained.append(ch);
        result["sustain"]=sustained;
        if(!last.isEmpty()) {
            const int type=quint8(last[0])&240;
            result["channel"]=last[0]&15;
            if(type==128 || type==144) {
                result["key"]=quint8(last[1]);
                result["velocity"]=quint8(last[2]);
                result["pressed"]=type==144 && last[2]!=0;
            } else if(type==176) {
                result["controller"]=quint8(last[1]);
                result["value"]=quint8(last[2]);
            }
        }
        if(includeSong) result["song"]=song.json();
        return result;
    }
public:
    Session() {
        timer.setTimerType(Qt::PreciseTimer);
        QObject::connect(&timer,&QTimer::timeout,&timer,[this]{poll();});
    }
    ~Session() override {timer.stop();halt();}
    bool active() const override {return !input.isEmpty();}
    QJsonObject command(const QJsonObject &args,bool deviceAccess) override {
        auto error=[](const QString &issue){return QJsonObject{{"error",issue}};};
        const auto op=args["operation"].toString();
        if(op!="open" && (args.contains("input") || args.contains("output") || args.contains("chip") || args.contains("song")))
            return error("Choose ports, song and chip on open only.");
        if(op!="open" && args.contains("monitorKeys")) return error("Choose input monitoring on open only.");
        if(op!="event" && args.contains("hex")) return error("Use event to send a virtual input message.");
        for(auto key:{"mode","loopTicks","firstNote","clock","countIn","latencyMs","metronome"})
            if(op!="record" && args.contains(key)) return error("Choose take options on record only.");
        if(op!="play" && (args.contains("startTick") || (op!="record" && args.contains("mute")) || args.contains("channel")))
            return error("Choose playback settings on play only.");
        if(args.contains("track") && op!="record" && op!="play") return error("Choose track on record or play.");
        if(op=="status") return status();
        if(op=="snapshot" && active()) {
            if(recording) poll(4096);
            auto result=status(true);
            if(recording) {
                Song draft;
                auto issue=finishRecording(draft);
                if(!issue.isEmpty()) return error(issue);
                result["song"]=draft.json();
            }
            return result;
        }
        if((op=="open" || op=="record" || op=="play" || op=="close") && !args["confirm"].toBool())
            return error("This operation requires confirm=true.");
        if(op=="open") {
            if(active()) return error("Close the current MIDI session first.");
            const auto in=args["input"].toString(),out=args["output"].toString("silent");
            const auto voice=args["chip"].toString("studio");
            if(args["monitorKeys"].toBool() && out!="desktop")
                return error("Choose desktop output to monitor incoming keys.");
            if(in.isEmpty() || out.isEmpty() || !studio_chip::chips().contains(voice))
                return error("Choose input, output and a valid preview chip.");
            const bool hardware=in!="virtual" || (out!="silent" && out!="desktop");
            if(hardware && !deviceAccess) return error("Physical MIDI ports require --mcp-device.");
            Song source;
            if(args.contains("song")) {
                auto issue=source.fromJson(args["song"].toObject());
                if(!issue.isEmpty()) return error(issue);
                if(source.format==2) return error("Choose one format 0 or 1 song.");
            }
            if(hardware) {
                const auto list=ports();
                const auto from=in=="virtual" ? QString() : in;
                const auto to=out=="desktop" || out=="silent" ? QString() : out;
                if((!from.isEmpty() && !list["inputs"].toArray().contains(from)) ||
                   (!to.isEmpty() && !list["outputs"].toArray().contains(to)))
                    return error("Choose an exact port from midi.ports.");
                auto issue=portsIO.connect(from,to);
                if(!issue.isEmpty()) return error(issue);
            }
            input=in;output=out;chip=voice;song=std::move(source);
            disconnected=false;inputWatch.start();clockLosses=0;maxPollGap=0;
            monitorKeys=args["monitorKeys"].toBool();
            received=sent=0;last.clear();lastError.clear();full=false;
            timer.start(5);
            return status();
        }
        if(!active()) return error("Open a MIDI session first.");
        if(disconnected && (op=="record" || op=="play"))
            return error("Close and reopen the disconnected input first.");
        if(op=="event") {
            if(args["hex"].toString().size()>6) return error("One channel message per event.");
            const auto text=args["hex"].toString().toLatin1();
            const auto bytes=QByteArray::fromHex(text);
            if(input!="virtual" || bytes.toHex()!=text.toLower() || (!channelEvent(bytes) && bytes!=QByteArray(1,char(248))))
                return error("Supply one channel event as hex on virtual input.");
            incoming(bytes);
        } else if(op=="stop" || op=="cancel" || op=="panic" || op=="close") {
            if(op=="close" && recording) return error("Stop or cancel the take before closing.");
            if((op=="stop" || op=="panic") && recording) poll(4096);
            if(op=="panic" && !playing && !recording) portsIO.panic();
            const bool commit=recording && !take.isEmpty() && op!="cancel";
            halt();
            if(commit) {
                Song draft;
                auto issue=finishRecording(draft);
                if(!issue.isEmpty()) {clearTake();return error(issue);}
                past.append(song);
                if(past.size()>20) past.removeFirst();
                future.clear();
                song=std::move(draft);
            }
            clearTake();
            if(op=="close") {
                timer.stop();portsIO.connect({},{});inputWatch.invalidate();disconnected=false;
                input.clear();output.clear();chip.clear();last.clear();monitorKeys=false;
                received=sent=0;lastError.clear();full=false;
                song={};past.clear();future.clear();
            }
            return status(op!="close");
        } else if(recording || playing) return error("Stop playback or recording first.");
        else if(op=="record") {
            poll(4096);
            backingMute.clear();
            for(auto item:args["mute"].toArray()) {
                const int track=item.toInt(-1);
                if(track<0 || track>=song.tracks) return error("Choose existing tracks to mute.");
                backingMute.insert(track);
            }
            const auto issue=beginRecording(args);
            if(!issue.isEmpty()) return error(issue);
        } else if(op=="play") {
            if(output=="desktop" && QMediaDevices::defaultAudioOutput().isNull()) return error("No desktop audio output.");
            QSet<int> muted;
            for(const auto &item:args["mute"].toArray()) {
                const int t=item.toInt(-1);
                if(t<0 || t>=song.tracks) return error("Choose existing tracks to mute.");
                muted.insert(t);
            }
            const auto issue=playSong(args["track"].toInt(-1),args["channel"].toInt(-1),chip,
                                      output=="desktop",false,args["startTick"].toInt(),muted);
            if(!issue.isEmpty()) return error(issue);
            sent=0;lastError.clear();
        } else if(op=="undo" || op=="redo") {
            auto &from=op=="undo"?past:future;
            auto &to=op=="undo"?future:past;
            if(from.isEmpty()) return error("No take to undo or redo.");
            to.append(song);song=from.takeLast();
            return status(true);
        } else return error("Unknown MIDI session operation.");
        return status();
    }
};
}
std::unique_ptr<LiveSession> liveSession() {return std::make_unique<Session>();}
}
