#pragma once
#include "game_flow.hpp"
#include "node_graph.hpp"

namespace studio_checks {
struct Issue {
    enum Kind { Rule, Flow, Prop, Spawn, Asset, Room, Budget, General } kind;
    QString location, message;
    bool warning=false;
    int index=-1;
    QString id, path;
    QStringList cycle;
};
QList<Issue> graphIssues(const logic::Graph &graph,const Scene &scene,
                         const QJsonArray *validatedRows=nullptr);
QList<Issue> projectIssues(const QString &project,const QString &file,const Scene &scene,
                           Library assets,const QJsonObject *draft);
}
