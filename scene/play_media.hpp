#pragma once
#include "gameplay.hpp"
#include <QTimer>
#include <QBuffer>
#include <QAudioSink>
#include <memory>

class TrackPlayer {
    struct Channel {
        QBuffer pcm;
        std::unique_ptr<QAudioSink> output;
        QTimer repeat;
        int serial=0;
        QString track;
        void play(QString value,int version,bool loop,QString chip="studio");
    };
    Channel music, effect;
  public:
    static QString status();
    static QByteArray render(const QString &value,int rate,int channels);
    void sync(const PlayState &state);
    void preview(const QString &value,QString chip="studio");
    void stop();
};
void drawWidgets(QPainter &p,const QRect &area,const PlayState &state,const QSet<QString> &items,bool native=false);
