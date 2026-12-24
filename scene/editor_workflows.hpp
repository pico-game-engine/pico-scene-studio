#pragma once
#include "prefabs.hpp"
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QSettings>
#include <QUrl>

void Editor::openRoom(const QString &path) {
    if(project.isEmpty() || path.isEmpty()) return;
    const auto full=QFileInfo(project).dir().absoluteFilePath(path);
    if(relativeProjectScene(project,full)!=path || QFileInfo(full)==QFileInfo(file)) return;
    openScene(full,project);
    updateRooms();
}

void Editor::updateRooms() {
    if(!roomList) return;
    roomList->clear();
    if(project.isEmpty()) {
        auto *line=new QListWidgetItem("Open a project to switch rooms",roomList);
        line->setFlags(Qt::NoItemFlags);
        return;
    }
    const auto current=relativeProjectScene(project,file);
    for(const auto &room:projectScenes(project)) {
        auto *line=new QListWidgetItem(room,roomList);
        if(current==room) roomList->setCurrentItem(line);
    }
}

void Editor::updateFocus(bool on) {
    if(on) {
        if(!preview->isPlaying()) {
            focusGame->setChecked(false);
            statusBar()->showMessage("Start Play Scene in this window before focusing the game.",6000);
            return;
        }
        for(auto *panel:panels) if(panel->toggleAction()->isChecked()) {
            foldedPanels<<panel->toggleAction();panel->toggleAction()->setChecked(false);
        }
        for(auto *dock:findChildren<QDockWidget*>(QString(),Qt::FindDirectChildrenOnly))
            if(dock!=previewDock && !dock->isHidden()) {folded.insert(dock);dock->hide();}
        preview->setFocus();
    } else {
        for(auto *dock:folded) dock->show();
        for(auto *action:foldedPanels) action->setChecked(true);
        folded.clear();foldedPanels.clear();
    }
}

void Editor::batchProps() {
    if(!allFreeProps() || selection.size()<2 || tileWorkspace) {
        statusBar()->showMessage("Select two or more unlocked props in Scene Objects.",5000);return;
    }
    for(int i:selection) if(scene.objects[i].terrain) {
        statusBar()->showMessage("Deselect terrain before copying prop behavior.",5000);return;
    }
    if(!applyNodes()) return;
    if(selection.size()<2 || !allFreeProps())return;
    const auto source=selection.contains(selected) ? selected : *selection.begin();
    const auto event=scene.objects[source].event;
    if(!hasBehavior(scene,scene.objects[source])) {
        statusBar()->showMessage("Select a prop with a behavior first, then extend the selection.",6000);return;
    }
    QStringList names;
    for(int i:selection) if(i!=source) names<<list->item(i+1)->text();
    QJsonObject plan;
    const auto problem=copyBehavior(source,true,&plan);
    if(!problem.isEmpty()) {blocked("Copy behavior",problem);return;}
    QMessageBox confirm(QMessageBox::Question,"Copy prop behavior",
        "Replace the behavior on "+QString::number(names.size())+" props with "+
        list->item(source+1)->text()+"? "+behaviorSummary(plan),
        QMessageBox::Ok|QMessageBox::Cancel,this);
    confirm.setDetailedText(names.join('\n')+"\n"+event.trigger+" "+event.prompt+" "+event.message+"\n"+behaviorDetails(scene,plan));
    confirm.setDefaultButton(QMessageBox::Cancel);
    if(confirm.exec()!=QMessageBox::Ok) return;
    const auto issue=copyBehavior(source,false);
    if(!issue.isEmpty()) blocked("Copy behavior",issue);
}

QString Editor::copyBehavior(int source,bool preview,QJsonObject *plan) {
    const auto &o=scene.objects.at(source);
    auto targets=selection;
    targets.remove(source);
    QJsonArray layout;
    const auto rows=ownedRules(scene,{o.id},false,&layout);
    return pasteBehavior(targets,o.event,o.id,rows,preview,layout,plan);
}

QString Editor::pasteBehavior(const QSet<int> &targets,ObjectEvent event,QUuid source,const QJsonArray &rules,bool preview,const QJsonArray &layout,QJsonObject *plan) {
    if(nodeEditor->pending() || nodeEditor->designerPending()) return "Apply or discard pending node edits first.";
    auto draft=scene;
    const auto kind=scene.arena ? GameKind::Arena : GameKind::Room;
    QSet<QUuid> replaced;
    if(event.trigger.isEmpty() && !hasPhysicalRule(rules,source)) return "Choose an interaction, contact or collision behavior.";
    if(!rules.isEmpty()) {
        auto error=validateRules(rules,kind);
        if(!error.isEmpty())return error;
        Scene part;
        part.rules=rules;
        if(source.isNull() || rules!=ownedRules(part,{source},false))
            return "Choose a behavior owned by the source prop.";
    }
    for(int i:targets) {
        if(i<0 || i>=scene.objects.size() || !scene.objects[i].selectable() || scene.objects[i].terrain ||
           scene.objects[i].placement) return "Choose an unlocked prop.";
        const auto id=scene.objects[i].id;
        replaced.insert(id);
    }
    auto problem=prepareBehavior(draft,replaced,source,rules,layout,plan);
    if(!problem.isEmpty())return problem;
    for(int i:targets) {
        auto &target=draft.objects[i].event;
        const auto id=target.id;
        target=event;
        if(!target.trigger.isEmpty())target.id=id.isEmpty()?QUuid::createUuid().toString(QUuid::WithoutBraces):id;
    }
    Scene checked;Library assets=library;QString issue=draft.checkTargets();
    if(!issue.isEmpty() || !deserialize(serialize(draft,library),assets,checked,issue)) return issue;
    if(preview) return {};
    if(stop->isEnabled()) stop->click();
    beforeEdit("copy prop behavior");
    scene=std::move(draft);refreshList(selection);edit(true);nodeEditor->reload();scanProblems();
    return {};
}

void Editor::showBudget() {
    auto &d=*new ToolForm(this);d.setObjectName("budget");d.setWindowTitle("Resource budget");d.resize(800,440);
    auto &layout=*new QVBoxLayout(&d);
    auto *hint=new QLabel("Estimated startup memory by room. Expand a room for logic and largest assets. Double-click to open it.");
    hint->setWordWrap(true);layout.addWidget(hint);
    auto &tree=d.control<QTreeWidget>();tree.setHeaderLabels({"Room and costs","Peak"});tree.setColumnWidth(0,345);
    layout.addWidget(&tree);
    const auto current=project.isEmpty()?QString():relativeProjectScene(project,file);
    auto paths=project.isEmpty()?QStringList{}:projectScenes(project);
    if(!paths.contains(current)) paths.prepend(current);
    for(const auto &path:paths) {
        Scene room;Library assets=library;QString error;
        if(path==current) room=scene;
        else error=readSceneFile(QFileInfo(project).dir().filePath(path),assets,room);
        qint64 peak=0;
        auto *row=new QTreeWidgetItem(&tree,{path.isEmpty()?"Current scene":path});
        row->setData(0,Qt::UserRole,path);
        if(!error.isEmpty() || room.tiles) new QTreeWidgetItem(row,{error.isEmpty()?"Use Check Game Compatibility for tile maps.":error});
        else {
            const auto report=resourceBudget(room,assets,&peak);
            row->setText(1,QString::number(peak/1024.,'f',1)+" KiB");
            for(const auto &line:report) new QTreeWidgetItem(row,{line.trimmed()});
        }
        row->setExpanded(path==current);
    }
    connect(&tree,&QTreeWidget::itemActivated,&d,[&](QTreeWidgetItem *row,int) {
        const auto path=(row->parent()?row->parent():row)->data(0,Qt::UserRole).toString();
        d.accept();openRoom(path);
    });
    d.present();
}
