#pragma once
#include "cutscene.hpp"
#include "document.hpp"
#include "gameplay.hpp"

// Authored events and rule targets must keep a live entity even far from the player.
struct SceneryPlan {
    int radius = 0;
    QSet<QUuid> pinned;

    explicit SceneryPlan(const Scene &room) {
        for (const auto &value : room.rules) {
            const auto row = value.toArray();
            const auto event = row[0].toString();
            if (event.startsWith("contact:") || event.startsWith("collision:"))
                for (const auto &id : event.section(':',1).split('|')) pinned.insert(QUuid(id));
            for (int i=3; i<row.size(); i+=2) {
                const auto op=row[i].toString(), arg=row[i+1].toString();
                if(op=="cutscene") for(auto key:cutscene::Plan(arg).tracks.keys())
                    if(key!="camera") pinned.insert(QUuid(key));
                if (op=="stream") radius=arg.toInt();
                if (objectAction(op)) pinned.insert(QUuid(arg.section('|',0,0)));
                if (op=="attach") pinned.insert(QUuid(arg.section('|',1)));
            }
        }
        if (radius)
            for (const auto &obj : room.objects) pinned.insert(obj.event.openTarget);
    }

    bool pages(const Object &obj, const Asset &asset) const {
        return radius && !obj.terrain && obj.event.trigger.isEmpty() && !pinned.contains(obj.id)
            && (asset.picoCalcMesh() || asset.cityRoad(obj));
    }
    static int reach(const Object &obj, int radius) {
        // A road spans 84 units, plus shoulders at the intersection.
        return radius + (obj.placement && obj.placement->kind==pico_studio::GridKind::Road ? 46 : 0);
    }
};
