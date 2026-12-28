// Feed real Preview key events and record actions through the Play debugger.
// No Qt event loop runs between inputs, so only the scripted clock advances.
struct GameplayReplay {
    static void run(const QDir &out) {
        CHECK(out.exists() && out.isEmpty());
        auto assets=readLibrary();
        Scene hall, tower;
        hall.spawn={0,0};
        hall.objects={{"crate",{1.5,0}},{"crate",{0,1.5}}};
        auto &door=hall.objects[0].event;
        door.id="exit";
        door.trigger="interact";
        door.required="Pass";
        door.otherwise="Locked";
        door.destination="tower";
        const auto id=[](const Object &o){return o.id.toString(QUuid::WithoutBraces);};
        auto rule=[](QString event,QString action,QString value) {
            return QJsonArray{event,"always","",action,value};
        };
        hall.rules={
            rule("start","bind","claim=Up"),rule("start","bind","store=Down"),
            rule("start","bind","recall=Left"),rule("start","after","bell=100"),
            rule("timer:bell","add","rings=1"),
            rule("watch:"+id(hall.objects[0])+"|enter||200|0|0|0|0","add","first=1"),
            rule("watch:"+id(hall.objects[1])+"|enter||200|0|0|0|0","add","second=1"),
            rule("denied:"+id(hall.objects[0]),"add","denials=1"),
            rule("denied:"+id(hall.objects[0]),"sound","Click|80|440"),
            rule("pressed:claim","give","Pass"),rule("pressed:claim","add","claims=1"),
            rule("pressed:store","save","replay"),rule("pressed:recall","load","replay"),
            rule("success:"+id(hall.objects[0]),"add","entries=1")
        };
        tower.rules={
            rule("start","cutscene",R"({"name":"Arrival","duration":750,"frames":[[0,"camera",0,0,1.4,0,1],[750,"camera",1,0,2,0,1]]})"),
            rule("signal:ArrivalDone","message","Welcome"),
            rule("signal:ArrivalDone","add","visits=1")
        };
        PlayWorld world{"hall",{{"hall",hall},{"tower",tower}}};
        QString error;
        auto game=buildGame(world,assets,error);
        if(!error.isEmpty()) qFatal("%s",qPrintable(error));
        CHECK(GamePackage::write(out.filePath("Replay.zip"),"Replay",game,false).isEmpty());

        Preview play(hall,assets);
        play.resize(480,360);
        play.resetScene();
        play.world=world;
        QJsonArray actions,trace;
        PlayDebugger debug;
        debug.step=true;
        debug.inspect=[&](PlayState &,int,const QString &line) {
            actions.append(line.section(" → ",1));
            debug.step=true;
        };
        play.debugger=&debug;
        CHECK(!play.setMode(Preview::Playing));
        auto sample=[&](int ms,QString key,Qt::Key code=Qt::Key_unknown) {
            if(ms) play.step(ms);
            if(code!=Qt::Key_unknown) QTest::keyClick(&play,code);
            const auto &s=*play.liveState();
            QJsonObject counts,bag;
            for(auto i=s.counters.begin();i!=s.counters.end();++i) counts[i.key()]=i.value();
            for(auto item:play.inventory) bag[item]=s.quantity(play.inventory,item);
            trace.append(QJsonObject{{"ms",ms},{"key",key},{"actions",actions},{"message",play.message},
                         {"room",play.currentRoom},{"counters",counts},{"bag",bag},
                         {"cut",s.room.cut.value("name").toString()}});
            actions={};
        };
        sample(0,"start");
        sample(20,"center",Qt::Key_E);
        sample(79,"idle");
        sample(1,"idle");
        sample(20,"up",Qt::Key_Up);
        sample(20,"down",Qt::Key_Down);
        sample(20,"up",Qt::Key_Up);
        sample(20,"left",Qt::Key_Left);
        sample(20,"center",Qt::Key_E);
        sample(150,"idle");
        sample(20,"center",Qt::Key_Return);
        play.setMode(Preview::Editing);
        QFile file(out.filePath("desktop.json"));
        CHECK(file.open(QIODevice::WriteOnly|QIODevice::NewOnly));
        const auto bytes=QJsonDocument(trace).toJson();
        CHECK(file.write(bytes)==bytes.size());
    }
};
