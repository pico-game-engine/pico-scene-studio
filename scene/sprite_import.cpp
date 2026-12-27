#include "sprite_studio.hpp"
#include <QBuffer>
#include <QImageReader>
#include <QPainter>
#include <QtEndian>
#include <zlib.h>

namespace sprites {
namespace {
quint32 u32(const char *p){return qFromBigEndian<quint32>(p);}
void word(QByteArray &data,quint32 n) {
    auto big=qToBigEndian(n);
    data.append(reinterpret_cast<const char*>(&big),4);
}
void chunk(QByteArray &png,QByteArray tag,const QByteArray &data) {
    word(png,data.size());
    const auto offset=png.size();
    png+=tag;png+=data;
    word(png,crc32(0,reinterpret_cast<const Bytef*>(png.constData()+offset),4+data.size()));
}
int hold(double ms){return qBound(1,qRound(ms/120),30);}
bool allowed(QSize s){return !s.isEmpty() && s.width()<=128 && s.height()<=128;}

// Qt decodes the pixel data. APNG partitions it into positioned subimages with
// independent blend and disposal modes, including optional default images.
QString apng(Sequence &seq,const QByteArray &bytes,int first,int last) {
    constexpr auto bad="Check the animated PNG frame data.";
    if(bytes.size()<33 || !bytes.startsWith("\x89PNG\r\n\x1a\n"))return bad;
    QByteArray header,globals,control,compressed;
    int count=0,current=0,serial=0;
    QImage canvas;
    bool ended=false,seenData=false;
    auto finish=[&]{
        if(control.isEmpty())return true;
        if(compressed.isEmpty() || current>=count)return false;
        int w=u32(control.data()+4),h=u32(control.data()+8);
        int x=u32(control.data()+12),y=u32(control.data()+16);
        int disposal=control[24],blend=control[25];
        if(w<1 || h<1 || x<0 || y<0 || w>canvas.width() || h>canvas.height() ||
           x>canvas.width()-w || y>canvas.height()-h || disposal<0 || disposal>2 || blend<0 || blend>1)return false;
        QByteArray png=bytes.left(8),frameSize;
        word(frameSize,w);word(frameSize,h);
        chunk(png,"IHDR",frameSize+header.mid(8));
        png+=globals;chunk(png,"IDAT",compressed);chunk(png,"IEND",{});
        auto image=QImage::fromData(png,"PNG");
        if(image.isNull())return false;
        QImage previous=canvas;
        QPainter p(&canvas);
        if(!blend)p.setCompositionMode(QPainter::CompositionMode_Source);
        p.drawImage(x,y,image);p.end();
        int numerator=qFromBigEndian<quint16>(control.data()+20),denominator=qFromBigEndian<quint16>(control.data()+22);
        if(current>=first && current<=last)seq.append(canvas,hold(1000.*numerator/(denominator?denominator:100)));
        if(disposal==1) {
            QPainter clear(&canvas);clear.setCompositionMode(QPainter::CompositionMode_Source);
            clear.fillRect(x,y,w,h,Qt::transparent);
        } else if(disposal==2)canvas=previous;
        ++current;compressed.clear();control.clear();
        return true;
    };
    for(int pos=8;pos+12<=bytes.size();) {
        auto n=u32(bytes.constData()+pos);
        if(n>quint32(bytes.size()-pos-12))return bad;
        const char *tag=bytes.constData()+pos+4;
        if(crc32(0,reinterpret_cast<const Bytef*>(tag),n+4)!=u32(tag+4+n))return bad;
        auto type=bytes.mid(pos+4,4),data=bytes.mid(pos+8,n);
        pos+=12+n;
        if(type=="IHDR") {
            if(n!=13 || !header.isEmpty())return bad;
            header=data;
            QSize size(int(u32(tag+4)),int(u32(tag+8)));
            if(!allowed(size))return "Import animations up to 128 × 128.";
            canvas=QImage(size,QImage::Format_ARGB32);canvas.fill(Qt::transparent);
        } else if(type=="acTL") {
            if(n!=8 || count || seenData)return bad;
            count=int(u32(tag+4));
            if(count<1 || count>512)return "Choose an animation of 1–512 source frames.";
        } else if(type=="fcTL") {
            if(n!=26 || !count || u32(tag+4)!=serial++ || !finish())return bad;
            control=data;
        } else if(type=="PLTE" || type=="tRNS") {
            if(seenData || globals.size()+n>2048)return bad;
            chunk(globals,type,data);
        } else if(type=="IDAT") {
            seenData=true;
            if(!control.isEmpty())compressed+=data;
        } else if(type=="fdAT") {
            if(!seenData || n<4 || control.isEmpty() || u32(tag+4)!=serial++)return bad;
            compressed+=data.mid(4);
        } else if(type=="IEND") {
            if(n || !finish())return bad;
            ended=true;break;
        }
    }
    if(!ended || !count || current!=count)return bad;
    if(last>=count)return "Choose a range inside the source animation.";
    return {};
}
}

QString animatedImport(Sequence &seq,const Obj &source) {
    const QString text=source["animation"].toString();
    if(text.size()>4*1024*1024 || text.isEmpty())return "Choose an animated GIF or APNG up to 3 MB.";
    const auto bytes=QByteArray::fromBase64(text.toLatin1(),QByteArray::AbortOnBase64DecodingErrors);
    int first=source.value("first").toInt(source.contains("first")?-1:0);
    int last=source.value("last").toInt(source.contains("last")?-1:-2);
    if(!source.contains("last")) {
        QBuffer input;input.setData(bytes);input.open(QIODevice::ReadOnly);
        if(bytes.startsWith("GIF"))last=QImageReader(&input,"gif").imageCount()-1;
        else {
            auto pos=bytes.indexOf("acTL");
            if(pos>=0 && pos+8<=bytes.size())last=int(qMin(513u,u32(bytes.constData()+pos+4)))-1;
        }
    }
    if(first<0 || last<first || last>=512 || last-first>=16)
        return "Choose 1–16 consecutive frames from a GIF or APNG (up to 512 source frames).";
    if(!bytes.startsWith("GIF"))return apng(seq,bytes,first,last);
    QBuffer input;input.setData(bytes);input.open(QIODevice::ReadOnly);
    QImageReader reader(&input,"gif");
    const auto size=reader.size();
    if(!allowed(size) || reader.imageCount()>512)return "Choose a GIF up to 128 × 128 and 512 source frames.";
    for(int i=0;i<=last;++i) {
        auto frame=reader.read();
        if(frame.isNull() || frame.size()!=size)return "Check the GIF and its frame range.";
        if(i>=first)seq.append(frame,hold(reader.nextImageDelay()));
    }
    return {};
}
}
