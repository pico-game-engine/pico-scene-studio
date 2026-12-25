#pragma once
#include <QJsonObject>
#include <functional>
class QWidget;

namespace score {
using Publish=std::function<QString(QString,QJsonObject,bool)>;
using Share=std::function<void(QString,QJsonObject)>;
QWidget *editor(QJsonObject data,QString label,bool looping,bool allowOnce,Publish publish,
                std::function<void()> cancel,std::function<void(QJsonObject)> midi,Share share);
QJsonObject draft(QWidget *page);
void stopPreview(QWidget *page);
}
