#pragma once
#include <QJsonObject>
#include <functional>
class QWidget;

namespace project_assets {
struct ClipUndo {
    QString manifest,backup;
    QJsonObject files;
};
QString sharedAudio(const QString &manifest,const QJsonObject &request,QJsonObject &reply,ClipUndo &undo);
bool hasClipLinks(const QString &path);
QString linkedClip(const QString &path,const QString &nodeId);
QString retainClipLinks(const QString &manifest,const QString &path,const QJsonArray &layout,QByteArray *saved=nullptr);
using ClipCommand=std::function<QString(const QJsonObject &,QJsonObject &)>;
void sharedAudioDialog(QWidget *parent,ClipCommand command,QString room,QString nodeId,QString clipId,
                       QString draft,bool fx,QJsonObject source);
}
