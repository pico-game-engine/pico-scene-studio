#pragma once

QJsonObject Editor::cityMcp(const QString &name,const QJsonObject &args,const QString &root) {
    using namespace pico_studio;
    using studio_mcp::error;
    using Obj=QJsonObject;
    using Arr=QJsonArray;
    const bool preview=args["preview"].toBool();
    auto missingModels=[&](const Library &models) {
        Arr missing;
        for(const auto &file:cityFiles(QDir())) {
            auto model=QFileInfo(file).completeBaseName();
            if(model=="road-flat-hill-0") model.chop(2);
            if(std::none_of(models.cbegin(),models.cend(),[&](const Asset &a){return !a.mesh.isEmpty() && a.name==model;}))
                missing.append(model);
        }
        return missing;
    };
    if(name=="city.import") {
        const auto folder=studio_mcp::path(root,args["path"].toString());
        QDir dir(folder);
        if(folder.isEmpty() || !dir.exists()) return error("Choose a workspace folder of city models.");
        for(const auto &f:dir.entryInfoList(QDir::AllEntries|QDir::Hidden|QDir::System|QDir::NoDotAndDotDot))
            if(f.isSymLink() || (!f.isFile() && !f.isDir())) return error("Use a folder without symbolic links or special files.");
        for(int i=0;i<4;++i)
            if(!QFileInfo(dir.filePath(QString("road-flat-hill-%1.sprite3d").arg(i))).isFile())
                return error("Include all four road-flat-hill models.");
        auto updated=library;
        QStringList issues,warnings;
        const auto keys=importAssets(cityFiles(dir),updated,issues,&warnings,false);
        if(!issues.isEmpty()) return error(issues.join('\n'));
        Library imported;
        for(const auto &key:keys) imported.insert(key,updated.value(key));
        if(!missingModels(imported).isEmpty()) return error("Expected all eight city models including the combined hill.");
        if(!preview) {
            for(const auto &key:keys)
                if(assets->removed.contains(key)) return error("Restore the removed model before importing.");
            if(args["saveToLibrary"].toBool()) for(const auto &key:keys) {
                QString issue;
                if(!storeAsset(updated.value(key),library,issue)) return error(issue);
            }
            library=std::move(updated);
            refreshAssets(keys.first());
        }
        return {{"assets",Arr::fromStringList(keys)},{"warnings",Arr::fromStringList(warnings)},{"revision",revision}};
    }
    const auto available=assets->available(library);
    if(name=="city.inspect") {
        Arr placements;
        const auto missing=missingModels(available);
        for(const auto &o:std::as_const(scene.objects)) if(o.placement) {
            const auto &p=*o.placement;
            const bool road=p.kind==GridKind::Road;
            Obj item{{"id",o.id.toString(QUuid::WithoutBraces)},{"asset",o.asset},{"col",p.col},{"row",p.row},
                     {"choice",p.choice},{"kind",road?"road":"lot"}};
            if(road) item["axis"]=p.index?"X":"Z";
            else item["lot"]=p.index+1;
            placements.append(item);
        }
        return {{"placements",placements},{"missing",missing},{"revision",revision},
            {"roadChoices",Arr{"PicoGTA default","Straight","Bend (+)","Bend (−)","Hill"}},
            {"lotChoices",Arr{"PicoGTA default","House","Shop","Office","Warehouse","Garage"}}};
    }
    if(name=="city.full") {
        if(!preview && (!args["confirm"].toBool() || isWindowModified()))
            return error("Save edits and use confirm=true to open the full city.");
        Scene world;
        const auto issue=generateCityWorld(world,available);
        if(!issue.isEmpty()) return error(issue);
        const auto count=world.objects.size();
        if(!preview) replaceCity(std::move(world));
        return {{"objects",count},{"revision",revision}};
    }
    if(scene.tiles || scene.arena) return error("Choose a 3D layout for city placement.");
    const auto kind=args["kind"].toString(),axis=args["axis"].toString();
    const bool road=kind=="road",block=kind=="block";
    if(!road && !block && kind!="lot") return error("Choose road, lot or block.");
    if((road && axis!="X" && axis!="Z") || (!road && args.contains("axis")) ||
       ((road || block) && args.contains("lot")) || (block && (args.contains("choice") || args.contains("id"))))
        return error("Supply an axis for a road, a lot number for a building or just coordinates for a block.");
    const int lot=args["lot"].toInt();
    if(kind=="lot" && (lot<1 || lot>20)) return error("Choose lot 1–20.");
    CityPlacement p{road?GridKind::Road:GridKind::Lot,args["col"].toInt(99),args["row"].toInt(99),
                    road?int(axis=="X"):block?0:lot-1,args["choice"].toInt()};
    int index=-1,last=-1;
    if(args.contains("id")) {
        index=scene.objectIndex(QUuid(args["id"].toString()));
        if(index<0 || !scene.objects.at(index).selectable() || !scene.objects.at(index).placement ||
           scene.objects.at(index).placement->kind!=p.kind) return error("Choose an unlocked placement of the same kind.");
    }
    Scene updated=scene;
    auto issue=placeCity(updated,available,p,block,index,last);
    if(!issue.isEmpty()) return error(issue);
    Obj result{{"added",updated.objects.size()-scene.objects.size()},{"objects",updated.objects.size()}};
    if(last>=0) {
        Arr affected;
        auto issue=gradePlacement(updated,index<0 ? scene.objects.size() : index,
                                  index<0 ? updated.objects.size() : index+1,affected);
        if(!issue.isEmpty()) return error(issue);
        result["terrainChanges"]=affected;
        result["id"]=updated.objects.at(last).id.toString(QUuid::WithoutBraces);
        if(!preview) applyCity(std::move(updated),last,block);
    }
    result["revision"]=revision;
    return result;
}
