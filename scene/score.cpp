#include "score.hpp"
#include "gameplay.hpp"
#include "midi.hpp"
#include "mcp.hpp"
#include <QRegularExpression>
#include <cmath>

namespace score {
using Obj=QJsonObject;
using Arr=QJsonArray;
using studio_mcp::error;

static int integer(const QString &s) {
    bool ok;
    const int n=s.toInt(&ok);
    return ok && QString::number(n)==s?n:INT_MIN;
}

bool Sequence::loopAudible() const {
    for(int i=first;i<end;++i)
        for(auto note:patterns[order[i]].notes) if(note.hz)return true;
    return false;
}

QList<Note> Sequence::runs() const {
    QList<Note> out;
    for(int id:order) for(auto n:patterns[id].notes) {
        if(n.hz<0) out.last().ticks+=n.ticks;
        else out.append(n);
    }
    return out;
}

static QString check(Sequence &s) {
    if(s.tempo<150000 || s.tempo>8000000) return "Set 150000–8000000 microseconds per quarter note.";
    if(s.patterns.isEmpty() || s.patterns.size()>maxPatterns) return "Keep 1–32 patterns.";
    if(s.order.isEmpty() || s.order.size()>maxSlots) return "Keep 1–64 timeline entries.";
    if(s.first<0 || s.first>=s.end || s.end>s.order.size()) return "Choose a nonempty loop inside the timeline.";
    QSet<QString> names;
    int stored=0;
    for(const auto &p:s.patterns) {
        if(p.name.trimmed()!=p.name || p.name.isEmpty() || p.name.size()>40 || names.contains(p.name))
            return "Use unique pattern names of 1–40 characters without surrounding spaces.";
        names.insert(p.name);
        if(p.notes.isEmpty()) return p.name+" needs at least one note or rest.";
        for(int i=0;i<p.notes.size();++i) {
            const auto n=p.notes.at(i);
            const auto where=QString("%1 · event %2 · ").arg(p.name).arg(i+1);
            if(++stored>maxEvents) return where+"Exceeded 256 stored events. Repeat a pattern on the timeline.";
            if(n.ticks<1 || n.ticks>576000 || qint64(n.ticks)*s.tempo<1000*ppq)
                return where+"Use 1–576000 ticks, lasting at least one millisecond.";
            if(n.hz < -5000 || n.hz>5000 || (n.hz && n.hz>-40 && n.hz<40))
                return where+"Use 40–5000 Hz or zero for a rest.";
            if(i && n.hz<0 && qAbs(p.notes[i-1].hz)!=-n.hz)
                return where+"A tie must continue the same pitch.";
        }
    }
    s.ticks=s.loopStart=s.loopEnd=0;
    int previous=0,count=0;
    for(int i=0;i<s.order.size();++i) {
        int id=s.order[i];
        if(id<0 || id>=s.patterns.size()) return QString("Missing pattern at timeline position %1.").arg(i+1);
        const auto &p=s.patterns.at(id);
        if(i==s.first) s.loopStart=s.ticks;
        for(int j=0;j<p.notes.size();++j) {
            auto n=p.notes.at(j);
            if(n.hz<0 && previous!=-n.hz) return p.name+" · Tie needs the same pitch before this entry.";
            previous=qAbs(n.hz);
            s.ticks+=n.ticks;
            if(++count>4096 || s.length()>180000)
                return QString("%1 · position %2 · event %3 exceeds 4096 played events or 180 seconds.").arg(p.name).arg(i+1).arg(j+1);
        }
        if(i+1==s.end) s.loopEnd=s.ticks;
    }
    // A loop restarts with a fresh attack. A tied pickup has no preceding
    // release at the jump and would otherwise only work on the first pass.
    if(s.patterns[s.order[s.first]].notes.first().hz<0) return "Begin the loop on a note or rest, not a tie.";
    return {};
}

QString Sequence::parse(const QString &clip) {
    *this=Sequence{};
    const auto fields=clip.split('|');
    if(fields.size()!=5 || fields[1]!="T1" || clip.size()>maxBytes) return "Expected a T1 score within 4096 bytes.";
    const auto timing=fields[2].split(':');
    if(timing.size()!=3) return "Missing score tempo or loop.";
    tempo=integer(timing[0]); first=integer(timing[1]); end=integer(timing[2]);
    for(auto id:fields[3].split(',')) order<<integer(id);
    for(auto row:fields[4].split(';')) {
        Pattern p{QString("Pattern %1").arg(patterns.size()+1),{}};
        for(auto pair:row.split(',')) {
            const auto f=pair.split(':');
            if(f.size()!=2) return "Expected pitch and duration in ticks.";
            p.notes.append(Note{integer(f[0]),integer(f[1])});
        }
        patterns<<p;
    }
    return check(*this);
}

int duration(const QString &clip) {
    if(!timed(clip)) return clip.section('|',1,1).toInt()*(1+clip.count(','));
    Sequence s;
    return s.parse(clip).isEmpty()?s.length():0;
}
QString description(const QString &clip) {
    if(!timed(clip)) return clip.section('|',1,1)+" ms";
    return QString("Arrangement · %1 ms").arg(duration(clip));
}

Obj Sequence::json() const {
    Arr rows,slotsList;
    for(const auto &p:patterns) {
        Arr notes;
        for(auto n:p.notes) notes.append(Arr{qAbs(n.hz),n.ticks,n.hz<0});
        rows.append(Obj{{"name",p.name},{"events",notes}});
    }
    for(int id:order) slotsList.append(id);
    return {{"version",1},{"tempoUs",tempo},{"patterns",rows},{"order",slotsList},{"loopStart",first},{"loopEnd",end}};
}

static QString readSource(const Obj &doc,Sequence &s) {
    if(doc["version"]!=1) return "Expected arrangement version 1.";
    s.tempo=doc["tempoUs"].toInt(-1);
    s.first=doc["loopStart"].toInt(-1);
    s.end=doc["loopEnd"].toInt(-1);
    if(doc["order"].toArray().size()>maxSlots || doc["patterns"].toArray().size()>maxPatterns)
        return "Use up to 32 patterns and 64 timeline entries.";
    for(auto v:doc["order"].toArray()) s.order<<v.toInt(-1);
    for(auto v:doc["patterns"].toArray()) {
        auto row=v.toObject();
        Pattern p{row["name"].toString(),{}};
        for(auto event:row["events"].toArray()) {
            auto f=event.toArray();
            if(f.size()<2 || f.size()>3 || (f.size()==3 && !f[2].isBool()) || f[0].toInt(-1)<0 || (f[2].toBool() && f[0]==0))
                return p.name+" · Expected [Hz, ticks, optional tie].";
            if(p.notes.size()>=maxEvents) return p.name+" · Event 257 exceeds 256 stored events.";
            p.notes.append(Note{f[2].toBool()?-f[0].toInt():f[0].toInt(),f[1].toInt(-1)});
        }
        s.patterns<<p;
    }
    return check(s);
}

static QString edit(Sequence &s,const Obj &a) {
    for(auto it=a.begin();it!=a.end();++it) {
        const auto key=it.key();
        if(key=="operation" || key=="label") {
            if(!it.value().isString()) return "Expected text for "+key+".";
        } else if(key=="tie") {
            if(!it.value().isBool())return "Tie must be true or false.";
        } else if(!QStringList{"pattern","position","to","loopStart","loopEnd","tempoUs",
                               "index","count","hz","ticks","grid","semitones"}.contains(key)
                  || it.value().toInt(INT_MIN)==INT_MIN) return "Unknown or invalid edit field "+key+".";
    }
    if(!a.isEmpty() && !a.contains("operation"))return "Choose an arrangement operation.";
    const auto op=a["operation"].toString("inspect");
    const int id=a["pattern"].toInt(-1), at=a["position"].toInt(-1);
    const auto title=a["label"].toString();
    if(op=="inspect") return {};
    if(op=="markers") {
        s.first=a["loopStart"].toInt(-1);s.end=a["loopEnd"].toInt(-1);
    } else if(op=="tempo") s.tempo=a["tempoUs"].toInt(-1);
    else if(op=="addPattern") s.patterns.append(Pattern{title,{{0,ppq}}});
    else if(op=="removeUse" || op=="move") {
        if(at<0 || at>=s.order.size()) return "Choose a timeline entry.";
        if(op=="move") {
            const int to=a["to"].toInt(-1);
            if(to<0 || to>=s.order.size()) return "Choose a destination on the timeline.";
            s.order.move(at,to);
        } else {
            if(s.order.size()==1) return "Keep at least one timeline entry.";
            s.order.removeAt(at);
            if(at<s.first) --s.first;
            if(at<s.end) --s.end;
            if(s.first==s.end) {s.first=qMin(s.first,int(s.order.size())-1);s.end=s.first+1;}
        }
    } else {
        if(id<0 || id>=s.patterns.size()) return "Choose a pattern.";
        auto &p=s.patterns[id];
        if(op=="place") {
            if(at<0 || at>s.order.size()) return "Choose a timeline insertion position.";
            if(at<s.first) ++s.first;
            if(at<s.end || (at==s.end && at==s.order.size())) ++s.end;
            s.order.insert(at,id);
        } else if(op=="duplicate") s.patterns.append(Pattern{title,p.notes});
        else if(op=="rename") p.name=title;
        else if(op=="removePattern") {
            if(s.order.contains(id)) return QString("Remove the %1 timeline uses of %2 first.").arg(s.order.count(id)).arg(p.name);
            s.patterns.removeAt(id);
            for(auto &n:s.order) if(n>id) --n;
        } else {
            const int start=a["index"].toInt(-1), count=a["count"].toInt(1);
            if(start<0 || start>p.notes.size() || count<1 || (op!="insert" && count>p.notes.size()-start))
                return "Select existing events in the pattern.";
            if(op=="remove") p.notes.remove(start,count);
            else if(op=="insert" || op=="set") {
                int hz=a["hz"].toInt(-1), ticks=a["ticks"].toInt(-1);
                if(hz<0 || (a["tie"].toBool() && !hz)) return "Choose a pitch for a tie or turn off Tie for a rest.";
                const Note n{a["tie"].toBool()?-hz:hz,ticks};
                if(op=="insert") p.notes.insert(start,n);
                else for(int i=start;i<start+count;++i) p.notes[i]=n;
            } else if(op=="repeat") {
                // Duplicate only the selected steps, not the whole pattern.
                p.notes=p.notes.first(start+count)+p.notes.mid(start,count)+p.notes.mid(start+count);
            } else if(op=="arpeggio" || op=="vary") {
                const int shift=a["semitones"].toInt(100);
                if(shift< -12 || shift>12 || !shift) return "Choose a nonzero interval of up to 12 semitones.";
                QList<Note> replacement;
                for(int i=start;i<start+count;++i) {
                    const auto n=p.notes.at(i);
                    if(!n.hz) {replacement.append(n);continue;}
                    if(n.hz<0) return "Select untied notes to change their pitch.";
                    if(op=="arpeggio") {
                        if(n.ticks<3) return "An arpeggio needs at least three ticks.";
                        for(int j=0;j<3;++j) replacement.append(Note{
                            qRound(n.hz*std::exp2(j*shift/12.)),(j+1)*n.ticks/3-j*n.ticks/3});
                    } else {
                        // Repeatable variation keeps a preview identical on Apply.
                        const int radius=qAbs(shift);
                        const int offset=(n.hz*31+i*131+n.ticks*17)%(2*radius+1)-radius;
                        replacement.append(Note{qRound(n.hz*std::exp2(offset/12.)),n.ticks});
                    }
                }
                p.notes=p.notes.first(start)+replacement+p.notes.mid(start+count);
            } else if(op=="quantize" || op=="transpose") {
                int grid=a["grid"].toInt(-1), shift=a["semitones"].toInt(100);
                if(op=="quantize" && (grid<1 || grid>7680)) return "Set a grid from 1 to 7680 ticks.";
                if(op=="transpose" && (shift< -48 || shift>48)) return "Transpose by up to 48 semitones.";
                for(int i=start;i<start+count;++i) {
                    auto &n=p.notes[i];
                    if(op=="quantize") n.ticks=qMax(1,qRound(double(n.ticks)/grid))*grid;
                    else n.hz=qRound(n.hz*std::exp2(shift/12.));
                }
            } else return "Unknown arrangement operation.";
        }
    }
    return check(s);
}

// Compile only used patterns. Timeline entries reference the packed table.
static Obj result(const QString &name,const Sequence &s,Obj source) {
    static const QRegularExpression id(R"(\A[A-Za-z_][A-Za-z0-9_]{0,19}\z)");
    if(!id.match(name).hasMatch()) return error("Name the clip with 1–20 letters, digits or underscores. Start with a letter or underscore.");
    QStringList patterns,order;
    int events=0;
    for(const auto &pattern:s.patterns)events+=pattern.notes.size();
    bool audible=false;
    QMap<int,int> packed;
    for(int index:s.order) {
        if(!packed.contains(index)) {
            auto &p=s.patterns.at(index);
            QStringList row;
            for(auto n:p.notes) {
                row<<QString::number(n.hz)+":"+QString::number(n.ticks);
                audible|=n.hz!=0;
            }
            packed[index]=patterns.size();
            patterns<<row.join(',');
        }
        order<<QString::number(packed[index]);
    }
    const auto clip=QString("%1|T1|%2:%3:%4|%5|%6").arg(name).arg(s.tempo).arg(s.first).arg(s.end).arg(order.join(','),patterns.join(';'));
    if(clip.size()>maxBytes) return error("Score exceeds 4096 bytes. Shorten a pattern or reuse it.");
    source["arrangement"]=s.json();
    return {{"clip",clip},{"source",source},{"audible",audible},{"loopAudible",s.loopAudible()},{"events",events},{"bytes",clip.size()},
        {"ticks",s.ticks},{"durationMs",s.length()},{"loopStartTick",s.loopStart},{"loopEndTick",s.loopEnd},
        {"limits",Obj{{"events",maxEvents},{"bytes",maxBytes},{"patterns",maxPatterns},{"positions",maxSlots},
                      {"playedEvents",4096},{"durationMs",180000},{"ppq",ppq}}}};
}

static QString readMidi(const Obj &source,studio_midi::Song &song) {
    if(auto issue=song.fromJson(source["song"].toObject());!issue.isEmpty())return issue;
    auto option=[&](QString key,int fallback) {
        return source.contains(key)?source[key].toInt(INT_MIN):fallback;
    };
    const int track=option("track",-1),channel=option("channel",-1),offset=option("startMs",0);
    if(track< -1 || track>=song.tracks || channel< -1 || channel>15 || (track<0 && song.format==2))
        return "Choose a valid track and channel. Format 2 needs a single track.";
    if(offset<0 || offset>99999999 || (source.contains("mode") &&
       !QStringList{"high","low","arp"}.contains(source["mode"].toString())))
        return "Check MIDI start and voice settings.";
    return {};
}

Obj command(const Obj &args) {
    Sequence s;
    auto source=args["source"].toObject();
    const auto clip=args["clip"].toString();
    QString name=args["name"].toString(clip.section('|',0,0));
    QString issue;
    if(args.contains("source")) {
        if(args.contains("clip")) return error("Supply an arrangement source or a clip separately.");
        issue=readSource(source["arrangement"].toObject(),s);
        if(source.contains("midi")) {
            studio_midi::Song song;
            if(auto e=readMidi(source["midi"].toObject(),song);!e.isEmpty()) return error(e);
        }
    } else if(!clip.isEmpty()) {
        if(clip.startsWith("arg."))return error("Choose a literal clip.");
        issue=validateRules(Arr{QJsonValue(Arr{"start","always","","musicOnce",clip})},GameKind::Tiles);
        if(issue.isEmpty() && timed(clip)) issue=s.parse(clip);
        else if(issue.isEmpty()) {
            s.tempo=clip.section('|',1,1).toInt()*4000;
            Pattern p{"Part 1",{}};
            for(auto hz:clip.section('|',2).split(',')) p.notes.append(Note{hz.toInt(),ppq/4});
            s.patterns<<p;s.order<<0;
        }
    } else return error("Supply an existing clip or an arrangement source.");
    if(!issue.isEmpty()) return error(issue);
    if(args.contains("edit") && !args["edit"].isObject()) return error("Expected an edit object.");
    if(auto e=edit(s,args["edit"].toObject());!e.isEmpty()) return error(e);
    return result(name,s,source);
}

Obj fromMidi(const Obj &source,const QString &name) {
    studio_midi::Song song;
    if(auto issue=readMidi(source,song);!issue.isEmpty())return error(issue);
    const int track=source["track"].toInt(-1),channel=source["channel"].toInt(-1);
    Sequence s;
    Pattern p{"Part 1",{}};
    int cursor=0,scan=0;
    int bend[16]={};
    for(const auto &event:song.events) {
        if(event.tick>0) break;
        if(song.format==2 && event.track!=track) continue;
        if(event.data.startsWith(QByteArray::fromHex("ff51")))
            s.tempo=qBound(150000,event.data.mid(2).toHex().toInt(nullptr,16),8000000);
    }
    auto notes=song.notes();
    std::sort(notes.begin(),notes.end(),[](auto a,auto b){return a.on<b.on;});
    int strikes=0;
    double tail=0;
    for(const auto &event:song.events) {
        if(track>=0 && event.track!=track) continue;
        if(event.data==QByteArray::fromHex("ff2f"))tail=qMax(tail,event.ms);
        const auto status=quint8(event.data[0]);
        if((status&240)==144 && event.data[2] && (channel<0 || channel==(status&15)))++strikes;
    }
    for(auto n:notes) {
        if((track>=0 && n.track!=track) || (channel>=0 && n.channel!=channel)) continue;
        const auto where=QString("Track %1 · note %2 at tick %3 · ").arg(n.track+1).arg(n.key).arg(n.start);
        if(song.events[n.off].ms>180000) return error(where+"Past the 180 second limit.");
        auto tick=[&](int i){return qRound(song.events[i].ms*ppq*1000/s.tempo);};
        const int start=tick(n.on),end=tick(n.off);
        if(start<cursor) return error(where+"Overlapping notes. Choose one voice or separate the notes.");
        if(end<=start) return error(where+"Shorter than a tick.");
        --strikes;
        while(scan<n.on) {
            const auto &event=song.events[scan++];
            if(song.format==2 && event.track!=track)continue;
            const int status=quint8(event.data[0]);
            if((status&240)==224)bend[status&15]=event.data[1]+128*event.data[2]-8192;
        }
        int hz=qRound(440*std::exp2((n.key-69+bend[n.channel]/4096.)/12.));
        if(hz<40 || hz>5000) return error(where+"Outside 40–5000 Hz.");
        if(start>cursor) p.notes.append(Note{0,start-cursor});
        p.notes.append(Note{hz,end-start});
        if(p.notes.size()>maxEvents) return error(where+"Exceeds 256 stored notes and rests.");
        cursor=end;
    }
    if(strikes) return error("Close every note in the selected voice before arranging it.");
    if(!cursor) return error("No paired notes in the selected voice.");
    if(tail>180000) return error("Part 1 · Trailing silence exceeds the 180 second limit.");
    const int rest=qRound(tail*ppq*1000/s.tempo)-cursor;
    if(rest>0) p.notes.append(Note{0,rest});
    s.patterns<<p;s.order<<0;
    if(auto issue=check(s);!issue.isEmpty())return error(issue);
    auto out=result(name,s,{{"midi",source}});
    out["warnings"]=Arr{"Full take · MIDI timing mapped to 480 ticks per beat. Pitches rounded to Hz. Controllers and instruments stay in the source."};
    return out;
}
}
