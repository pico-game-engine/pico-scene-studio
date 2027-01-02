#include "tile_sprite.hpp"
#include "tile_library.hpp"
#include <QDragEnterEvent>
#include "tile_combat.hpp"
#include "tool_form.hpp"
#include "rhythm.hpp"
#include "midi_ports.hpp"
#include <QApplication>
#include "asset_generator.hpp"
#include "cutscene_playback.hpp"
#include "studio_icons.hpp"
#include "gameplay.hpp"
#include "tile_workspace.hpp"
#include "tile_camera.hpp"
#include "view_navigation.hpp"
#include "command_strip.hpp"
#include "tile_route.hpp"
#include "mcp.hpp"
#include <QCryptographicHash>
#include <QFile>
#include <QFileInfo>
#include "input_map.hpp"
#include "tile_edit.hpp"
#include "canvas_feedback.hpp"
#include <QCursor>
#include <QPaintEvent>
#include "pie_menu.hpp"
#include <QShortcut>
#include <QActionGroup>
#include "viewport_shading.hpp"
#include <QToolButton>
#include <QContextMenuEvent>
#include <QMenu>
#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QElapsedTimer>
#include <QLineEdit>
#include <QTableWidget>
#include <QHeaderView>
#include <QDialogButtonBox>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPainter>
#include <QRandomGenerator>
#include "play_media.hpp"
#include <QJsonDocument>
#include <QPushButton>
#include <QShortcut>
#include <QSpinBox>
#include "pickup_sound.hpp"
#include "sprite_studio.hpp"
#include <QTimer>
#include <QVBoxLayout>
#include <optional>

namespace {
const QColor ink("#16272f"), floorA("#253a42"), floorB("#283e46"), wall("#46676c"), cap("#739798");
using tile_art::palette;

using tile_art::sprite;

class PixelGrid : public QWidget {
  public:
    explicit PixelGrid(TileGame &draft):PixelGrid() {game=&draft;}
    explicit PixelGrid(QString &pixels):PixelGrid() {image=&pixels;}
    int frame=0, color=2;
  protected:
    void paintEvent(QPaintEvent *) override {
        QPainter p(this); p.fillRect(rect(), ink); sprite(p,rect(),pixels());
        p.setPen(QColor(160,190,195,65));
        for (int i=0;i<8;++i) { p.drawLine(i*25,0,i*25,200); p.drawLine(0,i*25,200,i*25); }
    }
    void mousePressEvent(QMouseEvent *e) override { paintPixel(e); }
    void mouseMoveEvent(QMouseEvent *e) override { paintPixel(e); }
  private:
    void paintPixel(QMouseEvent *e) {
        if (!rect().contains(e->pos()) || !(e->buttons() & (Qt::LeftButton|Qt::RightButton))) return;
        pixels()[(e->pos().y()/25)*8+e->pos().x()/25]=QChar('0'+(e->buttons() & Qt::RightButton ? 0 : color));
        update();
    }
    PixelGrid() {
        setObjectName("SpritePixels");
        setFixedSize(200,200);
        setToolTip("Drag to paint pixels on the current sprite frame. Right-drag to erase.");
    }
    TileGame *game=nullptr;
    QString *image=nullptr;
    QString &pixels() {return image?*image:game->pixelFrame(frame);}
};
}

class TileBoard : public QWidget {
  public:
    enum Mode { Editing, Title, Walking, Won };
    TileBoard(TileGame &source, QWidget *parent) : QWidget(parent), source(source) {
        setFocusPolicy(Qt::StrongFocus);
        setMouseTracking(true);
        // Leave space for the docked audio transport and save controls at 720p.
        setMinimumSize(250,200);
        logicTimer.setInterval(20);
        advance=[this](qint64 dt) {
            if(!session.beatmap.isEmpty()) {
                state.advance(dt,[this](QString id){ runRules(id); });
                beat.advance(dt,[this](QString id){beatEvent(id);});
                if(port && mode==Walking) {
                    const auto keys=rhythm::midiKeys(session.beatmap);
                    for(int i=0;port && i<64;i++) {
                        auto data=port->receive();
                        if(data.isEmpty())break;
                        int type=data[0]&240;
                        if(data.size()!=3 || (type!=144 && type!=128))continue;
                        for(int j=0;j<keys.size();j++) if(keys[j]==int(data[1]))
                            beat.key(j,type==144 && data[2],[this](QString id){beatEvent(id);});
                    }
                    if(port && !port->subscribed(inputPort)) {port.reset();releaseInputs();}
                }
                update();return;
            }
            if(!state.room.cut.isEmpty()) {stepCut(int(qMin<qint64>(60000,dt)),false);return;}
            for(auto name:state.controls.active()) runRules("held:"+name);
            if(mode!=Walking || !state.dialogue.isEmpty()) return;
            auto &m=state.motion;
            const auto before=QPointF(player)+m.offset;
            if(m.physics)for(auto &a:session.actors)
                if(!m.stomp || !a.enemy())a.advanceGlide(int(qMin<qint64>(dt,240)));
            const auto prior=m.flight.displacement().toPoint();
            m.tick(int(qMin<qint64>(dt,3600000)),player,
                [this](QPoint p){return session.blocked(p);},
                [this](QPoint p){movePlayer(p);return !restored && mode==Walking && state.dialogue.isEmpty();});
            if(mode!=Walking || !state.dialogue.isEmpty()) return;
            const int dtShot=int(qMin<qint64>(dt,200));
            combat.popMs=qMax(0,combat.popMs-dtShot);
            if(m.stomp && !restored) {
                pulseMs=qMax<qint64>(0,pulseMs-dt);
                patrols(int(qMin<qint64>(dt,200)),before);
                if(mode!=Walking || restored || !state.dialogue.isEmpty())return;
            }
            if(dtShot && !restored && (!m.projectiles.isEmpty() || !combat.shooters.isEmpty() ||
                std::any_of(combat.shots.begin(),combat.shots.end(),[](const auto &shot){return shot.life>0;}))) {
                const auto now=QPointF(player)+m.offset;
                const int hit=combat.travel(dtShot,session,before,now);
                if(hit) {
                    takeHit(hit);
                    if(mode!=Walking || restored || !state.dialogue.isEmpty())return;
                }
                const auto cells=visibleCells();
                const QPointF half(cells.width()/2,cells.height()/2);
                auto at=m.follow ? camera.position : m.focus-half;
                if(m.follow && !camera.tracking)at=before-half;
                at.setX(std::clamp(at.x(),0.,double(field.first().size()-cells.width())));
                at.setY(std::clamp(at.y(),0.,double(field.size()-cells.height())));
                const QRectF view(at,QSizeF(cells.width()-1,cells.height()-1));
                if(combat.update(dtShot,session,m,now,view)) {
                    runRules("signal:Charge");
                    if(mode!=Walking || restored || !state.dialogue.isEmpty())return;
                }
                if(combat.launched) {
                    runRules("signal:Launch");
                    if(mode!=Walking || restored || !state.dialogue.isEmpty())return;
                }
            }
            if(prior!=m.flight.displacement().toPoint()) {
                pendingStep={"zones"};
                resumeStep();
                if(mode!=Walking || !state.dialogue.isEmpty()) {modeChanged();return;}
            }
            if(m.physics && m.follow)
                camera.advance(actorPoint(),{int(field.first().size()),int(field.size())},visibleCells(),int(dt));
            else camera.tracking=false;
            animate(int(dt));update();
            if(!scripted) state.advance(int(qMin<qint64>(dt,3600000)),[this](const QString &event) {
                runRules(event);
                if (mode==Won) modeChanged();
                update();
            });
        };
        connect(&logicTimer,&QTimer::timeout,this,[this] {
            if(mode==Won && finale.isValid()) {
                update();
                if(finale.elapsed()>=800)logicTimer.stop();
                return;
            }
            if(debugger && debugger->paused)return;
            if(route.active()) {
                if(paused)return;
                const auto events=route.nextInput();
                for(const QJsonValue v:events) {
                    const bool down=v["down"].toBool();
                    QKeyEvent key(down?QEvent::KeyPress:QEvent::KeyRelease,
                                  game_input::keys(true).value(v["key"].toString()),Qt::NoModifier);
                    if(down) keyPressEvent(&key);
                    else keyReleaseEvent(&key);
                }
                if(mode==Walking && state.dialogue.isEmpty() && needsTick())advance(TileRoute::stepMs);
                if(route.sample(events,routeState())) {
                    route.stop(route.mode=="record"?"Recorded 30 s":route.difference.isEmpty()?"Matched":"Difference");
                    finish();
                    modeChanged();
                }
                return;
            }
            if (mode!=Walking || paused || !state.dialogue.isEmpty() || !needsTick()) { logicTimer.stop(); return; }
            advance(logicTime.restart());
        });
        timer.setInterval(240);
        connect(&timer,&QTimer::timeout,this,[this]{ frame ^= 1; update(); });
    }
    rhythm::Run beat;
    std::unique_ptr<studio_midi::Ports> port;
    QString inputPort;
    std::function<void()> editBeat;
    void beatEvent(QString id) {
        state.counters["Combo"]=beat.combo;
        state.counters["Hits"]=beat.hits;
        state.counters["Accuracy"]=beat.accuracy();
        runRules("signal:"+id);
        score=beat.points+state.counters.value("Bolts")*10;
        if(beat.complete && mode!=Won) {mode=Won;failed=id=="Broken";}
        if(mode==Won) {port.reset();logicTimer.stop();tracks.stop();modeChanged();}
    }
    void beatKey(QKeyEvent *e,bool pressed) {
        if(e->isAutoRepeat() || paused)return;
        int i=rhythm::keyLane(e->key(),beat.lanes);
        beat.key(i,pressed,[this](QString id){beatEvent(id);});
        update();
    }
    std::function<void(QPoint)> brushPie;
    std::function<void(int)> editActor;
    std::function<void(QString)> editComposite;
    std::function<QString(const TileGame &,bool)> applyTileDraft;
    std::function<void(int)> editPit;
    std::optional<QPoint> pitStart;
    QString moving,moveIssue,pitReview;
    int pitUnder(QPoint pixel) const {
        auto r=mapRect();
        if(!r.contains(pixel))return -1;
        const int unit=r.width()/source.rows.first().size();
        const auto d=pixel-r.topLeft();
        return source.pitAt({d.x()/unit,d.y()/unit});
    }
    QPoint grab;
    QStringList compositesUnder(QPoint pixel) const {
        auto r=mapRect();
        if(source.uses.isEmpty() || !r.contains(pixel))return {};
        const int unit=r.width()/source.rows.first().size();
        const auto d=pixel-r.topLeft();
        return source.compositesAt({d.x()/unit,d.y()/unit});
    }
    int actorUnder(QPoint pixel) const {
        const auto map=mapRect();
        if(!map.contains(pixel)) return -1;
        const int size=map.width()/source.rows.first().size();
        return source.actorAt({(pixel.x()-map.x())/size,(pixel.y()-map.y())/size});
    }
    void contextAt(QPoint pixel) {
        if(editBeat && !source.beatmap.isEmpty()){editBeat();return;}
        const int i=actorUnder(pixel);
        auto names=compositesUnder(pixel);
        const bool single=i>=0 && !source.uses.contains(source.actors[i].name);
        const int pit=pitUnder(pixel);
        if(pit>=0 && editPit && !single && names.isEmpty()) {editPit(pit);return;}
        if((!names.isEmpty() || pit>=0) && editComposite) {
            if(names.size()==1 && !single && pit<0) {editComposite(names.first());return;}
            auto *menu=new QMenu(this);
            menu->setAttribute(Qt::WA_DeleteOnClose);
            if(pit>=0)menu->addAction("Edit pit…",this,[this,pit]{editPit(pit);});
            for(auto name:names)menu->addAction("Edit composite · "+name,this,[this,name]{editComposite(name);});
            if(single)menu->addAction("Edit actor · "+source.actors[i].name,this,[this,i]{editActor(i);});
            menu->popup(mapToGlobal(pixel));return;
        }
        if(i>=0 && editActor) {editActor(i);return;}
        const auto pt=cellAt(pixel);
        if(pt.x()>=0) {
            auto *owner=static_cast<TileWorkspace*>(parentWidget());
            const auto hit=owner->pickCell(pt,true);
            if(hit.contains("slot")) {owner->settings(hit["slot"].toInt()+9);return;}
            if(hit["mark"]=="P" || hit["mark"]=="*") {owner->settings(hit["mark"]=="P"?0:2);return;}
        }
        brushPie(mapToGlobal(mapRect().contains(pixel)?pixel:mapRect().center()));
    }
    QJsonArray actorPositions() const {
        QJsonArray result;
        const auto &flight=state.motion.flight;
        if(mode!=Editing) for(const auto &a:session.actors) {
            if(a.defeated())continue;
            QPointF pos=a.position;
            if(flight.carries(a.position,a.behavior)) pos+=flight.displacement();
            else if(state.motion.physics)pos+=a.glide;
            result.append(QJsonObject{{"name",a.name},{"stunMs",a.stunMs},{"charging",combat.charging(a.name)},{"x",pos.x()},{"y",pos.y()},{"waypoint",a.waypoint},{"returning",a.returning},{"phase",a.phase},{"direction",a.direction}});
        }
        return result;
    }
    TileCombat combat;
    QElapsedTimer finale;
    int layer=0,tileId=1,clipFrame=0,elapsed=0,pulseMs=0;
    QString current;
    bool needsTick() const {
        if(!beat.notes.isEmpty() && !beat.complete)return true;
        const auto &m=state.motion;
        return !state.room.cut.isEmpty() || state.audioActive() || !state.effectCooldowns.isEmpty() || !state.timers.isEmpty() || !state.controls.held.isEmpty() || m.physics ||
            m.pan || m.shake || m.poseTime || !m.clips.isEmpty();
    }
    void seekCut(const cutscene::Playback &plan,int at) {
        if(plan.tracks.contains("player"))
            player=cutscene::Playback::sample(plan.tracks["player"],at).point.toPoint();
        if(plan.tracks.contains("camera")) {
            state.motion.follow=false;
            state.motion.focus=cutscene::Playback::sample(plan.tracks["camera"],at).point;
        }
    }
    TileMotion beforeCut;
    cutscene::Playback cutPlayback;
    void stepCut(int ms,bool skip) {
        auto &room=state.room;
        const auto &plan=cutPlayback.load(room.cut);
        const int before=room.cutTime;
        const int at=plan.advance(before,ms,skip);
        if(before<0) {beforeCut=state.motion;state.controls.held.clear();}
        room.cutTime=at;
        seekCut(plan,at);
        plan.playCues(state,ms,before,at,skip,notice,noticeTime);
        if(!scripted)tracks.sync(state);
        if(at>=plan.duration) {
            state.motion=beforeCut;
            state.motion.grounded=session.blocked(player+QPoint(0,1));
            room.cut={};room.cutTime=-1;
            state.counters[plan.name+"Skipped"]=int(skip);
            const auto done="signal:"+plan.name+"Done";
            cutPlayback={};
            runRules(done);
            if(mode==Won) modeChanged();
        }
        update();
    }
    void scrub(const cutscene::Playback &data,int at) {
        session=source;field=source.rows;mode=Walking;
        player=source.start();state.motion={};
        seekCut(data,at);
        update();
    }
    void animate(int dt) {
        const auto &m=state.motion;
        auto name=m.animation();
        if(name!=current) {current=name;elapsed=0;}
        auto clip=m.clips.value(name);
        const auto seq=clip.section(',',0,0);
        const auto rate=clip.section(',',1).toInt();
        if(!seq.isEmpty() && rate>=40 && rate<=2000 && seq.size()<=8) {
            elapsed=(elapsed+dt)%(rate*seq.size());
            clipFrame=std::clamp(seq[elapsed/rate].digitValue()-1,0,7);
        } else clipFrame=-1;
    }
    char brush=0;
    bool armed=false;
    QString pendingArt,selectedArt,selectedActor;
    std::optional<QPoint> pickOrigin,selectedCell;
    QPoint cellAt(QPoint pixel) const {
        const auto map=mapRect();
        if(!map.contains(pixel))return {-1,-1};
        const auto d=pixel-map.topLeft();
        const int unit=map.width()/source.rows.first().size();
        return {d.x()/unit,d.y()/unit};
    }
    QPoint shortcutPoint() const {
        auto pos=mapFromGlobal(QCursor::pos());
        if(mapRect().contains(pos) && rect().contains(pos))return pos;
        if(selectedCell) {
            const int unit=mapRect().width()/source.rows.first().size();
            return mapRect().topLeft()+*selectedCell*unit+QPoint(unit/2,unit/2);
        }
        return rect().intersected(mapRect()).center();
    }
    void resetBrush() {
        cancelStroke();
        armed=false;
        pendingArt.clear();
        selectedArt.clear();
        selectedActor.clear();
        selectedCell.reset();
    }
    ViewportShading shading = ViewportShading::Textured;
    std::function<void()> record, edited, modeChanged;
    std::function<void(bool)> levelEnded;
    PlayDebugger *debugger=nullptr;
    QJsonObject playStatus() const {
        if(mode==Editing || mode==Title) return {{"mode",mode==Editing ? "editing" : "title"}};
        QJsonArray history;
        for(int ms:state.profiler.frames)history.append(ms);
        return {{"settings",state.settings},{"lowPower",state.lowPower},{"profile",QJsonObject{{"enabled",state.profiler.enabled},{"frameMs",history},{"summary",state.profiler.summary()}}},
                {"mode",mode==Won ? "finished" : paused ? "paused" : "playing"},
                {"score",score},{"beatmap",beat.status()},{"x",player.x()},{"y",player.y()},{"failed",failed}};
    }
    QJsonObject flowState() const {
        auto result=state.snapshot(items);
        if(scripted)result["playSettings"]=state.settings;
        return result;
    }
    PlayState *liveState(bool includeFinished=false) {return mode==Walking || (includeFinished && mode==Won) ? &state : nullptr;}
    bool failed=false;
    TileCamera camera;
    TileRoute route;
    std::optional<TileRoute> clearedRoute;
    QHash<QString,QJsonObject> routeSlots;
    QString settingsKey;
    int routeSeed=-1;
    bool scripted=false;
    std::function<void(qint64)> advance;
    void tick(int ms,int previous,int key) {
        if(mode==Walking && (paused || state.controls.project.value(key)=="Pause")) {
            if(key!=previous && state.controls.project.value(key)=="Pause")pause();
            return;
        }
        if(mode==Walking && state.dialogue.isEmpty() && state.room.cut.isEmpty()) {
            state.advance(ms,[this](QString id){ runRules(id); });
            if(mode!=Walking || !state.dialogue.isEmpty())return;
        }
        if(key!=previous) {
            if(previous>=0 && mode==Walking) {
                QKeyEvent release(QEvent::KeyRelease,previous,Qt::NoModifier);
                keyReleaseEvent(&release);
            }
            if(key>=0) {
                QKeyEvent press(QEvent::KeyPress,key,Qt::NoModifier);
                keyPressEvent(&press);
            }
        }
        if(mode==Walking && state.dialogue.isEmpty())advance(ms);
    }
    QJsonObject routeState() const {
        QJsonObject timers,counters;
        for(auto it=state.timers.cbegin();it!=state.timers.cend();++it) timers[it.key()]=it->remaining;
        for(auto it=state.counters.cbegin();it!=state.counters.cend();++it) counters[it.key()]=it.value();
        auto point=[](QPointF p){return QJsonArray{qRound(p.x()*1000)/1000.,qRound(p.y()*1000)/1000.};};
        return {{"position",point(actorPoint())},{"grounded",state.motion.grounded},
                {"camera",point(camera.tracking?camera.position:QPointF())},{"hp",state.hp},
                {"score",score},{"counters",counters},{"timers",timers},
                {"actions",QJsonArray::fromStringList(state.controls.active())},
                {"outcome",mode==Won?(failed?"failed":"won"):paused?"paused":"playing"}};
    }
    void queueKey(int key,bool down) {
        if(route.replaying() || paused)return;
        if(key==Qt::Key_Enter)key=Qt::Key_Return;
        const bool direction=key==Qt::Key_Left || key==Qt::Key_Right || key==Qt::Key_Up || key==Qt::Key_Down ||
                             key==Qt::Key_W || key==Qt::Key_A || key==Qt::Key_S || key==Qt::Key_D;
        if(!state.controls.mapped(key) && !direction && key!=Qt::Key_Space && key!=Qt::Key_Return &&
           state.dialogue.isEmpty())return;
        const QString name=game_input::keys(true).key(key);
        if(name.isEmpty())return;
        if(route.pending.size()>=TileRoute::maxEvents) {
            route.stop("Too many inputs in one tick");
            finish();
            modeChanged();
            return;
        }
        route.pending.append(QJsonObject{{"key",name},{"down",down}});
    }
    QPointF actorPoint() const {
        auto delta=state.motion.offset;
        if(delta.x() && session.blocked(player+QPoint(delta.x()>0 ? 1 : -1,0))) delta.setX(0);
        if(delta.y() && session.blocked(player+QPoint(0,delta.y()>0 ? 1 : -1))) delta.setY(0);
        return QPointF(player)+delta;
    }
    void startLevel(const QJsonObject &carry={}) {
        const auto retry=carry["retryPost"].toArray();
        const auto post=retry.size()==2 ? QPoint(retry[0].toInt(),retry[1].toInt())
            : mode==Won && failed && property("retryPost").isValid() ? property("retryPost").toPoint() : QPoint(-1,-1);
        setProperty("retryPost",QVariant());
        pulseMs=0;combat={};finale.invalidate();
        camera.tracking=false;
        tracks.stop();
        session.actors=source.actors;
        field=session.rows; player=session.start(); score=0; mode=Walking;
        if(post.y()+1<field.size() && !session.blocked(post) && session.blocked(post+QPoint(0,1))) {
            player=post;
            setProperty("retryPost",post);
        }
        logicTimer.stop();
        items.clear(); state={}; cutPlayback={}; notice.clear(); ending.clear(); failed=false;
        state.openSettings(scripted || route.active()?QString():settingsKey.isEmpty()?source.saveFile:settingsKey);
        if(scripted)state.settings=carry["playSettings"].toObject();
        state.controls.project=game_input::resolve(inputs,"desktop");
        state.random=scripted?routeSeed:route.active()?route.header["seed"].toInt():QRandomGenerator::global()->bounded(65536);
        state.motion.grounded=session.blocked(player+QPoint(0,1));
        current.clear();elapsed=0;
        // Game Flow skips the tile title screen. A start rule may replace this hint.
        if (levelEnded && session.rulesGoal) {notice=session.goalText();noticeTime.start();}
        pendingStep={"zones"};
        state.inherit(carry,items);
        beat.start(session);
        if(!beat.notes.isEmpty())syncTimers();
        port.reset();
        inputPort=qApp->property("rhythmInput").toString();
        if(!beat.notes.isEmpty() && !inputPort.isEmpty()) {
            port=std::make_unique<studio_midi::Ports>();
            if(!port->connect(inputPort,{}).isEmpty())port.reset();
        }
        runRules("start");
        state.motion.posts.removeIf([this](QPoint p){
            return session.blocked(p) || p.y()+1>=field.size() || !session.blocked(p+QPoint(0,1));
        });
        animate(0);
        resumeStep();
        modeChanged();
        update();
    }
    Mode mode=Editing;
    bool paused=false;
    int traceRow() const { return mode==Editing || mode==Title ? 0 : (state.traceElse?-1:1)*state.traceRow; }
    QString inspectPlay() const {
        if (mode==Editing) return {};
        if (mode==Title) return "Press Enter to start.";
        const auto timing=state.profiler.summary();
        return (timing.isEmpty()?QString():timing+"\n")+QString("%1    Score %2\n%3").arg(paused ? "Paused" : mode==Won ? "Finished" : "Playing")
            .arg(score).arg(state.describe(items));
    }
    QString controlHint() const {
        if (paused) return state.controls.project.value(Qt::Key_Space)=="Pause" ? "Space to resume" : "F5 to resume";
        if(!source.beatmap.isEmpty() && mode==Editing)return "Click or Shift + F10 to edit the beatmap · F5 to play";
        if(!session.beatmap.isEmpty() && mode==Walking)return beat.lanes==7?"Arrows, 9, letter O and zero · Hold long notes":"Match the arrows on the gold line · Hold long notes";
        switch (mode) {
        case Editing:
            if(!selectedActor.isEmpty())return selectedActor+" selected · Actors to edit · Esc deselects · Right-click for brush pie";
            if(!armed)return "Left-click picks · Right-click or B opens brush pie · 1–8 select tiles · Shift+right-click edits · Middle-drag pans";
            if(!pendingArt.isEmpty())return QString("Tile %1 · Paint to use this artwork · Esc deselects · Right-drag erases").arg(tileId);
            if(!layer && brush=='!')return "Pit · Drag across ground to cut · Drag a pit to move · Right-click to restore · Esc cancels";
            return "Wheel zooms · Middle-drag pans · Home fits · Drag to paint or move · Right-drag erases · Esc cancels or deselects · Shift + right-click or Shift+F10 to edit";
        case Title: return "Enter to start";
        case Walking:
            if(!state.controls.bindings.isEmpty() || !state.controls.project.isEmpty()) {
                QStringList keys;
                for(auto it=state.controls.project.begin();it!=state.controls.project.end();++it)
                    keys<<game_input::keys(true).key(it.key())+" · "+it.value();
                for(auto it=state.controls.bindings.begin();it!=state.controls.bindings.end();++it)
                    keys<<(it.key()=="Center" ? "Space" : it.key())+" · "+it.value();
                return keys.join("     ")+"     F5 to pause";
            }
            if(session.goalText().isEmpty())return "Arrow keys or WASD to move · F5 to pause";
            return "Arrow keys or WASD to move · "+session.goalText()+" · F5 to pause";
        case Won: return ending.isEmpty() ? QString("All gems collected · Enter to restart") : ending+" · Enter to restart";
        }
        return {};
    }
    void begin() {
        endPan();
        cancelStroke();
        selectedCell.reset();
        session=source; mode=Title; frame=0; paused=false;
        if((route.active() || session.plain || !session.beatmap.isEmpty()) && !levelEnded)startLevel();
        if(route.active()) {
            route.initial(routeState());
            logicTimer.start();
        }
        if(!scripted)timer.start();
        update(); setFocus();
    }
    void finish() {
        route.stop();
        routeSlots.clear();
        logicTimer.stop();
        timer.stop();
        port.reset();
        tracks.stop();
        mode=Editing;
        paused=false;
        // A stopped board can outlive its level. Keep the editor draft only.
        session={};
        field={};
        beat={};
        state={};cutPlayback={};
        beforeCut={};
        items={};
        pendingStep={};
        notice.clear();
        ending.clear();
        current.clear();
        update();
    }
    void updateRules() { if (mode!=Editing) session.rules=source.rules; }
    void releaseInputs() {
        if(mode!=Walking || paused) return;
        if(route.active()) {
            // Focus loss can occur between a real key press and the next tick.
            if(!route.replaying()) {
                auto keys=state.controls.held.keys();
                for(const QJsonValue v:std::as_const(route.pending)) {
                    const auto key=game_input::keys(true).value(v["key"].toString());
                    if(v["down"].toBool()) {if(!keys.contains(key))keys.append(key);}
                    else keys.removeAll(key);
                }
                for(int key:keys)if(route.active())queueKey(key,false);
            }
            return;
        }
        if(debugger && debugger->paused) {
            beat.held=0;
            state.controls.held.clear();
            return;
        }
        for(int i=0;i<beat.lanes;i++)beat.key(i,false,[this](QString id){beatEvent(id);});
        for(const auto &name:state.controls.releaseAll()) runRules("released:"+name);
        if(mode==Won) modeChanged();
    }
    void pause() {
        releaseInputs();
        // Keep the live map, inventory and score. Only future events see new rules.
        if (paused) session.rules=source.rules;
        state.profiler.clock.invalidate();
        paused=!paused;
        if (paused) {
            if(session.beatmap.isEmpty())tracks.stop();
            else {auto frozen=state;frozen.musicPaused=true;tracks.sync(frozen);}
            logicTimer.stop();timer.stop();
        }
        else if(!scripted) { tracks.sync(state); syncTimers(); timer.start(); }
        update(); setFocus();
    }
    GameDisplay display=gameDisplays[0];
    QJsonObject inputs;
    void setTarget(const GameTarget &target) {
        display=target.display;
        inputs=target.inputs;
        settingsKey=target.settingsKey;
    }
    int scoreHeight() const { return display.height<100 ? 12 : 20; }
    QSize visibleCells() const {
        const bool play=mode==Walking || mode==Won;
        const auto &rows=mode==Editing ? source.rows : session.rows;
        const QSize map(rows.first().size(),rows.size());
        if (mode==Editing) return map;
        const auto area=display.safeArea();
        const int zoom=play ? state.motion.zoom : 100;
        // Bound the visible grid so the player remains legible at low resolutions.
        if (area.size()==QSize(320,320)) return map.boundedTo({1600/zoom,1600/zoom});
        const int cell=qMax(8,qMin(area.width(),area.height())*zoom/1600);
        return map.boundedTo({qMax(1,(area.width()-8)/cell),
                              qMax(1,(area.height()-scoreHeight()-8)/cell)});
    }
    QRect editRect(int cell, QPoint offset) const {
        const auto cells=visibleCells();
        if(!cell)cell=qMax(1,qMin((width()-24)/cells.width(),(height()-48)/cells.height()));
        const auto size=cells*cell;
        // Keep a strip reachable even after a dock resize or a large drag.
        auto origin=[](int pos,int span,int viewport) {
            const int margin=std::min({48,span,viewport/2});
            return std::clamp(pos,margin-span,viewport-margin);
        };
        return {QPoint(origin((width()-size.width())/2+offset.x(),size.width(),width()),
                       origin((height()-size.height()+16)/2+offset.y(),size.height(),height())),size};
    }
    QRect mapRect() const {
        const auto cells=visibleCells();
        if (mode!=Editing) {
            const QRect area=display.safeArea().adjusted(4,scoreHeight()+4,-4,-4);
            const int cell=qMin(area.width()/cells.width(),area.height()/cells.height());
            QRect result(QPoint(),cells*cell);
            result.moveCenter(area.center());
            return result;
        }
        return editRect(qRound(editCell),editOffset);
    }
    bool canNavigate(bool dragging=false) const {
        return mode==Editing && source.beatmap.isEmpty() && !painting && (dragging || !panFrom);
    }
    void navigate(double factor, QPointF anchor, QPoint pan={}) {
        if(!canNavigate(!pan.isNull()))return;
        if(factor==0) {
            editCell=0;
            editOffset={};
        } else {
            const auto before=mapRect();
            const int cell=before.width()/visibleCells().width();
            if(!editCell)editCell=cell;
            // Retain fractional trackpad steps, but draw and hit-test whole pixels.
            if(factor!=1) {
                const int limit=qMax(192,editRect(0,{}).width()/visibleCells().width());
                editCell=std::clamp(editCell*factor,1.,double(limit));
                if(factor>=1.25 && qRound(editCell)==cell && cell<limit)editCell=cell+1;
                if(factor<=.8 && qRound(editCell)==cell && cell>1)editCell=cell-1;
            }
            const int next=qRound(editCell);
            const QPoint target=before.topLeft()+pan+
                ((anchor-before.topLeft())*(1.-double(next)/cell)).toPoint();
            const QPoint center=editRect(next,{}).topLeft();
            editOffset=editRect(next,target-center).topLeft()-center;
        }
        update();
    }
    void endPan() {
        if(!panFrom)return;
        panFrom.reset();
        unsetCursor();
    }
    void sourceChanged() {
        if(painting && source.json()!=baseMap)cancelStroke();
    }
  protected:
    void paintEvent(QPaintEvent *event) override {
        QPainter p(this);
        p.fillRect(rect(),ink);
        if(mode==Editing && !source.beatmap.isEmpty()) {
            rhythm::Run preview;preview.start(source);
            if(preview.notes.isEmpty()) {
                p.setPen(QColor("#49e3cf"));
                p.drawText(rect(),Qt::AlignCenter,"Empty beatmap\nClick or press Shift+F10 to draw notes");
                return;
            }
            preview.now=qMax(0,preview.notes.first().time-400);
            int size=qMin(width(),height());
            p.translate((width()-size)/2,(height()-size)/2);
            preview.draw(p,source,size,size,false,false);
            return;
        }
        if (mode==Editing) { drawBoard(p,event->region()); drawBrush(p); return; }
        if(mode==Walking && !paused)state.profiler.frame();
        QImage frame(display.size(),QImage::Format_RGB32);
        frame.fill(session.plain || display.monochrome() ? Qt::black : ink);
        QPainter game(&frame);
        auto font=this->font();
        font.setPixelSize(display.height<100 ? 8 : 12);
        game.setFont(font);
        if(!session.beatmap.isEmpty() && mode!=Title) {
            beat.draw(game,session,frame.width(),frame.height(),paused,mode==Won,score);
        } else drawBoard(game);
        game.end();
        display.present(p,rect(),frame);
    }
    // Keep the stepped wave fronts in sync with _paint_pulse in tile_app.py.
    static constexpr int pulseDuration=780;
    void drawPulse(QPainter &p,QPoint playerTop,int cell) const {
        const auto center=playerTop+QPoint(cell/2,cell/2);
        const int u=qMax(1,cell/8),edge=qMax(1,u/3);
        for(int i=0;i<3;++i) {
            const int age=pulseDuration-pulseMs-i*150;
            if(age<0 || age>=480)continue;
            const int r=cell*3/4+age*cell/320,h=u+age*cell/1600;
            for(int side:{-1,1}) {
                const int x=center.x()+side*r-u/2,y=center.y();
                for(int pad:{edge,0}) {
                    const auto ink=::palette[pad ? 4 : i==1 ? 2 : 1];
                    auto bar=[&](int dx,int dy,int height) {
                        p.fillRect(x-side*dx-pad,y+dy-pad,u+2*pad,height+2*pad,ink);
                    };
                    bar(0,-h,2*h);
                    bar(u,-h-u,u);
                    bar(u,h,u);
                    bar(2*u,-h-2*u,u);
                    bar(2*u,h+u,u);
                }
            }
        }
    }
    void drawCombat(QPainter &p,QPoint base,int cell,int endMs) const {
        const int u=qMax(1,cell/8);
        auto pixel=[&](QPointF pos){return base+(pos*cell).toPoint()+QPoint(cell/2,cell/2);};
        auto burst=[&](QPoint c,int age,int duration,int size) {
            const int r=u+size*age/duration, w=qMax(1,2*u*(duration-age)/duration);
            for(int i=0;i<9;++i) {
                if(i==4)continue;
                const int dx=i%3-1,dy=i/3-1;
                QPoint pt=c+QPoint(dx*r,dy*r+r*age/(2*duration));
                p.fillRect(pt.x()-w/2,pt.y()-w/2,w,w,::palette[i%2?1:2]);
            }
        };
        const auto &f=state.motion.flight;
        if(endMs<800) {
            if(failed) {
                if(endMs<380)burst(pixel(actorPoint()),endMs,380,cell);
            } else {
                const auto c=pixel(QPointF(f.area.topLeft())+f.displacement()+QPointF((f.area.width()-1)*.5,(f.area.height()-1)*.5));
                burst(c,endMs,800,cell*2);
                if(endMs>=240)burst(c-QPoint(cell/2,cell/2),endMs-240,560,cell);
            }
            return;
        }
        if(combat.popMs) {
            const auto c=pixel(combat.pop);
            if(combat.popMs>260)sprite(p,QRect(c.x()-cell/2,c.y(),cell,cell/2),combat.pixels);
            burst(c,380-combat.popMs,380,cell);
        }
        for(const auto &a:session.actors)if(combat.charging(a.name)) {
            const auto c=pixel(TileCombat::origin(a,f));
            auto g=combat.shooters.constFind(a.name);
            const int color=g->charge/85%2?1:2;
            for(int side:{-1,1}) {
                const auto x=c.x()+side*5*u-u;
                p.fillRect(x-1,c.y()-u-1,2*u+2,2*u+2,::palette[4]);
                p.fillRect(x,c.y()-u,2*u,2*u,::palette[color]);
            }
            p.fillRect(c.x()-u,c.y()-8*u,2*u,3*u,::palette[color]);
        }
        for(const auto &shot:combat.shots)if(shot.life) {
            const auto c=pixel(shot.pos);
            if(shot.sprite)sprite(p,QRect(c.x()-cell/4,c.y()-cell/4,cell/2,cell/2),session.art[5+shot.sprite]);
            else {
                p.fillRect(c.x()-2*u,c.y()-2*u,4*u,4*u,::palette[4]);
                p.fillRect(c.x()-2*u,c.y()-u,4*u,2*u,::palette[2]);
                p.fillRect(c.x()-u,c.y()-2*u,2*u,4*u,::palette[2]);
                p.fillRect(c.x()-u,c.y()-u,2*u,2*u,::palette[1]);
            }
        }
    }
    void drawBoard(QPainter &p,const QRegion &dirty={}) {
        const auto &game=mode==Editing ? (painting ? *painting : source) : session;
        const auto &rows=mode==Walking || mode==Won ? field : game.rows;
        const auto map=mapRect();
        const QSize cells=visibleCells();
        const int cell=map.width()/cells.width();
        const bool gray=mode!=Editing && display.levels;
        const QSize bounds(int(rows.first().size()),int(rows.size()));
        const auto &motion=state.motion;
        const int endMs=mode==Won && finale.isValid() ? int(qMin<qint64>(800,finale.elapsed())) : 800;
        const bool dying=endMs<800;
        const bool platform=(mode==Walking || dying) && motion.physics;
        auto start=motion.origin(player,bounds,cells);
        QPoint scroll=start*cell;
        if(platform) {
            auto view=camera;
            if(!view.tracking) view.advance(actorPoint(),bounds,cells,0);
            auto pos=motion.follow ? view.position :
                motion.focus-QPointF(cells.width()/2,cells.height()/2);
            const int shake=motion.shake ? ((motion.shake/40)%2 ? motion.power : -motion.power) : 0;
            scroll=(pos*cell).toPoint()+QPoint(shake,-shake)*cell;
            scroll.setX(std::clamp(scroll.x(),0,(bounds.width()-cells.width())*cell));
            scroll.setY(std::clamp(scroll.y(),0,(bounds.height()-cells.height())*cell));
            start={scroll.x()/cell,scroll.y()/cell};
            p.save();
            p.setClipRect(map,Qt::IntersectClip);
        }
        const QPoint inset=scroll-start*cell;
        QRect visible(start,cells+QSize(inset.x()!=0,inset.y()!=0));
        if(mode==Editing) {
            // The score strip can change independently of the painted segment.
            const auto part=dirty.intersected(map.adjusted(-2,-2,2,2)).boundingRect();
            const auto clip=part.adjusted(-2,-2,2,2).intersected(map);
            auto at=[&](QPoint pt) {
                const auto d=pt-map.topLeft();
                return start+QPoint(d.x()/cell,d.y()/cell);
            };
            visible=part.isEmpty() || clip.isEmpty() ? QRect() : QRect(at(clip.topLeft()),at(clip.bottomRight()));
        }
        const bool scenery=platform && (motion.backgroundSpeed!=100 || motion.rain);
        if(scenery) {
            const int dx=scroll.x()*motion.backgroundSpeed/100;
            const int end=(dx+map.width()+cell-1)/cell;
            for(int y=visible.top();y<=visible.bottom();++y) for(int x=dx/cell;x<end;++x) {
                QRect r(map.x()+x*cell-dx,map.y()+y*cell-scroll.y(),cell,cell);
                p.fillRect(r,gray || game.plain ? QColor(Qt::black) : (x+y)%2 ? floorA : floorB);
                const int id=game.tileAt(0,x,y);
                if(id>0)sprite(p,r,game.art[5+id]);
            }
            for(int i=0;i<motion.rain;++i) {
                const int x=(i*83+i*i*7)%map.width();
                const int y=(i*47+state.windPhase*map.height()/720)%map.height();
                p.fillRect(map.left()+x,map.top()+y,1,qMax(2,cell/4),gray ? Qt::white : QColor("#478baf"));
            }
        }
        for (int y=visible.top();y<=visible.bottom();++y) for (int x=visible.left();x<=visible.right();++x) {
            QRect r(map.x()+(x-start.x())*cell,map.y()+(y-start.y())*cell,cell,cell);
            r.translate(-inset);
            const auto tile=rows[y][x];
            if (mode == Editing && (shading == ViewportShading::Solid || shading == ViewportShading::Wireframe)) {
                const bool wire = shading == ViewportShading::Wireframe;
                const QColor edge = tile == '#' ? cap : floorB;
                p.setPen(edge);
                p.setBrush(wire ? ink : tile == '#' ? wall : floorA);
                p.drawRect(r.adjusted(0,0,-1,-1));
                if (tile == 'P' || tile == '*') {
                    const QColor color = tile == 'P' ? ::palette[3] : ::palette[2];
                    p.setPen(color);
                    p.setBrush(wire ? QBrush(Qt::NoBrush) : QBrush(color));
                    const QRect mark = r.adjusted(cell/4,cell/4,-cell/4,-cell/4);
                    if (tile == 'P') p.drawEllipse(mark);
                    else p.drawPolygon(QPolygon{{mark.center().x(),mark.top()}, {mark.right(),mark.center().y()},
                                                {mark.center().x(),mark.bottom()}, {mark.left(),mark.center().y()}});
                }
                continue;
            }
            if(!scenery)p.fillRect(r,gray || (game.plain && mode!=Editing) ? QColor(Qt::black) : (x+y)%2 ? floorA : floorB);
            auto marker=[&](const QString &pixels,const QString &label) {
                if(mode!=Editing || !game.plain || pixels!=QString(64,'0'))return;
                p.save();
                p.setPen(QPen(QColor("#78cfb4"),1,Qt::DashLine));
                p.drawRect(r.adjusted(2,2,-3,-3));
                p.drawText(r,Qt::AlignCenter,label);
                p.restore();
            };
            auto art=[&](int layerIndex){
                int tile=game.tileAt(layerIndex,x,y);
                if(tile>0) {
                    sprite(p,r,game.art[5+tile]);
                    if(layerIndex+1==layer)marker(game.art[5+tile],QString::number(tile));
                }
            };
            if(!scenery)art(0);
            if (tile=='#') {
                p.fillRect(r.adjusted(1,1,-1,-1),gray ? QColor("#aaaaaa") : wall);
                p.fillRect(r.x()+1,r.y()+1,cell-2,std::max(1,cell/8),gray ? Qt::white : cap);
            }
            if (tile=='*') {
                sprite(p,r,game.frames[2+frame]);
                marker(game.frames[2+frame],"*");
            }
            if (!platform && ((mode==Editing || mode==Title) ? tile=='P' : player==QPoint(x,y)))
            {
                auto pixels=mode==Walking && clipFrame>=0 ? game.playerFrame(clipFrame) : game.frames[frame];
                sprite(p,r,pixels.size()==64 ? pixels : game.frames[0]);
                marker(pixels,"P");
            }
            if(!platform) art(1);
            if(mode==Editing && game.cell(2,x,y)=='#') {
                p.fillRect(r,QColor(245,97,102,100));
                p.setPen(QColor("#fd8888"));p.drawLine(r.topLeft(),r.bottomRight());
            }
            if (mode == Editing && shading == ViewportShading::TexturedEdges) {
                p.setPen(cap); p.setBrush(Qt::NoBrush);
                p.drawRect(r.adjusted(0,0,-1,-1));
            }
        }
        auto drawParts=[&](bool flying,QPoint base) {
            for(auto it=game.uses.begin();it!=game.uses.end();++it) {
                const auto anchor=TileGame::offset(it.value());
                const bool carried=platform && it.value().toObject()["actor"].toBool() && motion.flight.carries(anchor,"still");
                if(carried!=flying)continue;
                auto src=game.spriteSource(it.key());
                for(QJsonValue part:src["parts"].toArray()) {
                    auto pt=anchor+TileGame::offset(part);
                    if(!flying && mode!=Editing && pt==player)continue;
                    sprite(p,QRect(base+pt*cell,QSize(cell,cell)),part["pixels"].toString());
                }
                if(mode==Editing) {
                    p.setBrush(Qt::NoBrush);
                    p.setPen(QPen(QColor("#75e5c4"),2));
                    p.drawRect(QRect(base+anchor*cell,QSize(cell,cell)).adjusted(1,1,-1,-1));
                    p.setPen(QPen(QColor("#ffce6b"),2,Qt::DashLine));
                    for(QJsonValue a:src["areas"].toArray()) {
                        const auto pt=anchor+TileGame::offset(a);
                        QRect box(base+pt*cell,QSize(a["w"].toInt()*cell,a["h"].toInt()*cell));
                        p.drawRect(box.adjusted(1,1,-2,-2));
                    }
                }
            }
        };
        if(platform) {
            const QPoint base=map.topLeft()-scroll;
            const auto &f=motion.flight;
            if(!f.area.isEmpty() && (!dying || failed || (endMs<360 && endMs/70%2==0))) {
                auto drift=f.displacement();
                drift.ry()-=(1.-std::abs(f.phase-480)/480.)*.18;
                const auto origin=base+(drift*cell).toPoint();
                drawParts(true,origin);
                for(const auto &a:game.actors) if(!game.uses.contains(a.name) && f.carries(a.position,a.behavior))
                    sprite(p,QRect(origin+a.position*cell,QSize(cell,cell)),a.pixels);
                // Bend the two halves of the foreground about the centre.
                const double centre=f.area.x()+f.area.width()*.5;
                for(int x=f.area.left();x<=f.area.right();++x) {
                    const int y=f.area.top(), tile=game.tileAt(1,x,y);
                    if(tile<1)continue;
                    const double slope=(x<centre ? -1 : 1)*f.flap()*.19;
                    p.save();
                    p.translate(origin+QPoint(x,y)*cell);
                    p.translate(0,(x-centre)*cell*slope);
                    p.shear(0,slope);
                    sprite(p,QRect(0,0,cell,cell),game.art[5+tile]);
                    p.restore();
                }
            }
            for(const auto &post:motion.posts) {
                if(!visible.contains(post))continue;
                const auto pt=base+post*cell;
                const int u=qMax(1,cell/8),x=pt.x(),y=pt.y()+cell-12*u;
                const auto prior=property("retryPost");
                const bool lit=prior.isValid() && prior.toPoint().x()>=post.x();
                const QColor dark("#101021");
                p.fillRect(x+u,y,2*u,12*u,dark);
                p.fillRect(x,y+11*u,4*u,u,dark);
                p.fillRect(x+u,y+u,7*u,6*u,dark);
                p.fillRect(x+u,y,u,u,Qt::white);
                if(lit) {
                    p.fillRect(x+2*u,y+2*u,5*u,4*u,QColor("#34e878"));
                    for(int i=0;i<5;++i)p.fillRect(x+(2+i)*u,y+(5-qAbs(i-2))*u,u,u,Qt::white);
                } else {
                    for(int i=0;i<3;++i)for(int j=0;j<2;++j)
                        if((i+j)%2==0)p.fillRect(x+(2+2*i)*u,y+(2+2*j)*u,2*u,2*u,Qt::white);
                    p.fillRect(x+u,y+7*u,2*u,u,QColor("#ffcc88"));
                }
            }
            const auto pixels=clipFrame>=0 ? game.playerFrame(clipFrame) : game.frames[frame];
            const auto playerTop=base+(actorPoint()*cell).toPoint();
            if(pulseMs && !dying)drawPulse(p,playerTop,cell);
            if(dying && failed) {
                // A short hop followed by a fall. The simulation has already stopped.
                const double t=endMs/800.;
                const int drop=player.y()==field.size()-1 ? int(3*t*cell) : int((12*t*t-8*t)*cell);
                sprite(p,QRect(playerTop+QPoint(0,drop),QSize(cell,cell)),game.frames[0]);
            } else sprite(p,QRect(playerTop,QSize(cell,cell)),pixels.size()==64 ? pixels : game.frames[0]);
            for(int y=visible.top();y<=visible.bottom();++y) for(int x=visible.left();x<=visible.right();++x) {
                if(y==f.area.top() && f.area.contains(x,y)) continue;
                const int tile=game.tileAt(1,x,y);
                if(tile>0) sprite(p,QRect(base+QPoint(x,y)*cell,QSize(cell,cell)),game.art[5+tile]);
            }
        }
        drawParts(false,map.topLeft()-scroll);
        for(const auto &a:game.actors) {
            if(game.uses.contains(a.name))continue;
            if(platform && motion.flight.carries(a.position,a.behavior)) continue;
            if(a.defeated() || (mode!=Editing && a.position==player && !(motion.stomp && a.enemy())))continue;
            const auto pt=a.position-start;
            const auto offset=platform ? (a.glide*cell).toPoint() : QPoint();
            const QRect box(map.topLeft()+pt*cell-inset+offset,QSize(cell,cell));
            if(!map.intersects(box))continue;
            sprite(p,box,a.pixels);
            if(a.stunMs) {
                const int u=qMax(1,cell/8);
                p.fillRect(box.left()+u,box.top()-u*2,2*u,u,::palette[7]);
                p.fillRect(box.left()+5*u,box.top()-u*2,2*u,u,::palette[7]);
            }
            if(mode==Editing) {
                p.setPen(a.damage?QColor("#fa847d"):QColor("#64dfc7"));
                p.setBrush(Qt::NoBrush);
                p.drawRect(box.adjusted(0,0,-1,-1));
            }
        }
        if(mode==Editing) {
            p.save();
            for(const auto &pit:game.pits) {
                QRect cut(map.topLeft()+QPoint(pit.x,pit.y)*cell,QSize(pit.width()*cell,cell));
                p.fillRect(cut,QColor(217,70,62,68));
                p.setPen(QPen(QColor("#ff9385"),2,Qt::DashLine));
                p.setBrush(Qt::NoBrush);
                p.drawRect(cut.adjusted(1,1,-2,-2));
                p.setPen(QPen(QColor("#ffb5a7"),2));
                auto c=cut.center();
                int r=qMax(2,cell/6);
                p.drawLine(c+QPoint(-r,-r),c+QPoint(0,r));
                p.drawLine(c+QPoint(0,r),c+QPoint(r,-r));
            }
            for(const auto &a:game.actors)if(a.behavior=="ground") {
                auto [left,right]=game.groundRange(a.position);
                if(left<0)continue;
                QPoint l=map.topLeft()+QPoint(left,a.position.y())*cell+QPoint(cell/4,cell-4);
                QPoint r=l+QPoint((right-left)*cell+cell/2,0);
                p.setPen(QPen(QColor("#302236"),4));
                p.drawLine(l,r);
                for(auto at:{l,r})p.drawLine(at,at-QPoint(0,qMax(3,cell/4)));
                p.setPen(QPen(QColor("#fff27c"),2,Qt::DashLine));
                p.drawLine(l,r);
                p.setPen(QPen(QColor("#fff27c"),2));
                for(auto at:{l,r})p.drawLine(at,at-QPoint(0,qMax(3,cell/4)));
            }
            p.restore();
        }
        if(platform) {
            drawCombat(p,map.topLeft()-scroll,cell,endMs);
            p.restore();
        }
        p.setPen(Qt::white);
        const auto area=display.safeArea();
        if (mode==Editing || mode==Walking) {
            const auto bar=mode==Editing ? QRect(map.x(),map.y()-30,map.width(),24)
                       .intersected(rect().adjusted(12,0,-12,0)) :
                       QRect(area.x(),area.y(),area.width(),scoreHeight());
            auto text=mode==Editing ? QString("%1  ·  %2 × %3 tiles  ·  %4").arg(game.title).arg(rows.first().size()).arg(rows.size())
                       .arg(game.rulesGoal ? (game.goalText().isEmpty()?QString("Rules"):game.goalText()) : QString("%1 gems").arg(game.gemCount())) :
                       !notice.isEmpty() && noticeTime.elapsed()<2500 ? notice : scoreText(true);
            if(platform)for(const auto &point:motion.posts) {
                const auto active=property("retryPost");
                if(point.x()>player.x() && point.x()<=player.x()+4 && (!active.isValid() || point.x()>active.toPoint().x()))
                    text="CHECKPOINT";
            }
            p.drawText(bar,mode==Editing ? Qt::AlignVCenter : Qt::AlignCenter,
                       p.fontMetrics().elidedText(text,Qt::ElideRight,bar.width()));
        }
        if (!paused && mode==Walking) drawWidgets(p,area,state,items,true);
        if (!paused && mode==Walking && !state.dialogue.isEmpty()) drawDialogue(p,area,state);
        if (mode==Title || (mode==Won && !dying) || paused) {
            p.fillRect(QRect(QPoint(),display.size()),QColor(11,26,32,240));
            QFont large=p.font(); large.setBold(true);
            p.setFont(large);
            const QString title=paused ? "Paused" : mode==Won ? (ending.isEmpty() ? QString("All gems collected") : ending) : game.title;
            const int dy=qMin(28,area.height()/4);
            auto caption=[&](int row,const QString &text) {
                QRect line(area.left(),area.center().y()+row*dy-dy/2,area.width(),dy);
                p.drawText(line,Qt::AlignCenter,p.fontMetrics().elidedText(text,Qt::ElideRight,line.width()));
            };
            caption(-1,title);
            large.setBold(false); p.setFont(large);
            if (!paused) caption(0,mode==Won ? scoreText(false) : game.goalText());
            caption(1,paused ? (state.controls.project.value(Qt::Key_Space)=="Pause" ? "Space to resume" : "F5 to resume") : mode==Title ? "Enter to start" : levelEnded ? "Enter to continue" : "Enter to restart");
        }
    }
    QChar mark() const {
        if(strokeButton==Qt::RightButton)return '.';
        if(!layer)return brush;
        return layer==3 ? QChar('#') : TileGame::tileMark(tileId);
    }
    QString brushIssue(QPoint cell) const {
        const auto &game=painting?*painting:source;
        if(pitStart)return moveIssue;
        if(!layer && brush=='!')return {};
        if(!layer && game.rows[cell.y()][cell.x()]=='P' && mark()!='P')return "Move Player start first";
        if(layer==2 && game.linkedTile(cell))return "Move or ungroup the composite first.";
        if(!moving.isEmpty())return moveIssue;
        return tilePaintIssue(game,layer,cell.x(),cell.y(),mark());
    }
    void drawBrush(QPainter &p) const {
        const auto map=mapRect();
        const int unit=map.width()/source.rows.first().size();
        auto box=[=](QPoint cell){return QRect(map.topLeft()+cell*unit,QSize(unit,unit)).adjusted(1,1,-1,-1);};
        if(selectedCell && map.contains(box(*selectedCell)))canvas_feedback::border(p,box(*selectedCell));
        if(dropCell) {
            canvas_feedback::destination(p,box(*dropCell),true,dropIssue.isEmpty());
            if(!dropIssue.isEmpty())canvas_feedback::hint(p,rect(),box(*dropCell).center(),dropIssue,false);
            return;
        }
        if(!pointer || (!armed && moving.isEmpty()))return;
        if(!map.contains(*pointer)) {
            if(painting)canvas_feedback::hint(p,rect(),*pointer,"Move inside the map",false);
            return;
        }
        const auto pos=*pointer-map.topLeft();
        const QPoint cell(pos.x()/unit,pos.y()/unit);
        const auto issue=brushIssue(cell);
        if(!painting && issue.isEmpty() && (layer==1 || layer==2)) {
            p.save();
            p.setOpacity(.75);
            sprite(p,box(cell),pendingArt.isEmpty()?tile_library::pixels(source,tileId):pendingArt);
            p.restore();
        }
        canvas_feedback::destination(p,box(cell),true,issue.isEmpty());
        if(!issue.isEmpty())canvas_feedback::hint(p,rect(),*pointer,issue,false);
        else if(pitStart && !pitReview.isEmpty())canvas_feedback::hint(p,rect(),*pointer,pitReview,true);
        else if(!layer && brush=='!') {
            const bool existing=source.pitAt(cell)>=0;
            canvas_feedback::hint(p,rect(),*pointer,existing?"Drag to move · Right-click to restore":source.blocked(cell)?"Drag to cut a pit":"Drag over an existing gap to adopt",true);
        }
    }
    void cancelStroke() {
        pickOrigin.reset();pitStart.reset();pitReview.clear();moving.clear();moveIssue.clear();
        painting.reset();baseMap={};previous.reset();pointer.reset();
        stroke=false;strokeButton=Qt::NoButton;update();
    }
    const tile_library::Drag *tileDrag(const QDropEvent *e) const {
        auto *drag=dynamic_cast<const tile_library::Drag*>(e->mimeData());
        if(!drag || drag->owner!=parentWidget() || !canNavigate() || !tile_library::valid(drag->art))return nullptr;
        if(drag->slot && (drag->slot<1 || drag->slot>TileGame::maxTiles || tile_library::pixels(source,drag->slot)!=drag->art))return nullptr;
        return drag;
    }
    void dragEnterEvent(QDragEnterEvent *e) override {
        if(tileDrag(e))e->acceptProposedAction();
    }
    void dragMoveEvent(QDragMoveEvent *e) override {
        dropCell.reset();
        if(dropTile(e,false))e->acceptProposedAction();
        else e->ignore();
        update();
    }
    void dragLeaveEvent(QDragLeaveEvent *) override {
        dropCell.reset();
        update();
    }
    void dropEvent(QDropEvent *e) override {
        dropCell.reset();
        update();
        if(dropTile(e,true))e->acceptProposedAction();
    }
    bool dropTile(QDropEvent *e,bool commit) {
        const auto *drag=tileDrag(e);
        const auto pixel=e->position().toPoint();
        const auto map=mapRect();
        if(!drag || !map.contains(pixel))return false;
        const int unit=map.width()/source.rows.first().size();
        const auto d=pixel-map.topLeft();
        const QPoint cell(d.x()/unit,d.y()/unit);
        const int paintLayer=layer==2?2:1;
        if(!commit)dropCell=cell;
        dropIssue=tilePaintIssue(source,paintLayer,cell.x(),cell.y(),'1');
        if(paintLayer==2 && source.linkedTile(cell))dropIssue="Move or ungroup the composite first.";
        if(!dropIssue.isEmpty())return false;
        auto *owner=static_cast<TileWorkspace*>(parentWidget());
        QJsonObject choice=drag->slot?QJsonObject{{"slot",drag->slot}}:QJsonObject{{"pixels",drag->art}};
        if(!drag->slot && pendingArt==drag->art) {
            choice["slot"]=tileId;
            choice["replace"]=true;
        }
        const auto result=owner->selectBrush(choice,!commit);
        if(result.contains("error")) {
            dropIssue="No free slots. Click the tile to choose a replacement.";
            return false;
        }
        if(commit) {
            setFocus();
            strokeButton=Qt::LeftButton;
            painting=source;
            baseMap=source.json();
            paintTile(pixel);
            completeStroke();
        }
        return true;
    }
    void leaveEvent(QEvent *) override {pointer.reset();update();}
    void wheelEvent(QWheelEvent *e) override {
        if(mode!=Editing || !source.beatmap.isEmpty())return QWidget::wheelEvent(e);
        if(canNavigate()) {
            pointer=e->position().toPoint();
            navigate(view_nav::magnification(*e),e->position());
        }
        e->accept();
    }
    void mousePressEvent(QMouseEvent *e) override {
        if(mode!=Editing || panFrom)return;
        if(e->button()==Qt::MiddleButton) {
            if(canNavigate()) {
                setFocus();
                panFrom=e->pos();
                pointer.reset();
                setCursor(Qt::ClosedHandCursor);
                update();
            }
            return;
        }
        cancelStroke();
        if(!source.beatmap.isEmpty() && editBeat) {editBeat();return;}
        if (brushPie && e->button()==Qt::RightButton && e->modifiers().testFlag(Qt::ShiftModifier)) {
            contextAt(e->pos()); return;
        }
        if(!armed && e->button()==Qt::RightButton && brushPie) {
            brushPie(e->globalPosition().toPoint());
            return;
        }
        if ((e->button()!=Qt::LeftButton && e->button()!=Qt::RightButton) || !mapRect().contains(e->pos()))return;
        if(!armed && e->button()==Qt::LeftButton)pickOrigin=e->pos();
        setFocus();
        strokeButton=e->button();
        if(armed && !layer && brush=='!') {
            const auto d=e->pos()-mapRect().topLeft();
            int unit=mapRect().width()/source.rows.first().size();
            pitStart=QPoint(d.x()/unit,d.y()/unit);
        } else if(layer==0 && strokeButton==Qt::LeftButton) {
            const auto hits=compositesUnder(e->pos());
            if(hits.size()>1) {contextAt(e->pos());return;}
            if(hits.size()==1) {
                moving=hits.first();
                const auto d=e->pos()-mapRect().topLeft();
                int unit=mapRect().width()/source.rows.first().size();
                grab=QPoint(d.x()/unit,d.y()/unit)-TileGame::offset(source.uses.value(moving));
            }
        }
        if(!armed && moving.isEmpty())return;
        painting=source;
        baseMap=source.json();
        pointer=e->pos();
        paintTile(e->pos());
        update();
    }
    void mouseMoveEvent(QMouseEvent *e) override {
        if(mode!=Editing)return;
        if(panFrom) {
            navigate(1,{},e->pos()-*panFrom);
            panFrom=e->pos();
            return;
        }
        const auto map=mapRect();
        const int unit=map.width()/source.rows.first().size();
        auto ordinary=[&](QPoint pt) {
            if(!map.contains(pt))return false;
            const auto d=pt-map.topLeft();
            return brushIssue({d.x()/unit,d.y()/unit}).isEmpty();
        };
        // Hints extend beyond the cell. Moving P also erases a distant start.
        const bool drag=painting && e->buttons().testFlag(strokeButton);
        const auto old=pointer;
        const bool local=old && ordinary(*old) && !(drag && mark()=='P');
        pointer=e->pos();
        if(drag)paintTile(*pointer);
        if(pitStart || !moving.isEmpty() || !local || !ordinary(*pointer) || (drag && (layer==0 || layer==3))) { update(); return; }
        const int pad=unit+3;
        update(QRect(*old,*pointer).normalized().adjusted(-pad,-pad,pad,pad));
        if(drag && !layer)update(QRect(map.x(),map.y()-30,map.width(),24));
    }
    void mouseReleaseEvent(QMouseEvent *e) override {
        if(e->button()==Qt::MiddleButton) {endPan();return;}
        if(pickOrigin && e->button()==Qt::LeftButton) {
            const auto cell=cellAt(e->pos());
            if(cell==cellAt(*pickOrigin) && (e->pos()-*pickOrigin).manhattanLength()<QApplication::startDragDistance()) {
                cancelStroke();
                static_cast<TileWorkspace*>(parentWidget())->pickCell(cell);
                return;
            }
            pickOrigin.reset();
        }
        if(!painting || e->button()!=strokeButton)return;
        if(pitStart || previous || !moving.isEmpty())paintTile(e->pos());
        completeStroke();
    }
    void completeStroke() {
        if(stroke && source.json()==baseMap && painting->json()!=baseMap) {
            if(pitStart || !moving.isEmpty()) {
                applyTileDraft(*painting,true);
            } else {
                if(record)record();
                source=std::move(*painting);
            }
            selectedCell=previous;
            cancelStroke();
            if(edited)edited();
        } else cancelStroke();
    }
    void contextMenuEvent(QContextMenuEvent *e) override {
        if (mode == Editing && brushPie && e->reason() == QContextMenuEvent::Keyboard) {
            contextAt(shortcutPoint());
            e->accept();
        } else QWidget::contextMenuEvent(e);
    }
    bool event(QEvent *e) override {
        if(e->type()==QEvent::WindowDeactivate) releaseInputs();
        if(panFrom && (e->type()==QEvent::Hide || e->type()==QEvent::WindowDeactivate || e->type()==QEvent::UngrabMouse))
            endPan();
        if(canNavigate() && (e->type()==QEvent::ShortcutOverride || e->type()==QEvent::KeyPress)) {
            auto *key=static_cast<QKeyEvent*>(e);
            const auto mods=key->modifiers() & ~Qt::KeypadModifier;
            if(!mods || (mods==Qt::ShiftModifier && key->key()==Qt::Key_Plus)) {
                double factor=1;
                QPoint pan;
                switch(key->key()) {
                case Qt::Key_Home: factor=0;break;
                case Qt::Key_Plus: case Qt::Key_Equal: factor=1.25;break;
                case Qt::Key_Minus: factor=.8;break;
                case Qt::Key_Left: pan={64,0};break;
                case Qt::Key_Right: pan={-64,0};break;
                case Qt::Key_Up: pan={0,64};break;
                case Qt::Key_Down: pan={0,-64};break;
                }
                if(factor!=1 || !pan.isNull()) {
                    if(e->type()==QEvent::KeyPress)navigate(factor,rect().center(),pan);
                    e->accept();
                    return true;
                }
            }
        }
        if((painting || pickOrigin) && (e->type()==QEvent::Hide || e->type()==QEvent::WindowDeactivate))cancelStroke();
        if(brushPie && canNavigate() && !pickOrigin && (e->type()==QEvent::ShortcutOverride || e->type()==QEvent::KeyPress)) {
            auto *key=static_cast<QKeyEvent*>(e);
            const int k=key->key();
            if(!(key->modifiers() & ~Qt::KeypadModifier) && (k==Qt::Key_B || k==Qt::Key_I || (k>=Qt::Key_1 && k<=Qt::Key_8))) {
                if(e->type()==QEvent::KeyPress && !key->isAutoRepeat()) {
                    auto *owner=static_cast<TileWorkspace*>(parentWidget());
                    if(k==Qt::Key_B)brushPie(mapToGlobal(shortcutPoint()));
                    else if(k==Qt::Key_I)owner->pickCell(cellAt(shortcutPoint()));
                    else owner->selectBrush({{"slot",k-Qt::Key_0}});
                }
                e->accept();
                return true;
            }
        }
        if((painting || pickOrigin) && (e->type()==QEvent::ShortcutOverride || e->type()==QEvent::KeyPress) &&
           static_cast<QKeyEvent*>(e)->key()==Qt::Key_Escape) {
            if(e->type()==QEvent::KeyPress)cancelStroke();
            e->accept();
            return true;
        }
        if(route.active() && (e->type()==QEvent::KeyPress || e->type()==QEvent::KeyRelease)) {
            auto *key=static_cast<QKeyEvent*>(e);
            if(!key->isAutoRepeat())queueKey(key->key(),e->type()==QEvent::KeyPress);
            e->accept();
            return true;
        }
        if(mode==Walking && (e->type()==QEvent::ShortcutOverride || e->type()==QEvent::KeyPress)) {
            auto *key=static_cast<QKeyEvent*>(e);
            const bool mapped=state.controls.mapped(key->key()) ||
                              (!session.beatmap.isEmpty() && rhythm::keyLane(key->key(),beat.lanes)>=0);
            if(mapped && (!paused || state.controls.project.value(key->key())=="Pause")) {
                if(e->type()==QEvent::KeyPress) keyPressEvent(key);
                e->accept();
                return true;
            }
        }
        return QWidget::event(e);
    }
    void keyPressEvent(QKeyEvent *e) override {
        if (mode == Editing && brushPie && (e->key() == Qt::Key_Menu ||
            (e->key() == Qt::Key_F10 && e->modifiers() == Qt::ShiftModifier))) {
            if (!e->isAutoRepeat()) contextAt(shortcutPoint());
            e->accept();
            return;
        }
        if (mode==Walking && state.controls.project.value(e->key())=="Pause") {
            if(!e->isAutoRepeat()) { pause(); modeChanged(); }
            e->accept();
            return;
        }
        if (mode==Editing || paused) { QWidget::keyPressEvent(e); return; }
        if (mode!=Walking && (e->key()==Qt::Key_Return || e->key()==Qt::Key_Enter || e->key()==Qt::Key_Space)) {
            if (e->isAutoRepeat()) return;
            if (mode==Won && levelEnded) levelEnded(failed);
            else startLevel();
            return;
        }
        if (mode!=Walking) return;
        if(!session.beatmap.isEmpty()){beatKey(e,true);return;}
        if(!state.room.cut.isEmpty()) {
            if(!e->isAutoRepeat() && (e->key()==Qt::Key_Return || e->key()==Qt::Key_Enter)) stepCut(0,true);
            e->accept();return;
        }
        if (!state.dialogue.isEmpty()) {
            if (state.dialogueKey(e->key(),e->isAutoRepeat())) {
                runRules(state.answer());
                resumeStep();
            }
            if (mode==Won) modeChanged();
            update();return;
        }
        if(state.controls.mapped(e->key())) {
            if(e->isAutoRepeat()) return;
            const auto name=state.controls.press(e->key());
            if(!name.isEmpty()) runRules("pressed:"+name);
            syncTimers();
            if(mode==Won) modeChanged();
            update();return;
        }
        QPoint delta;
        switch (e->key()) {
        case Qt::Key_Left: case Qt::Key_A: delta={-1,0}; break;
        case Qt::Key_Right: case Qt::Key_D: delta={1,0}; break;
        case Qt::Key_Up: case Qt::Key_W: delta={0,-1}; break;
        case Qt::Key_Down: case Qt::Key_S: delta={0,1}; break;
        default: QWidget::keyPressEvent(e); return;
        }
        if(state.motion.physics) return;
        movePlayer(player+delta);
    }
    void keyReleaseEvent(QKeyEvent *e) override {
        if(mode==Walking && !session.beatmap.isEmpty()){beatKey(e,false);return;}
        if(!e->isAutoRepeat()) {
            auto name=state.controls.release(e->key());
            if(!name.isEmpty() && mode==Walking && !paused) {
                runRules("released:"+name);
                if(mode==Won) modeChanged();
                update();
            }
        }
        QWidget::keyReleaseEvent(e);
    }
    void focusOutEvent(QFocusEvent *e) override {
        releaseInputs();
        QWidget::focusOutEvent(e);
    }
    void movePlayer(QPoint next) {
        if(session.blocked(next)) return;
        state.motion.walk=180;
        if(next.x()>player.x())for(const auto &post:state.motion.posts) {
            const auto prior=property("retryPost");
            if(next.x()==post.x() && (!prior.isValid() || prior.toPoint().x()<post.x())) {
                setProperty("retryPost",post);
                notice="CHECKPOINT!";noticeTime.start();
            }
        }
        player=next;
        pendingStep={"actors","pickup","zones"};
        runRules("step");
        resumeStep();
        if (mode==Won || restored || !state.dialogue.isEmpty()) modeChanged();
        update();
    }
  private:
    // Only resume work that has not run yet. A choice can itself ask another
    // question, end the game or replace the current position from a save.
    QStringList pendingStep;
    void resumeStep() {
        while (mode==Walking && !restored && state.dialogue.isEmpty() && !pendingStep.isEmpty()) {
            const auto part=pendingStep.takeFirst();
            if (part=="actors") advanceActors();
            else if (part=="pickup") {
                if (field[player.y()][player.x()]!='*') continue;
                field[player.y()][player.x()]='.'; ++score;
                if (session.sound) playChime(chime, this);
                pendingStep.prepend("collection");
                runRules("pickup");
                if (mode==Won) finishCollection();
            } else if (part=="collection") finishCollection();
            else if (part=="zones") pendingStep=state.zoneEvents(session.rules,player);
            else runRules(part);
        }
        if (mode!=Walking || restored) pendingStep.clear();
    }
    void patrols(int ms,QPointF before) {
        auto &m=state.motion;
        const QPointF now=QPointF(player)+m.offset;
        const int radius=m.stunRadius, duration=m.stunMs;
        if(duration) {pulseMs=pulseDuration;combat.clearNearby(before,radius);}
        m.stunRadius=m.stunMs=0;
        for(int i=0;i<session.actors.size();++i) {
            auto &a=session.actors[i];
            if(!a.enemy() || a.defeated())continue;
            const auto start=before-QPointF(a.position)-a.glide;
            if(duration && QPointF::dotProduct(start,start)<=radius*radius) {
                a.stunMs=duration;
                combat.cancel(a.name);
            }
            int left=qMax(0,ms-a.stunMs);
            a.stunMs=qMax(0,a.stunMs-ms);
            if(combat.charging(a.name))left=0;
            while(left>0) {
                if(!a.glideMs) {
                    session.moveActor(a,player);
                    a.glideMs=(a.pace*16000+m.travelPercent/2)/m.travelPercent;
                }
                const int step=qMin(left,a.glideMs);
                a.advanceGlide(step);
                left-=step;
            }
            const auto end=now-QPointF(a.position)-a.glide;
            // Sweep across the top face, even when one slow frame spans a cell.
            if(now.y()>before.y() && start.y()<=-.8 && end.y()>-.8) {
                const double t=(-.8-start.y())/(end.y()-start.y());
                if(qAbs(start.x()+t*(end.x()-start.x()))<.8) {
                    combat.pop=QPointF(a.position)+a.glide;
                    combat.pixels=a.pixels;
                    combat.popMs=380;
                    combat.cancel(a.name);
                    a.position={-1,-1};
                    a.glide={};a.glideMs=a.stunMs=0;
                    m.velocity.setY(-m.stomp);
                    m.grounded=false;
                    runRules("signal:Stomp");
                    return;
                }
            }
            const bool hit=!a.stunMs && qAbs(end.x())<.68 && qAbs(end.y())<.72;
            const bool enter=hit && !a.touching;
            a.touching=hit;
            if(enter) {
                if(a.behavior=="route")a.returning=true;
                actorContact(i);
                resumeStep();
                return;
            }
        }
    }
    void advanceActors() {
        int contact=session.advanceActors(player,state.motion.stomp>0);
        // Grid movement snaps immediately, even if a later rule enables physics.
        if(!state.motion.physics)
            for(auto &actor:session.actors)actor.advanceGlide(240);
        const auto &f=state.motion.flight;
        if(!f.area.isEmpty()) {
            if(contact>=0 && f.carries(player,session.actors[contact].behavior))contact=-1;
            const auto origin=player-f.displacement().toPoint();
            const int flying=session.actorAt(origin);
            if(flying>=0 && f.carries(origin,session.actors[flying].behavior) && (contact<0 || flying<contact))
                contact=flying;
        }
        actorContact(contact);
    }
    void takeHit(int damage) {
        state.hp=qMax(0,state.hp-damage);
        runRules(state.hp?"hurt":"death");
        if(!state.hp && ending.isEmpty()) {
            failed=true;ending="Game over";mode=Won;
            state.timers.clear();tracks.stop();
            startFinale();
        }
    }
    void actorContact(int contact) {
        if(contact>=0) {
            const auto actor=session.actors.at(contact);
            if(actor.damage)takeHit(actor.damage);
            pendingStep.prepend("signal:"+actor.name);
        }
    }
    QString scoreText(bool playing) const {
        const auto total=session.gemCount();
        const bool health=playing && !session.actors.isEmpty();
        if (session.rulesGoal) {
            const QString hp=health ? QString("HP %1").arg(state.hp) : QString();
            if (!total) return health ? hp : session.goalText();
            return QString("Score %1").arg(score)+(health ? "  "+hp : QString());
        }
        return health ? QString("%1/%2  HP %3").arg(score).arg(total).arg(state.hp)
                      : QString("Score %1 / %2").arg(score).arg(total);
    }
    void finishCollection() {
        // A pickup can open several questions before the final choice settles.
        if (mode!=Won && (session.rulesGoal || restored || !state.dialogue.isEmpty() || score!=session.gemCount())) return;
        mode=Won;
        logicTimer.stop();
        state.timers.clear();
        // Keep the pickup effect audible when the score replaces the map.
        state.music.clear();
        if(!scripted)tracks.sync(state);
    }
    void paintTile(QPoint pixel) {
        if (mode != Editing) return;
        const auto map = mapRect();
        if (!map.contains(pixel)) {
            if(pitStart || !moving.isEmpty())stroke=false;
            previous.reset();
            return;
        }
        const int cell = map.width() / source.rows.first().size();
        const QPoint offset = pixel - map.topLeft();
        const QPoint target(offset.x()/cell, offset.y()/cell);
        if(pitStart) {
            if(previous==target)return;
            previous=target;
            *painting=source;
            const auto first=*pitStart;
            const int index=source.pitAt(first);
            QJsonObject request{{"x",first.x()},{"y",first.y()}};
            if(strokeButton==Qt::RightButton)request["operation"]="erase";
            else if(index>=0) {
                request["operation"]="move";
                request["toX"]=source.pits[index].x+target.x()-first.x();
                request["toY"]=target.y();
            } else {
                request["operation"]=source.blocked(first)?"paint":"adopt";
                request["x"]=qMin(first.x(),target.x());
                request["width"]=qAbs(first.x()-target.x())+1;
            }
            QStringList review;
            moveIssue=painting->editPit(request,review);
            if(moveIssue.isEmpty())moveIssue=applyTileDraft(*painting,false);
            stroke=moveIssue.isEmpty();
            if(!stroke)*painting=source;
            pitReview=review.join(" · ");
            return;
        }
        if(!moving.isEmpty()) {
            if(previous==target)return;
            auto pos=target-grab;
            QStringList review;
            *painting=source;
            moveIssue=painting->composite("move",{{"name",moving},{"x",pos.x()},{"y",pos.y()}},review);
            if(moveIssue.isEmpty())moveIssue=applyTileDraft(*painting,false);
            stroke=moveIssue.isEmpty();
            if(!stroke)*painting=source;
            previous=target;
            return;
        }
        const QChar tile = strokeButton == Qt::RightButton ? '.' : brush;
        // Mouse events can span several cells. Only the destination matters for a spawn.
        const QPoint from = layer==0 && tile == 'P' ? target : previous.value_or(target);
        previous = target;
        const QPoint delta = target - from;
        const int steps = std::max({1, std::abs(delta.x()), std::abs(delta.y())});
        for (int i = 1; i <= steps; ++i) {
            const QPoint point = from + delta * (double(i)/steps);
            if(!stroke && !pendingArt.isEmpty() && strokeButton==Qt::LeftButton &&
               brushIssue(point).isEmpty()) {
                painting->ensureTile(tileId);
                painting->art[5+tileId]=pendingArt;
                stroke=true;
            }
            paintTileCell(*painting,layer,point.x(),point.y(),mark(),[this]{stroke=true;});
        }
    }
    std::optional<TileGame> painting;
    QJsonObject baseMap;
    std::optional<QPoint> pointer,dropCell;
    QString dropIssue;
    double editCell=0;
    QPoint editOffset;
    std::optional<QPoint> panFrom;
    std::optional<QPoint> previous;
    Qt::MouseButton strokeButton = Qt::NoButton;
    TileGame &source;
    TileGame session;
    QStringList field;
    QPoint player;
    int score=0, frame=0;
    QSet<QString> items;
    PlayState state;
    QString notice, ending;
    QElapsedTimer noticeTime;
    void syncTimers() {
        if(scripted)return;
        if(route.active()) {
            if(!paused && !logicTimer.isActive())logicTimer.start();
            return;
        }
        if (mode!=Walking || !state.dialogue.isEmpty() || !needsTick()) logicTimer.stop();
        else if (!logicTimer.isActive()) { logicTime.start(); logicTimer.start(); }
    }
    bool restored=false;
    void progress() {
        const auto request=state.request;
        state.request.clear();
        // The save key describes the authored level, regardless of where the actors moved.
        const auto identity=QJsonDocument(QJsonArray{"tile-slot-1",source.saveFile,source.saveSchema()}).toJson(QJsonDocument::Compact);
        if(request=="deleteSave") {
            if(scripted || route.active()) {routeSlots.remove(state.slot);notice="Save deleted";}
            else notice=state.deleteSlot(identity,QJsonDocument(source.json()).toJson(QJsonDocument::Compact))?"Save deleted":state.slotError;
        } else if (request=="checkpoint" || request=="save") {
            auto data=state.snapshot(items);
            data["x"]=player.x(); data["y"]=player.y(); data["score"]=score;
            data["field"]=QJsonArray::fromStringList(field);
            if(!session.actors.isEmpty()) data["actors"]=session.actorState();
            if (request=="checkpoint") {state.checkpoint=data;notice="Checkpoint set";}
            else if(scripted || route.active()) {routeSlots[state.slot]=data;notice="Route save";}
            else notice=state.writeSlot(identity,data) ? "Game saved" : state.slotError;
        } else {
            // Earlier desktop builds used the complete document as the slot key.
            const auto data=request=="respawn" ? state.checkpoint :
                (scripted || route.active()) ? routeSlots.value(state.slot) : state.readSlot(identity,QJsonDocument(source.json()).toJson(QJsonDocument::Compact));
            QStringList saved;
            for (auto v:data["field"].toArray()) saved<<v.toString();
            const QPoint position(data["x"].toInt(-1),data["y"].toInt(-1));
            bool valid=saved.size()==field.size() && position.x()>=0 && position.y()>=0 &&
                       position.y()<field.size() && position.x()<field.first().size();
            for (const auto &row:saved) if (row.size()!=field.first().size()) valid=false;
            auto next=session;
            const auto posts=state.motion.posts;
            if (valid && next.restoreActors(data["actors"].toArray()) && state.restore(data,items)) {
                session.actors=std::move(next.actors);
                player=position;field=saved;score=data["score"].toInt();failed=false;
                notice=request=="respawn" ? "Respawned" : "Game loaded";
                state.motion.posts=posts;
                pulseMs=0;combat={};finale.invalidate();
                camera.tracking=false;
                restored=true;
            } else notice=request=="respawn" ? "No checkpoint" : state.slotError.isEmpty() ? "Incompatible save for this game" : state.slotError;
        }
        state.record(notice);noticeTime.start();
    }
    void startFinale() {
        if(!scripted && !route.active() && state.motion.stomp &&
           (failed || !state.motion.flight.area.isEmpty()) && !finale.isValid()) {
            finale.start();
            logicTimer.start();
        }
    }
    void runRules(const QString &trigger) {
        restored=false;
        if (session.rules.isEmpty() || !state.dialogue.isEmpty()) return;
        state.tile=player;
        RuleContext ctx{items,notice,ending,score};
        ctx.beforeAction=[this](int row,const QString &line){
            if(!route.active() && debugger && debugger->stop(state,row,line)) logicTime.restart();
        };
        ctx.run(session.rules,trigger,state);
        if (!state.request.isEmpty()) progress();
        if (ctx.failed) failed=true;
        if (ctx.chime) playChime(chime,this);
        if (ctx.notified) noticeTime.start();
        if (!ending.isEmpty()) mode=Won;
        syncTimers();
        if(mode==Won) {
            startFinale();
            if(finale.isValid()) {
                state.music.clear();
                ++state.musicSerial;
                tracks.sync(state);
            } else tracks.stop();
        } else if(!scripted)tracks.sync(state);
    }
    bool stroke=false;
    QTimer timer,logicTimer;
    QElapsedTimer logicTime;
    TrackPlayer tracks;
    QSoundEffect *chime=nullptr;
};

QWidget *tileCutPreview(TileGame &game,QWidget *parent) {
    return new TileBoard(game,parent);
}
void scrubTileCut(QWidget *view,const cutscene::Playback &sequence,int at) {
    static_cast<TileBoard*>(view)->scrub(sequence,at);
}

namespace {
void openPitTool(TileWorkspace *workspace, TileBoard *board, TileGame &game, int index,
                 std::function<void()> changed) {
    if(board->mode!=TileBoard::Editing || index>=game.pits.size())return;
    const bool create=index<0;
    const auto pit=create?TilePit{}:game.pits[index];
    const auto id=create?QString("NewPit"):"Pit/"+pit.zone();
    if(ToolForm::resume(workspace,id))return;
    const auto original=game.json();
    auto *tab=new ToolForm(workspace);
    tab->setObjectName(id);
    tab->setWindowTitle(create?"New pit":QString("Edit pit · %1, %2").arg(pit.x).arg(pit.y));
    auto *form=new QFormLayout(tab);
    form->setRowWrapPolicy(QFormLayout::WrapLongRows);
    auto *action=new QComboBox;
    action->setObjectName("PitAction");
    if(create) {
        action->addItem("Cut solid ground","paint");
        action->addItem("Adopt existing gap","adopt");
    } else {
        action->addItem("Move pit","move");
        action->addItem("Remove pit","erase");
    }
    form->addRow("Action",action);
    auto number=[&](QString label,QString name,int min,int max,int value) {
        auto *spin=new QSpinBox;
        spin->setObjectName(name);
        spin->setRange(min,max);
        spin->setValue(value);
        form->addRow(label,spin);
        return spin;
    };
    int cols=game.rows.first().size(),last=game.rows.size()-1;
    auto *x=number("Column (X)","PitX",0,cols-1,pit.x);
    auto *y=number("Row (Y)","PitY",1,last,create?last:pit.y);
    auto *width=number("Width","PitWidth",1,cols,create?1:pit.width());
    width->setReadOnly(!create);
    auto *hint=new QLabel;
    hint->setObjectName("PitReview");
    hint->setWordWrap(true);
    hint->setMinimumWidth(198);
    form->addRow(hint);
    auto *box=new QDialogButtonBox(QDialogButtonBox::Apply|QDialogButtonBox::Cancel);
    form->addRow(box);
    auto *apply=box->button(QDialogButtonBox::Apply);
    apply->setObjectName("PitApply");
    auto preview=[=,&game](bool commit) {
        const auto op=action->currentData().toString();
        x->setEnabled(op!="erase");y->setEnabled(op!="erase");
        QJsonObject req{{"operation",op},{"x",create?x->value():pit.x},{"y",create?y->value():pit.y}};
        if(create)req["width"]=width->value();
        if(op=="move"){req["toX"]=x->value();req["toY"]=y->value();}
        auto draft=game;
        QStringList review;
        QString issue;
        if(board->mode!=TileBoard::Editing)issue="Stop Play first.";
        else if(game.json()!=original)issue="The map changed. Cancel and reopen to check this pit.";
        else issue=draft.editPit(req,review);
        if(issue.isEmpty())issue=board->applyTileDraft(draft,commit);
        if(issue.isEmpty()) {
            for(QJsonValue v:draft.groundPatrols())
                review<<QString("%1 turns at columns %2 and %3").arg(v["name"].toString()).arg(v["left"].toInt()).arg(v["right"].toInt());
        }
        hint->setText(issue.isEmpty()?review.join("\n"):issue);
        if(commit && issue.isEmpty()){changed();tab->accept();}
    };
    auto update=[preview]{preview(false);};
    for(auto *spin:{x,y,width})QObject::connect(spin,&QSpinBox::valueChanged,tab,update);
    QObject::connect(action,&QComboBox::currentIndexChanged,tab,update);
    QObject::connect(apply,&QPushButton::clicked,tab,[preview]{preview(true);});
    QObject::connect(box,&QDialogButtonBox::rejected,tab,&QDialog::reject);
    update();
    tab->present();
}
}

TileCommands::TileCommands(QWidget *parent) {
    group=new QActionGroup(parent);
    group->setExclusionPolicy(QActionGroup::ExclusionPolicy::ExclusiveOptional);
    auto brush=[&](QString name,char mark,QString tip) {
        auto *action=new QAction(studio_icons::commandIcon(name),name,group);
        action->setData(QString(QChar(mark)));
        action->setToolTip(tip);
        action->setCheckable(true);
    };
    brush("Floor",'.',"Paint walkable floor on Gameplay.");
    brush("Wall",'#',"Paint solid walls on Gameplay.");
    brush("Gem",'*',"Place gems on Gameplay.");
    brush("Player start",'P',"Move the player start on Gameplay.");
    brush("Pit",'!',"Drag on ground to cut a pit, drag a pit to move it or right-click to restore ground. Shift+right-click edits.");
    pits=new QMenu("Pit tools",parent);
    layers=new QComboBox(parent);
    layers->setAccessibleName("Paint layer");
    layers->setToolTip("Choose a paint layer. Tile brushes use Background or Foreground.");
    layers->addItems({"Gameplay","Background","Foreground","Collision"});
    tiles=new QComboBox(parent);
    tiles->setAccessibleName("Tileset");
    for(int i=1;i<=TileGame::maxTiles;i++)tiles->addItem(QString("Tile %1").arg(i));
    tiles->setPlaceholderText("No tile");
    tiles->setToolTip("Choose a map tile. Right-click or Shift+F10 to edit its saved artwork.");
    editTile=new QAction("Edit tile in Game and sprites…",tiles);
    tiles->addAction(editTile);
    tiles->setContextMenuPolicy(Qt::ActionsContextMenu);
    for(auto key:{QKeySequence(Qt::Key_Menu),QKeySequence("Shift+F10")}) {
        auto *shortcut=new QShortcut(key,tiles);
        shortcut->setContext(Qt::WidgetShortcut);
        QObject::connect(shortcut,&QShortcut::activated,tiles,[box=tiles,edit=editTile]{
            if(box->currentIndex()<0)return;
            auto *menu=new QMenu(box);
            menu->setAttribute(Qt::WA_DeleteOnClose);
            menu->addAction(edit);
            menu->popup(box->mapToGlobal(box->rect().bottomLeft()));
        });
    }
    clear=new QAction(studio_icons::glyph(studio_icons::Mark::Close),"Deselect",parent);
    clear->setToolTip("Deselect (Esc). Left-click to pick. Right-click for the brush pie.");
    display=new QAction(studio_icons::commandIcon("Display"),"Display",parent);
    display->setToolTip("Zoom with the wheel, pan with middle-drag or press Home for Full Map. Change shading.");
    display->setMenu(new QMenu(parent));
}

TileWorkspace::TileWorkspace(TileGame &game, std::function<void()> beforeEdit, QWidget *parent, TileCommands &controls)
    : QWidget(parent), game(game), beforeEdit(std::move(beforeEdit)), commands(controls) {
    auto *outer=new QVBoxLayout(this);
    outer->setContentsMargins(0,0,0,0);
    board=new TileBoard(game,this); outer->addWidget(board);
    board->setObjectName("TileBoard");
    board->setAcceptDrops(true);
    applyTileDraft=[this](const TileGame &draft,bool commit) {
        if(commit && draft.json()!=this->game.json()){this->beforeEdit();this->game=draft;}
        return QString();
    };
    board->applyTileDraft=[this](const TileGame &draft,bool commit){return applyTileDraft(draft,commit);};
    board->editComposite=[this](QString name){composite(name);};
    board->editActor=[this](int i){actors(i);};
    board->editPit=[this](int index){openPitTool(this,board,this->game,index,[this]{refresh();});};
    layers=commands.layers;
    tiles=commands.tiles;
    group=commands.group;
    noBrush=commands.clear;
    if(auto *action=group->checkedAction())action->setChecked(false);
    layers->setCurrentIndex(0);
    tiles->setEnabled(false);
    tiles->setCurrentIndex(-1);
    connect(noBrush,&QAction::triggered,this,&TileWorkspace::deselect);
    connect(commands.editTile,&QAction::triggered,this,[this] {
        if(tiles->currentIndex()>=0)settings(tiles->currentIndex()+10);
    });
    const QHash<QChar,PieCommand> marks{{'.',PieCommand::Floor},{'#',PieCommand::Wall},{'*',PieCommand::Gem},
                                        {'P',PieCommand::PlayerStart},{'!',PieCommand::Pit}};
    QHash<PieCommand,QAction*> pieActions;
    for(auto *action:group->actions()) {
        const auto mark=action->data().toString().at(0);
        pieActions.insert(marks.value(mark),action);
        connect(action,&QAction::triggered,this,[this,action,c=mark.toLatin1()](bool on){
            // The Gameplay command and pit menu always request the Pit tool.
            if(c=='!' && !on) {action->setChecked(true);on=true;}
            board->resetBrush();
            layers->setCurrentIndex(0);
            board->brush=c;
            board->armed=on;
            board->setFocus();
            syncControls();
        });
    }
    auto *pitAction=pieActions[PieCommand::Pit];
    auto *pitMenu=commands.pits;
    connect(pitMenu,&QMenu::aboutToShow,this,[this,pitMenu] {
        pitMenu->clear();
        pitMenu->addAction("Use pit brush",this,[this]{selectPit();});
        pitMenu->addAction("New pit…",this,[this]{board->editPit(-1);});
        for(int i=0;i<this->game.pits.size();++i) {
            const auto &p=this->game.pits[i];
            pitMenu->addAction(QString("Edit pit at %1, %2 · %3 cells…").arg(p.x).arg(p.y).arg(p.width()),this,[this,i]{board->editPit(i);});
        }
    });
    selectPit=[this,pitAction] {
        layers->setCurrentIndex(0);
        if(!pitAction->isChecked())pitAction->trigger();
    };
    connect(layers,&QComboBox::currentIndexChanged,this,[this](int i) {
        const bool art=i==1 || i==2;
        if(!art || !board->armed || (board->layer!=1 && board->layer!=2)) {
            board->resetBrush();
            board->armed=i==3;
        }
        if(auto *action=group->checkedAction();i && action)action->setChecked(false);
        board->layer=i;

        tiles->setEnabled(art);
        QSignalBlocker block(tiles);
        tiles->setCurrentIndex(art && board->armed?board->tileId-1:-1);
        syncControls();
    });
    connect(layers,&QComboBox::activated,this,[this](int i) {
        if(i==3 && !board->armed) {
            board->armed=true;
            syncControls();
        }
    });
    connect(tiles,&QComboBox::currentIndexChanged,this,[this](int i){
        if(i>=0)selectBrush({{"slot",i+1}});
    });
    pieActions[PieCommand::Sprites]=commands.sprites;
    pieActions[PieCommand::TileAssets]=commands.assets;
    pieActions[PieCommand::Deselect]=noBrush;
    board->editBeat=[this]{
        rhythm::edit(this,this->game,[this]{return board->mode==TileBoard::Editing && !window;},
            changeBeat,openBeatAudio);
    };
    auto *menu=commands.display->menu();
    // The menu survives level switches, its shading group and handlers do not.
    connect(this,&QObject::destroyed,menu,[menu] {
        menu->clear();
        qDeleteAll(menu->findChildren<QActionGroup*>(QString(),Qt::FindDirectChildrenOnly));
    });
    auto mapAction=[this,menu](ViewportIcon icon,QString text,double factor) {
        menu->addAction(viewportIcon(icon),text,board,[this,factor] {
            board->navigate(factor,board->rect().center());
            board->setFocus();
        });
    };
    mapAction(ViewportIcon::ZoomIn,"Zoom In\t+",1.25);
    mapAction(ViewportIcon::ZoomOut,"Zoom Out\t−",.8);
    mapAction(ViewportIcon::Bounds,"Full Map\tHome",0);
    menu->addSeparator();
    addShadingChoices(menu, "tiles/shading", false, [this](auto mode) {
        board->shading = *mode;
        board->update();
    });
    board->brushPie=[this,pieActions](QPoint global) {
        const auto pixel=board->mapFromGlobal(global);
        const auto cell=board->cellAt(pixel);
        const auto hit=pickCell(cell,true);
        auto actions=pieActions;
        QAction pick("Pick"),edit("Edit here");
        pick.setEnabled(!hit.contains("error"));
        edit.setEnabled(hit.contains("actor") || hit.contains("slot") || hit["mark"]=="!" || hit["mark"]=="P" || hit["mark"]=="*");
        actions[PieCommand::PickTile]=&pick;
        actions[PieCommand::EditTile]=&edit;
        connect(&pick,&QAction::triggered,this,[this,cell]{pickCell(cell);});
        connect(&edit,&QAction::triggered,this,[this,pixel,hit,cell]{
            if(board->cellAt(pixel)==cell && pickCell(cell,true)==hit)board->contextAt(pixel);
        });
        showPieMenu(board,global,PieContext::Brushes,actions);
    };
    board->modeChanged = [this] { syncControls(); };
    board->record=this->beforeEdit;
    board->edited=[this]{ refresh(); };
    refresh();
}
QJsonArray TileWorkspace::actorPositions() const {return (separate?separate:board)->actorPositions();}
void TileWorkspace::populateActors(QMenu *menu) {
    menu->clear();
    auto markSelected=[this](QAction *action,const QString &name) {
        if(board->selectedActor==name) {
            action->setCheckable(true);
            action->setChecked(true);
        }
    };
    menu->addAction("New actor…",this,[this]{actors();})->setEnabled(game.actors.size()<16);
    for(const auto &a:std::as_const(game.actors))if(!game.uses.contains(a.name))
        markSelected(menu->addAction("Edit "+a.name+"…",this,[this,name=a.name] {
            for(int i=0;i<game.actors.size();++i) if(game.actors.at(i).name==name) {actors(i);return;}
        }),a.name);
    menu->addSeparator();
    for (QJsonValue rule : game.rules) {
        if (rule[3]=="flight") {
            menu->addAction("Edit flight…",this,[this]{if(editFlight)editFlight();});
            break;
        }
    }
    menu->addAction("Group sprites…",this,[this]{composite();});
    for(auto name:game.uses.keys())
        markSelected(menu->addAction("Edit composite · "+name+"…",this,[this,name]{composite(name);}),name);
    if(!game.sources.isEmpty()) {
        auto *sources=menu->addMenu("Sprite sources");
        for(auto name:game.sources.keys())sources->addAction("Place or delete · "+name+"…",this,[this,name]{composite({},name);});
    }
    menu->addSeparator();
    menu->addAction("Share Scene Rules…",this,[this]{if(projectTools)projectTools(false);});
    menu->addAction("Batch edit actors…",this,[this]{if(projectTools)projectTools(true);});
}
namespace {
class PatrolMap : public QWidget {
    const TileGame &game;
    QLineEdit &points;
    QRect grid() const {
        const int cols=game.rows.first().size(),rows=game.rows.size();
        const int cell=qMax(1,qMin(width()/cols,(height()-(ground?24:0))/rows));
        return QRect((width()-cols*cell)/2,0,cols*cell,rows*cell);
    }
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        auto area=grid();
        int cell=area.width()/game.rows.first().size();
        p.translate(area.topLeft());
        for(int y=0;y<game.rows.size();++y) for(int x=0;x<game.rows[y].size();++x)
            p.fillRect(x*cell,y*cell,qMax(1,cell-1),qMax(1,cell-1),game.blocked({x,y})?QColor("#515767"):QColor("#18263b"));
        p.setPen(QPen(QColor("#ffcc66"),2));
        if(ground) {
            QPoint pos=ground();
            auto [l,r]=game.groundRange(pos);
            if(l>=0) {
                const QPoint a(l*cell+cell/2,pos.y()*cell+cell/2),b(r*cell+cell/2,a.y());
                p.drawLine(a,b);p.drawEllipse(a,3,3);p.drawEllipse(b,3,3);
                p.fillRect(pos.x()*cell,pos.y()*cell,cell,cell,QColor("#72dfcb"));
            }
            p.resetTransform();
            p.drawText(rect().adjusted(0,0,0,-1),Qt::AlignBottom|Qt::AlignHCenter,
                       l<0?"Choose solid ground below":QString("Turn columns · %1 and %2").arg(l).arg(r));
            return;
        }
        QPolygon path;
        for(auto pair:points.text().split(';',Qt::SkipEmptyParts)) {
            int x=pair.section(',',0,0).toInt(),y=pair.section(',',1).toInt();
            if(game.blocked({x,y})) continue;
            path<<QPoint(x*cell+cell/2,y*cell+cell/2);
            p.drawEllipse(path.last(),2,2);
        }
        p.drawPolyline(path);
    }
    void mousePressEvent(QMouseEvent *e) override {
        if(ground)return;
        auto path=points.text().split(';',Qt::SkipEmptyParts);
        if(e->button()==Qt::RightButton && !path.isEmpty()) path.removeLast();
        else if(e->button()==Qt::LeftButton && grid().contains(e->pos()) && path.size()<32) {
            const auto pt=e->pos()-grid().topLeft();
            int cell=grid().width()/game.rows.first().size(),x=pt.x()/cell,y=pt.y()/cell;
            if(game.blocked({x,y})) return;
            path<<QString("%1,%2").arg(x).arg(y);
        } else return;
        points.setText(path.join(';'));
    }
public:
    std::function<QPoint()> ground;
    PatrolMap(const TileGame &source,QLineEdit &edit):game(source),points(edit) {
        setMinimumSize(160,112);
        setToolTip("Click to append a patrol point. Right-click removes the last point. You can also type points below.");
        connect(&points,&QLineEdit::textChanged,this,[this]{update();});
    }
};
}

void TileWorkspace::composite(QString use,QString source,QString member) {
    if(board->mode!=TileBoard::Editing || window || (!use.isEmpty() && !game.uses.contains(use)))return;
    const auto toolId="Composite/"+use+"/"+source+member;
    if(ToolForm::resume(this,toolId))return;
    const bool group=use.isEmpty() && source.isEmpty();
    const auto original=game.json();
    const auto placement=game.uses.value(use);
    const auto key=use.isEmpty()?source:placement["source"].toString();
    const auto src=game.sources.value(key);
    auto *tab=new ToolForm(this);
    tab->setObjectName(toolId);
    tab->setWindowTitle(group?"Group sprites":use.isEmpty()?"Sprite source · "+source:"Edit composite · "+use);
    auto *form=new QFormLayout(tab);
    form->setRowWrapPolicy(QFormLayout::WrapLongRows);
    form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    if(!use.isEmpty() && src["flight"].isObject()) {
        auto *flight=new QPushButton("Edit flight…");
        flight->setObjectName("CompositeFlight");
        flight->setToolTip("Preview and edit the saved formation. Apply placement changes first.");
        connect(flight,&QPushButton::clicked,tab,[this]{if(editFlight)editFlight();});
        form->addRow(flight);
    }
    auto *op=new QComboBox;
    op->setObjectName("CompositeAction");
    if(group)op->addItem("Group sprites","group");
    else if(use.isEmpty()) {
        op->addItem("Place source","place");
        op->addItem("Delete unused source","deleteSource");
    } else {
        op->addItem("Move","move");
        op->addItem("Edit shared layout","layout");
        op->addItem("Duplicate","place");
        op->addItem("Ungroup","ungroup");
        op->addItem("Remove use","removeUse");
    }
    form->addRow("Action",op);
    auto *name=new QLineEdit;
    name->setObjectName("CompositeName");name->setMaxLength(20);
    form->addRow(group?"Name":"New name",name);
    auto *decoration=new QCheckBox("Static decoration · no actor");
    decoration->setObjectName("CompositeDecoration");
    form->addRow(decoration);
    auto spin=[&](QString label,QString id,int value,int max) {
        auto *box=new QSpinBox;
        box->setObjectName(id);box->setRange(0,max);box->setValue(value);
        form->addRow(label,box);
        return box;
    };
    auto *x=spin("Origin X","CompositeX",placement["x"].toInt(),game.rows.first().size()-1);
    auto *y=spin("Origin Y","CompositeY",placement["y"].toInt(),game.rows.size()-1);
    QList<QCheckBox*> members;
    if(group) {
        auto *tip=new QLabel("Select stationary parts in map order. The first checked row is the origin. Flight tiles and enclosed zones follow automatically.");
        tip->setWordWrap(true);form->addRow(tip);
        for(const auto &a:std::as_const(game.actors))if(!game.uses.contains(a.name)) {
            auto *check=new QCheckBox(QString("%1   ·   %2, %3").arg(a.name).arg(a.position.x()).arg(a.position.y()));
            check->setObjectName("Part_"+a.name);
            check->setProperty("member",a.name);
            check->setChecked(member==a.name);
            QPixmap image(24,24);
            image.fill(ink);
            QPainter painter(&image);
            sprite(painter,image.rect(),a.pixels);
            painter.end();
            check->setIcon(QIcon(image));
            check->setEnabled(a.behavior=="still" && !a.damage);
            if(!check->isEnabled())check->setToolTip("Only stationary parts with zero contact damage can be grouped.");
            form->addRow(check);members<<check;
        }
    }
    auto *picture=new QLabel;
    picture->setAccessibleName("Sprite and local hit area preview");
    picture->setAlignment(Qt::AlignCenter);
    form->addRow(picture);
    auto *layout=new QWidget;
    auto *fields=new QVBoxLayout(layout);
    fields->setContentsMargins(0,0,0,0);
    form->addRow(layout);
    auto table=[fields](QString title,QString id,QStringList labels) {
        fields->addWidget(new QLabel(title));
        auto *t=new QTableWidget(0,labels.size());
        t->setObjectName(id);t->setAccessibleName(title);
        t->setHorizontalHeaderLabels(labels);t->verticalHeader()->hide();
        t->horizontalHeader()->setMinimumSectionSize(29);
        t->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
        t->setSelectionBehavior(QAbstractItemView::SelectRows);
        t->setSelectionMode(QAbstractItemView::SingleSelection);
        t->setMinimumSize(205,128);t->setMaximumHeight(175);
        fields->addWidget(t);return t;
    };
    auto append=[](QTableWidget *table,QJsonValue data) {
        const QSignalBlocker silent(table);
        int row=table->rowCount();table->insertRow(row);
        const QStringList keys{"name","x","y","w","h"};
        for(int c=0;c<table->columnCount();++c) {
            auto *item=new QTableWidgetItem(data[keys.at(c)].toVariant().toString());
            if(c==0 && table->columnCount()==3)item->setFlags(item->flags() & ~Qt::ItemIsEditable);
            table->setItem(row,c,item);
        }
    };
    auto *parts=table("Parts · back to front","CompositeParts",{"Name","X","Y"});
    for(auto p:src["parts"].toArray())append(parts,p);
    auto buttons=[fields](QString first,QString second) {
        auto *row=new QHBoxLayout;
        auto *a=new QPushButton(first),*b=new QPushButton(second);
        row->addWidget(a);row->addWidget(b);
        fields->addLayout(row);return std::make_pair(a,b);
    };
    auto order=buttons("Move up","Move down");
    auto *areas=table("Local hit areas","CompositeAreas",{"Name","X","Y","W","H"});
    areas->horizontalHeader()->setSectionResizeMode(0,QHeaderView::Interactive);
    areas->setColumnWidth(0,90);
    for(auto a:src["areas"].toArray())append(areas,a);
    auto areaActions=buttons("Add area","Remove area");
    auto *hint=new QLabel;
    hint->setObjectName("CompositeReview");hint->setWordWrap(true);hint->setMinimumWidth(204);
    form->addRow(hint);
    auto *box=new QDialogButtonBox(QDialogButtonBox::Apply|QDialogButtonBox::Cancel);
    form->addRow(box);
    auto *apply=box->button(QDialogButtonBox::Apply);
    apply->setObjectName("CompositeApply");
    auto preview=[=](bool commit) {
        const auto action=op->currentData().toString();
        const bool placing=action=="place",editing=action=="layout";
        form->setRowVisible(name,group || placing);
        form->setRowVisible(decoration,group);
        form->setRowVisible(x,placing || action=="move");
        form->setRowVisible(y,placing || action=="move");
        form->setRowVisible(layout,editing);
        auto target=group || placing?name->text():action=="deleteSource"?key:use;
        QJsonObject request{{"name",target}};
        if(group) {
            QJsonArray selected;
            for(auto *check:members)if(check->isChecked())selected.append(check->property("member").toString());
            request["members"]=selected;request["decoration"]=decoration->isChecked();
        }
        if(placing)request["source"]=key;
        if(placing || action=="move") {request["x"]=x->value();request["y"]=y->value();}
        if(editing) {
            for(auto *t:{parts,areas}) {
                QJsonArray rows;
                const QStringList keys{"name","x","y","w","h"};
                for(int r=0;r<t->rowCount();++r) {
                    QJsonObject entry;
                    for(int c=0;c<t->columnCount();++c) {
                        auto text=t->item(r,c)->text();
                        bool ok=false;
                        int n=text.toInt(&ok);
                        entry[keys.at(c)]=c && ok ? QJsonValue(n) : QJsonValue(text);
                    }
                    rows.append(entry);
                }
                request[t==parts?"parts":"areas"]=rows;
            }
        }
        QStringList review;
        auto next=game;
        QString issue;
        if(board->mode!=TileBoard::Editing || window)issue="Stop Play first.";
        else if(game.json()!=original)issue="The map changed. Cancel and reopen this draft to review the current targets.";
        else issue=next.composite(action,request,review);
        if(issue.isEmpty())issue=applyTileDraft(next,commit);
        const bool show=issue.isEmpty() && next.uses.contains(target) && action!="deleteSource";
        form->setRowVisible(picture,show);
        if(show) {
            const auto draft=next.spriteSource(target);
            QRect bounds(0,0,1,1);
            for(auto field:{"parts","wings","areas"})for(QJsonValue v:draft[field].toArray())
                bounds|=QRect(TileGame::offset(v),QSize(v["w"].toInt(1),v["h"].toInt(1)));
            int size=qMax(1,qMin(218/bounds.width(),105/bounds.height()));
            QPixmap image(bounds.size()*size);
            image.fill(ink);
            QPainter painter(&image);
            for(auto field:{"parts","wings","areas"})for(QJsonValue v:draft[field].toArray()) {
                QRect r((TileGame::offset(v)-bounds.topLeft())*size,QSize(v["w"].toInt(1),v["h"].toInt(1))*size);
                if(v["w"].isDouble()) {
                    painter.setPen(QPen(QColor("#ffce6b"),2,Qt::DashLine));
                    painter.drawRect(r.adjusted(1,1,-2,-2));
                } else sprite(painter,r,v["tile"].isDouble()?next.art[5+v["tile"].toInt()]:v["pixels"].toString());
            }
            painter.end();
            picture->setPixmap(image);
        }
        hint->setText(issue.isEmpty()?review.join("\n"):issue);
        if(commit && issue.isEmpty()) {
            refresh();
            tab->accept();
        }
    };
    auto sync=[preview]{preview(false);};
    for(auto *c:members)connect(c,&QCheckBox::toggled,tab,sync);
    connect(decoration,&QCheckBox::toggled,tab,sync);
    connect(op,&QComboBox::currentIndexChanged,tab,sync);
    connect(name,&QLineEdit::textChanged,tab,sync);
    for(auto *n:{x,y})connect(n,&QSpinBox::valueChanged,tab,sync);
    for(auto *t:{parts,areas})connect(t,&QTableWidget::cellChanged,tab,sync);
    for(int delta:{-1,1})connect(delta<0?order.first:order.second,&QPushButton::clicked,tab,[=]{
        int r=parts->currentRow(),dest=r+delta;
        if(r<0 || dest<0 || dest>=parts->rowCount())return;
        const QSignalBlocker silent(parts);
        for(int i=0;i<3;++i) {
            auto *a=parts->takeItem(r,i);
            parts->setItem(r,i,parts->takeItem(dest,i));parts->setItem(dest,i,a);
        }
        parts->setCurrentCell(dest,0);sync();
    });
    connect(areaActions.first,&QPushButton::clicked,tab,[=]{
        append(areas,QJsonObject{{"name","Area"+QString::number(areas->rowCount()+1)},{"x",0},{"y",0},{"w",1},{"h",1}});
        areas->setCurrentCell(areas->rowCount()-1,0);sync();
    });
    connect(areaActions.second,&QPushButton::clicked,tab,[=]{
        if(areas->currentRow()>=0)areas->removeRow(areas->currentRow());
        sync();
    });
    auto menu=[tab](QTableWidget *table,QPushButton *first,QPushButton *second) {
        table->setContextMenuPolicy(Qt::CustomContextMenu);
        connect(table,&QWidget::customContextMenuRequested,tab,[=](QPoint pos) {
            auto *item=table->itemAt(pos);
            if(!item)item=table->currentItem();
            if(!item)return;
            table->setCurrentItem(item);
            auto *options=new QMenu(table);
            options->setAttribute(Qt::WA_DeleteOnClose);
            options->addAction("Edit "+table->horizontalHeaderItem(item->column())->text(),table,[table]{table->editItem(table->currentItem());})
                ->setEnabled(item->flags().testFlag(Qt::ItemIsEditable));
            for(auto *button:{first,second})options->addAction(button->text(),button,&QPushButton::click);
            options->popup(table->viewport()->mapToGlobal(pos));
        });
    };
    menu(parts,order.first,order.second);
    menu(areas,areaActions.first,areaActions.second);
    connect(apply,&QPushButton::clicked,tab,[preview]{preview(true);});
    connect(box,&QDialogButtonBox::rejected,tab,&QDialog::reject);
    sync();tab->present();
}

void TileWorkspace::actors(int index) {
    if(board->mode!=TileBoard::Editing || window || index>=game.actors.size()) return;
    if(index>=0 && game.uses.contains(game.actors.at(index).name)){composite(game.actors.at(index).name);return;}
    const bool creating=index<0;
    auto initial=creating?TileActor{}:game.actors.at(index);
    if(creating) {
        int n=1;
        do initial.name="Actor"+QString::number(n++);
        while(std::any_of(game.actors.cbegin(),game.actors.cend(),[&](const auto &a){return a.name==initial.name;}));
        bool found=false;
        for(int y=0;y<game.rows.size() && !found;++y) for(int x=0;x<game.rows.first().size();++x) {
            if(game.rows[y][x]=='.' && !game.blocked({x,y}) && game.actorAt({x,y})<0) {
                initial.position={x,y};found=true;break;
            }
        }
    }
    auto &dialog=*new ToolForm(this);
    dialog.setWindowTitle(creating?"New actor":"Edit actor · "+initial.name);
    auto *form=new QFormLayout(&dialog);
    auto &name=dialog.control<QLineEdit>(initial.name);
    name.setObjectName("ActorName");name.setMaxLength(20);name.setReadOnly(!creating);
    form->addRow("Name / signal",&name);
    if(!creating && initial.behavior=="still" && !initial.damage) {
        auto *group=new QPushButton("Group sprites…");
        group->setObjectName("ActorGroup");
        group->setToolTip("Start with this saved part. Apply any actor changes before grouping.");
        form->addRow(group);
        connect(group,&QPushButton::clicked,&dialog,[this,initial]{
            composite({},{},initial.name);
        });
    }
    auto number=[&](QString label,QString id,int low,int high,int value) {
        auto *spin=&dialog.control<QSpinBox>();
        spin->setObjectName(id);spin->setRange(low,high);spin->setValue(value);
        form->addRow(label,spin);
        return spin;
    };
    auto *x=number("Column (X)","ActorX",0,game.rows.first().size()-1,initial.position.x());
    auto *y=number("Row (Y)","ActorY",0,game.rows.size()-1,initial.position.y());
    auto &behavior=dialog.control<QComboBox>();
    behavior.setObjectName("ActorBehavior");
    behavior.addItem("Stand still","still");behavior.addItem("Patrol horizontally","horizontal");
    behavior.addItem("Patrol vertically","vertical");behavior.addItem("Chase player","chase");
    behavior.addItem("Find player around walls","navigate");
    behavior.addItem("Patrol route","route");
    behavior.addItem("Ground patrol","ground");
    behavior.setCurrentIndex(behavior.findData(initial.behavior));
    form->addRow("Behavior",&behavior);
    auto &points=dialog.control<QLineEdit>();
    points.setObjectName("ActorRoute");
    points.setPlaceholderText("2,1;5,3");
    QStringList path;
    for(auto p:initial.route) path<<QString("%1,%2").arg(p.x()).arg(p.y());
    points.setText(path.join(';'));
    auto &map=dialog.control<PatrolMap>(game,points);
    form->addRow("Draw patrol",&map);
    form->addRow("Points (X,Y)",&points);
    auto *radius=number("Pursuit radius","ActorRadius",0,64,initial.radius);
    radius->setSpecialValueText("Patrol only");
    map.setObjectName("PatrolPreview");
    auto showRoute=[form,&behavior,&map,&points,radius,x,y,tip=map.toolTip()] {
        bool on=behavior.currentData()=="route";
        const bool walk=behavior.currentData()=="ground";
        if(walk)map.ground=[x,y]{return QPoint(x->value(),y->value());};
        else map.ground={};
        map.setToolTip(walk?"Turns at a wall, map edge or unsupported cell. The yellow endpoints follow terrain edits.":tip);
        if(auto *label=qobject_cast<QLabel*>(form->labelForField(&map)))label->setText(walk?"Turn points":"Draw patrol");
        form->setRowVisible(&map,on || walk);map.update();
        form->setRowVisible(&points,on); form->setRowVisible(radius,on);
    };
    connect(&behavior,&QComboBox::currentIndexChanged,&dialog,showRoute);
    showRoute();
    for(auto *spin:{x,y})connect(spin,&QSpinBox::valueChanged,&map,[&map]{map.update();});
    auto *pace=number("Move every","ActorPace",1,16,initial.pace);
    auto stepUnit=[pace](int n){pace->setSuffix(n==1?" step":" steps");};
    stepUnit(initial.pace);
    connect(pace,&QSpinBox::valueChanged,pace,stepUnit);
    pace->setEnabled(behavior.currentIndex()!=0);
    connect(&behavior,&QComboBox::currentIndexChanged,pace,[pace](int i){pace->setEnabled(i!=0);});
    auto *damage=number("Contact damage","ActorDamage",0,100,initial.damage);
    auto &image=dialog.keep<QString>(initial.pixels);
    auto &pixels=dialog.control<PixelGrid>(image);
    auto &colors=dialog.control<QComboBox>();
    colors.addItems(tile_art::colorNames);colors.setCurrentIndex(2);
    connect(&colors,&QComboBox::currentIndexChanged,&dialog,[&pixels](int c){pixels.color=c;});
    form->addRow("Paint color",&colors);
    form->addRow("Sprite",&pixels);
    auto &hint=dialog.control<QLabel>("Surviving contact sends the actor’s name to Signal received. Use 0 damage for a friendly actor.");
    hint.setWordWrap(true);hint.setMinimumWidth(255);
    form->addRow(&hint);
    auto &buttons=dialog.control<QDialogButtonBox>(QDialogButtonBox::Ok|QDialogButtonBox::Cancel);
    form->addRow(&buttons);
    auto apply=[this,&dialog,&hint,&name,&behavior,&image,&points,radius,x,y,pace,damage,index,initial,creating](bool remove) {
        if(board->mode!=TileBoard::Editing || window) {hint.setText("Stop Play first.");return;}
        if(!creating && (index>=game.actors.size() || game.actors.at(index).json()!=initial.json())) {
            hint.setText("The actor changed. Reopen its editor.");return;
        }
        auto next=game;
        if(remove) next.actors.removeAt(index);
        else {
            QJsonObject patch{{"name",name.text().trimmed()},{"x",x->value()},{"y",y->value()},
                {"behavior",behavior.currentData().toString()},{"pace",pace->value()},{"damage",damage->value()},{"pixels",image}};
            if(behavior.currentData()=="route") {
                QJsonArray path;
                for(auto pair:points.text().split(';',Qt::SkipEmptyParts)) {
                    bool okX,okY;
                    int x=pair.section(',',0,0).toInt(&okX),y=pair.section(',',1).toInt(&okY);
                    if(!okX || !okY) {hint.setText("Enter points like 2,1;5,3.");return;}
                    path.append(QJsonArray{x,y});
                }
                patch["route"]=path;patch["radius"]=radius->value();
            }
            auto issue=next.editActor(patch,creating);
            if(!issue.isEmpty()) {hint.setText(issue);return;}
        }
        if(auto issue=next.validateComposites();!issue.isEmpty()){hint.setText(issue);return;}
        if(next.json()!=game.json()) {
            beforeEdit();game.actors=std::move(next.actors);refresh();
        }
        dialog.accept();
    };
    if(!creating) connect(buttons.addButton("Remove actor",QDialogButtonBox::DestructiveRole),
                          &QPushButton::clicked,&dialog,[apply]{apply(true);});
    connect(&buttons,&QDialogButtonBox::accepted,&dialog,[apply]{apply(false);});
    connect(&buttons,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);
    dialog.present();
}

void TileWorkspace::settings(int frame) {
    if(ToolForm::resume(this,"TileSettings")) {
        if(frame>=0) {
            auto *tabs=static_cast<ToolShelf*>(QWidget::window()->findChild<QTabWidget*>("StudioTools"));
            tabs->form(tabs->currentIndex())->findChild<QComboBox*>("TileFrames")->setCurrentIndex(frame);
        }
        return;
    }
    auto &dialog=*new ToolForm(this);
    auto &draft=dialog.keep<TileGame>(game);
    draft.initArt();
    const int originalSize=draft.art.size();
    draft.ensureTile(TileGame::maxTiles);
    auto initial=draft.art;
    dialog.setObjectName("TileSettings");
    dialog.setWindowTitle("Game and sprites");
    auto &columns=dialog.control<QSpinBox>();auto &rows=dialog.control<QSpinBox>();
    columns.setObjectName("TileColumns");rows.setObjectName("TileRows");
    columns.setRange(qMax(3,game.start().x()+1),TileGame::maxColumns);
    rows.setRange(qMax(3,game.start().y()+1),TileGame::maxRows);
    columns.setValue(game.rows.first().size());rows.setValue(game.rows.size());
    auto &form=*new QFormLayout(&dialog);
    auto &title=dialog.control<QLineEdit>(draft.title); title.setMaxLength(28);
    auto &goal=dialog.control<QComboBox>();
    goal.setObjectName("TileGoal");
    goal.addItem("Collect all gems","collectAll");
    goal.addItem("Rules","rules");
    goal.setCurrentIndex(goal.findData(draft.goal()));
    goal.setToolTip("Rules makes gems optional. Use End game in the Node Editor to win.");
    auto &objective=dialog.control<QLineEdit>(draft.objective);
    objective.setObjectName("TileObjective");
    objective.setMaxLength(28);
    objective.setPlaceholderText("Reach the goal");
    objective.setToolTip("Shown at the start of the level. Change how to win in the Node Editor.");
    auto &hint=dialog.control<QLabel>("Gems are optional. Add Reach exit or connect a trigger to End game in the Node Editor.");
    hint.setWordWrap(true);
    auto &sound=dialog.control<QCheckBox>("Play pickup sound"); sound.setChecked(draft.sound);
    auto &frames=dialog.control<QComboBox>();auto &colors=dialog.control<QComboBox>();
    frames.addItems({"Player · frame 1","Player · frame 2","Gem · frame 1","Gem · frame 2"});
    for(int i=3;i<=8;i++) frames.addItem(QString("Player · frame %1").arg(i));
    for(int i=1;i<=TileGame::maxTiles;i++) frames.addItem(QString("Tile %1").arg(i));
    colors.addItems(tile_art::colorNames); colors.setCurrentIndex(2);
    auto &pixels=dialog.control<PixelGrid>(draft);
    connect(&frames,&QComboBox::currentIndexChanged,&dialog,[&](int i){ pixels.frame=i; pixels.update(); });
    frames.setObjectName("TileFrames");
    if(frame>=0)frames.setCurrentIndex(frame);
    connect(&colors,&QComboBox::currentIndexChanged,&dialog,[&](int i){ pixels.color=i; });
    form.addRow("Game title",&title); form.addRow("Win condition",&goal);
    form.addRow("Objective",&objective); form.addRow(&hint);
    auto showRules=[&] {
        const bool rules=goal.currentData()=="rules";
        form.setRowVisible(&objective,rules);
        form.setRowVisible(&hint,rules);
    };
    connect(&goal,&QComboBox::currentIndexChanged,&dialog,showRules);
    showRules();
    form.addRow(&sound); form.addRow("Columns",&columns); form.addRow("Rows",&rows); form.addRow("Sprite",&frames);
    if(!game.beatmap.isEmpty()) {
        form.setRowVisible(&goal,false);form.setRowVisible(&objective,false);form.setRowVisible(&hint,false);
        form.setRowVisible(&sound,false);form.setRowVisible(&columns,false);form.setRowVisible(&rows,false);
        auto &target=dialog.control<QLabel>(game.goalText()+". Change Target (%) in Beatmap.");
        target.setWordWrap(true);
        form.insertRow(1,&target);
    }
    form.addRow("Paint color",&colors); form.addRow(&pixels);
    auto &animate=dialog.control<QPushButton>("Sprite Animator…");
    form.addRow(&animate);
    auto &generate=dialog.control<QPushButton>("Generate tile…");
    auto &problem=dialog.control<QLabel>();
    problem.setWordWrap(true);
    form.addRow(&generate);
    form.addRow(&problem);
    auto openAnimator=[&](bool generated=false){
        int i=0,slot=frames.currentIndex();
        auto seq=sprites::tiles(draft,slot,i);
        const auto original=seq.frames;
        problem.clear();
        if(generated) {
            auto recipe=author::pickGenerator(&dialog,{});
            if(recipe.isEmpty())return;
            auto issue=sprites::generatedTile(recipe,seq.frames[i]);
            if(!issue.isEmpty()){problem.setText(issue);return;}
        }
        sprites::edit(&dialog,seq,[&draft,&pixels,slot,original](const sprites::Sequence &result){
            int selected=0;
            if(sprites::tiles(draft,slot,selected).frames!=original)
                return QString("Tile pixels changed. Reopen this sprite before applying.");
            sprites::storeTiles(draft,slot,result);
            pixels.update();
            return QString();
        },i,"tile:"+QString::number(slot));
    };
    connect(&animate,&QPushButton::clicked,&dialog,[openAnimator]{openAnimator();});
    auto *generateFrame=new QAction("Generate tile…",&pixels);
    connect(generateFrame,&QAction::triggered,&dialog,[openAnimator]{openAnimator(true);});
    connect(&generate,&QPushButton::clicked,generateFrame,&QAction::trigger);
    pixels.setFocusPolicy(Qt::StrongFocus);
    auto *editFrame=new QAction("Edit in Sprite Animator…",&pixels);
    connect(editFrame,&QAction::triggered,&dialog,[openAnimator]{openAnimator();});
    for(QWidget *control:{static_cast<QWidget*>(&pixels),static_cast<QWidget*>(&frames)}) {
        control->addAction(editFrame);
        control->addAction(generateFrame);
        if(control==&frames)control->setContextMenuPolicy(Qt::ActionsContextMenu);
        control->setToolTip("Right-drag erases pixels. Shift+F10 or Menu opens the frame commands.");
        for(auto key:{QKeySequence(Qt::Key_Menu),QKeySequence("Shift+F10")}) {
            auto *shortcut=new QShortcut(key,control);
            shortcut->setContext(Qt::WidgetShortcut);
            connect(shortcut,&QShortcut::activated,control,[control,editFrame,generateFrame]{
                QMenu menu;menu.addAction(editFrame);menu.addAction(generateFrame);menu.exec(control->mapToGlobal(control->rect().center()));
            });
        }
    }
    auto &cropHint=dialog.control<QLabel>();
    cropHint.setObjectName("TileCropIssue");
    cropHint.setWordWrap(true);
    form.addRow(&cropHint);
    cropHint.hide();
    auto &buttons=dialog.control<QDialogButtonBox>(QDialogButtonBox::Ok|QDialogButtonBox::Cancel);
    form.addRow(&buttons);
    connect(&buttons,&QDialogButtonBox::accepted,&dialog,[this,&dialog,&columns,&rows,&cropHint,original=game] {
        if(board->mode!=TileBoard::Editing || window || game.art!=original.art || game.frames!=original.frames || game.title!=original.title || game.sound!=original.sound ||
           game.rulesGoal!=original.rulesGoal || game.objective!=original.objective ||
           game.rows.size()!=original.rows.size() || game.rows.first().size()!=original.rows.first().size() || columns.value()<=game.start().x() || rows.value()<=game.start().y()) {
            cropHint.setText(board->mode!=TileBoard::Editing || window?"Stop Play first.":
                             "The map or artwork changed. Cancel and reopen Game and sprites.");
            cropHint.show();
            return;
        }
        if(!game.uses.isEmpty() || !game.pits.isEmpty() || !game.groundPatrols().isEmpty()) {
            auto proposed=game;
            proposed.resizeMap(columns.value(),rows.value());
            auto issue=proposed.validateComposites();
            if(issue.isEmpty())issue=proposed.terrainIssue();
            if(!issue.isEmpty()) {
                cropHint.setText(issue);
                cropHint.show();
                return;
            }
        }
        dialog.accept();
    });
    connect(&buttons,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);
    connect(&dialog,&QDialog::accepted,this,[this,&draft,&title,&goal,&objective,&sound,&columns,&rows,initial,originalSize] {
        // Keep painting and gameplay changes made while this tab was open.
        for(const auto &actor:game.actors) if(actor.position.x()>=columns.value() || actor.position.y()>=rows.value()) {
            QMessageBox::information(this,"Crop map","Move "+actor.name+" inside the new bounds before cropping.");
            return;
        }
        for(const auto &actor:game.actors) for(auto point:actor.route)
            if(point.x()>=columns.value() || point.y()>=rows.value()) {
                QMessageBox::information(this,"Crop map","Move the patrol points inside the new bounds first.");return;
            }
        draft.sources=game.sources;draft.uses=game.uses;draft.pits=game.pits;
        draft.actors=game.actors;
        draft.rows=game.rows;
        draft.layers=game.layers;
        draft.rules=game.rules;draft.beatmap=game.beatmap;
        draft.title=title.text().trimmed(); if (draft.title.isEmpty()) draft.title=game.title;
        draft.sound=sound.isChecked();
        const auto issue=draft.setGoal(goal.currentData().toString(),objective.text());
        if(!issue.isEmpty()) {QMessageBox::information(this,"Game and sprites",issue);return;}
        if((columns.value()<game.rows.first().size() || rows.value()<game.rows.size()) &&
           QMessageBox::question(this,"Crop map","Remove cells outside the new size on all layers?")!=QMessageBox::Yes) return;
        draft.resizeMap(columns.value(),rows.value());
        if(game.art.isEmpty() && initial==draft.art) draft.art.clear();
        else while(draft.art.size()>originalSize && draft.art.last()==initial.last()) draft.art.removeLast();
        if(!draft.validateComposites().isEmpty() || !draft.terrainIssue().isEmpty())return;
        if (draft.json()==game.json()) return;
        beforeEdit(); game=std::move(draft); refresh();
    });
    dialog.present();
}
bool TileWorkspace::editingMap() const {
    return board->mode==TileBoard::Editing && !window && game.beatmap.isEmpty();
}

void TileWorkspace::deselect() {
    board->resetBrush();
    if(auto *action=group->checkedAction())action->setChecked(false);
    tiles->setCurrentIndex(-1);
    board->setFocus();
    syncControls();
}

QJsonObject TileWorkspace::brushState() const {
    if(!board->selectedActor.isEmpty())return {{"active",false},{"actor",board->selectedActor},{"layer","Gameplay"}};
    if(!board->armed)return {{"active",false}};
    QJsonObject state{{"active",true},{"layer",layers->currentText()}};
    if(board->layer==1 || board->layer==2) {
        state["slot"]=board->tileId;
        state["pending"]=!board->pendingArt.isEmpty();
        state["pixels"]=board->pendingArt.isEmpty()?tile_library::pixels(game,board->tileId):board->pendingArt;
    } else state["mark"]=QString(QChar(board->layer==3?'#':board->brush));
    return state;
}

QJsonObject TileWorkspace::pickCell(QPoint cell,bool preview) {
    const auto x=cell.x(),y=cell.y();
    if(!editingMap() || !board->canNavigate() || x<0 || y<0 || y>=game.rows.size() || x>=game.rows.first().size())
        return {{"error","Choose a cell inside the editable map."}};
    // Match the rendering order. A composite can also be hit on a wing.
    const auto composites=game.compositesAt(cell);
    const int actor=game.actorAt(cell);
    if(actor>=0 || !composites.isEmpty()) {
        const auto name=actor>=0?game.actors[actor].name:composites.first();
        if(!preview) {
            deselect();
            layers->setCurrentIndex(0);
            board->selectedActor=name;
            board->selectedCell=cell;
            board->update();
            syncControls();
        }
        return {{"active",false},{"actor",name},{"layer","Gameplay"}};
    }
    QJsonObject choice;
    const auto mark=game.rows[y][x];
    const int front=game.tileAt(1,x,y),back=game.tileAt(0,x,y);
    if(game.pitAt(cell)>=0)choice={{"mark","!"}};
    else if(game.cell(2,x,y)=='#' && (board->layer==3 || (front<1 && back<1 && mark=='.')))
        choice={{"layer","Collision"},{"mark","#"}};
    else if(front>0)choice={{"layer","Foreground"},{"slot",front}};
    else if(mark!='.' || back<1)choice={{"mark",QString(mark)}};
    else choice={{"layer","Background"},{"slot",back}};
    auto result=selectBrush(choice,preview);
    if(!preview && !result.contains("error")) {
        board->selectedCell=cell;
        board->update();
    }
    return result;
}

QJsonObject TileWorkspace::selectBrush(const QJsonObject &request,bool preview) {
    auto error=[](QString message){return QJsonObject{{"error",message}};};
    if(!editingMap() || !board->canNavigate())return error("Finish the current interaction and open an editable tile map.");
    if(request==QJsonObject{{"active",false}}) {
        if(!preview)deselect();
        return {{"active",false}};
    }
    if(request.contains("pick")) {
        const auto at=request["pick"].toArray();
        if(request.size()!=1 || at.size()!=2)return error("Use pick=[x,y].");
        return pickCell({at[0].toInt(-1),at[1].toInt(-1)},preview);
    }
    if(request.contains("mark")) {
        const auto mark=request["mark"].toString();
        const auto layer=request.value("layer").toString("Gameplay");
        const bool collision=layer=="Collision";
        if(request.size()!=1+request.contains("layer") || mark.size()!=1 ||
           (request.contains("layer") && !request["layer"].isString()) ||
           (collision?mark!="#":layer!="Gameplay" || !QString(".#*P!").contains(mark)))return error("Choose a Gameplay mark or Collision #.");
        if(!preview) {
            if(collision) {
                board->resetBrush();
                layers->setCurrentIndex(3);
                board->armed=true;
                syncControls();
            } else for(auto *action:group->actions())if(action->data().toString()==mark) {
                if(!action->isChecked())action->trigger();
                break;
            }
        }
        return {{"active",true},{"layer",layer},{"mark",mark}};
    }
    for(auto key:request.keys())if(key!="slot" && key!="pixels" && key!="layer" && key!="replace")
        return error("Choose a slot or artwork, or use active=false to deselect.");
    const int layer=request.contains("layer")?layers->findText(request["layer"].toString()):board->layer==2?2:1;
    if(layer!=1 && layer!=2)return error("Choose Background or Foreground.");
    const auto art=request["pixels"].toString();
    if(request.contains("pixels") && !tile_library::valid(art))return error("Choose 64 palette digits from 0 to 7.");
    if(request.contains("replace") && (!request.contains("slot") || art.isEmpty() || !request["replace"].isBool()))
        return error("Supply slot and pixels to replace a tile.");
    const int slot=request.contains("slot")?request["slot"].toInt():art.isEmpty()?0:tile_library::available(game,art);
    if(slot<1 || slot>TileGame::maxTiles)return error("Choose a tile slot from 1 to 255. No free slot? Review a replacement first.");
    const auto original=tile_library::pixels(game,slot);
    const bool pending=!art.isEmpty() && original!=art;
    if(pending && request.contains("slot") && !request["replace"].toBool())
        return error("Review this slot and set replace=true to change its artwork.");
    if(!preview) {
        board->resetBrush();
        layers->setCurrentIndex(layer);
        QSignalBlocker block(tiles);
        tiles->setCurrentIndex(slot-1);
        board->tileId=slot;
        board->armed=true;
        board->selectedArt=art;
        if(pending)board->pendingArt=art;
        board->update();
        syncControls();
    }
    return {{"active",true},{"layer",layers->itemText(layer)},{"slot",slot},{"pending",pending},{"pixels",pending?art:original}};
}

void TileWorkspace::beatmap() { board->editBeat(); }
void TileWorkspace::refresh() {
    board->sourceChanged();
    if(!board->selectedActor.isEmpty() && (!board->selectedCell ||
       pickCell(*board->selectedCell,true)["actor"]!=board->selectedActor))board->resetBrush();
    if(!board->selectedArt.isEmpty()) {
        // Keep the brush through an erase or Undo only if it still fits
        // without replacing other artwork. Reconfirm explicit replacements.
        const auto art=board->selectedArt;
        if(tile_library::pixels(game,board->tileId)==art)board->pendingArt.clear();
        else if(tile_library::available(game,art)==board->tileId)board->pendingArt=art;
        else {
            board->resetBrush();
            tiles->setCurrentIndex(-1);
        }
    }
    for(auto *preview:QWidget::window()->findChildren<QWidget*>("PatrolPreview"))preview->update();
    board->update(); syncControls();
}
void TileWorkspace::syncControls() {
    const auto *active=separate ? separate : board;
    commands.editTile->setEnabled(tiles->currentIndex()>=0);
    noBrush->setEnabled(editingMap() && (board->armed || !board->selectedActor.isEmpty()));
    if(commands.actors)commands.actors->setChecked(!board->selectedActor.isEmpty());
    syncLibrary();
    board->setToolTip(board->mode==TileBoard::Editing ? board->controlHint() : QString());
    if (separate) separateHint->setText(separate->controlHint());
    if (controlsChanged)
        controlsChanged(active->mode==TileBoard::Editing ? "Play" : active->paused ? "Resume" : "Pause",
                        active->mode!=TileBoard::Editing, board->mode==TileBoard::Editing, board->controlHint());
}
void TileWorkspace::debugWith(PlayDebugger *debug) {board->debugger=debug;}
QWidget *TileWorkspace::inputTarget() const {return separate ? separate : board;}
QJsonObject TileWorkspace::mapView(const QJsonObject &args) {
    using studio_mcp::error;
    if(args.contains("view") || (args.contains("target") && args["target"]!="tiles"))
        return error("Use target tiles in Tile Map.");
    if(window || !board->canNavigate())
        return error("Finish the current interaction and open an editable tile map.");
    const auto motion=args["motion"].toString();
    const bool distance=args.contains("dx") || args.contains("dy");
    for(auto key:{"dx","dy"})
        if(args.contains(key) && (!args[key].isDouble() || !std::isfinite(args[key].toDouble()) ||
            std::abs(args[key].toDouble())>10000))return error("Use a pixel distance between -10000 and 10000.");
    const QPointF delta(args["dx"].toDouble(),args["dy"].toDouble());
    if(args.contains("motion") || distance) {
        if(motion=="fit") {
            if(distance)return error("Full Map takes no distance.");
        } else if(motion=="pan") {
            if(delta.toPoint().isNull())return error("Pan at least one pixel.");
        } else if(motion=="zoom") {
            if(delta.isNull() || delta.x()!=0)return error("Zoom takes a nonzero dy only.");
        } else return error("Choose pan, zoom or fit.");
        if(!args["preview"].toBool()) {
            if(motion=="pan")board->navigate(1,{},delta.toPoint());
            else board->navigate(motion=="fit" ? 0 : 1./view_nav::zoomFactor(delta.y()),board->rect().center());
        }
    }
    const auto map=board->mapRect();
    return {{"target","tiles"},{"view","Tile Map"},{"motions",QJsonArray{"pan","zoom","fit"}},
            {"camera",QJsonObject{{"cell",map.width()/game.rows.first().size()},{"origin",QJsonArray{map.x(),map.y()}}}}};
}
PlayState *TileWorkspace::liveState(bool includeFinished) {return (separate ? separate : board)->liveState(includeFinished);}
QJsonObject TileWorkspace::playStatus() const {return (separate ? separate : board)->playStatus();}
bool TileWorkspace::routeActive() const {return board->route.active();}
bool TileWorkspace::routeReplaying() const {return board->route.replaying();}
QJsonObject TileWorkspace::routeStatus(bool includeFrames) const {
    const auto &route=board->route;
    auto info=route.status();
    info["canRestore"]=board->clearedRoute.has_value() && route.frames.isEmpty() && !route.active();
    if(includeFrames && !route.frames.isEmpty())info["recording"]=route.document();
    return info;
}

QString TileWorkspace::routeCommand(const QString &operation,const QString &scene,int revision,const QString &path,bool preview) {
    auto &route=board->route;
    if(operation=="stop") {
        if(!route.active())return "No active route.";
        if(!preview)stop();
        return {};
    }
    if(separate || board->mode!=TileBoard::Editing)return "Stop Play before starting a route.";
    if(operation=="clear") {
        if(route.frames.isEmpty())return "No route to clear.";
        if(!preview) {
            board->clearedRoute=std::move(route);
            route={};
        }
        return {};
    }
    if(operation=="restore") {
        if(!board->clearedRoute || !route.frames.isEmpty())return "No cleared route to restore.";
        if(!preview) {
            route=std::move(*board->clearedRoute);
            board->clearedRoute.reset();
        }
        return {};
    }
    if(operation=="save") {
        if(route.frames.isEmpty())return "Record a route first.";
        if(QFileInfo::exists(path))return "Choose a new route name.";
        const auto data=QJsonDocument(route.document()).toJson(QJsonDocument::Compact);
        if(data.size()>TileRoute::maxBytes)return "Route exceeds 4 MiB.";
        if(!preview)return studio_mcp::writeNew(path,data)["error"].toString();
        return {};
    }
    if(!game.beatmap.isEmpty())return "Choose a tile scene without a beatmap.";
    const auto target=screen?screen():GameTarget{};
    const auto source=QJsonDocument(QJsonArray{game.json(),target.display.id,target.inputs}).toJson(QJsonDocument::Compact);
    const auto fingerprint=QString::fromLatin1(QCryptographicHash::hash(source,QCryptographicHash::Sha256).toHex());
    if(operation=="load" || operation=="record") {
        if(!route.frames.isEmpty())return "Clear the current route first. Save it before clearing to keep a copy.";
        if(operation=="load") {
            QFile f(path);
            if(!QFileInfo(path).isFile() || !f.open(QIODevice::ReadOnly) || f.size()>TileRoute::maxBytes)
                return "Choose an existing route up to 4 MiB.";
            TileRoute loaded;
            const auto issue=loaded.load(f.read(TileRoute::maxBytes),scene,fingerprint);
            if(issue.isEmpty() && !preview) {
                route=std::move(loaded);
                board->clearedRoute.reset();
            }
            return issue;
        }
    } else if(operation=="replay" || operation=="compare") {
        if(route.frames.isEmpty())return "Record a route first.";
        if(route.header["fingerprint"]!=fingerprint || route.header["scene"]!=scene)
            return "The scene, board or inputs changed. Restore the original or record a new route.";
    } else return "Choose record, replay, compare, stop, clear, restore, save or load.";
    const auto issue=game.playError();
    if(!issue.isEmpty() || preview)return issue;
    board->setTarget(target);
    board->clearedRoute.reset();
    route.start(operation,scene,fingerprint,revision);
    board->begin();
    syncControls();
    return {};
}
QJsonObject TileWorkspace::flowState() const {return (separate ? separate : board)->flowState();}
int TileWorkspace::traceRow() const { return (separate ? separate : board)->traceRow(); }
QString TileWorkspace::inspectPlay() const {
    return (separate ? separate : board)->inspectPlay();
}
bool TileWorkspace::paused() const {
    return (separate ? separate : board)->paused;
}
void TileWorkspace::updateRules() {
    (separate ? separate : board)->updateRules();
}
void TileWorkspace::togglePlay() {
    auto *active=separate ? separate : board;
    if ((active->paused || active->mode==TileBoard::Editing) && applyNodes && !applyNodes()) return;
    if (active->mode==TileBoard::Editing) {
        const auto error=game.playError();
        if (!error.isEmpty()) { QMessageBox::information(this,"Play",error); return; }
        if (screen) active->setTarget(screen());
        active->begin();
    } else active->pause();
    syncControls();
}
void TileWorkspace::separatePlay() {
    if (window) { window->raise(); window->activateWindow(); separate->setFocus(); return; }
    if (board->mode!=TileBoard::Editing) { board->setFocus(); return; }
    const auto error=game.playError();
    if (!error.isEmpty()) { QMessageBox::information(this,"Play",error); return; }
    window=new QDialog(this,Qt::Window); window->setWindowTitle("Play — "+game.title);
    window->resize(480,480); auto *layout=new QVBoxLayout(window);
    separate=new TileBoard(game,window); separate->debugger=board->debugger; layout->addWidget(separate);
    separateHint = new QLabel(window);
    layout->addWidget(separateHint);
    separate->modeChanged = [this] { syncControls(); };
    connect(new QShortcut(QKeySequence(Qt::Key_F5),window),&QShortcut::activated,this,&TileWorkspace::togglePlay);
    connect(window,&QDialog::finished,this,[this]{ separate->finish(); window->deleteLater(); window=nullptr; separate=nullptr; separateHint=nullptr; syncControls(); });
    if (screen) separate->setTarget(screen());
    window->show(); separate->begin(); syncControls();
}
void TileWorkspace::stop() {
    if (window) window->reject();
    board->finish(); syncControls();
}

QJsonObject tileFlowState(QWidget *level) {return static_cast<TileBoard*>(level)->flowState();}

QString tileLevelReport(QWidget *level) {
    return static_cast<TileBoard*>(level)->inspectPlay();
}

QWidget *playTileLevel(TileGame &game, QWidget *parent, const GameTarget &target, std::function<void(bool)> done,const QJsonObject &carry,int seed) {
    auto *board=new TileBoard(game,parent);
    board->setTarget(target);
    board->modeChanged=[]{};
    board->scripted=seed>=0;
    board->routeSeed=seed;
    board->levelEnded=std::move(done);
    board->begin();
    board->startLevel(carry);
    if(board->scripted) board->advance(0);
    return board;
}

QJsonObject tickTileRoute(QWidget *level,int ms,int previous,int key) {
    auto *board=static_cast<TileBoard*>(level);
    if(ms) {board->tick(ms,previous,key);return {};}
    return board->routeState();
}
