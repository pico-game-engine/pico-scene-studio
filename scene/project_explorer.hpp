#pragma once
#include "project_assets.hpp"
#include <QTreeWidget>
#include <QTabBar>
#include <functional>

class QLineEdit;
class QPushButton;
class QToolButton;

class ProjectExplorer final : public QWidget {
    class Tree;
    Tree *tree;
    QLineEdit *search;
    QPushButton *add,*remove;
    QToolButton *options;
    QJsonObject layoutData;
    QString manifest,current,opening,standaloneName;
    QWidget *startRow;
    QAction *addAsset,*tileAssets;
    bool adventure=false;
    QJsonArray displayed;
    QJsonArray levelItems(const QString &room,const Scene &scene,const Library &library) const;
    QStringList rooms;
    QList<QJsonObject> undo,redo;
    QString label(const QString &room) const;
    void filter();
    void updateRemove();
    QStringList destinations(const QJsonObject &item) const;
    void showMenu(QJsonObject item,QPoint position,bool tab=false);
    void command(QString action,QJsonObject item);
    void populate(const QJsonArray &items);
    void syncTabs();
    void markActive();
public:
    explicit ProjectExplorer(QWidget *parent=nullptr);
    QWidget *strip;
    QTabBar *tabs;
    QToolButton *toggle;
    std::function<void(QString,QJsonObject)> run;
    std::function<void()> refresh;
    std::function<QString(QJsonObject)> save;
    void load(const QString &project,const QString &file,const Scene &scene,const Library &library,
              const QJsonObject &flow,bool modified);
    void setDirty(bool value);
    void newGroup(){command("addGroup",{});}
    void refreshLevel(const Scene &scene,const Library &library);
    QString organize(const QJsonObject &request,QJsonObject &result);
    void closeTab(const QString &room);
    QStringList openTabs() const;
    QJsonObject inspect(const Scene &scene,const Library &library,const QJsonObject &flow,
                        const QList<project_assets::Entry> *records=nullptr) const;
    bool matches(const QStringList &files,const QJsonObject &data) const {
        return files==rooms && data["explorer"].toObject()==layoutData && data["openingScene"].toString()==opening;
    }
private:
    bool dirty=false;
    QStringList opened;
};
