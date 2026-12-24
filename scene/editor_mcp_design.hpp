#pragma once
#include "prefabs.hpp"

QJsonObject Editor::designTool(const QString &name,const QJsonObject &args) {
    using studio_mcp::error;
    using Obj=QJsonObject;
    using Arr=QJsonArray;
    const bool preview=args["preview"].toBool();
    if(name=="studio.settings") {
        if(args.contains("settings") && !args["settings"].isObject()) return error("Supply an object of preference values.");
        auto result=editorSettings().update(args["settings"].toObject(),preview,args["confirm"].toBool());
        if(result.contains("error"))return error(result["error"].toString());
        result["revision"]=revision;
        return result;
    }
    if(scene.tiles) return error("Open a 3D scene first.");
    if(name=="studio.view") {
        QStringList views;
        for(int i=0;i<viewChoice->count();++i) views<<viewChoice->itemText(i);
        if(args.contains("view")) {
            int index=views.indexOf(args["view"].toString());
            if(index<0) return error("Choose a listed viewport.");
            changeView(index);
        }
        return {{"view",viewChoice->currentText()},{"views",Arr::fromStringList(views)}};
    }
    if(name=="scene.player") {
        Scene draft=scene;
        draft.spawn={args["x"].toDouble(scene.spawn.x()),args["z"].toDouble(scene.spawn.y())};
        draft.heading=args["heading"].toDouble(scene.heading);
        draft.eyeHeight=args["eyeHeight"].toDouble(scene.eyeHeight);
        if(qAbs(draft.spawn.x())>worldRadius || qAbs(draft.spawn.y())>worldRadius || qAbs(draft.heading)>360 ||
           draft.eyeHeight<.3 || draft.eyeHeight>3) return error("Invalid player transform.");
        if(draft.spawn!=scene.spawn || draft.heading!=scene.heading || draft.eyeHeight!=scene.eyeHeight) {
            auto issue=playerStartError(draft,library);
            if(!issue.isEmpty()) return error(issue);
            if(!preview) applyWorldMap(draft);
        }
        return {{"x",draft.spawn.x()},{"z",draft.spawn.y()},{"heading",draft.heading},
            {"eyeHeight",draft.eyeHeight},{"revision",revision}};
    }
    if(name=="object.copy_behavior") {
        if(selection.size()<2 || !selection.contains(selected) || !allFreeProps() ||
           !hasBehavior(scene,scene.objects.at(selected))) return error("Select a prop with a behavior and additional free props.");
        Arr affected;
        for(int i:selection) {
            const auto &o=scene.objects.at(i);
            if(o.terrain || !o.selectable()) return error("Choose unlocked free props.");
            if(i!=selected) affected.append(o.id.toString(QUuid::WithoutBraces));
        }
        if(!preview && !args["confirm"].toBool()) return error("Replacing the selected behaviors requires confirm=true.");
        Obj plan;
        auto issue=copyBehavior(selected,preview,&plan);
        if(!issue.isEmpty()) return error(issue);
        return {{"affected",affected},{"changes",plan},{"revision",revision}};
    }
    const auto id=args["id"].toString();
    const int i=scene.objectIndex(QUuid(id));
    if(i<0) return error("Unknown scene object.");
    auto o=scene.objects.at(i);
    if(name!="object.inspect" && (!o.selectable() || o.placement)) return error("Choose a visible, unlocked, free object.");
    if(name=="object.behavior") {
        if(o.terrain || (scene.arena && o.asset=="humanoid"))return error("Choose a free prop.");
        if(args.contains("saveAs")) {
            if(args.contains("assembly") || args.contains("preset") || args.contains("inputs") || project_assets::projectId(project).isEmpty())
                return error("Save an existing behavior in a shared asset project.");
            if(!preview && !args["confirm"].toBool())return error("Saving a project behavior requires confirm=true.");
            auto label=args["saveAs"].toString().trimmed();
            Obj data;
            auto issue=saveBehaviorComponent(project,label,scene,o,o.event,data,preview);
            if(!issue.isEmpty())return error(issue);
            if(!preview)++revision;
            return {{"key","object/project/"+label},{"component",data},{"revision",revision}};
        }
        if(args.contains("assembly") && args.contains("preset"))return error("Choose a preset or an assembly.");
        if(!args.contains("assembly") && !args.contains("preset")) {
            if(args.contains("inputs"))return error("Specify a preset or assembly for the inputs.");
            if(!hasBehavior(scene,o))return error("Add a touch, interact, contact or collision behavior first.");
            Arr layout;
            const auto rows=ownedRules(scene,{o.id},false,&layout);
            return {{"assembly",Obj{{"source",id},{"event",o.event.trigger.isEmpty()?Obj{}:o.event.json()},{"rules",rows},{"layout",layout}}},{"revision",revision}};
        }
        auto assembly=args["assembly"].toObject();
        auto inputs=args["inputs"].toObject();
        if(args.contains("preset")) {
            const auto entries=studio_nodes::behaviorLibrary(project);
            const auto it=std::find_if(entries.cbegin(),entries.cend(),[&](const auto &p){
                return p.available && p.key()==args["preset"].toString();
            });
            if(it==entries.cend())return error("Choose a behavior from graph.presets.");
            auto saved=it->data.toObject();
            const auto rows=saved.take("rules").toArray();
            const auto source=saved.take("source").toString(id);
            if(it->destination) {
                const auto path=inputs.take("destination").toString();
                if(path.isEmpty())return error("Choose a destination scene.");
                saved["destination"]=path;
            }
            const auto layout=saved.take("layout").toArray();
            assembly=Obj{{"source",source},{"event",saved},{"rules",rows},{"layout",layout}};
        }
        auto rows=assembly["rules"].toArray();
        const auto issueEnemy=studio_nodes::configureEnemy(rows,inputs);
        if(!issueEnemy.isEmpty())return error(issueEnemy);
        if(assembly["rules"].isArray())assembly["rules"]=rows;
        auto data=assembly["event"].toObject();
        for(auto it=inputs.begin();it!=inputs.end();++it) {
            if(!QStringList{"prompt","required","give","message","otherwise"}.contains(it.key()) || !it.value().isString())
                return error("Use text inputs for prompt, required, give, message or otherwise.");
            data[it.key()]=it.value();
        }
        ObjectEvent ev;
        const auto source=QUuid(assembly["source"].toString());
        if(source.isNull() || !assembly["event"].isObject() || !assembly["rules"].isArray() ||
           !(data.isEmpty()?hasPhysicalRule(assembly["rules"].toArray(),source):ObjectEvent::read(data,ev)))
            return error("Invalid behavior assembly.");
        if(!ev.destination.isEmpty() && (project.isEmpty() || !projectScenes(project).contains(ev.destination)))return error("Missing destination.");
        if(!preview && !args["confirm"].toBool())return error("Replacing the behavior requires confirm=true.");
        Obj plan;
        if(assembly.contains("layout") && !assembly["layout"].isArray())return error("Expected a node layout array.");
        auto issue=pasteBehavior({i},ev,source,assembly["rules"].toArray(),preview,assembly["layout"].toArray(),&plan);
        if(!issue.isEmpty())return error(issue);
        return {{"id",id},{"changes",plan},{"event",preview?ev.json():scene.objects[i].event.json()},{"revision",revision}};
    }
    if(name=="object.event") {
        if(o.terrain || (scene.arena && o.asset=="humanoid")) return error("This object has no interaction editor.");
        const auto patch=args["event"].toObject();
        if(patch.isEmpty()) return error("Supply an interaction patch.");
        auto data=o.event.json();
        for(auto it=patch.begin();it!=patch.end();++it) {
            const auto key=it.key();
            if(key=="id") {
                if(it.value()!=data["id"]) return error("Keep the event ID unchanged.");
            } else if(key=="openTarget") {
                if(!it.value().isString()) return error("Use a prop ID or an empty string.");
            } else if(key=="openSeconds") {
                if(it.value().toInt()<1 || it.value().toInt()>300) return error("Use 1–300 seconds.");
            } else if(!data.contains(key) || data.value(key).type()!=it.value().type())
                return error("Invalid interaction field "+key);
            data[key]=it.value();
        }
        if(data["trigger"].toString().isEmpty()) {
            if(patch.size()!=1 || !patch.contains("trigger")) return error("Choose touch or interact to enable an event.");
            o.event={};
        } else {
            if(data["id"].toString().isEmpty()) data["id"]=QUuid::createUuid().toString(QUuid::WithoutBraces);
            if(data.value("openTarget")=="") {data.remove("openTarget");data.remove("openSeconds");}
            if(data.contains("openTarget") && !data.contains("openSeconds")) data["openSeconds"]=5;
            if(!ObjectEvent::read(data,o.event)) return error("Invalid interaction. Check trigger, finish and target.");
            if(!o.event.destination.isEmpty() && (project.isEmpty() || !projectScenes(project).contains(o.event.destination)))
                return error("Choose a project room for travel.");
        }
        Scene draft=scene;
        draft.objects[i].event=o.event;
        auto issue=draft.checkTargets();
        if(!issue.isEmpty()) return error(issue);
        if(!preview && scene.objects.at(i).event.json()!=o.event.json()) {
            select(i);
            changeObjectEvent(i,o.event,false,patch.contains("give"));
            nodeEditor->reload();
        }
    } else if(name=="object.update") {
        const auto p=args["properties"].toObject();
        if(p.isEmpty()) return error("Supply an object property.");
        for(auto it=p.begin();it!=p.end();++it) {
            const auto k=it.key();
            if(k=="name" || k=="tags" || k=="layer") {
                if(!it.value().isString() || it.value().toString().size()>(k=="name"?80:100))
                    return error("Invalid object label "+k);
            } else if(k=="scale") {
                const auto a=it.value().toArray();
                if(a.size()!=3) return error("Use scale [x,y,z].");
                for(int axis=0;axis<3;++axis) {
                    o.scale[axis]=a[axis].toDouble();
                    if(o.scale[axis]<.1 || o.scale[axis]>8) return error("Scale must be between 0.1 and 8.");
                }
            } else if(k=="ground") {
                if(!it.value().isBool() || o.terrain || p.contains("y")) return error("Ground applies to props without an explicit y.");
            } else if(!QStringList{"x","y","z","pitch","yaw","roll"}.contains(k) || !it.value().isDouble())
                return error("Invalid property "+k);
        }
        o.instanceName=p["name"].toString(o.instanceName).trimmed();
        o.layer=p["layer"].toString(o.layer).trimmed();
        o.tags=p["tags"].toString(o.tags).trimmed();
        const auto previous=o.position;
        o.position={p["x"].toDouble(previous.x()),p["z"].toDouble(previous.y())};
        o.height=p["y"].toDouble(o.height);
        o.rotationX=p["pitch"].toDouble(o.rotationX);
        o.angle=p["yaw"].toDouble(o.angle);
        o.rotationZ=p["roll"].toDouble(o.rotationZ);
        if(qAbs(o.position.x())>worldRadius || qAbs(o.position.y())>worldRadius || qAbs(o.height)>heightLimit ||
           qAbs(o.rotationX)>360 || qAbs(o.rotationZ)>360 || qAbs(o.angle)>360) return error("Transform outside scene limits.");
        if((o.terrain || !library.value(o.asset).billboard.isEmpty()) && (o.rotationX || o.rotationZ))
            return error("Only yaw is available for this asset.");
        if(o.terrain && (o.height<0 || o.height>terrainBaseLimit)) return error("Invalid terrain base height.");
        if(p["ground"].toBool()) o.height=scene.ground(o.position);
        else if(!p.contains("y") && previous!=o.position) followGround(o,scene,scene,previous);
        const auto &prior=scene.objects.at(i);
        if(!preview && (prior.position!=o.position || prior.height!=o.height || prior.angle!=o.angle ||
           prior.rotationX!=o.rotationX || prior.rotationZ!=o.rotationZ || prior.scale!=o.scale ||
           prior.instanceName!=o.instanceName || prior.tags!=o.tags || prior.layer!=o.layer))
            commitObject(i,o,false,false);
    }
    Arr rules;
    const auto uuid=o.id.toString(QUuid::WithoutBraces);
    for(int row=0;row<scene.rules.size();++row)
        if(QJsonDocument(scene.rules[row].toArray()).toJson(QJsonDocument::Compact).contains(uuid.toUtf8())) rules.append(row+1);
    return {{"revision",revision},{"id",uuid},{"prefabSource",o.prefab.value("source").toString()},{"prefabOverrides",prefabOverrides(o)},{"asset",o.asset},{"name",o.instanceName},{"tags",o.tags},{"layer",o.layer},
        {"x",o.position.x()},{"y",o.height},{"z",o.position.y()},{"pitch",o.rotationX},{"yaw",o.angle},{"roll",o.rotationZ},
        {"scale",Arr{o.scale[0],o.scale[1],o.scale[2]}},{"event",o.event.json()},{"rules",rules},
        {"locked",o.editor->locked},{"hidden",o.editor->hidden},{"terrain",bool(o.terrain)},{"grid",bool(o.placement)}};
}
