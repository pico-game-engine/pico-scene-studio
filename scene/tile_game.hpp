#pragma once
#include <QJsonObject>
#include <QJsonArray>
#include <QPoint>
#include <QStringList>
#include <array>

struct TileGame {
    QString title = "Gem Trail";
    QStringList rows;
    // Player frames first, then gem frames. Each frame has 8x8 palette indices.
    std::array<QString, 4> frames;
    QStringList art;
    std::array<QStringList,3> layers; // background, foreground, collision
    QString &pixelFrame(int i) {return i<4 ? frames[i] : art[i-4];}
    QString playerFrame(int i) const {return i<2 ? frames[i] : art.value(i-2);}
    QChar cell(int layer,int x,int y) const {return layers[layer].isEmpty() ? QChar('.') : layers[layer][y][x];}
    void resizeMap(int width,int height);
    bool blocked(QPoint p) const;
    void initArt();
    bool sound = true;
    QJsonArray rules;
    static TileGame starter();
    QJsonObject json() const;
    static bool read(const QJsonObject &object, TileGame &game);
    QPoint start() const;
    int gemCount() const;
    QString playError() const;
};
