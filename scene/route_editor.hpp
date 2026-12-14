#pragma once
#include "document.hpp"
#include <QDialog>
#include <QFormLayout>
#include <QLineEdit>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QVBoxLayout>

namespace studio_nodes {
class RouteMap : public QWidget {
    const Scene &room;
    QUuid actor;
    QPointF center;
    double scale=1;
    int drag=-1;
    QPointF screen(QPointF p) const {return rect().center()+(p-center)*scale;}
    QPointF world(QPointF p) const {
        auto q=center+(p-rect().center())/scale;
        return {qRound(q.x()*4)*.25,qRound(q.y()*4)*.25};
    }
public:
    QVector<QPointF> path;
    double sight=0,cone=0,facing=0;
    std::function<void()> changed;
    RouteMap(const Scene &room,QUuid id):room(room),actor(id) {
        setFixedSize(480,380);
        setCursor(Qt::CrossCursor);
    }
    void fit() {
        QRectF bounds(room.spawn-QPointF(3,3),QSizeF(6,6));
        auto include=[&](QPointF p){bounds|=QRectF(p-QPointF(1,1),QSizeF(2,2));};
        for(auto &o:room.objects) if(!o.terrain) include(o.position);
        for(auto p:path) include(p);
        center=bounds.center();scale=qMin(460./bounds.width(),360./bounds.height());
        update();
    }
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);p.fillRect(rect(),QColor("#162a35"));
        p.setPen(QColor("#263e4c"));
        const int pitch=qMax(1,int(std::ceil(20/scale)));
        auto a=world({0,0}),b=world({480,380});
        for(int i=int(a.x()/pitch);i*pitch<b.x();i++) p.drawLine(screen({double(i*pitch),a.y()}),screen({double(i*pitch),b.y()}));
        for(int i=int(a.y()/pitch);i*pitch<b.y();i++) p.drawLine(screen({a.x(),double(i*pitch)}),screen({b.x(),double(i*pitch)}));
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(QColor("#d4e4ee"));p.drawText(12,21,"X →    Z ↓");
        p.drawText(screen(room.spawn)+QPointF(7,-7),"Player");
        p.drawEllipse(screen(room.spawn),4,4);
        for(auto &o:room.objects) if(!o.terrain) {
            p.setBrush(o.id==actor ? QColor("#efbc5a") : QColor("#6c8594"));
            p.setPen(Qt::NoPen);p.drawEllipse(screen(o.position),6,6);
            if(o.id==actor) {
                p.setPen(QPen(QColor("#efbc5a"),2));p.setBrush(Qt::NoBrush);
                p.drawEllipse(screen(o.position),15,15);
            }
        }
        const int index=room.objectIndex(actor);
        if(sight>0 && index>=0) {
            QPointF origin=screen(room.objects[index].position);
            const double r=sight*scale;
            p.setPen(QPen(QColor("#efbc5a"),1));p.setBrush(QColor(239,188,90,45));
            p.drawPie(QRectF(origin-QPointF(r,r),QSizeF(2*r,2*r)),qRound((-facing-cone/2)*16),qRound(cone*16));
        }
        p.setPen(QPen(QColor("#63ddbd"),2,Qt::DashLine));
        for(int i=0;i<path.size();i++) p.drawLine(screen(path[i]),screen(path[(i+1)%path.size()]));
        for(int i=0;i<path.size();i++) {
            auto pos=screen(path[i]);
            p.setPen(Qt::NoPen);p.setBrush(QColor("#63ddbd"));p.drawEllipse(pos,11,11);
            p.setPen(QColor("#122632"));p.drawText(QRectF(pos-QPointF(11,11),QSizeF(22,22)),Qt::AlignCenter,QString::number(i+1));
        }
    }
    void mousePressEvent(QMouseEvent *e) override {
        drag=-1;
        for(int i=0;i<path.size();i++) if(QLineF(screen(path[i]),e->position()).length()<13) {
            if(e->button()==Qt::RightButton) {path.removeAt(i);changed();}
            else drag=i;
            return;
        }
        if(e->button()==Qt::LeftButton && path.size()<32) {
            path<<world(e->position());drag=path.size()-1;changed();
        }
    }
    void mouseMoveEvent(QMouseEvent *e) override {
        if(drag>=0 && e->buttons()&Qt::LeftButton && rect().contains(e->pos())) {
            path[drag]=world(e->position());changed();
        }
    }
};
inline QString editRoute(QWidget *parent,const Scene &room,const QString &arg,bool guard=false) {
    QDialog d(parent);d.setWindowTitle(guard ? "Guard patrol" : "Edit waypoints");
    QVBoxLayout layout(&d);
    QDoubleSpinBox speed;
    speed.setPrefix("Speed   ");speed.setSuffix(" units/s");speed.setRange(.01,40);
    QStringList fields=arg.section('|',1).split(';');
    const auto config=fields.takeFirst().split(',');
    speed.setValue(config.value(guard ? 3 : 0).toDouble());
    QDoubleSpinBox distance,cone,facing,search;
    QLineEdit seen(config.value(4)),lost(config.value(5));
    QHBoxLayout body;
    QFormLayout options;
    if(guard) {
        speed.setRange(.1,20);
        auto spin=[&](QString label,QDoubleSpinBox &s,int k,double low,double high) {
            s.setRange(low,high);s.setValue(config.value(k).toDouble());options.addRow(label,&s);
        };
        spin("Sight distance",distance,0,.1,100);
        spin("Cone (°)",cone,1,1,360);
        spin("Facing (°)",facing,2,-360,360);
        spin("Investigate (s)",search,6,0,60);
        options.addRow("Seen signal",&seen);options.addRow("Lost signal",&lost);
    }
    const auto id=arg.section('|',0,0);
    RouteMap map(room,QUuid(id));
    for(auto field:fields) map.path<<QPointF(field.section(',',0,0).toDouble(),field.section(',',1).toDouble());
    QLabel hint;
    hint.setWordWrap(true);hint.setFixedWidth(480);
    QDialogButtonBox buttons(QDialogButtonBox::Ok|QDialogButtonBox::Cancel);
    layout.addWidget(&speed);layout.addLayout(&body);body.addWidget(&map);
    if(guard) body.addLayout(&options);
    layout.addWidget(new QLabel("Gold marks the prop. Click to add, drag to move, right-click to remove."));
    layout.addWidget(&hint);layout.addWidget(&buttons);
    auto clear=buttons.addButton("Clear route",QDialogButtonBox::ResetRole);
    QString value;
    map.changed=[&] {
        value=id+"|"+QString::number(speed.value());
        if(guard) {
            map.sight=distance.value();map.cone=cone.value();map.facing=facing.value();
            value=id+"|"+QStringList{QString::number(map.sight),QString::number(map.cone),QString::number(map.facing),
                QString::number(speed.value()),seen.text(),lost.text(),QString::number(search.value())}.join(',');
        }
        for(auto point:map.path) value+=";"+QString::number(point.x())+","+QString::number(point.y());
        auto error=validateRules(QJsonArray{QJsonArray{"start","always","",guard ? "guard" : "route",value}},GameKind::Room);
        buttons.button(QDialogButtonBox::Ok)->setEnabled(error.isEmpty());
        hint.setText(error.isEmpty() ? (map.path.isEmpty() ? QString("After losing sight, return home.") : QString(guard ? "%1 stops · Resume patrol after investigation." : "%1 stops · Loop through the waypoints.").arg(map.path.size())) : error);
        map.update();
    };
    for(auto *s:{&speed,&distance,&cone,&facing,&search}) QObject::connect(s,&QDoubleSpinBox::valueChanged,&d,map.changed);
    for(auto *s:{&seen,&lost}) QObject::connect(s,&QLineEdit::textChanged,&d,map.changed);
    QObject::connect(clear,&QPushButton::clicked,&d,[&]{map.path.clear();map.changed();});
    QObject::connect(&buttons,&QDialogButtonBox::accepted,&d,&QDialog::accept);
    QObject::connect(&buttons,&QDialogButtonBox::rejected,&d,&QDialog::reject);
    map.fit();map.changed();
    return d.exec()==QDialog::Accepted ? value : QString();
}
}
