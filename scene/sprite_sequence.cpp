#include "sprite_studio.hpp"
#include "asset_generator.hpp"
#include <QBuffer>
#include <QImageReader>
#include <QPainter>
#include <QRegularExpression>
#include <algorithm>

namespace sprites {
namespace {
QImage blank(QSize size) {
    QImage image(size,QImage::Format_ARGB32);
    image.fill(Qt::transparent);
    return image;
}
int number(const Obj &o,const QString &key,int fallback) {
    return o.contains(key)?o[key].toInt(-10000):fallback;
}
QString importSheet(Sequence &seq,const Obj &source) {
    const auto png=source["sheet"].toString();
    if(png.size()>4*1024*1024)return "Choose a PNG sheet up to 3 MB.";
    QBuffer bytes;
    bytes.setData(QByteArray::fromBase64(png.toLatin1(),QByteArray::AbortOnBase64DecodingErrors));
    bytes.open(QIODevice::ReadOnly);
    QImageReader reader(&bytes,"png");
    const auto size=reader.size();
    if(size.isEmpty() || size.width()>2048 || size.height()>2048 || size.width()*size.height()>16*128*128)
        return "Choose a PNG with at most 16 frames of 128 × 128.";
    auto sheet=reader.read().convertToFormat(QImage::Format_ARGB32);
    if(sheet.isNull())return "Cannot read the PNG sheet.";
    const auto timing=sheet.text("StudioHolds").split(',',Qt::SkipEmptyParts);
    const int w=number(source,"width",size.width()/qMax(1,int(timing.size())));
    const int h=number(source,"height",size.height());
    if(w<1 || w>128 || h<1 || h>128 || size.width()%w || size.height()%h ||
       (size.width()/w)*(size.height()/h)>16)
        return "Choose a frame size up to 128 × 128 that divides the sheet into 1–16 cells.";
    const bool timed=timing.size()==size.width()/w && size.height()==h;
    for(int y=0;y<size.height();y+=h)for(int x=0;x<size.width();x+=w) {
        const int hold=timed?timing[x/w].toInt():1;
        if(hold<1 || hold>30)return "Invalid PNG frame timing.";
        auto frame=blank({w,h});
        QPainter p(&frame);p.drawImage(0,0,sheet,x,y,w,h);p.end();
        seq.append(frame,hold);
    }
    return {};
}
QString render(Sequence &seq,const Obj &source,const Library &library,const author::Document *model) {
    const auto key=source["asset"].toString();
    auto asset=library.constFind(key);
    if(!model && (asset==library.cend() || key=="terrain" || asset->terrain || !asset->billboard.isEmpty()))
        return "Select a 3D mesh in the Asset Library.";
    try {
        auto doc=model?*model:author::Document::fromAsset(*asset);
        auto &c=doc.clip;
        const auto mode=source["mode"].toString(c.poses.size()>1?"poses":"turntable");
        if(mode=="walk")author::walkCycle(doc);
        const bool multiple=mode=="directions" || mode=="walk";
        if(!multiple && mode!="poses" && mode!="turntable" && mode!="still")
            return "Choose poses, directions, walk, turntable or still.";
        const int pose=number(source,"pose",0);
        const int first=number(source,"first",0),last=number(source,"last",c.poses.size()-1);
        if((mode=="poses" || multiple) && (first<0 || last<first || last>=c.poses.size()))
            return "Choose an existing pose range.";
        c.animated=mode=="poses" || multiple;
        c.views=mode=="turntable" || multiple?number(source,"count",8):1;
        if(multiple && ((c.views!=4 && c.views!=8) || last-first+1>16/c.views))
            return "Choose 4 or 8 directions and at most 16 frames in total.";
        c.side=number(source,"size",32);
        c.front=number(source,"front",c.front);
        c.elevation=source.contains("elevation")?source["elevation"].toDouble(-200):c.elevation;
        c.outline=source["outline"].toBool();
        c.palette=source["palette"].toBool();
        if((!c.animated && (pose<0 || pose>=c.poses.size())) || c.side<8 || c.side>128 || c.views<1 || c.views>16 ||
           (c.animated && c.poses.size()>16) || c.front<0 || c.front>3 || c.elevation< -45 || c.elevation>75)
            return "Check the pose, angle, size (8–128 px) and number of frames (1–16).";
        doc.bake(c.animated?0:pose);
        const int hold=c.animated?qRound(qBound(1.,1000./(120*c.fps),30.)):1;
        // Bake against the whole motion so separate trims share the same camera.
        for(int i=0;i<doc.sheet.frames.size();++i)
            if(!c.animated || (i/c.views>=first && i/c.views<=last))seq.append(doc.sheet.frames[i],hold);
    } catch(const QString &error) {return error;}
    return {};
}
}

QString encode(const QImage &frame) {
    QBuffer bytes;
    bytes.open(QIODevice::WriteOnly);
    if(!frame.save(&bytes,"PNG"))return {};
    return QString::fromLatin1(bytes.data().toBase64());
}
QImage decode(const QString &png,QSize expected) {
    if(png.isEmpty() || png.size()>512*1024)return {};
    QBuffer bytes;
    bytes.setData(QByteArray::fromBase64(png.toLatin1(),QByteArray::AbortOnBase64DecodingErrors));
    bytes.open(QIODevice::ReadOnly);
    QImageReader reader(&bytes,"png");
    const auto size=reader.size();
    if(size.isEmpty() || size.width()>320 || size.height()>240 || (expected.isValid() && size!=expected))return {};
    return reader.read().convertToFormat(QImage::Format_ARGB32);
}
void Sequence::append(QImage image,int hold) {
    frames.append(image.convertToFormat(QImage::Format_ARGB32));
    holds.append(hold);
    names.append("Loop");
}
bool Sequence::expandable() const {
    return prop && frames[0].width()<=128 && frames[0].height()<=128;
}
QString create(Sequence &seq,const Obj &source,const Library &library,const author::Document *model) {
    seq={};
    for(auto field:{"name","asset","mode","sheet"})
        if(source.contains(field) && !source[field].isString())return QString("Expected text for ")+field;
    for(auto field:{"outline","palette"})
        if(source.contains(field) && !source[field].isBool())return QString("Expected a boolean for ")+field;
    if(source.contains("document")) {
        if(source.size()!=1 || !source["document"].isObject())return "Choose one sprite document.";
        return seq.restore(source["document"].toObject());
    }
    seq.title=source["name"].toString("Sprite").trimmed();
    if(seq.title.isEmpty() || seq.title.size()>36 || seq.title.contains(QRegularExpression(R"([\\/:.\x00-\x1f])")))
        return "Use 1–36 characters without dots, slashes or colons for the sprite name.";
    QString issue;
    if(source.contains("recipe")) {
        if(model || source.contains("animation") || source.contains("model") || source.contains("sheet") ||
           source.contains("asset"))return "Choose one sprite source.";
        try {
            auto generated=author::generate(source["recipe"].toObject());
            auto request=source;
            request.remove("recipe");
            return create(seq,request,library,&generated);
        } catch(const QString &error) {return error;}
    }
    if(source.contains("animation")) {
        if(source.contains("asset") || source.contains("sheet") || source.contains("model") || model)
            return "Choose one sprite source.";
        issue=animatedImport(seq,source);
    } else if(source.contains("model")) {
        if(model || source.contains("asset") || source.contains("sheet"))return "Choose one sprite source.";
        Asset mesh;
        if(!source["model"].isObject() || !unpackAsset(source["model"].toObject(),mesh,issue) ||
           mesh.terrain || !mesh.billboard.isEmpty())return "Choose a valid packed mesh model.";
        auto request=source;
        request.remove("model");
        request["asset"]=mesh.key();
        return create(seq,request,{{mesh.key(),mesh}});
    }
    else if((model || source.contains("asset")) && source.contains("sheet"))return "Choose one sprite source.";
    else if(model || source.contains("asset"))issue=render(seq,source,library,model);
    else if(source.contains("sheet"))issue=importSheet(seq,source);
    else {
        const int w=number(source,"width",32),h=number(source,"height",32),n=number(source,"count",1);
        if(w<1 || w>128 || h<1 || h>128 || n<1 || n>16)return "Use 1–16 frames up to 128 × 128 pixels.";
        for(int i=0;i<n;++i)seq.append(blank({w,h}));
    }
    if(!issue.isEmpty())return issue;
    if(seq.frames.isEmpty())return "No frames were rendered.";
    seq.base=seq.frames;
    seq.perFrameReset=true;
    seq.ticks=number(source,"ticks",seq.holds.first());
    if(seq.ticks<1 || seq.ticks>30)return "Use 1–30 ticks.";
    if(source.contains("ticks"))seq.holds.fill(seq.ticks);
    return {};
}
QImage Sequence::strip() const {
    auto image=blank({frames[0].width()*int(frames.size()),frames[0].height()});
    QPainter p(&image);
    QStringList times;
    for(int i=0;i<frames.size();++i) {
        p.drawImage(i*frames[i].width(),0,frames[i]);
        times<<QString::number(holds[i]);
    }
    p.end();
    image.setText("StudioHolds",times.join(','));
    return image;
}
Obj Sequence::inspect(int i,bool sheet) const {
    Array timing;
    for(int value:holds)timing.append(value);
    Obj out{{"frames",Array::fromStringList(names)},{"frame",i},{"ticks",ticks},{"holds",timing},
            {"width",frames[i].width()},{"height",frames[i].height()},{"png",encode(frames[i])},{"name",title}};
    if(sheet) {
        out["sheet"]=encode(strip());
        out["document"]=document();
    }
    out["marks"]=marks;
    out["layer"]=layer;
    Array info;
    for(const auto &item:layers)info.append(Obj{{"name",item.name},{"visible",item.visible}});
    if(info.isEmpty())info.append(Obj{{"name","Base"},{"visible",true}});
    out["layers"]=info;
    return out;
}

static QString draw(QImage &image,const Obj &args) {
    const auto op=args["action"].toString();
    const QPoint a(number(args,"x",-1),number(args,"y",-1));
    const QPoint b(number(args,"x2",a.x()),number(args,"y2",a.y()));
    const int brush=number(args,"brush",1);
    QColor ink=op=="erase"?QColor(Qt::transparent):QColor(args["color"].toString());
    if(!image.rect().contains(a) || !image.rect().contains(b) || !ink.isValid() || brush<1 || brush>16)
        return "Draw inside the frame with a valid color and a 1–16 pixel brush.";
    if(op=="fill") {
        const auto old=image.pixel(a);
        if(old==ink.rgba())return {};
        QList<QPoint> todo{a};
        while(!todo.isEmpty()) {
            auto pos=todo.takeLast();
            if(!image.rect().contains(pos) || image.pixel(pos)!=old)continue;
            image.setPixel(pos,ink.rgba());
            todo<<pos+QPoint(1,0)<<pos-QPoint(1,0)<<pos+QPoint(0,1)<<pos-QPoint(0,1);
        }
        return {};
    }
    QPainter p(&image);
    p.setCompositionMode(QPainter::CompositionMode_Source);
    p.setPen(QPen(ink,brush,Qt::SolidLine,Qt::SquareCap,Qt::MiterJoin));
    const QRect box=QRect(a,b).normalized();
    if(op=="line" || op=="pencil" || op=="erase" || box.width()==1 || box.height()==1) {
        if(a==b)p.drawPoint(a);else p.drawLine(a,b);
    } else {
        if(args["filled"].toBool())p.setBrush(ink);
        const auto bounds=box.adjusted(0,0,-1,-1);
        if(op=="rect")p.drawRect(bounds);else p.drawEllipse(bounds);
    }
    return {};
}
static QImage tileImage(const QString &pixels);
static QString indexed(const QImage &image);
QString Sequence::modifyCell(int &i,const Obj &args) {
    if(i<0 || i>=frames.size())return "Select an existing frame.";
    const auto action=args["action"].toString();
    if(args.contains("ticks")) {
        ticks=args["ticks"].toInt();
        if(!prop || ticks<1 || ticks>30)return "Set prop timing from 1 to 30 ticks.";
        holds.fill(ticks);
    }
    const bool paired=perFrameReset;
    if(action=="duplicate" || action=="blank") {
        if(!expandable() || frames.size()>=16)return "Use up to 16 frames up to 128 × 128.";
        auto image=action=="blank"?blank(frames[i].size()):frames[i];
        const int hold=holds[i];
        if(paired)base.insert(i+1,image);
        frames.insert(i+1,image);holds.insert(i+1,hold);names.insert(i+1,"Loop");
        ++i;
    } else if(action=="remove") {
        if(!prop || frames.size()==1)return "Keep the last frame and all character poses.";
        if(paired)base.removeAt(i);
        frames.removeAt(i);holds.removeAt(i);names.removeAt(i);
        i=qMin(i,int(frames.size())-1);
    } else if(action=="moveFrame" || action=="reverse") {
        if(!prop)return "Character poses have fixed slots.";
        if(action=="reverse") {
            if(paired)std::reverse(base.begin(),base.end());
            std::reverse(frames.begin(),frames.end());std::reverse(holds.begin(),holds.end());
            i=frames.size()-1-i;
        } else {
            const int to=number(args,"to",-1);
            if(to<0 || to>=frames.size())return "Choose a destination frame.";
            if(paired)base.move(i,to);
            frames.move(i,to);holds.move(i,to);i=to;
        }
    } else if(action=="reset")frames[i]=base.at(prop && !paired?0:i).convertToFormat(QImage::Format_ARGB32);
    else if(action=="clear")frames[i].fill(Qt::transparent);
    else if(action=="flipX" || action=="flipY")frames[i]=frames[i].transformed(QTransform::fromScale(action=="flipX"?-1:1,action=="flipY"?-1:1));
    else if(action=="rotate") {
        if(frames[i].width()!=frames[i].height())return "Rotate square frames only.";
        frames[i]=frames[i].transformed(QTransform().rotate(90));
    } else if(action=="shift") {
        auto image=blank(frames[i].size());
        int dx=number(args,"dx",0),dy=number(args,"dy",0);
        if(dx< -image.width() || dx>image.width() || dy< -image.height() || dy>image.height())return "Move within one frame.";
        QPainter p(&image);p.drawImage(dx,dy,frames[i]);p.end();frames[i]=image;
    } else if(QStringList{"pencil","line","rect","ellipse","fill","erase"}.contains(action)) {
        auto error=draw(frames[i],args);
        if(!error.isEmpty())return error;
    } else if(!action.isEmpty())return "Unknown sprite action.";
    if(args.contains("hold")) {
        const int hold=args["hold"].toInt();
        if(!prop || hold<1 || hold>30)return "Choose a hold of 1–30 ticks.";
        holds[i]=hold;
    }
    if(args.contains("copyFrom")) {
        int from=args["copyFrom"].toInt(-1);
        if(from<0 || from>=frames.size())return "Choose a source frame.";
        frames[i]=frames[from];
    }
    if(args.contains("png")) {
        auto frame=decode(args["png"].toString(),frames[i].size());
        if(frame.isNull())return "Import a PNG with the frame dimensions.";
        frames[i]=frame;
    }
    if(args.contains("pixels") && !args["pixels"].isArray())return "Provide an array of pixels.";
    for(auto raw:args["pixels"].toArray()) {
        auto pixel=raw.toArray();
        QPoint p(pixel.at(0).toInt(-1),pixel.at(1).toInt(-1));
        QColor color(pixel.at(2).toString());
        if(pixel.size()!=3 || !frames[i].rect().contains(p) || !color.isValid())return "Check the pixel and color.";
        frames[i].setPixelColor(p,color);
    }
    if(tile)frames[i]=tileImage(indexed(frames[i]));
    return {};
}
QString Sequence::edits(int &index,const Array &steps) {
    if(steps.size()>512)return "Use up to 512 sprite edits at a time.";
    for(auto raw:steps) {
        if(!raw.isObject())return "Use an object per sprite edit.";
        auto args=raw.toObject();
        if(args.contains("action") && args["action"].toString().isEmpty())return "Choose a sprite action.";
        if(args.contains("filled") && !args["filled"].isBool())return "Use true or false for filled.";
        if(!args.contains("action") && !args.contains("hold") && !args.contains("ticks") &&
           !args.contains("pixels") && !args.contains("copyFrom") && !args.contains("png"))
            return "Choose a sprite operation.";
        index=number(args,"frame",index);
        auto issue=modify(index,args);
        if(!issue.isEmpty())return issue;
    }
    return {};
}
QString compose(const Library &library,const Obj &args,Obj &result) {
    if(!args["source"].isObject() || (args.contains("edits") && !args["edits"].isArray()))
        return "Choose a sprite source and an optional array of edits.";
    Sequence seq;
    auto issue=create(seq,args["source"].toObject(),library);
    if(!issue.isEmpty())return issue;
    int i=number(args,"frame",0);
    if(i<0 || i>=seq.frames.size())return "Choose an existing frame.";
    issue=seq.edits(i,args["edits"].toArray());
    if(issue.isEmpty())result=seq.inspect(i,true);
    return issue;
}


QList<QColor> tileColors() {return {Qt::transparent,QColor("#fff2c9"),QColor("#edb44e"),QColor("#59bba8")};}
static QList<int> tileSlots(int slot) {
    if(slot>=10)return {slot};
    if(slot==2 || slot==3)return {2,3};
    return {0,1,4,5,6,7,8,9};
}
static QImage tileImage(const QString &pixels) {
    auto image=blank({8,8});
    const auto palette=tileColors();
    for(int i=0;i<64;++i)image.setPixelColor(i%8,i/8,palette[pixels.at(i).digitValue()]);
    return image;
}
static QString indexed(const QImage &image) {
    const auto palette=tileColors();
    QString pixels;
    for(int i=0;i<64;++i) {
        const auto color=image.pixelColor(i%8,i/8);
        int best=0,distance=INT_MAX;
        if(color.alpha()>=128)for(int j=1;j<4;++j) {
            auto d=color.red()-palette[j].red(),e=color.green()-palette[j].green(),f=color.blue()-palette[j].blue();
            int score=d*d+e*e+f*f;
            if(score<distance){distance=score;best=j;}
        }
        pixels+=QChar('0'+best);
    }
    return pixels;
}
QString generatedTile(const Obj &recipe,QImage &image) {
    Sequence seq;
    auto issue=create(seq,{{"recipe",recipe},{"mode","still"},{"front",1},{"size",32}}, {});
    if(!issue.isEmpty())return issue;
    auto pixels=indexed(seq.frames.first().scaled(8,8,Qt::IgnoreAspectRatio,Qt::SmoothTransformation));
    if(pixels==QString(64,'0'))return "No visible tile pixels. Try a wider model.";
    image=tileImage(pixels);
    return {};
}
Sequence tiles(TileGame &game,int slot,int &selected) {
    Sequence seq;
    seq.tile=true;seq.prop=false;
    const auto order=tileSlots(slot);
    seq.title=order.size()==1?"Tile":order.size()==2?"Gem":"Player";
    selected=order.indexOf(slot);
    for(int i:order) {
        seq.append(tileImage(game.pixelFrame(i)));
        seq.names.last()=seq.title;
    }
    seq.base=seq.frames;
    return seq;
}
void storeTiles(TileGame &game,int slot,const Sequence &seq) {
    auto order=tileSlots(slot);
    for(int i=0;i<order.size();++i)game.pixelFrame(order[i])=indexed(seq.frames[i]);
}
QString tileEdit(QString &pixels,const Array &steps) {
    Sequence seq;
    seq.prop=false;seq.tile=true;
    seq.append(tileImage(pixels));seq.base=seq.frames;
    int index=0;
    auto issue=seq.edits(index,steps);
    if(issue.isEmpty())pixels=indexed(seq.frames.first());
    return issue;
}
}
