#pragma once
#include "tile_game.hpp"

inline QString tilePaintIssue(const TileGame &game,int x,int y,QChar mark) {
    if((mark=='#' || mark=='P') && game.actorAt({x,y})>=0)return "Move the actor before painting over its start.";
    if(mark=='#')for(const auto &a:game.actors)
        if(a.route.contains({x,y}))return "Move the patrol point for "+a.name+" first.";
    return {};
}

// Both the board and a batch edit use the same brush, including moving the unique start.
// Call beforeChange immediately before the first write so a drag records its original state.
template<class Record>
bool paintTileCell(TileGame &game,int layer,int x,int y,QChar mark,Record beforeChange) {
    if(!tilePaintIssue(game,x,y,mark).isEmpty())return false;
    if(layer) {
        if(game.cell(layer-1,x,y)==mark) return false;
        beforeChange();
        auto &rows=game.layers[layer-1];
        if(rows.isEmpty()) rows=QStringList(game.rows.size(),QString(game.rows.first().size(),'.'));
        if(layer!=3) game.initArt();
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
