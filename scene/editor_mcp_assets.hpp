#pragma once
#include "asset_generator.hpp"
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
    if(!doc.mapped) {
        author::Pick all;
        all.mode=author::Triangles;
        all.all(doc.mesh);
        author::project(doc.mesh,all.faces(doc.mesh));
        doc.mapped=true;
    }
}
}

QJsonObject Editor::assetTool(const QString &name,const QJsonObject &args) {
    using studio_mcp::error;
    using Obj=QJsonObject;
    using Arr=QJsonArray;
    const auto key=args["asset"].toString();
    const bool preview=args["preview"].toBool();
    auto info=[&](const QString &id,const Asset &a) {
        return Obj{{"asset",id},{"name",a.name},{"category",assets->categories.get(id)},
            {"favorite",assets->isFavorite(id)},{"triangles",a.faces.size()},{"animated",a.animatedMesh},
            {"type",a.terrain?"terrain":a.billboard.isEmpty()?"mesh":"billboard"},{"textured",!a.texture.isEmpty()}};
    };
    if(name=="asset.list") {
        Arr items,keys;
        for(auto it=library.cbegin();it!=library.cend();++it) if(!assets->removed.contains(it.key())) {
            keys.append(it.key());items.append(info(it.key(),it.value()));
        }
        return {{"assets",keys},{"items",items},{"revision",revision}};
    }
    if(name=="asset.generators") {
        Arr entries;
        for(const auto &g:author::generators()) {
            Obj fields;
            for(const auto &p:g.fields) fields[p.key]=Obj{{"label",p.label},{"min",p.minimum},{"max",p.maximum},
                {"decimals",p.decimals},{"choices",Arr::fromStringList(p.choices)}};
            entries.append(Obj{{"kind",g.name},{"recipe",g.defaults()},{"fields",fields}});
        }
        return {{"generators",entries},{"revision",revision}};
    }
    const bool generate=name=="asset.generate";
    if(!generate && !library.contains(key)) return error("Unknown asset.");
    if(name=="asset.organize") {
        if(assets->removed.contains(key) || (!args.contains("category") && !args.contains("favorite")))
            return error("Choose a library asset and specify category or favorite.");
        const auto group=args["category"].toString(assets->categories.get(key)).trimmed();
        if(group.size()>80 || group.contains('\n')) return error("Choose a short category name.");
        const auto favorite=args["favorite"].toBool(assets->isFavorite(key));
        if(!preview) {
            if(!args["confirm"].toBool()) return error("Saving library preferences requires confirm=true.");
            if(args.contains("category")) assets->categories.assign(key,group);
            if(args.contains("favorite")) assets->setFavorite(key,favorite);
            refreshAssets(key);
        }
        return {{"asset",key},{"category",group},{"favorite",favorite},{"revision",revision}};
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
                if(args["texture"].toBool()) result["texture"]=Obj{{"width",a.textureWidth()},{"height",a.textureHeight()},
                    {"rgb565le",QString::fromLatin1(a.texture.toHex())}};
                if(args["geometry"].toBool() || args.contains("pose")) {
                    int pose=args["pose"].toInt(-1);
                    if(args.contains("pose") && (pose<0 || pose>=document.clip.poses.size())) return error("Unknown pose.");
                    const auto mesh=pose<0?document.mesh:document.posed(pose);
                    Arr faces;
                    for(const auto &face:mesh) {
                        Arr vertices,uv;
                        for(const auto &v:face.v) {
                            vertices.append(Arr{v.p.x(),v.p.y(),v.p.z()});
                            uv.append(Arr{v.uv.x(),v.uv.y()});
                        }
                        faces.append(Obj{{"vertices",vertices},{"uv",uv},{"color",QColor::fromRgb(author::unpack565(face.color)).name()}});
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
        if(generate) doc=author::generate(args["recipe"].toObject());
        else {
            const auto &base=library.constFind(key).value();
            if(!base.picoCalcMesh()) return error("Choose a model with editable triangles.");
            doc=author::Document::fromAsset(base);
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
            if(!args.contains("scale") && !args.contains("offset") && !args.contains("color") &&
               !args.contains("removePart") && !args.contains("animation") && !args.contains("texture") && !args.contains("projectUV") && !args["bakeBillboard"].toBool())
                return error("Supply a model edit or request a billboard bake.");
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
            if(args.contains("projectUV")) {
                const int axis=args["projectUV"].toInt(-2);
                if(axis< -1 || axis>2) return error("Choose -1 for automatic projection or axis 0–2.");
                author::project(doc.mesh,pick.faces(doc.mesh),axis);
                doc.mapped=true;
            }
            doc.generator={};
        }
        const bool bake=args["bakeBillboard"].toBool();
        if(bake) doc.bake(0);
        const auto compiled=doc.compile(args["name"].toString(),bake);
        Asset checked;
        QString issue;
        if(!unpackAsset(compiled.pack(),checked,issue)) return error(issue);
        const auto saved=checked.key();
        const int index=scene.objectIndex(QUuid(args["id"].toString()));
        const bool all=args["all"].toBool();
        Arr affected;
        if(args.contains("id") || all) {
            if(index<0 || scene.objects.at(index).asset!=key || scene.objects.at(index).placement ||
               !scene.objects.at(index).selectable() || (scene.arena && key=="humanoid"))
                return error("Choose an unlocked instance of this model.");
            for(int i=0;i<scene.objects.size();++i) {
                const auto &o=scene.objects.at(i);
                if((i==index || all) && !o.placement && !o.editor->locked && o.asset==key && saved!=key)
                {
                    if(bake && (o.rotationX || o.rotationZ)) return error("Clear pitch and roll before assigning a billboard.");
                    affected.append(o.id.toString(QUuid::WithoutBraces));
                }
            }
        }
        if(!preview) {
            if(args["saveToLibrary"].toBool()) {
                if(!storeAsset(checked,library,issue)) return error(issue);
                if(!project_assets::projectId(project).isEmpty()) {
                    issue=project_assets::Store(QFileInfo(project).absoluteDir()).addModel(checked);
                    if(!issue.isEmpty()) return error("Saved in the library only. "+issue);
                }
            } else {
                if(assets->removed.contains(saved)) return error("Choose another name for this previously removed asset.");
                library.insert(saved,checked);
            }
            refreshAssets(saved);
            if(!affected.isEmpty()) assignModel(key,saved,index,all);
        }
        auto result=info(saved,checked);
        if(args.contains("removePart"))result["animation"]=doc.animation();
        result["affected"]=affected;
        result["revision"]=revision;
        return result;
    } catch(const QString &issue) {return error(issue);}
}
