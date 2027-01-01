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
#include "input_map.hpp"
#include "tile_edit.hpp"
#include "canvas_feedback.hpp"
#include <QCursor>
#include <QPaintEvent>
#include "pie_menu.hpp"
#include <QToolBar>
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
const QColor palette[] = {Qt::transparent, QColor("#fff2c9"), QColor("#edb44e"), QColor("#59bba8")};

void sprite(QPainter &p, QRect area, const QString &frame) {
    for (int y=0; y<8; ++y) for (int x=0; x<8;) {
        const int first=x++;
        while(x<8 && frame[y*8+x]==frame[y*8+first])++x;
        const int color = frame[y*8+first].digitValue();
        if (!color) continue;
        const int x0=first*area.width()/8, y0=y*area.height()/8;
        p.fillRect(area.x()+x0, area.y()+y0, x*area.width()/8-x0, (y+1)*area.height()/8-y0, palette[color]);
    }
}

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
        connect(&logicTimer,&QTimer::timeout,this,[this] {
            if(debugger && debugger->paused) return;
            if (mode!=Walking || paused || !state.dialogue.isEmpty() || !needsTick()) { logicTimer.stop(); return; }
            const auto dt=logicTime.restart();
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
            const auto prior=m.flight.displacement().toPoint();
            m.tick(int(qMin<qint64>(dt,3600000)),player,
                [this](QPoint p){return session.blocked(p);},
                [this](QPoint p){movePlayer(p);return !restored && mode==Walking && state.dialogue.isEmpty();});
            if(mode!=Walking || !state.dialogue.isEmpty()) return;
            if(prior!=m.flight.displacement().toPoint()) {
                pendingStep={"zones"};
                resumeStep();
                if(mode!=Walking || !state.dialogue.isEmpty()) {modeChanged();return;}
            }
            if(m.physics && m.follow)
                camera.advance(actorPoint(),{int(field.first().size()),int(field.size())},visibleCells(),int(dt));
            else camera.tracking=false;
            animate(int(dt));update();
            state.advance(int(qMin<qint64>(dt,3600000)),[this](const QString &event) {
                runRules(event);
                if (mode==Won) modeChanged();
                update();
            });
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
    int actorUnder(QPoint pixel) const {
        const auto map=mapRect();
        if(!map.contains(pixel)) return -1;
        const int size=map.width()/source.rows.first().size();
        return source.actorAt({(pixel.x()-map.x())/size,(pixel.y()-map.y())/size});
    }
    void contextAt(QPoint pixel) {
        if(editBeat && !source.beatmap.isEmpty()){editBeat();return;}
        const int i=actorUnder(pixel);
        if(i>=0 && editActor) editActor(i);
        else brushPie(mapToGlobal(mapRect().contains(pixel)?pixel:mapRect().center()));
    }
    QJsonArray actorPositions() const {
        QJsonArray result;
        const auto &flight=state.motion.flight;
        if(mode!=Editing) for(const auto &a:session.actors) {
            QPointF pos=a.position;
            if(flight.carries(a.position,a.behavior)) pos+=flight.displacement();
            result.append(QJsonObject{{"name",a.name},{"x",pos.x()},{"y",pos.y()},{"waypoint",a.waypoint},{"returning",a.returning},{"phase",a.phase},{"direction",a.direction}});
        }
        return result;
    }
    int layer=0,tileId=1,clipFrame=0,elapsed=0;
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
        tracks.sync(state);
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
    char brush='#';
    ViewportShading shading = ViewportShading::Textured;
    std::function<void()> record, edited, modeChanged;
    std::function<void(bool)> levelEnded;
    PlayDebugger *debugger=nullptr;
    QJsonObject playStatus() const {
        if(mode==Editing || mode==Title) return {{"mode",mode==Editing ? "editing" : "title"}};
        return {{"mode",mode==Won ? "finished" : paused ? "paused" : "playing"},
                {"score",score},{"beatmap",beat.status()},{"x",player.x()},{"y",player.y()},{"failed",failed}};
    }
    QJsonObject flowState() const { return state.snapshot(items); }
    PlayState *liveState(bool includeFinished=false) {return mode==Walking || (includeFinished && mode==Won) ? &state : nullptr;}
    bool failed=false;
    TileCamera camera;
    QPointF actorPoint() const {
        auto delta=state.motion.offset;
        if(delta.x() && session.blocked(player+QPoint(delta.x()>0 ? 1 : -1,0))) delta.setX(0);
        if(delta.y() && session.blocked(player+QPoint(0,delta.y()>0 ? 1 : -1))) delta.setY(0);
        return QPointF(player)+delta;
    }
    void startLevel(const QJsonObject &carry={}) {
        camera.tracking=false;
        tracks.stop();
        session.actors=source.actors;
        field=session.rows; player=session.start(); score=0; mode=Walking;
        logicTimer.stop();
        items.clear(); state={}; cutPlayback={}; notice.clear(); ending.clear(); failed=false;
        state.controls.project=game_input::resolve(inputs,"desktop");
        state.random=QRandomGenerator::global()->bounded(65536);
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
        return QString("%1    Score %2\n%3").arg(paused ? "Paused" : mode==Won ? "Finished" : "Playing")
            .arg(score).arg(state.describe(items));
    }
    QString controlHint() const {
        if (paused) return "F5 to resume";
        if(!source.beatmap.isEmpty() && mode==Editing)return "Click or Shift + F10 to edit the beatmap · F5 to play";
        if(!session.beatmap.isEmpty() && mode==Walking)return beat.lanes==7?"Arrows, 9, letter O and zero · Hold long notes":"Match the arrows on the gold line · Hold long notes";
        switch (mode) {
        case Editing: return "Drag to paint · Right-drag to erase · Esc cancels · Shift + right-click for brushes or Edit actor";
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
        cancelStroke();
        selectedCell.reset();
        session=source; mode=Title; frame=0; paused=false;
        if((session.plain || !session.beatmap.isEmpty()) && !levelEnded)startLevel();
        timer.start(); update(); setFocus();
    }
    void finish() {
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
        paused=!paused;
        if (paused) {
            if(session.beatmap.isEmpty())tracks.stop();
            else {auto frozen=state;frozen.musicPaused=true;tracks.sync(frozen);}
            logicTimer.stop();timer.stop();
        }
        else { tracks.sync(state); syncTimers(); timer.start(); }
        update(); setFocus();
    }
    GameDisplay display=gameDisplays[0];
    QJsonObject inputs;
    void setTarget(const GameTarget &target) {
        display=target.display;
        inputs=target.inputs;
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
    QRect mapRect() const {
        const int top = 32;
        const auto cells=visibleCells();
        if (mode!=Editing) {
            const QRect area=display.safeArea().adjusted(4,scoreHeight()+4,-4,-4);
            const int cell=qMin(area.width()/cells.width(),area.height()/cells.height());
            QRect result(QPoint(),cells*cell);
            result.moveCenter(area.center());
            return result;
        }
        const int cell=std::max(1,std::min((width()-24)/cells.width(),(height()-top-16)/cells.height()));
        const QSize size=cells*cell;
        return QRect(QPoint((width()-size.width())/2,(height()-size.height()+top-16)/2),size);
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
    void drawBoard(QPainter &p,const QRegion &dirty={}) {
        const auto &game=mode==Editing ? (painting ? *painting : source) : session;
        const auto &rows=mode==Walking || mode==Won ? field : game.rows;
        const auto map=mapRect();
        const QSize cells=visibleCells();
        const int cell=map.width()/cells.width();
        const bool gray=mode!=Editing && display.levels;
        const QSize bounds(int(rows.first().size()),int(rows.size()));
        const auto &motion=state.motion;
        const bool platform=mode==Walking && motion.physics;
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
            p.fillRect(r,gray || (game.plain && mode!=Editing) ? QColor(Qt::black) : (x+y)%2 ? floorA : floorB);
            auto marker=[&](const QString &pixels,const QString &label) {
                if(mode!=Editing || !game.plain || pixels!=QString(64,'0'))return;
                p.save();
                p.setPen(QPen(QColor("#78cfb4"),1,Qt::DashLine));
                p.drawRect(r.adjusted(2,2,-3,-3));
                p.drawText(r,Qt::AlignCenter,label);
                p.restore();
            };
            auto art=[&](int layerIndex){
                int tile=game.cell(layerIndex,x,y).digitValue();
                if(tile>0) {
                    sprite(p,r,game.art[5+tile]);
                    if(layerIndex+1==layer)marker(game.art[5+tile],QString::number(tile));
                }
            };
            art(0);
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
        if(platform) {
            const QPoint base=map.topLeft()-scroll;
            const auto &f=motion.flight;
            if(!f.area.isEmpty()) {
                auto drift=f.displacement();
                drift.ry()-=(1.-std::abs(f.phase-480)/480.)*.18;
                const auto origin=base+(drift*cell).toPoint();
                for(const auto &a:game.actors) if(f.carries(a.position,a.behavior))
                    sprite(p,QRect(origin+a.position*cell,QSize(cell,cell)),a.pixels);
                // Bend the two halves of the foreground about the centre.
                const double centre=f.area.x()+f.area.width()*.5;
                for(int x=f.area.left();x<=f.area.right();++x) {
                    const int y=f.area.top(), tile=game.cell(1,x,y).digitValue();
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
            const auto pixels=clipFrame>=0 ? game.playerFrame(clipFrame) : game.frames[frame];
            sprite(p,QRect(base+(actorPoint()*cell).toPoint(),QSize(cell,cell)),
                   pixels.size()==64 ? pixels : game.frames[0]);
            for(int y=visible.top();y<=visible.bottom();++y) for(int x=visible.left();x<=visible.right();++x) {
                if(y==f.area.top() && f.area.contains(x,y)) continue;
                const int tile=game.cell(1,x,y).digitValue();
                if(tile>0) sprite(p,QRect(base+QPoint(x,y)*cell,QSize(cell,cell)),game.art[5+tile]);
            }
        }
        for(const auto &a:game.actors) {
            if(platform && motion.flight.carries(a.position,a.behavior)) continue;
            if(mode!=Editing && a.position==player) continue;
            const auto pt=a.position-start;
            if(!QRect(QPoint(),platform ? visible.size() : cells).contains(pt)) continue;
            const QRect box(map.topLeft()+pt*cell-inset,QSize(cell,cell));
            sprite(p,box,a.pixels);
            if(mode==Editing) {
                p.setPen(a.damage?QColor("#fa847d"):QColor("#64dfc7"));
                p.setBrush(Qt::NoBrush);
                p.drawRect(box.adjusted(0,0,-1,-1));
            }
        }
        if(platform) p.restore();
        p.setPen(Qt::white);
        const auto area=display.safeArea();
        if (mode==Editing || mode==Walking) {
            const auto bar=mode==Editing ? QRect(map.x(),map.y()-30,map.width(),24) :
                       QRect(area.x(),area.y(),area.width(),scoreHeight());
            const auto text=mode==Editing ? QString("%1  ·  %2 × %3 tiles  ·  %4").arg(game.title).arg(rows.first().size()).arg(rows.size())
                       .arg(game.rulesGoal ? (game.goalText().isEmpty()?QString("Rules"):game.goalText()) : QString("%1 gems").arg(game.gemCount())) :
                       !notice.isEmpty() && noticeTime.elapsed()<2500 ? notice : scoreText(true);
            p.drawText(bar,mode==Editing ? Qt::AlignVCenter : Qt::AlignCenter,
                       p.fontMetrics().elidedText(text,Qt::ElideRight,bar.width()));
        }
        if (!paused && mode==Walking) drawWidgets(p,area,state,items,true);
        if (!paused && mode==Walking && !state.dialogue.isEmpty()) drawDialogue(p,area,state);
        if (mode==Title || mode==Won || paused) {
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
            caption(1,paused ? "F5 to resume" : mode==Title ? "Enter to start" : levelEnded ? "Enter to continue" : "Enter to restart");
        }
    }
    QChar mark() const {
        if(strokeButton==Qt::RightButton)return '.';
        if(!layer)return brush;
        return layer==3 ? QChar('#') : QChar('0'+tileId);
    }
    QString brushIssue(QPoint cell) const {
        const auto &game=painting?*painting:source;
        if(!layer && game.rows[cell.y()][cell.x()]=='P' && mark()!='P')return "Move Player start first";
        return tilePaintIssue(game,cell.x(),cell.y(),mark());
    }
    void drawBrush(QPainter &p) const {
        const auto map=mapRect();
        const int unit=map.width()/source.rows.first().size();
        auto box=[=](QPoint cell){return QRect(map.topLeft()+cell*unit,QSize(unit,unit)).adjusted(1,1,-1,-1);};
        if(selectedCell && map.contains(box(*selectedCell)))canvas_feedback::border(p,box(*selectedCell));
        if(!pointer)return;
        if(!map.contains(*pointer)) {
            if(painting)canvas_feedback::hint(p,rect(),*pointer,"Move inside the map",false);
            return;
        }
        const auto pos=*pointer-map.topLeft();
        const QPoint cell(pos.x()/unit,pos.y()/unit);
        const auto issue=brushIssue(cell);
        canvas_feedback::destination(p,box(cell),true,issue.isEmpty());
        if(!issue.isEmpty())canvas_feedback::hint(p,rect(),*pointer,issue,false);
    }
    void cancelStroke() {
        painting.reset();baseMap={};previous.reset();pointer.reset();
        stroke=false;strokeButton=Qt::NoButton;update();
    }
    void leaveEvent(QEvent *) override {pointer.reset();update();}
    void mousePressEvent(QMouseEvent *e) override {
        if(mode!=Editing)return;
        cancelStroke();
        if(!source.beatmap.isEmpty() && editBeat) {editBeat();return;}
        if (brushPie && e->button()==Qt::RightButton && e->modifiers().testFlag(Qt::ShiftModifier)) {
            contextAt(e->pos()); return;
        }
        if ((e->button()!=Qt::LeftButton && e->button()!=Qt::RightButton) || !mapRect().contains(e->pos()))return;
        setFocus();
        strokeButton=e->button();
        painting=source;
        baseMap=source.json();
        pointer=e->pos();
        paintTile(e->pos());
        update();
    }
    void mouseMoveEvent(QMouseEvent *e) override {
        if(mode!=Editing)return;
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
        if(!local || !ordinary(*pointer)) { update(); return; }
        const int pad=unit+3;
        update(QRect(*old,*pointer).normalized().adjusted(-pad,-pad,pad,pad));
        if(drag && !layer)update(QRect(map.x(),map.y()-30,map.width(),24));
    }
    void mouseReleaseEvent(QMouseEvent *e) override {
        if(!painting || e->button()!=strokeButton)return;
        if(previous)paintTile(e->pos());
        if(stroke && source.json()==baseMap && painting->json()!=baseMap) {
            if(record)record();
            source=std::move(*painting);
            selectedCell=previous;
            cancelStroke();
            if(edited)edited();
        } else cancelStroke();
    }
    void contextMenuEvent(QContextMenuEvent *e) override {
        if (mode == Editing && brushPie && e->reason() == QContextMenuEvent::Keyboard) {
            contextAt(mapFromGlobal(QCursor::pos()));
            e->accept();
        } else QWidget::contextMenuEvent(e);
    }
    bool event(QEvent *e) override {
        if(e->type()==QEvent::WindowDeactivate) releaseInputs();
        if(painting && (e->type()==QEvent::Hide || e->type()==QEvent::WindowDeactivate))cancelStroke();
        if(painting && (e->type()==QEvent::ShortcutOverride || e->type()==QEvent::KeyPress) &&
           static_cast<QKeyEvent*>(e)->key()==Qt::Key_Escape) {
            if(e->type()==QEvent::KeyPress)cancelStroke();
            e->accept();
            return true;
        }
        if(mode==Walking && !paused && (e->type()==QEvent::ShortcutOverride || e->type()==QEvent::KeyPress)) {
            auto *key=static_cast<QKeyEvent*>(e);
            if(state.controls.mapped(key->key()) || (!session.beatmap.isEmpty() && rhythm::keyLane(key->key(),beat.lanes)>=0)) {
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
            if (!e->isAutoRepeat()) contextAt(mapFromGlobal(QCursor::pos()));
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
    void advanceActors() {
        int contact=session.advanceActors(player);
        const auto &f=state.motion.flight;
        if(!f.area.isEmpty()) {
            if(contact>=0 && f.carries(player,session.actors[contact].behavior))contact=-1;
            const auto origin=player-f.displacement().toPoint();
            const int flying=session.actorAt(origin);
            if(flying>=0 && f.carries(origin,session.actors[flying].behavior) && (contact<0 || flying<contact))
                contact=flying;
        }
        if(contact>=0) {
            const auto actor=session.actors.at(contact);
            if(actor.damage) {
                state.hp=qMax(0,state.hp-actor.damage);
                runRules(state.hp?"hurt":"death");
                if(!state.hp && ending.isEmpty()) {
                    failed=true;ending="Game over";mode=Won;
                    state.timers.clear();tracks.stop();
                }
            }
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
        tracks.sync(state);
    }
    void paintTile(QPoint pixel) {
        if (mode != Editing) return;
        const auto map = mapRect();
        if (!map.contains(pixel)) {
            previous.reset();
            return;
        }
        const int cell = map.width() / source.rows.first().size();
        const QPoint offset = pixel - map.topLeft();
        const QPoint target(offset.x()/cell, offset.y()/cell);
        const QChar tile = strokeButton == Qt::RightButton ? '.' : brush;
        // Mouse events can span several cells. Only the destination matters for a spawn.
        const QPoint from = layer==0 && tile == 'P' ? target : previous.value_or(target);
        previous = target;
        const QPoint delta = target - from;
        const int steps = std::max({1, std::abs(delta.x()), std::abs(delta.y())});
        for (int i = 1; i <= steps; ++i) {
            const QPoint point = from + delta * (double(i)/steps);
            paintTileCell(*painting,layer,point.x(),point.y(),mark(),[this]{stroke=true;});
        }
    }
    std::optional<TileGame> painting;
    QJsonObject baseMap;
    std::optional<QPoint> selectedCell,pointer;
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
        if (mode!=Walking || !state.dialogue.isEmpty() || !needsTick()) logicTimer.stop();
        else if (!logicTimer.isActive()) { logicTime.start(); logicTimer.start(); }
    }
    bool restored=false;
    void progress() {
        const auto request=state.request;
        state.request.clear();
        // The save key describes the authored level, regardless of where the actors moved.
        const auto identity=QJsonDocument(QJsonArray{"tile-slot-1",source.saveFile,source.saveSchema()}).toJson(QJsonDocument::Compact);
        if (request=="checkpoint" || request=="save") {
            auto data=state.snapshot(items);
            data["x"]=player.x(); data["y"]=player.y(); data["score"]=score;
            data["field"]=QJsonArray::fromStringList(field);
            if(!session.actors.isEmpty()) data["actors"]=session.actorState();
            if (request=="checkpoint") {state.checkpoint=data;notice="Checkpoint set";}
            else notice=state.writeSlot(identity,data) ? "Game saved" : state.slotError;
        } else {
            // Earlier desktop builds used the complete document as the slot key.
            const auto data=request=="respawn" ? state.checkpoint :
                state.readSlot(identity,QJsonDocument(source.json()).toJson(QJsonDocument::Compact));
            QStringList saved;
            for (auto v:data["field"].toArray()) saved<<v.toString();
            const QPoint position(data["x"].toInt(-1),data["y"].toInt(-1));
            bool valid=saved.size()==field.size() && position.x()>=0 && position.y()>=0 &&
                       position.y()<field.size() && position.x()<field.first().size();
            for (const auto &row:saved) if (row.size()!=field.first().size()) valid=false;
            auto next=session;
            if (valid && next.restoreActors(data["actors"].toArray()) && state.restore(data,items)) {
                session.actors=std::move(next.actors);
                player=position;field=saved;score=data["score"].toInt();failed=false;
                notice=request=="respawn" ? "Respawned" : "Game loaded";
                camera.tracking=false;
                restored=true;
            } else notice=request=="respawn" ? "No checkpoint" : state.slotError.isEmpty() ? "Incompatible save for this game" : state.slotError;
        }
        state.record(notice);noticeTime.start();
    }
    void runRules(const QString &trigger) {
        restored=false;
        if (session.rules.isEmpty() || !state.dialogue.isEmpty()) return;
        state.tile=player;
        RuleContext ctx{items,notice,ending,score};
        ctx.beforeAction=[this](int row,const QString &line){
            if(debugger && debugger->stop(state,row,line)) logicTime.restart();
        };
        ctx.run(session.rules,trigger,state);
        if (!state.request.isEmpty()) progress();
        if (ctx.failed) failed=true;
        if (ctx.chime) playChime(chime,this);
        if (ctx.notified) noticeTime.start();
        if (!ending.isEmpty()) mode=Won;
        if (mode==Won) tracks.stop(); else tracks.sync(state);
        syncTimers();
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

TileWorkspace::TileWorkspace(TileGame &game, std::function<void()> beforeEdit, QWidget *parent, QWidget *commandHost)
    : QWidget(parent), game(game), beforeEdit(std::move(beforeEdit)) {
    auto *outer=new QVBoxLayout(this);
    outer->setContentsMargins(0,0,0,0);
    board=new TileBoard(game,this); outer->addWidget(board);
    board->setObjectName("TileBoard");
    board->editActor=[this](int i){actors(i);};
    auto *brushes = new QToolBar("Tile brushes", commandHost);
    brushes->setObjectName("TileBrushes");
    brushes->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    brushes->setIconSize({16,16});
    commandHost->layout()->addWidget(brushes);
    connect(this, &QObject::destroyed, brushes, [brushes] { delete brushes; });
    tools=brushes;
    auto *group=new QActionGroup(brushes);
    QHash<PieCommand, QAction *> pieActions;
    struct Brush { PieCommand command; const char *label; char tile; };
    for (auto brush : {Brush{PieCommand::Floor,"Floor",'.'}, {PieCommand::Wall,"Wall",'#'},
                       {PieCommand::Gem,"Gem",'*'}, {PieCommand::PlayerStart,"Player start",'P'}}) {
        auto *action=brushes->addAction(studio_icons::commandIcon(brush.label),brush.label);
        pieActions.insert(brush.command,action);
        action->setCheckable(true); group->addAction(action); action->setChecked(brush.tile=='#');
        connect(action,&QAction::triggered,this,[this,c=brush.tile]{board->brush=c; board->setFocus();board->update();});
    }
    brushes->addSeparator();
    auto *layers=new QComboBox;
    layers->setAccessibleName("Paint layer");
    layers->addItems({"Gameplay","Background","Foreground","Collision"});
    brushes->addWidget(layers);
    auto *tiles=new QComboBox;
    tiles->setAccessibleName("Tileset");
    for(int i=1;i<=8;i++) tiles->addItem(QString("Tile %1").arg(i));
    brushes->addWidget(tiles);
    auto selectLayer=[this,tiles,group](int i) {
        board->layer=i;tiles->setEnabled(i==1 || i==2);
        group->setEnabled(!i);board->update();
    };
    selectLayer(0);
    connect(layers,&QComboBox::currentIndexChanged,this,selectLayer);
    connect(tiles,&QComboBox::currentIndexChanged,this,[this](int i){board->tileId=i+1;});
    pieActions[PieCommand::Sprites] = brushes->addAction(studio_icons::glyph(studio_icons::Mark::Settings),"Game and sprites…",this,&TileWorkspace::settings);
    pieActions[PieCommand::Sprites]->setIconText("Game and sprites…");
    board->editBeat=[this]{
        rhythm::edit(this,this->game,[this]{return board->mode==TileBoard::Editing && !window;},
            changeBeat,openBeatAudio);
    };
    auto *chart=brushes->addAction(studio_icons::commandIcon("Music"),"Beatmap…",this,&TileWorkspace::beatmap);
    chart->setToolTip("Edit notes, MIDI lanes and practice speed");
    chart->setIconText("Beatmap…");
    for(auto *action:brushes->actions())if(action!=chart && action!=pieActions[PieCommand::Sprites])
        action->setProperty("tileOnly",true);
    // Native toolbar overflow can forward actions, but drops embedded menu widgets.
    auto menuButton=[brushes](QString title,QString tip) {
        auto *menu=new QMenu(title,brushes);
        auto *action=brushes->addAction(studio_icons::commandIcon(title),title,menu,[brushes,menu]{
            menu->popup(brushes->mapToGlobal(QPoint(0,brushes->height())));
        });
        action->setToolTip(tip);
        auto *button=qobject_cast<QToolButton*>(brushes->widgetForAction(action));
        button->setObjectName("Tile"+title);
        button->setMenu(menu);
        button->setPopupMode(QToolButton::InstantPopup);
        return menu;
    };
    auto *actorMenu=menuButton("Actors","Add actors and enemies. Shift + right-click an actor on the map to edit it.");
    connect(actorMenu,&QMenu::aboutToShow,this,[this,actorMenu]{populateActors(actorMenu);});
    brushes->addSeparator();
    auto *menu=menuButton("Display","Change tile map shading.");
    addShadingChoices(menu, "tiles/shading", false, [this](auto mode) {
        board->shading = *mode;
        board->update();
    });
    for(auto *action:brushes->actions())if(action->text()=="Actors" || action->text()=="Display")
        action->setProperty("tileOnly",true);
    board->brushPie=[this,pieActions](QPoint global) {
        showPieMenu(board,global,PieContext::Brushes,pieActions);
    };
    board->modeChanged = [this] { syncControls(); };
    board->record=this->beforeEdit;
    board->edited=[this]{ refresh(); };
    refresh();
}
QJsonArray TileWorkspace::actorPositions() const {return (separate?separate:board)->actorPositions();}
void TileWorkspace::populateActors(QMenu *menu) {
    menu->clear();
    menu->addAction("New actor…",this,[this]{actors();})->setEnabled(game.actors.size()<16);
    for(const auto &a:std::as_const(game.actors))
        menu->addAction("Edit "+a.name+"…",this,[this,name=a.name] {
            for(int i=0;i<game.actors.size();++i) if(game.actors.at(i).name==name) {actors(i);return;}
        });
}
namespace {
class PatrolMap : public QWidget {
    const TileGame &game;
    QLineEdit &points;
    QRect grid() const {
        const int cols=game.rows.first().size(),rows=game.rows.size();
        const int cell=qMax(1,qMin(width()/cols,height()/rows));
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
    PatrolMap(const TileGame &source,QLineEdit &edit):game(source),points(edit) {
        setMinimumSize(160,112);
        setToolTip("Click to append a patrol point. Right-click removes the last point. You can also type points below.");
        connect(&points,&QLineEdit::textChanged,this,[this]{update();});
    }
};
}

void TileWorkspace::actors(int index) {
    if(board->mode!=TileBoard::Editing || window || index>=game.actors.size()) return;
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
    auto showRoute=[form,&behavior,&map,&points,radius] {
        bool on=behavior.currentData()=="route";
        form->setRowVisible(&map,on); form->setRowVisible(&points,on); form->setRowVisible(radius,on);
    };
    connect(&behavior,&QComboBox::currentIndexChanged,&dialog,showRoute);
    showRoute();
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
    colors.addItems({"Transparent","Cream","Gold","Teal"});colors.setCurrentIndex(2);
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

void TileWorkspace::settings() {
    auto &dialog=*new ToolForm(this);
    auto &draft=dialog.keep<TileGame>(game);
    draft.initArt();
    auto initial=draft.art;
    dialog.setWindowTitle("Game and sprites");
    auto &columns=dialog.control<QSpinBox>();auto &rows=dialog.control<QSpinBox>();
    columns.setRange(qMax(3,game.start().x()+1),64);
    rows.setRange(qMax(3,game.start().y()+1),64);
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
    for(int i=1;i<=8;i++) frames.addItem(QString("Tile %1").arg(i));
    colors.addItems({"Transparent","Cream","Gold","Teal"}); colors.setCurrentIndex(2);
    auto &pixels=dialog.control<PixelGrid>(draft);
    connect(&frames,&QComboBox::currentIndexChanged,&dialog,[&](int i){ pixels.frame=i; pixels.update(); });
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
    auto &buttons=dialog.control<QDialogButtonBox>(QDialogButtonBox::Ok|QDialogButtonBox::Cancel);
    form.addRow(&buttons);
    connect(&buttons,&QDialogButtonBox::accepted,&dialog,&QDialog::accept);
    connect(&buttons,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);
    connect(&dialog,&QDialog::accepted,this,[this,&draft,&title,&goal,&objective,&sound,&columns,&rows,initial,original=game] {
        if(game.art!=original.art || game.frames!=original.frames || game.title!=original.title || game.sound!=original.sound ||
           game.rulesGoal!=original.rulesGoal || game.objective!=original.objective ||
           game.rows.size()!=original.rows.size() || game.rows.first().size()!=original.rows.first().size() || columns.value()<=game.start().x() || rows.value()<=game.start().y()) {
            QMessageBox::information(this,"Game and sprites","Sprites or player start changed. Reopen Game and sprites.");
            return;
        }
        // Keep painting and gameplay changes made while this tab was open.
        for(const auto &actor:game.actors) if(actor.position.x()>=columns.value() || actor.position.y()>=rows.value()) {
            QMessageBox::information(this,"Crop map","Move "+actor.name+" inside the new bounds before cropping.");
            return;
        }
        for(const auto &actor:game.actors) for(auto point:actor.route)
            if(point.x()>=columns.value() || point.y()>=rows.value()) {
                QMessageBox::information(this,"Crop map","Move the patrol points inside the new bounds first.");return;
            }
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
        if (draft.json()==game.json()) return;
        beforeEdit(); game=std::move(draft); refresh();
    });
    dialog.present();
}
void TileWorkspace::beatmap() { board->editBeat(); }
void TileWorkspace::refresh() {
    board->sourceChanged();
    for(auto *a:tools->actions())if(a->property("tileOnly").toBool())a->setVisible(game.beatmap.isEmpty());
    board->update(); syncControls();
}
void TileWorkspace::syncControls() {
    const auto *active=separate ? separate : board;
    tools->setVisible(board->mode==TileBoard::Editing);
    board->setToolTip(board->mode==TileBoard::Editing ? board->controlHint() : QString());
    if (separate) separateHint->setText(separate->controlHint());
    if (controlsChanged)
        controlsChanged(active->mode==TileBoard::Editing ? "Play" : active->paused ? "Resume" : "Pause",
                        active->mode!=TileBoard::Editing, board->mode==TileBoard::Editing, board->controlHint());
}
void TileWorkspace::debugWith(PlayDebugger *debug) {board->debugger=debug;}
QWidget *TileWorkspace::inputTarget() const {return separate ? separate : board;}
PlayState *TileWorkspace::liveState(bool includeFinished) {return (separate ? separate : board)->liveState(includeFinished);}
QJsonObject TileWorkspace::playStatus() const {return (separate ? separate : board)->playStatus();}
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

QWidget *playTileLevel(TileGame &game, QWidget *parent, const GameTarget &target, std::function<void(bool)> done,const QJsonObject &carry) {
    auto *board=new TileBoard(game,parent);
    board->setTarget(target);
    board->modeChanged=[]{};
    board->levelEnded=std::move(done);
    board->begin();
    board->startLevel(carry);
    return board;
}
