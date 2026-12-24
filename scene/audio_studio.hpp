#pragma once
#include <QIcon>
#include <QWidget>
#include <functional>

namespace audio_studio {
struct Clip {
    QString value;
    bool effect=false;
};
using ApplyTrack=std::function<bool(const QString &)>;

class Workspace : public QWidget {
  public:
    static Workspace *create();
    virtual void setProject(const QString &manifest)=0;
    virtual void openTrack(Clip clip)=0;
    virtual void refreshPreferences(bool music,bool fx)=0;
    std::function<void()> tabChanged;
    virtual bool effectTab() const=0;
    virtual void selectTab(bool effect)=0;
    virtual void editSequence(bool tracker)=0;
    virtual void openMidi(const QString &path,bool fx)=0;
    virtual void setArena(bool arena)=0;
    virtual void editNode(Clip initial,ApplyTrack apply)=0;
    virtual void finishNode()=0;
    virtual void stop()=0;
    std::function<void(Clip)> add;
    std::function<void()> back;
    std::function<void()> dismiss;
};
QList<Clip> factoryClips();
QIcon icon();
QByteArray wav(const QString &value);
}
