#pragma once
#include "game_flow.hpp"
#include "game_package.hpp"

namespace project_route {
using Completed=std::function<void(QJsonObject)>;
QString document(const QString &project,const QString &root,const QJsonObject &recording,
                 const QJsonObject &args,QJsonObject &result);
using Dispatch=std::function<QString(const QJsonObject &,QJsonObject &,Completed)>;
QWidget *panel(QWidget *parent,Dispatch command);
QString run(QWidget *parent,const PlayWorld &world,const Library &library,
            const GamePackage::Build &game,const QString &app,
            const QJsonObject &request,QJsonObject &result,Completed completed={});
}
