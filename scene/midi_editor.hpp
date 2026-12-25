#pragma once
#include <QWidget>
#include <QJsonObject>
#include <functional>

namespace studio_midi {
class Editor : public QWidget {
public:
    using QWidget::QWidget;
    std::function<void(QString,bool)> done;
    std::function<QString(QString,QJsonObject)> publish;
    std::function<void(QJsonObject)> arrange;
    virtual void arrangeTake()=0;
    virtual QJsonObject source() const=0;
    virtual bool hasEdits() const=0;
    virtual void restoreSource(const QJsonObject &source)=0;
    virtual void configurePublish(QString label)=0;
    virtual void renameClip(QString title)=0;
    virtual bool recordingTake() const=0;
    virtual void reloadTakes()=0;
    virtual void suspend()=0;
    virtual void importFile(QString path)=0;
};
Editor *createEditor(QWidget *owner,QString clip,bool fx,QString file,QString chip,QString project);
}
