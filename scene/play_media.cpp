#include "score.hpp"
#include "play_media.hpp"
#include "midi.hpp"
#include <QPainter>
#include <QGuiApplication>
#include <QMediaDevices>
#include <QAudioDevice>
#include <cmath>
#include <limits>
namespace {QString audioStatus="Audio · waiting for a sound";}
QString TrackPlayer::status() {return audioStatus;}

namespace {
// A continuous pull stream keeps the device running across loop boundaries.
// Accumulate the fractional frame remainder instead of rounding every pass.
class TimelineStream final : public QIODevice {
    QByteArray data;
    qint64 cursor=0,limit,begin,span,remainder;
    int frame;
    static constexpr qint64 units=score::ppq*1000000LL;
public:
    TimelineStream(QByteArray pcm,const score::Sequence &s,int rate,int channels)
        :data(std::move(pcm)),frame(2*channels) {
        const qint64 scale=qint64(s.tempo)*rate;
        begin=s.loopStart*scale/units*frame;
        limit=s.loopEnd*scale/units*frame;
        // Never borrow a sample from the one-shot tail to round a loop up.
        data.truncate(limit);
        span=(s.loopEnd-s.loopStart)*scale;
        remainder=s.loopEnd*scale%units;
        open(ReadOnly);
    }
    bool isSequential() const override {return true;}
    qint64 bytesAvailable() const override {return QIODevice::bytesAvailable()+65536;}
    qint64 writeData(const char *,qint64) override {return -1;}
    qint64 readData(char *out,qint64 size) override {
        qint64 done=0;
        while(done<size) {
            if(cursor==limit) {
                cursor=begin;
                remainder+=span;
                limit=begin+remainder/units*frame;
                remainder%=units;
            }
            const auto n=qMin(size-done,limit-cursor);
            // A fractional loop may need a single extra frame at its edge.
            const auto available=qMin<qint64>(n,data.size()-cursor);
            if(available>0) memcpy(out+done,data.constData()+cursor,available);
            if(available<n) memset(out+done+qMax<qint64>(0,available),0,n-qMax<qint64>(0,available));
            done+=n;
            cursor+=n;
        }
        return done;
    }
};
}

QByteArray TrackPlayer::render(const QString &value,int rate,int channels,int startTick) {
    if(rate<=0 || channels<=0)return {};
    if(score::timed(value)) {
        score::Sequence s;
        if(!s.parse(value).isEmpty() || startTick<0 || startTick>=s.ticks) return {};
        auto frame=[&](int t){return qint64(t)*s.tempo*rate/(score::ppq*1000000LL);};
        QByteArray data((frame(s.ticks)-frame(startTick))*channels*2,0);
        auto *dest=reinterpret_cast<qint16*>(data.data());
        int tick=0;
        for(auto n:s.runs()) {
            const int begin=frame(tick);
            tick+=n.ticks;
            const int end=frame(tick);
            for(int i=qMax<int>(begin,frame(startTick));i<end;++i) {
                const qint16 sample=n.hz?std::sin(6.28318530718*n.hz*(i-begin)/rate)*4500*
                    std::min({1.,(i-begin)/120.,(end-i)/180.}):0;
                for(int c=0;c<channels;++c) *dest++=sample;
            }
        }
        return data;
    }
    if(startTick) return {};
    const auto notes=value.section('|',2).split(',');
    const int ms=value.section('|',1,1).toInt();
    if(ms<=0 || ms>2000 || notes.size()>32)return {};
    int offset=0;
    const auto frames=qint64(notes.size())*ms*rate/1000;
    if(frames>std::numeric_limits<int>::max() || frames>std::numeric_limits<qsizetype>::max()/channels/2)return {};
    QByteArray data(frames*channels*2,Qt::Uninitialized);
    auto *dest=reinterpret_cast<qint16*>(data.data());
    for (int n=0;n<notes.size();++n) {
        const int end=qint64(n+1)*ms*rate/1000;
        const int samples=end-offset;
        offset=end;
        const int pitch=notes[n].toInt();
        const double step=6.28318530718*pitch/rate;
        for (int i=0;i<samples;++i) {
            const qint16 sample=std::sin(step*i)*4500*std::min({1.,i/120.,(samples-i)/180.});
            for (int c=0;c<channels;++c) *dest++=sample;
        }
    }
    return data;
}

void TrackPlayer::Channel::play(QString value,int version,bool loop,QString chip,int startTick) {
    if (serial==version && value==track) return;
    repeat.stop();
    output.reset();timeline.reset();pcm.close();
    pcm.setData(QByteArray()); // Closing a QBuffer keeps the decoded samples.
    track=value;serial=version;
    if (value.isEmpty() || QGuiApplication::platformName()=="offscreen") return;
    const auto device=QMediaDevices::defaultAudioOutput();
    if (device.isNull()) {audioStatus="Audio blocked · choose an output device, then replay.";return;}
    QAudioFormat format;
    format.setSampleRate(44100); format.setChannelCount(1); format.setSampleFormat(QAudioFormat::Int16);
    if (!device.isFormatSupported(format)) {
        format=device.preferredFormat();
        format.setSampleFormat(QAudioFormat::Int16);
        if (!device.isFormatSupported(format)) {audioStatus="Audio blocked · "+device.description()+" needs 16-bit PCM support.";return;}
    }
    QByteArray data;
    if(chip=="studio" || score::timed(value)) data=render(value,format.sampleRate(),format.channelCount(),startTick);
    else {
        const auto wave=studio_midi::Song::fromClip(value).render(-1,-1,chip,format.sampleRate());
        if(wave.size()<=44) {audioStatus="Chip render failed.";return;}
        if(format.channelCount()==1) data=wave.mid(44);
        else for(int i=44;i+1<wave.size();i+=2)
            for(int c=0;c<format.channelCount();++c) data.append(wave.constData()+i,2);
    }
    if(data.isEmpty()) {audioStatus="Cannot render this clip at the selected position.";return;}
    if(loop && score::timed(value)) {
        score::Sequence s;
        if(!s.parse(value).isEmpty()) return;
        timeline=std::make_unique<TimelineStream>(std::move(data),s,format.sampleRate(),format.channelCount());
    } else {pcm.setData(data);pcm.open(QIODevice::ReadOnly);}
    output=std::make_unique<QAudioSink>(device,format);
    audioStatus="Audio · "+device.description()+QString(" · %1 Hz · %2 ch").arg(format.sampleRate()).arg(format.channelCount());
    QObject::connect(output.get(),&QAudioSink::stateChanged,&repeat,[this](auto) {
        if(output && (output->error()==QAudio::OpenError || output->error()==QAudio::IOError || output->error()==QAudio::FatalError)) {
            repeat.stop();audioStatus="Audio blocked · cannot play on this device. Check output settings and replay.";
        }
    });
    output->start(timeline?timeline.get():&pcm);
    if(output->error()!=QAudio::NoError) {audioStatus="Audio blocked · cannot start the output. Check your sound device.";return;}
    if (loop && !timeline) {
        repeat.disconnect();
        const int length=value.section('|',1,1).toInt()*(1+value.count(','));
        QObject::connect(&repeat,&QTimer::timeout,&repeat,[this,length]{
            pcm.seek(0);
            output->start(&pcm);
            if(repeat.interval()!=length) repeat.setInterval(length);
        });
        repeat.start(length);
    }
}

void TrackPlayer::sync(const PlayState &state) {
    music.play(state.music,state.musicSerial,!state.musicOnce);
    if(music.output) {
        music.output->setVolume(state.setting("music") ? state.musicGain/100.0 : 0.);
        if(state.musicPaused && music.output->state()!=QAudio::SuspendedState) {
            music.repeat.stop();
            music.output->suspend();
        } else if(!state.musicPaused && music.output->state()==QAudio::SuspendedState) {
            music.output->resume();
            if(!state.musicOnce && !music.timeline) {
                const int length=state.music.section('|',1,1).toInt()*(1+state.music.count(','));
                const int left=qMax(1,length-state.musicTime%length);
                music.repeat.start(left);
            }
        }
    }
    if (state.effectSerial!=effect.serial) effect.play(state.setting("sound")?state.effect:QString(),state.effectSerial,false);
    if(effect.output)effect.output->setVolume(state.setting("sound")?1.:0.);
}
void TrackPlayer::preview(const QString &value,QString chip,int startTick) {effect.play(value,effect.serial+1,false,chip,startTick);}
KeyMonitor::KeyMonitor() {
    pump.setTimerType(Qt::PreciseTimer);
    QObject::connect(&pump,&QTimer::timeout,&pump,[this]{fill();});
}
void KeyMonitor::clear() {
    pump.stop();voices.clear();stream=nullptr;sink.reset();
}
void KeyMonitor::release(int id) {
    voices.removeIf([=](const auto &v){return v.id==id;});
}
void KeyMonitor::press(int id,int velocity,const QString &chip) {
    if(QGuiApplication::platformName()=="offscreen") return;
    if(!sink) {
        const auto device=QMediaDevices::defaultAudioOutput();
        auto format=device.preferredFormat();
        format.setSampleFormat(QAudioFormat::Int16);
        if(device.isNull() || !device.isFormatSupported(format)) return;
        sink=std::make_unique<QAudioSink>(device,format);
        sink->setBufferSize(format.bytesForDuration(24000));
        stream=sink->start();
        if(!stream) {clear();return;}
    }
    const int hz=qRound(440*std::exp2((id%128-69)/12.));
    const auto value="Key|1000|"+QString::number(hz);
    const int rate=sink->format().sampleRate();
    auto data=chip=="studio"?TrackPlayer::render(value,rate,1):
        studio_midi::Song::fromClip(value).render(-1,-1,chip,rate).mid(44);
    if(data.size()<512) return;
    release(id);
    if(voices.size()==8) voices.removeFirst();
    voices.append({id,velocity,0,data});
    if(!pump.isActive()) {pump.start(5);fill();}
}
void KeyMonitor::fill() {
    if(voices.isEmpty()) {pump.stop();return;}
    if(!sink || sink->state()==QAudio::StoppedState) {clear();return;}
    const auto format=sink->format();
    const int frames=qMin<int>(format.framesForBytes(sink->bytesFree()),format.sampleRate()/60);
    if(frames<=0) return;
    QList<qint16> samples(frames*format.channelCount());
    for(int i=0;i<frames;++i) {
        int mix=0;
        for(auto &v:voices) {
            qint16 sample;
            memcpy(&sample,v.data.constData()+2*v.frame,sizeof sample);
            mix+=int(sample)*v.velocity/127;
            if(++v.frame>=v.data.size()/2-96) v.frame=96;
        }
        for(int ch=0;ch<format.channelCount();++ch)
            samples[i*format.channelCount()+ch]=qBound(-32767,mix,32767);
    }
    if(stream->write(reinterpret_cast<const char*>(samples.constData()),samples.size()*2)<0) clear();
}

void TrackPlayer::stop() {music.play({},0,false);effect.play({},0,false);}

void drawWidgets(QPainter &p,const QRect &area,const PlayState &state,const QSet<QString> &items,bool native) {
    if (state.hud.isEmpty()) return;
    p.save();
    p.translate(area.topLeft());
    if (!native) p.scale(area.width()/320.,area.height()/320.);
    const int w=native ? area.width() : 320;
    const int h=native ? area.height() : 320;
    auto font=p.font();font.setPixelSize(h<100 ? 8 : 12);font.setBold(true);p.setFont(font);
    for (const auto &value:state.hud) {
        const auto f=value.split('|');
        if (f.size()!=5) continue;
        int x=qMin(w-18,f[3].toInt()*w/320),y=qMin(h-19,f[4].toInt()*h/320);
        const auto type=f[1],key=f[2];
        if (type=="wind") {
            const int phase=state.windPhase/60;
            x=qMin(x,w-96);
            p.save();
            p.setClipRect(0,0,w,h,Qt::IntersectClip);
            if (key=="up") {
                for (int i=0;i<5;++i) {
                    const int u=x+6+20*i,v=y+11-(phase+5*i)%12;
                    p.fillRect(u,v+2,2,6,QColor("#52dfef"));
                    p.fillRect(u-1,v,4,4,Qt::white);
                }
            } else {
                for (int i=0;i<3;++i) {
                    const int u=x+(phase*4+i*17)%48,v=y+3+i*6;
                    p.fillRect(u,v,38,2,QColor("#52dfef"));
                    p.fillRect(u+13,v,26,2,Qt::white);
                    p.fillRect(u+38,v-2,3,3,Qt::white);
                    p.fillRect(u+34,v-3,6,2,Qt::white);
                }
            }
            p.restore();
            continue;
        }
        if (type=="bar") {
            x=std::min(x,w-104);
            p.fillRect(x,y,104,16,QColor("#14272c"));
            p.fillRect(x+2,y+2,100*state.hp/state.maxHp,12,QColor("#5ddcaa"));
            continue;
        }
        if (type=="icon") {
            if (items.contains(key)) {
                p.fillRect(x,y,18,18,QColor("#14272c"));p.fillRect(x+4,y+4,10,10,QColor("#ffce52"));
            }
            continue;
        }
        QString label=key;
        if (type=="health") label+=QString(" %1/%2").arg(state.hp).arg(state.maxHp);
        if (type=="counter") label+=" "+QString::number(state.counters.value(key));
        if (type=="item") label+=" "+QString::number(state.quantity(items,key));
        label=p.fontMetrics().elidedText(label,Qt::ElideRight,w-10);
        const int width=p.fontMetrics().horizontalAdvance(label)+10;
        x=std::min(x,w-width);
        p.fillRect(x,y,width,19,QColor("#14272c"));
        p.setPen(Qt::white);p.drawText(x+5,y+14,label);
    }
    p.restore();
}
