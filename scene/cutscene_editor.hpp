#pragma once
#include "cutscene_timeline.hpp"
#include "document.hpp"
#include <QWidget>

namespace studio_nodes {
// The dock outlives individual drafts. Hiding it only pauses the preview.
class CutscenePane final : public QWidget {
    class Workspace;
    Workspace *editor=nullptr;
    QWidget *chooser=nullptr,*adventure=nullptr;
    void finish();
public:
    explicit CutscenePane(QWidget *parent);
    std::function<void()> showPanel,hidePanel,modified,returnToGraph;
    std::function<QPair<QString,QString>()> projectLocation;
    bool pending() const;
    bool active() const {return editor || adventure;}
    void editAdventure(const QString &manifest,const QJsonObject &room,std::function<QString(const QJsonObject &)> apply,
                       int spot=-1,int rule=-1);
    QJsonObject state() const;
    void clear();
    void choose(const QStringList &names,std::function<void(int)> select);
    void edit(const Scene &scene,const Library &library,const logic::Graph &graph,int index,
              const std::function<QString(QString)> &propName,
              std::function<QString(logic::Graph)> apply,bool creating,bool fromNode);
};
}
