#include "gameplay.hpp"
#include "tile_game.hpp"
#include "tile_edit.hpp"
#include "rhythm.hpp"
#include "cutscene.hpp"
#include <QJsonArray>
#include <QSet>
#include <QRegularExpression>

TileGame TileGame::blank(const QString &name) {
    TileGame game;
    game.plain=true;
    game.title=name.trimmed().left(28);
    if(game.title.isEmpty())game.title="Untitled";
    game.rows=QStringList(10,QString(12,'.'));
    game.rows[5][6]='P'; // Required start coordinate, even without artwork.
    const QString clear(64,'0');
    game.frames.fill(clear);
    game.art=QStringList(extraPlayerFrames+legacyTiles,clear);
    game.rulesGoal=true;
    game.sound=false;
    return game;
}

TileGame TileGame::starter() {
    TileGame game;
    game.rows = {"############", "#P..*......#", "#.###..##..#", "#...#..*...#",
                 "#.*.#.###..#", "#...#......#", "#.###.###..#", "#.....*....#",
                 "#..........#", "############"};
    game.frames = {
        "00222200" "02222220" "02111120" "02131120" "00222200" "00333300" "00300300" "02200000",
        "00222200" "02222220" "02111120" "02131120" "00222200" "00333300" "00300300" "00000220",
        "00020000" "00212000" "02111200" "21111120" "02333200" "00232000" "00020000" "00000000",
        "00020000" "00012000" "00211200" "00211200" "00233200" "00032000" "00020000" "00000000"};
    return game;
}

QString TileGame::goalText() const {
    if(!beatmap.isEmpty())return QString("Hit at least %1% of the notes").arg(beatmap["goal"].toInt(60));
    if (!rulesGoal) return "Collect every gem";
    return objective.isEmpty() && !plain ? QString("Reach the goal") : objective;
}

QString TileGame::setGoal(const QString &mode, const QString &text) {
    if (mode!="collectAll" && mode!="rules") return "Choose collectAll or rules for goal.";
    if (text.size()>28 || text.contains('\n') || text.contains('\r'))
        return "Use a single line of up to 28 characters for the objective.";
    rulesGoal=mode=="rules";
    objective=text.trimmed();
    return {};
}

QJsonObject TileGame::json() const {
    QJsonArray sprites;
    for (const auto &frame : frames) sprites.append(frame);
    QJsonObject data{{"title", title}, {"rows", QJsonArray::fromStringList(rows)}, {"frames", sprites}, {"sound", sound}};
    if(!pits.isEmpty()) {
        QJsonArray list;
        for(const auto &pit:pits) list.append(pit.json());
        data["pits"]=list;
    }
    if(!sources.isEmpty()) {data["sources"]=sources;data["uses"]=uses;}
    if(!beatmap.isEmpty()) data["beatmap"]=beatmap;
    if (plain) data["plain"]=true;
    if (rulesGoal) data["goal"]=goal();
    if (!objective.isEmpty()) data["objective"]=objective;
    if(!actors.isEmpty()) {
        QJsonArray list;
        for(const auto &actor:actors) list.append(actor.json());
        data["actors"]=list;
    }
    if (!art.isEmpty()) data["art"]=QJsonArray::fromStringList(art);
    for(int i=0;i<3;i++) if(!layers[i].isEmpty()) {
        const auto key="layer"+QString::number(i);
        if(i==2 || tileCount()<=legacyTiles) data[key]=QJsonArray::fromStringList(layers[i]);
        else {
            QJsonArray grid;
            for(const auto &row:layers[i]) {
                QJsonArray ids;
                for(auto mark:row)ids.append(tileId(mark));
                grid.append(ids);
            }
            data[key]=grid;
        }
    }
    if (!rules.isEmpty()) data.insert("rules",rules);
    return data;
}

QPoint TileGame::start() const {
    for (int y = 0; y < rows.size(); ++y) {
        const int x = rows[y].indexOf('P');
        if (x >= 0) return {x, y};
    }
    return {-1, -1};
}

int TileGame::gemCount() const {
    int total = 0;
    for (const auto &row : rows) total += row.count('*');
    return total;
}

bool TileGame::read(const QJsonObject &j, TileGame &game) {
    TileGame result;
    if(j.contains("plain") && !j["plain"].isBool())return false;
    if(j.contains("beatmap")) {
        result.beatmap=j["beatmap"].toObject();
        if(!rhythm::validate(result.beatmap).isEmpty())return false;
    }
    result.plain=j["plain"].toBool();
    if ((j.contains("goal") && !j["goal"].isString()) ||
        (j.contains("objective") && !j["objective"].isString()) ||
        !result.setGoal(j["goal"].toString("collectAll"),j["objective"].toString()).isEmpty()) return false;
    if (j.contains("rules")) {
        result.rules=j["rules"].toArray();
        if (!j["rules"].isArray() || !validateRules(result.rules,GameKind::Tiles).isEmpty()) return false;
    }
    result.title = j["title"].toString();
    if (result.title.trimmed().isEmpty() || result.title.size() > 28 || !j["sound"].isBool()) return false;
    result.sound = j["sound"].toBool();
    const auto rows = j["rows"].toArray(), frames = j["frames"].toArray();
    if (rows.size() < 3 || rows.size() > maxRows || frames.size() != 4) return false;
    const auto width = rows.first().toString().size();
    if (width < 3 || width > maxColumns) return false;
    int starts = 0;
    for (const auto &v : rows) {
        const auto row = v.toString();
        if (row.size() != width) return false;
        for (auto c : row) if (!QStringLiteral(".#*P").contains(c)) return false;
        starts += row.count('P');
        result.rows.append(row);
    }
    if (starts != 1) return false;
    for (int i = 0; i < 4; ++i) {
        result.frames[i] = frames[i].toString();
        if (result.frames[i].size() != 64) return false;
        for (auto c : result.frames[i]) if (c < '0' || c > '7') return false;
    }
    if(j.contains("art")) {
        const auto art=j["art"].toArray();
        if(art.size()<extraPlayerFrames+legacyTiles || art.size()>extraPlayerFrames+maxTiles) return false;
        for(auto f:art) {
            const auto s=f.toString();
            if(s.size()!=64) return false;
            for(auto c:s) if(c<'0' || c>'7') return false;
            result.art<<s;
        }
    }
    for(int i=0;i<3;i++) {
        const auto key="layer"+QString::number(i);
        if(!j.contains(key)) continue;
        const auto layer=j[key].toArray();
        if(layer.size()!=rows.size() || (i<2 && result.art.isEmpty())) return false;
        for(auto v:layer) {
            QString row;
            if(i<2 && result.tileCount()>legacyTiles) {
                const auto ids=v.toArray();
                if(ids.size()!=width)return false;
                for(auto value:ids) {
                    const auto id=value.toInt(-1);
                    if(id<0 || id>result.tileCount())return false;
                    row+=tileMark(id);
                }
            } else {
                row=v.toString();
                if(row.size()!=width)return false;
                for(auto c:row) if(i==2 ? c!='.' && c!='#' : tileId(c)<0 || tileId(c)>legacyTiles)return false;
            }
            result.layers[i]<<row;
        }
    }
    if(j.contains("actors")) {
        if(!j["actors"].isArray()) return false;
        for(auto entry:j["actors"].toArray())
            if(!result.editActor(entry.toObject(),true).isEmpty()) return false;
    }
    if(j.contains("sources") || j.contains("uses")) {
        if(!j["sources"].isObject() || !j["uses"].isObject())return false;
        result.sources=j["sources"].toObject();
        result.uses=j["uses"].toObject();
        if(!result.validateComposites().isEmpty())return false;
    }
    if(j.contains("pits")) {
        if(!j["pits"].isArray())return false;
        for(QJsonValue v:j["pits"].toArray()) {
            if(!v["ownsRule"].isBool())return false;
            result.pits.append({v["x"].toInt(-1),v["y"].toInt(-1),v["ground"].toString(),v["ownsRule"].toBool()});
        }
    }
    if(!result.terrainIssue().isEmpty())return false;
    game = result;
    return true;
}

void TileGame::initArt() {
    if(!art.isEmpty()) return;
    for(int i=0;i<extraPlayerFrames;i++) art<<frames[i%2];
    for(int i=0;i<legacyTiles;i++) {
        QString tile(64,'0');
        for(int y=0;y<8;y++) for(int x=0;x<8;x++)
            if((i<4 && y<2+i) || (i>=4 && (x+y+i)%5==0))
                tile[y*8+x]=QChar('1'+(i+y/2)%3);
        art<<tile;
    }
}

QJsonObject TileActor::json() const {
    QJsonObject data{{"name",name},{"x",position.x()},{"y",position.y()},{"behavior",behavior},
            {"pace",pace},{"damage",damage},{"pixels",pixels}};
    if(!route.isEmpty()) {
        QJsonArray path;
        for(auto p:route) path.append(QJsonArray{p.x(),p.y()});
        data["route"]=path;
        data["radius"]=radius;
    }
    return data;
}

int TileGame::actorAt(QPoint p) const {
    for(int i=0;i<actors.size();++i) if(actors[i].position==p) return i;
    return -1;
}

QString TileGame::editActor(const QJsonObject &patch,bool creating) {
    const auto name=patch["name"].toString();
    static const QRegularExpression valid(R"(\A[A-Za-z_][A-Za-z0-9_]{0,19}\z)");
    if(!valid.match(name).hasMatch()) return "Use a signal name of up to 20 letters, digits or underscores. Start with a letter or underscore.";
    int index=-1;
    for(int i=0;i<actors.size();++i) if(actors.at(i).name==name) index=i;
    if(creating && index>=0) return "This actor name is already in use.";
    if(!creating && index<0) return "Unknown actor.";
    if(creating && actors.size()>=16) return "Use up to 16 actors per map.";
    TileActor actor=creating?TileActor{}:actors.at(index);
    actor.name=name;
    auto fields=actor.json();
    if(creating && (!patch.contains("x") || !patch.contains("y"))) return "Choose a starting cell.";
    for(auto it=patch.begin();it!=patch.end();++it) {
        if(!fields.contains(it.key()) && it.key()!="route" && it.key()!="radius") return "Unknown actor property.";
        fields[it.key()]=it.value();
    }
    actor.position={fields["x"].toInt(-1),fields["y"].toInt(-1)};
    const int occupied=actorAt(actor.position);
    if(blocked(actor.position) || actor.position==start() || (occupied>=0 && occupied!=index))
        return "Choose a walkable cell away from Player start and other actors.";
    actor.pace=fields["pace"].toInt();
    actor.damage=fields["damage"].toInt(-1);
    actor.behavior=fields["behavior"].toString();
    if(!QStringList{"still","horizontal","vertical","chase","navigate","route","ground"}.contains(actor.behavior))
        return "Choose still, horizontal, vertical, chase, navigate, route or ground.";
    if(actor.behavior=="ground" && !supported(actor.position))return "Choose solid ground below the patrol start.";
    actor.route.clear();
    actor.radius=0;
    if(actor.behavior=="route") {
        const auto points=fields["route"].toArray();
        actor.radius=fields.contains("radius")?fields["radius"].toInt(-1):0;
        if(points.isEmpty() || points.size()>32 || actor.radius<0 || actor.radius>64)
            return "Choose 1–32 patrol points and a pursuit radius from 0 to 64.";
        for(auto p:points) {
            const auto v=p.toArray();
            QPoint point(v[0].toInt(-1),v[1].toInt(-1));
            if(v.size()!=2 || blocked(point)) return "Choose walkable patrol points inside the map.";
            actor.route<<point;
        }
    } else if(patch.contains("route") || patch.contains("radius")) return "Choose route before setting patrol points.";
    actor.waypoint=0;actor.returning=false;
    if(actor.pace<1 || actor.pace>16 || actor.damage<0 || actor.damage>100)
        return "Use a pace of 1–16 player steps and damage of 0–100.";
    actor.pixels=fields["pixels"].toString();
    if(actor.pixels.size()!=64 || actor.pixels.contains(QRegularExpression("[^0-7]")) || actor.pixels==QString(64,'0'))
        return "Draw a visible 8 × 8 sprite using palette digits 0–7.";
    if(creating) actors.append(actor);
    else actors[index]=actor;
    return {};
}

// FIFO search, at most 256 queued cells. The first step also breaks equal-distance ties.
static QPoint detour(const TileGame &game,QPoint start,QPoint target) {
    if(start==target) return {};
    QList<QPair<QPoint,QPoint>> queue{{start,{}}};
    QSet<QPoint> seen{start};
    for(int i=0;i<queue.size();++i) {
        const auto [pos,first]=queue.at(i);
        for(auto step:{QPoint(1,0),QPoint(-1,0),QPoint(0,1),QPoint(0,-1)}) {
            auto next=pos+step;
            if(seen.contains(next) || game.blocked(next) || game.actorAt(next)>=0) continue;
            const auto direction=i?first:step;
            if(next==target) return direction;
            if(queue.size()==256) continue;
            seen.insert(next);
            queue.append(qMakePair(next,direction));
        }
    }
    return {};
}

// Both step-driven actors and real-time patrols use the same path planner.
void TileGame::moveActor(TileActor &a,QPoint player) {
    auto move=[&](QPoint delta) {
        const auto next=a.position+delta;
        if(delta.isNull() || blocked(next) || actorAt(next)>=0) return false;
        if(a.behavior=="ground" && !supported(next))return false;
        a.glide-=QPointF(delta);
        a.glideMs=qMin(240,a.pace*60);
        a.position=next;
        return true;
    };
    if(a.behavior=="navigate" || a.behavior=="route") {
        const bool pursue=a.behavior=="navigate" || (!a.returning && (a.position-player).manhattanLength()<=a.radius);
        auto goal=pursue ? player : a.route.at(a.waypoint);
        move(detour(*this,a.position,goal));
        if(!pursue && a.position==goal) {
            a.waypoint=(a.waypoint+1)%a.route.size();
            a.returning=false;
        }
    } else if(a.behavior=="chase") {
        const auto d=player-a.position;
        QPoint x(qBound(-1,d.x(),1),0),y(0,qBound(-1,d.y(),1));
        if(qAbs(d.y())>qAbs(d.x())) qSwap(x,y);
        if(!move(x)) move(y);
    } else {
        const QPoint axis=a.behavior=="vertical"?QPoint(0,1):QPoint(1,0);
        if(!move(axis*a.direction)) {
            a.direction=-a.direction;
            move(axis*a.direction);
        }
    }
}

// Advance once per successful player move. Insertion order breaks ties.
int TileGame::advanceActors(QPoint player,bool combat) {
    for(auto &a:actors) {
        if(a.defeated() || (combat && a.enemy()) || a.position==player || a.behavior=="still" || ++a.phase<a.pace) continue;
        a.phase=0;
        moveActor(a,player);
    }
    int index=actorAt(player);
    if(index>=0 && combat && actors[index].enemy())return -1;
    if(index>=0 && actors[index].behavior=="route") actors[index].returning=true;
    return index;
}

QJsonArray TileGame::actorState() const {
    QJsonArray data;
    for(const auto &a:actors) {
        QJsonArray row{a.position.x(),a.position.y(),a.direction,a.phase};
        if(!a.route.isEmpty()) { row.append(a.waypoint); row.append(a.returning); }
        data.append(row);
    }
    return data;
}

bool TileGame::restoreActors(const QJsonArray &data) {
    if(data.size()!=actors.size()) return false;
    auto next=actors;
    QSet<QPoint> occupied;
    for(int i=0;i<next.size();++i) {
        const auto v=data[i].toArray();
        auto &a=next[i];
        if(v.size()!=(a.route.isEmpty()?4:6)) return false;
        a.glide={};a.glideMs=a.stunMs=0;a.touching=false;
        a.position={v[0].toInt(-1),v[1].toInt(-1)};
        a.direction=v[2].toInt();
        a.phase=v[3].toInt(-1);
        if(!a.route.isEmpty()) {
            a.waypoint=v[4].toInt(-1); a.returning=v[5].toBool();
            if(a.waypoint<0 || a.waypoint>=a.route.size() || !v[5].isBool()) return false;
        }
        if((a.direction!=1 && a.direction!=-1) || a.phase<0 || a.phase>=a.pace)return false;
        if(a.defeated() && a.enemy() && v[0].toInt()==-1 && v[1].toInt()==-1)continue;
        if(blocked(a.position) || (a.behavior=="ground" && !supported(a.position)) || occupied.contains(a.position)) return false;
        occupied.insert(a.position);
    }
    actors=next;
    return true;
}

void TileGame::resizeMap(int width,int height) {
    auto resize=[&](QStringList &layer) {
        layer.resize(height);
        for(auto &row:layer) row.resize(width,'.');
    };
    resize(rows);
    for(auto &layer:layers) if(!layer.isEmpty()) resize(layer);
}
bool TileGame::blocked(QPoint p) const {
    int x=p.x(),y=p.y();
    return y<0 || y>=rows.size() || x<0 || x>=rows.first().size() || rows[y][x]=='#' || cell(2,x,y)=='#';
}
QJsonObject TileGame::saveSchema() const {
    // Keep movement, collisions, rule order and actor indices stable across visual edits.
    auto data=json();
    for (auto key:{"title","objective","sound","frames","art","layer0","layer1","sources","uses","pits"}) data.remove(key);
    QJsonArray specs;
    for (const auto &actor:actors) {
        auto spec=actor.json();
        spec.remove("pixels");
        specs.append(spec);
    }
    data["actors"]=specs;
    QJsonArray actions;
    for (const auto &v:rules) {
        auto row=v.toArray();
        for (int i=3;i+1<row.size();i+=2)
            if (row[i]=="message" || row[i]=="finish" || row[i]=="fail") row[i+1]="";
        actions.append(row);
    }
    data["rules"]=actions;
    return data;
}

QString TileGame::cutsceneError(const QJsonArray &actions) const {
    for(auto rule:actions) {
        const auto row=rule.toArray();
        for(int i=3;i<row.size();i+=2) if(row[i]=="cutscene") {
            if(cutscene::read(row[i+1].toString()).contains("setRoom"))return "Separate sets require a 3D level.";
            const cutscene::Plan plan(row[i+1].toString());
            for(auto key:plan.tracks.keys()) if(key!="player" && key!="camera")
                return "Choose Camera or Player for a tile cutscene.";
            if(plan.tracks.contains("player")) {
                QStringList ignored;
                auto end=KeyPose::sample(plan.tracks["player"],plan.duration,plan.duration,ignored);
                if(blocked(end.point.toPoint())) return "End the player track on a walkable tile.";
            }
        }
    }
    return {};
}

TileGame::Check TileGame::check(const QJsonArray &actions) const {
    if(!beatmap.isEmpty())return {rhythm::validate(beatmap)};
    if(auto error=cutsceneError(actions);!error.isEmpty()) return {error};
    if(auto error=pitRuleIssue(actions);!error.isEmpty())return {error};
    if(auto error=tileFlightIssue(*this,actions);!error.isEmpty())return {error};
    for(const auto entry:actions) {
        const auto row=entry.toArray();
        for(int i=3;i+1<row.size();i+=2)if(row[i]=="projectile") {
            const auto name=row[i+1].toString().section(',',0,0);
            if(row[i+1].toString().section(',',-1).toInt()>tileCount())
                return {"Assign artwork to the projectile tile before playing."};
            if(std::none_of(actors.cbegin(),actors.cend(),[&](const TileActor &a){return a.name==name;}))
                return {"Choose an existing firing actor instead of "+name+"."};
        }
    }
    if(blocked(start())) return {"Clear the collision layer at Player start."};
    const int gems=gemCount();
    if (!rulesGoal && !gems) return {"Paint at least one Gem before playing."};
    QList<QPoint> pending{start()};
    QSet<QPoint> visited{start()};
    int reachable = 0;
    while (!pending.isEmpty()) {
        const QPoint pos = pending.takeLast();
        if (rows[pos.y()][pos.x()] == '*') ++reachable;
        for (const QPoint offset : {QPoint(1,0), QPoint(-1,0), QPoint(0,1), QPoint(0,-1)}) {
            const QPoint next = pos + offset;
            if (blocked(next) || visited.contains(next)) continue;
            visited.insert(next);
            pending.append(next);
        }
    }
    for(const auto &a:actors) for(auto p:a.route) {
        if(blocked(p)) return {"Move the blocked patrol point for "+a.name+"."};
        if(!visited.contains(p) || !visited.contains(a.position))
            return {"Open a path to the patrol route for "+a.name+"."};
    }
    if (!rulesGoal && reachable!=gems)
        return {QString("Open a path from Player start to all gems. %1 unreachable.").arg(gems-reachable)};

    // Only reject a level when all its explicit wins require impossible zones.
    // Conditional paths, callbacks and platform physics still need a playthrough.
    bool possible=!rulesGoal;
    Check result;
    for (int i=0;i<actions.size();++i) {
        const auto row=actions[i].toArray();
        if (!usesAction(row,"finish")) continue;
        const auto event=row[0].toString();
        const bool leave=event.startsWith("leave:");
        if (!leave && !event.startsWith("enter:")) {possible=true;continue;}
        const auto zone=event.mid(6);
        const auto parts=zone.split(',');
        if (parts.size()!=4) continue;
        const double x=parts[0].toDouble(),y=parts[1].toDouble();
        const double w=parts[2].toDouble(),h=parts[3].toDouble();
        bool inside=false,outside=false;
        for (auto p:std::as_const(visited)) {
            if (p.x()>=x && p.x()-x<w && p.y()>=y && p.y()-y<h) inside=true;
            else outside=true;
            if (inside && (!leave || outside)) break;
        }
        if (inside && (!leave || outside)) {possible=true;continue;}
        if (result.rule<0) {
            result.rule=i;
            result.warning=inside ? "Exit zone "+zone+" covers every reachable tile. Leave room to walk out."
                                  : "Exit zone "+zone+" is unreachable. Move it onto the map or open a path from Player start.";
        }
    }
    if (!possible) {
        if (result.rule<0) result.warning="No End game action in Rules mode. Add one to win or keep this level endless.";
        else result.error.swap(result.warning);
    }
    return result;
}
