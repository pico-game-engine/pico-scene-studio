#include "tool_form.hpp"
#include "asset_document.hpp"
#include "world_editor.hpp"
#include "studio_tools.hpp"
#include "gameplay.hpp"
#include "play_collision.hpp"
#include "play_budget.hpp"
#include "prop_references.hpp"
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QVBoxLayout>
#include <QDoubleSpinBox>
#include <QLabel>
#include <QPainter>
#include <QMouseEvent>
#include <QContextMenuEvent>
#include <QMenu>
#include <QShortcut>
#include <QScrollArea>
#include <QPushButton>
#include <QFileInfo>
#include <QDir>
#include <QJsonDocument>
#include <QFile>
#include <QMessageBox>

QStringList resourceBudget(const Scene &room,const Library &assets,qint64 *peak,QJsonObject *metrics) {
    QVector<PlayFace> geometry;
    qint64 staticFaces=0;
    QSet<QUuid> pinned,moving;
    QSet<QByteArray> shapes,grids;
    QSet<QString> sprites,timers;
    int radius=0;
    QSet<QString> triggers,counts;
    qint64 scratch=0;
    for(auto v:room.rules) {
        auto r=v.toArray();
        triggers.insert(r[0].toString());
        const auto event=r[0].toString();
        for(auto id:prop_refs::targets(event.section(':',0,0),event.section(':',1))) pinned.insert(id);
        for(int i=3;i<r.size();i+=2) {
            auto op=r[i].toString(),arg=r[i+1].toString();
            if(op=="set" || op=="add" || op=="calc") counts.insert(arg.section('=',0,0));
            if(op=="call" && arg.contains('|')) counts.insert(arg.section('|',2));
            if(op=="stream") radius=arg.toInt();
            if(op=="after" || op=="every") timers.insert(arg.section('=',0,0));
            for(auto id:prop_refs::targets(op,arg)) {
                pinned.insert(id);
                if(actorAction(op) || op=="cutscene") moving.insert(id);
            }
        }
    }
    for(const auto &o:room.objects) pinned.insert(o.event.openTarget);
    QMap<int,QSet<quint16>> palette;
    QSet<QString> scanned;
    QMap<QString,qint64> costs;
    int paged=0,active=0,roads=0;
    QHash<QString,int> directions;
    const bool indexed=room.objects.size()>=pageDirectoryThreshold;
    QSet<QPair<bool,int>> columns;
    QSet<QPair<bool,QPair<int,int>>> cells;
    constexpr int liveLimit=256;
    for(int index=0;index<room.objects.size();++index) {
        const auto &o=room.objects[index];
        if(room.arena && o.asset=="humanoid") continue;
        const auto asset=assets.constFind(o.asset);
        if(o.terrain) {
            auto key=o.terrainGridKey();
            if(!grids.contains(key)) {
                const auto cells=o.terrain->cells;
                costs["Terrain"]+=o.terrain->packed().size()+cells*cells*76;
            }
            grids.insert(key);
        } else if(asset!=assets.end()) {
            if(!asset->billboard.isEmpty()) {
                const qint64 frame=asset->resolution*asset->resolution*9/8;
                if(++directions[o.asset]<=asset->directions) costs[asset->name]+=frame;
                scratch=qMax(scratch,frame*2);
                if(!sprites.contains(o.asset)) costs[asset->name]+=asset->directions*asset->poses*4;
                sprites.insert(o.asset);
                continue;
            }
            if(!scanned.contains(o.asset)) {
                scanned.insert(o.asset);
                for(const auto &face:asset->faces)
                    palette[GameDisplay::paletteIndex(author::unpack565(face.color))].insert(face.color);
            }
            bool page=radius && o.event.trigger.isEmpty() && !pinned.contains(o.id);
            if(page) {
                ++paged;
                const bool road=asset->cityRoad(o);
                roads+=road;
                const int pitch=road || indexed ? pageCellPitch : 8;
                const int x=qFloor(o.position.x()/pitch),z=qFloor(o.position.y()/pitch);
                columns.insert({road,x});
                cells.insert({road,{x,z}});
                if(QLineF(o.position,room.spawn).length()>radius+(road?46:0)) continue;
                ++active;
            }
            const qint64 bytes=asset->faces.size()*38;
            if(page || moving.contains(o.id)) {
                auto k=QJsonDocument(QJsonArray{o.asset,o.angle,o.rotationX,o.rotationZ,o.scale[0],o.scale[1],o.scale[2]}).toJson();
                if(shapes.contains(k)) continue;
                shapes.insert(k);
                if(page && bytes>1024) {
                    costs[asset->name]+=112; // Bounds and SD span
                    scratch=qMax<qint64>(scratch,8192);
                } else {
                    costs[asset->name]+=asset->faces.size()*(playFaceBytes+40);
                    scratch=qMax<qint64>(scratch,2048+bytes*2);
                }
                continue;
            }
            // Static collision data stays on SD. Include it in the source
            // asset breakdown, but count only the live directory and cache.
            costs[asset->name]+=bytes;
            staticFaces+=asset->faces.size();
            if(staticFaces<=liveLimit) {
                const auto rotation=o.orientation();
                const QVector3D origin(o.position.x(),o.height,o.position.y());
                const int owner=o.event.remove || pinned.contains(o.id) ? index : -1;
                for(const auto &face:asset->faces) {
                    PlayFace world{{},face.color,owner};
                    for(int i=0;i<3;++i)
                        world.points[i]=playVertex(rotation,o.scale,face.v+3*i)+origin;
                    geometry.append(world);
                }
            }
        }
    }
    PlayGeometryCost render;
    if(staticFaces<=liveLimit) render=playGeometryCost(geometry,room.shadows);
    if(staticFaces>liveLimit || render.approximate) {
        // Keep the live meter responsive. F8 parses the actual exported
        // directory. Here allow extra partitions for clipping and shadows.
        render.approximate=true;
        render.nodes=staticFaces*(room.shadows?3:2);
        render.cache=65536;
    }
    if(staticFaces) scratch=qMax<qint64>(scratch,8192);
    qint64 size=0;
    QStringList names=costs.keys();
    for(auto n:names) size+=costs[n];
    std::sort(names.begin(),names.end(),[&](auto a,auto b){return costs.value(a)>costs.value(b);});
    auto kib=[](qint64 bytes){return QString::number(bytes/1024.,'f',1)+" KiB";};
    const auto rules=QJsonDocument(room.rules).toJson(QJsonDocument::Compact).size();
    // 32-bit MicroPython planning allowances. Keep estimates separate from
    // measurements: allocator slack and compressed sizes vary with the build.
    const qint64 logic=rules+room.rules.size()*64+timers.size()*64+counts.size()*48+
                       (room.rules.size()>=24 ? triggers.size()*64+room.rules.size()*4 : 0);
    const qint64 pageBytes=indexed ? qMin<qint64>(paged*16,8*pageBlockCount*16) : paged*16;
    if(indexed && paged) scratch=qMax<qint64>(scratch,2048);
    const qint64 objects=room.objects.size()*4+pageBytes+(room.objects.size()-paged+active)*112+
                         shapes.size()*24+columns.size()*80+cells.size()*48;
    scratch=qMax<qint64>(scratch,rules*2);
    const qint64 activeAssets=size-staticFaces*38+render.directory()+render.cache;
    const auto estimate=activeAssets+logic+objects+scratch;
    constexpr qint64 player=80*1024;
    if(peak) *peak=estimate;
    if(metrics) {
        metrics->insert("peakBytes",estimate);
        metrics->insert("playerAllowanceBytes",player);
        metrics->insert("beforeImportBytes",estimate+player);
        metrics->insert("staticGeometry",QJsonObject{{"sourceTriangles",staticFaces},{"partitions",render.nodes},
            {"approximate",render.approximate},{"directoryBytes",render.directory()},{"cacheLimitBytes",render.cache}});
    }
    // Keep individual figures visible in the default Resource budget dock.
    // The 176 KiB reference is measured after importing the player.
    QStringList lines{
        "    Estimated startup peak "+kib(estimate),
        "    Before import · allow "+kib(estimate+player),
        "    Includes "+kib(player)+" for the .mpy player",
        "    Estimated at start · assets "+kib(activeAssets),
        "    Loading workspace "+kib(scratch),
        "    Node execution "+kib(logic)+" · objects "+kib(objects),
        QString("    %1 actions · %2 timer names").arg(room.rules.size()).arg(timers.size()),
        "    Logic JSON before ID packing "+kib(rules),
        QString("    %1 streamed props · %2 road segments").arg(paged).arg(roads),
        QString("    %1 of %2 pages active").arg(active).arg(paged)
    };
    if(staticFaces) {
        lines<<QString("    Static geometry · %1 source triangles").arg(staticFaces)
             <<QString("    %1%2 partitions · %3 directory").arg(render.approximate?"~":"").arg(render.nodes).arg(kib(render.directory()))
             <<"    Render cache up to "+kib(render.cache)
             <<"    SD collision data in asset list "+kib(staticFaces*38);
        if(render.approximate) lines<<"    See Build Output for exported counts.";
    }
    lines<<"    Peak excludes spawns and save snapshots."
         <<"    Up to 64 KiB per save. Verify with Device budget.";
    int collisions=0;
    for(auto i=palette.cbegin();i!=palette.cend();++i) if(i->size()>1 && ++collisions<=5) {
        QStringList colors;
        for(auto c:*i) colors<<QColor(author::unpack565(c)).name();
        colors.sort();
        lines<<QString("    RGB332 collision · %1 share index %2").arg(colors.mid(0,6).join(", ")).arg(i.key());
    }
    if(collisions>5) lines<<QString("    %1 more palette collisions").arg(collisions-5);
    for(auto name:names.mid(0,3)) lines<<"    "+name+"   "+kib(costs[name]);
    return lines;
}

namespace {
class DoorMap : public QWidget {
public:
    DoorMap(){setToolTip("Select a door, then left-click a destination room to link it. Right-click for Set destination. Arrows show travel between scenes.");}
    QMap<QString,QStringList> links;
    QSet<QString> reachable,entries;
    QString source;
    std::function<void(QString)> choose;
    std::function<void(QString,QPoint)> menu;
    QRect card(int i) const {return {24+i%3*244,40+i/3*126,192,60};}
    void mousePressEvent(QMouseEvent *e) override {
        if(e->button()!=Qt::LeftButton)return;
        int i=0;
        for(auto path:links.keys()) if(card(i++).contains(e->pos())) {choose(path);return;}
    }
    void contextMenuEvent(QContextMenuEvent *e) override {
        int i=0;
        for(auto path:links.keys()) if(card(i++).contains(e->pos())) {
            if(path!=source)menu(path,e->globalPos());
            return;
        }
    }
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        p.fillRect(rect(),QColor("#14242e"));
        auto names=links.keys();
        for(auto path:names) for(auto dest:links.value(path)) {
            if(!links.contains(dest) || path==dest) continue;
            auto a=card(names.indexOf(path)),b=card(names.indexOf(dest));
            const bool right=a.center().x()<b.center().x();
            const auto ink=QColor(path==source?"#65dac2":"#84aabf");
            p.setPen(QPen(ink,2));
            if(a.y()==b.y() && qAbs(a.x()-b.x())==244) {
                int y=a.center().y()+(right?-8:8);
                int x=right?b.left():b.right();
                p.drawLine(right?a.right():a.left(),y,x,y);
                for(int sign:{-1,1}) p.drawLine(x,y,x+(right?-8:8),y+5*sign);
            } else {
                int s=a.y()<=b.y()?1:-1;
                int x=a.center().x()+s*16,y=s>0?a.bottom():a.top();
                int u=b.center().x()+s*16,v=s>0?b.top():b.bottom();
                int mid=y+s*21;
                if(a.y()==b.y()) v=b.bottom();
                p.drawLine(x,y,x,mid);p.drawLine(x,mid,u,mid);p.drawLine(u,mid,u,v);
                for(int sign:{-1,1}) p.drawLine(u,v,u+sign*5,v+(v>mid?-8:8));
            }
        }
        int i=0;
        for(auto name:names) {
            auto r=card(i++);
            auto color=QColor(!reachable.contains(name)?"#ffc16b":name==source?"#63dfc5":"#a8c6d6");
            p.setPen(QPen(color,name==source?2:1));p.setBrush(QColor(name==source?"#204c4c":"#203844"));
            p.drawRoundedRect(r,7,7);
            p.drawText(r.adjusted(6,5,-6,-27),Qt::AlignCenter,fontMetrics().elidedText(QFileInfo(name).completeBaseName(),Qt::ElideMiddle,176));
            const auto count=links.value(name).size();
            p.drawText(r.adjusted(4,27,-4,-3),Qt::AlignCenter,!reachable.contains(name)?"Unreachable":
                (entries.contains(name)?"Entry · ":"")+QString::number(count)+(count==1?" door":" doors"));
        }
    }
};
}

void editWorld(QWidget *parent,const QString &manifest,const QString &file,const Scene &source,Library assets,int selected,std::function<void(Scene)> apply) {
    auto &d=*new ToolForm(parent);d.setObjectName("worldMap");d.setWindowTitle("World map");
    auto &current=d.keep<Scene>(source);
    auto &layout=*new QVBoxLayout(&d);
    auto map=new DoorMap;
    auto &area=d.control<QScrollArea>();
    area.setWidget(map);area.setWidgetResizable(true);area.setMinimumSize(520,175);d.resize(776,400);
    map->source=relativeProjectScene(manifest,file);
    QFile header(manifest);
    if(!header.open(QIODevice::ReadOnly)) {delete &d;return;}
    auto root=QJsonDocument::fromJson(header.readAll()).object();
    const auto flow=root["flow"].toObject();
    if(flow.isEmpty()) map->entries.insert(root["openingScene"].toString());
    else {
        QStringList pending{"start"};QSet<QString> seen;
        while(!pending.isEmpty()) {
            auto id=pending.takeLast();
            if(seen.contains(id)) continue;
            seen.insert(id);
            auto node=flow[id].toObject();
            if(node["kind"]=="level") map->entries.insert(node["scene"].toString());
            for(auto path:node["to"].toArray()) pending<<path.toString();
        }
    }
    const auto dir=QFileInfo(manifest).dir();
    QStringList skipped;
    for(auto path:projectScenes(manifest)) {
        Scene room;
        if(path==map->source) room=current;
        else if(!readSceneFile(dir.filePath(path),assets,room).isEmpty()) {skipped<<path;continue;}
        if(room.tiles || room.arena) continue;
        auto &links=map->links[path];
        for(auto &o:room.objects) if(!o.event.destination.isEmpty()) links<<o.event.destination;
    }
    if(!map->links.contains(map->source)) {
        QMessageBox::information(parent,"World map","Open a 3D room in the project first.");delete &d;return;
    }
    map->setMinimumSize(728,126*((map->links.size()+2)/3)+16);map->setCursor(Qt::PointingHandCursor);
    auto headerLabel=new QLabel("Editing "+map->source+"   ·   Select a door prop, then click its destination room.");
    headerLabel->setTextFormat(Qt::PlainText);headerLabel->setWordWrap(true);layout.addWidget(headerLabel);
    layout.addWidget(&area);
    auto &row=*new QHBoxLayout;auto &spawn=*new QHBoxLayout;
    auto &door=d.control<QComboBox>();auto &dest=d.control<QComboBox>();
    auto &link=d.control<QPushButton>("Set destination");
    row.addWidget(&door,1);row.addWidget(new QLabel("→"));row.addWidget(&dest,2);row.addWidget(&link);
    layout.addLayout(&row);
    dest.addItem("Stay here",QString());
    for(auto n:map->links.keys()) if(n!=map->source) dest.addItem(n,n);
    for(int i=0;i<current.objects.size();++i) {
        const auto &o=current.objects[i];
        if(worldDoor(current,i))
            door.addItem(QString("%1 · %2").arg(i+1).arg(o.asset),i);
    }
    door.setPlaceholderText("Select a door");
    door.setAccessibleName("Door prop");
    dest.setAccessibleName("Destination room");
    auto field=[&](QString label,double n,double limit){
        auto spin=new QDoubleSpinBox;
        spin->setRange(-limit,limit);spin->setDecimals(3);spin->setValue(n);
        spawn.addWidget(new QLabel(label));spawn.addWidget(spin);
        return spin;
    };
    auto x=field("Player start X",current.spawn.x(),worldRadius),z=field("Z",current.spawn.y(),worldRadius),yaw=field("Heading",current.heading,360);
    layout.addLayout(&spawn);
    auto &status=d.control<QLabel>();status.setWordWrap(true);status.setTextFormat(Qt::PlainText);layout.addWidget(&status);
    auto refresh=[map,skipped,&status,&current]{
        auto &links=map->links[map->source];links.clear();
        for(auto &o:current.objects) if(!o.event.destination.isEmpty()) links<<o.event.destination;
        QStringList todo=map->entries.values(),warnings;
        map->reachable.clear();
        while(!todo.isEmpty()) {
            auto key=todo.takeLast();
            if(map->reachable.contains(key)) continue;
            map->reachable.insert(key);
            todo+=map->links.value(key);
        }
        for(auto n:map->links.keys()) {
            if(!map->reachable.contains(n)) warnings<<"Unreachable: "+n;
            for(auto dest:map->links.value(n)) if(!map->links.contains(dest)) warnings<<"Missing: "+dest;
        }
        if(!skipped.isEmpty()) warnings<<"Unreadable: "+skipped.join(", ");
        status.setText(warnings.isEmpty()?"All rooms reachable":warnings.join("   ·   "));
        map->update();
    };
    auto chooseDoor=[&]{
        bool selected=door.currentIndex()>=0;
        link.setEnabled(selected);
        dest.setEnabled(selected);
        dest.setCurrentIndex(selected?dest.findData(current.objects[door.currentData().toInt()].event.destination):-1);
    };
    QObject::connect(&door,&QComboBox::currentIndexChanged,&d,chooseDoor);
    door.setCurrentIndex(door.findData(selected));chooseDoor();
    auto connectDoor=[&door,&dest,&current,refresh]{
        if(door.currentIndex()<0 || dest.currentIndex()<0) return;
        auto &e=current.objects[door.currentData().toInt()].event;
        setDoorDestination(e,dest.currentData().toString());
        refresh();
    };
    map->choose=[map,&door,&dest,connectDoor](QString path){
        if(path==map->source || door.currentIndex()<0)return;
        dest.setCurrentIndex(dest.findData(path));connectDoor();
    };
    map->menu=[map,&door,&dest](QString path,QPoint pos){
        auto *m=new QMenu(map);
        m->setAttribute(Qt::WA_DeleteOnClose);
        const auto label=dest.itemText(dest.findData(path));
        if(door.currentIndex()<0)m->addAction("Select a door first")->setEnabled(false);
        else m->addAction("Set destination · "+label,[map,&door,index=door.currentIndex(),path]{
            if(door.currentIndex()==index)map->choose(path);
        });
        m->popup(pos);
    };
    for(auto key:{QKeySequence(Qt::Key_Menu),QKeySequence(Qt::SHIFT|Qt::Key_F10)}) {
        auto *shortcut=new QShortcut(key,&dest);
        shortcut->setContext(Qt::WidgetShortcut);
        QObject::connect(shortcut,&QShortcut::activated,&dest,[map,&dest]{
            if(dest.currentIndex()>=0)map->menu(dest.currentData().toString(),dest.mapToGlobal(dest.rect().center()));
        });
    }
    QObject::connect(&link,&QPushButton::clicked,&d,connectDoor);
    refresh();
    auto &buttons=d.control<QDialogButtonBox>(QDialogButtonBox::Ok|QDialogButtonBox::Cancel);
    layout.addWidget(&buttons);
    QObject::connect(&buttons,&QDialogButtonBox::accepted,&d,[x,z,yaw,assets,&current,&status,&d]{
        current.spawn={x->value(),z->value()};current.heading=yaw->value();
        auto error=playerStartError(current,assets);
        if(!error.isEmpty()) status.setText(error);else d.accept();
    });
    QObject::connect(&buttons,&QDialogButtonBox::rejected,&d,&QDialog::reject);
    QObject::connect(&d,&QDialog::accepted,&d,[apply,&current]{apply(current);});
    d.present();
}
