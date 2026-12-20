#pragma once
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
    if(event.trigger.isEmpty()) {
        statusBar()->showMessage("Select a prop with a behavior first, then extend the selection.",6000);return;
    }
    QStringList names;
    for(int i:selection) if(i!=source) names<<list->item(i+1)->text();
    QMessageBox confirm(QMessageBox::Question,"Copy prop behavior",
        "Replace the behavior on "+QString::number(names.size())+" props with "+
        list->item(source+1)->text()+"? This creates one scene Undo step.",
        QMessageBox::Ok|QMessageBox::Cancel,this);
    confirm.setDetailedText(names.join('\n')+"\n"+QString::fromUtf8(QJsonDocument(event.json()).toJson()));
    confirm.setDefaultButton(QMessageBox::Cancel);
    if(confirm.exec()!=QMessageBox::Ok) return;
    auto draft=scene;
    for(int i:selection) if(i!=source) {
        auto &target=draft.objects[i].event;
        const auto id=target.id;
        target=event;
        if(!target.trigger.isEmpty())target.id=id.isEmpty()?QUuid::createUuid().toString(QUuid::WithoutBraces):id;
    }
    Scene checked;Library assets=library;QString issue;
    if(!deserialize(serialize(draft,library),assets,checked,issue)) {
        blocked("Copy behavior",issue);return;
    }
    if(stop->isEnabled()) stop->click();
    beforeEdit("copy prop behavior");
    scene=std::move(draft);refreshList(selection);edit(true);nodeEditor->reload();scanProblems();
}

void Editor::showBudget() {
    auto &d=*new ToolForm(this);d.setWindowTitle("Resource budget");d.resize(800,440);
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
