#include "rule_items.hpp"
#include "flow_checks.hpp"
#include "project_assets.hpp"
#include "shared_audio.hpp"
#include "adventure_items.hpp"
#include "project_checks.hpp"
#include "graph_checks.hpp"
#include "play_collision.hpp"
#include "studio_tools.hpp"
#include "world_editor.hpp"
#include <QFile>
#include <QRegularExpression>
#include <QDir>
#include <QJsonDocument>
#include "audio_studio.hpp"

namespace studio_checks {
QList<Issue> graphIssues(const logic::Graph &graph,const Scene &scene,
                         const QJsonArray *validatedRows) {
    using namespace logic;
    QList<Issue> out;
    auto issue=[&](int i,QString text,bool warning=false) {
        if(i>=graph.size())i=-1;
        const auto label=i<0 ? QString("Scene rules") : QString("Node %1 · %2").arg(i+1).arg(caption(graph[i].op));
        out.append(Issue{Issue::Rule,label,text,warning,i});
    };
    QList<int> actions;
    for(int i=0;i<graph.size();++i)
        if(graph[i].type==Action) actions<<i;
    QJsonArray rows;
    if(validatedRows) rows=*validatedRows;
    else {
        QSet<int> used;
        for(int i=0;i<graph.size();++i) {
            const auto &n=graph[i];
            if(n.type==Trigger) continue;
            if(n.input<0 || n.input>=graph.size() || !accepts(graph[n.input].type,n.type))
                issue(i,"Connect the input on "+caption(n.op)+" to a compatible output.");
            else used.insert(n.input);
        }
        for(int i=0;i<graph.size();++i)
            if((graph[i].type==Condition || graph[i].type==Trigger) && !used.contains(i))
                issue(i,"Connect this output to an action or remove the unused node.");
        int bad=-1;
        auto error=compile(graph,scene.tiles ? GameKind::Tiles : scene.arena ? GameKind::Arena : GameKind::Room,rows,&bad);
        if(!error.isEmpty()) {
            if(out.isEmpty()) {
                if(error.startsWith("Rule ")) bad=actions.value(error.section(' ',1,1).toInt()-1,-1);
                issue(bad,error);
            }
            return out;
        }
    }
    for(int i=0;i<graph.size();++i) {
        const auto &n=graph[i];
        if((musicClip(n.op) || effectClip(n.op)) && !n.value.startsWith("arg.") && !audio_studio::audible(n.value))
            issue(i,"Silent track. Open Audio Studio and add a note.",true);
    }
    for(auto finding:inspectGraph(rows,scene)) issue(actions.value(finding.row-1,-1),finding.message,true);
    if(scene.tiles) {
        const auto check=scene.tiles->check(rows);
        const auto index=actions.value(check.rule,-1);
        if(!check.error.isEmpty()) issue(index,check.error);
        if(!check.warning.isEmpty()) issue(index,check.warning,true);
    }
    if(!validatedRows && !scene.tiles && !scene.arena) {
        const auto error=scene.checkTargets(rows);
        if(!error.isEmpty()) issue(-1,error);
    }
    return out;
}

static void checkLinks(const QJsonObject &graph,const QMap<QString,QStringList> &doors,
                       const QSet<QString> &rooms,QList<Issue> &out) {
    if(graph.isEmpty()) return;
    QHash<QString,QString> levels;
    QHash<QString,QStringList> edges;
    auto issue=[&](QString id,QString message,int port=-1,QStringList cycle={}) {
        auto n=graph[id].toObject();
        auto label=flow::name(n["kind"].toString())+" "+id;
        out.append(Issue{Issue::Flow,label,message,false,port,id,{},cycle});
    };
    for(const auto &problem:flow::problems(graph))
        issue(problem.node,problem.message,problem.port,problem.cycle);
    // Project checks add room and door reachability to the shared flow checks.
    for(auto it=graph.begin();it!=graph.end();++it) {
        const auto n=it.value().toObject();
        const auto id=it.key(),kind=n["kind"].toString(),room=n["scene"].toString();
        if(kind=="level") {
            if(!rooms.contains(room))issue(id,"Choose a project scene. Missing level "+room);
            levels[room]=id;
        }
        const auto ports=flow::outputs(n);
        for(int p=0;p<ports.size();++p) {
            const auto dest=flow::destination(n,p);
            if(graph.contains(dest) && dest!="start")edges[id]<<dest;
        }
    }
    for(auto it=levels.cbegin();it!=levels.cend();++it) {
        QStringList queue{it.key()};
        QSet<QString> seen;
        while(!queue.isEmpty()) {
            auto path=queue.takeLast();
            if(seen.contains(path)) continue;
            seen.insert(path);
            if(levels.contains(path) && path!=it.key()) edges[it.value()]<<levels[path];
            queue+=doors.value(path);
        }
    }
    QStringList pending{"start"};
    QSet<QString> reachable;
    while(!pending.isEmpty()) {
        const auto id=pending.takeLast();
        if(reachable.contains(id)) continue;
        reachable.insert(id);
        pending+=edges.value(id);
    }
    for(const auto &id:graph.keys()) if(!reachable.contains(id)) issue(id,"Unreachable. Connect a path from Game Start.");
}

QList<Issue> projectIssues(const QString &project,const QString &file,const Scene &scene,
                           Library assets,const QJsonObject *draft) {
    QList<Issue> out;
    QMap<QString,QStringList> doors;
    QJsonObject graph;
    if(draft) graph=*draft;
    else if(!project.isEmpty()) {
        QFile f(project);
        if(f.open(QIODevice::ReadOnly) && f.size()<=flow::manifestLimit) {
            const auto header=QJsonDocument::fromJson(f.readAll()).object();
            graph=flow::savedGraph(header);
            if (!graph.isEmpty() && header.contains("assetProject")) {
                const auto issue=project_assets::Store(QFileInfo(project).absoluteDir()).decodeFlow(graph);
                if (!issue.isEmpty()) out.append({Issue::General,"Project",issue});
            }
            if(header.isEmpty() || (header.contains("flow") && graph.isEmpty()))
                out.append({Issue::General,"Project","Invalid project or empty Game Flow. Check the project file."});
        } else out.append({Issue::General,"Project","Cannot read the project file or it exceeds 4 MiB."});
    }
    if(!project.isEmpty() && !project_assets::projectId(project).isEmpty()) {
        QFile manifest(project);
        if(manifest.open(QIODevice::ReadOnly) && manifest.size()<=flow::manifestLimit &&
           QJsonDocument::fromJson(manifest.readAll()).object().contains("sharedClips")) {
            project_assets::ClipUndo unused;
            QJsonObject report;
            const auto failure=project_assets::sharedAudio(project,{},report,unused);
            if(!failure.isEmpty())out.append({Issue::General,"Shared clips",failure});
            for(auto raw:report["issues"].toArray()) {
                const auto row=raw.toObject();
                const auto room=row["room"].toString();
                out.append({row.contains("index")?Issue::Rule:Issue::Room,room+" · Shared clips",
                    row["issue"].toString(),false,row["index"].toInt(-1),row["nodeId"].toString(),room});
            }
        }
    }
    auto paths=project.isEmpty() ? QStringList() : projectScenes(project);
    const auto here=project.isEmpty() ? QString("Current scene") : relativeProjectScene(project,file);
    if(!paths.contains(here)) paths.prepend(here);
    const QSet<QString> rooms(paths.cbegin(),paths.cend());
    QSet<QString> items;
    QList<Issue> requirements;
    for(const auto &path:paths) {
        Scene room;
        if(path==here) room=scene;
        else {
            auto error=readSceneFile(QFileInfo(project).dir().filePath(path),assets,room);
            if(!error.isEmpty()) {
                const auto asset=error.contains("references missing asset '")?error.section("'",1,1):QString();
                out.append({asset.isEmpty()?Issue::Room:Issue::Asset,path,error,false,-1,asset,path});
                continue;
            }
        }
        // A 3D lock can use a key made in a tile level or an adventure.
        for(auto spot:room.adventure.value("spots").toArray())
            for(auto rule:spot.toObject()["rules"].toArray()) {
                auto row=rule.toArray();
                for(auto token:row.at(2).toString().split(' ',Qt::SkipEmptyParts))
                    if(king::itemToken(token))items.insert(token);
                auto result=row.at(4).toObject()["result"].toString();
                if(king::itemToken(result))items.insert(result);
            }
        ruleItems(room.tiles?room.tiles->rules:room.rules,[&](const QString &item){items.insert(item);},true);
        if(room.tiles) {
            // The open scene is already checked against its live graph draft.
            if(path!=here) {
                const auto check=room.tiles->check(room.tiles->rules);
                if(!check.error.isEmpty()) out.append({Issue::Room,path,check.error,false,-1,{},path});
                if(!check.warning.isEmpty()) out.append({Issue::Room,path,check.warning,true,-1,{},path});
            }
            continue;
        }
        const auto start=playerStartError(room,assets);
        if(start.startsWith("Missing asset ")) {
            out.append({Issue::Asset,path,start+". Restore the asset or choose a replacement.",false,-1,start.mid(14),path});
        } else if(!start.isEmpty()) {
            const int index=start.startsWith("Player start overlaps object ") ? start.section(' ',4,4).toInt()-1 : -1;
            const auto locked=index>=0 && index<room.objects.size() && !room.objects[index].selectable();
            out.append({Issue::Spawn,path,start+(locked ? " Use Edit → Visibility to show or unlock it." : ""),false,index,{},path});
        }
        for(int i=0;i<room.objects.size();++i) {
            const auto &obj=room.objects[i];
            const auto &e=obj.event;
            auto place=path+QString(" · %1 #%2").arg(obj.asset).arg(i+1);
            if(!e.destination.isEmpty()) {
                doors[path]<<e.destination;
                if(project.isEmpty() || !rooms.contains(e.destination))
                    out.append({Issue::Prop,place,"Missing room "+e.destination+". Choose Go to scene again.",false,i,{},path});
            }
            if(!e.give.isEmpty()) items.insert(e.give);
            if(!e.required.isEmpty()) requirements.append({Issue::Prop,place,e.required,true,i,{},path});
        }
        if(path!=here && !room.rules.isEmpty()) {
            const auto kind=room.arena?GameKind::Arena:GameKind::Room;
            auto findings=graphIssues(logic::sceneGraph(room.nodeLayout,room.rules,kind),room);
            for(auto &finding:findings) {
                finding.location=path+" · "+finding.location;
                finding.path=path;
                out<<finding;
            }
        }
        PlayWorld single;
        single.rooms.insert(path,room);
        auto warning=largeRoomWarning(single,assets);
        if(!warning.isEmpty()) out.append({Issue::Budget,path,warning,true,-1,{},path});
    }
    for(auto issue:requirements) if(!items.contains(issue.message)) {
        issue.message="No project source found for “"+issue.message+"”. Check pickups and inventory.";
        out<<issue;
    }
    QList<Issue> links;
    checkLinks(graph,doors,rooms,links);
    return links+out;
}
}
