#pragma once
#include "gameplay.hpp"
#include <QTimer>
#include <QBuffer>
#include <QAudioSink>
#include <memory>

class TrackPlayer {
    struct Channel {
        QBuffer pcm;
        std::unique_ptr<QIODevice> timeline;
        std::unique_ptr<QAudioSink> output;
        QTimer repeat;
        int serial=0;
        QString track;
        void play(QString value,int version,bool loop,QString chip="studio",int startTick=0);
    };
    Channel music, effect;
  public:
    static QString status();
    static QByteArray render(const QString &value,int rate,int channels,int startTick=0);
    void sync(const PlayState &state);
    void preview(const QString &value,QString chip="studio",int startTick=0);
    void stop();
};
// One device stream for all held MIDI keys.
class KeyMonitor {
    struct Voice {int id,velocity,frame;QByteArray data;};
    QList<Voice> voices;
    QTimer pump;
    std::unique_ptr<QAudioSink> sink;
    QIODevice *stream=nullptr;
    void fill();
public:
    KeyMonitor();
    void press(int id,int velocity,const QString &chip);
    void release(int id);
    void clear();
};
void drawWidgets(QPainter &p,const QRect &area,const PlayState &state,const QSet<QString> &items,bool native=false);
