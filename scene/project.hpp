#pragma once
#include "document.hpp"
#include "board.hpp"

enum class Starter { Room, KeyDoor, Tiles, Exploration, Maze, Escape, Dungeon, Quest, Mystery, Arena, Adventure };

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
    QMap<QString,Scene> sets;
    QString adventureManifest;
    QJsonObject liveAdventure;
};
QStringList runtimeBudget(const QByteArray &app);
QByteArray saveSchema(const PlayWorld &world,const Library &library);
QString loadCutsceneSets(const QString &manifest,const QString &room,const QJsonArray &rules,
                         Library &library,QMap<QString,Scene> &sets);
QString checkPlayerStarts(const PlayWorld &world, const Library &library, bool includeEntry);
PlayWorld starterWorld(Starter starter);
QString createAdventure(const QString &folder,QString &manifest,const QJsonObject &metadata={});
QString createKingExample(const QString &folder, QString &manifest);
QString createTennisExample(const QString &folder, QString &manifest);
QString createProject(const QString &folder, const PlayWorld &world, const Library &library, QString &manifest,
                      const QJsonObject &metadata = {{"board","auto"}});
QString loadPlayWorld(const QString &manifest, const QString &entryPath, const Scene &entry,
                      const QString &editedPath, const Scene &edited, Library &library, PlayWorld &world);
QByteArray buildPicoCalcApp(const PlayWorld &world, const Library &library, QString &error,
                            QStringList *bakedAssets = nullptr);

// ZIP, USB and device tests share one deployable build. The explicit .py
// export remains a self-contained source file for editing and simulation.
namespace GamePackage { struct Build; }
GamePackage::Build buildGame(const PlayWorld &world, const Library &library, QString &error,
                             QStringList *bakedAssets = nullptr, bool singleFile = false);
