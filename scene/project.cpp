#include "project_assets.hpp"
#include "studio_tools.hpp"
#include "gameplay.hpp"
#include "game_flow.hpp"
#include "arena.hpp"
#include "asset_document.hpp"
#include "play_collision.hpp"
#include "project.hpp"
#include "new_game.hpp"
#include "king.hpp"
#include "input_map.hpp"
#include "game_package.hpp"
#include "checkpoint_review.hpp"
#include "tile_storage.hpp"
#include "score.hpp"
#include "navigation.hpp"
#include "play_budget.hpp"
#include <QDataStream>
#include <QCryptographicHash>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QJsonDocument>
#include <QJsonArray>
#include <QTemporaryDir>
#include <QTextStream>
#include <QtEndian>
#include <algorithm>

QString readSceneFile(const QString &path, Library &library, Scene &scene,QString *assetManifest) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) return f.errorString();
    if (f.size() > 32 * 1024 * 1024) return "Scene file exceeds 32 MiB.";
    QString error;
    auto bytes=f.readAll();
    const auto header=QJsonDocument::fromJson(bytes).object();
    if (header["version"]==11) {
        const auto manifest=project_assets::manifestFor(path,header.value("assetProject").toString());
        if (manifest.isEmpty()) return "This scene needs its .picoproject and shared asset folders.";
        if (QFileInfo::exists(QFileInfo(manifest).dir().filePath(".studio/recovery/pending.json")))
            return "A project update is incomplete. Reopen the .picoproject file before loading this scene.";
        if (assetManifest) *assetManifest=manifest;
        project_assets::Store store(QFileInfo(manifest).absoluteDir());
        error=store.decodeScene(bytes);
        if (!error.isEmpty()) return error;
    }
    deserialize(bytes, library, scene, error);
    return error;
}

static QString copyExample(const QString &folder, QString &manifest, const QString &prefix) {
    const QFileInfo target(folder);
    if(target.exists() || target.isSymLink()) return "Choose a new folder name for the project.";
    QTemporaryDir stage(target.dir().filePath(".studio-project-XXXXXX"));
    if(!stage.isValid()) return "Cannot create a temporary project.";
    const auto issue=project_assets::prepare(QDir(stage.path()));
    if(!issue.isEmpty()) return issue;
    const auto id=QUuid::createUuid().toString(QUuid::WithoutBraces);

    const QString name=target.fileName()+".picoproject";
    QDirIterator files(prefix,QDir::Files,QDirIterator::Subdirectories);
    while(files.hasNext()) {
        QFile input(files.next());
        if(!input.open(QIODevice::ReadOnly)) return input.errorString();
        QString relative=input.fileName().mid(prefix.size());
        auto bytes=input.readAll();
        if(relative.endsWith(".picoproject") || relative.endsWith(".picoscene")) {
            auto doc=QJsonDocument::fromJson(bytes).object();
            doc["assetProject"]=id;
            if(relative.endsWith(".picoproject")) {
                auto settings=doc["game"].toObject();
                settings["appId"]=GamePackage::projectApp(name,settings,!doc.contains("flow") && settings["king"].toBool());
                doc["game"]=settings;
            }
            bytes=QJsonDocument(doc).toJson();
            if(relative.endsWith(".picoproject")) relative=name;
        }
        QFile output(stage.filePath(relative));
        if(!QDir().mkpath(QFileInfo(output).absolutePath()) || !output.open(QIODevice::NewOnly|QIODevice::WriteOnly)
            || output.write(bytes)!=bytes.size() || !output.flush()) return "Cannot copy "+relative;
    }
    QString opening;
    const auto error=projectOpeningScene(stage.filePath(name),opening);
    if(!error.isEmpty()) return error;
    if(!QDir().rename(stage.path(),target.absoluteFilePath())) return "Cannot publish the new project folder.";
    stage.setAutoRemove(false);
    manifest=QDir(folder).absoluteFilePath(name);
    return {};
}

QString copyGameExample(const NewGame &game,QString &manifest) {
    if(game.id=="king")return createKingExample(game.folder,manifest);
    if(game.id=="picoTennis")return createTennisExample(game.folder,manifest);
    if(game.id=="kingRebuilt")return copyExample(game.folder,manifest,":/examples/KingRebuilt/");
    if(game.id=="midnightRun")return copyExample(game.folder,manifest,":/examples/MidnightRun/");
    if(game.id=="neonHarbor")return copyExample(game.folder,manifest,":/examples/NeonHarbor/");
    if(game.id=="honeybound")return copyExample(game.folder,manifest,":/examples/Honeybound/");
    if(game.id=="village")return copyExample(game.folder,manifest,":/examples/Village/");
    if(game.id=="moonvault")return copyExample(game.folder,manifest,":/examples/MoonVault/");
    if(game.id=="candlelight")return copyExample(game.folder,manifest,":/examples/Candlelight/");
    return "Unknown game example.";
}

QString createTennisExample(const QString &folder, QString &manifest) {
    return copyExample(folder,manifest,":/examples/PicoTennis/");
}

QString createAdventure(const QString &folder,QString &manifest,const QJsonObject &metadata) {
    PlayWorld world;
    world.entry="scenes/Start.picoscene";
    world.rooms[world.entry].adventure=king::emptyRoom(0,"Start");
    auto game=metadata;
    game.remove("king");
    game["board"]=3;
    game["adventure"]=true;
    // Keep existing projects that use the bundled cast and poses compatible.
    game["blankAdventure"]=true;
    if(!game.contains("title"))game["title"]=QFileInfo(folder).fileName();
    return createProject(folder,world,{},manifest,game);
}

QString createKingExample(const QString &folder, QString &manifest) {
    return copyExample(folder,manifest,":/examples/King/");
}

QString createProject(const QString &folder, const PlayWorld &world, const Library &library, QString &manifest,
                      const QJsonObject &metadata) {
    const QFileInfo target(folder);
    if (target.exists()) return "Choose a new folder name for the project.";
    if (!world.rooms.contains(world.entry)) return "Missing opening scene.";
    QTemporaryDir stage(target.dir().filePath(".studio-project-XXXXXX"));
    if (!stage.isValid() || !QDir(stage.path()).mkdir("scenes")) return "Could not create the project folder.";
    auto header = QJsonDocument::fromJson(projectManifest(world.entry)).object();
    const auto id=QUuid::createUuid().toString(QUuid::WithoutBraces);
    header["assetProject"]=id;
    const auto setup=project_assets::prepare(QDir(stage.path()));
    if (!setup.isEmpty()) return setup;
    project_assets::Store assets(QDir(stage.path()));
    header["hud"] = world.hud.json();
    auto settings=metadata;
    if(!settings.contains("blankAdventure") && !settings.value("king").toBool() && !settings.value("adventure").toBool())
        settings["blankAdventure"]=true;
    if(!settings.contains("inputs") && !world.target.inputs.isEmpty())
        settings["inputs"]=world.target.inputs;
    settings["appId"]=GamePackage::projectApp(target.fileName()+".picoproject",settings,
                                                world.flow.isEmpty() && settings["adventure"].toBool());
    header["game"] = settings;
    if (!world.flow.isEmpty()) {
        auto graph=world.flow;
        const auto error=assets.encodeFlow(graph);
        if (!error.isEmpty()) return error;
        header["flow"]=graph;
    }
    const auto json = QJsonDocument(header).toJson();
    if (json.size()>flow::manifestLimit) return "The project manifest is too large.";
    const QString name = target.fileName() + ".picoproject";
    auto store = [&](const QString &path, const QByteArray &data) {
        QFile f(stage.filePath(path));
        if (!QDir().mkpath(QFileInfo(f).absolutePath())) return false;
        return f.open(QIODevice::WriteOnly) && f.write(data) == data.size() && f.flush();
    };
    for (auto it = world.rooms.cbegin(); it != world.rooms.cend(); ++it) {
        for (const auto &object : it->objects)
            if (!library.contains(object.asset)) return it.key() + ": missing asset " + object.asset;
        if (QDir::isAbsolutePath(it.key()) || it.key().contains('\\') || it.key().startsWith("../") ||
            QDir::cleanPath(it.key())!=it.key() || !it.key().endsWith(".picoscene",Qt::CaseInsensitive)) return "Invalid scene path.";
        auto bytes = serialize(it.value(), library);
        auto error=assets.encodeScene(bytes,id,QFileInfo(it.key()).completeBaseName());
        if (!error.isEmpty()) return error;
        if (bytes.size() > 32 * 1024 * 1024) return it.key() + " exceeds 32 MiB.";
        if (!store(it.key(), bytes)) return "Could not write " + it.key();
    }
    if (!store(name, json) || !target.dir().rename(stage.path(), target.absoluteFilePath()))
        return "Could not write the project. Check the destination and available space.";
    stage.setAutoRemove(false);
    manifest = QDir(folder).absoluteFilePath(name);
    return {};
}

QByteArray projectManifest(const QString &entry) {
    return QJsonDocument(QJsonObject{{"version", 1}, {"openingScene", entry}}).toJson();
}

QString relativeProjectScene(const QString &manifest, const QString &path) {
    const QFileInfo target(path);
    if (!target.isFile() || !path.endsWith(".picoscene", Qt::CaseInsensitive)) return {};
    const QDir root(QFileInfo(manifest).absoluteDir().canonicalPath());
    const QString relative = root.relativeFilePath(target.canonicalFilePath());
    return relative.startsWith("../") || QDir::isAbsolutePath(relative) ? QString() : relative;
}

QString projectOpeningScene(const QString &manifest, QString &sceneFile) {
    QFile f(manifest);
    if (!f.open(QIODevice::ReadOnly)) return f.errorString();
    if (f.size() > flow::manifestLimit) return "The project manifest is too large.";
    const auto json = QJsonDocument::fromJson(f.readAll()).object();
    const QString entry = json["openingScene"].toString();
    const auto dir = QFileInfo(manifest).absoluteDir();
    const QFileInfo opening(dir.filePath(entry));

    if (json["version"] != QJsonValue(1) || !entry.endsWith(".picoscene", Qt::CaseInsensitive) ||
        QDir::isAbsolutePath(entry) || relativeProjectScene(manifest, opening.absoluteFilePath()).isEmpty())
        return QString("%1 refers to an invalid or missing opening scene '%2'. Restore the scene inside the project or choose another opening scene.").arg(QFileInfo(manifest).fileName(), entry);
    sceneFile = opening.absoluteFilePath();
    return {};
}

QString loadCutsceneSets(const QString &manifest,const QString &room,const QJsonArray &rules,
                         Library &library,QMap<QString,Scene> &sets) {
    for(auto raw:rules) {
        const auto row=raw.toArray();
        for(int i=3;i+1<row.size();i+=2)if(row[i]=="cutscene") {
            const auto key=cutscene::read(row[i+1].toString())["setRoom"].toString();
            if(key.isEmpty())continue;
            if(key==room)return "Choose Current level to play on this level.";
            if(sets.contains(key))continue;
            if(manifest.isEmpty() || !projectScenes(manifest).contains(key))
                return "Choose a saved project level for the cutscene set: "+key;
            Scene stage;
            auto error=readSceneFile(QFileInfo(manifest).dir().filePath(key),library,stage);
            if(!error.isEmpty())return key+": "+error;
            if(stage.tiles || stage.arena)return key+": choose a regular 3D level for the set.";
            // A set contributes scenery only. Never follow doors or run its rules.
            stage.rules={};stage.nodeLayout={};
            for(auto &object:stage.objects)object.event={};
            sets.insert(key,stage);
        }
    }
    return {};
}

QString loadPlayWorld(const QString &manifest, const QString &entryPath, const Scene &entry,
                      const QString &editedPath, const Scene &edited, Library &library, PlayWorld &world) {
    world = {};
    world.entry = manifest.isEmpty() ? QStringLiteral("main") : relativeProjectScene(manifest, entryPath);
    world.hud = entry.hud;
    if (!manifest.isEmpty()) {
        QFile f(manifest);
        if (!f.open(QIODevice::ReadOnly)) return f.errorString();
        const auto j = QJsonDocument::fromJson(f.readAll()).object();
        if (world.entry.isEmpty() || j["version"] != 1) return "Invalid project or opening scene.";
        const auto info=game_input::readSettings(j.value("game").toObject());
        if(info.contains("inputs")) {
            auto issue=game_input::validate(info["inputs"]);
            if(!issue.isEmpty()) return "Input Manager · "+issue;
        }
        world.target=GameTarget::read(info);
        if(world.target.settingsKey.isEmpty())world.target.settingsKey=manifest;
        if (j.contains("hud") && !ItemIndicator::read(j["hud"].toObject(), world.hud))
            return "Invalid project HUD.";
    }
    world.rooms.insert(world.entry, entry);
    QStringList pending{world.entry};
    while (!pending.isEmpty()) {
        const auto name = pending.takeLast();
        const auto room = world.rooms.value(name);
        const auto issue=loadCutsceneSets(manifest,name,room.rules,library,world.sets);
        if(!issue.isEmpty())return name+": "+issue;
        for (int i=0; i<room.objects.size(); ++i) {
            const auto &o = room.objects[i];
            const auto &dest = o.event.destination;
            if (dest.isEmpty()) continue;
            const QString path = QFileInfo(manifest).dir().absoluteFilePath(dest);
            if (manifest.isEmpty() || relativeProjectScene(manifest, path) != dest)
                return QString("%1, object %2 (%3): destination '%4' is missing or outside the project. "
                               "Open the object in the Node Editor and choose its Go to scene again.")
                    .arg(name).arg(i+1).arg(library.value(o.asset).name, dest);
            if (world.rooms.contains(dest)) continue;
            Scene next;
            if (QFileInfo(path) == QFileInfo(editedPath)) next = edited;
            else {
                const auto err = readSceneFile(path, library, next);
                if (!err.isEmpty()) return dest + ": " + err;
            }
            if (next.tiles || !next.adventure.isEmpty()) return dest + ": a 3D door needs a 3D destination.";
            world.rooms.insert(dest,next);
            pending.append(dest);
        }
    }
    return {};
}

QString checkPlayerStarts(const PlayWorld &world, const Library &library, bool includeEntry) {
    for (auto room = world.rooms.cbegin(); room != world.rooms.cend(); ++room) {
        const auto links=room->checkTargets();
        if (!links.isEmpty()) return room.key()+": "+links;
        if (room->arena) {
            if (world.rooms.size()!=1 && world.flow.isEmpty()) return "Keep arena matches in a single scene.";
            const auto issue = ArenaRound::validate(*room);
            if (!issue.isEmpty()) return room.key() + ": " + issue;
            if (!library.contains("pulse-pistol") || !library.contains("humanoid")) return "Missing arena models.";
        }
        for (const auto &obj:room->objects) {
            if (!obj.event.destination.isEmpty() && (room->arena || world.rooms.value(obj.event.destination).arena))
                return room.key()+": use a Game Flow level outcome to enter or leave an arena.";
        }
        if (!room->adventure.isEmpty() || room->tiles || (!includeEntry && room.key() == world.entry)) continue;
        const auto error = playerStartError(room.value(), library);
        if (!error.isEmpty()) return room.key() + ": " + error;
    }
    return {};
}

static void record(QTextStream &out, const char *tag, const QJsonArray &row) {
    out << "#@" << tag << ' ' << QJsonDocument(row).toJson(QJsonDocument::Compact) << '\n';
}

// Shared across rooms for this build only. The library keeps its original face tints and UVs.
using BakedColors = QMap<QString, QVector<quint16>>;

static bool writeRoom(QTextStream &out, const Scene &scene, const Library &library,
                      BakedColors &baked, const QMap<QString,int> &clips, QString &error) {
    record(out,"start",{scene.spawn.x(),scene.spawn.y(),scene.heading,scene.eyeHeight,scene.objects.size()});
    QMap<QByteArray,int> grids;
    if (scene.arena) record(out,"arena",ArenaRound(scene,library).data(library));
    QMap<QString,int> spriteIds;
    // Export compact room-local indices. Only dynamic meshes need separate render batches.
    QSet<QUuid> targets,movable;
    QHash<QByteArray,int> shapes;
    bool stream=false;
    QJsonArray rows;
    for (auto value:scene.rules) {
        auto row=value.toArray();
        const auto event=row.at(0).toString();
        if(event.startsWith("watch:")) {
            auto parts=event.mid(6).split('|');
            for(int k:{0,2}) {
                const QUuid id(parts[k]);
                if(id.isNull())continue;
                targets.insert(id);
                parts[k]=QString::number(scene.objectIndex(id));
            }
            parts<<QString::number(scene.objects.at(parts.first().toInt()).angle);
            row[0]="watch:"+parts.join('|');
        }
        if (interactionTrigger(event.section(':',0,0)) || event.startsWith("contact:") || event.startsWith("collision:")) {
            QStringList indices;
            for (const auto &s:event.section(':',1).split('|')) {
                const QUuid id(s);
                targets.insert(id);
                indices<<QString::number(scene.objectIndex(id));
            }
            row[0]=event.section(':',0,0)+":"+indices.join('|');
        }
        stream|=usesAction(row,"stream");
        room_audio::compact(row,clips);
        for (int i=3;i<row.size();i+=2) {
            if(row.at(i)=="cutscene") {
                const cutscene::Plan plan(row.at(i+1).toString());
                QJsonArray paths,cues;
                for(auto it=plan.tracks.begin();it!=plan.tracks.end();++it) {
                    const QUuid id(it.key());
                    if(!id.isNull()) {targets.insert(id);movable.insert(id);}
                    paths.append(QJsonArray{id.isNull()?-1:scene.objectIndex(id),it.value()});
                }
                for(auto cue:plan.cues) {
                    if(room_audio::toneAction(cue.at(1).toString())) cue[2]=clips.value(cue.at(2).toString());
                    cues.append(cue);
                }
                QJsonArray playback{plan.name,plan.duration,paths,cues};
                const auto stage=cutscene::read(row.at(i+1).toString())["setRoom"].toString();
                if(!stage.isEmpty())playback.append("@set/"+stage);
                row[i+1]=playback;
                continue;
            }
            if (!objectAction(row.at(i).toString())) continue;
            const auto arg=row.at(i+1).toString();
            const auto id=QUuid(arg.section('|',0,0));
            targets.insert(id);
            if (actorAction(row.at(i).toString())) {
                movable.insert(id);
                if(row[i]=="attach") {
                    const QUuid parent(arg.section('|',1));
                    targets.insert(parent);
                    movable.insert(parent);
                    row[i+1]=QJsonArray{scene.objectIndex(id),scene.objectIndex(parent)};
                    continue;
                }
                row[i+1]=QJsonArray{scene.objectIndex(id),arg.section('|',1)};
            } else row[i+1]=scene.objectIndex(id);
        }
        rows.append(row);
    }
    if (!rows.isEmpty()) record(out,"rules",rows);
    for(auto box:navigation::obstacles(scene,library))
        record(out,"obstacle",{box.left(),box.top(),box.right(),box.bottom()});
    for (const auto &obj:scene.objects)
        if (!obj.event.openTarget.isNull()) targets.insert(obj.event.openTarget);
    auto writeEvent=[&](int index,const ObjectEvent &event) {
        if (event.trigger.isEmpty()) return;
        auto data=event.json();
        if (!event.openTarget.isNull()) data["openTarget"]=scene.objectIndex(event.openTarget);
        record(out,"event",{index,data});
    };
    // Keep authored slots in order. In big cities put the 16-byte placement
    // records in spatial blocks so opening a room needs only their offsets.
    QMap<QPair<bool,QPair<int,int>>,QByteArray> cells;
    int pendingPages=0;
    auto flushPages=[&] {
        if(pendingPages) record(out,"slots",{pendingPages});
        pendingPages=0;
    };
    QVector<PlayFace> geometry;
    for (int index = 0; index < scene.objects.size(); ++index) {
        const auto &object = scene.objects[index];
        const auto asset = library.constFind(object.asset);
        const bool page=stream && !object.terrain && !(scene.arena && object.asset=="humanoid")
            && asset!=library.cend() && asset->billboard.isEmpty()
            && object.event.trigger.isEmpty() && !targets.contains(object.id);
        if(!page) flushPages();
        if (object.terrain) {
            // Copies can share native meshes. Only scale and surface data affect
            // the local triangles. The player transforms the camera for each copy.
            const auto &land=*object.terrain;
            const auto key=object.terrainGridKey();
            if (!grids.contains(key)) {
                grids.insert(key,grids.size());
                record(out,"grid",object.terrainGrid());
                const auto data=land.packed();
                const int size=2*land.heights.size();
                for (int k=0;k<size;k+=1024)
                    record(out,"heights",{k,encodePlayMesh(data.mid(k,qMin(1024,size-k)))});
                constexpr int bytes=Terrain::chunkCells*Terrain::chunkCells*4;
                for (int k=size;k<data.size();k+=bytes)
                    record(out,"land",{encodePlayMesh(data.mid(k,bytes))});
            }
            QTransform rotation;
            rotation.rotate(object.angle);
            record(out,"terrain",{object.position.x(),object.position.y(),object.height,
                                   rotation.m11(),rotation.m12(),grids.value(key)});
            continue;
        }
        if (scene.arena && object.asset=="humanoid") {
            record(out,"rival",{}); // Preserve event and collider indices after an edit.
            continue;
        }
        if (asset != library.cend() && !asset->billboard.isEmpty()) {
            if (asset->blankBillboard) {
                error = QString("Object %1 (%2) is completely transparent. Paint it in Billboard or remove it.")
                            .arg(index+1).arg(asset->name);
                return false;
            }
            if (!spriteIds.contains(object.asset)) {
                const int id = spriteIds.size();
                spriteIds.insert(object.asset,id);
                record(out,"sprite",{id, asset->resolution, asset->directions, asset->poses,
                    asset->fps, asset->loop, asset->viewZeroDegrees});
                const int pixels = asset->resolution * asset->resolution;
                const int stride = pixels + (pixels+7)/8;
                for (int i=0; i<asset->directions*asset->poses; ++i)
                    record(out,"frame",{id, encodePlayMesh(asset->billboard.mid(24+i*stride,stride))});
            }
            record(out,"billboard",{spriteIds[object.asset],object.position.x(),object.position.y(),
                object.height,object.angle,asset->worldHeight*object.scale[0],
                asset->worldHeight*object.scale[1],asset->worldHeight*object.scale[2]});
            writeEvent(index,object.event);
            continue;
        }
        // Grid roads span 84 units. Their height triangles are ground, never walls.
        const bool road=stream && asset!=library.cend() && asset->cityRoad(object)
                        && object.event.trigger.isEmpty() && !targets.contains(object.id);
        if (asset == library.cend() || (!road && !asset->picoCalcMesh())) {
            error = QString("Object %1 (%2): %3").arg(index+1)
                .arg(asset == library.cend() ? object.asset : asset->name,
                     asset == library.cend() ? "Asset missing. Restore or replace it in this scene." :
                     asset->roadSurface() ? "PicoGTA roads need a City road segment and Game starts → Stream scenery." :
                     "Replace with a mesh or PWBB billboard for the PicoCalc target.");
            return false;
        }
        const QVector<quint16> *colors = nullptr;
        if (!asset->texture.isEmpty()) {
            auto &cached = baked[object.asset];
            if (cached.isEmpty()) {
                try {
                    author::require(asset->uv.size() == 24 * asset->faces.size(), "Missing or incomplete UV map.");
                    auto draft = author::Document::fromAsset(*asset);
                    author::colorsFromTexture(draft.mesh, draft.texture);
                    cached.reserve(draft.mesh.size());
                    for (const auto &triangle : std::as_const(draft.mesh)) cached.append(triangle.color);
                } catch (const QString &reason) {
                    error = QString("Object %1 (%2): Cannot bake texture. %3").arg(index+1).arg(asset->name, reason);
                    return false;
                }
            }
            colors = &cached;
        }
        // Keep local collision faces and compile world-space faces for the renderer.
        const auto rotation = object.orientation();
        const bool independent=page || movable.contains(object.id);
        QVector3D low,high;
        QByteArray packed;
        QDataStream faces(&packed, QIODevice::WriteOnly);
        faces.setByteOrder(QDataStream::LittleEndian);
        faces.setFloatingPointPrecision(QDataStream::SinglePrecision);
        for (int f = 0; f < asset->faces.size(); ++f) {
            const auto &face = asset->faces[f];
            const quint16 color = colors ? colors->at(f) : face.color;
            PlayFace worldFace{{}, color, (object.event.remove || targets.contains(object.id)) ? index : -1};
            for (int i = 0; i < 9; i += 3) {
                const auto point = playVertex(rotation,object.scale,face.v+i);
                if(!f && !i) low=high=point;
                else for(int axis=0;axis<3;++axis) {
                    low[axis]=qMin(low[axis],point[axis]);
                    high[axis]=qMax(high[axis],point[axis]);
                }
                worldFace.points[i/3] = point + QVector3D(object.position.x(), object.height, object.position.y());
                faces << point.x() << point.y() << point.z();
            }
            faces << color;
            if (!independent) geometry.append(worldFace);
        }
        if (independent) {
            if (!shapes.contains(packed)) {
                shapes.insert(packed,shapes.size());
                if(page && packed.size()>1024) writePageShape(out,low,high,packed);
                else record(out,"shape",{encodePlayMesh(packed)});
            }
            // The top bit in the packed page shape identifies a road.
            const int shape=shapes.value(packed) | (road ? 32768 : 0);
            if(page && scene.objects.size()>=pageDirectoryThreshold) {
                ++pendingPages;
                const float x=object.position.x(),z=object.position.y();
                auto &cell=cells[{road,{qFloor(x/pageCellPitch),qFloor(z/pageCellPitch)}}];
                QDataStream block(&cell,QIODevice::Append);
                block.setByteOrder(QDataStream::LittleEndian);
                block.setFloatingPointPrecision(QDataStream::SinglePrecision);
                block<<quint16(index)<<x<<z<<float(object.height)<<quint16(shape);
            } else record(out,page?"page":"actor",{object.position.x(),object.position.y(),object.height,shape});
        } else writeCollider(out,object.position.x(),object.position.y(),object.height,low,high,packed);
        writeEvent(index,object.event);
    }
    flushPages();
    for(auto it=cells.cbegin();it!=cells.cend();++it) {
        const auto &cell=it.value();
        QByteArray payload;
        constexpr int bytes=pageBlockCount*16;
        for(int at=0;at<cell.size();at+=bytes)
            payload+="#@block "+cell.mid(at,bytes).toBase64()+"\n";
        record(out,"cell",{it.key().first,it.key().second.first,it.key().second.second,cell.size()/16,payload.size()});
        out<<payload;
    }
    writePlayGeometry(out, geometry, scene.shadows);
    return true;
}

// A single parse tree for the full 3D runtime can exhaust the PicoCalc heap
// before start() runs. Compile the two shared libraries one block at a time.
// The inputs are bundled Qt resources only. Project data stays in JSON records.
static QByteArray stagedLibrary(const QByteArray &source) {
    QByteArray result;
    qsizetype start=0;
    while(start<source.size()) {
        // Both libraries use unindented, undecorated top-level functions.
        // Never split a function body, even when it exceeds the target size.
        constexpr qsizetype target=4096;
        qsizetype end=source.size();
        if(end-start>target) {
            auto boundary=source.lastIndexOf("\ndef ",start+target);
            if(boundary<=start) boundary=source.indexOf("\ndef ",start+target);
            if(boundary>start) end=boundary+1;
        }
        result+="\ncollect()\nexec(_unpack(b'"+qCompress(source.mid(start,end-start),9).toBase64()+"').decode())\n";
        start=end;
    }
    return result;
}

// Measure packed records after export. Avoid attributing the entire SD file
// (including comments and other rooms) to a single MicroPython parse tree.
static QStringList measureBudget(const QByteArray &app, const GamePackage::Build *game) {
    qint64 source=0,staged=0,largest=0,window=0,record=0,parts=0,peak=0;
    PlayGeometryCost render,largestRender;
    bool renderPayload=false;
    auto packed=[&](QByteArray text) {
        const auto header=QByteArray::fromBase64(text.left(8));
        if(header.size()<4) return qint64(0);
        const qint64 bytes=qFromBigEndian<quint32>(header.constData());
        largest=qMax(largest,bytes);
        qint64 w=32;
        while(w<bytes && w<32768) w*=2;
        window=qMax(window,w);
        return bytes;
    };
    qint64 offset=0,toneBytes=0,roomBytes=0;
    QMap<qint64,int> sizes;
    bool tileMap=false;
    const QByteArray prefix="exec(_unpack(b'";
    for(const auto &line:app.split('\n')) {
        const auto pos=offset;
        offset+=line.size()+1;
        if(line.startsWith("#@tile ")) {tileMap=true;continue;}
        if(!line.startsWith("#@")) {
            source+=line.size();
            if(line.startsWith(prefix)) staged+=packed(line.mid(prefix.size()));
            continue;
        }
        record=qMax<qint64>(record,line.size());
        QJsonArray mappedRules;
        if(line.startsWith("#@map ")) {
            mappedRules=QJsonDocument::fromJson(line.mid(6)).object()["rules"].toArray();
            if(mappedRules.isEmpty())continue;
        } else if(line.startsWith("#@flow ")) {
            mappedRules=QJsonDocument::fromJson(QByteArray::fromBase64(line.mid(7))).object()["rules"].toArray();
            if(mappedRules.isEmpty())continue;
        }
        const auto tag=line.left(line.indexOf(' '));
        if(tag=="#@clip") {
            sizes[pos]=QJsonDocument::fromJson(line.mid(7)).array().at(0).toString().toUtf8().size();
            toneBytes+=sizes[pos];
        } else if(tag=="#@rules" || !mappedRules.isEmpty()) {
            QSet<int> loaded;
            qint64 bytes=0;
            for(auto value:mappedRules.isEmpty()?QJsonDocument::fromJson(line.mid(8)).array():mappedRules) {
                const auto row=value.toArray();
                for(int i=3;i+1<row.size();i+=2)if(room_audio::toneAction(row[i].toString())) {
                    const auto clip=row[i+1];
                    if(clip.isDouble())loaded.insert(clip.toInt());
                    else if(!clip.toString().startsWith("arg.")) {
                        const int count=clip.toString().toUtf8().size();
                        toneBytes+=count;
                        bytes+=count;
                    }
                }
            }
            for(int key:loaded)bytes+=sizes.value(key);
            roomBytes=qMax(roomBytes,bytes);
        }
        if(tag=="#@start") {parts=0;render={};renderPayload=false;}
        if(tag=="#@nodes") {
            render.nodes=QJsonDocument::fromJson(line.mid(8)).array().at(0).toInteger();
            renderPayload=true;
        }
        if(line=="#@end" && render.directory()+render.cache>largestRender.directory()+largestRender.cache)
            largestRender=render;
        if(tag=="#@batch") {
            const auto bytes=packed(QJsonDocument::fromJson(line.mid(8)).array().last().toString().toLatin1());
            if(renderPayload) render.addBatch(bytes);
            parts+=bytes+48;
            peak=qMax(peak,parts+render.nodes*112);
        } else if(tag=="#@chunk" || tag=="#@shape" || tag=="#@land" || tag=="#@frame" || tag=="#@heights") {
            packed(QJsonDocument::fromJson(line.mid(tag.size()+1)).array().last().toString().toLatin1());
        }
    }
    const bool compiled=game && game->extension==".mpy";
    QStringList report;
    if(game) {
        report<<QString("Player %1 · %2 bytes · SD data %3 bytes").arg(game->extension).arg(game->module.size()).arg(game->data.size());
        if(!compiled) report<<"mpy-cross not found · exporting source. Install mpy-cross for lower startup memory.";
    }
    if(!compiled) report<<QString("MicroPython parser input · %1 bytes including packed literals · %2 staged source bytes").arg(source).arg(staged);
    report<<"Automatic storage streaming · active without PSRAM or below 512 KiB free heap";
    if(tileMap) report<<"Tile map stays in memory · streaming caches up to 16 sprite frames";
    else {
        report<<QString("Largest room record %1 bytes · largest inflate buffer %2 · window up to %3").arg(record).arg(largest).arg(window);
        if(largestRender.nodes || largestRender.batches)
            report<<QString("Largest streamed static geometry · %1 partitions · %2 render batches · estimated directory %3 bytes · cache up to %4 bytes")
                .arg(largestRender.nodes).arg(largestRender.batches).arg(largestRender.directory()).arg(largestRender.cache);
        if(peak) report<<QString("Static geometry and collision without streaming · up to %1 bytes per room before native overhead · streaming reads at most %2 triangles per batch").arg(peak).arg(playBatchFaces);
    }
    const auto temporary=qMax(record,qMax(window,largest));
    if(compiled && temporary) report<<QString("Precompiled · largest estimated temporary data block %1 bytes").arg(temporary);
    if(!compiled) report<<QString("Planning allowance · parser %1 bytes · largest temporary block %2 bytes").arg(source*2).arg(temporary);
    if(app.contains("|T1|") || (game && game->data.contains("|T1|")))
        report<<QString("Arrangement limits per clip · %1 events · %2 bytes · %3 patterns · %4 positions · 180 seconds")
                .arg(score::maxEvents).arg(score::maxBytes).arg(score::maxPatterns).arg(score::maxSlots);
    if(toneBytes)report<<QString("Room rule tones · SD payload %1 bytes · up to %2 bytes per room before object overhead · streamed on playback").arg(toneBytes).arg(roomBytes);
    if(qMax(record,largest)>=8192 || (!compiled && source*2>196608))
        report<<"Memory risk · large contiguous allocations can fail even with free heap. Use Test Installed Game.";
    return report;
}

QStringList runtimeBudget(const QByteArray &app) {
    return measureBudget(app,nullptr);
}

// Saved SD actors are indexed by room and object order. Account for all
// gameplay dependencies while allowing cosmetic edits and runtime rebuilds.
QByteArray saveSchema(const PlayWorld &world,const Library &library) {
    if (world.rooms.value(world.entry).tiles) {
        QJsonArray schema{"tile-slot-1"};
        for (auto it=world.rooms.cbegin();it!=world.rooms.cend();++it)
            if (it->tiles) schema.append(QJsonArray{it.key(),it->tiles->saveSchema()});
        return QCryptographicHash::hash(QJsonDocument(schema).toJson(QJsonDocument::Compact),QCryptographicHash::Sha256).toHex();
    }
    // Imported keys include textures and editor metadata. Hash collision
    // geometry once so baking identical triangles keeps existing saves.
    QMap<QString,QString> geometry;
    auto assetShape=[&](const QString &key) {
        if(!key.startsWith("import-")) return key;
        if(geometry.contains(key)) return geometry.value(key);
        const auto asset=library.constFind(key);
        if(asset==library.cend() || (!asset->picoCalcMesh() && !asset->roadSurface())) return key;
        QByteArray packed;
        QDataStream out(&packed,QIODevice::WriteOnly);
        out.setFloatingPointPrecision(QDataStream::SinglePrecision);
        for(const auto &face:asset->faces) for(float coordinate:face.v) out<<coordinate;
        geometry[key]=QString::fromLatin1(QCryptographicHash::hash(packed,QCryptographicHash::Sha256).toHex());
        return geometry.value(key);
    };
    auto flow=world.flow;
    for(auto i=flow.begin();i!=flow.end();++i) {
        auto node=i.value().toObject();
        node.remove("x");node.remove("y");i.value()=node;
    }
    QJsonArray schema{"room-slot-2",world.entry,flow};
    for(auto it=world.rooms.cbegin();it!=world.rooms.cend();++it) {
        if(it->tiles) {
            schema.append(QJsonArray{it.key(),it->tiles->saveSchema()});
            continue;
        }
        QJsonArray objects,rows;
        for(const auto &o:it->objects) {
            auto event=o.event.json();
            for(auto key:{"message","otherwise","prompt","sound"}) event.remove(key);
            objects.append(QJsonArray{o.terrain ? QString::fromLatin1(o.terrainGridKey().toHex()) : o.placement ? QString("city") : o.id.toString(),assetShape(o.asset),
                o.position.x(),o.position.y(),o.height,o.angle,o.rotationX,o.rotationZ,
                o.scale[0],o.scale[1],o.scale[2],event});
        }
        for(auto v:it->rules) {
            auto row=v.toArray();
            for(int i=3;i<row.size();i+=2)
                if(row[i]=="message" || row[i]=="sound") row[i+1]="";
            rows.append(row);
        }
        schema.append(QJsonArray{it.key(),objects,rows,it->arena ? it->arena->json() : QJsonObject()});
    }
    return QCryptographicHash::hash(QJsonDocument(schema).toJson(QJsonDocument::Compact),QCryptographicHash::Sha256).toHex();
}

static QByteArray playerSource(const PlayWorld &world, const Library &library, QString &error,
                               QStringList *bakedAssets, QByteArray *data, bool compile) {
    // A mixed build uses the 3D writer for meshes and the flow writer for
    // individual tile maps, regardless of which level Game Start reaches first.
    if(!world.flow.isEmpty() && world.rooms.value(world.entry).tiles) {
        for(auto i=world.rooms.cbegin();i!=world.rooms.cend();++i)if(!i->tiles && i->adventure.isEmpty()) {
            auto host=world;
            host.entry=i.key();
            return playerSource(host,library,error,bakedAssets,data,compile);
        }
    }
    if (bakedAssets) bakedAssets->clear();
    const auto entry = world.rooms.constFind(world.entry);
    if (entry == world.rooms.cend()) { error = "Missing opening scene."; return {}; }
    error=game_input::validate(world.target.inputs);
    if(!error.isEmpty()) return {};
    // Named inputs and adventure walking both need matching key releases.
    bool namedInputs=!world.target.inputs.isEmpty() || !world.adventureManifest.isEmpty();
    for(const auto &room:world.rooms) {
        const auto &rules=room.tiles ? room.tiles->rules : room.rules;
        for(const auto &rule:rules)
            if(usesAction(rule.toArray(),"bind")) {namedInputs=true;break;}
        if(namedInputs) break;
    }
    QByteArray keyboard;
    if(std::any_of(world.rooms.cbegin(),world.rooms.cend(),[](const Scene &r){return r.tiles && !r.tiles->beatmap.isEmpty();})) {
        namedInputs=true;
        QFile player(":/scene/beat_player.py");
        if(!player.open(QIODevice::ReadOnly)){error=player.errorString();return {};}
        keyboard="\n"+player.readAll()+"\n";
    }
    if(namedInputs) {
        QFile adapter(":/scene/picocalc_keys.py");
        if(!adapter.open(QIODevice::ReadOnly)) {error=adapter.errorString();return {};}
        keyboard+=adapter.readAll();
    }
    // Append after the offset tables so a save cannot address a different
    // build's prop indices, even when two exported apps have the same size.
    auto identified=[&](QByteArray bytes) {
        if (bytes.isEmpty()) return bytes;
        const auto &screen=world.target.display;
        bytes+=data ? "\n_DATA_FILE = __file__.rsplit('.', 1)[0] + '.dat'\n" : "\n_DATA_FILE = __file__\n";
        bytes+="\n# "+world.target.label().toUtf8()+"\n";
        bytes+=game_input::playerProfiles(world.target.inputs);
        bytes+=keyboard;
        bytes+="TARGET_BOARD = "+QByteArray::number(world.target.automatic ? -1 : screen.id)+"\n";
        bytes+="TARGET_GRAYS = "+QByteArray::number(world.target.colors)+"\n";
        bytes+="TARGET_SIZE = "+(world.target.automatic ? QByteArray("None") :
            "("+QByteArray::number(screen.width)+", "+QByteArray::number(screen.height)+")")+"\n";
        bytes+="\nSAVE_ID = '"+saveSchema(world,library)+"'\n";
        return bytes;
    };
    QFile chime(":/scene/game_chime.py");
    if (!chime.open(QIODevice::ReadOnly)) { error = chime.errorString(); return {}; }
    QFile logic(":/scene/gameplay.py");
    if (!logic.open(QIODevice::ReadOnly)) { error=logic.errorString(); return {}; }
    QFile slot(":/scene/save_slot.py");
    if (!slot.open(QIODevice::ReadOnly)) { error=slot.errorString(); return {}; }
    const auto rules=slot.readAll()+"\n"+logic.readAll();
    bool tileProfile=false;
    for(const auto &room:world.rooms) if(room.tiles)
        for(const auto &row:room.tiles->rules)tileProfile|=usesAction(row.toArray(),"profile");
    if (entry->tiles) {
        error = entry->tiles->playError();
        if (!error.isEmpty()) { error.prepend(world.entry + ": "); return {}; }
        QFile player(":/scene/tile_app.py");
        if (!player.open(QIODevice::ReadOnly)) { error = player.errorString(); return {}; }
        auto app=player.readAll()+"\n"+chime.readAll()+"\n"+rules;
        if(tileProfile) {
            QFile timing(":/scene/frame_profile.py");
            if(!timing.open(QIODevice::ReadOnly)) {error=timing.errorString();return {};}
            app+="\n"+timing.readAll();
        }
        if (!world.flow.isEmpty()) {
            app.replace("Center to restart","Center to continue");
            flow::appendPlayer(app,data ? *data : app,world,error);
        } else {
            app+="\n";
            auto &records=data ? *data : app;
            const auto clips=room_audio::writeClips(records,world);
            const auto map=QJsonDocument(writeTileData(records,*entry->tiles,clips)).toJson(QJsonDocument::Compact);
            if(data) {
                *data+="#@map ";
                const auto offset=QByteArray::number(data->size());
                *data+=map;
                return identified(app)+"with open(_DATA_FILE, 'rb') as _map:\n    _map.seek("+offset+")\n    GAME = json.load(_map)\ndel _map\n";
            }
            app+="\nGAME = json.loads(a2b_base64(b'"+map.toBase64()+"'))\n";
        }
        return identified(app);
    }
    error = checkPlayerStarts(world, library, true);
    if (!error.isEmpty()) return {};
    QFile runtime(":/scene/picocalc_app.py");
    if (!runtime.open(QIODevice::ReadOnly)) { error = runtime.errorString(); return {}; }
    QFile actors(":/scene/actors.py");
    if (!actors.open(QIODevice::ReadOnly)) {error=actors.errorString();return {};}
    QByteArray app = runtime.readAll() + "\n" + chime.readAll();
    bool extended=false,profile=tileProfile,adventure=false,sensors=false;
    const QStringList tools{"cutscene","cameraPath","machine","notify","invoke","avatar","box","body","leap","rig","particles","panel"};
    for(const auto &room:world.rooms) for(auto v:room.rules) {
        const auto row=v.toArray();
        sensors|=row[0].toString().startsWith("watch:");
        adventure|=usesAction(row,"cutscene") || usesAction(row,"lob") || usesAction(row,"guard") || usesAction(row,"timeline") || usesAction(row,"cameraPath");
        profile|=usesAction(row,"profile");
        for(int i=3;i<row.size();i+=2) extended|=tools.contains(row[i].toString());
    }
    const bool hasArena=std::any_of(world.rooms.cbegin(),world.rooms.cend(),[](const Scene &s){return s.arena.has_value();});
    // Even a plain 3D game imports both libraries. Loading their full parse
    // trees together can exhaust the Pico 2 W heap before start() runs.
    // Bytecode must include the libraries themselves, never an exec of
    // compressed source that would still invoke the parser on the board.
    auto includeLibrary=[compile](const QByteArray &source) {
        return compile ? "\n"+source+"\n" : stagedLibrary(source);
    };
    app+=includeLibrary(rules);
    app+=includeLibrary(actors.readAll());
    app+="\ncollect()\n";
    if(sensors) {
        QFile extra(":/scene/prop_triggers.py");
        if(!extra.open(QIODevice::ReadOnly)) {error=extra.errorString();return {};}
        app+=includeLibrary(extra.readAll());
    }
    if(adventure) {
        QFile extra(":/scene/adventure.py");
        if(!extra.open(QIODevice::ReadOnly)) {error=extra.errorString();return {};}
        app+=includeLibrary(extra.readAll());
    }
    if(profile) {
        QFile timing(":/scene/frame_profile.py");
        if(!timing.open(QIODevice::ReadOnly)) {error=timing.errorString();return {};}
        app+=includeLibrary(timing.readAll());
    }
    if(extended) {
        QFile extra(":/scene/room_tools.py");
        if(!extra.open(QIODevice::ReadOnly)) {error=extra.errorString();return {};}
        app+=includeLibrary(extra.readAll());
    }
    // Change the prompt before computing byte offsets into the self-contained SD app.
    if (!world.flow.isEmpty()) app.replace("Center to play again","Center to continue");
    if (hasArena) {
        QFile arena(":/scene/arena.py");
        if (!arena.open(QIODevice::ReadOnly)) { error=arena.errorString(); return {}; }
        app += "\n" + arena.readAll();
    }
    app+="\n";
    auto &records=data ? *data : app;
    const auto clips=room_audio::writeClips(records,world);
    QTextStream out(&records, QIODevice::Append);
    BakedColors baked;
    QJsonObject offsets;
    bool sound = hasArena;
    for (auto room = world.rooms.cbegin(); room != world.rooms.cend(); ++room) {
        if(!room->adventure.isEmpty() || room->tiles) continue;
        out.flush();
        offsets[room.key()] = records.size();
        for (const auto &row : room->rules) if (usesAction(row.toArray(),"cutscene") || usesAction(row.toArray(),"chime") || usesAction(row.toArray(),"sound") || usesAction(row.toArray(),"music") || usesAction(row.toArray(),"musicOnce") || usesAction(row.toArray(),"queueMusic") || usesAction(row.toArray(),"soundIdle")) sound=true;
        for (const auto &obj : room->objects)
            if (!obj.event.trigger.isEmpty() && obj.event.sound) sound = true;
        if (!writeRoom(out,room.value(),library,baked,clips,error)) { error.prepend(room.key() + ": "); return {}; }
        out << "#@end\n";
    }
    for(auto stage=world.sets.cbegin();stage!=world.sets.cend();++stage) {
        out.flush();
        offsets["@set/"+stage.key()]=records.size();
        if(!writeRoom(out,stage.value(),library,baked,clips,error)){error.prepend(stage.key()+": ");return {};}
        out << "#@end\n";
    }
    const QJsonArray settings{world.entry,world.hud.json(),offsets,sound};
    out.flush();
    app+="ENTRY, HUD, ROOMS, HAS_CHIME = json.loads(a2b_base64(b'"+
         QJsonDocument(settings).toJson(QJsonDocument::Compact).toBase64()+"'))\n";
    if (bakedAssets) {
        for (auto it = baked.cbegin(); it != baked.cend(); ++it)
            bakedAssets->append(library.constFind(it.key())->name);
    }
    flow::appendPlayer(app,records,world,error);
    return identified(app);
}

QByteArray buildPicoCalcApp(const PlayWorld &world,const Library &library,QString &error,QStringList *bakedAssets) {
    return playerSource(world,library,error,bakedAssets,nullptr,false);
}

GamePackage::Build buildGame(const PlayWorld &world,const Library &library,QString &error,
                             QStringList *bakedAssets,bool singleFile) {
    GamePackage::Build game;
    const auto compiler=singleFile ? QString() : GamePackage::findTool("mpy-cross");
    // The host runs regular 3D or tile levels. Adventure levels own their
    // renderer and a separate offset directory in the same SD data file.
    if(!world.adventureManifest.isEmpty()) {
        if(singleFile || world.flow.isEmpty()) {error="Use Package Game from an adventure room or connect it in Game Flow.";return {};}
        if(!world.target.automatic && world.target.display.id!=3) {error="Adventure levels require a 320 × 320 PicoCalc target.";return {};}
        auto host=world;
        for(auto it=host.rooms.cbegin();it!=host.rooms.cend();++it)
            if(it->adventure.isEmpty()) {host.entry=it.key();break;}
        game.module=playerSource(host,library,error,bakedAssets,&game.data,!compiler.isEmpty());
        if(error.isEmpty()) error=king::appendRuntime(game.module,game.data,world.adventureManifest,world.liveAdventure);
    } else game.module=playerSource(world,library,error,bakedAssets,singleFile ? nullptr : &game.data,!compiler.isEmpty());
    if(error.isEmpty() && (game.module.isEmpty() || (!singleFile && game.data.isEmpty())))
        error="Missing game player or SD data.";
    if(!error.isEmpty()) return {};
    if(!compiler.isEmpty()) {
        error=GamePackage::compilePlayer(game,compiler);
        if(!error.isEmpty())return {};
    }
    if(!world.flow.isEmpty())game.checkpointSchema=checkpoint::schema(world);
    game.budget=singleFile ? runtimeBudget(game.module) :
        measureBudget(game.extension==".mpy" ? game.data : game.data+"\n"+game.module,&game);
    return game;
}

QByteArray buildPicoCalcApp(const Scene &scene, const Library &library, QString &error) {
    PlayWorld world;
    Library assets = library;
    error = loadPlayWorld({}, {}, scene, {}, scene, assets, world);
    if (!error.isEmpty()) return {};
    return buildPicoCalcApp(world, library, error);
}
