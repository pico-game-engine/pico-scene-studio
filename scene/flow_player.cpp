#include "score.hpp"
#include "king.hpp"
#include "game_flow.hpp"
#include "input_map.hpp"
#include "flow_progress.hpp"
#include "viewport.hpp"
#include "play_media.hpp"
#include "tile_workspace.hpp"
#include <QDialog>
#include <QKeyEvent>
#include <QPainter>
#include <QVBoxLayout>

namespace flow {
void paintScreen(QPainter &out,QRect area,GameDisplay display,const QJsonObject &screen,
                 const QImage &art,int choice,double progress) {
    const auto kind=screen["kind"].toString();
    QImage frame(display.size(),QImage::Format_RGB32);
    frame.fill(art.isNull() ? QColor("#101c22") : QColor(Qt::black));
    QPainter p(&frame);
    const bool story=screen.contains("story");
    if(story)frame.fill(0x101c22);
    if (!story && !art.isNull()) {
        const int side=qMin(frame.width(),frame.height());
        p.drawImage(QRect((frame.width()-side)/2,(frame.height()-side)/2,side,side),art);
    }
    const QRect safe=display.safeArea();
    p.translate(safe.topLeft());
    const int w=safe.width(),h=safe.height();
    const int line=h<100 ? 10 : 17;
    auto font=out.font();
    font.setPixelSize(h<100 ? 8 : 13);
    font.setBold(true);
    p.setFont(font);
    const auto title=screen["title"].toString();
    const auto gold=QColor("#ffeb88");
    auto caption=[&](QString text,int y,QColor color=Qt::white) {
        QRect r(0,y,w,line);
        text=p.fontMetrics().elidedText(text,Qt::ElideRight,w-6);
        p.setPen(Qt::black);
        p.drawText(r.translated(1,1),Qt::AlignCenter,text);
        p.setPen(color);
        p.drawText(r,Qt::AlignCenter,text);
    };
    if(story) {
        const auto pages=screen["story"].toString().split("\n\n");
        const auto lines=pages.value(choice).split('\n');
        const int room=qMax(0,h-5*line-14);
        const int side=qMin(w,room*2);
        const int y=line+6;
        if(!art.isNull() && side>0) {
            const int pose=int(progress*screen["ms"].toInt()/600)%2;
            p.drawImage(QRect((w-side)/2,y,side,side/2),art,QRect(0,pose*160,320,160));
        }
        caption(title,3,gold);
        const int bottom=y+side/2;
        const int gap=qMax(0,(h-bottom-4*line)/5);
        p.fillRect(0,bottom,w,2,gold);
        for(int i=0;i<lines.size();++i)
            caption(lines[i],bottom+gap+i*(line+gap/2),i?Qt::white:gold);
        const auto keys=screen["skip"].toBool(true) ? QString("   Enter/J next   I skip") : QString();
        caption(QString("%1 / %2").arg(choice+1).arg(pages.size())+keys,h-line-3,QColor("#86dbbf"));
    } else if (kind=="menu" || kind=="over") {
        const auto labels=outputs(screen);
        const int count=labels.size();
        const int row=qBound(line,qMax(0,h-line-6)/qMax(1,count),32);
        const int visible=qMin(count,(h-line-4)/row);
        const int start=qBound(0,choice-visible+1,count-visible);
        const int top=(h+line-visible*row)/2;
        caption(title,(top-line)/2,gold);
        for (int i=start;i<start+visible;++i) {
            int y=top+row*(i-start);
            const bool selected=i==choice;
            p.fillRect(2,y,w-4,row-1,display.monochrome() ? (selected ? Qt::white : Qt::black) :
                QColor(selected ? "#208280" : "#182530"));
            caption(labels[i],y+(row-line)/2,selected ? (display.monochrome() ? QColor(Qt::black) : gold) : QColor(Qt::white));
        }
    } else if (kind=="credits") {
        const auto lines=title.split('\n');
        int y=h-int((h+(line+6)*lines.size())*progress);
        for (const auto &text:lines) { if (y>=0 && y<=h-line) caption(text,y); y+=line+6; }
    } else if (kind=="fade") {
        p.fillRect(0,0,w,h,Qt::black);
        p.setOpacity(1-qAbs(2*progress-1));
        caption(title,(h-line)/2);
    } else caption(title,art.isNull() ? (h-line)/2 : h-line-4);
    p.end();
    display.present(out,area,frame);
}

namespace {
class GameWindow final : public QDialog {
    PlayWorld world;
    Library library;
    QString screenId;
    QVBoxLayout *stack;
    QWidget *level=nullptr;
    QTimer clock;
    TrackPlayer player;
    PlayState audio;
    QElapsedTimer elapsed;
    QString previousLevel;
    QJsonObject screen,backdrop,outcome,lastBranch,entrySeed;
    QJsonArray adventureFlags;
    QImage backdropArt;
    int backdropChoice=0;
    QString kind;
    QImage art;
    int choice=0;
    bool advancing=false;

    QByteArray identity;
    PlayState progress;
    QString checkpointStatus;
    bool scripted=false,pendingRetry=false;
    int gameTime=10000,since=0;
    QHash<QString,QJsonObject> scratchSlots;
    QString pending;

    QString resume(QString fallback,QString slot="flow") {
        progress.slot=slot;
        const auto record=scripted?scratchSlots.value(slot):progress.readSlot(identity);
        const auto id=record["id"].toString();
        const auto seed=record["seed"].toObject();
        const auto node=world.flow[id].toObject();
        const auto source=record["from"].toString();
        bool valid=node["kind"]=="level" && node["checkpoint"].toBool()
            && world.rooms.contains(node["scene"].toString()) && record["from"].isString()
            && (source.isEmpty() || world.rooms.contains(source))
            && record["version"]==1 && record["adventure"].isArray()
            && record["seed"].isObject() && seed["bag"].isObject() && seed["flags"].isArray()
            && seed["counters"].isObject() && seed["objectives"].isObject() && seed["tracked"].isString();
        for(auto v:record["adventure"].toArray())valid&=v.isString() && !v.toString().isEmpty();
        for(auto v:seed["flags"].toArray())valid&=v.isString() && !v.toString().isEmpty();
        for(auto v:seed["bag"].toObject())valid&=v.toInt()>0 && v.toInt()<=999999;
        for(auto v:seed["counters"].toObject())valid&=v.isDouble() && v.toDouble()==v.toInt();
        for(auto v:seed["objectives"].toObject())valid&=v.isString();
        if(!valid) {
            checkpointStatus="No compatible checkpoint";
            return fallback;
        }
        adventureFlags=record["adventure"].toArray();
        outcome=seed;
        previousLevel=source;
        checkpointStatus="Resumed";
        return id;
    }
    void enterAdventure(const QJsonObject &seed) {
        for(auto field:seed["carry"].toString().split(',',Qt::SkipEmptyParts)) {
            const auto part=field.trimmed(),name=part.section(':',1);
            const bool item=part.startsWith("item:");
            if(!item && !part.startsWith("flag:"))continue;
            const bool has=item?seed["bag"].toObject()[name].toInt()>0:seed["flags"].toArray().contains(name);
            const auto index=adventureFlags.toVariantList().indexOf(name);
            if(has && index<0)adventureFlags.append(name);
            if(!has && index>=0)adventureFlags.removeAt(index);
        }
    }

    void completed(const QString &room,bool failed) {
        if (advancing) return;
        previousLevel=failed?QString():room;
        advancing=true;
        const auto id=levelId(world.flow,room);
        const auto node=id.isEmpty() ? screen : world.flow[id].toObject();
        auto next=destination(node,failed ? 1 : 0);
        if (next.isEmpty()) next=levelId(world.flow,node["scene"].toString());
        // Retire the current view after its key event has returned.
        const bool retry=failed && next==screenId && screen["checkpoint"].toBool();
        if(scripted) { pending=next; pendingRetry=retry; return; }
        QTimer::singleShot(0,this,[this,next,retry]{visit(next,retry);});
    }
    void visit(const QString &id,bool retry=false) {
        advancing=false;
        since=gameTime;
        if(kind=="level" && !retry)checkpointStatus.clear();
        if(!retry)entrySeed={};
        const auto retryPost=retry && level ? level->property("retryPost") : QVariant();
        clock.stop();
        if(level) {
            auto *view=dynamic_cast<Preview*>(level);
            auto state=level->property("adventureState");
            const auto data=state.isValid()?state.toJsonObject():view ? view->flowState() : tileFlowState(level);
            if(!scripted)progress.openSettings(world.target.settingsKey);
            else if(data.contains("playSettings"))progress.settings=data["playSettings"].toObject();
            if(state.isValid()) adventureFlags=data["flags"].toArray();
            outcome={{"bag",data["bag"]},{"flags",data["flags"]},{"counters",data["counters"]},
                     {"objectives",data["objectives"]},{"tracked",data["tracked"]}};
        }
        delete level;
        level=nullptr;
        if(kind!="sound") {
            backdrop=screen;
            backdropArt=art;
            backdropChoice=choice;
        }
        choice=0;
        screenId=id;
        screen=world.flow[id].toObject();
        kind=screen["kind"].toString();
        progress.slot="flow";
        audio.settings=progress.settings;
        while(kind=="music" || kind=="stopMusic" || kind=="branch" || storageNodes().contains(kind)) {
            int port=0;
            const auto value=screen["value"].toString();
            if(kind=="load") {
                screenId=resume(destination(screen,0),value);
                progress.slot="flow";
                screen=world.flow[screenId].toObject();
                kind=screen["kind"].toString();
                continue;
            } else if(kind=="save") {
                progress.slot=value;
            } else if(kind=="deleteSave") {
                progress.slot=value;
                if(scripted)scratchSlots.remove(value);
                checkpointStatus=scripted || progress.deleteSlot(identity)?"Save deleted":progress.slotError;
                progress.slot="flow";
            } else if(kind=="settingIs") {
                port=progress.setting(value.section('=',0,0))==value.section('=',1).toInt()?0:1;
                lastBranch={{"id",screenId},{"test",kind},{"value",value},{"passed",port==0}};
            } else if(kind=="setSetting" || kind=="deleteSetting") {
                checkpointStatus=progress.changeSetting(kind,value)?"Settings saved":"Settings failed";
                audio.settings=progress.settings;
                if(!scripted)player.sync(audio);
            } else if(kind=="branch") {
                const bool passed=branchResult(screen,outcome);
                lastBranch={{"id",screenId},{"test",screen["test"]},{"value",screen["value"]},{"passed",passed}};
                port=passed ? 0 : 1;
            } else {
                audio.music=screen["clip"].toString();
                ++audio.musicSerial;
                if(!scripted)player.sync(audio);
            }
            screenId=destination(screen,port);
            screen=world.flow[screenId].toObject();
            kind=screen["kind"].toString();
        }
        if(kind=="over" || kind=="start" || kind=="menu") {previousLevel.clear();adventureFlags={};}
        if(kind=="level" || kind=="exit") {player.stop();audio=PlayState{};}
        if(kind=="sound") {
            audio.effect=screen["clip"].toString();
            ++audio.effectSerial;
            if(!scripted)player.sync(audio);
            screen["ms"]=score::duration(audio.effect);
            screen["skip"]=false;
        }
        art=picture(screen);
        if (kind=="exit") { accept(); return; }
        if (kind=="level") {
            const auto path=screen["scene"].toString();
            // Retry from the original entrance, never the failed attempt's loot.
            QJsonObject seed=entrySeed;
            if(retryPost.isValid())seed["retryPost"]=QJsonArray{retryPost.toPoint().x(),retryPost.toPoint().y()};
            if(!retry && !previousLevel.isEmpty() && previousLevel!=path && !screen["carry"].toString().isEmpty()) {
                seed=outcome;
                seed["carry"]=screen["carry"];
            }
            if(screen["checkpoint"].toBool() && !retry)entrySeed=seed;
            if(scripted)seed["playSettings"]=progress.settings;
            const auto entryFlags=adventureFlags;
            auto &room=world.rooms[path];
            if(!room.adventure.isEmpty()) {
                enterAdventure(seed);
                level=king::flowLevel(this,world.adventureManifest,world.liveAdventure,
                                      room.adventure["id"].toInt(),adventureFlags,[this,path]{completed(path,false);});
                if(!level){reject();return;}
            } else if (room.tiles) {
                level=playTileLevel(*room.tiles,this,world.target,[this,path](bool failed){completed(path,failed);},seed,scripted?(gameTime&65535):-1);
            } else {
                auto *view=new Preview(room,library);
                level=view;
                view->setParent(this);
                view->resetScene();
                view->world=world;
                view->world.entry=path;
                view->levelEnded=[this](const QString &room,bool failed){completed(room,failed);};
                view->carry=seed;
                view->setMode(Preview::Playing);
            }
            if(screen["checkpoint"].toBool() && !retry && checkpointStatus!="Resumed") {
                // Serialize only the selected handoff, never timers or render state.
                PlayState incoming;
                QSet<QString> bag;
                incoming.inherit(seed,bag);
                const auto data=incoming.snapshot(bag);
                QJsonObject snapshot;
                for(auto key:{"bag","flags","counters","objectives","tracked"})snapshot[key]=data[key];
                const QJsonObject record{{"version",1},{"id",screenId},{"seed",snapshot},
                                                     {"from",previousLevel},{"adventure",entryFlags}};
                if(scripted)scratchSlots[progress.slot]=record;
                bool ok=scripted || progress.writeSlot(identity,record);
                checkpointStatus=ok?"Saved":progress.slotError;
            }
            setWindowTitle(checkpointStatus.isEmpty()?QString("Play Game"):"Play Game · Checkpoint · "+checkpointStatus);
            stack->addWidget(level);
            level->show();
            level->setFocus();
        } else {
            setWindowTitle("Play Game");
            setFocus();
            elapsed.start();
            if (!scripted && timed()) clock.start();
        }
        update();
    }
    void advancePage(bool skip=false) {
        if(!skip && screen.contains("story") && choice<screen["story"].toString().count("\n\n")) {
            ++choice;
            since=gameTime;
            elapsed.restart();
            update();
        } else visit(destination(screen,0));
    }
    void keyPressEvent(QKeyEvent *event) override {
        if (level || event->key()==Qt::Key_Escape) { QDialog::keyPressEvent(event); return; }
        if (event->isAutoRepeat()) return;
        const auto key=event->key();
        if(screen.contains("story")) {
            if(screen["skip"].toBool(true) && (key==Qt::Key_Return || key==Qt::Key_Enter || key==Qt::Key_Space || key==Qt::Key_J || key==Qt::Key_I))
                advancePage(key==Qt::Key_I);
        } else if (key==Qt::Key_Return || key==Qt::Key_Enter || key==Qt::Key_Space) {
            if (kind=="menu" || kind=="over" || screen["skip"].toBool(true)) {
                auto to=destination(screen,choice);
                if(kind=="menu" && screen["resume"].toInt()==choice+1)to=resume(to);
                visit(to);
            }
        } else if (kind=="menu" || kind=="over") {
            const auto count=outputs(screen).size();
            if (key==Qt::Key_Up || key==Qt::Key_Down) {
                choice=(choice+count+(key==Qt::Key_Up ? -1 : 1))%count;
                update();
            }
        }
    }
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.fillRect(rect(),Qt::black);
        if (level) return;
        const double t=qBound(0.,double(elapsed.elapsed())/qMax(1,screen["ms"].toInt()),1.);
        if(kind=="sound")paintScreen(p,rect(),world.target.display,backdrop,backdropArt,backdropChoice,1.);
        else paintScreen(p,rect(),world.target.display,screen,art,choice,t);
    }

  public:
    ~GameWindow() override { delete level; }
    QWidget *target() { return level?level:this; }
    QJsonObject inspect() const {
        QJsonObject data{{"screen",screenId},{"kind",kind},{"title",screen["title"].toString()},
                         {"choice",choice},{"outputs",QJsonArray::fromStringList(outputs(screen))}};
        data["settings"]=progress.settings;
        if(!checkpointStatus.isEmpty())data["checkpoint"]=checkpointStatus;
        if(!lastBranch.isEmpty())data["lastBranch"]=lastBranch;
        if(!audio.music.isEmpty())data["music"]=audio.music.section('|',0,0);
        if(kind=="sound")data["sound"]=audio.effect.section('|',0,0);
        if(level) {
            data["room"]=screen["scene"];
            data["engine"]=dynamic_cast<Preview*>(level)?"room":level->property("adventureState").isValid()?"adventure":"tiles";
            if(auto *view=dynamic_cast<Preview*>(level)) {
                data["state"]=view->flowState();
                data["report"]=view->inspectPlay();
                data["room"]=view->currentRoom;
            }
            else if(level->property("adventureState").isValid()) {
                data["state"]=level->property("adventureState").toJsonObject();
                data["adventure"]=true;
            } else {
                data["state"]=tileFlowState(level);
                data["report"]=tileLevelReport(level);
            }
        }
        return data;
    }
    bool timed() const { return kind=="sound" || kind=="fade" || kind=="splash" || kind=="credits"; }
    void tick(int ms,int previous,int key) {
        gameTime+=ms;
        if(level) {
            tickTileRoute(level,ms,previous,key);
            if(advancing)visit(pending,pendingRetry);
        } else if(kind!="exit") {
            if(timed() && gameTime-since>=screen["ms"].toInt())advancePage();
            else if(key>=0 && previous!=key) {
                QKeyEvent press(QEvent::KeyPress,key,Qt::NoModifier);
                keyPressEvent(&press);
            }
        }
    }
    QJsonObject point() const {
        if(!level)return {{"kind",kind},{"choice",choice}};
        auto data=tickTileRoute(level,0,-1,-1);
        data["kind"]=kind;
        data["room"]=screen["scene"];
        data["save"]=checkpointStatus;
        return data;
    }
    GameWindow(QWidget *parent,PlayWorld source,Library assets,bool replay=false)
        : QDialog(parent), world(std::move(source)), library(std::move(assets)), stack(new QVBoxLayout(this)) {
        scripted=replay;
        progress.slot="flow";
        identity=progressId(world);
        progress.openSettings(scripted?QString():world.target.settingsKey);
        setWindowTitle("Play Game");
        setObjectName("GameFlowPlayer");
        resize(560,560);
        stack->setContentsMargins(0,0,0,0);
        clock.setInterval(33);
        connect(&clock,&QTimer::timeout,this,[this] {
            if (elapsed.elapsed()>=screen["ms"].toInt()) advancePage();
            else if (kind!="splash" || screen.contains("story")) update();
        });
        if(scripted)visit(destination(world.flow["start"].toObject(),0));
        else QTimer::singleShot(0,this,[this]{visit(destination(world.flow["start"].toObject(),0));});
    }
};
}

QJsonArray trace(PlayWorld world,Library library,const QJsonArray &steps,QJsonArray *timings) {
    GameWindow player(nullptr,std::move(world),std::move(library),true);
    QJsonArray points;
    int last=-1;
    for(const QJsonValue step:steps) {
        const int key=game_input::keys(true).value(step["key"].toString(),-1);
        for(int i=0;i<step["repeat"].toInt();++i) {
            QElapsedTimer clock;
            if(timings)clock.start();
            player.tick(step["ms"].toInt(),last,key);
            if(timings)timings->append(clock.nsecsElapsed()/1000);
            last=key;
        }
        if(step["checkpoint"].isString())points.append(player.point());
    }
    return points;
}

QDialog *startSession(QWidget *parent,PlayWorld world,Library library) {
    if(world.flow.isEmpty()) world.flow=defaults(world);
    auto *session=new GameWindow(parent,std::move(world),std::move(library));
    session->setAttribute(Qt::WA_DeleteOnClose);
    session->open();
    return session;
}

QWidget *inputTarget(QDialog *session) {return static_cast<GameWindow*>(session)->target();}
QJsonObject sessionInfo(QDialog *session) {return static_cast<GameWindow*>(session)->inspect();}

void play(QWidget *parent, PlayWorld &world, const Library &library) {
    if (world.flow.isEmpty()) world.flow=defaults(world);
    GameWindow window(parent,world,library);
    window.exec();
}
}
