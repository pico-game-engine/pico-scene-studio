#pragma once
#include <QPainter>
#include <QPointer>
#include <functional>

// Paint in widget pixels so zooming out never hides the distinction between
// the current selection, a potential destination and the actual drop target.
namespace canvas_feedback {
inline const QColor selected("#ffcf66"), target("#70ebbc"), blocked("#ff8176");

inline void border(QPainter &p,QRectF rect,QColor color=selected,bool dashed=false,double radius=3) {
    if(rect.isEmpty())return;
    p.save();
    p.setBrush(Qt::NoBrush);
    p.setRenderHint(QPainter::Antialiasing);
    for(bool shadow:{true,false}) {
        QPen pen(shadow?QColor(12,21,30,218):color,shadow?4:2);
        pen.setCosmetic(true);
        if(dashed)pen.setDashPattern(shadow?QList<qreal>{1.5,1.5}:QList<qreal>{3,3});
        p.setPen(pen);
        p.drawRoundedRect(rect,radius,radius);
    }
    p.restore();
}

inline void destination(QPainter &p,QRectF rect,bool active,bool allowed=true) {
    border(p,rect,allowed?target:blocked,!active,5);
    if(active)p.fillRect(rect,allowed?QColor(112,235,188,23):QColor(255,129,118,32));
}

inline void hint(QPainter &p,QRect bounds,QPoint at,QString message,bool allowed=true) {
    if(bounds.width()<35 || bounds.height()<20)return;
    p.save();
    const auto color=allowed?target:blocked;
    auto text=p.fontMetrics().elidedText(message,Qt::ElideRight,bounds.width()-36);
    QRect label(0,0,p.fontMetrics().horizontalAdvance(text)+30,p.fontMetrics().height()+8);
    bounds.adjust(2,2,-2,-2);
    int top=at.y()-label.height()-17;
    if(top<bounds.top())top=at.y()+18;
    label.moveTopLeft({qBound(bounds.left(),at.x()+15,qMax(bounds.left(),bounds.right()-label.width())),
                       qBound(bounds.top(),top,qMax(bounds.top(),bounds.bottom()-label.height()))});
    p.setRenderHint(QPainter::Antialiasing);
    p.setBrush(QColor(13,25,32,247));p.setPen(QPen(color,1));
    p.drawRoundedRect(label,4,4);
    auto c=QPoint(label.left()+12,label.center().y());
    p.setPen(QPen(color,2,Qt::SolidLine,Qt::RoundCap));
    if(allowed) {
        p.drawLine(c+QPoint(-4,0),c+QPoint(4,0));p.drawLine(c+QPoint(0,-4),c+QPoint(0,4));
    } else {
        p.drawEllipse(c,5,5);p.drawLine(c+QPoint(-3,3),c+QPoint(3,-3));
    }
    p.setPen(Qt::white);
    p.drawText(label.adjusted(23,0,-4,0),Qt::AlignVCenter|Qt::AlignLeft,text);
    p.restore();
}

// Start the preview while the pointer is still over the source. Qt runs a
// nested event loop during the drag, including on Escape and ignored drops.
template<class View> class Source : public View {
public:
    using View::View;
    std::function<void(bool)> previewDrag;
protected:
    void startDrag(Qt::DropActions actions) override {
        QPointer<View> alive(this);
        if(previewDrag)previewDrag(true);
        View::startDrag(actions);
        if(alive && previewDrag)previewDrag(false);
    }
};
}
