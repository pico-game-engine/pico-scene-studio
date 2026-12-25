#pragma once
#include <QJsonObject>
#include <QList>

namespace score {
constexpr int ppq=480, maxEvents=256, maxBytes=4096, maxPatterns=32, maxSlots=64;
struct Note { int hz,ticks; }; // Negative Hz continues the preceding pitch.
struct Pattern { QString name; QList<Note> notes; };
struct Sequence {
    int tempo=500000, first=0, end=1; // microseconds per quarter, half-open slot range
    QList<Pattern> patterns;
    QList<int> order;
    int ticks=0, loopStart=0, loopEnd=0;
    int ms(int tick) const {return int((qint64(tick)*tempo+ppq*1000-1)/(ppq*1000));}
    int length() const {return ms(ticks);}
    bool loopAudible() const;
    QList<Note> runs() const;
    QString parse(const QString &clip);
    QJsonObject json() const;
};
inline bool timed(const QString &clip) {return clip.section('|',1,1)=="T1";}
int duration(const QString &clip);
QString description(const QString &clip);
QJsonObject command(const QJsonObject &args);
QJsonObject fromMidi(const QJsonObject &source,const QString &name);
}
