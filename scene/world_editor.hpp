#pragma once
#include "project.hpp"

class QWidget;
QStringList resourceBudget(const Scene &room,const Library &assets,qint64 *peak=nullptr);
bool editWorld(QWidget *parent,const QString &manifest,const QString &file,Scene &current,Library assets,int selected);
