#pragma once
#include "king_animation.hpp"

namespace king::animation {
// All panel art is drawn at device resolution, then exported with the game.
// Parchment, carved walnut and gilded fittings share the scene's palette.
inline QImage makePanel(int h) {
    auto panel=canvas(320,h);
    const QColor edge("#411931"),wood("#87332a"),bronze("#c8752a"),
                 brass("#ffbd4c"),shine("#fff59f"),red("#ac3839");
    unsigned seed=329;
    for(int y=0;y<h;++y) for(int x=0;x<320;++x) {
        seed=1664525u*seed+1013904223u;
        int rim=qMin(qMin(x,319-x),qMin(y-4,h-1-y));
        int shade=qMax(0,14-rim)*5+int(seed>>28)-6;
        if((seed>>25)==0) shade+=27;
        panel.setPixelColor(x,y,QColor(qMin(255,255-shade/2),qMin(255,216-shade),qMax(12,151-shade)));
    }
    QPainter p(&panel);
    p.setBrush(Qt::NoBrush);
    for(int i=0;i<6;++i) {
        const QColor colors[]={edge,wood,bronze,brass,edge,bronze};
        p.setPen(colors[i]);
        p.drawRect(i,i+4,319-i*2,h-5-i*2);
    }
    // A recessed rail above the paper holds the jewels that mark hotspots.
    const QColor rail[]={edge,bronze,shine,wood,edge,edge,wood,bronze,brass,edge};
    for(int i=0;i<10;++i) p.fillRect(0,i,320,1,rail[i]);
    for(int x:{0,319}) for(int y:{9,h-6}) {
        p.save();
        p.translate(x,y);
        p.scale(x ? -1 : 1,y==9 ? 1 : -1);
        p.setPen(wood);
        p.drawLine(4,16,20,0);
        p.drawLine(4,12,16,0);
        p.setPen(brass);
        p.drawLine(4,14,18,0);
        p.setPen(edge);
        p.setBrush(bronze);
        p.drawEllipse(QPoint(6,1),5,5);
        p.setBrush(red);
        p.drawEllipse(QPoint(6,1),3,3);
        p.fillRect(5,0,2,1,shine);
        p.restore();
    }
    // An embossed flourish on the free edge.
    for(int y=24;y<h-16;y+=9) {
        p.setPen(QColor("#c98246"));
        p.drawLine(309,y-3,312,y);
        p.drawLine(312,y,309,y+3);
    }
    return panel;
}

inline const QImage &panel(bool bag) {
    static const QImage journal=makePanel(80), inventory=makePanel(128);
    return bag ? inventory : journal;
}

inline QImage cameo(int slot) {
    const int id=slot/5 ? slot/5+5 : 0;
    const int mood=slot%5;
    auto sprite=art(id ? "cast" : "action",id ? id : 4).convertToFormat(QImage::Format_ARGB32);
    QPainter face(&sprite);
    react(face,id,mood,false);
    face.end();
    auto image=panel(false).copy(13,12,60,60);
    QPainter p(&image);
    p.setPen(Qt::NoPen);
    int radius=30;
    for(auto color:{"#52223c","#ac4926","#ffe18b","#e79a28","#562236","#90264a"}) {
        p.setBrush(QColor(color));
        p.drawEllipse(QPoint(30,30),radius,radius);
        --radius;
    }
    QPainterPath opening;
    opening.addEllipse(QPoint(30,30),25,25);
    p.setClipPath(opening);
    for(int y=5;y<55;y+=6) for(int x=5;x<55;x+=6)
        p.fillRect(x+(y%12==5 ? 2 : 0),y,2,2,QColor("#b84045"));
    auto center=eye(id);
    p.drawImage(QRect(30-center.x()*2,30-center.y()*2,sprite.width()*2,sprite.height()*2),sprite);
    p.setClipping(false);
    glint(p,11,11,3);
    glint(p,50,48,2);
    return image;
}

inline const QImage &lens() {
    static const auto image=[]{
        auto frame=canvas(36,36);
        QPainter p(&frame);
        const QColor edge("#2c0f27"),metal("#ffba38");
        for(auto pen:{QPen(edge,7),QPen(QColor("#b34334"),4),QPen(metal,2)}) {
            p.setPen(pen);
            p.drawLine(23,23,31,31);
        }
        for(auto pen:{QPen(edge,5),QPen(metal,3),QPen(QColor("#ffffcb"),1)}) {
            p.setPen(pen);
            p.drawEllipse(QPoint(14,14),11,11);
        }
        p.setPen(QPen(QColor("#acffff"),2));
        p.drawArc(6,6,16,16,95*16,60*16);
        glint(p,6,6,4,Qt::white);
        p.end();
        return frame;
    }();
    return image;
}

inline const QImage &waymark(bool pip) {
    static const auto symbols=[]{
        QList<QImage> result;
        for(bool pointer:{false,true}) {
            auto mark=canvas(11,10);
            QPainter p(&mark);
            const QColor ruby("#e03a48"),gold("#ffce52"),ink("#431726");
            for(int y=0;y<10;++y) {
                int w=pointer ? (9-y)/2 : 4-qAbs(4-y);
                if(w<0) continue;
                p.fillRect(5-w,y,w*2+1,1,ink);
                if(w>0) p.fillRect(6-w,y,2*w-1,1,gold);
                if(w>1) p.fillRect(7-w,y,2*w-3,1,pointer ? QColor("#abffff") : ruby);
            }
            p.fillRect(4,2,2,2,Qt::white);
            p.end();
            result.append(mark);
        }
        return result;
    }();
    return symbols.at(pip);
}
} // namespace king::animation
