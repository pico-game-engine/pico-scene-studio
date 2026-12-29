#pragma once
#include "cutscene_timeline.hpp"
#include "canvas_feedback.hpp"
#include <QAbstractScrollArea>
#include <QApplication>
#include <QContextMenuEvent>
#include <QDrag>
#include <QListWidget>
#include <QMenu>
#include <QMimeData>
#include <QPainter>
#include <QScrollBar>
#include <optional>
#include <QToolTip>

namespace cutscene {
using Row=QJsonArray;
using Data=QJsonObject;
struct Selection {
    int clip=-1,key=-1;
};
struct Draft : Timeline {
    QString name;
    int duration=1500;
    Selection current;
    QSet<int> selected;
    void select(Selection s,bool extend=false) {
        current=s;
        if(!extend)selected.clear();
        if(s.clip>=0)selected.insert(s.clip);
    }
    Data data() const {return save(name,duration);}
    void replace(Selection s,Row row) {
        auto rows=frames(s.clip);
        rows[s.key]=row;
        sources[clips[s.clip].source]["frames"]=rows;
    }
};
inline bool menuKey(QKeyEvent *e) {
    return e->key()==Qt::Key_Menu || (e->key()==Qt::Key_F10 && e->modifiers()==Qt::ShiftModifier);
}
inline constexpr auto mime="application/x-studio-cutscene-source";
class Bin : public canvas_feedback::Source<QListWidget> {
public:
    std::function<void(QString,QPoint)> menu;
    QMimeData *mimeData(const QList<QListWidgetItem*> &items) const override {
        if(items.isEmpty())return nullptr;
        auto *data=new QMimeData;
        data->setData(mime,items.first()->data(Qt::UserRole).toString().toUtf8());
        return data;
    }
    Qt::DropActions supportedDropActions() const override {return Qt::CopyAction;}
    void contextMenuEvent(QContextMenuEvent *e) override {
        auto *item=e->reason()==QContextMenuEvent::Keyboard?currentItem():itemAt(e->pos());
        if(!item)return;
        setCurrentItem(item);
        menu(item->data(Qt::UserRole).toString(),viewport()->mapToGlobal(visualItemRect(item).center()));
    }
    void keyPressEvent(QKeyEvent *e) override {
        if(menuKey(e) && currentItem())menu(currentItem()->data(Qt::UserRole).toString(),
            viewport()->mapToGlobal(visualItemRect(currentItem()).center()));
        else QListWidget::keyPressEvent(e);
    }
};

class Strip : public QAbstractScrollArea {
    Draft &d;
    QStringList lanes;
    int gutter=114, ruler=27, heightPerLane=45;
    enum Gesture {None,Seek,Move,Left,Right,Key} gesture=None;
    QPoint down;
    Clip original;
    Row key;
    bool dragging=false;
    double zoom=1;
    double scale() const {return zoom*qMax(1,viewport()->width()-gutter-14)/double(d.duration);}
    int x(int t) const {return gutter+qRound(t*scale())-horizontalScrollBar()->value();}
    int y(int i) const {return ruler+i*heightPerLane-verticalScrollBar()->value();}
    int ms(int X) const {return qBound(0,qRound((X-x(0))/scale()),d.duration);}
    QRect block(int i,int lane) const {
        auto &c=d.clips[i];
        return {x(c.start),y(lane)+3,qMax(10,x(c.end())-x(c.start)),heightPerLane-6};
    }
    int laneAt(QPoint p) const {
        return p.y()<ruler?-1:(p.y()-ruler+verticalScrollBar()->value())/heightPerLane;
    }
    Selection hit(QPoint p) const {
        int l=laneAt(p);
        if(l<0 || l>=lanes.size() || p.x()<gutter-5)return {};
        for(int i=d.clips.size()-1;i>=0;--i) {
            const auto &c=d.clips[i];
            auto b=block(i,l);
            if(!d.tracks(i).contains(lanes[l]) || !b.adjusted(-5,0,5,0).contains(p))continue;
            if(!spansOnly && !collapsed.contains(lanes[l]) && p.y()>=b.bottom()-16) {
                auto rows=d.frames(i);
                for(int r=0;r<rows.size();++r) {
                    auto f=rows.at(r).toArray();
                    int t=f.at(0).toInt();
                    if(c.track(f.at(1).toString())!=lanes[l] || t<c.in || t>c.out)continue;
                    for(int n=0;n<c.loops;++n)if(qAbs(x(c.time(t,n))-p.x())<=6)return {i,r};
                }
            }
            if(b.contains(p))return {i,-1};
        }
        return {};
    }
    int snapped(int t) const {
        if(!snap || QApplication::keyboardModifiers().testFlag(Qt::AltModifier))return t;
        int best=t;
        double distance=7;
        auto test=[&](int a){if(qAbs(t-a)*scale()<distance){distance=qAbs(t-a)*scale();best=a;}};
        test(0);test(d.duration);test(playhead);
        for(int i=0;i<d.clips.size();++i)if(i!=d.current.clip){test(d.clips[i].start);test(d.clips[i].end());}
        test(qRound(t/100.)*100);
        return best;
    }
public:
    bool snap=true,spansOnly=false;
    int playhead=0;
    QSet<QString> collapsed;
    std::function<QString(QString)> title;
    std::function<void(int)> seek;
    std::function<void()> changed,begin,finish,edit;
    std::function<void(Selection,bool)> choose;
    std::function<void(QString,int)> insert;
    std::function<QString(QString,int)> checkDrop;
    bool fromBin=false;
    std::optional<QPoint> cursor;
    QString issue;
    void clearDrop() {cursor.reset();viewport()->update();}
    void preview(QDropEvent *e) {
        cursor=e->position().toPoint();
        issue=cursor->x()<gutter?"Drop on the timeline":
            checkDrop(QString::fromUtf8(e->mimeData()->data(mime)),ms(cursor->x()));
        viewport()->update();
    }
    std::function<void(QPoint,QString,int,Selection)> trackMenu;
    std::function<void(QPoint)> popup;
    explicit Strip(Draft &draft):d(draft) {
        setObjectName("ClipTimeline");setAccessibleName("Cutscene timeline");
        setFocusPolicy(Qt::StrongFocus);setAcceptDrops(true);setMouseTracking(true);
        setMinimumHeight(127);
        setToolTip("Click the ruler to seek. Drag clips or edges. Ctrl-click to group. Alt bypasses snap. Right-click a motion clip to insert a key here, or a track name to mute or lock. Menu or Shift+F10 uses the playhead.");
    }
    void useSpans() {spansOnly=true;heightPerLane=28;gutter=94;setAcceptDrops(false);}
    void reveal(int clip) {
        if(clip<0 || clip>=d.clips.size())return;
        auto list=d.tracks(clip);
        if(list.isEmpty())return;
        int l=lanes.indexOf(*list.begin());
        if(l<0)return;
        auto v=verticalScrollBar();
        if(y(l)<ruler)v->setValue(l*heightPerLane);
        else if(y(l+1)>viewport()->height())v->setValue(v->value()+y(l+1)-viewport()->height());
    }
    void rebuild() {
        lanes.clear();
        for(auto key:{"camera","player","message","music","sound"}) {
            for(int i=0;i<d.clips.size();++i)if(d.tracks(i).contains(key)){lanes<<key;break;}
        }
        int index=lanes.contains("camera")+lanes.contains("player");
        for(int i=0;i<d.clips.size();++i)for(auto k:d.tracks(i))if(!lanes.contains(k))lanes.insert(index++,k);
        if(lanes.isEmpty())lanes<<"camera";
        updateRange();
    }
    void updateRange() {
        int w=viewport()->width()-gutter,h=viewport()->height()-ruler;
        horizontalScrollBar()->setRange(0,qMax(0,qRound(scale()*d.duration)+14-w));
        horizontalScrollBar()->setPageStep(qMax(1,w));
        verticalScrollBar()->setRange(0,qMax(0,int(lanes.size())*heightPerLane-h));
        verticalScrollBar()->setPageStep(qMax(1,h));
        viewport()->update();
    }
    void zoomBy(double factor) {
        int before=x(playhead);
        zoom=factor?qBound(1.,zoom*factor,64.):1.;
        updateRange();
        horizontalScrollBar()->setValue(horizontalScrollBar()->value()+x(playhead)-before);
    }
    void resizeEvent(QResizeEvent *) override {updateRange();}
    void wheelEvent(QWheelEvent *e) override {
        if(e->modifiers()&Qt::ControlModifier)zoomBy(e->angleDelta().y()>0?1.4:1/1.4);
        else QAbstractScrollArea::wheelEvent(e);
    }
    void paintEvent(QPaintEvent *) override {
        QPainter p(viewport());
        auto area=viewport()->rect();
        p.fillRect(area,QColor("#151e29"));
        int tick=100;
        for(int t:{10,20,50,100,200,500,1000,2000,5000,10000,30000,60000})if(t*scale()>63){tick=t;break;}
        p.setRenderHint(QPainter::Antialiasing);
        p.save();p.setClipRect(0,ruler,area.width(),area.height());
        for(int l=0;l<lanes.size();++l) {
            const auto k=lanes[l];
            if(y(l)>area.bottom() || y(l+1)<ruler)continue;
            QColor ink=k=="camera"?"#60c8ec":k=="message"?"#c3a2f6":k=="music"?"#f7b76b":k=="sound"?"#ef8e96":"#6ed3ac";
            p.fillRect(0,y(l),area.width(),heightPerLane-1,QColor(l%2?"#1b2532":"#202c39"));
            p.fillRect(0,y(l),4,heightPerLane-1,ink);
            p.setPen(ink);
            auto caption=(d.locked.contains(k)?QString("L "):QString())+(d.muted.contains(k)?QString("M "):QString())+title(k);
            p.drawText(QRect(11,y(l),gutter-16,heightPerLane),Qt::AlignVCenter,fontMetrics().elidedText(caption,Qt::ElideRight,gutter-16));
            p.save();p.setClipRect(gutter-5,y(l),area.width(),heightPerLane,Qt::IntersectClip);
            p.setPen(QColor("#34404b"));
            for(int t=0;t<=d.duration;t+=tick)p.drawLine(x(t),y(l),x(t),y(l+1));
            if(d.muted.contains(k))p.setOpacity(.4);
            for(int i=0;i<d.clips.size();++i) {
                auto &c=d.clips[i];
                if(!d.tracks(i).contains(k))continue;
                auto b=block(i,l);
                bool selected=d.selected.contains(i);
                p.setPen(QPen(selected?QColor("#fff0b0"):ink,selected?2:1));
                p.setBrush(ink.darker(selected?205:275));
                p.drawRoundedRect(b,5,5);
                if(selected)canvas_feedback::border(p,b);
                p.setPen(Qt::white);
                auto name=d.sources.value(c.source)["name"].toString();
                if(c.loops>1)name+=QString(" ×%1").arg(c.loops);
                if(b.width()>23)p.drawText(b.adjusted(8,2,-5,-1),Qt::AlignTop,fontMetrics().elidedText(name,Qt::ElideRight,b.width()-13));
                if(spansOnly || collapsed.contains(k))continue;
                auto rows=d.frames(i);
                for(int j=0;j<rows.size();++j) {
                    const auto f=rows.at(j).toArray();
                    int t=f[0].toInt();
                    if(c.track(f[1].toString())!=k || t<c.in || t>c.out)continue;
                    for(int n=0;n<c.loops;++n) {
                        p.save();p.translate(x(c.time(t,n)),b.bottom()-9);
                        p.rotate(45);p.setPen(Qt::NoPen);
                        p.setBrush(i==d.current.clip && j==d.current.key?QColor("#ffe393"):ink);
                        p.drawRect(-4,-4,8,8);p.restore();
                    }
                }
            }
            p.restore();
        }
        p.restore();
        p.fillRect(0,0,area.width(),ruler,QColor("#263442"));
        p.setPen(QColor("#c5d3e2"));
        p.drawText(11,18,"TRACKS");
        p.setClipRect(gutter-7,0,area.width(),area.height());
        for(int t=0;t<=d.duration;t+=tick) {
            p.drawLine(x(t),ruler-6,x(t),ruler);
            p.drawText(x(t)+4,17,QString::number(t/1000.,'g',5)+"s");
        }
        int at=x(playhead);
        p.setPen(QPen(QColor("#ff7668"),2));p.drawLine(at,0,at,area.height());
        p.setBrush(QColor("#ff7668"));
        p.drawPolygon(QPolygon{{at-5,1},{at+5,1},{at+5,10},{at,16},{at-5,10}});
        if(!fromBin && !cursor)return;
        p.setClipping(false);
        const bool ok=!cursor || issue.isEmpty();
        canvas_feedback::destination(p,area.adjusted(gutter,2,-3,-3),cursor.has_value(),ok);
        if(cursor) {
            const int time=ms(cursor->x());
            p.setPen(QPen(ok?canvas_feedback::target:canvas_feedback::blocked,2));
            p.drawLine(x(time),0,x(time),area.height());
            canvas_feedback::hint(p,area,*cursor,ok?QString("Insert at %1 ms").arg(time):issue,ok);
        }
    }
    void mousePressEvent(QMouseEvent *e) override {
        if(e->button()!=Qt::LeftButton)return;
        setFocus();
        down=e->pos();dragging=false;gesture=None;
        auto s=hit(down);
        if(s.clip<0) {
            if(down.x()>=gutter-5){gesture=Seek;seek(ms(down.x()));}
            return;
        }
        choose(s,e->modifiers()&Qt::ControlModifier);
        if(d.fixed(s.clip))return;
        original=d.clips[s.clip];
        key=d.frames(s.clip).at(s.key).toArray();
        gesture=s.key>=0?Key:qAbs(x(original.start)-down.x())<7?Left:qAbs(x(original.end())-down.x())<7?Right:Move;
    }
    void mouseMoveEvent(QMouseEvent *e) override {
        if(gesture==Seek){seek(ms(e->pos().x()));return;}
        if(gesture==None || !(e->buttons()&Qt::LeftButton) || d.fixed(d.current.clip))return;
        if(!dragging) {
            if((down-e->pos()).manhattanLength()<QApplication::startDragDistance())return;
            begin();dragging=true;
        }
        int delta=qRound((e->pos().x()-down.x())/scale());
        auto &c=d.clips[d.current.clip];
        if(gesture==Key) {
            int t=qBound(c.in,c.localTime(snapped(ms(e->pos().x()))),c.out);
            key[0]=t;d.replace(d.current,key);seek(c.time(t));
        } else if(gesture==Move)c.start=qBound(0,snapped(original.start+delta),qMax(0,d.duration-c.length));
        else if(gesture==Left) {
            c.start=qBound(0,snapped(original.start+delta),original.end()-c.loops);
            c.length=original.end()-c.start;
        } else c.length=qMax(c.loops,qMin(d.duration,snapped(original.end()+delta))-c.start);
        changed();
    }
    void mouseReleaseEvent(QMouseEvent *e) override {
        if(e->button()!=Qt::LeftButton)return;
        if(dragging)finish();
        dragging=false;gesture=None;
    }
    void mouseDoubleClickEvent(QMouseEvent *e) override {
        auto s=hit(e->pos());
        gesture=None;
        if(s.clip>=0){choose(s,false);edit();}
    }
    void contextMenuEvent(QContextMenuEvent *e) override {
        setFocus();
        if(e->reason()==QContextMenuEvent::Keyboard){popup(viewport()->mapToGlobal(viewport()->rect().center()));return;}
        const int lane=laneAt(e->pos());
        if(lane<0 || lane>=lanes.size())return;
        auto k=lanes[lane];
        if(spansOnly && e->pos().x()<gutter-5){trackMenu(e->globalPos(),k,playhead,{});return;}
        if(e->pos().x()<gutter-5) {
            QMenu m;
            auto *mute=m.addAction(d.muted.contains(k)?"Unmute track":"Mute track");
            auto *lock=m.addAction(d.locked.contains(k)?"Unlock track":"Lock track");
            auto *hide=m.addAction(collapsed.contains(k)?"Show keys":"Hide keys");
            auto *a=m.exec(e->globalPos());
            if(!a)return;
            if(a!=hide)begin();
            auto &set=a==mute?d.muted:a==lock?d.locked:collapsed;
            if(!set.remove(k))set.insert(k);
            if(a!=hide)finish();
            viewport()->update();return;
        }
        auto s=hit(e->pos());
        int at=ms(e->pos().x());
        if(s.clip>=0) {
            at=qBound(d.clips[s.clip].start,at,d.clips[s.clip].end());
            choose(s,false);
        }
        trackMenu(e->globalPos(),k,at,s);
    }
    void keyPressEvent(QKeyEvent *e) override {
        for(auto *action:actions())if(action->isEnabled() && action->shortcut()==QKeySequence(e->keyCombination())) {
            action->trigger();return;
        }
        if(menuKey(e) || e->key()==Qt::Key_F10)popup(viewport()->mapToGlobal(viewport()->rect().center()));
        else if(e->key()==Qt::Key_Return || e->key()==Qt::Key_F2)edit();
        else if((e->key()==Qt::Key_Up || e->key()==Qt::Key_Down) && !d.clips.isEmpty())
            choose({(d.current.clip+(e->key()==Qt::Key_Down?1:-1)+int(d.clips.size()))%int(d.clips.size()),-1},false);
        else if(e->key()==Qt::Key_Left || e->key()==Qt::Key_Right)seek(playhead+(e->key()==Qt::Key_Right?1:-1)*(spansOnly?120:(e->modifiers()&Qt::ShiftModifier?1:100)));
        else QAbstractScrollArea::keyPressEvent(e);
    }
    void dragEnterEvent(QDragEnterEvent *e) override {
        if(!e->mimeData()->hasFormat(mime))return;
        preview(e);e->acceptProposedAction();
    }
    void dragMoveEvent(QDragMoveEvent *e) override {
        preview(e);
        if(issue.isEmpty())e->acceptProposedAction();else e->ignore();
    }
    void dragLeaveEvent(QDragLeaveEvent *) override {clearDrop();}
    void dropEvent(QDropEvent *e) override {
        preview(e);
        const int time=ms(cursor->x());
        clearDrop();
        if(!issue.isEmpty()){e->ignore();return;}
        insert(QString::fromUtf8(e->mimeData()->data(mime)),time);e->acceptProposedAction();
    }
};
}
