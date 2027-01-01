#pragma once
#include "tile_game.hpp"
#include <QMimeData>
#include <QPointer>
#include <QWidget>

namespace tile_library {
// Only the originating map accepts this drag. A slot drag also carries its
// original pixels so a changed slot cannot quietly paint a different tile.
struct Drag final : QMimeData {
    QPointer<QWidget> owner;
    QString art;
    int slot;
    Drag(QWidget *workspace,QString pixels,int index=0)
        :owner(workspace),art(std::move(pixels)),slot(index) {
        setData("application/x-pico-scene-tile","1");
    }
};
QJsonArray catalog(const QString &project);
QJsonArray mapTiles(const TileGame &game);
QString pixels(const TileGame &game,int slot);
int available(const TileGame &game,const QString &art);
bool valid(const QString &art);
}
