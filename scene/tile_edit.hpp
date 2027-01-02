#pragma once
#include "tile_game.hpp"
#include <QRect>

inline QString tileFlightIssue(const TileGame &game,const QJsonArray &actions) {
    for (const auto &action:actions) {
        const auto row=action.toArray();
        for(int i=3;i+1<row.size();i+=2) if(row[i]=="flight") {
            const auto v=row[i+1].toString().split(',');
            const QRect area(v.value(0).toInt(),v.value(1).toInt(),v.value(2).toInt(),v.value(3).toInt());
            const QRect map(0,0,game.rows.first().size(),game.rows.size());
            if(!map.contains(area) || !map.contains(area.translated(v.value(4).toInt(),v.value(5).toInt())))
                return {"Keep the formation and its flight destination inside the map."};
        }
    }
    return {};
}

QString rebindTileLayout(QJsonArray &layout,const QJsonArray &before,const QJsonArray &after);

inline QString tilePaintIssue(const TileGame &game,int layer,int x,int y,QChar mark) {
    if(game.pitAt({x,y})>=0)return "Move or erase the pit with the Pit brush first.";
    if((layer==0 || layer==3) && mark!='#') {
        const bool solid=layer==0?game.cell(2,x,y)=='#':game.rows[y][x]=='#';
        if(!solid)for(const auto &a:game.actors)
            if(a.behavior=="ground" && a.position==QPoint(x,y-1))return "Keep solid ground below "+a.name+".";
    }
    if((mark=='#' || mark=='P') && game.actorAt({x,y})>=0)return "Move the actor before painting over its start.";
    if(mark=='#')for(const auto &a:game.actors)
        if(a.route.contains({x,y}))return "Move the patrol point for "+a.name+" first.";
    return {};
}

// Both the board and a batch edit use the same brush, including moving the unique start.
// Call beforeChange immediately before the first write so a drag records its original state.
template<class Record>
bool paintTileCell(TileGame &game,int layer,int x,int y,QChar mark,Record beforeChange) {
    if(!tilePaintIssue(game,layer,x,y,mark).isEmpty())return false;
    if(layer==2 && game.linkedTile({x,y}))return false;
    if(layer) {
        if(game.cell(layer-1,x,y)==mark) return false;
        beforeChange();
        auto &rows=game.layers[layer-1];
        if(rows.isEmpty()) rows=QStringList(game.rows.size(),QString(game.rows.first().size(),'.'));
        if(layer!=3) game.ensureTile(TileGame::tileId(mark));
        rows[y][x]=mark;
    } else {
        const auto old=game.rows[y][x];
        if(old==mark || old=='P') return false;
        beforeChange();
        if(mark=='P') {
            const auto prior=game.start();
            game.rows[prior.y()][prior.x()]='.';
        }
        game.rows[y][x]=mark;
    }
    return true;
}
