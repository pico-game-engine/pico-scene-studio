#pragma once
#include "project.hpp"
#include <QLockFile>
#include <memory>

class QWidget;
class QAction;

class SceneRecovery {
    QString path,owner;
    std::unique_ptr<QLockFile> lock;
public:
    QString projectId() const { return owner; }
    bool snapshot(const QString &file, const QString &project, const QByteArray &scene,const QJsonObject &draft={});
    void clear();
    static QStringList available(const QString &workspace={},const QString &project={});
    bool claim(const QString &record, QString &file, QString &project, Library &library, Scene &scene, QString &error,QJsonObject *draft=nullptr,
               const QString &workspace={},QString *digest=nullptr);
};

void rememberDocument(const QString &path);
enum class StartAction { Close, NewGame, Examples, Open, Recent, Guide };
struct StartChoice { StartAction action = StartAction::Close; QString path; };
using CopyReview=std::function<QString(const QString &path,const QString &destination,
                                       const QJsonObject &ticket,QJsonObject &report)>;
void welcomeScreen(QWidget *parent,const QStringList &recoveries,CopyReview review,std::function<void(StartChoice)> choose);

QStringList projectScenes(const QString &manifest);
QJsonObject projectInfo(const QString &manifest);
QString mergeProjectSettings(QJsonObject &info,const QJsonObject &patch);
void editProjectInfo(QWidget *parent, QJsonObject info, std::function<void(QJsonObject)> apply,QAction *inputs);
QString largeRoomWarning(const PlayWorld &world, const Library &library);
QStringList sceneStats(const Scene &scene, const Library &library, double renderMs);
