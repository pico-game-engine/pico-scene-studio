#pragma once
#include "cutscene.hpp"
#include <QSet>
#include <QStringList>

// Keep the Rule Explorer, saved groups and prefabs on the same callback names.
template<typename F>
inline QString mapRuleSignals(const QString &op,QString value,F map) {
    if(op=="emit")return map(value);
    if(op=="cutscene") {
        auto data=cutscene::read(value);
        const auto done=data["name"].toString()+"Done";
        const auto alias=map(done);
        if(alias==done)return value;
        data["name"]=alias.chopped(4);
        return cutscene::write(data);
    }
    if(op=="panel") {
        auto parts=value.split('|');
        for(int i=5;i<parts.size();++i) {
            const auto key=parts[i].section('=',1);
            if(key!="-")parts[i]=parts[i].section('=',0,0)+"="+map(key);
        }
        return parts.join('|');
    }
    if(op=="strike" || op=="lob") {
        auto parts=value.split(',');
        for(int i=op=="strike"?3:7;i<parts.size();++i)
            if(parts[i]!="-")parts[i]=map(parts[i]);
        return parts.join(',');
    }
    if(op!="timeline" && op!="cameraPath" && op!="guard") return value;
    auto keys=value.section('|',-1).split(';');
    for(auto &key:keys) {
        auto parts=key.split(',');
        for(int i=op=="guard"?4:6;i<parts.size() && (op!="guard" || i<6);++i)
            if(parts[i]!="-") parts[i]=map(parts[i]);
        key=parts.join(',');
    }
    return (op=="cameraPath" ? QString() : value.section('|',0,0)+"|")+keys.join(';');
}

// Both the scene explorer and prefab extraction follow these callbacks.
inline void collectRuleCallbacks(const QString &op,const QString &arg,QSet<QString> &callbacks) {
    mapRuleSignals(op,arg,[&](QString cue){callbacks.insert("signal:"+cue);return cue;});
    if(op=="invoke") callbacks.insert("function:"+arg.section('|',1));
    if(op=="call") callbacks.insert("function:"+arg.section('|',0,0));
    if(op=="machine")
        for(auto edge:arg.section('|',1).split(';').mid(1)) {
            const auto fn=edge.section(',',3,3);
            if(fn!="-")callbacks.insert("function:"+fn);
        }
    if (op=="after" || op=="every") callbacks.insert("timer:"+arg.section('=',0,0));
    if (op=="ask") callbacks.insert("choice:"+arg.section('|',0,0));
}

inline QString callbackKey(const QString &trigger) {
    return trigger.section('|',0,0).section('=',0,0);
}
