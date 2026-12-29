#pragma once
#include <QJsonObject>
#include "audio_studio.hpp"
#include <QWidget>
#include <QImage>
#include <functional>

class FlowEditor : public QWidget {
  public:
    static FlowEditor *create();
    virtual void reset(const QString &manifest) = 0;
    virtual void refresh() = 0;
    virtual bool pending() const = 0;
    virtual QJsonObject document()=0;
    virtual const QJsonObject *draft() const = 0;
    virtual void restoreDraft(const QJsonObject &graph)=0;
    virtual void locate(const QString &id,int port,const QStringList &cycle)=0;
    virtual void openItem(const QString &id)=0;
    virtual void previewAsset(const QString &key)=0;
    virtual void checkFlow() = 0;
    std::function<void(const QString &)> checked;
    virtual bool apply() = 0;
    std::function<void()> changed, playGame;
    std::function<void(QString)> openLevel;
    std::function<void(audio_studio::Clip,audio_studio::ApplyTrack)> editAudio;
    std::function<QImage(QString)> assetImage;
    std::function<QString(const QJsonObject &,bool)> check;
    std::function<QJsonObject(const QStringList &)> describeLevels;
    QJsonObject levels;
};
