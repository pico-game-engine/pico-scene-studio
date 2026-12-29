#pragma once
#include <QIcon>
#include <QJsonObject>
#include <QWidget>
#include <functional>

namespace audio_studio {
struct Clip {
    QString value;
    bool effect=false;
    QString target;
    bool once=false;
};
using ApplyTrack=std::function<bool(const QString &)>;

class Workspace : public QWidget {
  public:
    static Workspace *create();
    virtual void setProject(const QString &manifest,const QString &sceneKey={})=0;
    virtual void openTrack(Clip clip)=0;
    virtual void refreshPreferences(bool music,bool fx)=0;
    std::function<void()> tabChanged;
    virtual bool effectTab() const=0;
    virtual bool recordingTake() const=0;
    virtual void reloadLibrary()=0;
    virtual bool midiActive() const=0;
    virtual bool arrangementActive() const=0;
    virtual void editArrangement()=0;
    virtual void selectTab(bool effect)=0;
    virtual void editSequence(bool tracker)=0;
    virtual void openMidi(const QString &path,bool fx)=0;
    virtual void setArena(bool arena)=0;
    virtual void editNode(Clip initial,ApplyTrack apply)=0;
    virtual void finishNode()=0;
    virtual void stop()=0;
    std::function<void(Clip)> add;
    std::function<void(Clip,QJsonObject)> shared;
    virtual void previewClip(const Clip &clip)=0;
    std::function<QString(const Clip &,const QJsonObject &,const QString &)> publish;
    std::function<bool()> saveScene;
    std::function<QString()> selectedTrigger;
    std::function<QJsonObject(const QString &,bool)> sourceFor;
    QJsonObject stagedSources;
    QString storeSource(const QString &manifest,const QString &clip,bool fx,const QJsonObject &source,bool preview=false) const;
    std::function<void()> back;
    std::function<void()> dismiss;
};
QJsonObject noteEdit(const QJsonObject &args);
QList<Clip> factoryClips();
bool audible(const QString &clip);
QIcon icon();
QByteArray wav(const QString &value,int startTick=0);
}
