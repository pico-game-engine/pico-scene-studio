#pragma once
#include "document.hpp"
#include "board.hpp"

enum class Starter { Room, KeyDoor, Tiles, Exploration, Maze, Escape, Dungeon, Quest, Mystery, Arena };

QString readSceneFile(const QString &path, Library &library, Scene &scene,QString *assetManifest=nullptr);
QByteArray projectManifest(const QString &entry);
QString relativeProjectScene(const QString &manifest, const QString &path);
QString projectOpeningScene(const QString &manifest, QString &sceneFile);
QByteArray buildPicoCalcApp(const Scene &scene, const Library &library, QString &error);

struct PlayWorld {
    QString entry;
    QMap<QString, Scene> rooms;
    ItemIndicator hud;
    QJsonObject flow;
    GameTarget target;
};
QByteArray saveSchema(const PlayWorld &world,const Library &library);
QString checkPlayerStarts(const PlayWorld &world, const Library &library, bool includeEntry);
PlayWorld starterWorld(Starter starter);
QString createProject(const QString &folder, const PlayWorld &world, const Library &library, QString &manifest,
                      const QJsonObject &metadata = {{"board","auto"}});
QString loadPlayWorld(const QString &manifest, const QString &entryPath, const Scene &entry,
                      const QString &editedPath, const Scene &edited, Library &library, PlayWorld &world);
QByteArray buildPicoCalcApp(const PlayWorld &world, const Library &library, QString &error,
                            QStringList *bakedAssets = nullptr);
