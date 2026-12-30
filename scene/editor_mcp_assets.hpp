#pragma once
#include "asset_generator.hpp"
#include "asset_uv.hpp"
#include "mesh_operations.hpp"
#include <QPainter>

namespace studio_mcp {
inline void paintTexture(author::Document &doc,const QJsonObject &spec) {
    auto image=doc.texture;
    const int w=spec["width"].toInt(image.isNull()?64:image.width());
    const int h=spec["height"].toInt(image.isNull()?64:image.height());
    author::require((w==64 || w==128) && (h==64 || (w==128 && h==128)) &&
                    (!spec.contains("width") || spec["width"].toInt()==w) &&
                    (!spec.contains("height") || spec["height"].toInt()==h),"Use 64×64, 128×64 or 128×128.");
    author::require(image.isNull() || image.size()==QSize(w,h),"Keep the existing texture dimensions.");
    auto color=[](QJsonValue value) {
        const auto text=value.toString();
        author::require(QRegularExpression("^#[0-9A-Fa-f]{6}\\z").match(text).hasMatch(),"Use #RRGGBB.");
        return QColor(text);
    };
    const auto rects=spec["rects"].toArray();
    author::require((!spec.contains("rects") || spec["rects"].isArray()) && rects.size()<=16384 &&
                    (spec.contains("fill") || !rects.isEmpty()),"Supply a fill or up to 16,384 rectangles.");
    if(image.isNull()) {
        image=QImage(w,h,QImage::Format_ARGB32);
        image.fill(Qt::white);
    } else image=image.convertToFormat(QImage::Format_ARGB32);
    if(spec.contains("fill")) image.fill(color(spec["fill"]));
    QPainter painter(&image);
    for(const auto &value:rects) {
        const auto r=value.toObject();
        int x=r["x"].toInt(-1),y=r["y"].toInt(-1),rw=r["width"].toInt(),rh=r["height"].toInt();
        author::require(x>=0 && y>=0 && rw>0 && rh>0 && x<=w-rw && y<=h-rh,"Rectangle outside texture.");
        painter.fillRect(x,y,rw,rh,color(r["color"]));
    }
    painter.end();
    doc.texture=author::quantize(image,false);
    author::ensureMapping(doc);
}
inline QJsonObject uvDiagnostics(const author::Document &doc) {
    auto result = doc.mapped ? author::inspectUVs(doc.mesh).json() : QJsonObject{};
    result["mapped"] = doc.mapped;
    return result;
}
inline bool editUV(author::Document &doc, author::Pick pick, const QJsonObject &args) {
    using namespace author;
    UVEdit edit;
    if (args.contains("projectUV")) {
        require(!args.contains("uv"), "Choose projectUV or uv.");
        edit.action = UVAction::Project;
        edit.axis = args["projectUV"].toInt(-2);
    } else {
        const auto spec = args["uv"].toObject();
        const auto op = spec["action"].toString();
        QSet<QString> fields{"action", "pins"};
        auto ids = [&](QString key) {
            require(spec[key].isArray(), "Use an array for " + key + ".");
            QSet<int> result;
            for (auto v : spec[key].toArray()) {
                const int id = v.toInt(-1);
                require(id >= 0 && id < doc.mesh.size() * 3, "Unknown UV corner or edge.");
                result.insert(id);
            }
            return result;
        };
        if (op == "transform") {
            fields.unite({"u", "v", "degrees", "scale"});
            auto number = [&](QString key, double fallback = 0.) {
                require(!spec.contains(key) || spec[key].isDouble(), "Use a number for " + key + ".");
                return spec[key].toDouble(fallback);
            };
            edit.u = number("u");
            edit.v = number("v");
            edit.degrees = number("degrees");
            edit.scale = number("scale", 1.);
        } else if (op == "snap") {
            edit.action = UVAction::Snap;
            if (doc.texture.isNull()) {
                fields.unite({"width", "height"});
                edit.resolution = {spec.value("width").toInt(spec.contains("width") ? -1 : 64),
                                   spec.value("height").toInt(spec.contains("height") ? -1 : 64)};
            }
        } else if (op == "unwrap" || op == "pack") {
            edit.action = op == "unwrap" ? UVAction::Unwrap : UVAction::Pack;
            fields.insert("seams");
        } else if (op == "stitch") {
            edit.action = UVAction::Stitch;
            fields.insert("edges");
        } else if (op == "clearTint" || op == "bake") {
            edit.action = op == "clearTint" ? UVAction::ClearTint : UVAction::Bake;
            fields.remove("pins");
            require(op != "bake" || (!args.contains("faces") && !args.contains("selection")),
                    "Bake applies to the whole model.");
        } else require(false, "Choose transform, snap, unwrap, pack, stitch, clearTint or bake.");
        if (op == "transform" || op == "snap") fields.unite({"corners", "edges", "island", "seams"});
        if (spec.contains("pins")) edit.pins = ids("pins");
        if (spec.contains("seams")) {
            require(op == "unwrap" || op == "pack" || spec.contains("island"), "Use seams with islands or unwrap.");
            edit.seams = ids("seams");
        }
        for (auto key : {"corners", "edges", "island"}) {
            if (!spec.contains(key)) continue;
            require(!args.contains("faces") && !args.contains("selection") &&
                    spec.contains("corners") + spec.contains("edges") + spec.contains("island") == 1,
                    "Use one UV selection.");
            if (spec.contains("island")) {
                require(doc.mapped, "Project UVs before selecting an island.");
                pick = {Triangles, uvIsland(doc.mesh, spec["island"].toInt(-1), edit.seams)};
            } else {
                pick = {spec.contains("corners") ? Vertices : Edges, ids(key)};
                require(!pick.items.isEmpty(), "Choose a UV corner or edge.");
            }
        }
        for (const auto &key : spec.keys()) require(fields.contains(key), "Unexpected UV field " + key + ".");
    }
    return applyUVEdit(doc, pick, edit);
}
}

QJsonObject Editor::assetTool(const QString &name,const QJsonObject &args) {
    using studio_mcp::error;
    using Obj=QJsonObject;
    using Arr=QJsonArray;
    const auto key=args["asset"].toString();
    const bool preview=args["preview"].toBool();
    auto info=[&](const QString &id,const Asset &a) {
        return Obj{{"asset",id},{"name",a.name},{"displayName",asset_names::label(id,a)},{"category",assets->categories.get(id)},
            {"favorite",assets->isFavorite(id)},{"triangles",a.faces.size()},{"animated",a.animatedMesh},
            {"type",a.terrain?"terrain":a.billboard.isEmpty()?"mesh":"billboard"},{"textured",!a.texture.isEmpty()}};
    };
    if(name=="asset.list") {
        Arr items,keys;
        for(auto it=library.cbegin();it!=library.cend();++it) if(!assets->removed.contains(it.key())) {
            keys.append(it.key());items.append(info(it.key(),it.value()));
        }
        return {{"assets",keys},{"items",items},{"warnings",Arr::fromStringList(libraryWarnings)},{"revision",revision}};
    }
    if(name=="asset.generators") {
        auto parameter=[](const author::Parameter &p) {
            return Obj{{"label",p.label},{"default",p.initial},{"min",p.minimum},{"max",p.maximum},
                       {"decimals",p.decimals},{"step",1.0/p.ticksPerUnit()},{"choices",Arr::fromStringList(p.choices)}};
        };
        Obj common;
        for(const auto &p:{author::recipeSeed,author::variationCount,author::variationSeed})
            common[p.key]=parameter(p);
        Arr entries;
        for(const auto &g:author::generators()) {
            Obj fields;
            for(const auto &p:g.fields) {
                auto spec=parameter(p);
                spec["material"]=p.material;
                fields[p.key]=spec;
            }
            entries.append(Obj{{"kind",g.name},{"category",g.category},{"tags",g.tags},{"recipe",g.defaults()},{"fields",fields}});
        }
        Arr styles,controls;
        int i=0;
        for (auto style:author::generatorStyles()) {
            styles.append(Obj{{"index",i},{"name",style},{"colors",style=="Custom"?Arr{}:author::styleColors(i)}});
            ++i;
        }
        for (const auto &f:author::componentFields()) {
            auto spec=parameter(f);
            spec["key"]=f.key;
            spec["name"]=f.label;
            controls.append(spec);
        }
        return {{"primitives",Arr::fromStringList(author::primitives)},
                {"selections",Arr::fromStringList(author::meshSelections)},
                {"precisionTools",Arr::fromStringList(author::precisionTools)},
                {"meshOperations",Arr::fromStringList(author::meshOperationNames())},{"profiles",Arr::fromStringList(author::detailProfiles())},{"styles",styles},{"sources",Arr::fromStringList(author::componentSources())},{"componentFields",controls},
                {"graphOperations",Arr{"create","add","edit","remove"}},{"generators",entries},{"modes",Arr::fromStringList(author::variationModes())},{"maxCount",author::variationCount.maximum},{"commonFields",common},{"revision",revision}};
    }
    const bool generate=name=="asset.generate";
    const bool create=name=="asset.edit" && args.contains("primitive");
    if (create && (args.contains("asset") || args.contains("id") || args.contains("all")))
        return error("Choose a primitive or an existing asset, not both.");
    if (args.contains("size") && name=="asset.edit" && !create)
        return error("Size requires a new primitive.");
    if(!generate && !create && !library.contains(key)) return error("Unknown asset.");
    if(name=="asset.organize") {
        if(assets->removed.contains(key) || (!args.contains("label") && !args.contains("category") && !args.contains("favorite")))
            return error("Choose a library asset and specify label, category or favorite.");
        const auto group=args["category"].toString(assets->categories.get(key)).trimmed();
        if(group.size()>80 || group.contains('\n')) return error("Choose a short category name.");
        const auto favorite=args["favorite"].toBool(assets->isFavorite(key));
        if(!preview && !args["confirm"].toBool())return error("Saving library preferences requires confirm=true.");
        auto label=asset_names::label(library,key);
        if(args.contains("label")) {
            label=args["label"].toString().trimmed();
            const auto issue=asset_names::organize(library,assets->removed,key,label,false,preview);
            if(!issue.isEmpty())return error(issue);
        }
        if(!preview) {
            if(args.contains("category")) assets->categories.assign(key,group);
            if(args.contains("favorite")) assets->setFavorite(key,favorite);
            refreshAssets(key);
            if(args.contains("label"))assetBrowser->labelChanged();
        }
        return {{"asset",key},{"displayName",label},{"category",group},{"favorite",favorite},{"revision",revision}};
    }
    try {
        if(name=="asset.inspect") {
            const auto &a=library.constFind(key).value();
            auto result=info(key,a);
            result["revision"]=revision;
            if(a.terrain) result["terrain"]=a.terrain->json();
            else if(a.billboard.isEmpty()) {
                auto document=author::Document::fromAsset(a);
                result["recipe"]=document.generator;
                result["triangles"]=document.mesh.size();
                result["animation"]=document.animation();
                result["budget"]=author::budget(document,"Standard");
                if(args["texture"].toBool()) result["texture"]=Obj{{"width",a.textureWidth()},{"height",a.textureHeight()},
                    {"rgb565le",QString::fromLatin1(a.texture.toHex())}};
                if(args["geometry"].toBool() || args.contains("pose")) {
                    int pose=args["pose"].toInt(-1);
                    if(args.contains("pose") && (pose<0 || pose>=document.clip.poses.size())) return error("Unknown pose.");
                    const auto mesh=pose<0?document.mesh:document.posed(pose);
                    result["diagnostics"]=author::inspectMesh(mesh).json();
                    result["uvDiagnostics"]=studio_mcp::uvDiagnostics(document);
                    Arr faces;
                    for(const auto &face:mesh) {
                        Arr vertices,uv;
                        for(const auto &v:face.v) {
                            vertices.append(Arr{v.p.x(),v.p.y(),v.p.z()});
                            uv.append(Arr{v.uv.x(),v.uv.y()});
                        }
                        faces.append(Obj{{"vertices",vertices},{"mate",face.mate},{"uv",uv},{"color",QColor::fromRgb(author::unpack565(face.color)).name()}});
                    }
                    result["faces"]=faces;
                }
            } else {
                result["views"]=a.directions;
                result["poses"]=a.poses;
                result["resolution"]=a.resolution;
            }
            return result;
        }
        author::Document doc;
        auto draft=args["recipe"].toObject();
        if(generate && preview && args["recipe"].isObject() && draft.isEmpty() && !args.contains("commands") &&
           !args.contains("style") && !args.contains("colors") && !args.contains("profile") && !args.contains("mode") &&
           !args.contains("count") && !args.contains("batchSeed") && !args.contains("bakeBillboard") &&
           !args.contains("walk") && !args.contains("directions") && !args.contains("size"))
            return {{"recipe",Obj{}},{"triangles",0},{"revision",revision}};
        if(generate) {
            if(args.contains("style")) draft=author::styledRecipe(draft,args["style"].toInt(-1),args["colors"].toArray());
            else if(args.contains("colors"))return error("Choose Custom style with six colors.");
            if(args.contains("commands") && !args["commands"].isArray())return error("Supply an array of graph commands.");
            for(auto cmd:args["commands"].toArray()) draft=author::graphEdit(draft,cmd.toObject());
        }
        auto profile=args["profile"].toString("Standard");
        if(generate && args.contains("profile"))draft=author::fitDetail(draft,profile);
        if(generate && !args["bakeBillboard"].toBool() && (args.contains("walk") || args.contains("directions") || args.contains("size")))
            return error("Choose bakeBillboard for billboard settings.");
        if(generate && (args.contains("mode") || args.contains("count") || args.contains("batchSeed"))) {
            if(!preview) return error("Preview variations first. Commit a selected recipe without batch options.");
            if(args.contains("profile") || args.contains("bakeBillboard"))return error("Apply output options to one selected recipe.");
            Arr items;
            for(const auto &recipe:author::variations(draft,args["mode"].toString("all"),
                    args.value("count").toInt(args.contains("count")?-1:int(author::variationCount.initial)),
                    args.value("batchSeed").toInt(args.contains("batchSeed")?-1:int(author::variationSeed.initial)))) {
                auto sample=author::generate(recipe);
                items.append(Obj{{"recipe",recipe},{"triangles",int(sample.mesh.size())}});
            }
            return {{"variations",items},{"revision",revision}};
        }
        Obj selectionInfo;
        bool nameOnly=false;
        const auto title=args["name"].toString().trimmed();
        if(generate) doc=author::generate(draft);
        else {
            if (create) {
                const auto type=args["primitive"].toString();
                const auto size=args["size"].toDouble(1);
                if (!author::primitives.contains(type) || !(size>=.001 && size<=10000))
                    return error("Choose a primitive from asset.generators and a size from 0.001 to 10000.");
                author::primitive(doc.mesh,type,size,{},0xffff);
            } else {
                const auto &base=library.constFind(key).value();
                if(!base.picoCalcMesh()) return error("Choose a model with editable triangles.");
                doc=author::Document::fromAsset(base);
            }
            const bool uvEdit = args.contains("projectUV") || args.contains("uv");
            if (args.contains("uv") && (args.contains("operation") || args.contains("precision") ||
                                       args["bakeBillboard"].toBool()))
                return error("Apply UV and geometry or billboard operations separately.");
            author::Pick pick;
            pick.mode=author::Triangles;
            if(args.contains("faces")) {
                for(auto v:args["faces"].toArray()) {
                    int i=v.toInt(-1);
                    if(i<0 || i>=doc.mesh.size()) return error("Unknown triangle index.");
                    pick.items.insert(i);
                }
                if(pick.items.isEmpty()) return error("Choose at least one face.");
            } else pick.all(doc.mesh);
            if (args.contains("operation") || args.contains("selection") || args.contains("precision")) {
                const auto op=args["operation"].toString();
                if (args.contains("operation") && !author::meshOperationNames().contains(op)) return error("Choose a mesh operation from asset.generators.");
                const int axis=args["axis"].toInt(-1);
                const double amount=args["amount"].toDouble(10001);
                if ((args.contains("axis") && (axis<0 || axis>2)) ||
                    (args.contains("amount") && !(amount>=-10000 && amount<=10000)))
                    return error("Choose axis 0–2 and Amount between -10000 and 10000.");
                if (args.contains("edges") || args.contains("vertices")) {
                    if (args.contains("faces") || (args.contains("edges") && args.contains("vertices")))
                        return error("Use one selection mode.");
                    pick.mode=args.contains("edges") ? author::Edges : author::Vertices;
                    pick.items.clear();
                    for (auto v:args[pick.mode==author::Edges ? "edges" : "vertices"].toArray()) {
                        const int i=v.toInt(-1);
                        if (i<0 || i>=doc.mesh.size()*3) return error("Unknown triangle corner.");
                        author::Pick selected;
                        selected.mode=pick.mode;
                        selected.select(doc.mesh, i/3, i%3, false);
                        pick.items.unite(selected.items);
                    }
                    if (pick.items.isEmpty()) return error("Choose a triangle corner.");
                }
            } else if (args.contains("edges") || args.contains("vertices") || args.contains("axis") || args.contains("amount"))
                return error("Supply a mesh operation.");
            if(args.contains("selection")) author::extendSelection(doc.mesh,pick,args["selection"].toString());
            if (pick.items.isEmpty() && (args.contains("scale") || args.contains("offset") || uvEdit))
                return error("The selection is empty. Select geometry before transforming or projecting UVs.");
            if(args.contains("precision")) {
                if(args.contains("operation") || !args.contains("amount"))
                    return error("Use precision with amount and without operation.");
                author::preciseTransform(doc,pick,args["linked"].toBool(true),args["precision"].toString(),
                                         args["axis"].toInt(0),args["amount"].toDouble());
            } else if(args.contains("linked") || (!args.contains("operation") && (args.contains("axis") || args.contains("amount"))))
                return error("Use linked with precision and axis or amount with a transform or operation.");
            if(args.contains("selection") || args.contains("precision")) {
                auto sorted=pick.items.values();
                std::sort(sorted.begin(),sorted.end());
                Arr indices;
                for(int i:sorted) indices.append(i);
                auto size=author::dimensions(doc.mesh,pick);
                selectionInfo={{"mode",pick.mode==author::Vertices?"vertices":pick.mode==author::Edges?"edges":"faces"},
                               {"indices",indices},{"dimensions",Arr{size.x(),size.y(),size.z()}}};
            }
            if(!args.contains("precision") && !args.contains("operation") && !args.contains("scale") && !args.contains("offset") && !args.contains("color") &&
               !args.contains("removePart") && !args.contains("animation") && !args.contains("texture") && !uvEdit && !args["bakeBillboard"].toBool())
            {
                if(args.contains("selection")) {
                    if(!preview || args.contains("id") || args.contains("all") || args.contains("saveToLibrary"))
                        return error("Selection alone requires preview without assignment or saving.");
                    return {{"selection",selectionInfo},{"revision",revision},{"triangles",doc.mesh.size()}};
                }
                if(!create) {
                    const auto &base=library.constFind(key).value();
                    if(args.contains("faces") || title==base.name || !asset_names::valid(title))
                        return error("Supply a different single-line name, a model edit or a billboard bake.");
                    nameOnly=base.imported();
                }
            }
            if(args.contains("scale") || args.contains("offset")) {
                if(doc.clip.active()) return error("Use part transforms for animated models.");
                auto vector=[&](const QString &field,double low,double high,author::V fallback) {
                    if(!args.contains(field)) return fallback;
                    auto data=args[field].toArray();
                    author::require(data.size()==3,"Use three components for "+field+".");
                    for(int i=0;i<3;++i) {
                        const double value=data[i].toDouble(low-1);
                        author::require(value>=low && value<=high,"Invalid "+field+" component.");
                        fallback[i]=value;
                    }
                    return fallback;
                };
                auto scale=vector("scale",.01,80,{1,1,1}),offset=vector("offset",-worldRadius,worldRadius,{});
                author::transform(doc.mesh,pick,true,pick.center(doc.mesh),offset,{},scale);
            }
            if(args.contains("color")) {
                const auto color=args["color"].toString();
                if(!QRegularExpression("^#[0-9A-Fa-f]{6}$").match(color).hasMatch()) return error("Use #RRGGBB.");
                if(!doc.texture.isNull()) return error("Choose an untextured mesh to paint face colors.");
                author::modelTool(doc,pick,"Paint faces",0,0,author::pack565(QColor(color).rgb()));
            }
            if(args.contains("animation")) doc.setAnimation(args["animation"].toObject());
            if(args.contains("removePart"))doc.removePart(args["removePart"].toInt(-1));
            if(args.contains("texture")) studio_mcp::paintTexture(doc,args["texture"].toObject());
            const bool uvChanged = uvEdit && studio_mcp::editUV(doc, pick, args);
            if (args.contains("operation")) {
                const auto op=args["operation"].toString();
                author::modelTool(doc,pick,op,args["amount"].toDouble(op=="Decimate" ? 50 : .1),args["axis"].toInt(0),0xffff);
                if (doc.mesh.isEmpty()) {
                    if (preview && !args["bakeBillboard"].toBool() && !args.contains("id") && !args.contains("all"))
                        return {{"recipe",Obj{}},{"triangles",0},{"revision",revision}};
                    return error("An empty draft cannot be saved or assigned.");
                }
            }
            if (!nameOnly && (uvChanged || !uvEdit || args.contains("texture") || args.contains("operation") ||
                args.contains("precision") || args.contains("scale") || args.contains("offset") ||
                args.contains("color") || args.contains("animation") || args.contains("removePart")))
                doc.generator = {};
        }
        const bool bake=args["bakeBillboard"].toBool();
        if(bake && generate)author::generatedBoard(doc,args["walk"].toBool(),args["directions"].toInt(8),args["size"].toInt(16));
        else if(bake) doc.bake(0);
        // A pure rename preserves the original mesh, recipe, UVs and animation bytes.
        auto compiled=nameOnly?library.value(key):doc.compile(title,bake);
        if(nameOnly)compiled.name=title;
        Asset checked;
        QString issue;
        if(!unpackAsset(compiled.pack(),checked,issue)) return error(issue);
        std::optional<Asset> source;
        if(generate && bake) source=doc.compile(asset_names::suffixed(checked.name," source"),false);
        const auto saved=checked.key();
        QList<int> rows;
        Arr affected;
        if(args.contains("id") || args["all"].toBool()) {
            auto problem=modelTargets(key,QUuid(args["id"].toString()),args["all"].toBool(),bake,rows);
            if(!problem.isEmpty())return error(problem);
            if(saved==key)rows.clear();
            for(int i:rows) affected.append(scene.objects.at(i).id.toString(QUuid::WithoutBraces));
        }
        if(!preview) {
            if(args["saveToLibrary"].toBool()) {
                bool added=!library.contains(saved);
                if(source && !storeAsset(*source,library,issue)) return error(issue);
                if(!storeAsset(checked,library,issue)) return error(issue);
                if(generate && added) assets->categories.assign(saved,author::generatorFor(doc.generator)->category);
                if(!project_assets::projectId(project).isEmpty()) {
                    project_assets::Store store(QFileInfo(project).absoluteDir());
                    issue=store.addModel(checked);
                    if(issue.isEmpty() && source)issue=store.addModel(*source);
                    if(!issue.isEmpty()) return error("Saved in the library only. "+issue);
                }
            } else {
                if(assets->removed.contains(saved)) return error("Choose another name for this previously removed asset.");
                if(source) {
                    if(assets->removed.contains(source->key()))return error("Choose a new name for the source model.");
                    library.insert(source->key(),*source);
                }
                library.insert(saved,checked);
            }
            refreshAssets(saved);
            if(!affected.isEmpty()) assignModel(saved,rows);
        }
        auto result=info(saved,checked);
        if(!selectionInfo.isEmpty()) result["selection"]=selectionInfo;
        if(!generate && !bake) result["budget"]=author::budget(doc,"Standard");
        if(generate) {
            result["recipe"]=draft;
            result["budget"]=author::budget(doc,profile);
            if(source)result["sourceAsset"]=source->key();
            Obj exposed;
            for (const auto &f:author::exposedFields(draft))
                exposed[f.key]=Obj{{"label",f.label},{"value",author::fieldValue(draft,f.key)}};
            result["exposed"]=exposed;
        }
        if (name=="asset.edit" && !bake && (args["geometry"].toBool() || args.contains("uv") || args.contains("projectUV")))
            result["uvDiagnostics"] = studio_mcp::uvDiagnostics(doc);
        if (name=="asset.edit" && args["geometry"].toBool() && !bake) {
            result["diagnostics"]=author::inspectMesh(doc.mesh).json();
            Arr faces;
            for (const auto &face : doc.mesh) {
                Arr vertices, uv;
                for (const auto &v : face.v) {
                    vertices.append(Arr{v.p.x(),v.p.y(),v.p.z()});
                    uv.append(Arr{v.uv.x(),v.uv.y()});
                }
                Obj item{{"vertices",vertices},{"mate",face.mate}};
                if (doc.mapped) item["uv"] = uv;
                faces.append(item);
            }
            result["faces"]=faces;
        }
        if(args.contains("removePart"))result["animation"]=doc.animation();
        result["affected"]=affected;
        result["revision"]=revision;
        return result;
    } catch(const QString &issue) {return error(issue);}
}
