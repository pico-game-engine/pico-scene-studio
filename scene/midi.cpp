#include "score.hpp"
#include "tracker.hpp"
#include "midi.hpp"
#include "midi_pattern.hpp"
#include "midi_ports.hpp"
#include <QCoreApplication>
#include "chip_audio.hpp"
#include "mcp.hpp"
#include "gameplay.hpp"
#include <QFile>
#include <QMap>
#include <QDataStream>
#include <QRegularExpression>
#include <QtEndian>
#include <algorithm>
#include <cmath>

namespace studio_midi {
namespace {
constexpr int maxBytes=8*1024*1024,maxEvents=100000,maxTicks=0x0fffffff;
using Obj=QJsonObject;
using Arr=QJsonArray;
struct Reader {
    QByteArray data;
    int pos=0;
    bool ok=true;
    int left() const {return data.size()-pos;}
    int byte() {
        if(!left()) {ok=false;return 0;}
        return quint8(data[pos++]);
    }
    int number(int count) {
        quint32 n=0;
        while(count--) n=(n<<8)|byte();
        if(n>0x7fffffff) ok=false;
        return int(n);
    }
    QByteArray take(int length) {
        if(length<0 || length>left()) {ok=false;return {};}
        pos+=length;
        return data.mid(pos-length,length);
    }
    int variable() {
        int n=0;
        for(int i=0;i<4;i++) {
            int b=byte();
            n=n*128+(b&127);
            if(b<128) return n;
        }
        ok=false;
        return 0;
    }
};
QByteArray number(quint32 n,int length) {
    auto big=qToBigEndian(n);
    return QByteArray(reinterpret_cast<char*>(&big)+4-length,length);
}
QByteArray variable(int n) {
    QByteArray result(1,char(n&127));
    while((n>>=7)) result.prepend(char(128|(n&127)));
    return result;
}
int sizeOfMessage(int status) {return (status&0xe0)==0xc0 ? 2 : 3;}
bool isEnd(const QByteArray &v) {return v.size()==2 && quint8(v[0])==255 && v[1]==47;}
int tempo(const QByteArray &v) {
    if(v.size()!=5 || quint8(v[0])!=255 || v[1]!=81) return 0;
    return quint8(v[2])*65536+quint8(v[3])*256+quint8(v[4]);
}
}

QString Song::read(QByteArray bytes,bool keepOriginal) {
    if(bytes.size()>maxBytes) return "MIDI exceeds 8 MiB.";
    Reader r{bytes};
    int header=0;
    if(r.take(4)!="MThd" || (header=r.number(4))<6 || header>r.left()) return "Invalid MIDI header.";
    Song draft;
    draft.format=r.number(2);
    draft.tracks=r.number(2);
    draft.division=r.number(2);
    r.take(header-6);
    if(draft.tracks>256) return "More than 256 tracks.";
    for(int t=0;t<draft.tracks;t++) {
        if(r.take(4)!="MTrk") return "Missing MIDI track.";
        Reader tr{r.take(r.number(4))};
        if(!r.ok) return "Truncated MIDI track.";
        int running=0,tick=0;
        while(tr.left()) {
            int delta=tr.variable();
            if(delta>maxTicks-tick || draft.events.size()>=maxEvents) return "MIDI event limit exceeded.";
            tick+=delta;
            int status=tr.byte();
            if(status<128) {
                if(!running || !tr.ok) return "Missing running status.";
                status=running;
                --tr.pos;
            }
            QByteArray event(1,char(status));
            running=status<240?status:0;
            if(running) event+=tr.take(sizeOfMessage(status)-1);
            else if(status==255 || status==240 || status==247) {
                if(status==255) event.append(char(tr.byte()));
                event+=tr.take(tr.variable());
            } else return "Invalid MIDI status.";
            if(!tr.ok) return "Truncated MIDI event.";
            if(isEnd(event) && tr.left()) return "Unexpected data after End of Track.";
            draft.events.append(Event{t,tick,event});
        }
        if(draft.events.isEmpty() || draft.events.last().track!=t || !isEnd(draft.events.last().data))
            return "Missing End of Track.";
    }
    if(keepOriginal) draft.imported=std::move(bytes);
    auto issue=draft.prepare();
    if(issue.isEmpty()) *this=std::move(draft);
    return issue;
}

QString Song::fromJson(Obj json) {
    Song draft;
    // Unversioned arrangements contain events only. Never infer an original
    // from those events: running status and other file encodings are lost.
    if(json.contains("version") && json["version"]!=1) return "Unsupported MIDI arrangement version.";
    if(json.contains("originalBase64")) {
        const auto text=json["originalBase64"].toString();
        if(json["version"]!=1 || text.isEmpty() || text.size()>4*((maxBytes+2)/3))
            return "Expected a version 1 MIDI arrangement with an original file up to 8 MiB.";
        const auto encoded=text.toLatin1();
        auto raw=QByteArray::fromBase64(encoded,QByteArray::AbortOnBase64DecodingErrors);
        Song check;
        if(raw.isEmpty() || raw.toBase64()!=encoded || !check.read(raw).isEmpty())
            return "Invalid original MIDI file.";
        draft.imported=std::move(raw);
    }
    draft.format=json["format"].toInt(-1);
    draft.division=json["division"].toInt(-1);
    auto rows=json["tracks"].toArray();
    draft.tracks=rows.size();
    if(rows.size()>256) return "More than 256 tracks.";
    for(int t=0;t<rows.size();++t) {
        if(!rows[t].isArray()) return "Expected an array of MIDI events.";
        for(auto item:rows[t].toArray()) {
            const auto v=item.toArray();
            auto text=v[1].toString().toLatin1();
            auto payload=QByteArray::fromHex(text);
            if(draft.events.size()>=maxEvents || v.size()!=2 || payload.toHex()!=text.toLower())
                return "Expected [tick, hex] for each event.";
            draft.events.append(Event{t,v[0].toInt(-1),payload});
        }
    }
    auto issue=draft.prepare();
    if(issue.isEmpty()) *this=std::move(draft);
    return issue;
}

QString Song::prepare() {
    if(format<0 || format>2 || tracks<1 || tracks>256 || (format==0 && tracks!=1)) return "Invalid MIDI format or track count.";
    if(division<1 || division>65535 || events.size()>maxEvents) return "Invalid time division or event count.";
    double fixed=0;
    if(division&0x8000) {
        const int fps=256-(division>>8);
        if((fps!=24 && fps!=25 && fps!=29 && fps!=30) || !(division&255)) return "Invalid SMPTE time division.";
        fixed=1000./((fps==29?30000./1001:fps)*(division&255));
    }
    std::stable_sort(events.begin(),events.end(),[](auto &a,auto &b) {
        return a.tick==b.tick ? a.track<b.track : a.tick<b.tick;
    });
    struct Clock {int tick=0,bpmUs=500000;double ms=0;};
    QList<Clock> clocks(tracks);
    int total=0;
    for(auto &e:events) {
        const auto &v=e.data;
        if(e.track<0 || e.track>=tracks || e.tick<0 || e.tick>maxTicks || v.isEmpty() ||
           v.size()>maxBytes-total) return "MIDI event out of range.";
        total+=v.size();
        int s=quint8(v[0]);
        if(s<128 || (s>=240 && s!=240 && s!=247 && s!=255)) return "Invalid MIDI status.";
        if(s<240) {
            if(v.size()!=sizeOfMessage(s)) return "Wrong channel message length.";
            for(int i=1;i<v.size();++i) if(quint8(v[i])>127) return "Data byte exceeds 127.";
        } else if(s==255 && (v.size()<2 || quint8(v[1])>=128 || (v[1]==81 && !tempo(v)) ||
                  (v[1]==47 && !isEnd(v)))) return "Invalid MIDI metadata.";
        auto &clock=clocks[format==2?e.track:0];
        clock.ms+=(e.tick-clock.tick)*(fixed?fixed:clock.bpmUs/(1000.*division));
        e.ms=clock.ms;
        clock.tick=e.tick;
        if(tempo(v)) clock.bpmUs=tempo(v);
    }
    return {};
}

QList<NoteSpan> Song::notes() const {
    // Match overlapping strikes in onset order, independently for each voice.
    QHash<int,QList<int>> active;
    QList<NoteSpan> result;
    for(int i=0;i<events.size();++i) {
        const auto &e=events[i];
        const int status=quint8(e.data[0]),channel=status&15;
        if((status&224)!=128) continue;
        const int key=e.data[1],id=(e.track*16+channel)*128+key;
        if(status>=144 && e.data[2]) active[id].append(i);
        else if(active.contains(id)) {
            const int on=active[id].takeFirst();
            if(active[id].isEmpty()) active.remove(id);
            result.append({on,i,e.track,channel,key,events[on].tick,e.tick});
        }
    }
    return result;
}

QString Song::quantize(int grid,int track,int channel) {
    if(grid<1 || grid>65535 || track< -1 || track>=tracks || channel< -1 || channel>15)
        return "Choose a grid of 1–65535 ticks and an existing track and channel.";
    auto snapped=[grid](int tick){return qMin(maxTicks,qRound(double(tick)/grid)*grid);};
    QList<int> lastRelease(tracks);
    for(const auto &n:notes()) {
        if((track>=0 && n.track!=track) || (channel>=0 && n.channel!=channel)) continue;
        const int start=qMin(maxTicks-1,snapped(n.start));
        events[n.on].tick=start;
        events[n.off].tick=qMax(snapped(n.end),qMin(maxTicks,start+grid));
        lastRelease[n.track]=qMax(lastRelease[n.track],events[n.off].tick);
    }
    // Keep trailing silence, but never place End of Track before a snapped release.
    for(auto &e:events) if(isEnd(e.data)) e.tick=qMax(e.tick,lastRelease[e.track]);
    return prepare();
}

QString Song::removeNote(int index) {
    for(const auto &n:notes())if(n.on==index) {
        events.removeAt(n.off);
        events.removeAt(n.on);
        return prepare();
    }
    return "Choose an existing paired note.";
}

QString Song::removeTrack(int index) {
    if(index<0 || index>=tracks || tracks<=1)return "Select one track and keep at least one.";
    events.removeIf([index](const Event &e){return e.track==index;});
    for(auto &e:events)if(e.track>index)--e.track;
    --tracks;
    return prepare();
}

QString Song::adjustNote(int index,int start,int end,int key) {
    if(start<0 || end<=start || end>maxTicks || key<0 || key>127)
        return "Choose a valid pitch and a positive duration inside the timeline.";
    const auto pairs=notes();
    auto found=std::find_if(pairs.begin(),pairs.end(),[index](const auto &n){return n.on==index;});
    if(found==pairs.end()) return "Choose an existing paired note.";
    for(const auto &n:pairs) {
        if(n.on==index || n.track!=found->track || n.channel!=found->channel) continue;
        if(n.key==key && start<n.end && end>n.start) return "This pitch is occupied on the same channel.";
    }
    // Insert after existing releases and before any new onset at the end tick.
    Event on=events[index],off=events[found->off];
    on.tick=start;off.tick=end;
    on.data[1]=off.data[1]=char(key);
    events.removeAt(found->off);
    events.removeAt(index);
    auto at=std::lower_bound(events.begin(),events.end(),end,[](const Event &e,int tick){return e.tick<tick;});
    events.insert(at,off);
    events.append(on);
    for(auto &e:events) if(e.track==found->track && isEnd(e.data)) e.tick=qMax(e.tick,end);
    return prepare();
}

Obj Song::lane(const Obj &args) const {
    const int track=args["track"].toInt(-1),channel=args["channel"].toInt(-1),cc=args["controller"].toInt(-2);
    const int start=args["start"].toInt(),end=args["end"].toInt(maxTicks);
    const auto operation=args["operation"].toString("inspect");
    const bool ramp=operation=="ramp",inspect=operation=="inspect";
    if(!inspect && !ramp && operation!="clear") return studio_mcp::error("Choose inspect, ramp or clear.");
    if(track<0 || track>=tracks || channel<0 || channel>15 || cc< -1 || cc>127)
        return studio_mcp::error("Choose an existing track, channel 0–15 and controller -1 to 127.");
    if(start<0 || end<start || end>maxTicks || (!inspect && (!args.contains("start") || !args.contains("end"))))
        return studio_mcp::error("Set an inclusive tick range with end at or after start.");
    const int limit=cc<0?16383:127;
    const int from=args["from"].toInt(-1),to=args["to"].toInt(from),spacing=args["spacing"].toInt(1);
    if(ramp && (spacing<=0 || spacing>maxTicks || from<0 || to<0 || from>limit || to>limit || (end==start && from!=to)))
        return studio_mcp::error(QString("Use values 0–%1 and positive spacing. For one tick, set equal values.").arg(limit));
    if(ramp && 1+(end-start+spacing-1)/spacing>4096)
        return studio_mcp::error("Limit a ramp to 4,096 points. Increase spacing or shorten the range.");
    auto matches=[=](const Event &e) {
        return e.track==track && e.tick>=start && e.tick<=end && e.data.size()==3 &&
            quint8(e.data[0])==((cc<0?224:176)+channel) && (cc<0 || quint8(e.data[1])==cc);
    };
    Arr points;
    int removed=0;
    Song draft;
    if(!inspect) {
        draft=*this;
        draft.events.clear();
    }
    for(const auto &event:events) if(matches(event)) {
        if(inspect) points.append(Arr{event.tick,cc<0?event.data[1]+128*event.data[2]:int(event.data[2])});
        else ++removed;
    }
    if(ramp) {
        for(int tick=start;;tick=qMin(end,tick+spacing)) {
            const int v=rampValue(from,to,start,end,tick,args["smooth"].toBool());
            const auto payload=QByteArray(1,char((cc<0?224:176)+channel))+char(cc<0?(v&127):cc)+char(cc<0?v>>7:v);
            draft.events.append(Event{track,tick,payload});
            points.append(Arr{tick,v});
            if(tick==end) break;
        }
    }
    Obj result{{"points",points},{"maximum",limit},{"removed",removed}};
    if(!inspect) {
        // Stable ordering puts the new control before notes at the same tick.
        for(const auto &event:events) if(!matches(event)) draft.events.append(event);
        auto issue=draft.prepare();
        if(!issue.isEmpty()) return studio_mcp::error(issue);
        result["song"]=draft.json();
    }
    return result;
}

Obj Song::json() const {
    QList<Arr> rows(tracks);
    for(const auto &e:events) rows[e.track].append(Arr{e.tick,QString::fromLatin1(e.data.toHex())});
    Arr data;
    for(auto row:rows) data.append(row);
    Obj document{{"division",division},{"format",format},{"tracks",data}};
    if(hasOriginal()) {
        document["version"]=1;
        document["originalBase64"]=QString::fromLatin1(imported.toBase64());
    }
    return document;
}

QByteArray Song::bytes(bool original) const {
    if(original) return imported;
    QByteArray result="MThd"+number(6,4)+number(format,2)+number(tracks,2)+number(division,2);
    QList<QByteArray> rows(tracks);
    QList<int> last(tracks,0),end(tracks,0);
    for(const auto &e:events) {
        auto &row=rows[e.track];
        if(isEnd(e.data)) {end[e.track]=e.tick;continue;}
        row+=variable(e.tick-last[e.track]);
        last[e.track]=e.tick;
        if(quint8(e.data[0])<240) row+=e.data;
        else {
            const int skip=quint8(e.data[0])==255?2:1;
            row+=e.data.left(skip)+variable(e.data.size()-skip)+e.data.mid(skip);
        }
    }
    for(int t=0;t<tracks;++t) {
        auto &row=rows[t];
        row+=variable(qMax(0,end[t]-last[t]))+QByteArray::fromHex("ff2f00");
        result+="MTrk"+number(row.size(),4)+row;
    }
    return result;
}

Song Song::fromClip(const QString &clip) {
    Song song;
    int tick=0;
    QList<score::Note> runs;
    int tempoUs=0;
    if(score::timed(clip)) {
        score::Sequence s;
        if(!s.parse(clip).isEmpty()) return {};
        song.division=score::ppq;
        tempoUs=s.tempo;
        runs=s.runs();
    } else {
        const int step=clip.section('|',1,1).toInt();
        song.division=4*step;
        tempoUs=4000*step;
        for(auto pitch:clip.section('|',2).split(',')) runs.append(score::Note{pitch.toInt(),step});
    }
    if(tempoUs!=500000) song.events.append(Event{0,0,QByteArray::fromHex("ff51")+number(tempoUs,3)});
    song.events.append(Event{0,0,QByteArray::fromHex("ff03")+clip.section('|',0,0).toUtf8()});
    for(auto note:runs) {
        const int hz=note.hz,step=note.ticks;
        if(hz>0) {
            double p=69+12*std::log2(hz/440.);
            int key=qBound(0,qRound(p),127);
            int bend=qBound(0,qRound(8192+4096*(p-key)),16383);
            song.events.append(Event{0,tick,QByteArray(1,char(0xe0))+char(bend&127)+char(bend>>7)});
            song.events.append(Event{0,tick,QByteArray(1,char(0x90))+char(key)+char(100)});
            song.events.append(Event{0,tick+step,QByteArray(1,char(0x80))+char(key)+char(0)});
        }
        tick+=step;
    }
    song.events.append(Event{0,tick,QByteArray::fromHex("ff2f")});
    song.prepare();
    return song;
}

namespace {
// Original additive patches, one per group of eight MIDI programs. The
// coefficients and envelopes travel with Studio for offline preview and WAV.
struct Patch {
    double second,third,fourth,attackMs,decay;
};
constexpr Patch studioBank[] = {
    {.34,.17,.08,  3, 1.8}, // piano
    {.04,.13,.52,  1, 6.2}, // chromatic percussion
    {.56,.10,.26,  5, 0.0}, // organ
    {.37,.19,.04,  2, 3.8}, // guitar
    {.22,.08,.03,  4, 1.4}, // bass
    {.43,.29,.19, 52, 0.1}, // strings
    {.30,.21,.17, 81, 0.0}, // ensemble
    {.54,.38,.28, 16, 0.3}, // brass
    {.12,.41,.09, 19, 0.1}, // reed
    {.11,.04,.01, 24, 0.2}, // pipe
    {.06,.36,.02,  2, 0.0}, // synth lead
    {.19,.15,.07,145, 0.0}, // synth pad
    {.18,.36,.42, 63, 0.6}, // synth effects
    {.49,.22,.33,  3, 3.0}, // plucked instruments
    {.38,.14,.12,  1, 9.0}, // percussive
    {.09,.42,.29, 11, 4.0}  // effects
};
double patchSample(int program,double phase,double step,double seconds) {
    const auto &p=studioBank[program/8];
    const double color=.8+.055*(program%8);
    const double attack=qMin(1.,seconds*1000/(p.attackMs*color));
    const double envelope=attack*(p.decay?std::exp(-seconds*p.decay/color):1.);
    // Use the sine recurrence to keep high partials below Nyquist.
    const double angle=6.28318530718*phase;
    const double s=std::sin(angle),c=std::cos(angle);
    const double two=2*s*c,three=2*c*two-s,four=2*c*three-two;
    const double overtones=(step<.25?p.second*two:0)+(step<1./6?p.third*three:0)
                           +(step<.125?p.fourth*four:0);
    return step<.5?envelope*(s+color*overtones):0;
}
struct Voice {int key,channel;double level,phase=0;quint32 noise=1;bool released=false;int age=0,program=0;};
struct Synth {
    QList<Voice> voices;
    struct Channel {double bend=0,volume=1,expression=1;bool sustain=false;int program=0;};
    Channel channels[16];
    bool dropped=false;
    void message(const QByteArray &v) {
        int channel=quint8(v[0])&15,status=quint8(v[0])&240;
        if(status==240) return;
        auto &c=channels[channel];
        int note=v[1],value=v.size()>2?v[2]:0;
        if(status==144 || status==128) {
            for(int i=voices.size()-1;i>=0;--i) {
                auto &a=voices[i];
                if(a.channel!=channel || a.key!=note) continue;
                if((status==144 && value) || !c.sustain) voices.removeAt(i);
                else a.released=true;
            }
            if(status==144 && value) {
                if(voices.size()==64) {voices.removeFirst();dropped=true;}
                voices.append(Voice{note,channel,value/127.});
                voices.last().program=c.program;
            }
        } else if(status==224) c.bend=((value*128+note)-8192)/4096.;
        else if(status==192) c.program=note;
        else if(status==176) {
            if(note==64) c.sustain=value>=64;
            if(note==7) c.volume=value/127.;
            if(note==11) c.expression=value/127.;
            if(note==120 || note==123 || (note==64 && !c.sustain))
                voices.removeIf([=](const Voice &a){return a.channel==channel && (note!=64 || a.released);});
        }
    }
    double hz(const Voice &v) const {return 440.*std::exp2((v.key+channels[v.channel].bend-69)/12.);}
};
QList<Event> selection(const Song &song,int track,int channel) {
    QList<Event> selected;
    for(const auto &e:song.events) {
        if(track>=0 && e.track!=track) continue;
        int s=quint8(e.data[0]);
        if(channel>=0 && s<240 && (s&15)!=channel) continue;
        selected.append(e);
    }
    return selected;
}
}

int Song::suggestedStep(int track,int fallback) const {
    // Use a repeated onset interval only when a clear majority agree.
    QMap<int,int> counts;
    int last=-1,total=0;
    for(const auto &event:events) {
        if((track>=0 && event.track!=track) || (quint8(event.data[0])&240)!=144 || !event.data[2]) continue;
        const int time=qRound(event.ms);
        if(last>=0 && time>last) {
            ++total;
            ++counts[time-last];
        }
        last=time;
    }
    for(auto i=counts.cbegin();i!=counts.cend();++i)
        if(i.key()>=40 && i.key()<=2000 && i.value()>=3 && i.value()*2>total) return i.key();
    return fallback;
}

Obj Song::reduce(QString name,int step,int track,int channel,QString mode,int start) const {
    if(step<40 || step>2000 || start<0 || track< -1 || track>=tracks || channel< -1 || channel>15 ||
       (mode!="high" && mode!="low" && mode!="arp")) return studio_mcp::error("Check step, range, track, channel and voice selection.");
    if(format==2 && track<0) return studio_mcp::error("Choose one independent sequence.");
    auto input=selection(*this,track,channel);
    if(input.isEmpty() || input.last().ms<=start) return studio_mcp::error("No events in this range.");
    int count=qBound(1,int(std::ceil((qMin(32.*step,input.last().ms-start)-1e-6)/step)),32);
    Synth synth;
    QStringList pitches,warnings;
    const double trimmed=input.last().ms-start-count*step;
    if(trimmed>1e-6) {
        warnings<<"Trimmed after 32 steps.";
        for(auto n:notes()) {
            if((track>=0 && n.track!=track) || (channel>=0 && n.channel!=channel))continue;
            if(events[n.off].ms>start+32*step+1e-6) {
                warnings<<QString("Track %1 · note %2 at tick %3 exceeds the grid. Use Arrange full take.").arg(n.track+1).arg(n.key).arg(n.start);
                break;
            }
        }
    }
    // A strike wholly between sample points still deserves an empty step.
    // Keep source event indices so the roll can mark any omitted notes.
    QMap<int,QList<int>> strikes;
    QJsonArray omitted;
    for(int j=0;j<events.size();++j) {
        const auto &e=events[j];
        if((track>=0 && track!=e.track) || (channel>=0 && channel!=(e.data[0]&15)) ||
           (quint8(e.data[0])&240)!=144 || !e.data[2]) continue;
        if(e.ms<start || e.ms>=start+count*step) continue;
        strikes[int((e.ms-start+.00001)/step)].append(j);
    }
    int pos=0,peak=0,clipped=0,lost=0,changes=0;
    double timing=0;
    for(int i=0;i<count;++i) {
        const double now=double(start)+i*step;
        while(pos<input.size() && input[pos].ms<=now+.00001) {
            const auto &message=input[pos++].data;
            if((quint8(message[0])&240)==144 && message[2]>0 && input[pos-1].ms>=start) {
                timing=qMax(timing,now-input[pos-1].ms);
                if(pos<input.size() && input[pos].ms<=now) ++changes;
            }
            synth.message(message);
        }
        QList<double> values;
        for(auto &voice:synth.voices) values<<synth.hz(voice);
        peak=qMax(peak,int(values.size()));
        std::sort(values.begin(),values.end());
        int pitch=values.isEmpty()?0:qRound(mode=="arp"?values[i%values.size()]:mode=="low"?values.first():values.last());
        if(!pitch && !strikes.value(i).isEmpty()) {
            const auto &e=events[strikes.value(i).first()];
            const double late=e.ms-now;
            if(late>.00001) {
                auto ahead=synth;
                for(int j=pos;j<input.size() && input[j].ms<=e.ms+.00001;++j) ahead.message(input[j].data);
                QList<double> candidates;
                for(const auto &v:ahead.voices) candidates.append(ahead.hz(v));
                if(!candidates.isEmpty()) {
                    std::sort(candidates.begin(),candidates.end());
                    pitch=qRound(mode=="low"?candidates.first():candidates.last());
                    ++changes;
                }
            }
        }
        if(pitch && (pitch<40 || pitch>5000)) {++clipped;pitch=0;}
        pitches<<QString::number(pitch);
    }
    for(const auto &e:input) {
        auto s=quint8(e.data[0]);
        if(s>=160 && s<240 && s!=224) ++lost;
    }
    bool any=false;
    for(const auto &p:pitches) if(p!="0") any=true;
    for(const auto &n:notes()) {
        if((track>=0 && n.track!=track) || (channel>=0 && n.channel!=channel)) continue;
        const double a=events[n.on].ms-start,b=events[n.off].ms-start;
        bool found=false;
        for(int i=qMax(0,int(std::floor(a/step)));i<count && i*step<b;++i) {
            const double hz=pitches[i].toDouble();
            if(hz>0 && qAbs(69+12*std::log2(hz/440.)-n.key)<.55) {found=true;break;}
        }
        if(!found) omitted.append(n.on);
    }
    if(!any) warnings<<"No audible steps. Adjust Start ms or Step ms.";
    if(!omitted.isEmpty()) warnings<<QString("%1 notes missing or shifted in pitch.").arg(omitted.size());
    if(peak>1) warnings<<QString("%1 simultaneous voices reduced to one.").arg(peak);
    if(clipped) warnings<<QString("%1 steps outside 40–5000 Hz muted.").arg(clipped);
    if(lost) warnings<<"Instruments and controller data are not stored in tone clips.";
    if(changes || timing>.01) warnings<<"The grid may miss short notes or shift their starts.";
    auto clip=name+"|"+QString::number(step)+"|"+pitches.join(',');
    auto issue=validateRules(Arr{QJsonValue(Arr{"start","always","","music",clip})},GameKind::Tiles);
    if(!issue.isEmpty()) return studio_mcp::error(issue);
    return {{"clip",clip},{"audible",any},{"omitted",omitted},{"peakVoices",peak},{"mutedSteps",clipped},
            {"trimmedMs",trimmed>1e-6?trimmed:0.},{"warnings",Arr::fromStringList(warnings)},{"maxOnsetDelayMs",timing},{"steps",count},{"bytes",clip.toUtf8().size()}};
}

QByteArray Song::vgm(int track,int channel,QString chip) const {
    if(format==2 && track<0) return {};
    auto input=selection(*this,track,channel);
    if(input.isEmpty() || input.last().ms>180000) return {};
    Synth synth;
    studio_chip::Stream log(chip);
    for(const auto &event:input) {
        if(quint8(event.data[0])>=240) continue;
        synth.message(event.data);
        QList<studio_chip::Note> notes;
        for(auto &voice:synth.voices) {
            notes.append({voice.channel*128+voice.key,synth.hz(voice),voice.level*synth.channels[voice.channel].volume*synth.channels[voice.channel].expression});
            if(notes.size()==9) break;
        }
        log.update(event.ms,notes);
    }
    return log.finish(input.last().ms);
}

QByteArray Song::render(int track,int channel,QString chip,int rate) const {
    if(format==2 && track<0) return {};
    auto input=selection(*this,track,channel);
    if(input.isEmpty() || input.last().ms>180000 || input.last().ms<=0) return {};
    const bool nes=chip=="nes",dmg=chip=="dmg",sid=chip=="sid";
    const bool modeled=nes || dmg || sid;
    const bool external=!modeled && chip!="studio";
    Synth synth;
    QByteArray data;
    if(external) {
        data=studio_chip::emulate(vgm(track,channel,chip),rate,qRound(input.last().ms*rate/1000.));
        if(data.isEmpty()) return {};
    }
    if(!external) for(const auto &e:input) {
        const int end=qRound(e.ms*rate/1000.);
        if(end>data.size()/2) {
            double steps[64];
            const int count=qMin(int(synth.voices.size()),modeled?3:64);
            for(int i=0;i<count;++i) {
                double hz=synth.hz(synth.voices[i]);
                if(nes || dmg) {
                    const double clock=nes?1789773./(i==2?32:16):131072.;
                    hz=clock/qBound(1,qRound(clock/hz),2048);
                }
                steps[i]=hz/rate;
            }
            while(data.size()/2<end) {
                double sum=0;
                for(int i=0;i<count;++i) {
                    auto &v=synth.voices[i];
                    auto &c=synth.channels[v.channel];
                    const double p=v.phase;
                    double wave;
                    if(modeled && v.channel==9) {
                        if(p<steps[i]) {
                            auto bit=(v.noise^(v.noise>>1))&1;
                            v.noise=(v.noise>>1)|(bit<<14);
                        }
                        wave=(v.noise&1)?1:-1;
                    } else if(nes) {
                        wave=i==2?1-4*std::abs(std::floor(32*p)/32-.5):
                            (p<(i?.5:.25)?1.:-1.)+(i?0:.5);
                    } else if(dmg) {
                        wave=i==0?std::round(7*std::sin(std::floor(p*32)*6.28318530718/32))/7:
                            (p<(i==1?.5:.125)?1.:-1.)+(i==1?0:.75);
                    } else if(sid) {
                        wave=i==0?2*p-1:i==1?(p<.375?1.25:-.75):1-4*std::abs(p-.5);
                    } else {
                        // Offline Studio preview uses a small procedural bank.
                        // Keep the chip models and the exported tone grid separate.
                        const double t=double(v.age++)/rate;
                        if(v.channel==9) {
                            v.noise=1664525u*v.noise+1013904223u;
                            const double noise=(v.noise>>16)/32768.-1;
                            const bool kick=v.key==35 || v.key==36;
                            const bool hat=v.key==42 || v.key==44 || v.key==46;
                            wave=kick?std::sin(6.28318530718*(56*t+2*(1-std::exp(-42*t))))*std::exp(-16*t):
                                (noise+(hat?0.:.45*std::sin(6.28318530718*p)))*std::exp(-(hat && v.key!=46?52:14)*t);
                        } else {
                            wave=patchSample(v.program,p,steps[i],t);
                        }
                    }
                    sum+=wave*v.level*c.volume*c.expression;
                    v.phase+=steps[i];
                    v.phase-=std::floor(v.phase);
                }
                auto sample=qToLittleEndian(qint16(qBound(-32000.,sum*4400,32000.)));
                data.append(reinterpret_cast<const char*>(&sample),2);
            }
        }
        synth.message(e.data);
    }
    QByteArray wav;
    QDataStream out(&wav,QIODevice::WriteOnly);
    out.setByteOrder(QDataStream::LittleEndian);
    out.writeRawData("RIFF",4);out<<quint32(36+data.size());
    out.writeRawData("WAVEfmt ",8);out<<quint32(16)<<quint16(1)<<quint16(1)<<quint32(rate)
        <<quint32(rate*2)<<quint16(2)<<quint16(16);
    out.writeRawData("data",4);out<<quint32(data.size());
    return wav+data;
}

Obj tool(const QString &name,const Obj &args,const QString &target) {
    if(name=="audio.arrange") return score::command(args);
    if(name=="midi.ports") {
        auto result=ports();
        if(!args.contains("remember")) return result;
        if(!args["confirm"].toBool()) return studio_mcp::error("Saving a MIDI preference requires confirm=true.");
        auto label=args["remember"].toString();
        if(label!="virtual" && QCoreApplication::arguments().value(1)!="--mcp-device")
            return studio_mcp::error("Remembering a physical keyboard requires --mcp-device.");
        auto error=rememberInput(result["inputs"].toArray(),label);
        if(!error.isEmpty()) return studio_mcp::error(error);
        return ports();
    }
    if(name=="audio.chips") return {{"chips",Arr::fromStringList(studio_chip::chips())}};
    Song song;
    QString issue;
    if(name=="tracker.read") {
        QString report;
        issue=studio_tracker::read(target,song,report);
        if(!issue.isEmpty()) return studio_mcp::error(issue);
        return {{"song",song.json()},{"report",report}};
    }
    if(name=="midi.read") {
        QFile f(target);
        if(!f.open(QIODevice::ReadOnly) || f.size()>maxBytes) return studio_mcp::error("Cannot read MIDI file (8 MiB maximum).");
        issue=song.read(f.readAll(),args["includeOriginal"].toBool());
    } else if(name=="midi.from_clip") {
        auto clip=args["clip"].toString();
        issue=validateRules(Arr{QJsonValue(Arr{"start","always","","musicOnce",clip})},GameKind::Tiles);
        if(issue.isEmpty() && !clip.startsWith("arg.")) {
            song=Song::fromClip(clip);
            return {{"song",song.json()},{"tuning","Nearest MIDI key plus pitch bend assuming ±2 semitones. Game Hz remain unchanged."}};
        }
        if(issue.isEmpty()) issue="Choose a literal clip.";
    } else issue=song.fromJson(args["song"].toObject());
    if(!issue.isEmpty()) return studio_mcp::error(issue);
    int track=args["track"].toInt(-1),channel=args["channel"].toInt(-1);
    if(name=="midi.notes") {
        const bool pattern=args.contains("hits") || args.contains("strength") || args.contains("swing") ||
                           args.contains("velocity") || args.contains("transpose") || (args.contains("grid") && args.contains("start"));
        if(pattern) {
            if(args.contains("remove") || args.contains("index") || args.contains("key") ||
               (args.contains("hits") && (args.contains("strength") || args.contains("swing") || args.contains("end") ||
                                         args.contains("velocity") || args.contains("transpose"))))
                return studio_mcp::error("Choose one range, drum edit or individual note operation.");
            issue=editPattern(song,args);
            if(!issue.isEmpty()) return studio_mcp::error(issue);
        }
        if(args.contains("remove")) {
            const bool note=args["remove"]=="note";
            if((!note && args["remove"]!="track") || args.contains("grid") || args.contains("channel") ||
               args.contains("start") || args.contains("end") || args.contains("key") || args.contains(note?"track":"index"))
                return studio_mcp::error("Choose remove=note with index or remove=track with track.");
            issue=note?song.removeNote(args["index"].toInt(-1)):song.removeTrack(track);
            if(!issue.isEmpty())return studio_mcp::error(issue);
        }
        if(!pattern && args.contains("grid")) {
            for(auto key:{"index","start","end","key"}) if(args.contains(key))
                return studio_mcp::error("Quantize separately from editing a note.");
            issue=song.quantize(args["grid"].toInt(),track,channel);
            if(!issue.isEmpty()) return studio_mcp::error(issue);
        }
        if(!args.contains("remove") && args.contains("index")) {
            int index=args["index"].toInt(-1);
            const auto notes=song.notes();
            auto it=std::find_if(notes.begin(),notes.end(),[index](const auto &n){return n.on==index;});
            if(it==notes.end()) return studio_mcp::error("Choose a note index from midi.notes.");
            issue=song.adjustNote(index,args["start"].toInt(it->start),args["end"].toInt(it->end),args["key"].toInt(it->key));
            if(!issue.isEmpty()) return studio_mcp::error(issue);
        } else if(!pattern && (args.contains("start") || args.contains("end") || args.contains("key")))
            return studio_mcp::error("Choose a note index to edit.");
        Arr result;
        for(const auto &n:song.notes())
            result.append(Obj{{"index",n.on},{"track",n.track},{"channel",n.channel},{"key",n.key},{"start",n.start},{"end",n.end}});
        return {{"notes",result},{"song",song.json()}};
    }
    if(name=="midi.lane") return song.lane(args);
    if(name=="midi.convert") {
        if(args["arrange"].toBool()) {
            if(args.contains("startMs") || args.contains("mode") || args.contains("stepMs"))
                return studio_mcp::error("Choose the full arrangement or a fixed-step conversion.");
            return score::fromMidi({{"song",song.json()},{"track",track},{"channel",channel}},args["name"].toString());
        }
        const auto mode=args["mode"].toString("high");
        const int start=args["startMs"].toInt();
        const int step=args.contains("stepMs")?args["stepMs"].toInt():song.suggestedStep(track,125);
        auto result=song.reduce(args["name"].toString(),step,track,channel,mode,start);
        if(args["includeSource"].toBool() && !result.contains("error"))
            result["source"]=Obj{{"song",song.json()},{"track",track},{"channel",channel},{"mode",mode},{"startMs",start}};
        return result;
    }
    if(name=="midi.write" && (target.endsWith(".mid",Qt::CaseInsensitive) || target.endsWith(".midi",Qt::CaseInsensitive))) {
        const bool original=args["original"].toBool();
        if(original && !song.hasOriginal()) return studio_mcp::error("No imported MIDI file. Use midi.read with includeOriginal=true.");
        return studio_mcp::writeNew(target,song.bytes(original));
    }
    if(name=="midi.render" && target.endsWith(".wav",Qt::CaseInsensitive)) {
        const auto chip=args["chip"].toString("studio");
        if(!studio_chip::chips().contains(chip)) return studio_mcp::error("Unknown or unavailable chip. See audio.chips.");
        return studio_mcp::writeNew(target,song.render(track,channel,chip));
    }
    if(name=="midi.vgm" && target.endsWith(".vgm",Qt::CaseInsensitive)) {
        auto chip=args["chip"].toString();
        if(!QStringList{"sn76489","ym2413","ym2612"}.contains(chip)) return studio_mcp::error("Select sn76489, ym2413 or ym2612.");
        return studio_mcp::writeNew(target,song.vgm(track,channel,chip));
    }
    if(args.contains("path") && name!="midi.read") return studio_mcp::error("Check the file extension.");
    return {{"song",song.json()}};
}
}
