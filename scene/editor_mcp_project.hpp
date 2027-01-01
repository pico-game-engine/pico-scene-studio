#pragma once
#include "play_collision.hpp"

QJsonObject Editor::projectTool(const QString &name,const QJsonObject &args,const QString &root) {
    using namespace studio_mcp;
    using Obj=QJsonObject;
    using Arr=QJsonArray;
    const bool preview=args["preview"].toBool();
    const bool overwrite=args["overwrite"].toBool();
    const auto current=project.isEmpty()?QString():relativeProjectScene(project,file);
    const auto folder=QFileInfo(project).absoluteDir();
    if(name=="project.boards") {
        Arr boards;
        for(const auto &b:gameDisplays) boards.append(Obj{{"id",b.id},{"name",QString::fromUtf8(b.name)},
            {"width",b.width},{"height",b.height},{"round",b.round},{"grayLevels",b.levels},{"previewOnly",b.id==22}});
        return {{"boards",boards},{"desktopKeys",Arr::fromStringList(game_input::keys(true).keys())},
                {"deviceKeys",Arr::fromStringList(game_input::keys(false).keys())}};
    }
    if(name=="project.inspect" && project.isEmpty()) {
        return {{"revision",revision},{"standalone",true},{"rooms",Arr{}},{"currentRoom",""},
                {"explorer",explorer->inspect(scene,library,{})}};
    }
    Obj header;
    if(!project.isEmpty()) {
        QFile manifest(path(root,project));
        if(!manifest.open(QIODevice::ReadOnly) || manifest.size()>flow::manifestLimit)
            return error("Cannot read the workspace project.");
        header=QJsonDocument::fromJson(manifest.readAll()).object();
        if(header["version"]!=1) return error("Invalid project manifest.");
    } else if(name!="build.budget" && name!="game.settings") return error("Open a workspace project first.");
    auto settings=game_input::readSettings(header["game"].toObject());
    settings["appId"]=GamePackage::projectApp(project,settings,!header.contains("flow") &&
        (settings["king"].toBool() || settings["adventure"].toBool()));
    if(name=="project.organize") {
        Obj result;
        if(args["operation"]=="closeTab") {
            auto room=args["room"].toString();
            if(room==current || !explorer->openTabs().contains(room))return error("Choose an inactive open tab.");
            if(!preview && !args["confirm"].toBool())return error("Confirm closing this tab.");
            if(!preview)explorer->closeTab(room);
            return {{"tabs",Arr::fromStringList(explorer->openTabs())},{"preview",preview},{"revision",revision}};
        }
        auto issue=explorer->organize(args,result);
        if(!issue.isEmpty())return error(issue);
        result["revision"]=revision;
        return result;
    }
    if(name=="project.settings") {
        const auto before=settings.value("inputs").toObject();
        auto issue=mergeProjectSettings(settings,args["settings"].toObject());
        if(!issue.isEmpty()) return error(issue);
        const auto review=game_input::review(project,before,settings.value("inputs").toObject());
        if(!preview) {
            if(!overwrite) return error("Saving Project Settings requires overwrite=true.");
            issue=writeManifest(project,"game",settings);
            if(!issue.isEmpty()) return error(issue);
        }
        return {{"settings",settings},{"inputReview",Arr::fromStringList(review)},
                {"display",GameTarget::read(settings).display.label()},{"revision",revision}};
    }
    if(name=="game.settings") {
        if(scene.tiles) return error("Open a 3D room for Game Settings.");
        auto hud=scene.hud;
        auto arena=scene.arena;
        if(header.contains("hud") && !ItemIndicator::read(header["hud"].toObject(),hud))
            return error("Invalid project HUD.");
        if(args.contains("hud") && args.contains("arena")) return error("Edit HUD and Arena separately.");
        if(args.contains("hud")) {
            auto patch=args["hud"].toObject();
            if(!ItemIndicator::read(patch,hud) || patch.size()!=2) return error("Supply an item and a valid HUD corner.");
            hud.item=hud.item.trimmed();
            if(!preview) {
                if(!project.isEmpty() && !overwrite) return error("Saving the project HUD requires overwrite=true.");
                auto issue=applyHud(hud);
                if(!issue.isEmpty()) return error(issue);
                nodeEditor->reload();
            }
        }
        if(args.contains("arena")) {
            if(!arena) return error("Open an Arena level first.");
            const auto a=args["arena"].toObject();
            if(!ArenaRules::read(a,*arena))
                return error("Use enemyHP 2–20, shield 1–50, interval 500–10000, cooldown 50–5000, damage 1–20, magazine 0–99 and reload 100–10000. Times in ms.");
            if(!preview && arena->json()!=scene.arena->json()) {
                commitGameplay(scene.rules,scene.nodeLayout,arena);
                nodeEditor->reload();
            }
        }
        Obj result{{"hud",hud.json()},{"projectHud",!project.isEmpty()},{"revision",revision}};
        if(arena) result["arena"]=arena->json();
        return result;
    }
    if(name=="project.asset_read") {
        QJsonValue value;
        auto issue=project_assets::Store(folder).read(args["id"].toString(),value);
        if(!issue.isEmpty()) return error(issue);
        Obj result{{"id",args["id"]},{"value",value},{"revision",revision}};
        if(value.toObject().contains("mesh")) {
            Asset model;
            if(unpackAsset(value.toObject(),model,issue) && model.picoCalcMesh()) {
                result["asset"]=model.key();
                result["recipe"]=author::Document::fromAsset(model).generator;
            }
        }
        return result;
    }
    if(name=="play.project") {
        auto assets=library;
        PlayWorld world;
        auto issue=flow::load(project,file,scene,assets,world,nodeEditor->flowEditor->draft());
        if(issue.isEmpty()) issue=checkPlayerStarts(world,assets,true);
        if(!issue.isEmpty()) return error(issue);
        const auto entry=world.entry;
        projectPlayer=flow::startSession(this,std::move(world),std::move(assets));
        connect(projectPlayer,&QDialog::finished,this,[this]{projectPlayer=nullptr;refreshHealth();});
        return {{"playing",true},{"entry",entry},{"revision",revision}};
    }
    auto rooms=project.isEmpty()?QStringList{}:projectScenes(project);
    if(name=="project.inspect") {
        QList<project_assets::Entry> records;
        auto issue=project_assets::Store(folder).inspect(rooms,records);
        if(!issue.isEmpty()) return error(issue);
        Arr data;
        for(const auto &r:records) data.append(Obj{{"id",r.id},{"path",r.path},{"kind",r.kind},
            {"name",r.name},{"issue",r.issue},{"parents",Arr::fromStringList(r.parents)},{"duplicate",r.duplicate},{"uses",Arr::fromStringList(r.uses)}});
        Obj result{{"rooms",Arr::fromStringList(rooms)},{"sharedGraph",header["sharedGraph"].toObject()},{"settings",settings},{"assets",data},
            {"revision",revision},{"currentRoom",current},{"openingRoom",header["openingScene"]},
            {"flowConfigured",header.contains("flow")},{"sharedAssets",!project_assets::projectId(project).isEmpty()}};
        if(!explorer->matches(rooms,header))updateRooms();
        result["explorer"]=explorer->inspect(scene,library,explorerFlow(),&records);
        if(kingWorkspace && !king::usesFlow(project)) {
            result["adventure"]=header["game"].toObject()["king"].toBool()?"king":"adventure";
            result["entry"]=header["openingScene"];
            auto stats=king::overview(project,scene.adventure,{header["openingScene"].toString()});
            result["adventureStats"]=stats;
            result["unreachable"]=stats["unreachable"];
            return result;
        }
        PlayWorld world;
        auto assets=library;
        issue=flow::load(project,file,scene,assets,world);
        if(issue.isEmpty()) {
            result["entry"]=world.entry;
            for(const auto &room:world.rooms.keys()) rooms.removeAll(room);
            result["cutsceneSets"]=Arr::fromStringList(world.sets.keys());
            for(const auto &room:world.sets.keys())rooms.removeAll(room);
            result["unreachable"]=Arr::fromStringList(rooms);
            if(!world.adventureManifest.isEmpty()) {
                auto stats=king::overview(project,scene.adventure,world.rooms.keys()+world.sets.keys());
                result["adventureStats"]=stats;
                result["unreachable"]=stats["unreachable"];
            }
            issue=checkPlayerStarts(world,assets,true);
        }
        if(!issue.isEmpty()) result["playError"]=issue;
        return result;
    }
    if(name=="build.budget") {
        Arr report;
        if(!rooms.contains(current)) rooms.prepend(current);
        for(const auto &room:rooms) {
            Scene level;
            auto assets=library;
            QString issue;
            if(room==current) level=scene;
            else issue=readSceneFile(folder.filePath(room),assets,level);
            Obj row{{"room",room}};
            if(!issue.isEmpty()) row["error"]=issue;
            else if(level.tiles) row["note"]="Use Check Game Compatibility for tile maps.";
            else {
                row["details"]=Arr::fromStringList(resourceBudget(level,assets,nullptr,&row));
            }
            report.append(row);
        }
        return {{"rooms",report},{"revision",revision}};
    }
    if(name!="world.inspect" && name!="world.update") return error("Unknown project operation.");
    if(scene.tiles || scene.arena || !rooms.contains(current)) return error("Open a 3D room first.");
    auto draft=scene;
    Obj links;
    Arr skipped;
    for(const auto &room:rooms) {
        if(room==current) continue;
        Scene other;
        auto assets=library;
        if(!readSceneFile(folder.filePath(room),assets,other).isEmpty()) {skipped.append(room);continue;}
        if(other.tiles || other.arena) continue;
        Arr exits;
        for(const auto &o:other.objects) if(!o.event.destination.isEmpty()) exits.append(o.event.destination);
        links[room]=exits;
    }
    if(name=="world.update") {
        if(args.contains("door")!=args.contains("destination")) return error("Supply both door and destination.");
        if(args.contains("door")) {
            const auto destination=args["destination"].toString();
            const int i=draft.objectIndex(QUuid(args["door"].toString()));
            if(!worldDoor(draft,i)) return error("Choose a door from world.inspect.");
            if(!destination.isEmpty() && !links.contains(destination)) return error("Choose another 3D room.");
            setDoorDestination(draft.objects[i].event,destination);
        } else if(!args.contains("x") && !args.contains("z") && !args.contains("heading"))
            return error("Provide a door or player start.");
        draft.spawn={args["x"].toDouble(scene.spawn.x()),args["z"].toDouble(scene.spawn.y())};
        draft.heading=args["heading"].toDouble(scene.heading);
        if(qAbs(draft.spawn.x())>worldRadius || qAbs(draft.spawn.y())>worldRadius || qAbs(draft.heading)>360)
            return error("Player start is outside the map or heading exceeds 360 degrees.");
        auto issue=playerStartError(draft,library);
        if(!issue.isEmpty()) return error(issue);
        if(!preview && serialize(draft,library)!=serialize(scene,library)) applyWorldMap(draft);
    }
    Arr doors,exits;
    for(int i=0;i<draft.objects.size();++i) {
        const auto &o=draft.objects[i];
        if(!o.event.destination.isEmpty()) exits.append(o.event.destination);
        if(worldDoor(draft,i)) doors.append(Obj{{"id",o.id.toString(QUuid::WithoutBraces)},{"asset",o.asset},
            {"name",o.instanceName},{"destination",o.event.destination}});
    }
    links[current]=exits;
    return {{"currentRoom",current},{"links",links},{"skipped",skipped},{"doors",doors},
            {"x",draft.spawn.x()},{"z",draft.spawn.y()},{"heading",draft.heading},{"revision",revision}};
}
