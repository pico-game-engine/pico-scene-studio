#include "play_media.hpp"
#include <QPainter>
#include <QGuiApplication>
#include <QMediaDevices>
#include <QAudioDevice>
#include <cmath>
namespace {QString audioStatus="Audio · waiting for a sound";}
QString TrackPlayer::status() {return audioStatus;}

void TrackPlayer::Channel::play(QString value,int version,bool loop) {
    if (serial==version && value==track) return;
    repeat.stop();
    output.reset();pcm.close();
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
    const auto notes=value.section('|',2).split(',');
    const int ms=value.section('|',1,1).toInt(), samples=ms*format.sampleRate()/1000;
    QByteArray data;
    for (auto pitch:notes) {
        const double step=6.28318530718*pitch.toInt()/format.sampleRate();
        for (int i=0;i<samples;++i) {
            const qint16 sample=std::sin(step*i)*4500*std::min({1.,i/120.,(samples-i)/180.});
            for (int c=0;c<format.channelCount();++c) data.append(reinterpret_cast<const char*>(&sample),2);
        }
    }
    pcm.setData(data);pcm.open(QIODevice::ReadOnly);
    output=std::make_unique<QAudioSink>(device,format);
    audioStatus="Audio · "+device.description()+QString(" · %1 Hz · %2 ch").arg(format.sampleRate()).arg(format.channelCount());
    QObject::connect(output.get(),&QAudioSink::stateChanged,&repeat,[this](auto) {
        if(output && (output->error()==QAudio::OpenError || output->error()==QAudio::IOError || output->error()==QAudio::FatalError)) {
            repeat.stop();audioStatus="Audio blocked · cannot play on this device. Check output settings and replay.";
        }
    });
    output->start(&pcm);
    if(output->error()!=QAudio::NoError) {audioStatus="Audio blocked · cannot start the output. Check your sound device.";return;}
    if (loop) {
        repeat.disconnect();
        QObject::connect(&repeat,&QTimer::timeout,&repeat,[this]{pcm.seek(0);output->start(&pcm);});
        repeat.start(ms*notes.size());
    }
}

void TrackPlayer::sync(const PlayState &state) {
    music.play(state.music,state.musicSerial,true);
    if (state.effectSerial!=effect.serial) effect.play(state.effect,state.effectSerial,false);
}
void TrackPlayer::preview(const QString &value) {effect.play(value,effect.serial+1,false);}
void TrackPlayer::stop() {music.play({},0,false);effect.play({},0,false);}

void drawWidgets(QPainter &p,const QRect &area,const PlayState &state,const QSet<QString> &items) {
    if (state.hud.isEmpty()) return;
    p.save();p.translate(area.topLeft());p.scale(area.width()/320.,area.height()/320.);
    auto font=p.font();font.setPixelSize(12);font.setBold(true);p.setFont(font);
    for (const auto &value:state.hud) {
        const auto f=value.split('|');
        if (f.size()!=5) continue;
        int x=f[3].toInt(),y=f[4].toInt();
        const auto type=f[1],key=f[2];
        if (type=="bar") {
            x=std::min(x,216);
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
        const int width=std::min(320,p.fontMetrics().horizontalAdvance(label)+10);
        x=std::min(x,320-width);
        p.fillRect(x,y,width,19,QColor("#14272c"));
        p.setPen(Qt::white);p.drawText(x+5,y+14,label);
    }
    p.restore();
}
