#include "room_tools.hpp"
#include "cutscene_playback.hpp"
#include <QtMath>
#include "gameplay.hpp"
#include <QPainter>
#include <QJsonArray>
#include <cmath>

HitBox HitBox::parse(QString value) {
    auto f=value.split(',');
    return {f.value(0).toInt(),f.value(1).toInt(),f.value(2).toDouble(),f.value(3).toDouble(),
        f.value(4).toDouble(),f.value(5).toDouble(),f.value(6)};
}
QString HitBox::text() const {
    return QString("%1,%2,%3,%4,%5,%6,%7").arg(layer).arg(mask).arg(width).arg(height).arg(depth).arg(offset).arg(kind);
}
QString RoomTools::transition(QUuid id,const QString &event) {
    auto it=machines.find(id);
    if(it==machines.end()) return {};
    for(const auto &row:it->graph.split(';').mid(1)) {
        const auto f=row.split(',');
        if(f.size()==5 && f[0]==it->state && f[1]==event) {
            it->state=f[2];
            it->pose=f[4].toInt();
            return f[3]=="-" ? QString() : f[3];
        }
    }
    return {};
}
void RoomTools::command(const QString &op,const QString &arg) {
    if(op=="body") {
        gravity=arg.section(',',0,0).toDouble(); speed=arg.section(',',1,1).toDouble();
        acceleration=arg.section(',',2,2).toDouble();drag=arg.section(',',3,3).toDouble();
    } else if(op=="leap" && gravity && grounded) {
        vertical=arg.toDouble();grounded=false;ride={};
    } else if(op=="rig") {
        camera=arg;
        remaining=duration=arg.section(',',-1).toInt();
    } else if(op=="particles") {
        effect=arg.startsWith("off,") ? QString() : arg;age=0;
    } else if(op=="panel") {panel=arg;selected=0;}
}
// Absolute camera poses and relative prop poses share the same key format.
QList<KeyPose> KeyPose::decode(const QString &keys) {
    QList<KeyPose> path;
    for(const auto &row:keys.split(';')) {
        const auto f=row.split(',');
        if(f.size()!=7) break;
        path.append({f[0].toInt(),{f[1].toDouble(),f[2].toDouble()},f[3].toDouble(),f[4].toDouble(),f[5].toDouble(),f[6]});
    }
    return path;
}
KeyPose KeyPose::sample(const QList<KeyPose> &path,int before,int now,QStringList &events) {
    auto next=std::upper_bound(path.cbegin(),path.cend(),before,[](int t,const KeyPose &k){return t<k.ms;});
    for(;next!=path.cend() && next->ms<=now;++next)
        if(next->cue!="-") events<<next->cue;
    return cutscene::Playback::sample(path,now);
}
KeyPose KeyPose::sample(const QString &keys,int before,int now,QStringList &events) {
    return sample(decode(keys),before,now,events);
}
RoomTools::Pose RoomTools::view(Pose player) const {
    if(!cameraKeys.isEmpty()) {
        auto key=cutscene::Playback::sample(cameraPath,cameraTime);
        return {key.point,key.height,key.yaw};
    }
    Pose target=player;
    if(camera.startsWith("follow,")) {
        double a=qDegreesToRadians(player.yaw);
        target.eye-=QPointF(cos(a),sin(a))*camera.section(',',1,1).toDouble();
        target.y+=camera.section(',',2,2).toDouble();
    } else if(camera.startsWith("fixed,")) {
        auto f=camera.split(',');
        target={{f.value(1).toDouble(),f.value(2).toDouble()},f.value(3).toDouble(),f.value(4).toDouble()};
    }
    if(remaining<=0 || duration<=0) return target;
    double t=1.-double(remaining)/duration;
    t=t*t*(3-2*t);
    return {from.eye+(target.eye-from.eye)*t,from.y+(target.y-from.y)*t,
            from.yaw+std::remainder(target.yaw-from.yaw,360.)*t};
}
void RoomTools::tick(int ms) {
    if(!cameraKeys.isEmpty() && cameraTime<60000) {
        int next=qMin(60000,cameraTime+ms);
        KeyPose::sample(cameraPath,cameraTime,next,cues);
        cameraTime=next;
    }
    remaining=qMax(0,remaining-ms);
    if(!effect.isEmpty()) {
        int limit=effect.section(',',2,2).toInt();
        age+=ms;
        if(limit && age>=limit) effect.clear();
        if(!limit) age%=20000;
    }
}
QJsonObject RoomTools::save() const {
    QJsonObject bounds,graphs;
    for(auto i=boxes.begin();i!=boxes.end();++i) bounds[i.key().toString()]=i->text();
    for(auto i=machines.begin();i!=machines.end();++i)
        graphs[i.key().toString()]=QJsonArray{i->graph,i->state,i->pose};
    return {{"cameraKeys",cameraKeys},{"cameraTime",cameraTime},{"boxes",bounds},{"graphs",graphs},{"avatar",avatar.toString()},{"ride",ride.toString()},
        {"body",QJsonArray{gravity,speed,acceleration,drag,feet,vertical,grounded,velocity.x(),velocity.y()}},
        {"view",QJsonArray{camera,from.eye.x(),from.eye.y(),from.y,from.yaw,duration,remaining,effect,age}}};
}
void RoomTools::load(const QJsonObject &data) {
    cameraKeys=data["cameraKeys"].toString();cameraPath=KeyPose::decode(cameraKeys);cameraTime=data["cameraTime"].toInt();
    auto bounds=data["boxes"].toObject(),graphs=data["graphs"].toObject();
    for(auto i=bounds.begin();i!=bounds.end();++i) boxes[QUuid(i.key())]=HitBox::parse(i.value().toString());
    for(auto i=graphs.begin();i!=graphs.end();++i) {
        auto m=i.value().toArray();
        if(m.size()==3) machines[QUuid(i.key())]={m[0].toString(),m[1].toString(),m[2].toInt()};
    }
    avatar=QUuid(data["avatar"].toString());ride=QUuid(data["ride"].toString());
    auto b=data["body"].toArray(),v=data["view"].toArray();
    if(b.size()==9 && v.size()==9) {
        gravity=b[0].toDouble();speed=b[1].toDouble();acceleration=b[2].toDouble();drag=b[3].toDouble();
        feet=b[4].toDouble();vertical=b[5].toDouble();grounded=b[6].toBool();velocity={b[7].toDouble(),b[8].toDouble()};
        camera=v[0].toString();from={{v[1].toDouble(),v[2].toDouble()},v[3].toDouble(),v[4].toDouble()};
        duration=v[5].toInt();remaining=v[6].toInt();effect=v[7].toString();age=v[8].toInt();
    }
}
void FrameProfile::frame() {
    if(!enabled) return;
    if(clock.isValid()) {
        frames.append(int(clock.restart()));
        if(frames.size()>24) frames.removeFirst();
    } else clock.start();
}
QString FrameProfile::summary() const {
    if(!enabled || frames.isEmpty()) return {};
    int total=0,worst=0,hot=0;
    for(auto ms:frames) {total+=ms;worst=qMax(worst,ms);}
    for(auto i=costs.begin();i!=costs.end();++i)
        if(!hot || costs[hot].first<i->first) hot=i.key();
    auto line=QString("Desktop   %1 FPS · slowest %2 ms").arg(qRound(frames.size()*1000./qMax(1,total))).arg(worst);
    if(hot) {
        const auto count=costs[hot].second;
        line+=QString("\nMost time   #%1 · %2 %3 · %4 µs total").arg(hot).arg(count)
              .arg(count==1 ? "call" : "calls").arg(costs[hot].first/1000);
    }
    return line;
}

// The same deterministic particle paths are sampled by the SD overlay.
void RoomTools::draw(QPainter &p,const PlayState &state,const QSet<QString> &items) const {
    p.save();
    p.setClipRect(0,0,320,320);
    if(!effect.isEmpty()) {
        const auto f=effect.split(',');
        const auto kind=f.value(0);
        const int ox=f.value(3).toInt(),oy=f.value(4).toInt();
        for(int i=0;i<qBound(0,f.value(1).toInt(),64);++i) {
            int t=(age+i*193)%1000;
            int x=(i*83+age/24)%320,y=(i*137+age/3)%320,w=1,h=6;
            QColor color("#8ecaff");
            if(kind=="snow") {x=(i*83+int(9*sin(i+age*.003))+320)%320;y=(i*137+age/18)%320;w=h=3;color=Qt::white;}
            else if(kind=="dust" || kind=="sparks") {
                bool sparks=kind=="sparks";
                x=ox+((i*73)%151-75)*t/1000;
                y=oy-(sparks ? 270 : 75)*t/1000+(sparks ? 3*t*t/10000 : 0);
                w=h=sparks?2:3;color=sparks ? QColor("#ffc457") : QColor("#b6ab8f");
            }
            p.fillRect(x,y,w,h,color);
        }
    }
    if(!panel.isEmpty()) {
        const auto f=panel.split('|');
        const bool bag=f.value(0)=="inventory";
        auto labels=bag ? items.values() : f.mid(5);
        if(bag) labels.sort();
        p.fillRect(0,0,320,320,QColor(6,15,20,140));
        p.translate(f.value(2).toInt(),f.value(3).toInt());
        p.fillRect(0,0,264,218,QColor("#112834"));
        p.fillRect(0,0,264,3,QColor("#56d7bd"));
        p.setPen(QColor("#ffe3a2"));
        p.drawText(14,32,f.value(1));
        auto face=f.value(4);
        const QColor colors[]={Qt::transparent,QColor("#fff2c9"),QColor("#edb44e"),QColor("#59bba8")};
        for(int i=0;i<64 && i<face.size();++i)
            if(face[i]>'0' && face[i]<='3') p.fillRect(212+i%8*5,9+i/8*5,5,5,colors[face[i].digitValue()]);
        const int cols=bag?2:1,base=selected/(4*cols)*(4*cols);
        for(int i=base;i<qMin(int(labels.size()),base+4*cols);++i) {
            const int x=10+i%cols*122,y=56+(i-base)/cols*34;
            p.fillRect(x,y,244/cols-4,29,i==selected?QColor("#65d9c0"):QColor("#244252"));
            p.setPen(i==selected?QColor("#0c202a"):QColor(Qt::white));
            const auto text=bag ? labels[i].left(10)+" ×"+QString::number(state.quantity(items,labels[i])) : labels[i].section('=',0,0);
            p.drawText(x+6,y+19,text);
        }
        p.setPen(Qt::white);
        p.drawText(13,207,bag ? (labels.isEmpty()?"Empty · Enter to close":"Enter to close") : "Arrows to select · Enter to choose");
    }
    p.restore();
}
QString RoomTools::choose(int key,int items) {
    auto f=panel.split('|');
    const bool bag=f.value(0)=="inventory";
    const int count=qMax(1,bag?items:int(f.size())-5);
    int delta=0;
    if(key==Qt::Key_Up) delta=bag?-2:-1;
    if(key==Qt::Key_Down) delta=bag?2:1;
    if(key==Qt::Key_Left) delta=-1;
    if(key==Qt::Key_Right) delta=1;
    selected=(selected+count*2+delta)%count;
    if(key!=Qt::Key_Return && key!=Qt::Key_Enter && key!=Qt::Key_Space && key!=Qt::Key_E) return {};
    panel.clear();
    auto name=f.value(selected+5).section('=',1);
    return bag || name=="-" || name.isEmpty() ? QString() : "signal:"+name;
}
