#pragma once

QJsonObject Editor::terrainTool(const QString &name,const QJsonObject &args) {
    using studio_mcp::error;
    using Obj=QJsonObject;
    using Arr=QJsonArray;
    const bool preview=args["preview"].toBool();
    const int i=args.contains("id")?scene.objectIndex(QUuid(args["id"].toString())):-1;
    if(args.contains("id") && (i<0 || !scene.objects.at(i).terrain)) return error("Unknown terrain ID.");
    if(name=="terrain.inspect") {
        Arr surfaces;
        for(const auto &o:std::as_const(scene.objects)) if(o.terrain) {
            Obj item{{"id",o.id.toString(QUuid::WithoutBraces)},{"asset",o.asset},{"editable",o.selectable()},
                     {"x",o.position.x()},{"z",o.position.y()},{"preset",o.terrain->preset},{"cells",o.terrain->cells}};
            surfaces.append(item);
        }
        Obj result{{"revision",revision},{"surfaces",surfaces},{"presets",Arr::fromStringList(Terrain::presets())},
            {"materials",Arr::fromStringList(Terrain::materials())},{"brushes",Arr::fromStringList(Terrain::brushes())}};
        if(i>=0) result["terrain"]=scene.objects.at(i).terrain->json();
        return result;
    }
    if(scene.tiles || scene.arena) return error("Open a 3D room for terrain.");
    if(name=="terrain.snap") {
        QSet<int> props;
        for (const auto &id : args["ids"].toArray()) {
            int index=scene.objectIndex(QUuid(id.toString()));
            if (index<0 || props.contains(index)) return error("Choose distinct prop IDs.");
            props.insert(index);
        }
        Arr result;
        auto issue=snapTerrain(props,args["align"].toBool(),preview,result);
        if (!issue.isEmpty()) return error(issue);
        return {{"objects",result},{"revision",revision}};
    }
    if(i<0 && name!="terrain.generate") return error("Choose a terrain ID.");
    if(i>=0 && !scene.objects.at(i).selectable()) return error("Show and unlock the terrain first.");
    if(name=="terrain.save") {
        auto label=args["name"].toString().trimmed();
        if(label.isEmpty() || label.size()>255) return error("Choose a name of 1–255 characters.");
        if(args.contains("column") || args.contains("row")) {
            if(!preview && !args["confirm"].toBool()) return error("Baking to your Asset Library requires confirm=true.");
            QString key;
            auto issue=bakeTerrain(i,args["column"].toInt(-1),args["row"].toInt(-1),label,preview,key);
            if(!issue.isEmpty()) return error(issue);
            return {{"asset",key},{"triangles",2*Terrain::chunkCells*Terrain::chunkCells},{"revision",revision}};
        }
        Asset asset;
        asset.name=label;
        asset.terrain=scene.objects.at(i).terrain;
        QString key=asset.key();
        if(!preview) {
            if(!args["confirm"].toBool()) return error("Saving to your Asset Library requires confirm=true.");
            auto issue=saveTerrain(i,label,key);
            if(!issue.isEmpty()) return error(issue);
        }
        return {{"asset",key},{"revision",revision}};
    }
    if(name=="terrain.scatter") {
        const int seed=args["seed"].toInt(42),count=args["count"].toInt(12);
        const double low=args["low"].toDouble(0),high=args["high"].toDouble(heightLimit),slope=args["slope"].toDouble(35);
        if(seed<0 || seed>999999 || count<1 || count>256 || low<0 || high>heightLimit || low>high ||
           slope<0 || slope>90) return error("Invalid scatter seed, count, height range or slope.");
        Obj report;
        const auto key=args["asset"].toString();
        if(!library.contains(key) || assets->removed.contains(key)) return error("Choose a library asset.");
        auto issue=scatterTerrain(i,key,args["category"].toBool(),seed,count,low,high,slope,preview,report);
        if(!issue.isEmpty()) return error(issue);
        report["revision"]=revision;
        return report;
    }
    Terrain next=i>=0?*scene.objects.at(i).terrain:Terrain{};
    const bool sculpt=name=="terrain.sculpt";
    if(sculpt) {
        const auto &obj=scene.objects.at(i);
        const auto brush=Terrain::brushes().indexOf(args["brush"].toString());
        if(brush<=0) return error("Choose a brush from terrain.inspect.");
        const auto tool=Terrain::Brush(brush);
        const auto radius=args["radius"].toDouble(7),strength=args["strength"].toDouble(.5),target=args["target"].toDouble();
        const int material=args["material"].toInt(1);
        if(radius<.25 || radius>420 || strength<.05 || strength>16 ||
           target<0 || target>16 || material<0 || material>=Terrain::materials().size()) return error("Invalid brush settings.");
        const QPointF local=obj.terrainTransform().inverted().map(QPointF(args["x"].toDouble(),args["z"].toDouble()));
        if(qAbs(local.x())>next.width*.5 || qAbs(local.y())>next.depth*.5) return error("Point outside the surface.");
        if(!next.sculpt(local,tool,radius,strength,target,material,obj.scale[0],obj.scale[2]))
            return error("No samples changed. Check the radius, height and material.");
    } else {
        if(i<0 && scene.objects.size()>=objectLimit) return error("Scene object limit reached.");
        auto settings=next.json();
        settings.remove("heights");settings.remove("paint");
        const auto patch=args["settings"].toObject();
        if(patch.contains("preset")) {
            int preset=patch["preset"].toInt(-1);
            settings["water"]=preset==3?25:0;
            settings["elevation"]=preset==1 || preset==5?13:6;
            settings["roughness"]=preset==1?75:45;
        }
        for(auto it=patch.begin();it!=patch.end();++it) {
            if(!settings.contains(it.key())) return error("Unknown terrain setting "+it.key());
            settings[it.key()]=it.value();
        }
        if(!Terrain::readSettings(settings,next)) return error("Invalid terrain settings.");
        next.generate();
    }
    if(auto issue=prepareTerrain(scene,i,next,sculpt);!issue.isEmpty()) return error(issue);
    auto grid=next.json();
    if(!preview) {
        if(i<0) addTerrain(std::move(next));
        else replaceTerrain(i,std::move(next),sculpt,!sculpt,false);
    }
    Obj result{{"terrain",grid},{"revision",revision}};
    if(i>=0 || !preview) result["id"]=scene.objects.at(i<0?selected:i).id.toString(QUuid::WithoutBraces);
    return result;
}
