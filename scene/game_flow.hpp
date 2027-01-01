#pragma once
#include "project.hpp"
#include <QImage>

class QWidget;
class QDialog;
class QPainter;
namespace flow {
constexpr int manifestLimit = 4 * 1024 * 1024;
QString name(const QString &kind);
const QMap<QString,QString> &storageNodes();
QStringList outputs(const QJsonObject &node);
QString destination(const QJsonObject &node, int port);
QString levelId(const QJsonObject &graph, const QString &path);
QJsonObject savedGraph(const QJsonObject &header);
QJsonObject defaults(const PlayWorld &world);
QString validate(const QJsonObject &graph);
QStringList automaticLoop(const QJsonObject &graph);
QString branchIssue(const QJsonObject &node);
const QMap<QString,QString> &branchTests();
bool branchResult(const QJsonObject &node,const QJsonObject &state);
QString edit(QJsonObject &graph,const QJsonObject &request,QJsonObject &result);
QString load(const QString &manifest, const QString &editedPath, const Scene &edited,
             Library &library, PlayWorld &world, const QJsonObject *draft = nullptr);
void paintStroke(QImage &image,QPoint start,QPoint end,QColor ink,int width);
QImage picture(const QJsonObject &node);
QString encodePicture(const QImage &source);
void appendPlayer(QByteArray &app, QByteArray &records, const PlayWorld &world, QString &error);
void paintScreen(QPainter &p,QRect area,GameDisplay display,const QJsonObject &screen,const QImage &art,int choice,double progress);
void editScreen(QWidget *parent,const QJsonObject &screen,GameDisplay display,std::function<void(QJsonObject)> apply);
QJsonArray trace(PlayWorld world,Library library,const QJsonArray &steps,QJsonArray *timings=nullptr);
QDialog *startSession(QWidget *parent,PlayWorld world,Library library);
QWidget *inputTarget(QDialog *session);
QJsonObject sessionInfo(QDialog *session);
void play(QWidget *parent, PlayWorld &world, const Library &library);
}
