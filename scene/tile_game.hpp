#pragma once
#include <QJsonObject>
#include <QJsonArray>
#include <QPoint>
#include <QStringList>
#include <array>

struct TileActor {
    QString name;
    QPoint position;
    QString behavior="still";
    int pace=1,damage=0;
    QString pixels="00200200" "00022000" "02222220" "02122120" "02222220" "20222202" "02000020" "00200200";
    QList<QPoint> route;
    int radius=0, waypoint=0;
    bool returning=false;
    int direction=1,phase=0; // Live movement state, kept out of the scene file.
    QJsonObject json() const;
};

struct TileGame {
    QList<TileActor> actors;
    int actorAt(QPoint position) const;
    QString editActor(const QJsonObject &patch,bool creating);
    int advanceActors(QPoint player);
    QJsonArray actorState() const;
    bool restoreActors(const QJsonArray &data);
    QString title = "Gem Trail";
    QString saveFile; // Desktop slot scope only. Never serialized or exported.
    bool rulesGoal=false;
    QString objective;
    QString goal() const { return rulesGoal ? "rules" : "collectAll"; }
    QString goalText() const;
    QString setGoal(const QString &mode, const QString &text);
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
    QJsonObject beatmap;
    bool plain=false; // Empty maps have no built-in title, floor artwork or objective.
    static TileGame blank(const QString &name);
    static TileGame starter();
    QJsonObject json() const;
    QJsonObject saveSchema() const;
    static bool read(const QJsonObject &object, TileGame &game);
    QPoint start() const;
    int gemCount() const;
    struct Check {
        QString error, warning;
        int rule=-1;
    };
    Check check(const QJsonArray &actions) const;
    QString cutsceneError(const QJsonArray &actions) const;
    QString playError() const { return check(rules).error; }
};
