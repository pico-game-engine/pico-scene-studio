#include "game_flow.hpp"
#include "viewport.hpp"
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
    if (!art.isNull()) {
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
    if (kind=="menu" || kind=="over") {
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
    PlayWorld &world;
    const Library &library;
    QVBoxLayout *stack;
    QWidget *level=nullptr;
    QTimer clock;
    QElapsedTimer elapsed;
    QJsonObject screen;
    QString kind;
    QImage art;
    int choice=0;
    bool advancing=false;

    void completed(const QString &room,bool failed) {
        if (advancing) return;
        advancing=true;
        const auto id=levelId(world.flow,room);
        const auto node=id.isEmpty() ? screen : world.flow[id].toObject();
        auto next=destination(node,failed ? 1 : 0);
        if (next.isEmpty()) next=levelId(world.flow,node["scene"].toString());
        // Retire the current view after its key event has returned.
        QTimer::singleShot(0,this,[this,next]{visit(next);});
    }
    void visit(const QString &id) {
        advancing=false;
        clock.stop();
        delete level;
        level=nullptr;
        choice=0;
        screen=world.flow[id].toObject();
        kind=screen["kind"].toString();
        art=picture(screen);
        if (kind=="exit") { accept(); return; }
        if (kind=="level") {
            const auto path=screen["scene"].toString();
            auto &room=world.rooms[path];
            if (room.tiles) {
                level=playTileLevel(*room.tiles,this,world.target.display,[this,path](bool failed){completed(path,failed);});
            } else {
                auto *view=new Preview(room,library);
                level=view;
                view->setParent(this);
                view->resetScene();
                view->world=world;
                view->world.entry=path;
                view->levelEnded=[this](const QString &room,bool failed){completed(room,failed);};
                view->setMode(Preview::Playing);
            }
            stack->addWidget(level);
            level->show();
            level->setFocus();
        } else {
            setFocus();
            elapsed.start();
            if (kind=="fade" || kind=="splash" || kind=="credits") clock.start();
        }
        update();
    }
    void keyPressEvent(QKeyEvent *event) override {
        if (level || event->key()==Qt::Key_Escape) { QDialog::keyPressEvent(event); return; }
        if (event->isAutoRepeat()) return;
        const auto key=event->key();
        if (key==Qt::Key_Return || key==Qt::Key_Enter || key==Qt::Key_Space) {
            if (screen["skip"].toBool(true)) visit(destination(screen,choice));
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
        paintScreen(p,rect(),world.target.display,screen,art,choice,t);
    }

  public:
    GameWindow(QWidget *parent,PlayWorld &source,const Library &assets)
        : QDialog(parent), world(source), library(assets), stack(new QVBoxLayout(this)) {
        setWindowTitle("Play Game");
        setObjectName("GameFlowPlayer");
        resize(560,560);
        stack->setContentsMargins(0,0,0,0);
        clock.setInterval(33);
        connect(&clock,&QTimer::timeout,this,[this] {
            if (elapsed.elapsed()>=screen["ms"].toInt()) visit(destination(screen,0));
            else if (kind!="splash") update();
        });
        QTimer::singleShot(0,this,[this]{visit(destination(world.flow["start"].toObject(),0));});
    }
};
}

void play(QWidget *parent, PlayWorld &world, const Library &library) {
    if (world.flow.isEmpty()) world.flow=defaults(world);
    GameWindow window(parent,world,library);
    window.exec();
}
}
