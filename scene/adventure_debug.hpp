#pragma once
#include <QWidget>
#include <QJsonObject>
#include <functional>

class QStackedWidget;
namespace king {
class Debugger : public QWidget {
public:
    static Debugger *create(const QString &manifest,const QJsonObject &room,QStackedWidget *stage);
    virtual QJsonObject command(const QJsonObject &request)=0;
    virtual void refreshRoom()=0;
    virtual void start(int index=-1)=0;
    virtual bool active() const=0;
    virtual QWidget *screen() const=0;
    std::function<void(int,int,QString)> trace;
    std::function<void(int)> locate,edit;
    std::function<void()> reveal;
};
}
