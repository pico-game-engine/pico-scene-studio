#pragma once
#include "scene_mesh.hpp"
#include "events.hpp"
#include "tile_game.hpp"
#include "city_grid.hpp"
#include "terrain.hpp"
#include <optional>
#include <memory>
#include "scene_billboard.hpp"
#include <QJsonObject>
#include <QMap>
#include <QQuaternion>
#include <QTransform>
#include <QPointF>
#include <QSize>
#include <QString>
#include <QVector>
#include <array>

struct Object {
    QString asset;
    QPointF position;
    double angle = 0;
    std::array<double, 3> scale{1, 1, 1};
    Vector axisScale() const { return Vector(scale[0], scale[1], scale[2]); }
    double height = 0;
    double rotationX = 0, rotationZ = 0;
    std::optional<pico_studio::CityPlacement> placement;
    ObjectEvent event;
    // Session only. Undo snapshots share the same visibility, new copies get their own.
    struct EditorState { bool hidden = false, locked = false; };
    std::shared_ptr<EditorState> editor = std::make_shared<EditorState>();
    // Edits replace this immutable snapshot. Copies and Undo share untouched grids.
    std::shared_ptr<const Terrain> terrain;
    QUuid id = QUuid::createUuid();
    QJsonObject prefab; // Editor-only template ID and inherited values.
    // Inspector labels are editor metadata, never part of a runtime rule or asset key.
    QString instanceName, tags, layer;
    QTransform terrainTransform() const;
    QJsonArray terrainGrid() const;
    QByteArray terrainGridKey() const;
    bool selectable() const { return !editor->hidden && !editor->locked; }
    QQuaternion orientation() const {
        // The engine's positive yaw turns +X toward +Z.
        return QQuaternion::fromEulerAngles(rotationX, -angle, rotationZ);
    }
    void setOrientation(const QQuaternion &q) {
        const QVector3D e = q.normalized().toEulerAngles();
        rotationX = e.x();
        angle = -e.y();
        rotationZ = e.z();
    }
};
struct ArenaRules {
    int enemyHP = 3, shield = 10, interval = 2400;
    int cooldown=240, damage=1, magazine=0, reload=900;
    QJsonObject json() const {
        QJsonObject data{{"enemyHP",enemyHP},{"shield",shield},{"interval",interval}};
        if(cooldown!=240 || damage!=1 || magazine || reload!=900) {
            data["cooldown"]=cooldown; data["damage"]=damage;
            data["magazine"]=magazine; data["reload"]=reload;
        }
        return data;
    }
    static bool read(const QJsonObject &data,ArenaRules &result);
};
struct Scene {
    int objectIndex(const QUuid &id) const;
    bool canOpen(int source, int target) const;
    QString checkTargets() const { return checkTargets(rules); }
    QString checkTargets(const QJsonArray &rows) const;
    bool hasTerrain() const;
    double ground(QPointF p) const;
    QVector3D normal(QPointF p) const;
    std::optional<QVector3D> intersectGround(QVector3D origin, QVector3D direction, float nearDepth) const;
    bool shadows = true;
    QPointF spawn{-6, 0};
    double heading = 0, eyeHeight = 1.4;
    QVector<Object> objects;
    ItemIndicator hud;
    std::optional<TileGame> tiles;
    std::optional<ArenaRules> arena;
    QJsonArray rules;
    QJsonObject audioSources; // Editor-only MIDI arrangements embedded in standalone scenes.
    QJsonObject adventure; // King room, compiled with the other seven at play/export.
    QJsonArray nodeLayout; // Editor only. The ordered rules remain authoritative.
};
struct Asset {
    QString name;
    QVector<pico_studio::v4::Face> faces;
    QByteArray mesh, uv, texture, billboard;
    QByteArray editor; // Optional Sprite3D project metadata, never sent to the game.
    quint8 directions = 0, poses = 0;
    quint16 resolution = 0;
    float worldHeight = 0, fps = 0, viewZeroDegrees = 0;
    bool loop = false, blankBillboard = false; // Derived from all frame masks, never serialized.
    bool animatedMesh = false; // Derived when validating the optional editor metadata.
    std::shared_ptr<const Terrain> terrain;
    bool depthSort() const { return !mesh.isEmpty() && name != "road-flat-straight"; }
    bool roadSurface() const { return billboard.isEmpty() && name.startsWith("road-flat-"); }
    bool cityRoad(const Object &o) const {
        return roadSurface() && !faces.isEmpty() && o.placement && o.placement->kind==pico_studio::GridKind::Road;
    }
    bool picoCalcMesh() const { return !terrain && !faces.isEmpty() && billboard.isEmpty() && !roadSurface(); }
    bool roomMesh() const { return picoCalcMesh() && texture.isEmpty(); }
    bool imported() const { return terrain || !mesh.isEmpty() || !billboard.isEmpty(); }
    pico_studio::BillboardFrames frames() const {
        return {reinterpret_cast<const uint8_t *>(billboard.constData() + 24), resolution, directions, poses,
                worldHeight, fps, loop, viewZeroDegrees};
    }
    // Raw RGB565 has no header. Only support sizes with distinct byte counts.
    static QSize textureSize(qsizetype bytes) {
        switch (bytes) {
        case 8192: return {64, 64};
        case 16384: return {128, 64};
        case 32768: return {128, 128};
        default: return {};
        }
    }
    int textureWidth() const { return textureSize(texture.size()).width(); }
    int textureHeight() const { return textureSize(texture.size()).height(); }
    QJsonObject pack() const;
    QString key() const;
    bool matchesStoredKey(const QString &stored) const;
};
using Library = QMap<QString, Asset>;
bool unpackAsset(const QJsonObject &record, Asset &asset, QString &error);
bool storeAsset(const Asset &asset, Library &library, QString &error);
bool bundledAsset(const QString &key);
bool deleteLibraryCopy(const QString &key, const Asset &asset, QString &error);
bool readBillboard(const QString &path, Asset &asset, QString &error, QStringList *warnings = nullptr);
QStringList importAssets(const QStringList &paths, Library &library, QStringList &errors, QStringList *warnings = nullptr, bool persist=true);
bool applyMaterial(Sprite3D &sprite, const Asset &asset);
bool writeMaterials(const QString &directory, const Scene &scene, const Library &library, QString &error);
constexpr int worldRadius = 420;
constexpr int roadSpacing = 84;
constexpr int terrainBaseLimit = 16;
constexpr int heightLimit = terrainBaseLimit + 16 * 8; // Props can stand on a scaled peak.
constexpr int objectLimit = 4096;
const Asset &exitBeaconAsset();
Library readLibrary(QStringList *warnings = nullptr);
Scene starterScene();
QByteArray serialize(const Scene &scene, const Library &library = {});
bool deserialize(const QByteArray &bytes, Library &library, Scene &scene, QString &error);
struct HeaderStats {
    int placed=0, active=0, radius=0;
    QString summary() const {
        return QString("Objects at start   %1 active · %2 placed · %3").arg(active).arg(placed)
            .arg(radius ? QString("Stream scenery radius %1").arg(radius) : QString("All resident"));
    }
};
QByteArray generateHeader(const Scene &scene, const Library &library, const QString &name, HeaderStats *stats=nullptr);

QString cityAssetName(const pico_studio::CityPlacement &placement);
QString cityLabel(const pico_studio::CityPlacement &placement);
void applyCityPlacement(Object &object, const pico_studio::CityPlacement &placement);
QString validateCity(const Scene &scene);
QString placeCity(Scene &scene, const Library &library, pico_studio::CityPlacement placement, bool block, int index, int &last);

QString generateCityWorld(Scene &world, const Library &library);
