// Included beside Player and Screen so the debugger uses the same interpreter,
// sprite renderer and layout as Play Room. The graphics scope lasts one paint.
struct DebugScope {
    QScopedValueRollback<Project*> script;
    QScopedValueRollback<Graphics*> images;
    explicit DebugScope(Project &p):script(current,&p),images(graphics,&p.art){}
};

const QStringList debugKeys{"up","down","right","left","enter","esc","i","h","","","idle","m","tick"};

class DebugView final : public Screen {
public:
    Project &project;
    Obj frame;
    bool overlay=true;
    std::function<void(QString)> input;
    explicit DebugView(Project &p):Screen(nullptr),project(p) {
        setMinimumSize(80,80);
        setObjectName("AdventureDebugView");
        setAccessibleName("Debug room");
        setFocusPolicy(Qt::StrongFocus);
        setToolTip("Click to focus. Arrows move, Enter interacts, I opens inventory, Esc goes back.");
    }
    void showFrame(const Obj &value) {
        DebugScope scope(project);
        frame=value;
        if(value.contains("letters"))loadLetters(value["letters"].toArray(),value["pitch"].toInt());
        display(value["view"].toArray(),value["motion"].toObject());
    }
    void keyPressEvent(QKeyEvent *key) override {
        const QList<int> keys{Qt::Key_Up,Qt::Key_Down,Qt::Key_Right,Qt::Key_Left,Qt::Key_Return,
            Qt::Key_Escape,Qt::Key_I,Qt::Key_H,0,0,0,Qt::Key_M};
        int code=key->key()==Qt::Key_Enter?4:keys.indexOf(key->key());
        if(code<0 || key->modifiers().testFlag(Qt::ControlModifier))return Screen::keyPressEvent(key);
        if(!key->isAutoRepeat() || code<4)input(debugKeys[code]);
    }
    void keyReleaseEvent(QKeyEvent *key) override {
        if(!key->isAutoRepeat() && key->key()>=Qt::Key_Left && key->key()<=Qt::Key_Down)input("idle");
    }
    void paintEvent(QPaintEvent *event) override {
        DebugScope scope(project);
        Screen::paintEvent(event);
        if(!overlay || frame.isEmpty())return;
        QPainter p(this);
        int side=qMin(width(),height());
        p.translate((width()-side)/2,(height()-side)/2);
        p.scale(side/320.,side/320.);
        p.setClipRect(0,0,320,240);
        p.setPen(QPen(QColor("#62efc6"),0));
        p.setBrush(QColor(48,212,159,47));
        for(auto raw:frame["areas"].toArray()) {
            auto a=raw.toArray();
            p.drawRect(QRect(QPoint(a.at(0).toInt(),a.at(1).toInt()),QPoint(a.at(2).toInt(),a.at(3).toInt())));
        }
        auto v=frame["view"].toArray();
        for(auto raw:frame["ranges"].toArray()) {
            auto spot=raw.toObject();
            if(spot["hidden"].toBool())continue;
            const bool active=spot["active"].toBool();
            auto color=active?QColor("#ffce57"):QColor("#98ceff");
            p.setPen(QPen(color,active?2:1));
            const int x=spot["x"].toInt(),y=180-7*(spot["spot"].toInt()%3);
            p.drawLine(spot["left"].toInt(),y,spot["right"].toInt(),y);
            p.drawLine(x,y-3,x,y+3);
            if(active) {
                QFont f=font(); f.setPixelSize(11);p.setFont(f);
                auto text=p.fontMetrics().elidedText(spot["name"].toString(),Qt::ElideRight,180);
                int w=p.fontMetrics().horizontalAdvance(text)+10;
                QRect box(qBound(0,x-w/2,320-w),144,w,17);
                p.fillRect(box,QColor("#142027"));p.drawText(box,Qt::AlignCenter,text);
            }
        }
        p.setBrush(Qt::black);p.setPen(QPen(Qt::white,1));
        p.drawEllipse(QPoint(v.at(1).toInt(),v.at(2).toInt()),3,3);
    }
};

class DebugPane final : public Debugger {
    QString manifest;
    const Obj &room;
    Obj original,frame;
    Array rows;
    QPointer<QStackedWidget> stage;
    QPointer<DebugView> view;
    std::unique_ptr<Project> project;
    std::unique_ptr<Player> player;
    QComboBox *entry=new QComboBox,*stopAt=new QComboBox;
    QToolButton *seed=new QToolButton;
    QCheckBox *overlay=new QCheckBox("Walk area and ranges");
    QLabel *status=new QLabel;
    QPlainTextEdit *state=new QPlainTextEdit;
    QListWidget *history=new QListWidget;
    Array previousEvents;
    QPushButton *resume,*step,*stop,*jump;
    QStringList allowed,chosen;
    QTimer clock;
    bool manual=false;
    Obj shown;
    int last=-1,shownBreak=-1;

    void message(QString text) {
        status->setText(text);status->setToolTip(text);
    }
    void selection() {
        seed->setText(chosen.isEmpty()?"Test state…":QString("Test state (%1)").arg(chosen.size()));
        seed->setToolTip("Initial flags and inventory for the next run. "+chosen.join(", "));
    }
    QString describe(Obj event) const {
        int i=event["index"].toInt(-1);
        auto node=rows.at(i).toObject();
        auto title=i<0 ? QString("Room %1 · Action %2").arg(event["room"].toInt()).arg(event["rule"].toInt()+1)
            : QString("#%1 %2").arg(i+1).arg(node["title"].toString());
        if(event.contains("blocked"))return title+" · "+event["blocked"].toString();
        if(event.contains("passed"))return title+" · "+event["name"].toString()+
            (event["actual"].toBool()?" is on":" is off")+(event["passed"].toBool()?" · PASS":" · FAIL");
        return title+" · "+node["display"].toString().left(55);
    }
    void updateTrace() {
        auto recent=frame.value("events").toArray();
        const auto event=recent.at(recent.size()-1).toObject();
        last=event["index"].toInt(-1);
        const int bp=stopAt->currentIndex()-1;
        if(trace && (event!=shown || bp!=shownBreak))trace(last,bp,event.isEmpty()?QString():describe(event));
        shown=event;shownBreak=bp;
        jump->setEnabled(last>=0);
    }
    void report() {
        const bool paused=frame.value("paused").toBool();
        const bool done=frame.value("completed").toBool();
        resume->setEnabled(active() && !done);
        resume->setText(paused || manual?"Resume":"Pause");
        step->setEnabled(active() && !done);
        stop->setEnabled(active());
        updateTrace();
        if(!active())return;
        auto vars=frame["variables"].toObject();
        auto list=[](QJsonValue v) {
            auto text=v.toArray().toVariantList();
            QStringList result;
            for(auto name:text)result<<name.toString();
            return result.isEmpty()?QString("—"):result.join(", ");
        };
        QStringList lines;
        lines<<QString("Room %1   X %2   Y %3   Tick %4").arg(frame["room"].toInt())
                    .arg(vars["x"].toInt()).arg(vars["y"].toInt()).arg(vars["tick"].toInt())
             <<"Flags   "+list(frame["flags"])<<"Inventory   "+list(frame["items"]);
        if(!vars["pending"].toArray().isEmpty())lines<<"Pending   "+list(vars["pending"]);
        for(auto raw:frame["actors"].toArray()) {
            auto a=raw.toObject();
            lines<<QString("%1   %2 · pose %3").arg(a["name"].toString(),
                       a["hidden"].toBool()?"hidden":a["state"].toString()).arg(a["pose"].toInt());
        }
        auto v=frame["view"].toArray();
        if(v.at(8).toBool())lines<<v.at(4).toString()+" · "+v.at(5).toString();
        if(!state->textCursor().hasSelection()) {
            int scroll=state->verticalScrollBar()->value();
            state->setPlainText(lines.join('\n'));state->verticalScrollBar()->setValue(scroll);
        }
        auto events=frame["events"].toArray();
        if(events!=previousEvents) {
            history->clear();
            previousEvents=events;
            for(int i=events.size()-1;i>=0;--i) {
                auto event=events[i].toObject();
                auto *item=new QListWidgetItem(describe(event),history);
                item->setData(Qt::UserRole,event["index"].toInt(-1));
                item->setToolTip(item->text());
                if(event["passed"]==false || event.contains("blocked"))item->setForeground(QColor("#ff966e"));
            }
            history->scrollToTop();
        }
        message((done?QString("Level complete"):paused?QString("At breakpoint"):manual?QString("Paused"):QString("Running"))+
            (events.isEmpty()?" · Arrows and Enter":" · "+describe(events.last().toObject())));
    }
    void release() {
        clock.stop();
        if(stage)stage->setCurrentIndex(0);
        delete view.data();
        player.reset();project.reset();frame={};manual=false;
        report();
    }
    void showEvent(QShowEvent *e) override {
        Debugger::showEvent(e);
        if(active() && stage) {
            stage->setCurrentWidget(view);view->setFocus();
        }
    }
    void hideEvent(QHideEvent *e) override {
        if(stage)stage->setCurrentIndex(0);
        Debugger::hideEvent(e);
    }
    Obj result() const {
        auto out=frame;
        if(!active())out["events"]=Array{};
        out["hidden"]=active() && (!isVisible() || !view->isVisible());
        out["active"]=active();
        out["breakpoint"]=stopAt->currentIndex()-1;
        out["overlay"]=overlay->isChecked();
        out["paused"]=manual || frame["paused"].toBool();
        out["suspended"]=frame["paused"].toBool();
        out["roomId"]=room["id"];
        out["choices"]=Array::fromStringList(allowed);
        out["seed"]=Array::fromStringList(chosen);
        return out;
    }
    void run(Obj args) {
        auto output=command(args);
        if(output.contains("error")) {
            if(!isVisible() && reveal)reveal();
            message(output["error"].toString());
        }
    }
public:
    ~DebugPane() override { delete view.data(); }
    bool active() const override {return player!=nullptr;}
    QWidget *screen() const override {return view;}
    void start(int index) override {
        run({{"action","start"},{"index",index},{"seed",Array::fromStringList(chosen)}});
    }
    void refreshRoom() override {
        if(original==room)return;
        const bool changed=active();
        if(changed)release();
        original=room;
        QString issue;
        auto rooms=roomList(manifest,issue);
        rows=graph(room,rooms)["nodes"].toArray();
        entry->clear();stopAt->clear();
        entry->addItem("Room entrance");stopAt->addItem("Breakpoint off");
        allowed=projectItems(room,rooms);
        if(rooms.at(0).toObject()["illustrated"].toBool())allowed+=flagNames();
        for(auto raw:rows) {
            auto node=raw.toObject();
            auto text=QString("#%1 · %2 · %3 · %4").arg(node["index"].toInt()+1)
                .arg(node["name"].toString(),node["title"].toString(),node["display"].toString().left(44));
            entry->addItem(text);stopAt->addItem(text);
            if(node["value"].toString().startsWith("flag_") &&
                (node["field"]==1 || node["field"]==2))allowed<<node["value"].toString();
        }
        allowed.removeDuplicates();allowed.sort();
        allowed.removeIf([](const QString &s){return s=="end" || !s.contains(QRegularExpression("^[A-Za-z_][A-Za-z0-9_]*$"));});
        chosen.removeIf([this](auto s){return !allowed.contains(s);});
        selection();report();
        state->clear();history->clear();previousEvents={};
        message(!issue.isEmpty()?issue:changed?"Room changed. Start again to test the edit.":
            "Start this room or test a node. Saves are disabled.");
    }
    Obj command(const Obj &request) override {
        refreshRoom();
        const auto action=request["action"].toString("inspect");
        const auto preview=request["preview"].toBool();
        int bp=request.value("breakpoint").toInt(stopAt->currentIndex()-1);
        if(request.contains("breakpoint") && request["breakpoint"].toInt(-2)<-1) return error("Invalid breakpoint.");
        if(bp>=rows.size())return error("Choose a breakpoint from graph.list or -1.");
        if(request.contains("breakpoint") && action!="start" && action!="configure")
            return error("Use configure or start to change a breakpoint.");
        if(action=="inspect")return result();
        if(action=="configure") {
            if(request.contains("overlay") && !request["overlay"].isBool())return error("Choose true or false for overlay.");
            if(!preview) {
                stopAt->setCurrentIndex(bp+1);
                if(request.contains("overlay"))overlay->setChecked(request["overlay"].toBool());
                updateTrace();
            }
            return result();
        }
        Obj packet{{"action",action},{"breakpoint",bp}};
        if(action=="start") {
            const int index=request.contains("index")?request["index"].toInt(-2):-1;
            if(index< -1 || index>=rows.size())return error("Choose an interaction node from graph.list or -1 for the entrance.");
            if(request.contains("seed") && !request["seed"].isArray())return error("Test state is an array of names.");
            QStringList test;
            for(auto v:request["seed"].toArray()) {
                auto name=v.toString();
                if(!allowed.contains(name) || test.contains(name))return error("Choose distinct flags and items from choices.");
                test.append(name);
            }
            auto data=std::make_unique<Project>();
            auto issue=data->load(manifest,room);
            if(!issue.isEmpty())return error(issue);
            if(preview)return {{"valid",true},{"index",index},{"seed",request["seed"].toArray()}};
            auto story=data->script.materialize();
            story["nodes"]=rows;story["debugRoom"]=room["id"];story["seed"]=request["seed"].toArray();
            if(index>=0)packet["node"]=rows.at(index);
            release();
            entry->setCurrentIndex(index+1);
            stopAt->setCurrentIndex(bp+1);
            chosen=test;selection();
            previousEvents={};history->clear();state->clear();
            project=std::move(data);
            player=std::make_unique<Player>();
            player->start(story,{},false,true);
            view=new DebugView(*project);
            stage->addWidget(view);
            view->overlay=overlay->isChecked();
            view->input=[this](QString key){
                if(!manual && !frame["paused"].toBool() && !frame["completed"].toBool())
                    run({{"action","input"},{"key",key}});
            };
        } else if(action=="stop") {
            if(!preview) {release();message("Stopped · previous history retained");}
            return result();
        } else {
            if(!active() || frame["completed"].toBool())return error("Start Debug Scene first.");
            bool paused=frame["paused"].toBool();
            if(action=="pause" || (action=="resume" && !paused)) {
                if(!preview) {manual=action=="pause";report();if(!manual)view->setFocus();}
                return result();
            }
            if(action=="input") {
                auto name=request["key"].toString().toLower();
                if(name=="return")name="enter";
                int code=debugKeys.indexOf(name);
                if(code<0 || name.isEmpty())return error("Choose arrows, Enter, Esc, I, M, H, idle or tick.");
                if(paused || manual)return error("Step or resume the paused session.");
                packet["button"]=code;
            } else if(action=="step") {
                if(!paused)packet["button"]=frame["motion"].toObject()["busy"].toBool()?12:4;
            } else if(action!="resume")return error("Choose inspect, configure, start, input, pause, step, resume or stop.");
            if(preview)return result();
            manual=action=="step";
        }
        auto reply=player->request(QJsonDocument(packet).toJson(QJsonDocument::Compact));
        if(reply.contains("error")) {release();return reply;}
        view->showFrame(reply);
        reply.remove("letters");
        frame=reply;
        report();
        if(action=="start") {
            if(reveal)reveal();
            stage->setCurrentWidget(view);
            clock.start(120);
        }
        if(frame["paused"].toBool() && last>=0 && locate)locate(last);
        if(action!="input")view->setFocus();
        return result();
    }

    DebugPane(const QString &file,const Obj &activeRoom,QStackedWidget *host)
        :manifest(file),room(activeRoom),stage(host) {
        setObjectName("AdventureDebugger");
        auto layout=new QVBoxLayout(this);
        layout->setContentsMargins(5,5,5,5);layout->setSpacing(4);
        for(auto box:{entry,stopAt}) {
            box->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Fixed);
            box->setMinimumContentsLength(8);
            box->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        }
        auto line=[layout]{
            auto row=new QHBoxLayout;row->setSpacing(4);layout->addLayout(row);return row;
        };
        auto from=line();from->addWidget(new QLabel("Start at"));from->addWidget(entry,1);
        entry->setAccessibleName("Start at");entry->setObjectName("DebugStartNode");
        auto startButton=new QPushButton("Start");
        from->addWidget(startButton);
        connect(startButton,&QPushButton::clicked,this,[this]{start(entry->currentIndex()-1);});
        auto bp=line();bp->addWidget(new QLabel("Break at"));bp->addWidget(stopAt,1);
        stopAt->setAccessibleName("Break at");stopAt->setObjectName("DebugBreakNode");
        connect(stopAt,&QComboBox::activated,this,[this]{updateTrace();});
        auto settings=line();
        auto menu=new QMenu(seed);
        seed->setMenu(menu);seed->setPopupMode(QToolButton::InstantPopup);
        seed->setAccessibleName("Test state");
        connect(menu,&QMenu::aboutToShow,this,[this,menu]{
            menu->clear();
            menu->addAction("Clear test state",this,[this]{chosen.clear();selection();});
            auto flags=menu->addMenu("Flags"),items=menu->addMenu("Inventory");
            for(auto token:allowed) {
                auto a=(itemToken(token)?items:flags)->addAction(token);
                a->setCheckable(true);a->setChecked(chosen.contains(token));
                connect(a,&QAction::triggered,this,[this,token](bool on){
                    if(on)chosen<<token;else chosen.removeAll(token);
                    selection();
                });
            }
        });
        settings->addWidget(seed);settings->addWidget(overlay);
        overlay->setChecked(true);
        overlay->setToolTip("Green is walkable. Blue marks reach. Gold shows the nearest usable interaction.");
        connect(overlay,&QCheckBox::toggled,this,[this](bool on){if(view){view->overlay=on;view->update();}});
        auto controls=line();
        auto add=[&](QString label,auto fn){
            auto button=new QPushButton(label);controls->addWidget(button);
            connect(button,&QPushButton::clicked,this,fn);return button;
        };
        resume=add("Resume",[this]{run({{"action",manual || frame["paused"].toBool()?"resume":"pause"}});});
        step=add("Step",[this]{run({{"action","step"}});});
        step->setToolTip("Advance one node. At an input boundary send Enter or advance a motion tick.");
        stop=add("Stop",[this]{run({{"action","stop"}});});
        jump=add("Show node",[this]{if(last>=0 && locate)locate(last);});
        status->setTextFormat(Qt::PlainText);
        status->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Fixed);
        layout->addWidget(status);
        state->setReadOnly(true);state->setAccessibleName("Live state");
        history->setAccessibleName("Node history");
        history->setToolTip("Enter or double-click to show an event in this room. Right-click or Shift+F10 to edit.");
        layout->addWidget(new QLabel("Live state"));
        layout->addWidget(state,3);
        layout->addWidget(new QLabel("Node history · newest first"));
        layout->addWidget(history,2);
        for(auto *w:{static_cast<QWidget*>(state),static_cast<QWidget*>(history)}) {
            w->setMinimumHeight(46);
            w->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Ignored);
        }
        connect(history,&QListWidget::itemActivated,this,[this](auto *item){
            int index=item->data(Qt::UserRole).toInt();
            if(index>=0 && locate)locate(index);
        });
        itemShortcuts(history,[this](auto add,auto *item){
            int index=item->data(Qt::UserRole).toInt();
            if(index<0)return;
            add("Show node",[this,index]{if(locate)locate(index);});
            add("Edit node…",[this,index]{if(edit)edit(index);});
            add("Debug from this node",[this,index]{start(index);});
        });
        connect(&clock,&QTimer::timeout,this,[this]{
            if(view && view->isVisible() && isVisible() && !manual && !frame["paused"].toBool()
                    && !frame["completed"].toBool() && !QApplication::activeModalWidget())
                run({{"action","input"},{"key","tick"}});
        });
        refreshRoom();
    }
};
