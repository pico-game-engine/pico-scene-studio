#pragma once
#include "project.hpp"
#include <QLockFile>
#include <memory>

class QWidget;
class QAction;

class SceneRecovery {
    QString path;
    std::unique_ptr<QLockFile> lock;
public:
    bool snapshot(const QString &file, const QString &project, const QByteArray &scene,const QJsonObject &draft={});
    void clear();
    static QStringList available(const QString &workspace={},const QString &project={});
    bool claim(const QString &record, QString &file, QString &project, Library &library, Scene &scene, QString &error,QJsonObject *draft=nullptr,
               const QString &workspace={},QString *digest=nullptr);
};

void rememberDocument(const QString &path);
enum class StartAction { Close, NewGame, Open, Recent, Guide, Recover };
struct StartChoice { StartAction action = StartAction::Close; QString path; };
StartChoice welcomeScreen(QWidget *parent, const QStringList &recoveries);

struct SceneChoice { QString path; bool opening = false, remove=false; };
QStringList projectScenes(const QString &manifest);
void browseScenes(QWidget *parent, const QString &manifest, const QString &current, std::function<void(SceneChoice)> open);
QJsonObject projectInfo(const QString &manifest);
QString mergeProjectSettings(QJsonObject &info,const QJsonObject &patch);
void editProjectInfo(QWidget *parent, QJsonObject info, std::function<void(QJsonObject)> apply,QAction *inputs);
QString largeRoomWarning(const PlayWorld &world, const Library &library);
QStringList sceneStats(const Scene &scene, const Library &library, double renderMs);
