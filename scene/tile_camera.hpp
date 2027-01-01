#pragma once
#include <QPointF>
#include <QSize>
#include <algorithm>

// Match _follow_axis in tile_app.py. Camera position is presentation state,
// independent of the integer cell used for rules, saves and collision.
struct TileCamera {
    QPointF position;
    bool tracking=false;

    void advance(QPointF player,QSize map,QSize window,int elapsed) {
        const double dt=std::clamp(elapsed,0,200);
        auto axis=[&](double old,double pos,int size,int count,double low,double high) {
            const double limit=count-size;
            if(!tracking) return std::clamp(pos-size/2,0.,limit);
            const double target=std::clamp(old,pos-(size-1)*high,pos-(size-1)*low);
            const double eased=old+(target-old)*dt/(90+dt);
            return std::clamp(std::clamp(eased,pos-(size-1),pos),0.,limit);
        };
        position={axis(position.x(),player.x(),window.width(),map.width(),.27,.53),
                  axis(position.y(),player.y(),window.height(),map.height(),.20,.83)};
        tracking=true;
    }
};
