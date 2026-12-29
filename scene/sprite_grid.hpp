#pragma once
#include "sprite_studio.hpp"
#include <QPainter>
#include <QMouseEvent>
#include <QWidget>

namespace sprites {
inline QBrush checker() {
    QPixmap tile(16,16);
    tile.fill(QColor("#485165"));
    QPainter p(&tile);
    for(int i:{0,8})p.fillRect(i,i,8,8,QColor("#596378"));
    p.end();
    return QBrush(tile);
}
inline QPixmap thumbnail(const QImage &frame,int side) {
    QPixmap icon(side,side);
    QPainter p(&icon);p.fillRect(icon.rect(),checker());
    auto size=frame.size().scaled(side,side,Qt::KeepAspectRatio);
    p.drawImage(QRect(QPoint((side-size.width())/2,(side-size.height())/2),size),frame);
    return icon;
}
class Grid final : public QWidget {
public:
    Grid() {
        setMinimumSize(90,110);
        setObjectName("AdventurePixels");setAccessibleName("Sprite pixels");
        setFocusPolicy(Qt::StrongFocus);setMouseTracking(true);setCursor(Qt::CrossCursor);
        setToolTip("Left draws · Right erases · Shift-click samples · Menu or Shift+F10 for frame commands · Wheel zooms · Middle-drag pans · Esc cancels a stroke");
    }
    QColor ink=Qt::white;
    QImage frame,before,after;
    Obj mark;
    std::function<void(QPoint)> stamp;
    std::function<void()> dismiss;
    QRect selection,originalSelection;
    Array steps;
    bool writable=true;
    std::function<QImage(const QImage&)> composite;
    Array region() const {return {selection.x(),selection.y(),selection.width(),selection.height()};}
    bool onion=false,lines=true,filled=false;
    int brush=1;
    QString tool="pencil";
    std::function<void(QColor)> pick;
    std::function<void(const QImage&)> commit,preview;
    std::function<void(QString)> info;
    void fit(){scale=0;pan={};update();}
    void changeZoom(int delta,QPoint point) {
        const int old=zoom();
        const auto relative=point-origin();
        scale=qBound(1,old+delta*qMax(1,old/5),96);
        pan+=point-origin()-relative*double(scale)/old;
        limit();update();
    }
    void cancel() {
        if(!drawing)return;
        drawing=false;frame=initial;selection=originalSelection;preview(composite(frame));update();
    }
    bool drawing=false;
private:
    QPoint pan,anchor,last,hand,hover{-1,-1};
    int scale=0;
    bool panning=false;
    QString stroke;
    QImage initial;
    int zoom() const {
        return scale?scale:qMax(1,qMin((width()-12)/frame.width(),(height()-12)/frame.height()));
    }
    QPoint origin() const {return rect().center()+pan-QRect(QPoint(),frame.size()*zoom()).center();}
    void limit() {
        const auto span=frame.size()*zoom();
        int x=qMax(0,(span.width()-width())/2+12),y=qMax(0,(span.height()-height())/2+12);
        pan={qBound(-x,pan.x(),x),qBound(-y,pan.y(),y)};
    }
    QPoint cell(QPoint p) const {
        p-=origin();
        return {qFloor(double(p.x())/zoom()),qFloor(double(p.y())/zoom())};
    }
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);p.fillRect(rect(),QColor("#131d25"));
        if(frame.isNull())return;
        const int z=zoom();
        p.translate(origin());
        QRect area(QPoint(),frame.size()*z);
        p.setClipRect(area);
        p.fillRect(area,checker());
        if(onion) {
            for(bool prev:{true,false}) {
                auto shadow=prev?before:after;
                if(shadow.isNull())continue;
                QPainter tint(&shadow);tint.setCompositionMode(QPainter::CompositionMode_SourceIn);
                tint.fillRect(shadow.rect(),prev?QColor("#68d9ff"):QColor("#ff97bd"));tint.end();
                p.setOpacity(.4);p.drawImage(area,shadow);
            }
            p.setOpacity(1);
        }
        p.drawImage(area,composite(frame));
        if(lines && z>=6) {
            p.setPen(QColor(13,20,31,75));
            for(int x=0;x<area.width();x+=z)p.drawLine(x,0,x,area.height());
            for(int y=0;y<area.height();y+=z)p.drawLine(0,y,area.width(),y);
        }
        if(!selection.isEmpty()) {
            auto box=QRect(selection.topLeft()*z,selection.size()*z).adjusted(0,0,-1,-1);
            p.setPen(QPen(Qt::black,2));p.drawRect(box);
            p.setPen(QPen(QColor("#ffe5a0"),2,Qt::DashLine));p.drawRect(box);
        }
        auto marker=[&](Array xy,QColor color){
            if(xy.size()!=2)return;
            QPoint center(xy[0].toInt()*z,xy[1].toInt()*z);
            for(auto pen:{QPen(Qt::black,4),QPen(color,2)}) {
                p.setPen(pen);
                p.drawLine(center-QPoint(7,0),center+QPoint(7,0));
                p.drawLine(center-QPoint(0,7),center+QPoint(0,7));
            }
        };
        marker(mark["pivot"].toArray(),QColor("#ffd16a"));
        for(auto point:mark["points"].toObject())marker(point.toArray(),QColor("#58edff"));
        if(frame.rect().contains(hover) && !panning) {
            auto box=QRect(hover*z,QSize(z,z));
            p.setPen(Qt::black);p.drawRect(box.adjusted(0,0,-1,-1));
            p.setPen(Qt::white);p.drawRect(box.adjusted(1,1,-2,-2));
        }
    }
    void strokeTo(QPoint at) {
        at={qBound(0,at.x(),frame.width()-1),qBound(0,at.y(),frame.height()-1)};
        if(stroke=="select") {
            selection=QRect(anchor,at).normalized();last=at;update();return;
        }
        if(stroke=="fill" && !selection.isEmpty() && !selection.contains(at))return;
        const bool free=stroke=="pencil" || stroke=="erase";
        auto a=free?last:anchor;
        Sequence s;
        s.frames={free?frame:initial};
        int index=0;
        Obj args{{"action",stroke},{"x",a.x()},{"y",a.y()},{"x2",at.x()},{"y2",at.y()},
                 {"dx",at.x()-a.x()},{"dy",at.y()-a.y()},{"brush",brush},{"filled",filled},
                 {"color",ink.name(QColor::HexArgb)}};
        if(!selection.isEmpty())args["region"]=region();
        if(s.modify(index,args).isEmpty()) {
            if(!free)steps={};
            steps.append(args);
            frame=s.frames[0];preview(composite(frame));last=at;update();
        }
    }
    void mousePressEvent(QMouseEvent *e) override {
        setFocus();
        if(e->button()==Qt::MiddleButton){panning=true;hand=e->pos();return;}
        if(drawing || (e->button()!=Qt::RightButton && e->button()!=Qt::LeftButton))return;
        hover=cell(e->pos());
        if(!frame.rect().contains(hover))return;
        if(e->button()==Qt::LeftButton && stamp){auto place=stamp;place(hover);return;}
        if(e->button()==Qt::LeftButton && (tool=="pick" || e->modifiers()&Qt::ShiftModifier)) {
            pick(composite(frame).pixelColor(hover));return;
        }
        initial=frame;anchor=last=hover;drawing=true;
        stroke=e->button()==Qt::RightButton?"erase":tool;
        if(stroke!="select" && !writable) {
            drawing=false;info("Show the selected layer to paint");return;
        }
        steps={};originalSelection=selection;
        strokeTo(hover);
    }
    void mouseMoveEvent(QMouseEvent *e) override {
        if(panning){pan+=e->pos()-hand;hand=e->pos();limit();update();return;}
        hover=cell(e->pos());
        info(QString("%1×   %2").arg(zoom()).arg(frame.rect().contains(hover)?
             QString("X %1   Y %2").arg(hover.x()).arg(hover.y()):QString()));
        if(drawing && stroke!="fill")strokeTo(hover);
        update();
    }
    void mouseReleaseEvent(QMouseEvent *e) override {
        if(e->button()==Qt::MiddleButton){panning=false;return;}
        if(!drawing)return;
        if(stroke!="fill" && cell(e->pos())!=last)strokeTo(cell(e->pos()));
        drawing=false;
        if(stroke!="select" && !steps.isEmpty())commit(frame);
        if(stroke=="shift" && !selection.isEmpty()) {
            selection=selection.translated(last-anchor).intersected(frame.rect());update();
        }
    }
    void leaveEvent(QEvent *) override {hover={-1,-1};update();}
    void wheelEvent(QWheelEvent *e) override {
        if(!drawing)changeZoom(e->angleDelta().y()>0?1:-1,e->position().toPoint());
        e->accept();
    }
    void keyPressEvent(QKeyEvent *e) override {
        if(e->key()==Qt::Key_Escape && stamp && dismiss){auto close=dismiss;close();return;}
        if(e->key()==Qt::Key_Escape && drawing){cancel();e->accept();return;}
        if(e->key()==Qt::Key_Escape && !selection.isEmpty()){selection={};update();e->accept();return;}
        QWidget::keyPressEvent(e);
    }
};

}
