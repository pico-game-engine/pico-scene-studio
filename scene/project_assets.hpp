#pragma once
#include "document.hpp"
#include <QDir>
#include <functional>

class QWidget;

namespace project_assets {
QString recoverPublish(const QString &manifest);
QString moveUnused(const QString &manifest,const QString &relative,bool level,bool preview,QJsonObject &result);
struct Entry {
    QString id,kind,name,path;
    QStringList uses;
    bool duplicate=false;
    QString issue;
    QStringList parents;
};
QString projectId(const QString &manifest);
QString manifestFor(const QString &path,const QString &id);
// Editable arrangements are project sources. Runtime assets keep their compact identity.
inline QString audioKey(const QString &clip,bool fx) {return (fx?"fx:":"music:")+clip;}
QJsonObject audioSource(const QString &manifest,const QString &clip,bool fx);
QString storeAudioSource(const QString &manifest,const QString &clip,bool fx,const QJsonObject &source,bool preview=false);
QString prepare(const QDir &root);
QString directory(const QString &manifest,const QString &relative);
QStringList sources(const QDir &root);
QString validateCopy(const QString &manifest,Library library);
QString restoreArchive(const QString &path,const QString &destination,Library library,
                       const QString &digest,bool confirm,QJsonObject &report);
QString upgrade(const QString &manifest,const QString &folder,Library library,QString &result);

class Store {
    QDir root;
    QMap<QString,QString> files;
    QHash<QString,QString> kinds;
    QMap<QString,QJsonValue> resolved;
    QString error;
    QJsonValue put(const QString &kind,const QString &name,const QJsonValue &value);
    QJsonValue model(QJsonObject data);
    QJsonValue action(const QString &op,const QJsonValue &value);
    QJsonArray layout(QJsonArray nodes);
    QJsonArray encodeRules(QJsonArray rules);
    QJsonValue expand(QJsonValue value,int depth,qint64 &budget);
    QJsonObject record(const QString &relative);
public:
    explicit Store(const QDir &dir);
    QString encodeScene(QByteArray &bytes,const QString &id,const QString &name);
    QString decodeScene(QByteArray &bytes);
    QString encodeFlow(QJsonObject &flow);
    QString decodeFlow(QJsonObject &flow);
    QString addModel(const Asset &asset);
    QString checkGroupName(const QString &name);
    QString save(const QString &kind,const QString &name,const QJsonValue &data);
    QString inspect(const QStringList &scenes,QList<Entry> &entries);
    QString read(const QString &id,QJsonValue &value);
    QList<QPair<QString,QJsonValue>> values(const QString &kind);
};
using AssetCommand=std::function<QString(const QJsonObject &,QJsonObject &)>;
QString shareRules(const QString &manifest,const QString &source,const QJsonObject &request,QJsonObject &result);
QString manage(const QString &manifest,const QJsonObject &request,QJsonObject &result);
void browse(QWidget *parent,const QString &manifest,std::function<void(const Entry &,const QJsonValue &)> use,AssetCommand command,QString preferred={});
}
