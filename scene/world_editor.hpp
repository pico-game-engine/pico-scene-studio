#pragma once
#include "project.hpp"

class QWidget;
inline bool worldDoor(const Scene &room,int i) {
    if(i<0 || i>=room.objects.size()) return false;
    const auto &event=room.objects[i].event;
    return room.canOpen(-1,i) && !event.finish && event.openTarget.isNull();
}
inline void setDoorDestination(ObjectEvent &event,const QString &destination) {
    event.destination=destination;
    if(event.trigger.isEmpty() && !destination.isEmpty()) {
        event.trigger="interact";event.prompt="Travel";event.id=QUuid::createUuid().toString(QUuid::WithoutBraces);
    }
}
QStringList resourceBudget(const Scene &room,const Library &assets,qint64 *peak=nullptr,QJsonObject *metrics=nullptr);
void editWorld(QWidget *parent,const QString &manifest,const QString &file,const Scene &source,Library assets,int selected,std::function<void(Scene)> apply);
