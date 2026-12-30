#pragma once
#include "studio_icons.hpp"
// Editor-owned views share the same selection, undo stack and project paths.
void Editor::dismissFailure() {
    retryCommand={};lastFailure.clear();externalFailure=false;retryButton->hide();
    statusBar()->clearMessage();scanProblems();
}

void Editor::setupProblems(QMenu *viewMenu) {
    setCorner(Qt::BottomLeftCorner,Qt::BottomDockWidgetArea);
    setCorner(Qt::BottomRightCorner,Qt::BottomDockWidgetArea);
    problems=new QDockWidget("Problems",this);
    problems->setObjectName("StudioProblems");
    auto *page=new QWidget;
    auto *layout=new QVBoxLayout(page);
    layout->setContentsMargins(6,5,6,6);
    auto *row=new QHBoxLayout;
    problemSummary=new QLabel;
    problemSummary->setTextFormat(Qt::PlainText);
    problemSummary->setWordWrap(true);
    problemSummary->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    row->addWidget(problemSummary,1);
    auto *check=new QPushButton("Check project");
    auto *go=new QPushButton("Show issue");
    retryButton=new QPushButton("Retry");
    retryButton->hide();
    dismissButton=new QPushButton("Dismiss last failure");
    dismissButton->hide();
    connect(dismissButton,&QPushButton::clicked,this,&Editor::dismissFailure);
    for(auto *b:{check,go,retryButton,dismissButton}) row->addWidget(b);
    layout->addLayout(row);
    problemList=new QTreeWidget;
    problemList->setRootIsDecorated(false);
    problemList->setWordWrap(true);
    problemList->setHeaderLabels({"Severity","Location","Reason and next step"});
    problemList->setMinimumSize(550,96);
    problemList->setColumnWidth(0,75);problemList->setColumnWidth(1,182);
    layout->addWidget(problemList);
    auto *detail=new QLabel;
    detail->setTextFormat(Qt::PlainText);
    detail->setWordWrap(true);
    detail->setTextInteractionFlags(Qt::TextSelectableByMouse);
    detail->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    layout->addWidget(detail);
    connect(problemList,&QTreeWidget::currentItemChanged,this,[detail,go](QTreeWidgetItem *item){
        go->setEnabled(item && item->data(0,Qt::UserRole).toBool());
        detail->setText(item?item->text(2):QString());
    });
    go->setEnabled(false);
    problems->setWidget(page);
    dock_groups::install(this,problems);
    addDockWidget(Qt::BottomDockWidgetArea,problems);
    problems->hide();
    viewMenu->addAction(problems->toggleViewAction());
    auto *show=viewMenu->addAction("Check project",this,[this] {
        problems->show();problems->raise();scanProblems();problemList->setFocus();
    });
    toolsForRibbon.check=show;
    show->setShortcut(QKeySequence("Ctrl+Shift+F7"));
    health=new QPushButton;
    health->setIcon(studio_icons::glyph(studio_icons::Mark::Issues));
    health->setObjectName("ProjectHealth");
    health->setToolTip("Show project problems and recovery status");
    budgetIndicator=new QPushButton(studio_icons::glyph(studio_icons::Mark::Gauge),"Budget");
    budgetIndicator->setObjectName("SceneBudget");
    budgetIndicator->setToolTip("Estimated scene startup memory against the PicoCalc reference. Open Resource budget for details.");
    statusBar()->addPermanentWidget(budgetIndicator);
    budgetDelay.setSingleShot(true);
    connect(&budgetDelay,&QTimer::timeout,this,[this]{
        if(scene.tiles) {
            budgetIndicator->setText(!scene.tiles->beatmap.isEmpty() ? rhythm::summary(*scene.tiles) : QString("%1 × %2 tiles").arg(scene.tiles->rows.value(0).size()).arg(scene.tiles->rows.size()));
        } else {
            qint64 peak=0;
            resourceBudget(scene,library,&peak);
            budgetIndicator->setText(QString("%1%2 / 176 KiB").arg(peak>=176*1024?"Over · ":"").arg(peak/1024.,0,'f',1));
        }
    });
    statusBar()->addPermanentWidget(health);
    connect(check,&QPushButton::clicked,this,&Editor::scanProblems);
    connect(retryButton,&QPushButton::clicked,this,[this] {
        auto run=retryCommand;
        retryCommand={};lastFailure.clear();externalFailure=false;retryButton->hide();
        if (run) run();
        scanProblems();
    });
    connect(problems,&QDockWidget::visibilityChanged,this,[this](bool on){if(on)scanProblems();});
    connect(problemList,&QTreeWidget::itemActivated,this,[this](QTreeWidgetItem *item,int) {
        const int i=problemList->indexOfTopLevelItem(item);
        if(i>=0 && i<issues.size()) locateIssue(issues.at(i));
    });
    itemShortcuts(problemList,[this](auto add,auto *item){
        if(item->data(0,Qt::UserRole).toBool())
            add("Go to source",[this,item]{problemList->itemActivated(item,0);});
        add("Copy details",[item]{QApplication::clipboard()->setText(item->text(1)+" · "+item->text(2));});
        if(item->data(0,Qt::UserRole+1).toBool())
            add(dismissButton->text(),[this]{dismissFailure();});
    });
    connect(go,&QPushButton::clicked,this,[this] {
        if(auto *item=problemList->currentItem()) problemList->itemActivated(item,0);
    });
    auto *mediaCheck=new QTimer(this);
    connect(mediaCheck,&QTimer::timeout,this,[this,gpu=QString(),audio=QString()]() mutable {
        const auto renderer=GpuRaster::instance().status(),sound=TrackPlayer::status();
        if(renderer!=gpu && GpuRaster::enabled() && renderer.contains("CPU ("))
            statusBar()->showMessage(renderer+" · Retry GPU in Options → 3D Renderer",10000);
        if(sound!=audio && sound.startsWith("Audio blocked"))statusBar()->showMessage(sound,10000);
        gpu=renderer;audio=sound;
    });
    mediaCheck->start(1000);
    reviewDelay.setSingleShot(true);
    reviewDelay.setInterval(650);
    connect(&reviewDelay,&QTimer::timeout,this,[this] {
        scanProblems();
    });
    auto changed=[this] {
        ++revision;
        refreshHealth();
        if(QSettings("PicoGameEngine","SceneStudio").value("checks/auto",true).toBool()) reviewDelay.start();
    };
    nodeEditor->graphChanged=changed;
    connect(&history,&QUndoStack::indexChanged,this,changed);
    refreshHealth();
}

void Editor::refreshHealth() {
    if(!health) return;
    budgetDelay.start(350);
    QString state;
    if(tileWorkspace ? tileWorkspace->liveState()!=nullptr : playView()->liveState()!=nullptr)
        state=(tileWorkspace ? tileWorkspace->paused() : playView()->isPaused()) ? "Paused" :
              (windowView ? "Playing in window" : "Playing");
    else if(recovered) state="Recovered";
    else if(nodeEditor->pending() || nodeEditor->designerPending()) state="Draft";
    else if(!history.isClean()) state="Unsaved";
    else state=file.isEmpty() ? "Untitled" : "Saved";
    if(nodeEditor->designerPending())state+=" · UI Designer draft";
    else if(nodeEditor->pending() && !state.contains("Draft"))state+=" · draft";
    if(recoveryRevision==revision && (!history.isClean() || nodeEditor->pending() || nodeEditor->designerPending() || recovered)) state+=" · recoverable";
    if(!lastFailure.isEmpty())state=retryLabel+" blocked";
    if(!retryCommand && lastFailure.isEmpty() && !history.isClean() && !nodeEditor->pending())health->setToolTip("Undo "+history.undoText()+" · View project problems and recovery status");
    else health->setToolTip(lastFailure.isEmpty()?"Show project problems and recovery status":lastFailure);
    if(syncRibbonHealth)syncRibbonHealth();
    health->setText(state+"  ·  Problems"+(issues.isEmpty()?QString():QString(" (%1)").arg(issues.size())));
}

void Editor::blocked(QString name,QString message,std::function<void()> retry) {
    if(!problems || message.isEmpty()) return;
    externalFailure=name=="Install" || name=="Copy behavior" || message.startsWith("Cannot write ");
    lastFailure=message;
    retryLabel=name;retryCommand=std::move(retry);
    retryButton->setText("Retry "+name);
    retryButton->setVisible(bool(retryCommand));
    statusBar()->showMessage(name+" blocked · "+message);
    problems->show();problems->raise();
    scanProblems();
    // Some packaging and runtime errors only exist at the moment of execution.
    if(lastFailure.isEmpty() && !message.isEmpty()) {
        lastFailure=message;externalFailure=true;
        scanProblems();
    }
}

void Editor::scanProblems() {
    using namespace studio_checks;
    reviewDelay.stop();
    const auto data=nodeEditor->draftData();
    const auto rows=scene.tiles ? scene.tiles->rules : scene.rules;
    const auto kind=scene.tiles?GameKind::Tiles:scene.arena?GameKind::Arena:GameKind::Room;
    const auto graph=data.contains("graph") ? logic::decode(data.value("graph").toArray(),true)
                                            : logic::sceneGraph(scene.nodeLayout,rows,kind);
    issues=graphIssues(graph,scene);
    issues+=projectIssues(project,file,scene,library,nodeEditor->flowEditor->draft());
    if(sceneChangedOnDisk())
        issues.append({Issue::General,"Current scene","File changed on disk. Use Save as… to keep both copies."});
    const bool failureRow=!lastFailure.isEmpty() && (externalFailure || (!nodeEditor->blockingIssue().isEmpty() && issues.isEmpty()));
    if(failureRow)
        issues.prepend({Issue::General,retryLabel,lastFailure});
    std::stable_sort(issues.begin(),issues.end(),[](const auto &a,const auto &b){return a.warning<b.warning;});
    const int previous=problemList->indexOfTopLevelItem(problemList->currentItem());
    problemList->clear();
    int errors=0;
    for(const auto &item:issues) {
        if(!item.warning) ++errors;
        auto *line=new QTreeWidgetItem(problemList,{item.warning?"Warning":"Error",item.location,item.message});
        line->setData(0,Qt::UserRole,item.kind!=Issue::General);
        line->setData(0,Qt::UserRole+1,failureRow && line==problemList->topLevelItem(0));
        line->setForeground(0,item.warning ? QColor("#edc36e") : QColor("#ff887c"));
        line->setToolTip(1,item.location);line->setToolTip(2,item.message);
    }
    if(!issues.isEmpty()) problemList->setCurrentItem(problemList->topLevelItem(qBound(0,previous,int(issues.size()-1))));
    const auto warnings=issues.size()-errors;
    QStringList counts;
    if(errors)counts << QString::number(errors) + (errors==1 ? " error" : " errors");
    if(warnings)counts << QString::number(warnings) + (warnings==1 ? " warning" : " warnings");
    QString summary=counts.join(" · ");
    if(!lastFailure.isEmpty()) {
        if(!externalFailure && !errors && nodeEditor->blockingIssue().isEmpty()) {
            statusBar()->clearMessage();
            summary+=" · Check complete. Retry "+retryLabel+" when ready.";
            lastFailure.clear();
        } else summary=retryLabel+" blocked · "+summary;
    }
    // A blocked build may have individual diagnostics but no failure row.
    dismissButton->setVisible(!failureRow && !lastFailure.isEmpty());
    problemSummary->setText(summary);problemSummary->setToolTip(summary+" "+lastFailure);
    if(issues.isEmpty())problemSummary->setText(retryCommand?"Ready to retry "+retryLabel:"Checks passed");
    if(issues.isEmpty() && !retryCommand) {
        auto *suggestion=new QTreeWidgetItem(problemList,{"Hint","Next step",
            project.isEmpty()?"Press F5 to test this scene or F8 to check compatibility.":"Press F5 for this room, F9 for the project opening or F8 for compatibility."});
        suggestion->setForeground(0,QColor("#80d3ad"));
        problemList->setCurrentItem(suggestion);
    }
    refreshHealth();
}

void Editor::locateIssue(studio_checks::Issue issue) {
    using namespace studio_checks;
    if(issue.kind==Issue::Asset) {
        openLibrary();assetBrowser->findAsset(issue.id);
        statusBar()->showMessage(issue.message,12000);return;
    }
    if(issue.kind==Issue::Rule && !issue.path.isEmpty() && !project.isEmpty()) {
        openRoom(issue.path);
        if(relativeProjectScene(project,file)!=issue.path)return;
    }
    if(issue.kind==Issue::Rule || issue.kind==Issue::Flow) {
        nodePanel->open();
        if(issue.kind==Issue::Rule) nodeEditor->locateNode(issue.index);
        else {
            nodeEditor->showFlow();
            nodeEditor->flowEditor->locate(issue.id,issue.index,issue.cycle);
        }
    } else {
        const auto room=issue.path;
        if(!project.isEmpty() && !room.isEmpty() && room!=relativeProjectScene(project,file)) {
            openRoom(room);
            if(room!=relativeProjectScene(project,file)) return;
        }
        if(!tileWorkspace && issue.index>=0 && issue.index<scene.objects.size()) {
            auto &o=scene.objects.at(issue.index);
            select(issue.kind==Issue::Spawn ? -1 : o.selectable() ? issue.index : -2);
            QSet<int> frame{issue.index};
            if(issue.kind==Issue::Spawn) frame.insert(-1);
            preview->frameItems(frame);layoutView->frameItems(frame);
            if(issue.kind==Issue::Prop && o.selectable()) openNodes();
            if(issue.kind==Issue::Spawn) {
                preview->markBlocker(issue.index);
                layoutView->markBlocker(issue.index);
            }
        }
        if(issue.kind==Issue::Budget) showBudget();
    }
    statusBar()->showMessage(issue.message,10000);
}

void Editor::recordBuild(const QString &target) {
    attempt=QDateTime::currentDateTime().toString("HH:mm:ss")+" · "+target+
        " · "+(project.isEmpty() ? QFileInfo(file).fileName() : QFileInfo(project).completeBaseName())+
        QString(" · revision %1").arg(revision);
}
