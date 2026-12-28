#pragma once
#include <QJsonObject>
#include <QJsonArray>
#include <QByteArray>
#include <memory>
class QWidget;

namespace studio_midi {
struct Event {
    int track=0, tick=0;
    QByteArray data;
    double ms=0;
};
struct NoteSpan {
    int on,off,track,channel,key,start,end;
};
struct Song {
    int format=0, division=480, tracks=1;
    QList<Event> events;
    QString read(QByteArray bytes,bool keepOriginal=false);
    QString fromJson(QJsonObject json);
    QJsonObject json() const;
    bool hasOriginal() const {return !imported.isEmpty();}
    QByteArray bytes(bool original=false) const;
    QString prepare();
    QList<NoteSpan> notes() const;
    QString quantize(int grid,int track,int channel);
    QString removeNote(int index);
    QString removeTrack(int index);
    QString adjustNote(int index,int start,int end,int key);
    QJsonObject lane(const QJsonObject &args) const;
    int suggestedStep(int track,int fallback) const;
    QJsonObject reduce(QString name,int stepMs,int track,int channel,QString mode,int startMs) const;
    QByteArray render(int track,int channel,QString chip="studio",int rate=22050) const;
    QByteArray vgm(int track,int channel,QString chip) const;
    static Song fromClip(const QString &clip);
private:
    // Implicit sharing keeps the exact input cheap to retain across Undo snapshots.
    QByteArray imported;
};
QJsonObject tool(const QString &name,const QJsonObject &args,const QString &target);
QJsonObject ports();
inline bool rtMidiReady(const QJsonObject &report) {
    // Port enumeration can succeed without a keyboard attached.
    return report.value("backend").toString() == "RtMidi";
}
class LiveSession {
public:
    virtual ~LiveSession()=default;
    virtual QJsonObject command(const QJsonObject &args,bool deviceAccess)=0;
    virtual bool active() const=0;
};
std::unique_ptr<LiveSession> liveSession();
QString chooseTracker(QWidget *owner);

}
