#pragma once
#include "cutscene.hpp"
#include <QSet>
#include <QHash>
#include <QJsonArray>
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
    if (op=="after" || op=="every" || op=="cooldown") callbacks.insert("timer:"+arg.section('=',0,0));
    if (op=="ask") callbacks.insert("choice:"+arg.section('|',0,0));
}

inline QString callbackKey(const QString &trigger) {
    return trigger.section('|',0,0).section('=',0,0);
}

// A Watch is addressed by its subscription, not by the owning prop UUID.
inline QString listenerKey(const QString &trigger) {
    if(trigger.startsWith("watch:")) {
        const auto kind=trigger.section('|',1,1);
        if(kind=="signal" || kind=="timer")return kind+":"+trigger.section('|',2,2);
    }
    return callbackKey(trigger);
}
inline bool timerOperand(const QString &op) {
    return op=="timer" || op=="running" || op=="after" || op=="every" || op=="cancel" || op=="cooldown";
}
// Aliases are keyed by both the callback kind and the name. A signal, a
// timer and a function may share a spelling without sharing a definition.
using CallbackAliases=QHash<QString,QString>;
inline QString remapCallback(const QString &op,const QString &value,const CallbackAliases &aliases) {
    auto alias=[&](const QString &type,const QString &key){return aliases.value(type+":"+key,key);};
    auto prefix=[&](const QString &type,QChar separator) {
        const auto key=value.section(separator,0,0);
        return alias(type,key)+value.mid(key.size());
    };
    if(timerOperand(op))return prefix("timer",'=');
    if(op=="signal")return alias("signal",value);
    if(op=="choice" || op=="ask")return prefix("choice",op=="ask"?'|':'=');
    if(op=="function" || op=="call")return prefix("function",'|');
    if(op=="invoke")return value.section('|',0,0)+"|"+alias("function",value.section('|',1));
    if(op=="machine") {
        auto parts=value.split(';');
        for(int i=1;i<parts.size();++i) {
            auto fields=parts[i].split(',');
            if(fields.size()==5)fields[3]=alias("function",fields[3]);
            parts[i]=fields.join(',');
        }
        return parts.join(';');
    }
    if(op=="watch") {
        auto fields=value.split('|');
        if(fields.size()>=3 && (fields[1]=="timer" || fields[1]=="signal"))
            fields[2]=alias(fields[1],fields[2]);
        return fields.join('|');
    }
    return mapRuleSignals(op,value,[&](const QString &key){return alias("signal",key);});
}

template<class F>
void forEachTest(const QJsonArray &row,F visit) {
    if(row[1]=="chain") {
        for(auto v:row[2].toArray()) {
            const auto part=v.toArray();
            visit(part[1].toString(),part[2].toString(),part[0].toString().endsWith("NOT"));
        }
    } else visit(row[1].toString(),row[2].toString(),false);
}
inline void collectRowCallbacks(const QJsonArray &row,QSet<QString> &refs) {
    forEachTest(row,[&](const QString &op,const QString &value,bool inverted){
        if(!inverted && op=="cooldown") collectRuleCallbacks(op,value,refs);
    });
    for(int i=3;i+1<row.size();i+=2)collectRuleCallbacks(row[i].toString(),row[i+1].toString(),refs);
}
