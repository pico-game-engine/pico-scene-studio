#pragma once
#include "prop_references.hpp"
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
            for(auto id:prop_refs::targets(event.section(':',0,0),event.section(':',1)))pinned.insert(id);
            for (int i=3; i<row.size(); i+=2) {
                const auto op=row[i].toString(), arg=row[i+1].toString();
                for(auto id:prop_refs::targets(op,arg))pinned.insert(id);
                if (op=="stream") radius=arg.toInt();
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
