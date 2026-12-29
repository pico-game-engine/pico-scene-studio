#pragma once
#include <QJsonObject>
#include <QJsonArray>
#include <QImage>
#include <functional>
class QWidget;
namespace king::cinema {
using Obj=QJsonObject;
using Array=QJsonArray;
using Sample=std::function<QString(const Obj &,int,Obj &,QImage &)>;
Sample sampler(const QString &manifest,const Obj &room);
QString validate(const Obj &room);
QString command(const QString &manifest,Obj &room,const Obj &args,Obj &result);
class Timeline;
QWidget *timeline(QWidget *owner,const QString &manifest,const Obj &room,
    std::function<QString(const Obj &)> apply,std::function<void()> changed,std::function<void()> finish);
void select(QWidget *editor,int spot,int rule);
Obj state(QWidget *editor);
}
