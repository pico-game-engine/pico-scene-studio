#include "sprite_studio.hpp"
#include <QPainter>
#include <QHash>
#include <algorithm>

namespace sprites {
namespace {
QImage clearImage(QSize size) {
    QImage out(size,QImage::Format_ARGB32);
    out.fill(Qt::transparent);
    return out;
}
bool validName(QString s) {
    return !s.trimmed().isEmpty() && s.size()<=64 &&
           std::all_of(s.cbegin(),s.cend(),[](QChar c){return c.isPrint();});
}
bool validMark(const Obj &mark,QSize size) {
    auto valid=[](const QString &s){return s.size()<=24 && s==s.trimmed() && validName(s);};
    auto inside=[size](QJsonValue v){
        const auto xy=v.toArray();
        return xy.size()==2 && xy[0].toInt(-1)>=0 && xy[0].toInt()<=size.width() &&
               xy[1].toInt(-1)>=0 && xy[1].toInt()<=size.height();
    };
    for(auto key:mark.keys()) {
        auto value=mark[key];
        if(key=="clip" || key=="event") {
            if(!valid(value.toString()))return false;
        } else if(key=="pivot") {
            if(!inside(value))return false;
        } else if(key=="points") {
            auto points=value.toObject();
            if(!value.isObject() || points.size()>8)return false;
            for(auto name:points.keys())if(!valid(name) || !inside(points[name]))return false;
        } else return false;
    }
    return true;
}
QString part(Sequence &seq,int index,Obj args) {
    const auto selection=args.take("region").toArray();
    if(selection.isEmpty())return seq.modifyCell(index,args);
    QRect rect(selection.at(0).toInt(-1),selection.at(1).toInt(-1),selection.at(2).toInt(),selection.at(3).toInt());
    auto &image=seq.frames[index];
    if(selection.size()!=4 || rect.isEmpty() || !image.rect().contains(rect))return "Select a rectangle inside the frame.";
    const QString op=args["action"].toString();
    if(op=="shift") {
        int dx=args["dx"].toInt(-999),dy=args["dy"].toInt(-999);
        if(dx< -image.width() || dx>image.width() || dy< -image.height() || dy>image.height())
            return "Move within one frame.";
        auto patch=image.copy(rect);
        QPainter p(&image);
        p.setCompositionMode(QPainter::CompositionMode_Source);
        p.fillRect(rect,Qt::transparent);
        p.setCompositionMode(QPainter::CompositionMode_SourceOver);
        p.drawImage(rect.topLeft()+QPoint(dx,dy),patch);
        return {};
    }
    const bool local=QStringList{"rotate","flipX","flipY","clear","fill"}.contains(op) || args.contains("png");
    Sequence patch;
    patch.frames={local?image.copy(rect):image};
    patch.base={seq.base.isEmpty()?image:seq.base.value(index,seq.base.first())};
    if(op=="fill"){
        args["x"]=args["x"].toInt(-1)-rect.left();
        args["y"]=args["y"].toInt(-1)-rect.top();
    }
    if(args.contains("copyFrom")) {
        int n=args.take("copyFrom").toInt(-1);
        if(n<0 || n>=seq.frames.size())return "Choose a source frame.";
        patch.frames[0]=seq.frames[n];
    }
    int zero=0;
    auto issue=patch.modifyCell(zero,args);
    if(!issue.isEmpty())return issue;
    QPainter p(&image);
    p.setCompositionMode(QPainter::CompositionMode_Source);
    p.drawImage(rect.topLeft(),local?patch.frames[0]:patch.frames[0].copy(rect));
    return {};
}
}

QImage Sequence::composite(int i,const QImage &replacement) const {
    if(layers.isEmpty())return replacement.isNull()?frames[i]:replacement;
    // A one-layer document must preserve the RGB bytes of transparent pixels.
    if(layers.size()==1 && layers.first().visible)
        return replacement.isNull()?layers.first().cells[i]:replacement;
    auto image=clearImage(frames[i].size());
    QPainter p(&image);
    for(int n=0;n<layers.size();++n)if(layers[n].visible)
        p.drawImage(0,0,n==layer && !replacement.isNull()?replacement:layers[n].cells[i]);
    return image;
}
void Sequence::flatten() {
    if(!layers.isEmpty())for(int i=0;i<frames.size();++i)frames[i]=composite(i);
}
Obj Sequence::document() const {
    Array times,stack;
    QHash<qint64,QString> encoded;
    for(int n:holds)times.append(n);
    auto write=[&](const Layer &item){
        Array cells;
        for(const auto &cell:item.cells) {
            auto &png=encoded[cell.cacheKey()];
            if(png.isEmpty())png=encode(cell);
            cells.append(png);
        }
        stack.append(Obj{{"name",item.name},{"visible",item.visible},{"cells",cells}});
    };
    if(layers.isEmpty())write({"Base",frames});
    else for(const auto &item:layers)write(item);
    Obj data{{"version",1},{"name",title},{"layer",layer},{"layers",stack},{"holds",times},{"ticks",ticks}};
    if(!marks.isEmpty())data["marks"]=marks;
    return data;
}
QString Sequence::restore(const Obj &object) {
    Sequence out=*this;
    const auto times=object["holds"].toArray(),stack=object["layers"].toArray();
    const bool fresh=frames.isEmpty();
    if(object["version"]!=1 || times.isEmpty() || times.size()>(fresh?16:frames.size()) ||
       (!fresh && times.size()!=frames.size()) || stack.isEmpty() || stack.size()>8 || (tile && stack.size()!=1))
        return "Invalid sprite document or incompatible frame count.";
    out.layers.clear();
    out.holds.clear();
    out.layer=object["layer"].toInt(-1);
    out.ticks=object["ticks"].toInt();
    if(out.layer<0 || out.layer>=stack.size() || out.ticks<1 || out.ticks>30)return "Invalid layer or timing.";
    if(fresh) {
        out.title=object["name"].toString();
        if(!validName(out.title) || out.title.contains('/') || out.title.contains('\\') || out.title.contains(':') ||
           out.title.contains('.') || out.title.size()>36)return "Choose a valid sprite name.";
    }
    for(auto raw:times) {
        if(raw.toInt()<1 || raw.toInt()>30 || (!prop && raw!=1))return "Invalid frame hold.";
        out.holds<<raw.toInt();
    }
    QSize size=fresh?QSize():frames.first().size();
    // Copies of the same cell share pixels until painted. Discard the lookup
    // table with this import so replacing the source cannot retain stale frames.
    QHash<QString,QImage> decoded;
    for(auto raw:stack) {
        const auto data=raw.toObject();
        Layer item{data["name"].toString(),{},data["visible"].toBool()};
        auto cells=data["cells"].toArray();
        if(!validName(item.name) || !data["visible"].isBool() || cells.size()!=times.size())
            return "Check layer name, visibility and frame count.";
        for(auto cell:cells) {
            const auto png=cell.toString();
            auto &image=decoded[png];
            if(image.isNull())image=decode(png,size);
            if(image.isNull() || (fresh && (image.width()>128 || image.height()>128)))return "Invalid layer image.";
            size=image.size();
            item.cells.append(image);
        }
        out.layers.append(item);
    }
    if(fresh) {
        out.frames=out.layers.first().cells;
        out.names.fill("Loop",times.size());
        out.perFrameReset=true;
    }
    out.marks=object["marks"].toArray();
    if(object.contains("marks") && (tile || out.marks.size()!=times.size()))return "Check the frame markers.";
    for(auto m:out.marks)if(!m.isObject() || !validMark(m.toObject(),size))return "Invalid frame marker.";
    out.flatten();
    if(fresh)out.base=out.frames;
    *this=out;
    return {};
}

QString Sequence::modify(int &index,const Obj &args) {
    if(index<0 || index>=frames.size())return "Select an existing frame.";
    const auto op=args["action"].toString();
    int selected=args.contains("layer")?args["layer"].toInt(-1):layer;
    if(selected<0 || selected>=qMax(1,int(layers.size())))return "Choose an existing layer.";
    layer=selected;
    if(op.endsWith("Layer")) {
        if(tile)return "Tile slots use a single layer.";
        if(layers.isEmpty())layers.append({"Base",frames});
        auto name=args["name"].toString("Layer "+QString::number(layers.size()+1)).trimmed();
        if(!validName(name))return "Give the layer a short name.";
        if(op=="addLayer" || op=="duplicateLayer") {
            if(layers.size()>=8)return "Use up to eight layers.";
            auto cells=layers[layer].cells;
            if(op=="addLayer")cells.fill(clearImage(frames.first().size()));
            layers.insert(layer+1,Layer{name,cells});
            ++layer;
        } else if(op=="removeLayer") {
            if(layers.size()==1)return "Keep at least one layer.";
            layers.removeAt(layer);
            layer=qMin(layer,int(layers.size())-1);
        } else if(op=="moveLayer") {
            int to=args["to"].toInt(-1);
            if(to<0 || to>=layers.size())return "Choose a layer position.";
            layers.move(layer,to);layer=to;
        } else if(op=="renameLayer") {
            if(!args["name"].isString())return "Provide a layer name.";
            layers[layer].name=name;
        } else if(op=="showLayer") {
            if(!args["visible"].isBool())return "Choose whether to show the layer.";
            layers[layer].visible=args["visible"].toBool();
        } else if(op!="selectLayer")return "Unknown layer operation.";
        if(op!="selectLayer" && op!="renameLayer" && op!="addLayer")flatten();
        return {};
    }
    const bool structure=QStringList{"blank","duplicate","reverse","moveFrame","remove"}.contains(op);
    if(structure) {
        if(args.contains("through") || args.contains("region"))return "Change frame order outside the editing range.";
        auto command=args;
        for(auto key:{"pixels","png","copyFrom","hold","ticks"})command.remove(key);
        const int from=index;
        auto issue=modifyCell(index,command);
        if(!issue.isEmpty())return issue;
        if(!marks.isEmpty()) {
            if(op=="blank" || op=="duplicate")marks.insert(index,op=="blank"?Obj{}:marks.at(from).toObject());
            else if(op=="remove")marks.removeAt(from);
            else if(op=="reverse") {
                Array reversed;
                for(auto m:marks)reversed.prepend(m);
                marks=reversed;
            } else marks.insert(index,marks.takeAt(from));
        }
        for(auto &item:layers) {
            if(op=="blank" || op=="duplicate") {
                auto copy=op=="blank"?clearImage(frames[0].size()):item.cells[from];
                item.cells.insert(index,copy);
            } else if(op=="remove")item.cells.removeAt(from);
            else if(op=="reverse")std::reverse(item.cells.begin(),item.cells.end());
            else item.cells.move(from,index);
        }
        auto rest=args;
        rest.remove("action");
        return modify(index,rest);
    }
    int last=args.contains("through")?args["through"].toInt(-1):index;
    if(last<index || last>=frames.size())return "Choose a valid inclusive frame range.";
    if(op=="mark") {
        if(tile || (!prop && frames.first().size()==QSize(320,240)) || !args["mark"].isObject())return "Provide frame markers for a sprite.";
        auto next=marks;
        if(next.isEmpty())for(int i=0;i<frames.size();++i)next.append(Obj{});
        auto patch=args["mark"].toObject();
        for(int i=index;i<=last;++i) {
            auto m=args["merge"].toBool()?next.at(i).toObject():Obj{};
            for(auto k:patch.keys()) {
                if(k=="points" && args["merge"].toBool() && patch[k].isObject()) {
                    auto points=m[k].toObject(),edits=patch[k].toObject();
                    for(auto label:edits.keys()) {
                        if(edits[label].isNull())points.remove(label);
                        else points[label]=edits[label];
                    }
                    if(points.isEmpty())m.remove(k);else m[k]=points;
                } else if(patch[k].isNull())m.remove(k);
                else m[k]=patch[k];
            }
            if(!validMark(m,frames[i].size()))return "Use names up to 24 letters and points inside the frame.";
            next[i]=m;
        }
        marks=std::all_of(next.cbegin(),next.cend(),[](QJsonValue m){return m.toObject().isEmpty();})?Array{}:next;
        return {};
    }
    if(args.contains("region") && args["region"].toArray().size()!=4)return "Provide x, y, width and height.";
    auto pixels=args;
    pixels.remove("hold");pixels.remove("ticks");
    const bool painting=!op.isEmpty() || pixels.contains("pixels") || pixels.contains("png") || pixels.contains("copyFrom");
    if(painting && !layers.isEmpty() && !layers[layer].visible)return "Show the layer before painting.";
    if(args.contains("ticks") || args.contains("hold")) {
        if(!prop)return "Gameplay poses have fixed timing.";
        if(args.contains("ticks")) {
            int value=args["ticks"].toInt();
            if(value<1 || value>30)return "Use 1–30 ticks.";
            ticks=value;holds.fill(ticks);
        }
        if(args.contains("hold")) {
            int value=args["hold"].toInt();
            if(value<1 || value>30)return "Use 1–30 ticks.";
            for(int i=index;i<=last;++i)holds[i]=value;
        }
    }
    if(!painting)return {};
    if(!layers.isEmpty())frames.swap(layers[layer].cells);
    QString issue;
    if(layer>0 && op=="reset")pixels["action"]="clear";
    for(int i=index;i<=last && issue.isEmpty();++i)issue=part(*this,i,pixels);
    if(!layers.isEmpty()) {
        frames.swap(layers[layer].cells);
        for(int i=index;i<=last;++i)frames[i]=composite(i);
    }
    return issue;
}
}
