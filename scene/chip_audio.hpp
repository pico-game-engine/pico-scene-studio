#pragma once
#include <QByteArray>
#include <QStringList>

namespace studio_chip {
struct Note { int id; double frequency,level; };
QStringList chips();
QString label(QString id);

// Translate note changes to timestamped chip register writes. The emulator
// receives only logs produced by this encoder, never untrusted VGM input.
class Stream {
    QString chip;
    QByteArray data;
    int position=0,count=0;
    struct Slot {int id=-1;double hz=0,level=0;};
    Slot slots_[9];
    void header(int offset, quint32 value);
    void reg(int slot,int address,int value);
    void psg(int value);
    void set(int slot,Slot note);
public:
    explicit Stream(QString id);
    void update(double ms,const QList<Note> &notes);
    QByteArray finish(double ms);
};
QByteArray emulate(const QByteArray &vgm,int rate,int frames);
}
