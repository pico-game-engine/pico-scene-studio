#pragma once
#include <QScrollBar>
#include "mcp.hpp"
#include "project_route.hpp"

QString Editor::playRoute(const QString &operation,const QString &name,bool preview,const QString &root) {
    if(!tileWorkspace || !scene.tiles || !scene.tiles->beatmap.isEmpty() || projectPlayer)
        return "Open a tile scene without a beatmap.";
    if(debugger.paused)return "Resume the breakpoint first.";
    const bool starting=operation=="record" || operation=="compare" || operation=="replay";
    if(starting) {
        if(nodeEditor->pending() || nodeEditor->codePending() || nodeEditor->cuts->pending())
            return "Apply or cancel pending node edits first.";
        if(debugger.breakpoint || debugger.step)return "Clear the breakpoint before running a route.";
    }
    QString path;
    if(operation=="save" || operation=="load") {
        if(file.isEmpty() || !QFileInfo(file).isFile())return "Save the scene first.";
        static const QRegularExpression safeName("^[A-Za-z0-9_-][A-Za-z0-9_ -]{0,47}$");
        if(!safeName.match(name).hasMatch())return "Use 1–48 letters, digits, spaces, underscores or dashes.";
        const auto folder=QFileInfo(file).absolutePath();
        path=studio_mcp::path(root.isEmpty()?folder:root,QDir(folder).filePath(name+".route.json"));
        if(path.isEmpty())return "Choose a route beside this scene inside the workspace.";
    } else if(!name.isEmpty())return "Only Save and Load take a route name.";
    const auto issue=tileWorkspace->routeCommand(operation,QFileInfo(file).fileName(),revision,path,preview);
    if(starting && issue.isEmpty() && !preview)audio->stop();
    return issue;
}

void Editor::setupDebug(QWidget *inspector,QVBoxLayout *layout) {
    inspector->resize(520,645);
    // Keep the existing counter watches and history available beside the route.
    auto *routes=new QWidget(inspector);
    routes->setObjectName("TileRoutes");
    auto *box=new QVBoxLayout(routes);
    box->setContentsMargins(0,0,0,0);
    auto *transport=new QHBoxLayout;
    auto *files=new QHBoxLayout;
    auto *routeName=new QLineEdit;
    routeName->setObjectName("RouteName");
    routeName->setAccessibleName("Route name");
    routeName->setPlaceholderText("Route name");
    routeName->setToolTip("Save beside this scene as name.route.json. Use a new name for each route.");
    files->addWidget(routeName,1);
    auto *summary=new QLabel;
    summary->setObjectName("RouteSummary");
    summary->setTextFormat(Qt::PlainText);
    summary->setWordWrap(true);
    auto *feedback=new QLabel;
    feedback->setTextFormat(Qt::PlainText);
    feedback->setWordWrap(true);
    feedback->hide();
    auto add=[=,this](QHBoxLayout *row,QString op,QString title,QString tip) {
        auto *button=new QToolButton;
        button->setText(title);
        button->setObjectName("Route_"+op);
        button->setAccessibleName(title+" route");
        button->setToolTip(tip);
        button->setFocusPolicy(Qt::StrongFocus);
        row->addWidget(button);
        connect(button,&QToolButton::clicked,routes,[=,this] {
            const QString name=(op=="save" || op=="load")?routeName->text().trimmed():QString();
            auto message=playRoute(op,name,false);
            if(message.isEmpty() && op=="save")message="Saved "+name+".route.json";
            feedback->setText(message);
            feedback->setVisible(!message.isEmpty());
        });
        return button;
    };
    auto *record=add(transport,"record","Record","Start a clean level and record up to 30 seconds. Stop ends the recording.");
    auto *stopRoute=add(transport,"stop","Stop","Stop this run and return to the tile map.");
    auto *replay=add(transport,"replay","Replay","Run the stored inputs from the same start and compare every tick.");
    auto *compare=add(transport,"compare","Compare","Play a second take yourself. The original route stays unchanged.");
    auto *clear=add(transport,"clear","Clear","Remove the route from memory. Saved files remain on disk.");
    auto *restore=add(transport,"restore","Restore","Undo Clear before loading or recording another route.");
    auto *save=add(files,"save","Save","Write a new route file beside the saved scene.");
    auto *load=add(files,"load","Load","Read a route that belongs to this scene and input map.");
    transport->addStretch();
    auto *take=new QWidget;
    auto *takeBox=new QVBoxLayout(take);
    takeBox->setContentsMargins(0,0,0,0);
    takeBox->addLayout(transport);
    takeBox->addLayout(files);
    takeBox->addWidget(summary);
    takeBox->addWidget(feedback);
    box->addWidget(take);
    auto *trail=project_route::panel(routes,[this](const QJsonObject &args,QJsonObject &result,project_route::Completed finished)->QString {
        if(args.contains("operation")) {
            const auto recording=tileWorkspace?tileWorkspace->routeStatus(true).value("recording").toObject():QJsonObject();
            return project_route::document(project,{},recording,args,result);
        }
        if(project.isEmpty() || stop->isEnabled() || projectPlayer || !scene.tiles)
            return "Stop Play and open a tile project first.";
        if(nodeEditor->pending() || nodeEditor->codePending() || nodeEditor->cuts->pending())
            return "Apply or cancel pending node edits first.";
        auto assets=library;
        PlayWorld world;
        auto issue=flow::load(project,file,scene,assets,world,nodeEditor->flowEditor->draft());
        if(!issue.isEmpty())return issue;
        const auto game=buildGame(world,assets,issue);
        if(!issue.isEmpty())return issue;
        const auto app=projectInfo(project)["appId"].toString();
        if(!GamePackage::validAppId(app))return "Invalid app ID. Check Project Settings.";
        result=game.details(app);
        if(!world.target.automatic && world.target.display.id!=3)return "Select a PicoCalc target first.";
        if(args["target"]=="device" && (qApp->arguments().contains("--mcp") || qApp->arguments().contains("--mcp-ui")))
            return "Device access is disabled.";
        return project_route::run(this,world,assets,game,app,args,result,finished);
    });
    auto *toggle=trail->findChild<QToolButton *>("Trail_Projectroute");
    connect(toggle,&QToolButton::toggled,take,&QWidget::setHidden);
    box->addWidget(trail);
    layout->insertWidget(0,routes);
    routes->hide();
    auto refreshRoute=[=,this] {
        const bool available=tileWorkspace && scene.tiles && scene.tiles->beatmap.isEmpty();
        routes->setVisible(available);
        if(!available)return;
        if(routes->property("scene").toString()!=file) {
            routes->setProperty("scene",file);
            feedback->hide();
            routeName->clear();
        }
        const auto status=tileWorkspace->routeStatus();
        const int time=status["elapsedMs"].toInt(),length=status["durationMs"].toInt();
        const bool active=tileWorkspace->routeActive(),idle=!stop->isEnabled();
        record->setVisible(!active);
        stopRoute->setVisible(active);
        record->setEnabled(idle && !length);
        replay->setEnabled(idle && length);
        compare->setEnabled(idle && length);
        clear->setVisible(!status["canRestore"].toBool());
        restore->setVisible(status["canRestore"].toBool());
        restore->setEnabled(idle);
        clear->setEnabled(idle && length);
        save->setEnabled(idle && length);
        load->setEnabled(idle && !length);
        routeName->setEnabled(idle);
        if(!idle || project.isEmpty())toggle->setChecked(false);
        trail->setEnabled(idle && !project.isEmpty());
        auto label=active?status["mode"].toString():status["result"].toString();
        if(label=="record")label="Recording";
        if(label=="compare")label="Comparing";
        if(label=="replay")label="Replaying";
        if(active && tileWorkspace->paused())label+=" paused";
        QString line=label.isEmpty()?"Tile route · 20 ms steps":QString("%1 · %2 ms").arg(label).arg(active?time:length);
        if(active && length && status["mode"]!="record")line+=QString(" of %1 ms").arg(length);
        const auto diff=status["difference"].toObject();
        if(!diff.isEmpty()) {
            line+=QString(" · %1 differs at %2 ms").arg(diff["field"].toString()).arg(diff["timeMs"].toInt());
            if(diff["field"]=="input") {
                auto describe=[](const QJsonArray &events) {
                    if(events.isEmpty())return QString("no input");
                    const auto edge=events.first().toObject();
                    return edge["key"].toString()+(edge["down"].toBool()?" down":" up");
                };
                line+="\nExpected "+describe(diff["expected"].toArray())+", got "+describe(diff["actual"].toArray());
            }
        }
        summary->setText(line);
        summary->setToolTip(diff.isEmpty()?"Record a route, replay it or compare a second take.":
                            QString::fromUtf8(QJsonDocument(diff).toJson(QJsonDocument::Indented)).left(1000));
    };
    connect(playInspector->toggleAction(),&QAction::toggled,inspector,[=,this](bool on) {
        if(on)refreshRoute();
        else if(tileWorkspace && tileWorkspace->routeActive() && !tileWorkspace->paused())
            tileWorkspace->togglePlay();
    });

    auto *media=new QLabel;media->setWordWrap(true);media->setTextFormat(Qt::PlainText);layout->addWidget(media);
    auto *watches=new QLineEdit;
    watches->setPlaceholderText("Pin counters by name, separated by commas");
    watches->setText(QSettings("PicoGameEngine","SceneStudio").value("play/watches").toString());
    auto *values=new QLabel;values->setWordWrap(true);values->setTextFormat(Qt::PlainText);
    auto *log=new QPlainTextEdit;log->setReadOnly(true);log->setMaximumBlockCount(120);
    log->setPlaceholderText("Execution history · newest first");
    log->setObjectName("ExecutionHistory");
    layout->addWidget(watches);layout->addWidget(values);layout->addWidget(log,1);
    connect(watches,&QLineEdit::editingFinished,inspector,[watches] {
        QSettings("PicoGameEngine","SceneStudio").setValue("play/watches",watches->text());
    });
    auto *poll=new QTimer(inspector);
    connect(poll,&QTimer::timeout,inspector,[this,watches,values,log,inspector,media,refreshRoute] {
        if(!inspector->isVisible())return;
        refreshRoute();
        media->setText(GpuRaster::instance().status()+"\n"+TrackPlayer::status());
        auto *state=tileWorkspace?tileWorkspace->liveState():playView()->liveState();
        if(!state) { values->setText("Stopped · previous execution history retained");return; }
        QStringList pinned;
        for(auto name:watches->text().split(',',Qt::SkipEmptyParts)) {
            name=name.trimmed();
            pinned<<name+" = "+(state->counters.contains(name)?QString::number(state->counters[name]):"unset");
        }
        values->setText(pinned.isEmpty()?"Execution history · newest first":pinned.join("   ·   "));
        const auto text=state->executionLog.join('\n');
        if(text!=log->toPlainText() && !log->textCursor().hasSelection()) {
            auto pos=log->verticalScrollBar()->value();log->setPlainText(text);log->verticalScrollBar()->setValue(pos);
        }
    });
    poll->start(200);
}
