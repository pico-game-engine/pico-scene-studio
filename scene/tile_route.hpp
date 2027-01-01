#pragma once
#include "input_map.hpp"
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRandomGenerator>

// A route is a local Play Inspector document. All times are simulation time.
// Keep the reference immutable during Replay and during a second, live take.
class TileRoute {
public:
    static constexpr int stepMs=20, maxFrames=1500, maxEvents=32, maxBytes=4*1024*1024;
    QString mode, result;
    QJsonObject header, difference;
    QJsonArray frames, pending;
    int cursor=0;
    bool active() const { return !mode.isEmpty(); }
    bool replaying() const { return mode=="replay"; }

    QJsonObject status() const {
        return {{"mode",active()?mode:"idle"},{"result",result},{"stepMs",stepMs},
                {"elapsedMs",cursor*stepMs},{"durationMs",frames.size()*stepMs},
                {"scene",header["scene"]},{"revision",header["revision"]},{"difference",difference}};
    }
    QJsonObject document() const {
        auto doc=header;
        doc["frames"]=frames;
        return doc;
    }
    static bool validState(const QJsonValue &state) {
        for(auto field:{"position","camera"}) {
            const auto pair=state[field].toArray();
            if(pair.size()!=2 || !pair.first().isDouble() || !pair.last().isDouble())return false;
        }
        return state["grounded"].isBool() && state["hp"].isDouble() && state["score"].isDouble() &&
               state["counters"].isObject() && state["timers"].isObject() &&
               state["actions"].isArray() && state["outcome"].isString();
    }
    QString load(const QByteArray &bytes,const QString &scene,const QString &fingerprint) {
        const auto doc=QJsonDocument::fromJson(bytes).object();
        const auto samples=doc["frames"].toArray();
        const int seed=doc["seed"].toInt(-1);
        if(doc["format"]!="studio-tile-route-1" || doc["stepMs"]!=stepMs || seed<0 || seed>65535 ||
           !validState(doc["initial"]) || doc["revision"].toInt(-1)<0 || samples.isEmpty() || samples.size()>maxFrames)
            return "Invalid tile route or unsupported version.";
        if(doc["scene"]!=scene || doc["fingerprint"]!=fingerprint)
            return "Load a route for this scene, board and input map.";
        for(const QJsonValue sample:samples) {
            const auto events=sample["input"].toArray();
            if(!sample["input"].isArray() || events.size()>maxEvents || !validState(sample["state"]))
                return "Invalid route sample.";
            for(const QJsonValue event:events)
                if(!event["down"].isBool() || !game_input::keys(true).contains(event["key"].toString()))
                    return "Invalid route key.";
        }
        *this={};
        header=doc;
        header.remove("frames");
        frames=samples;
        result="Loaded";
        return {};
    }
    void start(QString operation,const QString &scene,const QString &fingerprint,int revision) {
        mode=operation;
        result.clear();
        pending={};
        cursor=0;
        difference={};
        if(mode=="record") {
            frames={};
            header={{"format","studio-tile-route-1"},{"stepMs",stepMs},{"scene",scene},
                    {"fingerprint",fingerprint},{"revision",revision},
                    {"seed",QRandomGenerator::global()->bounded(65536)}};
        }
    }
    void stop(QString reason={}) {
        if(!active())return;
        if(reason.isEmpty()) reason=mode=="record"?"Recorded":"Stopped";
        result=reason;
        mode.clear();
        pending={};
    }
    void compare(const QString &field,const QJsonValue &expected,const QJsonValue &actual,int ms) {
        if(expected==actual || !difference.isEmpty())return;
        difference={{"timeMs",ms},{"field",field},{"expected",expected},{"actual",actual}};
    }
    void checkState(const QJsonObject &expected,const QJsonObject &actual,int ms) {
        for(auto it=actual.begin();it!=actual.end();++it)compare(it.key(),expected[it.key()],it.value(),ms);
    }
    void initial(const QJsonObject &state) {
        if(mode=="record")header["initial"]=state;
        else checkState(header["initial"].toObject(),state,0);
    }
    QJsonArray nextInput() {
        if(replaying())return frames.at(cursor)["input"].toArray();
        auto events=pending;
        pending={};
        return events;
    }
    // Return true when this run has reached its terminal sample.
    bool sample(const QJsonArray &events,const QJsonObject &state) {
        if(mode=="record") {
            frames.append(QJsonObject{{"input",events},{"state",state}});
            return ++cursor==maxFrames;
        }
        const auto expected=frames.at(cursor);
        compare("input",expected["input"],events,cursor*stepMs);
        checkState(expected["state"].toObject(),state,(cursor+1)*stepMs);
        return ++cursor==frames.size();
    }
};
