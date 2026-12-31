#include "actors.hpp"
#include "scenery_plan.hpp"
#include "navigation.hpp"
#include <QLineF>
#include <QScopeGuard>
#include <cmath>

void ActorRoom::reindex() {
    indices.clear();instances.clear();
    for(int i=0;i<fixed;++i) {
        const auto id=level.objects.at(i).id;
        indices.insert(id,i);
        instances[prototypes.value(id,id)].append(id);
    }
}
bool ActorRoom::enqueue(const QString &event,QUuid id) {
    if(pending.size()>=pendingLimit) {
        pendingOverflow=true;
        return false;
    }
    pending.append({event,id});
    return true;
}
void ActorRoom::fire(const Watch &watch,QUuid id,const QString &key) {
    auto &l=latches[key];
    if(l.wait || (watch.spec.once && l.used))return;
    // Keep signal feedback bounded across ticks, as in _fire_prop.
    if(l.used && pending.size()>=64 && pending.contains({watch.event,id}))return;
    if(enqueue(watch.event,id)) {l.used=true;l.wait=watch.spec.cooldown;}
}
void ActorRoom::notify(const QString &kind,QUuid id,const QString &arg) {
    for(const auto &w:watches) {
        if(w.spec.kind!=kind || w.spec.arg!=arg)continue;
        if(!id.isNull()) {
            if(prototypes.value(id,id)==w.owner)fire(w,id,w.event+id.toString());
        } else for(auto target:instances.value(w.owner))
            if(!destroyed.contains(target))fire(w,target,w.event+target.toString());
    }
}
void ActorRoom::subscribe(const Scene &room,const Library &library) {
    triggers.clear();watches.clear();
    obstacles=navigation::obstacles(room,library);
    QSet<QString> seen;
    for(auto v:room.rules) {
        const auto row=v.toArray();
        const auto event=row[0].toString();
        if(event.startsWith("watch:") && !seen.contains(event)) {
            seen.insert(event);
            auto s=prop_trigger::Spec::read(event.mid(6));
            watches.append({event,s,QUuid(s.owner),QUuid(s.arg)});
        }
        if((event.startsWith("contact:") || event.startsWith("collision:")) && !seen.contains(event)){
            triggers<<event;seen.insert(event);
        }
        for(int i=3;i<row.size();i+=2)if(row[i]=="machine" && row[i+1].toString().contains(",touch,")){
            auto name="contact:"+row[i+1].toString().section('|',0,0);
            if(!seen.contains(name)){triggers<<name;seen.insert(name);}
        }
    }
    pending.removeIf([&](const auto &e){return !seen.contains(e.first);});
    auto stale=[&](const QString &k){return !seen.contains(k.section('{',0,0));};
    contacts.removeIf(stale);
    latches.removeIf([&](auto it){return stale(it.key());});
}
bool ActorRoom::start(const Scene &room,const Library &library) {
    const SceneryPlan plan(room);
    radius=plan.radius;
    subscribe(room,library);
    bool dynamic=!watches.isEmpty();
    for(auto v:room.rules) {
        const auto row=v.toArray();
        for(int i=3;i<row.size();i+=2) {
            const auto op=row[i].toString(),arg=row[i+1].toString();
            if (op=="budget") {fps=arg.section(',',0,0).toInt();minKB=arg.section(',',1).toInt();}
            if(op=="attach")children.insert(QUuid(arg.section('|',1)),QUuid(arg.section('|',0,0)));
            dynamic|=actorAction(op) || op=="cutscene";
        }
    }
    if (!dynamic && !radius && !fps && triggers.isEmpty()) return false;
    level=room;
    authored=room.objects;
    if (radius) {
        level.objects.clear();
        for (const auto &obj:room.objects) {
            const auto asset=library.constFind(obj.asset);
            if (asset!=library.end() && plan.pages(obj,*asset)) scenery<<obj;
            else level.objects<<obj;
        }
    }
    fixed=level.objects.size();
    reindex();
    return true;
}

// Undo and Redo replace the document. Repartition by identity, keeping runtime
// motion and instances that weren't the subject of the edit.
void ActorRoom::rebuildObjects(const Scene &room,const Library &library,QPointF eye) {
    const SceneryPlan plan(room);
    radius=plan.radius;
    QHash<QUuid,int> previous,live;
    for (int i=0;i<authored.size();++i) previous.insert(authored.at(i).id,i);
    for (int i=0;i<fixed;++i) live.insert(level.objects.at(i).id,i);
    QVector<Object> resident;
    scenery.clear();
    for (const auto &obj:room.objects) {
        const auto asset=library.constFind(obj.asset);
        if (asset!=library.end() && plan.pages(obj,*asset)) {
            scenery<<obj;
            continue;
        }
        resident<<obj;
        const int from=previous.value(obj.id,-1),slot=live.value(obj.id,-1);
        if (from<0 || slot<0) continue;
        const auto &old=authored.at(from), &current=level.objects.at(slot);
        auto &next=resident.last();
        if (old.position==obj.position) next.position=current.position;
        if (old.angle==obj.angle) next.angle=current.angle;
        if (old.height==obj.height) next.height=current.height;
        if (old.scale==obj.scale) next.scale=current.scale;
    }
    for (int i=0;i<fixed;++i)
        if (prototypes.contains(level.objects.at(i).id)) resident<<level.objects.at(i);
    authored=room.objects;
    level.objects=std::move(resident);
    fixed=level.objects.size();
    reindex();
    obstacles=navigation::obstacles(room,library);
    stream(eye,true);
}

bool ActorRoom::updateObjects(const Scene &room,const QSet<int> &indices,QPointF eye) {
    bool pagesChanged=false;
    for (int index:indices) {
        const auto &obj=room.objects.at(index);
        for (auto &page:scenery)
            if (page.id==obj.id) { page=obj; pagesChanged=true; break; }
        const int slot=level.objectIndex(obj.id);
        if (slot>=0) level.objects[slot]=obj;
    }
    authored=room.objects;
    return pagesChanged && stream(eye,true);
}

bool ActorRoom::stream(QPointF eye,bool force) {
    if (!radius || (!force && QLineF(last,eye).length()<.5)) return false;
    last=eye;
    QVector<Object> near;
    for (const auto &obj:scenery)
        if (QLineF(obj.position,eye).length()<=SceneryPlan::reach(obj,radius)) near<<obj;
    bool same=level.objects.size()==fixed+near.size();
    for (int i=0;same && i<near.size();++i) same=near[i].id==level.objects[fixed+i].id;
    if (same) return false;
    level.objects.resize(fixed);
    level.objects+=near;
    return true;
}

void ActorRoom::inherit(const Object &before) {
    const auto &after=level.objects.at(indexOf(before.id));
    const auto turn=after.angle-before.angle,a=qDegreesToRadians(turn);
    for(const auto &id:children.values(before.id)) {
        const int index=indexOf(id);
        if(index<0 || destroyed.contains(id)) continue;
        auto &child=level.objects[index];
        auto d=child.position-before.position;
        child.position=after.position+QPointF(d.x()*cos(a)-d.y()*sin(a),d.x()*sin(a)+d.y()*cos(a));
        child.height+=after.height-before.height;
        child.angle+=turn;
        changed.insert(id);renderDirty.insert(id);
    }
}

bool ActorRoom::command(const QString &action,const QString &arg,PlayState &state) {
    const QUuid id(arg.section('|',0,0));
    const auto index=indexOf(id);
    if (index<0) return false;
    auto &obj=level.objects[index];
    if(action=="attach") {
        const QUuid parent(arg.section('|',1));
        if(!children.contains(parent,id)) children.insert(parent,id);
        return false;
    }
    auto cancelTimers=[&](QUuid owner) {
        const auto prefix=PlayState::timerKey({},owner);
        state.timers.removeIf([&](auto it){return it.key().startsWith(prefix);});
    };
    const auto args=arg.section('|',1).split(',');
    const QPointF delta(args.value(0).toDouble(),args.value(1).toDouble());
    if (action=="duplicate" || action=="spawn") {
        const auto source=prototypes.value(id,id);
        QUuid retired;
        Object copy=obj;
        copy.id=QUuid::createUuid();
        copy.position=action=="spawn" ? delta : obj.position+delta;
        if (!copy.event.trigger.isEmpty()) copy.event.id=copy.id.toString();
        int slot=-1;
        for (auto old:prototypes.keys()) if (destroyed.contains(old)) {
            retired=old;
            slot=level.objectIndex(old);
            cancelTimers(old);
            pending.removeIf([&](const auto &e){return e.second==old;});
            contacts.removeIf([&](const auto &key){return key.contains(old.toString());});
            latches.removeIf([&](auto it){return it.key().contains(old.toString());});
            destroyed.remove(old);prototypes.remove(old);changed.remove(old);renderDirty.remove(old);
            const auto prefix=PlayState::timerKey({},old);
            state.counters.removeIf([&](auto it){return it.key().startsWith(prefix);});
            state.hidden.remove(old);state.disabled.remove(old);state.solidity.remove(old);
            break;
        }
        if (slot<0 && prototypes.size()>=32) {state.record("Instance limit reached");return false;}
        prototypes[copy.id]=source;
        changed.insert(copy.id);
        if(state.room.boxes.contains(id)) state.room.boxes[copy.id]=state.room.boxes[id];
        if(state.room.machines.contains(id)) {
            auto graph=state.room.machines[id].graph;
            state.room.machines[copy.id]={graph,graph.section(';',0,0),0};
        }
        // Destroy followed by Duplicate can recycle the source itself.
        if(!retired.isNull()) {
            state.room.machines.remove(retired);
            state.room.boxes.remove(retired);
        }
        if (motion.contains(id)) {
            auto m=motion[id];
            m.end+=copy.position-m.home;
            m.home=copy.position;
            motion[copy.id]=m;
        }
        if (slot<0) level.objects.insert(fixed++,copy);
        else level.objects[slot]=copy;
        reindex();notify("spawn",copy.id);
        return true;
    }
    if (destroyed.contains(id)) return false;
    const auto before=children.contains(id)?std::optional<Object>(obj):std::nullopt;
    auto sync=qScopeGuard([&]{if(before) inherit(*before);});
    changed.insert(id);
    if(action=="move" || action=="rotate")renderDirty.insert(id);
    if (action=="destroy") {
        cancelTimers(id);
        destroyed.insert(id);notify("destroy",id);
        state.hidden.insert(id); state.disabled.insert(id); state.solidity[id]=false;
        motion.remove(id);
    } else if (action=="move") {obj.position+=delta;notify("moved",id);}
    else if (action=="rotate") obj.angle=std::remainder(obj.angle+delta.x(),360.);
    else if (action=="idle") motion.remove(id);
    else if(action=="timeline" || action=="guard") {
        Motion m;
        m.mode=action;m.home=obj.position;m.height=obj.height;m.yaw=obj.angle;m.scale=obj.scale;
        m.track=arg.section('|',1);
        if(action=="timeline")m.path=KeyPose::decode(m.track);
        if(action=="guard") {
            m.radius=args[0].toDouble();m.speed=args[3].toDouble();
            for(auto point:m.track.split(';').mid(1))
                m.route<<QPointF(point.section(',',0,0).toDouble(),point.section(',',1).toDouble());
        }
        motion[id]=m;
    }
    else if(action=="route") {
        auto parts=arg.section('|',1).split(';');
        Motion m;
        m.mode=action;m.speed=parts.takeFirst().toDouble();
        for(auto point:parts) m.route<<QPointF(point.section(',',0,0).toDouble(),point.section(',',1).toDouble());
        motion[id]=m;
    }
    else motion[id]={action,obj.position,obj.position+delta,delta.x(),args.last().toDouble()};
    return false;
}

void ActorRoom::advance(double dt,QPointF player) {
    for (auto it=motion.begin();it!=motion.end();++it) {
        const int i=indexOf(it.key());
        if (i<0) continue;
        auto &obj=level.objects[i];
        const auto pos=obj.position;
        const auto before=children.contains(obj.id)?std::optional<Object>(obj):std::nullopt;
        auto sync=qScopeGuard([&]{
            if(obj.position!=pos || it->mode=="timeline") {
                renderDirty.insert(obj.id);
                if(before)inherit(*before);
            }
        });
        auto &m=it.value();
        QPointF goal=player;
        const double distance=QLineF(obj.position,player).length();
        if(m.mode=="timeline") {
            if(m.finished()) continue;
            const int next=qMin(60000,int(m.phase)+qRound(dt*1000));
            auto key=KeyPose::sample(m.path,int(m.phase),next,cues);
            m.phase=next;
            if(m.finished())notify("animated",it.key());
            obj.position=m.home+key.point;
            obj.angle=m.yaw+key.yaw;
            obj.height=m.height+key.height;
            for(int j=0;j<3;++j) obj.scale[j]=m.scale[j]*key.scale;
            continue;
        }
        auto waypoint=[&] {
            goal=m.route[m.waypoint];
            if(QLineF(obj.position,goal).length()<.001) {
                notify("waypoint",it.key());
                m.waypoint=(m.waypoint+1)%m.route.size();
                goal=m.route[m.waypoint];m.retry=0;
            }
        };
        auto followLeg=[&] {
            m.retry-=dt;
            if(m.retry<=0 || QLineF(obj.position,m.leg).length()<.001) {
                m.leg=navigation::next(obj.position,goal,obstacles);
                m.retry=.5;
            }
            goal=m.leg;
        };
        if(m.mode=="guard") {
            const auto fields=m.track.section(';',0,0).split(',');
            if(fields.size()<6) continue;
            const auto yaw=qDegreesToRadians(fields[2].toDouble());
            const bool seen=distance<=m.radius &&
                QPointF::dotProduct(player-obj.position,{cos(yaw),sin(yaw)})>=distance*cos(qDegreesToRadians(fields[1].toDouble()/2))-1e-7 &&
                navigation::clear(obj.position,player,obstacles);
            if(seen!=m.returning) {cues<<fields[seen?4:5];m.returning=seen;m.retry=0;}
            bool expires=false;
            if(seen) {
                m.end=player;
                m.phase=fields.value(6).toDouble();
                if(distance<=.45) continue;
            } else if(m.phase>0) {
                goal=m.end;
                m.phase=qMax(0.,m.phase-dt);
                expires=m.phase==0;
            } else if(!m.route.isEmpty()) waypoint();
            else goal=m.home;
            if(QLineF(obj.position,goal).length()<.001) continue;
            followLeg();
            if(expires) m.retry=0;
        } else if(m.mode=="route" || m.mode=="navigate") {
            if(m.mode=="route") {
                if(m.route.isEmpty()) continue;
                waypoint();
            } else if(distance<.45) continue;
            followLeg();
        } else if (m.mode=="patrol") {
            goal=m.returning ? m.home : m.end;
            if (QLineF(obj.position,goal).length()<=dt*m.speed) {m.returning=!m.returning;notify("moved",it.key());}
        } else if (m.mode=="wander") {
            m.phase+=dt*m.speed/m.radius;
            goal=m.home+QPointF(std::sin(m.phase),std::sin(m.phase*1.73))*(.7*m.radius);
        } else if (m.mode=="flee") {
            if (distance>=m.radius) continue;
            goal=obj.position+(distance<.001 ? QPointF(1,0) : obj.position-player);
        } else if ((m.mode=="chase" && distance>m.radius) || distance<=(m.mode=="follow"?1.:.3)) continue;
        const double d=QLineF(obj.position,goal).length();
        if (d>.0001) obj.position+=(goal-obj.position)*std::min(1.,dt*m.speed/d);
    }
}

QJsonObject ActorRoom::save() const {
    QJsonArray rows;
    for (const auto &o:level.objects) if (changed.contains(o.id)) {
        const auto m=motion.value(o.id);
        QJsonArray path;
        for(auto p:m.route) path.append(QJsonArray{p.x(),p.y()});
        rows.append(QJsonArray{o.id.toString(),prototypes.value(o.id).toString(),o.position.x(),o.position.y(),
            o.angle,destroyed.contains(o.id),m.mode,m.home.x(),m.home.y(),m.end.x(),m.end.y(),m.radius,m.speed,m.phase,m.returning,path,m.waypoint,
            m.track,m.height,m.yaw,m.scale[0],m.scale[1],m.scale[2],o.height,o.scale[0],o.scale[1],o.scale[2]});
    }
    QJsonArray edges,queue;
    for(auto i=latches.begin();i!=latches.end();++i)
        edges.append(QJsonArray{i.key(),i->inside,i->used,i->elapsed,i->wait});
    for(const auto &e:pending)queue.append(QJsonArray{e.first,e.second.toString()});
    return {{"actors",rows},{"contacts",QJsonArray::fromStringList(contacts.values())},{"edges",edges},{"pending",queue}};
}
bool ActorRoom::restore(const QJsonObject &data) {
    for (auto v:data["actors"].toArray()) {
        const auto r=v.toArray();
        if (r.size()!=15 && r.size()!=17 && r.size()!=27) return false;
        const QUuid id(r[0].toString()),proto(r[1].toString());
        int i=level.objectIndex(proto.isNull()?id:proto);
        if (i<0 || id.isNull()) return false;
        if (!proto.isNull()) {
            if (prototypes.size()>=32 || level.objectIndex(id)>=0) return false;
            Object copy=level.objects[i];
            copy.id=id;
            if (!copy.event.trigger.isEmpty()) copy.event.id=id.toString();
            i=fixed++;level.objects.insert(i,copy);prototypes[id]=proto;
        }
        auto &o=level.objects[i];
        changed.insert(id);
        o.position={r[2].toDouble(),r[3].toDouble()};o.angle=r[4].toDouble();
        if (r[5].toBool()) destroyed.insert(id);
        else if (!r[6].toString().isEmpty()) motion[id]={r[6].toString(),{r[7].toDouble(),r[8].toDouble()},
            {r[9].toDouble(),r[10].toDouble()},r[11].toDouble(),r[12].toDouble(),r[13].toDouble(),r[14].toBool()};
        if(r.size()==27) {
            o.height=r[23].toDouble();o.scale={r[24].toDouble(),r[25].toDouble(),r[26].toDouble()};
            if(motion.contains(id)) {
                auto &m=motion[id];
                m.track=r[17].toString();
                if(m.mode=="timeline")m.path=KeyPose::decode(m.track);
                m.height=r[18].toDouble();m.yaw=r[19].toDouble();
                m.scale={r[20].toDouble(),r[21].toDouble(),r[22].toDouble()};
            }
        }
        if(r.size()>=17 && (r[6]=="route" || (r[6]=="guard" && !r[15].toArray().isEmpty())) && !destroyed.contains(id)) {
            auto &m=motion[id];
            for(auto p:r[15].toArray()) m.route<<QPointF(p.toArray().at(0).toDouble(),p.toArray().at(1).toDouble());
            m.waypoint=r[16].toInt();
            if(m.waypoint<0 || m.waypoint>=m.route.size()) return false;
        }
    }
    reindex();
    for(auto v:data["edges"].toArray()) {
        auto r=v.toArray();
        if(r.size()!=5)return false;
        latches.insert(r[0].toString(),Latch{r[1].toBool(),r[2].toBool(),r[3].toInt(),r[4].toInt()});
    }
    for(auto v:data["pending"].toArray()) {
        auto r=v.toArray();
        if(r.size()!=2)return false;
        if(!enqueue(r[0].toString(),QUuid(r[1].toString())))break;
    }
    for (auto value:data["contacts"].toArray()) contacts.insert(value.toString());
    return true;
}
