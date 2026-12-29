#include "cutscene_timeline.hpp"
#include "document.hpp"
#include <QtMath>

namespace cutscene {
// Remap both the baked player data and the editable timeline. Do not
// substitute UUIDs in dialogue, audio, or references outside the copy.
QString remapTargets(const QString &text,const QMap<QUuid,QUuid> &ids) {
    auto data=read(text);
    auto mapped=[&](QString key) {
        const auto target=ids.constFind(QUuid(key));
        return target==ids.cend()?key:target->toString(QUuid::WithoutBraces);
    };
    auto frames=[&](QJsonArray rows) {
        for(int i=0;i<rows.size();++i) {
            auto row=rows[i].toArray();
            if(row.size()<7)continue;
            row[1]=mapped(row[1].toString());
            rows[i]=row;
        }
        return rows;
    };
    data["frames"]=frames(data["frames"].toArray());
    if(data.contains("sources")) {
        QMap<QString,QString> renamed;
        auto sources=data["sources"].toObject();
        for(const auto &key:sources.keys()) {
            auto source=sources[key].toObject();
            const auto poses=frames(source["frames"].toArray());
            if(poses==source["frames"].toArray())continue;
            // Editing a retargeted source must not overwrite the original.
            source["frames"]=poses;
            const auto id=QUuid::createUuidV5(QUuid(),key.toUtf8()+write(source).toUtf8()).toString(QUuid::WithoutBraces);
            renamed[key]=id;
            sources.remove(key);
            sources[id]=source;
        }
        data["sources"]=sources;
        auto clips=data["clips"].toArray();
        for(int i=0;i<clips.size();++i) {
            auto clip=clips[i].toObject();
            const auto key=clip["source"].toString();
            if(renamed.contains(key))clip["source"]=renamed[key];
            for(auto field:{"bind","target"})if(clip.contains(field))clip[field]=mapped(clip[field].toString());
            clips[i]=clip;
        }
        data["clips"]=clips;
        for(auto field:{"locked","muted"})if(data.contains(field)) {
            auto tracks=data[field].toArray();
            for(int i=0;i<tracks.size();++i)tracks[i]=mapped(tracks[i].toString());
            data[field]=tracks;
        }
    }
    return write(data);
}

using Row=QJsonArray;
using Data=QJsonObject;

static bool prop(const QString &id) {
    return !QUuid(id).isNull() && QUuid(id).toString(QUuid::WithoutBraces)==id;
}
QVector3D position(const Row &r) {
    return {float(r[2].toDouble()),float(r[4].toDouble()),float(r[3].toDouble())};
}
Row coordinates(QVector3D p) {return {p.x(),p.z(),p.y()};}
QVector3D handle(const Row &r,int side) {
    auto h=r[7].toArray().at(side).toArray();
    return {float(h[0].toDouble()),float(h[2].toDouble()),float(h[1].toDouble())};
}
Data Clip::json() const {
    Data d{{"source",source},{"start",start},{"length",length},{"in",in},{"out",out},{"loops",loops}};
    if(!bind.isEmpty()) d["bind"]=bind;
    if(!aim.isEmpty()) d["aim"]=aim;
    if(!target.isEmpty()) d["target"]=target;
    if(aim=="point" || relative || aim=="orbit") d["point"]=Row{point.x(),point.y()};
    if(relative) d["relative"]=true;
    return d;
}
int Clip::time(int local,int cycle) const {
    return start+qRound((cycle+(local-in)/double(out-in))*length/loops);
}
int Clip::localTime(int at) const {
    if(at>=end()) return out;
    double phase=qMax(0,at-start)*double(loops)/length;
    return in+qRound((phase-std::floor(phase))*(out-in));
}
QString Clip::track(QString original) const {return prop(original) && !bind.isEmpty()?bind:original;}
Row Timeline::frames(int i) const {
    return i<0 || i>=clips.size()?Row{}:sources.value(clips[i].source)["frames"].toArray();
}
QSet<QString> Timeline::tracks(int i) const {
    QSet<QString> result;
    for(auto r:frames(i)) result.insert(clips[i].track(r.toArray()[1].toString()));
    return result;
}
bool Timeline::fixed(int i) const {return i<0 || i>=clips.size() || tracks(i).intersects(locked);}
QString Timeline::add(QString name,int duration,Row rows) {
    auto id=QUuid::createUuid().toString(QUuid::WithoutBraces);
    sources[id]={{"name",name},{"duration",duration},{"frames",rows}};
    return id;
}
static bool vectorOf(Row r,int count) {
    if(r.size()!=count) return false;
    for(auto x:r) if(!x.isDouble() || std::abs(x.toDouble())>2000) return false;
    return true;
}
QString Timeline::load(const Data &d) {
    *this={};
    setRoom=d["setRoom"].toString();
    const int duration=d["duration"].toInt();
    if(duration<1 || duration>60000) return "Set a duration between 1 and 60000 ms.";
    if(!d.contains("clips") && !d.contains("sources")) {
        // Legacy keys are grouped without changing their order or timing.
        QMap<QString,Row> paths;
        for(auto entry:d["frames"].toArray()) {
            auto r=entry.toArray();
            auto k=r.at(1).toString();
            if(!cue(k)) {paths[k].append(r);continue;}
            int start=r.at(0).toInt();
            int len=qBound(1,duration-start,k=="message"?2500:500);
            r[0]=0;
            clips.append({add(r.at(2).toString().section('|',0,0),len,{QJsonValue(r)}),start,len,0,len});
        }
        for(auto it=paths.begin();it!=paths.end();++it) {
            int len=1;
            for(auto r:it.value()) len=qMax(len,r.toArray()[0].toInt());
            auto title=it.key()=="camera"?"Camera":it.key()=="player"?"Player":"Motion";
            clips.append({add(title,len,it.value()),0,len,0,len});
        }
        return {};
    }
    if(!d["sources"].isObject() || !d["clips"].isArray() || d["clips"].toArray().size()>96 ||
       d["sources"].toObject().size()>192) return "Supply a clip library and up to 96 placements.";
    for(auto key:{"locked","muted"}) {
        if(d.contains(key) && !d[key].isArray()) return "Expected a list of tracks.";
        for(auto v:d[key].toArray()) {
            if(v.toString().isEmpty()) return "Choose a track.";
            (QString(key)=="muted"?muted:locked).insert(v.toString());
        }
    }
    auto library=d["sources"].toObject();
    for(auto it=library.begin();it!=library.end();++it) {
        auto src=it.value().toObject();
        int len=src["duration"].toInt();
        auto rows=src["frames"].toArray();
        if(it.key().isEmpty() || it.key().size()>80 || src["name"].toString().trimmed().isEmpty() ||
           len<1 || len>60000 || rows.isEmpty() || rows.size()>96) return "Give each source a name, duration and 1–96 keys.";
        QMap<QString,QSet<int>> seen;
        for(auto entry:rows) {
            const auto r=entry.toArray();
            const auto k=r[1].toString();
            int t=r[0].toInt(-1);
            if(t<0 || t>len) return "Place every key inside its source.";
            if(cue(k)) {
                if(r.size()!=3 || !r[2].isString() || r[2].toString().startsWith("arg.")) return "Choose a literal cue.";
                auto issue=validateRules(Row{QJsonValue(Row{"start","always","",k,r[2]})},GameKind::Room);
                if(!issue.isEmpty())return issue;
                continue;
            }
            if((!prop(k) && k!="camera" && k!="player") || seen[k].contains(t) ||
               (r.size()!=7 && r.size()!=8)) return "Choose a motion track and distinct key times.";
            seen[k].insert(t);
            for(int j=2;j<=6;++j) if(!r[j].isDouble() || qAbs(r[j].toDouble())>3600)
                return "Fill in the motion coordinates.";
            if(r.size()==8 && (k!="camera" || r[7].toArray().size()!=2 ||
                !vectorOf(r[7].toArray()[0].toArray(),3) || !vectorOf(r[7].toArray()[1].toArray(),3)))
                return "Use incoming and outgoing camera handles [x,z,height].";
        }
        sources.insert(it.key(),src);
    }
    for(auto v:d["clips"].toArray()) {
        const auto a=v.toObject();
        Clip c;
        c.source=a["source"].toString();
        int len=sources.value(c.source)["duration"].toInt();
        c.start=a["start"].toInt(-1);
        c.in=a.value("in").toInt(a.contains("in")?-1:0);
        c.out=a.value("out").toInt(a.contains("out")?-1:len);
        c.loops=a.value("loops").toInt(a.contains("loops")?-1:1);
        if(!len || c.start<0 || c.start>duration || c.in<0 || c.out>len || c.in>=c.out || c.loops<1 || c.loops>32)
            return "Check the source, start time, trim range and loop count (1–32).";
        c.length=a.value("length").toInt(a.contains("length")?-1:(c.out-c.in)*c.loops);
        if(c.length<c.loops || c.length>60000) return "Give each repetition at least 1 ms.";
        c.bind=a["bind"].toString();c.aim=a["aim"].toString();c.target=a["target"].toString();
        c.relative=a["relative"].toBool();
        auto p=a["point"].toArray();
        c.point={p.at(0).toDouble(),p.at(1).toDouble()};
        if(!QStringList{"","point","object","follow","path","orbit"}.contains(c.aim) ||
            (a.contains("point") && !vectorOf(p,2)) || (a.contains("relative") && !a["relative"].isBool()) ||
            (a.contains("aim") && !a["aim"].isString()) || (a.contains("bind") && !prop(c.bind)) ||
            (a.contains("target") && !prop(c.target)) || ((c.aim=="object" || c.aim=="follow") && !prop(c.target)))
            return "Choose a camera mode, a valid target and an X/Z point.";
        clips.append(c);
        auto keys=tracks(clips.size()-1);
        if((!c.aim.isEmpty() || c.relative || !c.target.isEmpty()) && !keys.contains("camera"))
            return "Targeting needs a camera track.";
        if(!c.bind.isEmpty()) {
            QSet<QString> ids;
            for(auto f:frames(clips.size()-1)) if(prop(f.toArray()[1].toString())) ids.insert(f.toArray()[1].toString());
            if(ids.size()!=1) return "Rebind a single prop track.";
        }
        for(auto k:keys) if(!cue(k) && c.end()>duration) return "Extend the sequence or shorten the motion clip.";
    }
    return {};
}
Data Timeline::save(QString name,int duration) const {
    Data library;
    for(auto i=sources.begin();i!=sources.end();++i) library[i.key()]=i.value();
    Row uses;
    for(auto &c:clips) uses.append(c.json());
    Data d{{"name",name},{"duration",duration},{"sources",library},{"clips",uses}};
    if(!setRoom.isEmpty())d["setRoom"]=setRoom;
    if(!muted.isEmpty())d["muted"]=Row::fromStringList(muted.values());
    if(!locked.isEmpty())d["locked"]=Row::fromStringList(locked.values());
    return d;
}

using Path=QMap<int,Row>;
static Row sample(const Path &path,int t) {
    auto b=path.lowerBound(t);
    if(b==path.end())return path.last();
    if(b==path.begin() || b.key()==t)return b.value();
    auto a=std::prev(b);
    double u=double(t-a.key())/(b.key()-a.key()),v=1-u;
    Row row=*a;
    for(int j=2;j<=6;++j)row[j]=v*a->at(j).toDouble()+u*b->at(j).toDouble();
    if(a->size()==8 || b->size()==8) {
        auto p=position(*a),q=position(*b);
        auto h=a->size()==8?p+handle(*a,1):p+(q-p)/3;
        auto k=b->size()==8?q+handle(*b,0):q+(p-q)/3;
        auto xyz=coordinates(p*(v*v*v)+h*(3*v*v*u)+k*(3*v*u*u)+q*(u*u*u));
        for(int j=0;j<3;++j)row[j+2]=xyz.at(j);
    }
    return row;
}
static QPointF xz(const Row &r) {return {r[2].toDouble(),r[3].toDouble()};}

QString Timeline::insertKey(const Scene &scene,int at,int duration,QString track,int &clip,int &key) {
    if(at<0 || at>duration)return "Place the playhead inside the sequence.";
    if(locked.contains(track) || muted.contains(track))return "Unlock and unmute the track first.";
    auto contains=[&](int i){
        return i>=0 && i<clips.size() && clips[i].start<=at && at<=clips[i].end() && tracks(i).contains(track);
    };
    if(!contains(clip)) {
        clip=-1;
        for(int i=0;i<clips.size();++i)if(contains(i)) {
            clip=i;
            if(clips[i].start==at)break;
        }
    }
    if(clip<0) {
        if(track!="camera" || at==duration)return "Move the playhead onto a motion clip.";
        int end=qMin(duration,at+1500);
        for(int i=0;i<clips.size();++i)if(clips[i].start>at && tracks(i).contains(track))end=qMin(end,clips[i].start);
        auto eye=scene.tiles?QPointF(scene.tiles->start()):scene.spawn;
        Row pose{0,track,eye.x(),eye.y(),scene.tiles?0.:scene.eyeHeight,scene.tiles?0.:scene.heading,1};
        Data data;
        auto issue=bake(scene,data);
        if(!issue.isEmpty())return issue;
        Path path;
        for(auto entry:data["frames"].toArray()) {
            auto f=entry.toArray();
            if(f[1]==track)path[f[0].toInt()]=f;
        }
        if(!path.isEmpty()){pose=sample(path,at);pose[0]=0;}
        auto source=add("Camera",end-at,{QJsonValue(pose)});
        clip=clips.size();key=0;
        clips.append({source,at,end-at,0,end-at});
        return {};
    }
    const auto &c=clips[clip];
    for(int i=0;i<clips.size();++i)if(clips[i].source==c.source && fixed(i))return "Unlock the linked clip first.";
    auto rows=frames(clip);
    int local=c.localTime(at);
    Path path;
    QMap<int,int> indices;
    for(int i=0;i<rows.size();++i) {
        auto row=rows.at(i).toArray();
        if(row.size()<7 || c.track(row[1].toString())!=track)continue;
        int time=row[0].toInt();
        if(time==local){key=i;return {};}
        path[time]=row;indices[time]=i;
    }
    if(path.isEmpty())return "Choose a camera, player or prop track.";
    auto row=sample(path,local);
    row[0]=local;
    if(row.size()==8)row.removeLast();
    // Split a cubic at the playhead without straightening either side.
    auto b=path.lowerBound(local);
    if(b!=path.begin() && b!=path.end() && (b->size()==8 || std::prev(b)->size()==8)) {
        auto a=std::prev(b);
        float u=float(local-a.key())/(b.key()-a.key());
        auto mix=[u](QVector3D p,QVector3D q){return p+(q-p)*u;};
        auto p=position(*a),q=position(*b);
        auto h=a->size()==8?p+handle(*a,1):p+(q-p)/3;
        auto k=b->size()==8?q+handle(*b,0):q+(p-q)/3;
        auto l=mix(p,h),m=mix(h,k),r=mix(k,q),center=position(row);
        auto adjust=[&](auto it,int side,QVector3D offset) {
            Row f=*it;
            Row handles=f.size()==8?f.at(7).toArray():Row{coordinates({}),coordinates({})};
            handles[side]=coordinates(offset);
            if(f.size()==8)f.removeLast();
            f.append(handles);rows[indices[it.key()]]=f;
        };
        adjust(a,1,l-p);adjust(b,0,r-q);
        row.append(Row{coordinates(mix(l,m)-center),coordinates(mix(m,r)-center)});
    }
    key=rows.size();rows.append(row);
    sources[c.source]["frames"]=rows;
    return {};
}

QString Timeline::bake(const Scene &scene,Data &d) const {
    // Bake motion before camera targeting. Holds and cuts are explicit keys
    // because both players interpolate between every pair of adjacent poses.
    Row result;
    QMap<QString,Path> paths;
    QList<int> order;
    for(int i=0;i<clips.size();++i)order<<i;
    std::stable_sort(order.begin(),order.end(),[&](int a,int b){return clips[a].start<clips[b].start;});
    for(bool camera:{false,true}) for(int i:order) {
        auto &c=clips[i];
        QMap<QString,Path> local;
        for(auto entry:frames(i)) {
            auto r=entry.toArray();
            auto k=c.track(r.at(1).toString());
            if(muted.contains(k) || camera!=(k=="camera")) continue;
            int t=r.at(0).toInt();
            if(!cue(k)) {local[k][t]=r;continue;}
            if(t<c.in || t>c.out || (t==c.out && c.out<sources[c.source]["duration"].toInt()))continue;
            for(int n=0;n<c.loops;++n) {
                r[0]=c.time(t,n);result.append(r);
                if(result.size()>96)return "Too many cues. Reduce the number of loops.";
            }
        }
        for(auto it=local.begin();it!=local.end();++it) {
            const QString k=it.key();
            const auto &keys=it.value();
            auto &path=paths[k];
            const bool targeted=camera && (!c.aim.isEmpty() || c.relative);
            QPointF anchor=c.point;
            if(targeted && scene.tiles)return "Camera targeting requires a 3D scene.";
            if(camera && !c.target.isEmpty()) {
                int index=scene.objectIndex(QUuid(c.target));
                if(index<0)return "Choose an existing camera target.";
                anchor=scene.objects[index].position;
            }
            QSet<int> times{c.in,c.out};
            for(auto key=keys.begin();key!=keys.end();++key) {
                if(key.key()>c.in && key.key()<c.out)times.insert(key.key());
                auto next=std::next(key);
                if(next!=keys.end() && (key->size()==8 || next->size()==8)) {
                    for(int j=1;j<6;++j) {
                        int t=key.key()+qRound((next.key()-key.key())*j/6.);
                        if(t>c.in && t<c.out)times.insert(t);
                    }
                }
            }
            if(targeted)for(int j=1;j<12;++j)times.insert(c.in+qRound((c.out-c.in)*j/12.));
            auto sorted=times.values();
            std::sort(sorted.begin(),sorted.end());
            for(int n=0;n<c.loops;++n) {
                int first=c.time(c.in,n);
                if(!path.isEmpty()) {
                    if(path.lastKey()>first)return "Motion clips on the same track cannot overlap.";
                    int last=path.lastKey();
                    Row hold=path.take(last);
                    if(last<first)path[last]=hold;
                    if(first>0 && !path.contains(first-1))path[first-1]=hold;
                }
                int previous=-1;
                for(int t:sorted) {
                    int at=c.time(t,n);
                    if(at<=previous)return "Keys collide after retiming. Lengthen the clip.";
                    previous=at;
                    Row r=sample(keys,t);
                    if(r.size()==8)r.removeLast();
                    r[0]=at;r[1]=k;
                    if(targeted) {
                        QPointF focus=anchor;
                        if(paths.contains(c.target))focus+=xz(sample(paths[c.target],at));
                        auto p=xz(r);
                        if(c.relative)p+=focus;
                        else if(c.aim=="follow")p+=focus-anchor;
                        if(c.aim=="orbit") {
                            auto radius=xz(keys.first())-(c.relative?QPointF():anchor);
                            auto a=2*M_PI*t/double(sources[c.source]["duration"].toInt());
                            p=focus+QPointF(radius.x()*cos(a)-radius.y()*sin(a),radius.x()*sin(a)+radius.y()*cos(a));
                        }
                        r[2]=p.x();r[3]=p.y();
                        auto delta=c.aim=="path"?xz(sample(keys,t+1))-xz(sample(keys,t-1)):focus-p;
                        if(!c.aim.isEmpty() && !delta.isNull()) {
                            double yaw=qRadiansToDegrees(std::atan2(delta.y(),delta.x()));
                            if(t!=c.in)yaw+=360*std::round((path.last().at(5).toDouble()-yaw)/360);
                            r[5]=yaw;
                        }
                    }
                    if(path.isEmpty() && at>0)path[0]=r;
                    path[at]=r;
                    if(path.size()>32)return "More than 32 poses on one track. Shorten loops or simplify the path.";
                }
            }
        }
    }
    for(auto &path:paths)for(auto i=path.begin();i!=path.end();++i) {
        auto row=*i;row[0]=i.key();result.append(row);
    }
    d["frames"]=result;
    return {};
}

QString prepare(const Scene &scene,Data &sequence) {
    if(sequence.contains("clips") || sequence.contains("sources")) {
        Timeline timeline;
        auto error=timeline.load(sequence);
        if(!error.isEmpty())return error;
        error=timeline.bake(scene,sequence);
        if(!error.isEmpty())return error;
    }
    Row rules{QJsonValue(Row{"start","always","","cutscene",write(sequence)})};
    auto error=validateRules(rules,scene.tiles?GameKind::Tiles:GameKind::Room);
    return error.isEmpty()?scene.checkTargets(rules):error;
}

QString update(const Scene &scene,logic::Graph &graph,int index,Data d) {
    auto issue=prepare(scene,d);
    if(!issue.isEmpty())return issue;
    const auto sources=d.value("sources").toObject();
    const auto before=read(graph[index].value)["sources"].toObject();
    QMap<int,QString> changes{{index,write(d)}};
    for(int i=0;i<graph.size();++i) {
        if(i==index || graph[i].op!="cutscene")continue;
        if(!graph[index].sharedValue.isNull() && graph[index].sharedValue==graph[i].sharedValue) {
            auto shared=read(logic::linkedValue(graph[i],changes[index]));
            issue=prepare(scene,shared);
            if(!issue.isEmpty())return QString("Linked node %1: ").arg(i+1)+issue;
            changes[i]=write(shared);
            continue;
        }
        auto other=read(graph[i].value);
        auto library=other["sources"].toObject();
        bool changed=false;
        for(auto key:library.keys())if(sources.contains(key) && library[key]!=sources[key]) {
            if(before.contains(key) && before[key]!=library[key])return "Conflicting versions of a linked source. Make it unique first.";
            library[key]=sources[key];changed=true;
        }
        if(!changed)continue;
        other["sources"]=library;
        issue=prepare(scene,other);
        if(!issue.isEmpty())return other["name"].toString()+": "+issue;
        changes[i]=write(other);
    }
    for(auto i=changes.begin();i!=changes.end();++i)graph[i.key()].value=i.value();
    return {};
}
}
