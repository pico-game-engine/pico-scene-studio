#pragma once
#include "sprite_studio.hpp"
#include <QPointer>
class QAction;
namespace sprites {
bool saveArtDraft(const QString &id,const Obj &document,QString kind,int frame);
bool saveDraftFile(const QString &id,const Sequence &seq,int frame);
void chooseDraft(QWidget *parent,std::function<void(const Obj &)> use);
void discardDraft(const QString &id);
QString configureKeys(const QList<QPointer<QAction>> &actions,const Obj &args,Obj &result);
void loadKeys(const QList<QPointer<QAction>> &actions);
void customizeKeys(QWidget *parent,const QList<QPointer<QAction>> &actions);
}
