#include "tool_form.hpp"
#include "studio_icons.hpp"
#include "gameplay.hpp"
#include "tile_workspace.hpp"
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
#include <QTimer>
#include <QVBoxLayout>
#include <optional>

namespace {
const QColor ink("#16272f"), floorA("#253a42"), floorB("#283e46"), wall("#46676c"), cap("#739798");
const QColor palette[] = {Qt::transparent, QColor("#fff2c9"), QColor("#edb44e"), QColor("#59bba8")};

void sprite(QPainter &p, QRect area, const QString &frame) {
    for (int y=0; y<8; ++y) for (int x=0; x<8; ++x) {
        const int color = frame[y*8+x].digitValue();
        if (!color) continue;
        const int x0=x*area.width()/8, y0=y*area.height()/8;
        p.fillRect(area.x()+x0, area.y()+y0, (x+1)*area.width()/8-x0, (y+1)*area.height()/8-y0, palette[color]);
    }
}

class PixelGrid : public QWidget {
  public:
    explicit PixelGrid(TileGame &draft) : draft(draft) { setFixedSize(200,200);setToolTip("Drag to paint pixels on the current sprite frame."); }
    int frame=0, color=2;
  protected:
    void paintEvent(QPaintEvent *) override {
        QPainter p(this); p.fillRect(rect(), ink); sprite(p,rect(),draft.pixelFrame(frame));
        p.setPen(QColor(160,190,195,65));
        for (int i=0;i<8;++i) { p.drawLine(i*25,0,i*25,200); p.drawLine(0,i*25,200,i*25); }
    }
    void mousePressEvent(QMouseEvent *e) override { paintPixel(e); }
    void mouseMoveEvent(QMouseEvent *e) override { paintPixel(e); }
  private:
    void paintPixel(QMouseEvent *e) {
        if (!rect().contains(e->pos()) || !(e->buttons() & (Qt::LeftButton|Qt::RightButton))) return;
        draft.pixelFrame(frame)[(e->pos().y()/25)*8+e->pos().x()/25]=QChar('0'+(e->buttons() & Qt::RightButton ? 0 : color));
        update();
    }
    TileGame &draft;
};
}

class TileBoard : public QWidget {
  public:
    enum Mode { Editing, Title, Walking, Won };
    TileBoard(TileGame &source, QWidget *parent) : QWidget(parent), source(source) {
        setFocusPolicy(Qt::StrongFocus);
        setMinimumSize(250,250);
        logicTimer.setInterval(20);
        connect(&logicTimer,&QTimer::timeout,this,[this] {
            if(debugger && debugger->paused) return;
            if (mode!=Walking || paused || !state.dialogue.isEmpty() || !needsTick()) { logicTimer.stop(); return; }
            const auto dt=logicTime.restart();
            for(auto name:state.controls.held.values()) runRules("held:"+name);
            if(mode!=Walking || !state.dialogue.isEmpty()) return;
            auto &m=state.motion;
            m.tick(int(qMin<qint64>(dt,3600000)),player,
                [this](QPoint p){return session.blocked(p);},
                [this](QPoint p){movePlayer(p);return !restored && mode==Walking && state.dialogue.isEmpty();});
            if(mode!=Walking || !state.dialogue.isEmpty()) return;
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
    std::function<void(QPoint)> brushPie;
    int layer=0,tileId=1,clipFrame=0,elapsed=0;
    QString current;
    bool needsTick() const {
        const auto &m=state.motion;
        return !state.timers.isEmpty() || !state.controls.held.isEmpty() || m.physics ||
            m.pan || m.shake || m.poseTime || !m.clips.isEmpty();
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
    PlayState *liveState() {return mode==Walking ? &state : nullptr;}
    bool failed=false;
    void startLevel() {
        tracks.stop();
        field=session.rows; player=session.start(); score=0; mode=Walking;
        logicTimer.stop();
        items.clear(); state={}; notice.clear(); ending.clear(); failed=false;
        state.random=QRandomGenerator::global()->bounded(65536);
        state.motion.grounded=session.blocked(player+QPoint(0,1));
        current.clear();elapsed=0;
        runRules("start");
        animate(0);
        zones();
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
        switch (mode) {
        case Editing: return "Left-drag to paint · Right-drag to erase · Shift + right-click for brushes";
        case Title: return "Enter to start";
        case Walking:
            if(!state.controls.bindings.isEmpty()) {
                QStringList keys;
                for(auto it=state.controls.bindings.begin();it!=state.controls.bindings.end();++it)
                    keys<<(it.key()=="Center" ? "Space" : it.key())+" · "+it.value();
                return keys.join("     ")+"     F5 to pause";
            }
            return "Arrow keys or WASD to move · Collect every gem · F5 to pause";
        case Won: return ending.isEmpty() ? QString("All gems collected · Enter to restart") : ending+" · Enter to restart";
        }
        return {};
    }
    void begin() {
        session=source; mode=Title; frame=0; paused=false;
        timer.start(); update(); setFocus();
    }
    void finish() { tracks.stop(); mode=Editing; paused=false; logicTimer.stop(); timer.stop(); update(); }
    void updateRules() { if (mode!=Editing) session.rules=source.rules; }
    void pause() {
        // Keep the live map, inventory and score. Only future events see new rules.
        if (paused) session.rules=source.rules;
        paused=!paused;
        if (paused) { tracks.stop(); logicTimer.stop(); timer.stop(); }
        else { tracks.sync(state); syncTimers(); timer.start(); }
        update(); setFocus();
    }
    GameDisplay display=gameDisplays[0];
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
  protected:
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.fillRect(rect(),ink);
        if (mode==Editing) { drawBoard(p); return; }
        QImage frame(display.size(),QImage::Format_RGB32);
        frame.fill(display.monochrome() ? Qt::black : ink);
        QPainter game(&frame);
        auto font=this->font();
        font.setPixelSize(display.height<100 ? 8 : 12);
        game.setFont(font);
        drawBoard(game);
        game.end();
        display.present(p,rect(),frame);
    }
    void drawBoard(QPainter &p) {
        const auto &game=mode==Editing ? source : session;
        const auto &rows=mode==Walking || mode==Won ? field : game.rows;
        const auto map=mapRect();
        const QSize cells=visibleCells();
        const int cell=map.width()/cells.width();
        const bool gray=mode!=Editing && display.levels;
        const auto start=state.motion.origin(player,{int(rows.first().size()),int(rows.size())},cells);
        for (int y=start.y();y<start.y()+cells.height();++y) for (int x=start.x();x<start.x()+cells.width();++x) {
            QRect r(map.x()+(x-start.x())*cell,map.y()+(y-start.y())*cell,cell,cell);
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
            p.fillRect(r,gray ? QColor(Qt::black) : (x+y)%2 ? floorA : floorB);
            auto art=[&](int layerIndex){
                int tile=game.cell(layerIndex,x,y).digitValue();
                if(tile>0) sprite(p,r,game.art[5+tile]);
            };
            art(0);
            if (tile=='#') {
                p.fillRect(r.adjusted(1,1,-1,-1),gray ? QColor("#aaaaaa") : wall);
                p.fillRect(r.x()+1,r.y()+1,cell-2,std::max(1,cell/8),gray ? Qt::white : cap);
            }
            if (tile=='*') sprite(p,r,game.frames[2+frame]);
            if ((mode==Editing || mode==Title) ? tile=='P' : player==QPoint(x,y))
            {
                auto pixels=mode==Walking && clipFrame>=0 ? game.playerFrame(clipFrame) : game.frames[frame];
                sprite(p,r,pixels.size()==64 ? pixels : game.frames[0]);
            }
            art(1);
            if(mode==Editing && game.cell(2,x,y)=='#') {
                p.fillRect(r,QColor(245,97,102,100));
                p.setPen(QColor("#fd8888"));p.drawLine(r.topLeft(),r.bottomRight());
            }
            if (mode == Editing && shading == ViewportShading::TexturedEdges) {
                p.setPen(cap); p.setBrush(Qt::NoBrush);
                p.drawRect(r.adjusted(0,0,-1,-1));
            }
        }
        p.setPen(Qt::white);
        const auto area=display.safeArea();
        if (mode==Editing || mode==Walking)
            p.drawText(mode==Editing ? QRect(map.x(),map.y()-30,map.width(),24) :
                       QRect(area.x(),area.y(),area.width(),scoreHeight()),mode==Editing ? Qt::AlignVCenter : Qt::AlignCenter,
                       mode==Editing ? QString("%1  ·  %2 × %3 tiles  ·  %4 gems").arg(game.title).arg(rows.first().size()).arg(rows.size()).arg(game.gemCount()) :
                       !notice.isEmpty() && noticeTime.elapsed()<2500 ? notice : QString("Score  %1 / %2").arg(score).arg(session.gemCount()));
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
            if (!paused) caption(0,mode==Won ? QString("Score %1 / %2").arg(score).arg(session.gemCount()) : "Collect every gem");
            caption(1,paused ? "F5 to resume" : mode==Title ? "Enter to start" : levelEnded ? "Enter to continue" : "Enter to restart");
        }
    }
    void mousePressEvent(QMouseEvent *e) override {
        stroke=false;
        strokeButton = Qt::NoButton;
        previous.reset();
        if (mode==Editing && brushPie && e->button()==Qt::RightButton && e->modifiers().testFlag(Qt::ShiftModifier)) {
            brushPie(e->globalPosition().toPoint()); return;
        }
        if (e->button() != Qt::LeftButton && e->button() != Qt::RightButton) return;
        strokeButton = e->button();
        paintTile(e->pos());
    }
    void mouseMoveEvent(QMouseEvent *e) override {
        if (strokeButton != Qt::NoButton && e->buttons().testFlag(strokeButton)) paintTile(e->pos());
    }
    void mouseReleaseEvent(QMouseEvent *e) override {
        if (e->button() != strokeButton) return;
        if (previous) paintTile(e->pos());
        strokeButton = Qt::NoButton;
        previous.reset();
        stroke=false;
    }
    void contextMenuEvent(QContextMenuEvent *e) override {
        if (mode == Editing && brushPie && e->reason() == QContextMenuEvent::Keyboard) {
            brushPie(mapToGlobal(mapRect().center()));
            e->accept();
        } else QWidget::contextMenuEvent(e);
    }
    void keyPressEvent(QKeyEvent *e) override {
        if (mode == Editing && brushPie && (e->key() == Qt::Key_Menu ||
            (e->key() == Qt::Key_F10 && e->modifiers() == Qt::ShiftModifier))) {
            if (!e->isAutoRepeat()) brushPie(mapToGlobal(mapRect().center()));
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
        if (!state.dialogue.isEmpty()) {
            const int count=state.dialogue.size()-2;
            if (e->key()==Qt::Key_Up || e->key()==Qt::Key_Left) state.choice=(state.choice+count-1)%count;
            if (e->key()==Qt::Key_Down || e->key()==Qt::Key_Right) state.choice=(state.choice+1)%count;
            if (!e->isAutoRepeat() && (e->key()==Qt::Key_Return || e->key()==Qt::Key_Enter)) runRules(state.answer());
            if (mode==Won) modeChanged();
            update();return;
        }
        const auto name=state.controls.press(e->key());
        if(!name.isEmpty()) {
            if(!e->isAutoRepeat()) runRules("pressed:"+name);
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
        state.controls.held.clear();
        QWidget::focusOutEvent(e);
    }
    void movePlayer(QPoint next) {
        if(session.blocked(next)) return;
        state.motion.walk=180;
        player=next;
        runRules("step");
        if (mode==Won || restored || !state.dialogue.isEmpty()) { modeChanged(); update(); return; }
        if (field[next.y()][next.x()]=='*') {
            field[next.y()][next.x()]='.'; ++score;
            if (session.sound) playChime(chime, this);
            runRules("pickup");
            if (mode==Won || (score==session.gemCount() && !restored && state.dialogue.isEmpty())) {
                mode=Won;
                // Keep the pickup effect audible when the score replaces the map.
                state.music.clear();
                tracks.sync(state);
                state.timers.clear();
                modeChanged();
            }
        }
        if (!restored) zones();
        update();
    }
  private:
    void zones() {
        if (mode!=Walking || !state.dialogue.isEmpty()) return;
        for (const auto &event:state.zoneEvents(session.rules,player)) {
            runRules(event);
            if (mode==Won) modeChanged();
            if (restored || mode==Won || !state.dialogue.isEmpty()) break;
        }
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
        bool changed = false;
        for (int i = 1; i <= steps; ++i) {
            const QPoint point = from + delta * (double(i)/steps);
            if (paintCell(point.x(), point.y(), tile)) changed = true;
        }
        if (changed) {
            if (edited) edited();
            update();
        }
    }
    bool paintCell(int x, int y, QChar tile) {
        if(layer) {
            auto &rows=source.layers[layer-1];
            const QChar mark=strokeButton==Qt::RightButton ? QChar('.') : layer==3 ? QChar('#') : QChar('0'+tileId);
            if(source.cell(layer-1,x,y)==mark) return false;
            if(!stroke && record) record();
            stroke=true;
            if(rows.isEmpty()) rows=QStringList(source.rows.size(),QString(source.rows.first().size(),'.'));
            if(layer!=3) source.initArt();
            rows[y][x]=mark;
            return true;
        }
        const auto old=source.rows[y][x];
        if (old==tile || (old=='P' && tile!='P')) return false;
        if (!stroke && record) record();
        stroke=true;
        if (tile=='P') {
            const auto prior=source.start();
            source.rows[prior.y()][prior.x()]='.';
        }
        source.rows[y][x]=tile;
        return true;
    }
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
        const auto identity=QJsonDocument(session.json()).toJson(QJsonDocument::Compact);
        if (request=="checkpoint" || request=="save") {
            auto data=state.snapshot(items);
            data["x"]=player.x(); data["y"]=player.y(); data["score"]=score;
            data["field"]=QJsonArray::fromStringList(field);
            if (request=="checkpoint") {state.checkpoint=data;notice="Checkpoint set";}
            else notice=state.writeSlot(identity,data) ? "Game saved" : state.slotError;
        } else {
            const auto data=request=="respawn" ? state.checkpoint : state.readSlot(identity);
            QStringList saved;
            for (auto v:data["field"].toArray()) saved<<v.toString();
            const QPoint position(data["x"].toInt(-1),data["y"].toInt(-1));
            bool valid=saved.size()==field.size() && position.x()>=0 && position.y()>=0 &&
                       position.y()<field.size() && position.x()<field.first().size();
            for (const auto &row:saved) if (row.size()!=field.first().size()) valid=false;
            if (valid && state.restore(data,items)) {
                player=position;field=saved;score=data["score"].toInt();failed=false;
                notice=request=="respawn" ? "Respawned" : "Game loaded";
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

TileWorkspace::TileWorkspace(TileGame &game, std::function<void()> beforeEdit, QWidget *parent, QWidget *commandHost)
    : QWidget(parent), game(game), beforeEdit(std::move(beforeEdit)) {
    auto *outer=new QVBoxLayout(this);
    outer->setContentsMargins(0,0,0,0);
    board=new TileBoard(game,this); outer->addWidget(board);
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
        connect(action,&QAction::triggered,this,[this,c=brush.tile]{board->brush=c; board->setFocus();});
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
    brushes->addSeparator();
    auto *display = new QToolButton(brushes);
    auto *menu = new QMenu("Tile Display", display);
    addShadingChoices(menu, "tiles/shading", false, [this](auto mode) {
        board->shading = *mode;
        board->update();
    });
    display->setText("Display");
    display->setMenu(menu);
    display->setPopupMode(QToolButton::InstantPopup);
    brushes->addWidget(display);
    board->brushPie=[this,pieActions](QPoint global) {
        showPieMenu(board,global,PieContext::Brushes,pieActions);
    };
    board->modeChanged = [this] { syncControls(); };
    board->record=this->beforeEdit;
    board->edited=[this]{ refresh(); };
    refresh();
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
    auto &sound=dialog.control<QCheckBox>("Play pickup sound"); sound.setChecked(draft.sound);
    auto &frames=dialog.control<QComboBox>();auto &colors=dialog.control<QComboBox>();
    frames.addItems({"Player · frame 1","Player · frame 2","Gem · frame 1","Gem · frame 2"});
    for(int i=3;i<=8;i++) frames.addItem(QString("Player · frame %1").arg(i));
    for(int i=1;i<=8;i++) frames.addItem(QString("Tile %1").arg(i));
    colors.addItems({"Transparent","Cream","Gold","Teal"}); colors.setCurrentIndex(2);
    auto &pixels=dialog.control<PixelGrid>(draft);
    connect(&frames,&QComboBox::currentIndexChanged,&dialog,[&](int i){ pixels.frame=i; pixels.update(); });
    connect(&colors,&QComboBox::currentIndexChanged,&dialog,[&](int i){ pixels.color=i; });
    form.addRow("Game title",&title); form.addRow(&sound); form.addRow("Columns",&columns); form.addRow("Rows",&rows); form.addRow("Sprite",&frames);
    form.addRow("Paint color",&colors); form.addRow(&pixels);
    auto &buttons=dialog.control<QDialogButtonBox>(QDialogButtonBox::Ok|QDialogButtonBox::Cancel);
    form.addRow(&buttons);
    connect(&buttons,&QDialogButtonBox::accepted,&dialog,&QDialog::accept);
    connect(&buttons,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);
    connect(&dialog,&QDialog::accepted,this,[this,&draft,&title,&sound,&columns,&rows,initial,art=game.art] {
        if(game.art!=art || columns.value()<=game.start().x() || rows.value()<=game.start().y()) {
            QMessageBox::information(this,"Game and sprites","Sprites or player start changed. Reopen Game and sprites.");
            return;
        }
        // Keep painting and gameplay changes made while this tab was open.
        auto pixels=draft.art;
        draft=game;
        draft.art=std::move(pixels);
        draft.title=title.text().trimmed(); if (draft.title.isEmpty()) draft.title=game.title;
        draft.sound=sound.isChecked();
        if((columns.value()<game.rows.first().size() || rows.value()<game.rows.size()) &&
           QMessageBox::question(this,"Crop map","Remove cells outside the new size on all layers?")!=QMessageBox::Yes) return;
        draft.resizeMap(columns.value(),rows.value());
        if(game.art.isEmpty() && initial==draft.art) draft.art.clear();
        if (draft.json()==game.json()) return;
        beforeEdit(); game=std::move(draft); refresh();
    });
    dialog.present();
}
void TileWorkspace::refresh() {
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
PlayState *TileWorkspace::liveState() {return (separate ? separate : board)->liveState();}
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
        if (screen) active->display=screen();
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
    if (screen) separate->display=screen();
    window->show(); separate->begin(); syncControls();
}
void TileWorkspace::stop() {
    if (window) window->reject();
    board->finish(); syncControls();
}

QWidget *playTileLevel(TileGame &game, QWidget *parent, GameDisplay display, std::function<void(bool)> done) {
    auto *board=new TileBoard(game,parent);
    board->display=display;
    board->modeChanged=[]{};
    board->levelEnded=std::move(done);
    board->begin();
    board->startLevel();
    return board;
}
