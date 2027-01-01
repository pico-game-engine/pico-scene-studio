#pragma once
#include "tile_game.hpp"
#include "mechanics.hpp"
#include <array>
#include <cmath>

// Presentation and short-lived combat objects are reset on level entry and
// checkpoint restore. Keep the physics in sync with tile_app.py.
struct TileCombat {
    struct Shot {
        QPointF pos,velocity;
        int life=0,damage=0,sprite=0;
    };
    struct Shooter {
        QString spec,pattern;
        int speed=0,damage=0,interval=0,warning=0,sprite=0;
        int recharge=0,charge=0,burst=0,gap=0;
        bool busy() const {return charge || burst;}
    };
    std::array<Shot,8> shots{};
    QMap<QString,Shooter> shooters;
    QPointF pop;
    QString pixels;
    bool launched=false;
    int popMs=0,grace=0;
    bool charging(const QString &name) const {
        auto it=shooters.constFind(name);
        return it!=shooters.cend() && it->busy();
    }
    static QPointF origin(const TileActor &a,const TileFlight &f) {
        QPointF p=QPointF(a.position)+a.glide;
        if(f.carries(a.position,a.behavior))p+=f.displacement()+QPointF(.5,.5);
        return p;
    }
    void cancel(const QString &name) {shooters.remove(name);}
    void clearNearby(QPointF p,int radius) {
        for(auto &s:shots)if(s.life && QPointF::dotProduct(s.pos-p,s.pos-p)<=radius*radius)s.life=0;
    }
    // Sweep both moving targets in small relative steps so a slow frame
    // cannot tunnel through the bear or pass through an intervening ledge.
    int travel(int ms,const TileGame &map,QPointF before,QPointF player) {
        grace=qMax(0,grace-ms);
        int hit=0;
        for(auto &s:shots)if(s.life) {
            const auto travel=s.velocity*(ms*.001);
            const auto delta=player-before;
            const int count=1+int(5*(travel.manhattanLength()+delta.manhattanLength()));
            for(int i=1;i<=count;++i) {
                const double t=double(i)/count;
                auto p=s.pos+travel*t;
                if(map.blocked({int(std::floor(p.x()+.5)),int(std::floor(p.y()+.5))})) {s.life=0;break;}
                auto distance=p-before-delta*t;
                if(QPointF::dotProduct(distance,distance)<.25) {
                    if(!grace) {hit=s.damage;grace=450;}
                    s.life=0;
                    break;
                }
            }
            s.pos+=travel;
            s.life=qMax(0,s.life-ms);
        }
        return hit;
    }
    void fire(QPointF p,QPointF direction,const Shooter &shooter) {
        for(auto &s:shots)if(!s.life) {
            launched=true;
            s={p,direction*shooter.speed,2600,shooter.damage,shooter.sprite};
            return;
        }
    }
    bool update(int ms,const TileGame &map,TileMotion &motion,QPointF player,QRectF view) {
        launched=false;
        bool warn=false;
        for(const auto &a:map.actors) {
            auto config=motion.projectiles.find(a.name);
            if(config==motion.projectiles.end())continue;
            if(a.defeated()) {cancel(a.name);motion.projectiles.erase(config);continue;}
            auto &g=shooters[a.name];
            if(g.spec!=config.value()) {
                auto v=config.value().split(',');
                g={config.value(),v[1],v[2].toInt(),v[3].toInt(),v[4].toInt(),v[5].toInt(),v[6].toInt()};
            }
            const QPointF p=origin(a,motion.flight);
            auto d=player-p;
            const double range=QPointF::dotProduct(d,d);
            if(a.stunMs || !view.contains(p) || range>49) {
                g.charge=g.burst=0;
                if(!g.interval) {cancel(a.name);motion.projectiles.erase(config);}
                continue;
            }
            if(g.recharge) {g.recharge=qMax(0,g.recharge-ms);continue;}
            if(!g.busy()) {
                if(range<2.25)continue;
                g.charge=g.warning;
                warn=true;
                continue;
            }
            if(g.charge) {
                g.charge=qMax(0,g.charge-ms);
                if(g.charge)continue;
                g.burst=g.pattern=="burst"?3:1;
                g.gap=0;
            } else if((g.gap-=ms)>0)continue;
            if(range>=1.) {
                d/=std::sqrt(range);
                fire(p,d,g);
                if(g.pattern=="spread")for(double sine:{-.384,.384})
                    fire(p,{d.x()*.92333-d.y()*sine,d.y()*.92333+d.x()*sine},g);
            }
            g.gap=200;
            if(!--g.burst) {
                g.recharge=g.interval;
                if(!g.interval) {cancel(a.name);motion.projectiles.erase(config);}
            }
        }
        return warn;
    }
};
