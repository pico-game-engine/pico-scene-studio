#pragma once
#include <QString>
#include <QStringList>
#include <QJsonObject>
#include <QByteArray>

namespace GamePackage {
inline constexpr char gamesDir[] = "picoware/apps/games/";
struct Build {
    QByteArray module, data;
    QString extension = ".py";
    QStringList budget;
    QJsonObject checkpointSchema;
    bool standaloneAdventure = false;
    QStringList paths(const QString &name) const;
    qsizetype size() const { return module.size()+data.size(); }
    QString moduleDigest() const;
    QString dataDigest() const;
    QString digest() const;
    QJsonObject details(const QString &name) const;
};
QString findTool(const QString &name);
QString compilePlayer(Build &game, const QString &compiler, bool adventure = false);
bool validAppId(const QString &id);
QString projectApp(const QString &manifest,const QJsonObject &settings,bool standaloneAdventure=false);
QString appName(const QString &projectName);
QString write(const QString &path, const QString &name, const Build &game, bool tiles, bool arena = false,
              const QJsonObject &info = {}, bool flow = false);
QString archiveProject(const QString &path, const QString &manifest, const QStringList &scenes,
                       const QString &replacement={},const QByteArray &roomBytes={},bool preview=false);
}
