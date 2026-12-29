#include "rhythm.hpp"
#include "project.hpp"
#include "midi.hpp"
#include "score.hpp"
#include <QPainter>
#include <QSet>
#include <cmath>

namespace rhythm {
using Obj=QJsonObject;
using Arr=QJsonArray;

Arr midiKeys(const Obj &chart) {
    if(chart.contains("keys"))return chart["keys"].toArray();
    return laneCount(chart)==7?Arr{60,62,64,65,67,69,71}:Arr{60,62,64,65};
}

int keyLane(int key,int lanes) {
    constexpr int codes[]={Qt::Key_Left,Qt::Key_Down,Qt::Key_Up,Qt::Key_Right,Qt::Key_9,Qt::Key_O,Qt::Key_0};
    for(int i=0;i<lanes && i<maxLanes;++i)if(codes[i]==key)return i;
    return -1;
}

QString validate(const Obj &chart) {
    for(auto key:chart.keys())
        if(!QStringList{"lanes","notes","stepMs","shift","fastMs","window","offset","goal","keys","machine","linked"}.contains(key))
            return "Unknown beatmap setting "+key;
    if(chart.contains("linked") && !chart["linked"].isBool())return "Choose whether music follows the chart.";
    auto bounded=[&](QString key,int low,int high){
        return !chart.contains(key) || (chart[key].toInt(low-1)>=low && chart[key].toInt(low-1)<=high);
    };
    if(!bounded("stepMs",40,2000) || !bounded("fastMs",40,2000) || !bounded("shift",0,2047) ||
       !bounded("window",40,240) || !bounded("offset",-300,300) || !bounded("goal",0,100) || !bounded("machine",0,4))
        return "Check tempo, timing window, timing offset, machine and pass percentage.";
    int lanes=chart.value("lanes").toInt(chart.contains("lanes")?-1:4);
    if(lanes!=4 && lanes!=7)return "Choose four or seven lanes.";
    if(chart.contains("keys")) {
        QSet<int> seen;
        for(auto k:chart["keys"].toArray()) {
            const int key=k.toInt(-1);
            if(key<0 || key>127 || seen.contains(key))return "Choose distinct MIDI notes from 0 to 127.";
            seen.insert(key);
        }
        if(seen.size()!=lanes)return "Assign one MIDI note per lane.";
    }
    const auto list=chart["notes"].toArray();
    if(!chart["notes"].isArray() || list.size()>512)return "Use up to 512 notes.";
    int last=-1,ends[]={-1,-1,-1,-1,-1,-1,-1};
    for(auto raw:list) {
        const auto n=raw.toArray();
        const int at=n[0].toInt(-1),lane=n[1].toInt(-1),hold=n[2].toInt(-1);
        if(n.size()!=3 || at<0 || at>2047 || lane<0 || lane>=lanes || hold<0 || hold>64 || at+hold>2047)
            return QString("Use [step 0–2047, lane 0–%1, hold 0–64] inside the grid.").arg(lanes-1);
        if(last>at || ends[lane]>=at)return "Sort by step and leave space after held notes in the same lane.";
        last=at;ends[lane]=at+hold;
    }
    return {};
}

QString clip(const Arr &rules,QString event) {
    for(auto value:rules) {
        auto row=value.toArray();
        if(row[0]!=event || row[1]!="always")continue;
        for(int i=3;i+1<row.size();i+=2)
            if(row[i]=="music" || row[i]=="musicOnce")return row[i+1].toString();
    }
    return {};
}

// The device has one voice. Voice the highest simultaneous lane and let
// the next attack take priority over a sustaining note.
constexpr int pitches[]={262,294,330,349,392,440,494};

QString generate(const Obj &chart,bool shifted,QString name,QString &value) {
    value.clear();
    if(chart.isEmpty())return {};
    auto issue=validate(chart);
    if(!issue.isEmpty())return issue;
    const auto notes=chart["notes"].toArray();
    const int shift=chart["shift"].toInt(),begin=shifted?shift:0;
    if(notes.isEmpty() || (shifted && !shift))return {};
    int step=chart["stepMs"].toInt(125);
    if(shifted)step=chart["fastMs"].toInt(step);
    int end=begin+1;
    for(auto raw:notes) {
        const auto row=raw.toArray();
        if(shift && row[0].toInt()<shift && row[0].toInt()+row[2].toInt()>shift)
            return "End held notes before the tempo shift.";
        end=qMax(end,row[0].toInt()+row[2].toInt()+16);
    }
    if(!shifted && shift)end=shift;
    constexpr int unit=score::ppq/4;
    score::Sequence sequence;
    sequence.tempo=step*4000;
    sequence.order<<0;
    score::Pattern pattern{"Part 1",{}};
    int cursor=begin;
    for(int i=0;i<notes.size();++i) {
        const auto row=notes[i].toArray();
        const int tick=row[0].toInt();
        if(tick<begin || tick>=end)continue;
        int lane=row[1].toInt(), duration=qMax(1,row[2].toInt());
        while(i+1<notes.size() && notes[i+1].toArray()[0].toInt()==tick) {
            const auto other=notes[++i].toArray();
            lane=qMax(lane,other[1].toInt());
            duration=qMax(duration,other[2].toInt());
        }
        const int next=i+1<notes.size()?notes[i+1].toArray()[0].toInt():end;
        duration=qMin(duration,qMin(next,end)-tick);
        if(cursor<tick)pattern.notes.append({0,(tick-cursor)*unit});
        pattern.notes.append({pitches[lane],duration*unit});
        cursor=tick+duration;
    }
    if(cursor<end)pattern.notes.append({0,(end-cursor)*unit});
    sequence.patterns<<pattern;
    auto result=score::command({{"name",name},{"source",Obj{{"arrangement",sequence.json()}}}});
    value=result["clip"].toString();
    return value.isEmpty()?result["error"].toString("Cannot build this score."):QString();
}

bool linked(const TileGame &game) {
    const auto start=clip(game.rules,"start"),over=clip(game.rules,"signal:Shift");
    return game.beatmap["linked"].toBool(game.beatmap["notes"].toArray().isEmpty() && start.isEmpty() && over.isEmpty());
}

QString summary(const TileGame &game) {
    const auto chart=timing(game);
    return QString("%1 lanes · %2 notes · %3 ms").arg(laneCount(chart))
        .arg(chart["notes"].toArray().size()).arg(chart["stepMs"].toInt(125));
}

QString fromMusic(const Arr &rules,Obj &chart) {
    const auto start=clip(rules,"start"),over=clip(rules,"signal:Shift");
    const int shift=chart.value("shift").toInt();
    if(start.isEmpty())return "Add Start music in Audio Studio first.";
    if(shift && over.isEmpty())return "Set Shift to zero or add Shift music first.";
    Arr notes;
    constexpr int unit=score::ppq/4;
    for(bool late:{false,true}) {
        if(late && !shift)break;
        const auto value=late?over:start;
        QList<score::Note> runs;
        int ms;
        if(score::timed(value)) {
            score::Sequence seq;
            auto issue=seq.parse(value);
            if(!issue.isEmpty())return issue;
            runs=seq.runs();
            ms=qRound(seq.tempo/4000.);
        } else {
            ms=value.section('|',1,1).toInt();
            for(auto hz:value.section('|',2,2).split(','))runs.append({hz.toInt(),unit});
        }
        chart[late?"fastMs":"stepMs"]=ms;
        int tick=0;
        for(auto run:runs) {
            const int at=(late?shift:0)+qRound(double(tick)/unit);
            if(!late && shift && at>=shift)break;
            tick+=run.ticks;
            if(!run.hz)continue;
            int len=(late?shift:0)+qRound(double(tick)/unit)-at;
            if(!late && shift)len=qMin(len,shift-at);
            // Fold octaves into the scale and leave a release step before
            // another attack on the same lane.
            const int pitch=qRound(69+12*std::log2(run.hz/440.0))%12;
            constexpr int degrees[]={0,2,4,5,7,9,11};
            int lane=0;
            for(int i=1;i<laneCount(chart);++i)
                if(qAbs(degrees[i]-pitch)<qAbs(degrees[lane]-pitch))lane=i;
            if(!notes.isEmpty()) {
                auto last=notes.last().toArray();
                if(at==last[0].toInt())return "Two attacks fall on the same step. Simplify the music first.";
                if(lane==last[1].toInt() && at==last[0].toInt()+last[2].toInt()) {
                    int shorter=last[2].toInt()-1;
                    last[2]=shorter>1?shorter:0;
                    notes[notes.size()-1]=last;
                }
            }
            notes.append(Arr{at,lane,len>1?len:0});
        }
    }
    if(notes.isEmpty())return "No audible notes in this music.";
    chart["notes"]=notes;
    chart["linked"]=false;
    return validate(chart);
}

Obj timing(const TileGame &game) {
    auto result=game.beatmap;
    for(auto pair:{std::pair{"start","stepMs"},std::pair{"signal:Shift","fastMs"}}) {
        const auto music=clip(game.rules,pair.first);
        if(music.isEmpty())continue;
        int ms=score::timed(music)?qRound(music.section('|',2,2).section(':',0,0).toInt()/4000.)
                                  :music.section('|',1,1).toInt();
        result[pair.second]=qBound(40,ms,2000);
    }
    return result;
}

Obj practice(const Obj &chart,const Arr &rules,int bar,int speed) {
    if(bar<1 || bar>128 || (speed!=50 && speed!=75 && speed!=100))
        return {{"error","Choose bar 1–128 and speed 50, 75 or 100."}};
    int begin=(bar-1)*16,shift=chart["shift"].toInt();
    bool late=shift && begin>=shift;
    auto over=clip(rules,"signal:Shift");
    auto track=late && !over.isEmpty()?over:clip(rules,"start");
    int step=chart["stepMs"].toInt(125);
    int ms=qRound((late?chart["fastMs"].toInt(step):step)*100./speed);
    if(!track.isEmpty() && ms>2000)return {{"error","Choose a faster practice speed for this tempo."}};
    int from=begin-(late && !over.isEmpty()?shift:0);
    int tick=0;
    if(score::timed(track)) {
        score::Sequence seq;
        auto issue=seq.parse(track);
        if(!issue.isEmpty())return {{"error",issue}};
        tick=from*score::ppq/4;
        if(tick>=seq.loopEnd)tick=seq.loopStart+(tick-seq.loopStart)%(seq.loopEnd-seq.loopStart);
        auto parts=track.split('|');auto timing=parts[2].split(':');
        timing[0]=QString::number(ms*4000);parts[2]=timing.join(':');
        track=parts.join('|');
    } else if(!track.isEmpty()) {
        auto values=track.section('|',2,2).split(',');
        QStringList ns;
        for(int j=0;j<16;++j)ns<<values[(from+j)%values.size()];
        track="Practice|"+QString::number(ms)+"|"+ns.join(',');
    }
    Arr notes;
    for(auto raw:chart["notes"].toArray()) {
        const auto row=raw.toArray();
        int t=row[0].toInt();
        if(t<begin+16 && t+row[2].toInt()>=begin) notes.append(raw);
    }
    return {{"bar",bar},{"stepMs",ms},{"notes",notes},{"clip",track},{"startTick",tick}};
}

QString fromMidi(const Obj &data,int track,Obj &chart) {
    studio_midi::Song song;
    auto issue=song.fromJson(data);
    if(!issue.isEmpty())return issue;
    if(track< -1 || track>=song.tracks || song.format==2 || song.division&32768)return "Choose a musical track in a format 0 or 1 take.";
    auto keys=midiKeys(chart);
    if(keys.size()!=laneCount(chart) || (keys.size()!=4 && keys.size()!=7))return "Assign one MIDI note per lane.";
    Arr list;
    QMap<int,Arr> ordered;
    for(auto note:song.notes()) {
        if(track>=0 && note.track!=track)continue;
        int lane=-1;
        for(int i=0;i<keys.size();i++)if(keys[i]==note.key)lane=i;
        if(lane<0)continue;
        const int at=qRound(note.start*4./song.division),len=qRound((note.end-note.start)*4./song.division);
        if(at>=2048 || ordered.contains(at*maxLanes+lane))return "Take exceeds the grid or contains duplicate quantized hits.";
        ordered[at*maxLanes+lane]={at,lane,len>1?len:0};
    }
    if(ordered.isEmpty())return "No notes match the assigned lane keys.";
    for(auto row:ordered)list.append(row);
    chart["notes"]=list;
    for(const auto &event:song.events)if(event.data.startsWith(QByteArray::fromHex("ff51")) && event.data.size()==5) {
        chart["stepMs"]=qBound(40,qRound(((quint8(event.data[2])<<16)+(quint8(event.data[3])<<8)+quint8(event.data[4]))/4000.),2000);
        break;
    }
    return validate(chart);
}

void Run::start(const TileGame &game) {
    *this={};
    const auto chart=timing(game);
    lanes=laneCount(chart);
    step=chart["stepMs"].toInt(125);
    shift=chart["shift"].toInt();
    fast=chart["fastMs"].toInt(step);
    window=chart["window"].toInt(120);
    offset=chart["offset"].toInt();
    goal=chart["goal"].toInt(60);
    auto time=[&](int tick){return !shift || tick<shift ? tick*step : shift*step+(tick-shift)*fast;};
    for(auto value:chart["notes"].toArray()) {
        auto row=value.toArray();
        int tick=row[0].toInt();
        notes.append({time(tick),row[1].toInt(),time(tick+row[2].toInt())});
    }
}
void Run::judge(Note &n,int grade,const Fire &fire) {
    n.status=3;
    flash=now;lane=n.lane;
    verdict=grade==2?"Perfect":grade?"Good":"Miss";
    if(grade) {
        hits++;perfect+=grade==2;
        best=qMax(best,++combo);
        points+=(grade==2?100:60)*(1+qMin(3,combo/8));
    } else {combo=0;misses++;}
    fire(verdict);
    if(combo && combo%8==0)fire("Combo");
}
void Run::advance(int ms,const Fire &fire) {
    if(complete || notes.isEmpty())return;
    if(shift && now<shift*step && now+ms>=shift*step)fire("Shift");
    now+=ms;
    for(auto &note:notes) {
        if(note.time>now+offset+window)break;
        if(note.status==3)continue;
        if(!note.status && now+offset>note.time+window)judge(note,0,fire);
        else if(note.status && now+offset>=note.end)judge(note,note.status,fire);
    }
    if(hits+misses==notes.size() && now-flash>=500) {
        complete=true;
        fire(accuracy()>=goal?"Clear":"Broken");
    }
}
void Run::key(int index,bool down,const Fire &fire) {
    if(complete || index<0 || index>=lanes || bool(held&(1<<index))==down)return;
    held^=1<<index;
    for(auto &n:notes) {
        if(n.lane!=index || n.status==3)continue;
        if(!down && n.status) {judge(n,now+offset>=n.end-window/2?n.status:0,fire);return;}
        if(!down || n.status)continue;
        const int error=qAbs(now+offset-n.time);
        if(error>window)return;
        n.status=error<=window/2?2:1;
        if(n.end==n.time)judge(n,n.status,fire);
        else {verdict="Hold";flash=now;lane=index;}
        return;
    }
}
Obj Run::status() const {
    return {{"elapsedMs",now},{"hits",hits},{"perfect",perfect},{"misses",misses},{"combo",combo},
            {"best",best},{"points",points},{"last",verdict},{"accuracy",accuracy()},{"done",complete}};
}

// Five ordinary Game Flow levels. Their clips, sprite frames, charts and
// scoring rules live in the copied project and have no runtime example ID.
PlayWorld foundry() {
    PlayWorld world;
    auto &flow=world.flow;
    flow["start"]=Obj{{"kind","start"},{"to",Arr{"n1"}},{"x",0},{"y",0}};
    flow["n1"]=Obj{{"kind","menu"},{"title","BEAT FOUNDRY"},{"choices",Arr{"Start shift","Continue","How to play","Exit"}},
        {"resume",2},{"to",Arr{"n2","n2","n8","n9"}},{"x",200},{"y",0}};
    flow["n8"]=Obj{{"kind","credits"},{"title","Arrows + 9, letter O, zero\nTap on the gold line\nHold through long bars\nRoll pairs quickly\nKeep your combo to multiply\nEnter after each machine"},{"ms",9000},{"skip",true},{"to",Arr{"n1"}},{"x",200},{"y",230}};
    flow["n9"]=Obj{{"kind","exit"},{"to",Arr{}},{"x",200},{"y",450}};
    flow["n7"]=Obj{{"kind","over"},{"title","POWER RESTORED!"},{"choices",Arr{"Next shift","Clock out"}},{"to",Arr{"n1","n9"}},{"x",1100},{"y",380}};
    const QStringList names{"Ignition","Stamping Press","Glassworks","Turbine","The Overlord"};
    const int steps[]{166,150,136,125,118};
    const QStringList art{"0033330003322330032112300321123003322330003223000032230000333300",
        "0222222002111120022222200030030000300300033333300322223003333330",
        "0001100000011000001331000133331013333331133223310133331000111100",
        "0033000030033000330330300331133003311330030330330003300300003300",
        "0300003033333330322222233212212332222223033333300031130000333300"};
    for(int i=0;i<5;++i) {
        auto id="n"+QString::number(i+2);
        auto file="scenes/"+QString::number(i+1)+" "+names[i]+".picoscene";
        if(!i)world.entry=file;
        flow[id]=Obj{{"kind","level"},{"scene",file},{"to",Arr{"n"+QString::number(i+3),id}},
                     {"x",440+220*(i%3)},{"y",200*(i/3)},{"checkpoint",true}};
        auto game=TileGame::blank(QString("%1 / 5   ").arg(i+1)+names[i]);
        game.frames[0]=art[i];game.frames[1]=art[i];
        game.frames[1].replace('2','1');
        Arr notes;
        for(int bar=0;bar<12+i*2;++bar) {
            int t=bar*16+8;
            const int lane=(bar*3+i)%maxLanes;
            notes.append(Arr{t,lane,0});
            if(i>=3 && bar%3==1)notes.append(Arr{t,lane<4?4+lane%3:lane-4,0});
            notes.append(Arr{t+4,(lane+1)%maxLanes,i>=1 && bar%3==0?3:0});
            if(i>=2 && bar%3==1)notes.append(Arr{t+6,lane,0});
            notes.append(Arr{t+8,(lane+3)%maxLanes,0});
            if(i>=3 && bar%2)notes.append(Arr{t+10,(lane+1)%maxLanes,0});
            if(i || bar%2)notes.append(Arr{t+12,(lane+2)%maxLanes,0});
        }
        game.beatmap={{"linked",true},{"lanes",maxLanes},{"notes",notes},{"stepMs",steps[i]},{"machine",i},{"goal",50+7*i},{"window",150-i*10}};
        const int shift=i==4?160:0;
        if(shift){game.beatmap["shift"]=shift;game.beatmap["fastMs"]=94;}
        QString music;
        generate(game.beatmap,false,QString("Motor%1").arg(i+1),music);
        game.rules={Arr{"start","always","","music",music},
            Arr{"signal:Perfect","always","","add","Bolts=2"},
            Arr{"signal:Good","always","","add","Bolts=1"},
            Arr{"signal:Combo","always","","add","Bolts=8"},
            Arr{"signal:Clear","always","","finish","Online"},
            Arr{"signal:Broken","always","","fail","Try again"}};
        if(shift) {
            generate(game.beatmap,true,"Motor6",music);
            game.rules.append(Arr{"signal:Shift","always","","music",music});
        }
        world.rooms[file].tiles=game;
    }
    return world;
}
}

void rhythm::Run::draw(QPainter &p,const TileGame &game,int w,int h,bool paused,bool finished,int total) const {
    if(notes.isEmpty())return;
    p.save();
    p.scale(w/320.,h/320.);
    const QColor dark("#09121e"),steel("#203345"),gold("#ffd070"),white("#faf3dd");
    QColor colors[maxLanes];
    for(int i=0;i<maxLanes;++i)colors[i]=QColor(laneColors[i]);
    const int tick=shift && now>=shift*step?shift+(now-shift*step)/fast:now/step;
    const int pulse=3-tick%4;
    auto text=[&](int y,QString label,int size,QColor ink){
        QFont font("monospace");font.setBold(true);font.setPixelSize(size);
        p.setFont(font);p.setPen(ink);p.drawText(QRect(0,y,320,size+6),Qt::AlignCenter,label);
    };
    p.fillRect(0,0,320,320,dark);
    p.fillRect(0,0,320,42,steel);
    text(2,game.title,13,gold);
    text(21,QString("%1 pts    %2 chain    ×%3").arg(total<0?points:total).arg(combo).arg(1+qMin(3,combo/8)),12,white);
    for(int x:{4,272}) {
        for(int i=0;i<6;i++) {
            p.fillRect(x+5+i*6,110,4,154,steel);
            p.fillRect(x+5+i*6,120+(i*19+tick*5)%122,4,13,colors[game.beatmap["machine"].toInt()%4]);
        }
        p.fillRect(x,57,44,48,steel);
        auto sprite=game.frames[(tick/2)%2];
        QColor pal[]{dark,white,gold,colors[game.beatmap["machine"].toInt()%4]};
        for(int i=0;i<sprite.size();++i)
            p.fillRect(x+6+i%8*4,62+i/8*4+pulse*2,4,4,pal[sprite[i].digitValue()]);
        for(int i=0;i<8;i++)p.fillRect(x+3,268-i*5,38,3,i*13<accuracy()?gold:steel);
    }
    const int edge=now+offset;
    const int dx=212/lanes, left=(320-lanes*dx)/2;
    for(int i=0;i<lanes;i++) {
        int x=left+i*dx;
        auto color=colors[i];
        p.fillRect(x,46,dx-2,229,(held&(1<<i))?color.darker(270):steel.darker(150+i%2*22));
        p.fillRect(x,46,dx-2,2+pulse,color);
        auto arrow=[&](int y,bool note) {
            p.fillRect(x+3,y-10,dx-8,21,note?color:steel);
            if(i>=4) {
                QFont font("monospace");font.setBold(true);font.setPixelSize(18);
                p.setFont(font);p.setPen(note?dark:color);
                p.drawText(QRect(x,y-11,dx-2,22),Qt::AlignCenter,laneLabels.mid(i,1));
                return;
            }
            p.save();p.translate(x+dx/2-1,y);p.rotate((i==0?-90:i==1?180:i==2?0:90));
            p.setPen(QPen(note?dark:color,3));
            p.drawLine(-6,0,0,-6);p.drawLine(0,-6,6,0);p.drawLine(0,-6,0,7);p.restore();
        };
        arrow(250,false);
        p.save();p.setClipRect(x,49,dx-2,226);
        for(auto n:notes) {
            if(n.time>edge+1500)break;
            if(n.status==3 || n.lane!=i)continue;
            int y=n.status?250:250-(n.time-edge)*3/20;
            if(n.end>n.time) {
                int top=250-(n.end-edge)*3/20;
                p.fillRect(x+dx/2-8,top,15,y-top,color.darker(140));
                p.fillRect(x+dx/2-4,top,7,y-top,color);
            }
            arrow(y,true);
        }
        p.restore();
        if(lane==i && now-flash<250)p.fillRect(x,265,dx-2,6,verdict=="Miss"?QColor("#fb5360"):white);
    }
    p.fillRect(52,261,214,3,gold);
    text(277,now-flash<420?verdict.toUpper():shift && tick>=shift?"OVERDRIVE":"",15,verdict=="Miss"?QColor("#ff7f69"):gold);
    text(298,QString("Power %1%    Target %2%    Best %3").arg(accuracy()).arg(goal).arg(best),12,white);
    if(paused || finished) {
        p.fillRect(27,114,266,96,gold);
        p.fillRect(29,116,262,92,dark);
        text(123,paused?"PAUSED":accuracy()>=goal?"ONLINE":"TRY AGAIN",19,gold);
        text(155,QString("%1 perfect   %2 missed").arg(perfect).arg(misses),13,white);
        text(181,paused?"F5 to resume":"ENTER to continue",13,white);
    }
    p.restore();
}
