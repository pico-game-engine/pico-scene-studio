#pragma once
#include "tile_game.hpp"
#include <functional>
class QPainter;
class QWidget;
struct PlayWorld;

namespace rhythm {
constexpr int maxLanes=7;
inline int laneCount(const QJsonObject &chart) { return chart.value("lanes").toInt(4); }
QJsonArray midiKeys(const QJsonObject &chart);
int keyLane(int key,int lanes);
inline const QString laneLabels="←↓↑→9o0";
inline const char *const laneColors[]={"#49e3cf","#ff9763","#cba0ff","#7ac6ff","#ff809d","#a5df70","#ffda68"};
QString validate(const QJsonObject &chart);
QString fromMidi(const QJsonObject &song,int track,QJsonObject &chart);
QJsonObject timing(const TileGame &game);
QString clip(const QJsonArray &rules,QString event);
PlayWorld foundry();
QJsonObject practice(const QJsonObject &chart,const QJsonArray &rules,int bar,int speed);
QString generate(const QJsonObject &chart,bool shifted,QString name,QString &value);
QString fromMusic(const QJsonArray &rules,QJsonObject &chart);
bool linked(const TileGame &game);
QString summary(const TileGame &game);
using Change=std::function<QString(TileGame &,const QJsonObject &,bool)>;
using OpenAudio=std::function<QString(QString)>;
void edit(QWidget *parent,TileGame &game,std::function<bool()> ready,Change change,OpenAudio openAudio);
struct Run {
    struct Note { int time,lane,end,status=0; };
    QList<Note> notes;
    int lanes=4,now=0,step=125,shift=0,fast=125,window=120,offset=0,goal=60;
    int hits=0,best=0,combo=0,perfect=0,misses=0,points=0,flash=-500,lane=-1,held=0;
    bool complete=false;
    QString verdict;
    using Fire=std::function<void(QString)>;
    void start(const TileGame &game);
    void judge(Note &note,int grade,const Fire &fire);
    void advance(int ms,const Fire &fire);
    void key(int index,bool down,const Fire &fire);
    int accuracy() const { return notes.isEmpty()?0:hits*100/int(notes.size()); }
    QJsonObject status() const;
    void draw(QPainter &p,const TileGame &game,int width,int height,bool paused,bool finished,int total=-1) const;
};
}
