#pragma once
#include "asset_document.hpp"
#include <QJsonArray>
#include <functional>

class QDir;
namespace sprites {
using Obj=QJsonObject;
using Array=QJsonArray;
struct Layer {
    QString name;
    QList<QImage> cells;
    bool visible=true;
    bool operator==(const Layer &b) const {return name==b.name && cells==b.cells && visible==b.visible;}
};
struct Sequence {
    QList<Layer> layers;
    int layer=0;
    QImage composite(int index,const QImage &replacement={}) const;
    QImage cell(int index) const {return layers.isEmpty()?frames[index]:layers[layer].cells[index];}
    void flatten();
    Obj document() const;
    QString restore(const Obj &object);
    QString modifyCell(int &index,const Obj &args);
    QList<QImage> frames,base;
    QStringList names;
    QList<int> holds,groups;
    bool prop=true,tile=false,perFrameReset=false;
    int ticks=1;
    QString title;
    Array marks;
    void append(QImage image,int hold=1);
    QString modify(int &index,const Obj &args);
    QString edits(int &index,const Array &steps);
    Obj inspect(int index,bool sheet=false) const;
    QImage strip() const;
    bool expandable() const;
};
QString encode(const QImage &frame);
QImage decode(const QString &png,QSize expected={});
QString create(Sequence &seq,const Obj &source,const Library &library,const author::Document *model=nullptr);
QString animatedImport(Sequence &seq,const Obj &source);
QString draftCommand(const Obj &args,Obj &result);
QString shortcutCommand(const Obj &args,Obj &result);
QString resolveLinks(const QString &manifest,Obj &room,const Obj &active={});
QString validateLinks(const QString &manifest,const Obj &room);
QString ribbonSettings(const Obj &args,Obj &result);
QString compose(const Library &library,const Obj &args,Obj &result);
QString generatedTile(const Obj &recipe,QImage &image);
Sequence tiles(TileGame &game,int slot,int &selected);
void storeTiles(TileGame &game,int slot,const Sequence &seq);
QString tileEdit(QString &pixels,const Array &steps);
QList<QColor> tileColors();
using Apply=std::function<QString(const Sequence &)>;
void edit(QWidget *parent,Sequence draft,Apply apply={},int initial=0,QString target={});
void openProjectModel(QWidget *parent,const QDir &root,const QString &id);
void openSheet(QWidget *parent,const QString &path);
void start(QWidget *parent,const Library &library,Apply apply={},QString asset={},const author::Document *model=nullptr,int pose=0);
QString place(Obj &room,const Sequence &seq,QPoint at);
QString adventure(const QString &manifest,Obj &room,const Obj &args,Obj &result,const Library &library);
}
