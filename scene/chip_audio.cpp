#include "chip_audio.hpp"
#include <QtEndian>
#include <cmath>
#include <algorithm>
#include <memory>
#ifdef STUDIO_GME
#include <gme/gme.h>
#endif

namespace studio_chip {
QString label(QString id) {
    if(id=="nes") return "NES · Pulse";
    if(id=="dmg") return "Game Boy · Wave";
    if(id=="sid") return "SID · Saw";
    if(id=="sn76489") return "SN76489 · PSG";
    if(id=="ym2413") return "YM2413 · OPLL";
    if(id=="ym2612") return "YM2612 · FM";
    return "Studio";
}
void Stream::header(int offset,quint32 value) {
    qToLittleEndian(value,data.data()+offset);
}
void Stream::reg(int slot,int address,int value) {
    data+=char(chip=="ym2413"?0x51:slot<3?0x52:0x53);
    data+=char(address);data+=char(value);
}
void Stream::psg(int value) {data+=char(0x50);data+=char(value);}

Stream::Stream(QString id):chip(id),data(64,0) {
    data.replace(0,4,"Vgm ");
    header(8,0x150);
    header(0x34,12);
    if(chip=="sn76489") {
        count=3;header(12,3579545);header(0x28,0x00100009);
        for(int i=0;i<4;i++) psg(0x9f+32*i);
    } else if(chip=="ym2413") {
        count=9;header(16,3579545);
    } else if(chip=="ym2612") {
        count=6;header(0x2c,7670454);
        // Two pairs of FM operators, quick attack, sustained carrier.
        reg(0,0x22,0);reg(0,0x27,0);reg(0,0x2b,0);
        for(int slot=0;slot<count;++slot) {
            int channel=slot%3;
            reg(0,0x28,channel+(slot>=3?4:0));
            reg(slot,0xb0+channel,0x14);
            reg(slot,0xb4+channel,0xc0);
            for(int op=0;op<4;++op) {
                int offset=4*op+channel;
                reg(slot,0x30+offset,op==1?2:1);
                reg(slot,0x40+offset,op<2?32:12);
                reg(slot,0x50+offset,31);
                reg(slot,0x60+offset,8);
                reg(slot,0x70+offset,0);
                reg(slot,0x80+offset,0x2f);
            }
        }
    }
}

void Stream::set(int i,Slot note) {
    auto old=slots_[i];
    slots_[i]=note;
    const bool on=note.id>=0;
    if(chip=="sn76489") {
        if(on) {
            int period=qBound(1,qRound(3579545./(32*note.hz)),1023);
            psg(128+32*i+(period&15));
            psg(period>>4);
        }
        psg(144+32*i+(on?qBound(0,qRound(10*(1-note.level)),14):15));
    } else if(chip=="ym2413") {
        if(old.id!=note.id) reg(i,0x20+i,0);
        if(!on) return;
        int block=0;
        double f=note.hz*524288.*72/3579545.;
        while(f>511 && block<7) {++block;f*=.5;}
        int code=qBound(1,qRound(f),511);
        reg(i,0x30+i,0x30+qBound(0,qRound(12*(1-note.level)),15));
        reg(i,0x10+i,code);
        reg(i,0x20+i,16+block*2+(code>>8));
    } else {
        const int c=i%3,key=c+(i>=3?4:0);
        if(old.id!=note.id) reg(0,0x28,key);
        if(!on) return;
        int block=0;
        double f=note.hz*2097152.*144/7670454.;
        while(f>2047 && block<7) {++block;f*=.5;}
        int code=qBound(1,qRound(f),2047);
        int level=qBound(4,qRound(4+32*(1-note.level)),100);
        reg(i,0x48+c,level);reg(i,0x4c+c,level);
        reg(i,0xa4+c,(block<<3)+(code>>8));
        reg(i,0xa0+c,code);
        if(old.id!=note.id) reg(0,0x28,240+key);
    }
}

void Stream::update(double ms,const QList<Note> &notes) {
    int to=qRound(ms*44.1);
    while(position<to) {
        auto n=qMin(65535,to-position);
        data+=char(0x61);data+=char(n);data+=char(n>>8);
        position+=n;
    }
    // Preserve a sustained voice's slot when a note earlier in the chord ends.
    Slot next[9];
    bool allocated[9]={};
    int used=qMin(count,int(notes.size()));
    for(int j=0;j<used;++j) {
        const auto n=notes[j];
        for(int i=0;i<count;++i) if(slots_[i].id==n.id) {
            next[i]={n.id,n.frequency,n.level};allocated[j]=true;break;
        }
    }
    for(int j=0;j<used;++j) if(!allocated[j])
        for(int i=0;i<count;++i) if(next[i].id<0) {
            next[i]={notes[j].id,notes[j].frequency,notes[j].level};break;
        }
    for(int i=0;i<count;++i) {
        if(next[i].id!=slots_[i].id || next[i].hz!=slots_[i].hz || next[i].level!=slots_[i].level)
            set(i,next[i]);
    }
}
QByteArray Stream::finish(double ms) {
    if(!count || ms<=0 || ms>180000) return {};
    update(ms,{});
    data+=char(0x66);
    header(4,data.size()-4);header(0x18,position);
    return data;
}

QByteArray emulate(const QByteArray &vgm,int rate,int frames) {
#ifdef STUDIO_GME
    if(vgm.isEmpty() || frames<=0) return {};
    Music_Emu *raw=nullptr;
    auto err=gme_open_data(vgm.constData(),long(vgm.size()),&raw,rate);
    std::unique_ptr<Music_Emu,decltype(&gme_delete)> player(raw,&gme_delete);
    if(err || !raw) return {};
    gme_ignore_silence(raw,1);
    if(gme_start_track(raw,0)) return {};
    QByteArray mono;mono.reserve(frames*2);
    short stereo[4096];
    while(frames) {
        int n=qMin(frames,2048);
        if(gme_play(raw,n*2,stereo)) return {};
        for(int i=0;i<2*n;i+=2) {
            auto sample=qToLittleEndian(qint16((int(stereo[i])+stereo[i+1])/2));
            mono.append(reinterpret_cast<const char*>(&sample),2);
        }
        frames-=n;
    }
    return mono;
#else
    return {};
#endif
}

QStringList chips() {
    static const QStringList available=[]{
        QStringList result{"studio","nes","dmg","sid"};
#ifdef STUDIO_GME
        for(auto id:{"sn76489","ym2413","ym2612"}) {
            Stream stream(id);
            stream.update(0,{{1,440.,1.}});
            const auto pcm=emulate(stream.finish(150),22050,3307);
            // Some distributions build libgme without individual FM cores.
            if(std::any_of(pcm.cbegin(),pcm.cend(),[](char c){return c!=0;})) result<<id;
        }
#endif
        return result;
    }();
    return available;
}
}
