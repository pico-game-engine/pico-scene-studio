#include "play_collision.hpp"
#include "scene_shadows.hpp"
#include <QPainterPath>
#include <algorithm>

bool addSceneObject(pico_studio::v4::ShadowLevel &level, const Object &obj, const Asset &asset) {
    if (!asset.billboard.isEmpty()) {
        if (!pico_studio::addBillboard(level, "Billboard", asset.frames(), obj.position.x(),
                                      obj.position.y(), obj.height, obj.angle, 1, {}, obj.axisScale()))
            return false;
        level.markBillboard(level.getEntity(level.getEntityCount()-1), pico_studio::SceneBillboard::sunMask);
        return true;
    }
    const auto faces=obj.terrain ? obj.terrain->faces() : asset.faces;
    if (!pico_studio::v4::addMesh(level, "Object", faces.constData(), faces.size(),
                                  obj.position.x(), obj.position.y(), obj.angle, 1,
                                  obj.height, obj.rotationX, obj.rotationZ, {}, obj.axisScale()))
        return false;
    if (asset.roadSurface()) level.markRoad(level.getEntity(level.getEntityCount()-1));
    return true;
}

namespace {
constexpr double playerRadius = .22;

bool touchesFootprint(QPointF center, const Triangle3D &face) {
    const QPointF corners[] = {{face.x1, face.z1}, {face.x2, face.z2}, {face.x3, face.z3}};
    bool positive = false, negative = false;
    for (int i = 0; i < 3; ++i) {
        const QPointF edge = corners[(i + 1) % 3] - corners[i];
        const QPointF offset = center - corners[i];
        const double side = edge.x() * offset.y() - edge.y() * offset.x();
        positive |= side > 0;
        negative |= side < 0;
        const double lengthSquared = QPointF::dotProduct(edge, edge);
        const double t = lengthSquared ? std::clamp(QPointF::dotProduct(offset, edge) / lengthSquared, 0., 1.) : 0.;
        const QPointF toEdge = offset - t * edge;
        if (QPointF::dotProduct(toEdge, toEdge) <= playerRadius * playerRadius) return true;
    }
    // A vertical face projects to a segment. Only the edge test can hit it.
    return positive != negative;
}
}

std::optional<int> playerBlocker(const Scene &room, const Library &library,
                                 const pico_studio::v4::ShadowLevel &level, QPointF p,
                                 const QSet<QString> &completed, const QMap<QUuid,int> &open, int only, const QMap<QUuid,bool> &solidity,const RoomTools *tools) {
    const double ground = tools && tools->gravity ? tools->feet : std::max<double>(room.ground(p), level.roadHeight(p.x(), p.y()));
    const int end=only<0 ? level.getEntityCount() : only+1;
    for (int i = std::max(0,only); i < end; ++i) {
        const auto &obj = room.objects.at(i);
        if (open.contains(obj.id)) continue;
        if ((room.arena && obj.asset=="humanoid") || !solidity.value(obj.id,obj.event.trigger!="touch") || (obj.event.remove && completed.contains(obj.event.id))) continue;
        if(tools && tools->boxes.contains(obj.id)) {
            const auto &box=tools->boxes[obj.id];
            const double bottom=obj.height+box.offset;
            if(box.kind=="solid" && (box.mask&1) && bottom+box.height>ground+.001 && bottom<ground+1.4 &&
               box.contains(p-obj.position,playerRadius)) return i;
            continue;
        }
        const auto &asset = library.constFind(obj.asset).value();
        if (obj.terrain || asset.roadSurface() || asset.blankBillboard) continue;
        const auto *ent = level.getEntity(i);
        if (ent->aabb_max.y <= ground || ent->aabb_min.y >= ground + 1.4 ||
            p.x() < ent->aabb_min.x - playerRadius || p.x() > ent->aabb_max.x + playerRadius ||
            p.y() < ent->aabb_min.z - playerRadius || p.y() > ent->aabb_max.z + playerRadius)
            continue;
        if (!asset.billboard.isEmpty()) {
            QTransform transform;
            transform.translate(obj.position.x(), obj.position.y());
            transform.rotate(obj.angle);
            QPainterPath outline, player;
            outline.addEllipse(QPointF(), asset.worldHeight * obj.scale[0] / 2,
                               asset.worldHeight * obj.scale[2] / 2);
            player.addEllipse(p, playerRadius, playerRadius);
            if (transform.map(outline).intersects(player)) return i;
        } else {
            for (int t = 0; t < ent->sprite_3d->getTriangleCount(); ++t) {
                Triangle3D face;
                if (ent->sprite_3d->getWorldTriangle(t, face) && touchesFootprint(p, face)) return i;
            }
        }
    }
    return {};
}

std::optional<int> startBlocker(const Scene &room,const Library &library,const pico_studio::v4::ShadowLevel &level,
                                const QSet<QString> &completed) {
    RoomTools tools;
    QMap<QUuid,bool> solid;
    if (!room.rules.isEmpty())
        for (const auto &obj : room.objects)
            if (obj.event.trigger=="touch") solid.insert(obj.id,false);
    for(auto v:room.rules) {
        const auto r=v.toArray();
        if(r.size()<5 || r[0]!="start" || r[1]!="always") continue;
        auto arg=r[4].toString();
        QUuid id(arg.section('|',0,0));
        if(r[3]=="avatar" || r[3]=="passable") solid[id]=false;
        if(r[3]=="solid") solid[id]=true;
        if(r[3]=="toggleSolid") solid[id]=!solid.value(id,true);
        if(r[3]=="box") tools.boxes[id]=HitBox::parse(arg.section('|',1));
    }
    return playerBlocker(room,library,level,room.spawn,completed,{},-1,solid,&tools);
}

QString playerStartError(const Scene &room, const Library &library, const QSet<QString> &completed) {
    // Use the preview's transformed geometry and road heights without changing its camera or selection.
    Game game("Start check", Vector(2*worldRadius, 2*worldRadius), nullptr);
    pico_studio::v4::ShadowLevel level("Scene", game.size, &game);
    for (const auto &obj : room.objects) {
        const auto asset = library.constFind(obj.asset);
        if (asset == library.cend()) return "Missing asset " + obj.asset;
        if (!addSceneObject(level, obj, *asset))
            return QString("Could not check object %1 (%2).").arg(level.getEntityCount()+1).arg(asset->name);
    }
    const auto blocker = startBlocker(room, library, level, completed);
    if (!blocker) return {};
    return QString("Player start overlaps object %1 (%2). Move Player start or the object.")
        .arg(*blocker + 1).arg(library.constFind(room.objects.at(*blocker).asset)->name);
}
