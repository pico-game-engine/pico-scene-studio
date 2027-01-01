#pragma once
#include "tile_edit.hpp"
#include "tile_library.hpp"
#include "sprite_studio.hpp"
#include "interface_layer.hpp"
#include "node_commands.hpp"
#include "subgraphs.hpp"

namespace studio_mcp {
inline bool knownFields(const QJsonObject &obj,const QStringList &allowed) {
    for(auto it=obj.begin();it!=obj.end();++it) if(!allowed.contains(it.key())) return false;
    return true;
}
inline QJsonArray inspectLayers(const logic::Graph &graph) {
    QJsonArray layers;
    for(int i=0;i<graph.size();++i) {
        const auto &node=graph[i];
        if(node.op!="hud" && node.op!="panel") continue;
        const int root=logic::subgraphs::root(graph,i);
        if(root<0) continue;
        const auto &trigger=graph[root];
        const auto fields=node.value.split('|');
        const bool panel=node.op=="panel";
        QJsonObject item{{"nodeId",node.id.toString(QUuid::WithoutBraces)},{"kind",node.op},
            {"trigger",trigger.op+(trigger.value.isEmpty()?QString():":"+trigger.value)},
            {"type",fields.value(panel?0:1)},{"x",fields.value(panel?2:3).toInt()},{"y",fields.value(panel?3:4).toInt()}};
        if(panel) {
            item["title"]=fields.value(1);
            item["portrait"]=fields.value(4);
            QJsonArray buttons;
            for(const auto &pair:fields.mid(5))
                buttons.append(QJsonObject{{"label",pair.section('=',0,0)},{"signal",pair.section('=',1)}});
            item["buttons"]=buttons;
        } else {
            item["label"]=fields.value(0);
            item["content"]=fields.value(2);
        }
        layers.append(item);
    }
    return layers;
}

inline QString editLayers(logic::Graph &graph,GameKind kind,const QJsonArray &patches) {
    if(patches.isEmpty() || patches.size()>256) return "Supply 1–256 layer edits.";
    QSet<QUuid> changed;
    for(auto value:patches) {
        auto patch=value.toObject();
        int i=-1;
        if(patch.contains("nodeId")) {
            QUuid id(patch.take("nodeId").toString());
            for(int j=0;j<graph.size();++j) if(graph.at(j).id==id) {i=j;break;}
            if(i<0 || (graph.at(i).op!="hud" && graph.at(i).op!="panel") || changed.contains(id))
                return "Choose each existing layer once by nodeId.";
            changed.insert(id);
        }
        if(patch.contains("remove")) {
            if(i<0 || patch.size()!=1 || !patch["remove"].toBool())return "Supply only nodeId and remove=true.";
            QSet<int> drop{i};
            auto issue=studio_nodes::removalPlan(graph,drop);
            if(!issue.isEmpty())return issue;
            studio_nodes::removeNodes(graph,drop);
            continue;
        }
        const auto old=i<0?QStringList{}:graph.at(i).value.split('|');
        const auto op=i<0?patch.value("kind").toString("hud"):graph.at(i).op;
        const bool panel=op=="panel";
        if((!panel && op!="hud") || (patch.contains("kind") && patch.take("kind").toString()!=op))
            return "Choose hud or panel. Keep an existing layer's kind.";
        const auto event=patch.value("trigger").toString("start");
        if(i<0) {
            if(patch.contains("trigger") && !patch.take("trigger").isString()) return "Invalid trigger.";
            if(event!="start" && !(kind==GameKind::Room && event=="interact") && !event.startsWith("signal:"))
                return "Use start, signal:name or interact in a 3D room.";
        }
        if(patch.isEmpty()) return "Supply layer properties.";
        auto allowed=QStringList{"x","y","type"};
        allowed+=panel?QStringList{"title","portrait","buttons"}:QStringList{"content","label"};
        if(!knownFields(patch,allowed)) return "Unknown layer field. Use graph.update_node to rewire an existing layer.";
        for(auto it=patch.begin();it!=patch.end();++it) {
            if(it.key()=="x" || it.key()=="y") {
                if(it.value().toInt(-1)<0) return "Use nonnegative integer coordinates.";
            } else if(it.key()=="buttons") {
                if(!it.value().isArray() || it.value().toArray().size()>4) return "Use up to four buttons.";
            } else if(!it.value().isString() || it.value().toString().contains('|')) return "Use text without |.";
        }
        const auto type=patch["type"].toString(old.value(panel?0:1));
        const int x=patch["x"].toInt(old.value(panel?2:3,panel?"28":"8").toInt());
        const int y=patch["y"].toInt(old.value(panel?3:4,panel?"51":"8").toInt());
        if(type=="bar" && x>216) return "Place a health bar at X 0–216.";
        QStringList fields;
        if(panel) {
            fields={type,patch["title"].toString(old.value(1)),QString::number(x),QString::number(y),
                    patch["portrait"].toString(old.value(4,"-"))};
            if(patch.contains("buttons")) {
                for(auto button:patch["buttons"].toArray()) {
                    auto b=button.toObject();
                    auto label=b["label"].toString(),signal=b["signal"].toString("-");
                    if(!knownFields(b,{"label","signal"}) || label.contains('|') || label.contains('=') ||
                       signal.contains('|') || (b.contains("signal") && !b["signal"].isString())) return "Invalid button.";
                    fields<<label+"="+signal;
                }
            } else if(i<0 && type!="inventory") fields<<"Close=-";
            else fields+=old.mid(5);
        } else {
            fields={patch["label"].toString(old.value(0)),type,patch["content"].toString(old.value(2)),
                    QString::number(x),QString::number(y)};
        }
        if(i<0) {
            auto issue=logic::appendLayer(graph,kind,event,op,fields.join('|'));
            if(!issue.isEmpty()) return issue;
        } else graph[i].value=fields.join('|');
    }
    return {};
}
}

QJsonObject Editor::tilesTool(const QString &name,const QJsonObject &args) {
    using namespace studio_mcp;
    using Obj=QJsonObject;
    using Arr=QJsonArray;
    if(!scene.tiles || !tileWorkspace) return error("Open a 2D collection game first.");
    TileGame draft=*scene.tiles;
    const bool preview=args["preview"].toBool();
    if(name=="tiles.edit" && args.contains("assign")) {
        if(!knownFields(args,{"assign","revision","preview"}))return error("Assign artwork separately from other edits.");
        auto result=tileWorkspace->assignTile(args["assign"].toObject(),preview);
        if(result.contains("error"))return error(result["error"].toString());
        result["revision"]=revision;
        return result;
    }
    if(name=="tiles.edit" && args.contains("brush")) {
        if(!knownFields(args,{"brush","revision","preview"}))return error("Choose a brush separately from editing the map.");
        const auto state=tileWorkspace->selectBrush(args["brush"].toObject(),preview);
        if(state.contains("error"))return error(state["error"].toString());
        return {{"revision",revision},{"changed",false},{"brush",state}};
    }
    if(name=="tiles.inspect" && args["library"].toBool()) {
        if(!draft.beatmap.isEmpty())return error("Open a tile map first.");
        return {{"revision",revision},{"library",tile_library::catalog(project)},
                {"mapTiles",tile_library::mapTiles(draft)},{"brush",tileWorkspace->brushState()}};
    }
    const bool beatEdit=name=="tiles.edit" && (args.contains("beatmap") || args.contains("song") || args.contains("track")
        || args["fromMusic"].toBool() || args.contains("startClip") || args.contains("shiftClip"));
    if(beatEdit) {
        if(args.contains("beatmap"))draft.beatmap=args["beatmap"].toObject();
        if(args.contains("track") && !args.contains("song"))return error("Choose a MIDI song first.");
        if(args.contains("song")) {
            auto issue=rhythm::fromMidi(args["song"].toObject(),args["track"].toInt(-1),draft.beatmap);
            if(!issue.isEmpty())return error(issue);
        }
        if(!draft.beatmap.isEmpty()) {
            auto issue=rhythm::validate(draft.beatmap);
            if(!issue.isEmpty())return error(issue);
        }
    }
    QStringList review;
    if(name=="tiles.edit" && args.contains("pit")) {
        if(!knownFields(args,{"pit","preview","revision"}))return error("Edit one pit at a time.");
        if(auto issue=draft.editPit(args["pit"].toObject(),review);!issue.isEmpty())return error(issue);
    }
    if(name=="tiles.actor") {
        const auto operation=args["operation"].toString();
        auto actor=args["actor"].toObject();
        if(operation!="add" && operation!="update" && operation!="remove") {
            if(auto issue=draft.composite(operation,actor,review);!issue.isEmpty())return error(issue);
        } else if(auto issue=project_assets::actorChange(draft,operation,actor);!issue.isEmpty())return error(issue);
    }
    const bool edit=name!="tiles.inspect";
    const QStringList layers{"Gameplay","Background","Foreground","Collision"};
    const QStringList marks{".#*P","0–255","0–255",".#"};
    const int cols=draft.rows.first().size(),rows=draft.rows.size();
    const int w=args["width"].toInt(cols),h=args["height"].toInt(rows);
    if(w<3 || w>TileGame::maxColumns || h<3 || h>TileGame::maxRows) return error("Use 3–192 columns and 3–64 rows.");
    if(draft.start().x()>=w || draft.start().y()>=h) return error("Move Player start inside the new bounds before cropping.");
    for(const auto &a:std::as_const(draft.actors)) if(a.position.x()>=w || a.position.y()>=h)
        return error("Move "+a.name+" inside the new bounds before cropping.");
    for(const auto &a:std::as_const(draft.actors)) for(auto p:a.route)
        if(p.x()>=w || p.y()>=h) return error("Move the patrol points for "+a.name+" inside the new bounds before cropping.");
    const bool crop=w<cols || h<rows;
    if(crop && !preview && !args["confirmCrop"].toBool()) return error("Cropping removes cells on every layer. Use confirmCrop=true.");
    if(w!=cols || h!=rows) draft.resizeMap(w,h);
    draft.title=args["title"].toString(draft.title).trimmed();
    draft.sound=args["sound"].toBool(draft.sound);
    const auto goalIssue=draft.setGoal(args["goal"].toString(draft.goal()),args["objective"].toString(draft.objective));
    if(!goalIssue.isEmpty()) return error(goalIssue);
    const auto strokes=args["strokes"].toArray();
    if(strokes.size()>4096) return error("Use up to 4096 strokes.");
    int area=0;
    for(auto stroke:strokes) {
        auto s=stroke.toObject();
        if(!knownFields(s,{"layer","mark","x","y","width","height"})) return error("Unknown stroke field.");
        const int layer=layers.indexOf(s["layer"].toString());
        const int x=s["x"].toInt(-1),y=s["y"].toInt(-1);
        const int dx=s.contains("width")?s["width"].toInt():1,dy=s.contains("height")?s["height"].toInt():1;
        auto mark=s["mark"].toString();
        if(layer==1 || layer==2) {
            bool ok=false;
            int id=s["mark"].toInt(-1);
            if(mark==".")id=0;
            else if(!mark.isEmpty()) {
                id=mark.toInt(&ok);
                if(!ok || mark!=QString::number(id) || id==0)return error("Use a tile ID from 1 to 255 or . to erase.");
            }
            if(id<0 || id>TileGame::maxTiles)return error("Use tile IDs from 0 to 255.");
            mark=TileGame::tileMark(id);
        } else if(layer<0 || mark.size()!=1 || !marks[layer].contains(mark)) return error("Check layer and mark against tiles.inspect.");
        if(x<0 || y<0 || dx<=0 || dy<=0 || x>w-dx || y>h-dy || (mark=="P" && (dx!=1 || dy!=1)))
            return error("Choose a rectangle inside the map and paint Player start one cell at a time.");
        area+=dx*dy;
        if(area>65536) return error("Too many cells in one edit.");
        for(int r=y;r<y+dy;++r) for(int c=x;c<x+dx;++c) {
            if(layer==2 && draft.linkedTile({c,r}))return error("Move or ungroup the composite first.");
            const auto issue=tilePaintIssue(draft,layer,c,r,mark[0]);
            if(!issue.isEmpty())return error(issue);
            paintTileCell(draft,layer,c,r,mark[0],[]{});
        }
    }
    QSet<int> updated;
    for(auto sprite:args["sprites"].toArray()) {
        auto spec=sprite.toObject();
        const int frame=spec["frame"].toInt(-1);
        if(!knownFields(spec,{"frame","pixels","edits","recipe"}) || frame<0 || frame>=TileGame::firstTileFrame+TileGame::maxTiles || updated.contains(frame))
            return error("Use each frame index at most once, from 0 to 264.");
        updated.insert(frame);
        if(frame>=4) draft.ensureTile(frame-9);
        if(spec.contains("recipe")) {
            if(spec.contains("pixels"))return error("Choose a recipe or pixel data.");
            QImage image;
            auto issue=sprites::generatedTile(spec["recipe"].toObject(),image);
            if(!issue.isEmpty())return error(issue);
            int i=0;
            auto seq=sprites::tiles(draft,frame,i);
            seq.frames[i]=image;
            sprites::storeTiles(draft,frame,seq);
        }
        if(spec.contains("edits")) {
            if(!spec["edits"].isArray() || spec.contains("pixels"))return error("Choose pixel data or a list of drawing edits.");
            auto issue=sprites::tileEdit(draft.pixelFrame(frame),spec["edits"].toArray());
            if(!issue.isEmpty())return error(issue);
        } else if(!spec.contains("recipe")) {
            auto pixels=spec["pixels"].toString();
            if(!QRegularExpression("^[0-7]{64}\\z").match(pixels).hasMatch())return error("Use 64 digits from 0 to 7.");
            draft.pixelFrame(frame)=pixels;
        }
    }
    const auto original=scene.tiles->json();
    if(beatEdit) {
        const auto issue=changeBeat(draft,args,!preview);
        if(!issue.isEmpty())return error(issue);
    }
    if(auto issue=draft.terrainIssue();!issue.isEmpty())return error(issue);
    if(auto issue=draft.validateComposites();!issue.isEmpty())return error(issue);
    TileGame checked;
    if(edit && !beatEdit && !TileGame::read(draft.json(),checked)) return error("Check title (1–28 characters) and 8×8 sprite frames (64 digits from 0 to 7).");
    const auto changed=edit && draft.json()!=original;
    if(!review.isEmpty()) {
        auto issue=tileWorkspace->applyTileDraft(draft,!preview);
        if(!issue.isEmpty())return error(issue);
        if(changed && !preview)tileWorkspace->refresh();
    } else if(changed && !preview && !beatEdit) {
        beforeEdit("edit tile game");
        *scene.tiles=draft;
        tileWorkspace->refresh();
    }
    Obj brushes;
    for(int i=0;i<layers.size();++i) brushes[layers[i]]=marks[i];
    auto data=draft.json();
    data.remove("rules");
    draft.initArt();
    Arr sprites;
    for(int i=0;i<draft.art.size()+4;++i) {
        const auto label=i<2 || (i>=4 && i<10)?QString("Player · frame %1").arg(i<2?i+1:i-1):
                         i<4?QString("Gem · frame %1").arg(i-1):QString("Tile %1").arg(i-9);
        sprites.append(Obj{{"frame",i},{"name",label},{"pixels",draft.pixelFrame(i)}});
    }
    const auto check=draft.check(draft.rules);
    Obj bar;
    if(args.contains("bar") || args.contains("speed")) {
        if(draft.beatmap.isEmpty())return error("Choose a rhythm stage first.");
        bar=rhythm::practice(rhythm::timing(draft),draft.rules,args["bar"].toInt(1),args["speed"].toInt(100));
        if(bar.contains("error"))return error(bar["error"].toString());
    }
    Arr pits;
    for(const auto &p:std::as_const(draft.pits))pits.append(Obj{{"x",p.x},{"y",p.y},{"width",p.width()},
        {"zone",p.zone()},{"ownsRule",p.ownsRule}});
    return {{"revision",revision},{"changed",changed},{"pits",pits},{"groundPatrols",draft.groundPatrols()},{"review",Arr::fromStringList(review)},{"crop",crop},{"width",w},{"height",h},
            {"start",Arr{draft.start().x(),draft.start().y()}},{"gems",draft.gemCount()},{"playError",check.error},{"goalWarning",check.warning},
            {"goal",draft.goal()},{"objective",draft.objective},{"goalText",draft.goalText()},
            {"startClip",rhythm::clip(draft.rules,"start")},{"shiftClip",rhythm::clip(draft.rules,"signal:Shift")},
            {"linked",!draft.beatmap.isEmpty() && rhythm::linked(draft)},
            {"brushes",brushes},{"sprites",sprites},{"actors",data.value("actors").toArray()},{"map",data},{"timing",rhythm::timing(draft)},{"practice",bar}};
}
