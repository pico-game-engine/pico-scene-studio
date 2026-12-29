#pragma once
#include <QJsonObject>
#include <QJsonArray>
#include <QUuid>
#include <QStringList>

// The graph stores one canonical operand per subscription. The exporter
// replaces only the two typed references with room-local indices.
namespace prop_trigger {
enum Field { Range=1, Duration=2, Partner=4, Name=8, Cone=16 };
struct Definition { QString key,label,group; int fields=0; };
inline const QList<Definition> &catalog() {
    static const QList<Definition> entries{
        {"enter","Player enters range","Proximity",Range},
        {"leave","Player leaves range","Proximity",Range},
        {"near","While in range","Proximity",Range|Duration},
        {"hold","Hold to interact","Interaction",Range|Duration},
        {"release","Interaction released","Interaction",Range},
        {"contact","Player contact begins","Contact"},
        {"exit","Player contact ends","Contact"},
        {"stay","While touching","Contact",Duration},
        {"collision","Collision with object","Contact",Partner},
        {"separate","Collision ends","Contact",Partner},
        {"start","Scene starts","Lifecycle"},
        {"revisit","Room revisited","Lifecycle"},
        {"spawn","Object spawned","Lifecycle"},
        {"destroy","Object destroyed","Lifecycle"},
        {"damage","Object damaged","Combat"},
        {"defeat","Object defeated","Combat"},
        {"signal","Signal received","Signals and timers",Name},
        {"timer","Timer expires","Signals and timers",Name},
        {"stateIn","State entered","State changes",Name},
        {"stateOut","State exited","State changes",Name},
        {"look","Player looking at object","Detection",Range|Cone},
        {"seen","Player detected","Detection",Range|Cone},
        {"lost","Player lost","Detection",Range|Cone},
        {"moved","Movement completed","Movement"},
        {"waypoint","Waypoint reached","Movement"},
        {"animated","Animation completed","Movement"}
    };
    return entries;
}
inline Definition definition(const QString &key) {
    for(const auto &item:catalog())if(item.key==key)return item;
    return {};
}
struct Spec {
    QString owner,kind,arg;
    int cm=0,ms=0,cooldown=0,once=0,angle=0;
    QString value() const {
        return QStringList{owner,kind,arg,QString::number(cm),QString::number(ms),
            QString::number(cooldown),QString::number(once),QString::number(angle)}.join('|');
    }
    static Spec read(const QString &value) {
        const auto f=value.split('|');
        return {f.value(0),f.value(1),f.value(2),f.value(3).toInt(),f.value(4).toInt(),
                f.value(5).toInt(),f.value(6).toInt(),f.value(7).toInt()};
    }
    QString label() const {
        auto d=definition(kind);
        auto s=d.label;
        if(d.fields&Name)s+=" · "+arg;
        if(cm)s+=" · "+QString::number(cm*.01)+" m";
        if(ms)s+=" · "+QString::number(ms)+" ms";
        if(angle)s+=" · "+QString::number(angle)+"°";
        if(cooldown)s+=" · cooldown "+QString::number(cooldown)+" ms";
        if(once)s+=" · once";
        return s;
    }
    QJsonObject json() const {
        QJsonObject o{{"kind",kind},{"objectId",owner},{"once",bool(once)},{"cooldownMs",cooldown}};
        if(cm)o["distanceCm"]=cm;
        if(ms)o["durationMs"]=ms;
        if(angle)o["angle"]=angle;
        if(!arg.isEmpty())o[definition(kind).fields&Partner?"partnerId":"name"]=arg;
        return o;
    }
};
inline Spec defaults(const QString &owner,const Definition &d) {
    return {owner,d.key,{},d.fields&Range?(d.key=="hold"||d.key=="release"?140:300):0,
        d.fields&Duration?500:0,0,0,d.fields&Cone?(d.key=="look"?20:90):0};
}
inline QString create(const QString &owner,const QJsonObject &o,Spec &s) {
    const auto d=definition(o["kind"].toString());
    if(d.key.isEmpty())return "Choose an object trigger.";
    s=defaults(owner,d);
    s.arg=o[d.fields&Partner?"partnerId":"name"].toString();
    s.cm=o.value("distanceCm").toInt(s.cm);
    s.ms=o.value("durationMs").toInt(s.ms);
    s.angle=o.value("angle").toInt(s.angle);
    s.cooldown=o.value("cooldownMs").toInt();
    s.once=o["once"].toBool();
    const auto canonical=s.json();
    for(auto i=o.begin();i!=o.end();++i)
        if(!canonical.contains(i.key()) || canonical[i.key()]!=i.value())return "Invalid trigger field · "+i.key();
    return {};
}
}
