#pragma once
#include "project.hpp"

class QWidget;
QStringList resourceBudget(const Scene &room,const Library &assets,qint64 *peak=nullptr);
void editWorld(QWidget *parent,const QString &manifest,const QString &file,const Scene &source,Library assets,int selected,std::function<void(Scene)> apply);
