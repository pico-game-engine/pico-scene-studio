#include "mechanics.hpp"
#include "tile_projectile.hpp"
#include "tile_game.hpp"
#include <QJsonArray>
#include <cmath>
#include <algorithm>

static QString keyName(int key) {
    switch(key) {
    case Qt::Key_Left:return "Left";
    case Qt::Key_Right:return "Right";
    case Qt::Key_Up:return "Up";
    case Qt::Key_Down:return "Down";
    case Qt::Key_E: case Qt::Key_Return: case Qt::Key_Enter: case Qt::Key_Space:return "Center";
    default:return {};
    }
}
void Controls::bind(const QString &arg) {
    const auto name=arg.section('=',0,0);
    bindings.removeIf([&](auto it){return it.value()==name;});
    bindings[arg.section('=',1)]=name;
}
static int physicalKey(int key) {return key==Qt::Key_Enter ? Qt::Key_Return : key;}
bool Controls::mapped(int key) const {
    return project.contains(physicalKey(key)) || bindings.contains(keyName(key));
}
QStringList Controls::active() const {
    QStringList names;
    for(const auto &name:held) if(!names.contains(name)) names.append(name);
    return names;
}
QString Controls::press(int key) {
    key=physicalKey(key);
    if(held.contains(key)) return {};
    const auto it=project.constFind(key);
    const auto name=it==project.cend() ? bindings.value(keyName(key)) : it.value();
    if(name.isEmpty()) return {};
    const bool first=std::find(held.cbegin(),held.cend(),name)==held.cend();
    held[key]=name;
    return first ? name : QString();
}
QString Controls::release(int key) {
    const auto name=held.take(physicalKey(key));
    return std::find(held.cbegin(),held.cend(),name)==held.cend() ? name : QString();
}

QPointF TileFlight::displacement() const {
    const double t=double(elapsed)/duration;
    return from+(target-from)*(t*t*(3-2*t));
}

double TileFlight::flap() const {
    return 1.-std::abs(phase%320-160)/80.;
}

void TileMotion::command(const QString &op,const QString &arg,QPoint player) {
    const auto args=arg.split(',');
    int a=args[0].toInt(),b=args.value(1).toInt();
    if(op=="retryPost") {
        const QPoint post(a,b);
        if(!posts.contains(post)) posts.append(post);
    }
    else if(op=="travelPercent") travelPercent=std::clamp(a,1,100);
    else if(op=="stomp") {physics=true;stomp=a;}
    else if(op=="projectile") {physics=true;projectiles[args[0]]=arg;}
    else if(op=="stun") {stunRadius=a;stunMs=b;}
    else if(op=="parallax") {backgroundSpeed=a;rain=b;}
    else if(op=="zoom") zoom=a;
    else if(op=="flight") {
        const QRect area(a,b,args[2].toInt(),args[3].toInt());
        if(area!=flight.area) flight={};
        flight.area=area;
        flight.from=flight.displacement();
        flight.target={args[4].toDouble(),args[5].toDouble()};
        flight.duration=args[6].toInt();
        flight.elapsed=0;
        physics=true;
    }
    else if(op=="shake") {power=a;shake=b;}
    else if(op=="pan") {
        from=follow ? QPointF(player) : focus;
        focus=from;target={double(a),double(b)};follow=false;
        pan=duration=args.value(2).toInt();
    } else if(op=="cameraFollow") {follow=true;pan=0;}
    else if(op=="animation") clips[arg.section('=',0,0)]=arg.section('=',1);
    else if(op=="pose") {pose=args[0];poseTime=b;}
    else if(op=="gravity") {physics=true;gravity=a;}
    else if(op=="friction") {physics=true;friction=a;}
    else if(op=="jump") {if(grounded) {velocity.setY(-a);grounded=false;}}
    else if(op=="velocity" || op=="acceleration") {
        physics=true;
        auto &v=op=="velocity" ? velocity : acceleration;
        if(args[0]!="*") v.setX(a);
        if(args[1]!="*") v.setY(b);
    }
}
QString TileMotion::animation() const {
    if(poseTime) return pose;
    if(std::abs(velocity.x())>=5) return "run";
    return walk || std::abs(velocity.x())>.1 ? "walk" : "idle";
}
void TileMotion::tick(int ms,QPoint &player,const std::function<bool(QPoint)> &blocked,
                      const std::function<bool(QPoint)> &move) {
    shake=qMax(0,shake-ms);poseTime=qMax(0,poseTime-ms);walk=qMax(0,walk-ms);
    if(pan) {
        pan=qMax(0,pan-ms);
        const double t=1.-double(pan)/duration;
        focus=from+(target-from)*(t*t*(3-2*t));
    }
    if(!flight.area.isEmpty()) {
        flight.elapsed=qMin(flight.duration,flight.elapsed+ms);
        flight.phase=(flight.phase+ms)%960;
    }
    if(!physics) return;
    for(int left=qMin(ms,200);left>0;left-=10) {
        const double dt=qMin(left,10)*.001;
        for(int axis=0;axis<2;++axis) {
            auto &v=axis ? velocity.ry() : velocity.rx();
            auto &rem=axis ? offset.ry() : offset.rx();
            const double a=axis ? acceleration.y()+gravity : acceleration.x();
            v=std::clamp(v+a*dt,-30.,30.);
            if(!axis && !a) v-=std::clamp(v,-friction*dt,friction*dt);
            // Leave velocity intact so takeoff and airborne steering keep their range.
            rem+=v*dt*(!axis && grounded ? travelPercent*.01 : 1.);
            if(axis && v) grounded=false;
            if(std::abs(rem)<.5) {
                if(axis && rem>=0 && v>=0 && blocked(player+QPoint(0,1))) {rem=v=0;grounded=true;}
                continue;
            }
            const int step=rem<0 ? -1 : 1;
            const auto next=player+QPoint(axis?0:step,axis?step:0);
            if(blocked(next)) {
                if(axis && step>0) grounded=true;
                rem=v=0;
            } else {
                rem-=step;
                if(!move(next)) return;
            }
        }
    }
}
QPoint TileMotion::origin(QPoint player,QSize map,QSize window) const {
    QPoint centre=follow ? player : focus.toPoint();
    int jitter=shake ? ((shake/40)%2 ? power : -power) : 0;
    return {std::clamp(centre.x()-window.width()/2+jitter,0,map.width()-window.width()),
            std::clamp(centre.y()-window.height()/2-jitter,0,map.height()-window.height())};
}
QJsonObject TileMotion::save() const {
    QJsonObject sheet;
    for(auto i=clips.begin();i!=clips.end();++i) sheet[i.key()]=i.value();
    QJsonObject saved{{"values",QJsonArray{offset.x(),offset.y(),velocity.x(),velocity.y(),acceleration.x(),acceleration.y(),
        gravity,friction,zoom,follow,focus.x(),focus.y(),physics,grounded,from.x(),from.y(),target.x(),target.y(),
        pan,duration,shake,power,pose,poseTime,walk}},{"clips",sheet}};
    QJsonArray firing;
    for(const auto &spec:projectiles)if(spec.section(',',4,4)!="0")firing.append(spec);
    if(!firing.isEmpty())saved["projectiles"]=firing;
    if(backgroundSpeed!=100) saved["backgroundSpeed"]=backgroundSpeed;
    if(rain) saved["rain"]=rain;
    if(travelPercent!=100) saved["travelPercent"]=travelPercent;
    if(stomp) saved["stomp"]=stomp;
    const auto &f=flight;
    if(!f.area.isEmpty()) saved["flight"]=QJsonArray{f.area.x(),f.area.y(),f.area.width(),f.area.height(),
        f.from.x(),f.from.y(),f.target.x(),f.target.y(),f.duration,f.elapsed,f.phase};
    return saved;
}
void TileMotion::restore(const QJsonObject &data) {
    const auto r=data["values"].toArray();
    if(r.size()!=25) return;
    auto point=[&](int i){return QPointF(r[i].toDouble(),r[i+1].toDouble());};
    offset=point(0);velocity=point(2);acceleration=point(4);gravity=r[6].toDouble();friction=r[7].toDouble();
    zoom=std::clamp(r[8].toInt(),50,300);follow=r[9].toBool();focus=point(10);physics=r[12].toBool();grounded=r[13].toBool();
    from=point(14);target=point(16);pan=qMax(0,r[18].toInt());duration=qMax(pan,r[19].toInt());
    shake=r[20].toInt();power=r[21].toInt();pose=r[22].toString();poseTime=r[23].toInt();walk=r[24].toInt();
    backgroundSpeed=std::clamp(data["backgroundSpeed"].toInt(100),0,100);
    rain=std::clamp(data["rain"].toInt(),0,48);
    travelPercent=std::clamp(data["travelPercent"].toInt(100),1,100);
    stomp=std::clamp(data["stomp"].toInt(),0,30);
    projectiles.clear();
    for(const auto &entry:data["projectiles"].toArray()) {
        auto spec=entry.toString();
        if(tile_projectile::validate(spec).isEmpty())projectiles[spec.section(',',0,0)]=spec;
    }
    stunRadius=stunMs=0;
    flight={};
    const auto f=data["flight"].toArray();
    if(f.size()==11 && f[8].toInt()>0 && f[8].toInt()<=60000 && f[9].toInt()>=0 && f[9].toInt()<=f[8].toInt()) {
        const QRect area(f[0].toInt(),f[1].toInt(),f[2].toInt(),f[3].toInt());
        if(!area.isEmpty() && QRect(0,0,TileGame::maxColumns,TileGame::maxRows).contains(area))
            flight={area,{f[4].toDouble(),f[5].toDouble()},{f[6].toDouble(),f[7].toDouble()},
                    f[8].toInt(),f[9].toInt(),f[10].toInt()%960};
    }
    const auto sheet=data["clips"].toObject();
    clips.clear();
    for(auto i=sheet.begin();i!=sheet.end();++i) clips[i.key()]=i.value().toString();
}
