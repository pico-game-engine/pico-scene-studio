// Compile the actual exported headers against Studio's pinned engine.
// An older scene may already have supplied the pre-streaming helpers.
// Neither those guards nor those type names may mask the new definitions.
#define PICO_STUDIO_SCENE_MESH_V3_HPP
#define PICO_STUDIO_SCENE_SHADOWS_HPP
namespace pico_studio {
namespace v3 { struct Face {}; }
struct ShadowBox {};
class ShadowLevel {};
}
#include "Blocks.hpp"
#include "City.hpp"
#include "Eager.hpp"
#include <cstdio>
#include <cstdlib>
#include <QTemporaryDir>
#include <QFile>

#define CHECK(condition) do { if(!(condition)) {std::fprintf(stderr,"Line %d: %s\n",__LINE__,#condition);std::exit(1);} } while(false)

int main() {
    Game game("Header test",Vector(840,840),nullptr);
    auto *blocks=scene_Blocks::create(game);
    CHECK(blocks && blocks->activeCount()==4 && scene_Blocks::placedCount==5);
    game.level_add(blocks);
    game.start();
    // Store IDs, not engine pointers or compacted slots, in a host save.
    const char *saved="11111111-2222-3333-4444-555555555555";
    const int distant=scene_Blocks::indexForId(saved);
    CHECK(distant==0 && !blocks->entityFor(distant) && scene_Blocks::indexForId("missing")==-1);
    auto *pinned=blocks->entityFor(2);
    CHECK(pinned && blocks->objectIndex(pinned)==2);
    CHECK(blocks->getEntityCount()==7); // Terrain is four chunks, one placement.
    for (int i=2;i<6;++i) CHECK(blocks->objectIndex(blocks->getEntity(i))==4);
    Entity player("probe",ENTITY_PLAYER,Vector(2.9f,-.1f),Vector(.2f,.2f),nullptr);
    CHECK(blocks->entityFor(1) && blocks->is_collision(&player,blocks->entityFor(1)));
    for (int n=0;n<10;++n) {
        game.getCamera()->position=Vector(84,0);
        game.update();
        auto *picked=blocks->entityFor(distant);
        CHECK(picked && !blocks->entityFor(1) && blocks->entityFor(2)==pinned);
        CHECK(!strcmp(scene_Blocks::objectIds[blocks->objectIndex(picked)],saved));
        CHECK(!blocks->is_collision(&player,picked));
        player.position_set(84,0);
        CHECK(blocks->is_collision(&player,picked));
        scene_Blocks::setBillboardTime(*blocks,1.0f);
        CHECK(blocks->stream(72,0) && blocks->entityFor(distant)==picked);
        CHECK(blocks->stream(71.9f,0) && blocks->activeCount()==3);
        CHECK(blocks->stream(0,0) && blocks->activeCount()==4 && !blocks->entityFor(distant));
        CHECK(!blocks->is_collision(&player,blocks->entityFor(1)));
        player.position_set(3,0);
    }
    Level *eager=scene_Eager::create(game);
    CHECK(eager && eager->getEntityCount()==8);
    delete eager;

    auto *city=scene_City::create(game);
    CHECK(city && city->streamReady() && scene_City::placedCount==1939);
    const int start=city->activeCount();
    int peak=start;
    for (int x=-420;x<=420;x+=21) for (int z=-420;z<=420;z+=21) {
        CHECK(city->stream(x,z));
        int expected=0;
        for (const auto &page : scene_City::pages) {
            if (!page.mesh) continue;
            const int r=scene_City::gridObjects[page.index].placement.kind==pico_studio::GridKind::Road ? 70 : 24;
            const float dx=page.x-x, dz=page.z-z;
            if (dx*dx+dz*dz>r*r) continue;
            auto *entity=city->entityFor(page.index);
            CHECK(entity && city->objectIndex(entity)==page.index);
            CHECK(city->isRoad(entity)==(r==70));
            CHECK(entity->sprite_3d->hasTexture()==bool(page.mesh->texture));
            ++expected;
        }
        CHECK(expected==city->activeCount() && expected==city->getEntityCount());
        if (expected>peak) peak=expected;
    }
    CHECK(peak<40 && city->stream(-6,0) && city->activeCount()==start);
    std::printf("City: %d placed, %d active at spawn, %d peak over 1681 positions\n",
                scene_City::placedCount,start,peak);
    delete city;

    // Unloading a road must unregister its pointer before another mesh can use it.
    const pico_studio::v4::Face face[]={{{-2,2,-2, 2,2,-2, 0,2,2},0xffff}};
    const pico_studio::PageMesh road={"road",face,1,false,true,nullptr,nullptr,0,0};
    const pico_studio::PageMesh missing={"missing",face,1,false,false,"missing.uv","missing.rgb565",64,64};
    const pico_studio::SceneryPage pages[]={{0,&road,0,0,0,0,0,0,1,1,1,70},
                                             {1,&missing,84,0,0,0,0,0,1,1,1,24}};
    pico_studio::StreamLevel retry(game,Vector(840,840),nullptr,0,pages,2,70,2);
    CHECK(retry.stream(0,0) && retry.roadHeight(0,0)==2);
    CHECK(!retry.stream(84,0) && !retry.streamReady() && retry.getEntityCount()==0);
    CHECK(retry.activeCount()==0 && retry.roadHeight(0,0)==0);
    CHECK(retry.stream(0,0) && retry.streamReady() && retry.roadHeight(0,0)==2);

    QTemporaryDir materials;
    CHECK(materials.isValid());
    const auto uv = materials.filePath("test.uv").toUtf8();
    const auto rgb = materials.filePath("test.rgb565").toUtf8();
    const float coords[] = {0,0,1,0,0,1};
    uint16_t pixels[64*64];
    for (unsigned i=0; i<64*64; ++i) pixels[i]=i;
    QFile file(QString::fromUtf8(uv));
    CHECK(file.open(QIODevice::WriteOnly) && file.write(reinterpret_cast<const char *>(coords),sizeof(coords))==sizeof(coords));
    file.close();
    file.setFileName(QString::fromUtf8(rgb));
    CHECK(file.open(QIODevice::WriteOnly) && file.write(reinterpret_cast<const char *>(pixels),sizeof(pixels))==sizeof(pixels));
    file.close();
    const pico_studio::PageMesh art={"tile",face,1,false,false,uv.constData(),rgb.constData(),64,64};
    const pico_studio::SceneryPage copies[]={{0,&art,0,0,0,0,0,0,1,1,1,10},
                                              {1,&art,8,0,0,0,0,0,1,1,1,10}};
    pico_studio::StreamLevel shared(game,Vector(840,840),nullptr,0,copies,2,10,2);
    CHECK(shared.stream(0,0));
    const uint16_t *a=nullptr,*b=nullptr;
    uint16_t w=0,h=0;
    CHECK(shared.entityFor(0)->sprite_3d->getTexture(a,w,h) && a && w==64 && h==64);
    CHECK(shared.entityFor(1)->sprite_3d->getTexture(b,w,h) && a==b);
    CHECK(shared.stream(14,0) && !shared.entityFor(0) && shared.entityFor(1));
    CHECK(!std::memcmp(b,pixels,sizeof(pixels)));
    CHECK(shared.stream(30,0) && !shared.activeCount());
    CHECK(file.remove() && !shared.stream(0,0) && !shared.activeCount());
}
