#pragma once
#include "rule_explorer.hpp"
#include <QInputDialog>

namespace studio_nodes {
// All operations go through the same draft, history and live-update path as
// ordinary nodes. This menu never owns a second copy of the scene.
class SubgraphMenu final : public QMenu {
    Canvas &canvas;
    RuleExplorer &explorer;
    Graph &graph;
    QString prompt(QString title,QString suggestion,QString previous={}) {
        bool ok=false;
        const auto before=encode(graph);
        auto fn=QInputDialog::getText(this,title,"Subgraph name",QLineEdit::Normal,suggestion,&ok).trimmed();
        if(!ok || fn==previous)return {};
        static const QRegularExpression valid(R"(\A[A-Za-z_][A-Za-z0-9_]{0,19}\z)");
        if(before!=encode(graph))canvas.report("The graph changed. Select the nodes again.");
        else if(!valid.match(fn).hasMatch())canvas.report("Use up to 20 letters, digits or underscores. Start with a letter or underscore.");
        else if(subgraphs::reserved(graph).contains(fn))canvas.report("This name is in use. Choose a different subgraph name.");
        else return fn;
        return {};
    }
    void create(bool extract) {
        const auto fn=prompt(extract?"Extract subgraph":"New subgraph",subgraphs::unique("mechanic",subgraphs::reserved(graph)));
        if(fn.isEmpty())return;
        if(!extract) {
            canvas.append(fromRules(QJsonArray{QJsonArray{"function:"+fn,"always","","chime",""}}));
            explorer.locate(subgraphs::entry(graph,fn),{},true);
            return;
        }
        const auto error=subgraphs::extractionIssue(graph,canvas.selected);
        if(!error.isEmpty()){canvas.report(error);return;}
        int call;
        auto next=subgraphs::extract(graph,canvas.selected,fn,call);
        canvas.checkpoint();
        graph=std::move(next);
        ++canvas.indexGeneration;
        canvas.selected={call};
        canvas.refresh();
        canvas.openDefinition(call);
    }
    void addCall(int source,QString fn) {
        const int row=subgraphs::entry(graph,fn);
        if(row<0)return;
        const auto signature=graph[row].value;
        QString arg=fn;
        if(signature.contains('|')) {
            QStringList defaults;
            for(auto param:signature.section('|',1,1).split(','))
                defaults<<(param.endsWith(":music")?"music@Loop@125@262.330.392":
                           param.endsWith(":fx")?"fx@Coin@80@784.1047":"0");
            arg+="|"+defaults.join(',')+"|local.result";
        }
        if(source<0) {
            canvas.append(fromRules(QJsonArray{QJsonArray{"start","always","","call",arg}}));
            explorer.locate(graph.size()-1);
        } else {
            canvas.checkpoint();
            const auto pos=canvas.freePosition(graph[source].pos+QPointF(222,0));
            const int i=graph.size();
            graph.append(Node{Action,"call",arg,pos,source});
            canvas.selected={i};
            canvas.refresh();
            canvas.frame();
        }
        if(signature.contains('|'))canvas.report("Choose Call arguments… to set inputs and a result counter.");
    }
    void detach(int i,QString fn) {
        QList<int> indices;
        for(int j=0;j<graph.size();++j)if(subgraphs::owner(graph,j)==fn)indices<<j;
        if(indices.isEmpty())return;
        auto part=subset(graph,indices);
        isolateValues(part);
        const auto fresh=subgraphs::unique(fn,subgraphs::reserved(graph));
        subgraphs::rename(part,fn,fresh);
        canvas.checkpoint();
        subgraphs::relink(graph[i],fn,fresh);
        const int base=graph.size();
        const auto offset=QPointF(0,bounds(graph).bottom()+74-bounds(part).top());
        for(auto n:part) {
            n.pos+=offset;
            n.group=0;n.name.clear();
            if(n.input>=0)n.input+=base;
            graph.append(n);
        }
        canvas.refresh();
        canvas.openDefinition(i);
    }
    void rebuild() {
        clear();
        canvas.finishEdit();
        const int i=canvas.current();
        const bool call=i>=0 && (graph[i].op=="call" || graph[i].op=="invoke");
        const auto fn=call ? subgraphs::name(graph[i]) : i>=0 ? subgraphs::owner(graph,i) : explorer.activeFunction();
        const int target=subgraphs::entry(graph,fn);
        const int source=i>=0 && graph[i].type<=Condition ? i : -1;
        QMap<QString,int> definitions;
        for(int n=0;n<graph.size();++n)if(graph[n].op=="function")
            if(!definitions.contains(subgraphs::name(graph[n])))definitions.insert(subgraphs::name(graph[n]),n);
        auto *fresh=addAction("New subgraph…",this,[this]{create(false);});
        fresh->setToolTip("Start a shared definition with a chime. Replace the action and add callers in this scene.");
        auto *split=addAction("Split branches",this,[this,i]{
            auto next=graph;
            QString yes,no;
            auto issue=subgraphs::splitBranches(next,i,yes,no);
            if(!issue.isEmpty()) {canvas.report(issue);return;}
            canvas.checkpoint();
            graph=std::move(next);
            canvas.refresh();
            canvas.report("Open "+yes+" or "+no+" to add steps to that branch.");
        });
        split->setEnabled(i>=0 && graph[i].type==Condition);
        split->setToolTip("Turn the Action and Else into separate editable sequences. Check the condition once.");
        if(call && graph[i].op=="call" && graph[i].value.contains('|')) {
            auto *route=addAction("Route result",this,[this,i] {
                auto next=graph;
                QString wrapper,success,denied;
                const auto problem=subgraphs::routeResult(next,i,canvas.catalog.kind,wrapper,success,denied);
                if(!problem.isEmpty()) {canvas.report(problem);return;}
                canvas.checkpoint();
                graph=std::move(next);
                canvas.refresh();
                canvas.openDefinition(i);
                canvas.report("Edit "+success+" for a nonzero result or "+denied+" for zero.");
            });
            route->setToolTip("Run this call once and branch to two editable subgraphs. Replace the Success and Denied messages.");
        }
        const auto issue=subgraphs::extractionIssue(graph,canvas.selected);
        auto *extract=addAction("Extract subgraph…",this,[this]{create(true);});
        extract->setEnabled(issue.isEmpty());
        extract->setToolTip(issue.isEmpty()?"Replace selected actions with a call. Keep their order and original trigger.":issue);
        if(!definitions.isEmpty()) {
            auto *open=addMenu("Open subgraph");
            auto *remove=addMenu("Remove Subgraph…");
            open->menuAction()->setToolTip("Edit every rule belonging to a shared function in this scene.");
            auto *use=addMenu(source<0?"Call on Game starts":"Add call");
            use->menuAction()->setToolTip(source<0?"Add a new Game starts rule. Select a trigger or condition to call from it instead.":
                "Connect a shared function to the selected trigger or condition.");
            const auto blocked=subgraphs::recursiveTargets(graph,source);
            for(auto it=definitions.cbegin();it!=definitions.cend();++it) {
                const auto key=it.key();
                const int dest=it.value();
                remove->addAction(key,this,[this,dest,key]{
                    if(subgraphs::entry(graph,key)==dest)canvas.removeSelection({dest},"subgraph");
                });
                open->addAction(key,this,[this,dest]{explorer.locate(dest,explorer.activeProp(),true);})
                    ->setToolTip("Edit "+graph[dest].value+" for every caller in this scene.");
                auto *insert=use->addAction(key,this,[this,source,key]{addCall(source,key);});
                insert->setEnabled(!blocked.contains(key));
                insert->setToolTip(insert->isEnabled()?"Run "+graph[dest].value+" and return to the calling rule.":
                    "Calling this function would create a loop.");
            }
        }
        if(target<0)return;
        addSection(fn);
        if(call)addAction("Open definition",this,[this,i]{canvas.openDefinition(i);})
            ->setToolTip("Follow this call into the shared subgraph. Alt+Left returns here.");
        auto *callers=addMenu("Find callers");
        callers->menuAction()->setToolTip("Jump to a direct call, a prop call or a state transition using "+fn+".");
        int number=0;
        for(int j=0;j<graph.size();++j) {
            const auto &n=graph[j];
            if(n.type==Action)++number;
            if(n.type<Action || !subgraphs::references(n).contains(fn))continue;
            const int root=subgraphs::root(graph,j);
            QString from="Disconnected";
            if(root>=0) {
                const auto &trigger=graph[root];
                from=caption(trigger.op);
                if(!trigger.value.isEmpty())from+=" · "+(propReference(trigger.op) && canvas.propName ?
                    canvas.propName(trigger.value) : trigger.value.section('|',0,0));
            }
            if(n.op=="invoke" && canvas.propName)from+=" → "+canvas.propName(n.value.section('|',0,0));
            callers->addAction(QString("#%1  ").arg(number)+from+(n.type==Else?" (Else)":""),this,
                [this,j]{explorer.locate(j);})->setToolTip("Focus this caller of "+fn+" in the graph.");
        }
        if(callers->isEmpty())callers->addAction("No callers yet")->setEnabled(false);
        addAction("Rename subgraph…",this,[this,fn]{
            auto next=prompt("Rename subgraph",fn,fn);
            if(next.isEmpty())return;
            canvas.checkpoint();subgraphs::rename(graph,fn,next);canvas.refresh();
        })->setToolTip("Update the definition and all calls, including state transitions, in this scene.");
        if(call)addAction("Detach copy",this,[this,i,fn]{detach(i,fn);})
            ->setToolTip("Give just this caller its own copy. Nested subgraphs and named state remain shared.");
    }
public:
    SubgraphMenu(Canvas &c,RuleExplorer &e,QWidget *parent) : QMenu("Subgraphs",parent),canvas(c),explorer(e),graph(c.graph) {
        setObjectName("Subgraphs");
        menuAction()->setToolTip("Create a reusable mechanic, open a definition, insert a call or find its callers.");
        connect(this,&QMenu::aboutToShow,this,&SubgraphMenu::rebuild);
    }
};
}
