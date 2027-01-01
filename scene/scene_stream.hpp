// Embedded after the mesh and shadow helpers in a streamed C++ export.
#ifndef PICO_STUDIO_SCENE_STREAM_HPP
#define PICO_STUDIO_SCENE_STREAM_HPP
#include <unordered_map>

namespace pico_studio {
struct PageMesh {
    const char *name;
    const v4::Face *faces;
    unsigned count;
    bool depthSort, road;
    const char *uv, *texture;
    unsigned width, height;
};

struct SceneryPage {
    int index;
    const PageMesh *mesh;
    float x, z, height, yaw, pitch, roll, sx, sy, sz, reach;

    bool nearPoint(float px, float pz) const {
        const float dx=x-px, dz=z-pz;
        return dx*dx + dz*dz <= reach*reach;
    }
};

// Fixed entities precede pages. Only the latter are removed, so the fixed
// slots (including billboard animation slots) never move. Host entities may
// be added after create(). Leave ownership of scene entities to this level.
class StreamLevel : public v4::ShadowLevel {
  public:
    StreamLevel(Game &game, Vector size, const int *owners, int fixedCount,
                const SceneryPage *pages, int pageCount, float maxReach, int placed)
        : ShadowLevel("Scene",size,&game), owners(owners), fixedCount(fixedCount),
          pages(pages), pageCount(pageCount), maxReach(maxReach), placed(placed) {}

    int activeCount() const { return placed-pageCount+int(live.size()); }
    Entity *entityFor(int index) const {
        if (index<0 || index>=placed) return nullptr;
        for (int i=0; i<fixedCount; ++i)
            if (owners[i]==index) return getEntity(i);
        for (const auto &entry : live)
            if (entry.first->index==index) return entry.second;
        return nullptr;
    }
    int objectIndex(const Entity *entity) const {
        if (!entity) return -1;
        for (int i=0; i<fixedCount; ++i)
            if (entity==getEntity(i)) return owners[i];
        for (const auto &entry : live)
            if (entity==entry.second) return entry.first->index;
        return -1;
    }

    bool stream(float x, float z) {
        // Unload first, even on a teleport. Never allocate two neighborhoods.
        for (auto it=live.begin(); it!=live.end();) {
            if (it->first->nearPoint(x,z)) { ++it; continue; }
            if (it->first->mesh->road) unmarkRoad(it->second);
            entity_remove(it->second);
#ifdef ENGINE_ALLOW_STORAGE_SPRITES
            auto texture = textures.find(it->first->mesh);
            if (texture != textures.end() && --texture->second.users == 0)
                textures.erase(texture);
#endif
            it=live.erase(it);
        }
        // The immutable table is ordered by X. Search just the intersecting strip.
        int first=0, end=pageCount;
        while (first<end) {
            const int mid=first+(end-first)/2;
            if (pages[mid].x<x-maxReach) first=mid+1;
            else end=mid;
        }
        ready=true;
        for (int i=first; i<pageCount && pages[i].x<=x+maxReach; ++i) {
            const auto &p=pages[i];
            if (p.nearPoint(x,z) && !live.count(&p) && !load(p)) {
                ready=false;
                break;
            }
        }
        return ready;
    }
    bool streamReady() const { return ready; }
    void update(Game *game) override {
        if (!game) return;
        const auto &pos=game->getCamera()->position;
        if (stream(pos.x,pos.y)) Level::update(game);
    }

  private:
    const int *owners;
    int fixedCount;
    const SceneryPage *pages;
    int pageCount;
    float maxReach;
    int placed;
    bool ready=false;
    std::unordered_map<const SceneryPage *,Entity *> live;
#ifdef ENGINE_ALLOW_STORAGE_SPRITES
    // shareTexture borrows storage. A separate owner survives eviction of
    // any individual placement and releases the pixels with the last one.
    struct Texture {
        Sprite3D owner{false};
        unsigned users=0;
    };
    std::unordered_map<const PageMesh *,Texture> textures;
#endif

    bool material(Sprite3D &sprite, const PageMesh &mesh) {
        if (!sprite.fromUVPath(mesh.uv)) return false;
#ifdef ENGINE_ALLOW_STORAGE_SPRITES
        auto &texture=textures[&mesh];
        if ((!texture.users && !texture.owner.fromTexturePath(mesh.texture,mesh.width,mesh.height)) ||
            !sprite.shareTexture(&texture.owner)) {
            if (!texture.users) textures.erase(&mesh);
            return false;
        }
        ++texture.users;
        return true;
#else
        return sprite.fromTexturePath(mesh.texture,mesh.width,mesh.height);
#endif
    }

    bool load(const SceneryPage &p) {
        const auto &m=*p.mesh;
        // The engine's PSRAM arena rewinds only when its last owner dies.
        // Use individually reclaimable allocations for transient meshes.
        if (!v4::addMesh(*this,m.name,m.faces,m.count,p.x,p.z,p.yaw,1,p.height,
                         p.pitch,p.roll,{},Vector(p.sx,p.sy,p.sz),false)) return false;
        Entity *entity=getEntity(getEntityCount()-1);
        auto *sprite=entity->sprite_3d;
        sprite->setDepthSortEnabled(m.depthSort);
        if (m.texture && !material(*sprite,m)) {
            entity_remove(entity);
            return false;
        }
        if (m.road) markRoad(entity);
        live.emplace(&p,entity);
        return true;
    }
};
}
#endif
