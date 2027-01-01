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
    if(name=="studio.view" && scene.tiles && tileWorkspace)
        return tileWorkspace->mapView(args);
    if(scene.tiles) return error("Open a 3D scene first.");
    if(name=="studio.view") {
        QStringList views;
        for(int i=0;i<viewChoice->count();++i) views<<viewChoice->itemText(i);
        const auto target = args["target"].toString("scene");
        using Motion = view_nav::Motion;
        const QMap<QString,Motion> motions{{"orbit",Motion::Orbit},{"pan",Motion::Pan},
                                            {"zoom",Motion::Zoom},{"dolly",Motion::Dolly}};
        if (args.contains("view")) {
            int index=views.indexOf(args["view"].toString());
            if(index<0) return error("Choose a listed viewport.");
            if(args.contains("target") || args.contains("motion") || args.contains("dx") || args.contains("dy"))
                return error("Switch views and navigate in separate calls.");
            if(!preview) changeView(index);
        }
        Obj result{{"view",viewChoice->currentText()},{"views",Arr::fromStringList(views)},
                   {"target",target},{"motions",Arr::fromStringList(motions.keys())}};
        Preview *sceneView = this->preview;
        author::Canvas *asset = nullptr;
        if (target=="asset") {
            asset = dynamic_cast<author::Canvas *>(findChild<QWidget *>("AssetCanvas"));
            if (!asset || !asset->isVisible()) return error("Open a 3D model in the Asset Editor first.");
        } else if (target=="path") {
            sceneView = dynamic_cast<Preview *>(findChild<QWidget *>("CameraPath"));
            if (!sceneView || !sceneView->isVisible()) return error("Open the 3D camera path first.");
        } else if (target!="scene") return error("Choose scene, asset or path.");
        if (args.contains("motion") || args.contains("dx") || args.contains("dy")) {
            const auto operation = motions.constFind(args["motion"].toString());
            if (operation==motions.cend()) return error("Choose orbit, pan, zoom or dolly.");
            const auto motion = operation.value();
            for (auto key : {"dx","dy"})
                if (args.contains(key) && (!args[key].isDouble() || !std::isfinite(args[key].toDouble()) ||
                                           std::abs(args[key].toDouble()) > 10000))
                    return error("Use a pixel distance between -10000 and 10000.");
            const QPointF delta(args["dx"].toDouble(),args["dy"].toDouble());
            if(delta.isNull() || ((motion==Motion::Zoom || motion==Motion::Dolly) && delta.x()!=0))
                return error("Use a nonzero drag. Zoom and dolly take dy only.");
            if (!(asset ? asset->navigateView(motion,delta,preview)
                        : sceneView->navigateView(motion,delta,preview)))
                return error("Finish the current interaction and open an editable 3D view.");
        }
        if (asset) {
            const auto f = asset->framing();
            result["camera"] = Obj{{"center",Arr{f.center.x(),f.center.y(),f.center.z()}},
                {"yaw",f.yaw},{"pitch",f.pitch},{"span",f.span}};
        } else {
            const auto f = sceneView->framing();
            result["camera"] = Obj{{"eye",Arr{f.pose.eye.x(),f.pose.height,f.pose.eye.y()}},
                {"heading",f.pose.heading},{"pitch",f.pose.pitch},{"distance",f.distance},{"parallel",f.parallel}};
        }
        return result;
    }
    if(name=="scene.player") {
        Scene draft=scene;
        draft.spawn={args["x"].toDouble(scene.spawn.x()),args["z"].toDouble(scene.spawn.y())};
        draft.heading=args["heading"].toDouble(scene.heading);
        draft.eyeHeight=args["eyeHeight"].toDouble(scene.eyeHeight);
        if(auto issue=updateStart(draft,preview);!issue.isEmpty())return error(issue);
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
    Arr relinked;
    if(name=="object.event") {
        if(o.terrain || (scene.arena && o.asset=="humanoid")) return error("This object has no interaction editor.");
        const auto patch=args["event"].toObject();
        if(patch.isEmpty()) return error("Supply an interaction patch.");
        auto data=o.event.json();
        for(auto it=patch.begin();it!=patch.end();++it) {
            const auto key=it.key();
            const auto limit=interaction_fields::limit(key);
            if(limit && it.value().toString().size()>interaction_fields::capacity(key,data[key].toString()))
                return error(QString("%1 accepts up to %2 characters.").arg(key).arg(limit));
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
            if(!o.event.trigger.isEmpty()) {
                const auto issue=removeComponent(i,"interaction",true);
                if(!issue.isEmpty())return error(issue);
            }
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
        if(patch.contains("give") && !o.event.give.isEmpty() && scene.objects.at(i).event.give!=o.event.give &&
           QSettings("PicoGameEngine","SceneStudio").value("checks/relink",true).toBool()) {
            for(int j:properties::consumers(scene,i))
                relinked.append(Obj{{"id",properties::key(scene.objects[j])},{"name",list->item(j+1)->text()},
                                    {"before",scene.objects[j].event.required},{"after",o.event.give}});
        }
        if(!preview && scene.objects.at(i).event.json()!=o.event.json()) {
            select(i);
            changeObjectEvent(i,o.event,false,patch.contains("give"));
            nodeEditor->reload();
        }
    } else if(name=="object.update") {
        const auto p=args["properties"].toObject();
        if(p.isEmpty()) return error("Supply an object property.");
        if(p.contains("removeComponent")) {
            if(p.size()!=1)return error("Remove one component separately.");
            const auto key=p["removeComponent"].toString();
            auto issue=removeComponent(i,key,preview);
            if(!issue.isEmpty())return error(issue);
            return {{"revision",revision},{"id",id},{"removeComponent",key},{"preview",preview}};
        }
        for(auto it=p.begin();it!=p.end();++it) {
            const auto k=it.key();
            if(k=="name" || k=="tags" || k=="layer") {
                if(!it.value().isString() || it.value().toString().size()>(k=="name"?80:100))
                    return error("Invalid object label "+k);
            } else if(k=="asset") {
                if(!it.value().isString())return error("Choose an asset key from asset.list.");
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
        if(p.contains("asset")) {
            const auto asset=p["asset"].toString();
            if(auto issue=assetIssue(o,asset);!issue.isEmpty())return error(issue);
            o.asset=asset;
        }
        if((o.terrain || !library.value(o.asset).billboard.isEmpty()) && (o.rotationX || o.rotationZ))
            return error("Only yaw is available for this asset.");
        if(o.terrain && (o.height<0 || o.height>terrainBaseLimit)) return error("Invalid terrain base height.");
        if(p["ground"].toBool()) o.height=scene.ground(o.position);
        else if(!p.contains("y") && previous!=o.position) followGround(o,scene,scene,previous);
        const auto &prior=scene.objects.at(i);
        if(!preview && (prior.asset!=o.asset || prior.position!=o.position || prior.height!=o.height || prior.angle!=o.angle ||
           prior.rotationX!=o.rotationX || prior.rotationZ!=o.rotationZ || prior.scale!=o.scale ||
           prior.instanceName!=o.instanceName || prior.tags!=o.tags || prior.layer!=o.layer))
            commitObject(i,o,false,false);
    }
    Arr rules,components;
    const auto uuid=properties::key(o);
    for(int row=0;row<scene.rules.size();++row)
        if(prop_refs::references(scene.rules[row].toArray(),o.id))rules.append(row+1);
    if(!o.terrain && !o.placement && !(scene.arena && o.asset=="humanoid")) {
        const auto graph=logic::sceneGraph(scene.nodeLayout,scene.rules,scene.arena?GameKind::Arena:GameKind::Room);
        for(const auto &c:properties::components) {
            const auto b=properties::componentBinding(scene,o,c);
            if(b.op.isEmpty())continue;
            Obj entry{{"key",c.key},{"label",c.label},{"ambiguous",b.ambiguous}};
            if(!b.ambiguous && b.index>=0) {
                entry["rule"]=b.index+1;
                const int index=properties::actionIndex(graph,b.index);
                if(index>=0) {
                    const auto &node=graph[index];
                    entry["nodeId"]=node.id.toString(QUuid::WithoutBraces);
                    Arr shared;
                    if(!node.sharedValue.isNull())for(const auto &other:graph)
                        if(other.sharedValue==node.sharedValue && other.id!=node.id)
                            shared.append(other.id.toString(QUuid::WithoutBraces));
                    entry["sharedWith"]=shared;
                }
            }
            components.append(entry);
        }
    }
    const SceneryPlan plan(scene);
    return {{"revision",revision},{"id",uuid},{"prefabSource",o.prefab.value("source").toString()},{"prefabOverrides",prefabOverrides(o)},{"asset",o.asset},{"name",o.instanceName},{"tags",o.tags},{"layer",o.layer},
        {"x",o.position.x()},{"y",o.height},{"z",o.position.y()},{"pitch",o.rotationX},{"yaw",o.angle},{"roll",o.rotationZ},
        {"scale",Arr{o.scale[0],o.scale[1],o.scale[2]}},{"event",o.event.json()},{"rules",rules},{"components",components},{"relinked",relinked},
        {"streamable",plan.pages(o,library.value(o.asset))},
        {"locked",o.editor->locked},{"hidden",o.editor->hidden},{"terrain",bool(o.terrain)},{"grid",bool(o.placement)}};
}
