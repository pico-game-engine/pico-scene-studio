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
    // Visual interpolation only. Patrol decisions and saves use the logical cell.
    QPointF glide;
    int glideMs=0,stunMs=0;
    bool touching=false;
    bool defeated() const {return position==QPoint(-1,-1);}
    bool enemy() const {return damage>0 && behavior!="still";}
    void advanceGlide(int ms) {
        if(glideMs<=0)return;
        int left=qMax(0,glideMs-ms);
        glide*=double(left)/glideMs;
        glideMs=left;
    }
    QJsonObject json() const;
};

struct TilePit {
    int x=0,y=0;
    // One saved gameplay, background, foreground and collision mark per column.
    QString ground;
    bool ownsRule=false;
    int width() const {return ground.size()/4;}
    QString zone() const;
    QJsonObject json() const;
};

struct TileGame {
    static constexpr int maxColumns=192, maxRows=64;
    static constexpr int maxTiles=255, legacyTiles=8, extraPlayerFrames=6, firstTileFrame=10;
    // The editor shares a character grid with gameplay, collision and pit snapshots.
    // Keep legacy marks intact and put extra IDs outside the gameplay alphabet.
    static QChar tileMark(int id) {return id==0 ? QChar('.') : QChar(id<=legacyTiles ? '0'+id : 0xe000+id);}
    static int tileId(QChar mark) {
        if(mark=='.')return 0;
        if(mark>='1' && mark<='8')return mark.unicode()-'0';
        const int id=mark.unicode()-0xe000;
        return id>legacyTiles && id<=maxTiles ? id : -1;
    }
    int tileCount() const {return art.isEmpty()?0:int(art.size())-extraPlayerFrames;}
    int tileAt(int layer,int x,int y) const {return tileId(cell(layer,x,y));}
    void ensureTile(int slot) {
        initArt();
        const QString blank(64,'0');
        while(tileCount()<slot)art.append(blank);
    }
    QList<TileActor> actors;
    QList<TilePit> pits;
    bool supported(QPoint cell) const;
    QPair<int,int> groundRange(QPoint start) const;
    QJsonArray groundPatrols() const;
    int pitAt(QPoint cell) const;
    QString editPit(const QJsonObject &request,QStringList &review);
    QString terrainIssue() const;
    QString pitRuleIssue(const QJsonArray &actions) const;
    // Source coordinates are relative to the use, in whole map cells.
    QJsonObject sources, uses;
    QString composite(const QString &operation,const QJsonObject &request,QStringList &review);
    QString validateComposites() const;
    QStringList compositesAt(QPoint cell) const;
    QJsonObject spriteSource(QString use) const {return sources[uses[use]["source"].toString()].toObject();}
    static QPoint offset(QJsonValue v) {return {v["x"].toInt(),v["y"].toInt()};}
    bool linkedTile(QPoint cell) const;
    int actorAt(QPoint position) const;
    QString editActor(const QJsonObject &patch,bool creating);
    void moveActor(TileActor &a,QPoint player);
    int advanceActors(QPoint player,bool combat=false);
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
