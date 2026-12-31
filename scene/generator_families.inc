// Catalog entries share units and materials. The final dimensions are measured in scene units.
void addFamilies(QVector<Generator> &list) {
    auto add=[&](QString category, QString names, QString tags, double w, double h, double d) {
        for (auto name : names.split('|')) {
            static const QMap<QString,QString> labels{
                {"Table","Planks"},{"Stairs","Extra steps"},{"Fence","Extra posts"},{"Roof","Ribs"},
                {"Wall","Extra merlons"},{"Pillar","Rings"},{"Barrel","Hoops"},{"Shelf","Levels"},
                {"Chair","Planks"},{"Cabinet","Drawers"},{"Sign","Boards"},{"Road","Extra dashes"},
                {"Platform","Extra planks"},{"Corridor","Beams"},{"Pipe","Bands"},{"Tower","Windows"},
                {"House","Pane pairs"},{"Lantern","Bands"},{"Container","Ribs"},{"Crate","Slats"}};
            list.append({name,{{"width","Width",w,.2,25,2},{"height","Height",h,.2,25,2},
                {"depth","Depth",d,.2,25,2},{"detail",labels.value(name,"Detail"),3,1,6},
                {"finish","Finish",0,0,3,0,{"Natural","Warm","Cool","Weathered"},true}},
                category,tags,familyMesh});
        }
    };
    add("Nature","Bush|Flower|Mushroom","garden foliage forest plant",1,1,1);
    add("Nature","Dead Tree|Cactus","trunk branches desert dry forest",2,3,1.3);
    add("Architecture","House|Market Stall","medieval village home shop timber cottage",5,4,4);
    add("Architecture","Tower","castle keep turrets battlement",3,7,3);
    add("Architecture","Wall|Roof","modular stone brick tile gable",4,2,1.4);
    add("Architecture","Bridge|Stairs","crossing ramp steps modular",4,1.6,2);
    add("Architecture","Door|Window","frame modular entrance glass",1.3,2,.25);
    add("Furniture","Table|Bed","wood interior bedroom desk",2.4,1.1,1.5);
    add("Furniture","Chair|Throne","seat king royal stool",1.1,1.8,1);
    add("Furniture","Shelf|Cabinet","shelves bookcase wardrobe drawers",1.6,2.2,.7);
    add("Props","Crate|Barrel|Chest","storage box treasure cargo",1.2,1.1,1);
    add("Props","Bottle|Candle|Lantern","light glass potion flame",.45,.85,.45);
    add("Props","Sign","village road post direction",1.8,2,.3);
    add("Dungeon","Pillar","temple column",1.3,2.5,1.3);
    add("Dungeon","Trap","spikes pit",1.3,.75,1.3);
    add("Dungeon","Arch|Gate|Ruins","castle portcullis broken entrance",3,3,.8);
    add("Dungeon","Corridor","passage hallway tunnel",3,3,5);
    add("Characters","Humanoid|Peasant|Guard|Skeleton","npc person villager soldier bones knight",1.1,1.9,.65);
    add("Characters","Creature","animal beast monster quadruped",1.3,1.5,2);
    add("Weapons","Sword|Axe|Bow|Staff","blade handle archer wizard magic",.75,2,.25);
    add("Weapons","Shield","armor heraldry crest",1,1.3,.25);
    add("Vehicles","Car|Truck|Cart","transport wagon wheels",2,1.8,3.8);
    add("Vehicles","Boat|Aircraft","transport sail plane wing",3,2.6,4.5);
    add("Science fiction","Machine|Console","sci-fi terminal computer factory",2,2,1.2);
    add("Science fiction","Pipe|Container","sci-fi industrial cargo modular",3,1.5,1.4);
    add("Science fiction","Spaceship","sci-fi rocket spacecraft fighter",3.4,1.2,4.2);
    add("Environment","Fence","rail segment modular garden",4,1.4,.2);
    add("Environment","Road","street path segment modular",4,.2,2);
    add("Environment","Platform","deck structure segment modular",4,.48,2);
    add("Environment","Modular Frame","structure beam kit",4,2.8,.4);
    list.append({"Custom", {{"scale","Scale",1,.1,10,2},
        {"finish","Finish",0,0,3,0,{"Natural","Warm","Cool","Weathered"},true}},
        "Custom","node editor generator graph kit parts",graphMesh});
}

void applyStyle(Mesh &mesh,const QJsonObject &r) {
    int style=r["style"].toInt(), finish=r["finish"].toInt();
    if (!style && !finish) return;
    auto colors=style==8?r["colors"].toArray():styleColors(style);
    static const float warmth[][3]={{1,1,1},{1.15f,.94f,.78f},{.79f,.96f,1.18f},{.77f,.8f,.83f}};
    QHash<quint16,quint16> map;
    for (auto &face:mesh) {
        const auto key=face.color;
        if (!map.contains(key)) {
            auto c=QColor::fromRgb(unpack565(key));
            int hue=c.hue();
            int role=c.saturation()<52 ? (c.value()<150?4:1) :
                     hue<16 || hue>285 ? 2 : hue<48 ? (c.value()>230?5:0) :
                     hue<165 ? 3 : 4;
            auto shade=style ? QColor(colors[role].toString()) : c;
            float factor=style ? .63f+.45f*c.valueF() : 1.f;
            auto tint=[&](int v,int i){return qBound(0,qRound(v*factor*warmth[finish][i]),255);};
            face.color=pack565(qRgb(tint(shade.red(),0),tint(shade.green(),1),tint(shade.blue(),2)));
            map.insert(key,face.color);
        } else face.color=map.value(key);
    }
}

// Construct in normalized local space. Segments have a flat bottom and can be
// assembled, stretched or turned by a parent in a custom generator graph.
struct Parts : Builder {
    using Builder::Builder;
    static constexpr QRgb wood=0x985e32, dark=0x613720, stone=0xbcb7ae, metal=0x475465,
        leaf=0x528742, red=0xbd3934, gold=0xffc64b, light=0xebe4ce, glass=0x66afcb;
    void part(QString shape,float x,float y,float z,float w,float h,float d,QRgb color,float roll=0,float pitch=0) {
        int start=mesh.size();
        solid(shape,{},V(w,h,d),tint(color,1+.12f*noise()));
        auto q=QQuaternion::fromEulerAngles(pitch,0,roll);
        for (int i=start;i<mesh.size();++i)
            for(auto &v:mesh[i].v) v.p=q.rotatedVector(v.p)+V(x,y,z);
    }
    void box(float x,float y,float z,float w,float h,float d,QRgb color,float angle=0) {
        part("Box",x,y,z,w,h,d,color,angle);
    }
    void post(float x,float y,float z,float w,float h,QRgb color,float angle=0) {
        part("Cylinder",x,y,z,w,h,w,color,angle);
    }
    void gem(float x,float y,float z,float w,float h,float d,QRgb color) {
        part("Octahedron",x,y,z,w,h,d,color);
    }
    void roof(float x,float y,float z,float w,float h,float d,QRgb color) {
        V a(x-w/2,y,z-d/2), b(x+w/2,y,z-d/2), c(x+w/2,y,z+d/2), e(x-w/2,y,z+d/2);
        V back(x,y+h,z-d/2), front(x,y+h,z+d/2);
        quad(a,b,c,e,tint(color,.6));
        face(a,back,b,tint(color,.8));
        face(e,c,front,tint(color,.8));
        quad(a,e,front,back,tint(color,1));
        quad(b,back,front,c,tint(color,1.1));
    }
    // Rig only a temporary render copy. Ordinary generated meshes stay editable.
    Clip *rig = nullptr;
    void limb(int start, QString name) {
        if (!rig) return;
        V low(1e6,1e6,1e6), high=-low;
        for(int i=start;i<mesh.size();++i) {
            mesh[i].owner=rig->parts.size();
            for(auto &v:mesh[i].v) for(int j=0;j<3;++j) {
                low[j]=qMin(low[j],v.p[j]);
                high[j]=qMax(high[j],v.p[j]);
            }
        }
        auto pivot=(low+high)*.5f;
        pivot.setY(high.y());
        rig->parts.append({name,0,pivot});
    }
    void craft(QString k,int n) {
        constexpr int sides[]{-1,1};
        auto along=[](int i,int count){return (i+.5f)/count-.5f;};
        if(k=="Bush") {
            for(int i=0;i<n+2;++i)
                crown({.62f*along(i,n+2),0,.12f*noise()},{.27f,.85f+.14f*noise(),.37f},6,.65,leaf,true);
        } else if(k=="Flower") {
            post(0,0,0,.065,.75,leaf);
            for(int i=0;i<n+4;++i) {
                float a=i*2*M_PI/(n+4);
                gem(.27*cos(a),.62,.27*sin(a),.32,.27,.32,red);
            }
            gem(0,.68,0,.38,.32,.38,gold);
        } else if(k=="Mushroom") {
            post(0,0,0,.32,.64,light);
            crown({0,.52f,0},{.5f,.48f,.5f},n+5,.18,red,true);
            for(int i=0;i<n;++i) {
                float a=i*2*M_PI/n;
                gem(.27*cos(a),.72,.27*sin(a),.12,.18,.12,light);
            }
        } else if(k=="Dead Tree" || k=="Cactus") {
            bool dry=k=="Dead Tree";
            auto c=dry?dark:leaf;
            post(0,0,0,dry?.15:.26,1,c);
            for(int i=0;i<=n;++i) {
                float side=i%2?1:-1, y=.28f+.47f*i/(n+1), z=.1f*noise();
                post(0,y,z,dry?.08:.14,.4,c,-side*(dry?49:90));
                if (!dry) post(side*.4,y-.05,z,.14,.27+noise()*.06,c);
            }
        } else if(k=="House" || k=="Market Stall") {
            bool house=k=="House";
            if(house) {
                box(0,0,0,.92,.6,.87,light);
                roof(0,.6,0,1,.4,.99,red);
                box(.27,.63,-.17,.11,.34,.15,stone);
                box(0,0,.445,.18,.42,.04,dark);
                for(int s:sides)for(int j=0;j<n;++j)
                    box(s*(.13+.28*(j+.5)/n),.24,.444,.2/n,.23,.034,glass);
            } else {
                box(0,0,0,.98,.38,.72,wood);
                for(int j=0;j<n+2;++j) {
                    float x=along(j,n+2);
                    roof(x,.76,0,1.f/(n+2),.15,1,j%2?red:light);
                    gem(x,.37,.1,.75/(n+2),.16,.22,j%2?leaf:gold);
                }
            }
            for(int s:sides)for(int t:sides)box(.44*s,0,.43*t,.06,house?.63:.8,.06,dark);
        } else if(k=="Tower" || k=="Wall" || k=="Ruins") {
            bool tower=k=="Tower", ruins=k=="Ruins";
            if(!ruins) box(0,0,0,1,.86,1,stone);
            for(int i=0;i<n+2;++i) {
                float x=along(i,n+2);
                if(ruins) box(x,0,0,.96/(n+2),.55+.42*noise(),.89,stone);
                else for(int s:sides)box(x,.86,.37*s,.62/(n+2),.14,.26,stone);
            }
            if(tower) {
                box(0,.78,0,1.1,.08,1.1,metal);
                for(int i=0;i<n;++i)box(0,.1+.65*i/n,.5,.15,.45/n,.02,dark);
            }
        } else if(k=="Roof") {
            float ridge=.94f+.055f*noise();
            roof(0,0,0,1,ridge,1,red);
            for(int i=0;i<n;++i)roof(0,-.015,along(i,n),1.04,ridge+.06,.08/n,dark);
        } else if(k=="Bridge" || k=="Fence" || k=="Platform" || k=="Road") {
            bool rail=k=="Fence", road=k=="Road";
            if(!rail) box(0,0,0,1,road?.06:.23,1,road?metal:wood);
            for(int i=0;i<n+2;++i) {
                float x=along(i,n+2);
                if(road) box(x,.06,0,.62/(n+2),.008,.05,light);
                else if(k=="Platform")box(x,.23,0,.92/(n+2),.04,1,wood);
                else for(int s:sides) {
                    if(rail && s<0)continue;
                    box(x,0,rail?0:.456*s,.07,1,.09,dark);
                }
            }
            if(rail) for(float y:{.25f,.71f})box(0,y,0,1,.15,.07,wood);
            if(k=="Bridge")for(int s:sides)box(0,.87,.456*s,1,.09,.08,wood);
        } else if(k=="Stairs") {
            for(int i=0;i<n+2;++i)box(along(i,n+2),0,0,1.f/(n+2),(i+1.f)/(n+2),1,stone);
        } else if(k=="Door" || k=="Window" || k=="Modular Frame") {
            bool open=k=="Modular Frame";
            for(int s:sides)box(.46*s,0,0,.08,1,.8,dark);
            for(float y:{0.f,.92f})box(0,y,0,1,.08,1,dark);
            if(!open)box(0,.08,0,.84,.84,.44,k=="Door"?wood:glass);
            for(int i=0;i<n;++i)box(.84*along(i,n),.08,0,.025,.84,.57,dark);
            if(k=="Door")box(.27,.45,.32,.1,.08,.23,gold);
        } else if(k=="Table" || k=="Bed" || k=="Chair" || k=="Throne") {
            bool bed=k=="Bed", chair=k=="Chair" || k=="Throne";
            float y=chair?.38f:bed?.27f:.83f;
            for(int s:sides)for(int t:sides)box(.4*s,0,.4*t,.11,y,.11,dark);
            box(0,y,0,1,.1,1,wood);
            for(int i=0;i<n;++i)box(along(i,n),y+.1,0,.94/n,.04,1,wood);
            if(bed) {
                box(0,y+.14,0,.99,.27,.94,light);
                box(-.27,.68,0,.29,.15,.78,light);
                box(.15,.55,0,.67,.24,.98,red);
            }
            if(chair) {
                box(0,.45,-.43,.95,.55,.09,k=="Throne"?red:wood);
                if(k=="Throne") {
                    for(int s:sides) box(.43*s,.49,0,.12,.19,.88,gold);
                    gem(0,.9,-.43,.23,.22,.23,gold);
                }
            }
        } else if(k=="Shelf" || k=="Cabinet") {
            for(int s:sides)box(.46*s,0,0,.08,1,.95,dark);
            box(0,0,-.45,.9,1,.1,wood);
            for(int i=0;i<=n;++i)box(0,.95*i/n,0,1,.05,1,dark);
            if(k=="Cabinet")for(int i=0;i<n;++i) {
                box(0,.95*i/n+.025,0,.84,.9/n,.9,wood);
                box(0,.95*(i+.5)/n,.47,.12,.19/n,.08,gold);
            }
        } else if(k=="Barrel" || k=="Bottle" || k=="Candle" || k=="Lantern") {
            bool barrel=k=="Barrel", bottle=k=="Bottle";
            post(0,0,0,1,.7,barrel?wood:bottle?leaf:k=="Candle"?light:gold);
            if(barrel)post(0,.7,0,.92,.3,wood);
            if(bottle) {post(0,.69,0,.41,.29,leaf);post(0,.94,0,.32,.1,wood);}
            if(k=="Candle") {post(0,.7,0,.08,.08,dark);gem(0,.76,0,.23,.24,.23,gold);}
            if(k=="Lantern") {
                part("Cone",0,.68,0,1.3,.24,1.3,metal);
                for(int s:sides)for(int t:sides)box(.34*s,0,.34*t,.06,.71,.06,metal);
                post(0,.88,0,.2,.12,metal);
            }
            for(int i=0;i<n;++i)post(0,.04+.62*(i+.5)/n,0,1.04,.09/n,barrel||k=="Lantern"?metal:gold);
        } else if(k=="Crate" || k=="Chest" || k=="Container") {
            bool cargo=k=="Container";
            box(0,0,0,1,1,1,cargo?glass:wood);
            for(int i=0;i<n;++i)box(along(i,n),0,0,.19/n,1.02,1.04,cargo?metal:dark);
            for(float y:{.01f,.87f})box(0,y,0,1.04,.12,1.06,metal);
            if(k=="Chest"){box(0,1,0,.94,.18,.88,dark);box(0,.68,.54,.19,.32,.1,gold);}
        } else if(k=="Sign") {
            box(0,0,0,.12,1,.4,dark);
            for(int i=0;i<n;++i)box(.09*(i%2?1:-1),.43+.56*i/n,.24,.85,.51/n,.49,wood);
        } else if(k=="Pillar" || k=="Trap") {
            if(k=="Pillar") {
                post(0,0,0,.63,1,stone);
                for(int i=0;i<n;++i)post(0,(i+.5)/n,0,.74,.12/n,metal);
                box(0,.9,0,1,.1,1,stone);
            } else for(int i=0;i<n+2;++i)
                part("Cone",along(i,n+2),.1,0,.95/(n+2),.86,.42,metal);
            box(0,0,0,1,.1,1,stone);
        } else if(k=="Arch" || k=="Gate" || k=="Corridor") {
            for(int s:sides)box(.43*s,0,0,.14,.83,1,stone);
            box(0,.81,0,1,.19,1,stone);
            if(k=="Corridor")box(0,0,0,1,.05,1,metal);
            for(int i=0;i<n+1;++i) {
                float f=along(i,n+1);
                if(k=="Gate")box(f*.71,0,0,.15/(n+1),.85,.26,metal);
                else if(k=="Arch")box(.73*f,.8-.6*f*f,0,.77/(n+1),.19+.6*f*f,1.06,stone);
                else box(0,.71,f,.77,.1,.11,wood);
            }
        } else if(k=="Humanoid" || k=="Peasant" || k=="Guard" || k=="Skeleton") {
            bool bones=k=="Skeleton", guard=k=="Guard";
            auto skin=bones?light:0xd39059u, shirt=bones?light:guard?metal:k=="Peasant"?leaf:red;
            for(int s:sides) {
                int start=mesh.size();
                const QString side=s<0?"Left ":"Right ";
                box(s*.14,0,0,bones?.07:.19,.4,.34,bones?light:dark);
                limb(start,side+"leg");
                start=mesh.size();
                box(s*.34,.38,0,bones?.06:.14,.32,.27,shirt,s*7);
                box(s*.34,.35,0,.13,.1,.26,skin);
                limb(start,side+"arm");
            }
            box(0,.34,0,bones?.1:.46,.37,.45,shirt);
            for(int i=0;i<n;++i)box(0,.39+.29*i/n,0,.48,.12/n,.48,bones?light:dark);
            box(0,.71,0,.42,.27,.5,skin);
            for(int s:sides)box(.1*s,.84,.26,.07,.045,.04,dark);
            if(!bones)box(0,.93,0,.48,.1,.58,guard?metal:dark);
            if(k=="Peasant")post(0,.93,0,.71,.06,gold);
            if(guard){post(.47,0,.24,.042,1,wood);gem(.47,.98,.24,.12,.18,.12,metal);}
        } else if(k=="Creature") {
            for(int s:sides)for(int t:sides)box(.26*s,0,t*.28,.14,.39,.17,dark);
            box(0,.3,0,.74,.36,.83,leaf);
            box(0,.58,.34,.58,.29,.37,leaf);
            for(int s:sides)gem(.21*s,.8,.39,.14,.21,.11,gold);
            for(int i=0;i<n;++i)gem(0,.6,-.13+.55*along(i,n),.19,.25,.46/n,red);
        } else if(k=="Sword" || k=="Axe" || k=="Staff" || k=="Bow" || k=="Shield") {
            if(k=="Shield") {
                box(0,.2,0,.93,.8,.47,metal);
                for(int i=0;i<n;++i)box(.8*along(i,n),.21,.25,.54/n,.72,.24,red);
                gem(0,0,0,.86,.46,.58,metal);
                gem(0,.34,.33,.32,.32,.49,gold);
            } else {
                post(0,0,0,.12,k=="Sword"?.29:1,dark);
                if(k=="Sword") {
                    box(0,.25,0,.92,.06,.74,gold);
                    box(0,.31,0,.28,.59,.42,stone);
                    part("Pyramid",0,.9,0,.28,.13,.42,stone);
                } else if(k=="Axe")box(.21,.62,0,.72,.27,.7,metal,-7);
                else if(k=="Staff")gem(0,.83,0,.5,.28,.72,glass);
                else {
                    box(0,0,0,.1,.66,.28,wood,-40);
                    box(0,1,0,.1,.66,.28,wood,-140);
                }
                for(int i=0;i<n;++i)post(0,.02+.2*i/n,0,.19,.09/n,gold);
            }
        } else if(k=="Car" || k=="Truck" || k=="Cart") {
            bool cart=k=="Cart", truck=k=="Truck";
            box(0,.21,0,.87,.29,1,cart?wood:red);
            for(int s:sides)for(int t:sides)
                part("Cylinder",.38*s,.18,.32*t,.31,.16,.31,metal,-90*s);
            if(!cart) {
                box(0,.5,truck?.24:0,.74,.35,truck?.38:.56,glass);
                box(0,.85,truck?.24:0,.78,.08,truck?.4:.6,red);
                if(truck)box(0,.48,-.23,.86,.52,.52,stone);
            }
            for(int i=0;i<n;++i) {
                if(cart)for(int s:sides)box(.4*s,.49+.35*i/n,0,.08,.29/n,1,wood);
                else box(.65*along(i,n),.31,.51,.5/n,.08,.03,gold);
            }
        } else if(k=="Boat") {
            box(0,0,0,.71,.24,.87,wood);
            for(int s:sides)box(.37*s,.08,0,.1,.24,1,dark,-s*18);
            post(0,.2,0,.075,.8,dark);
            for(int i=0;i<n;++i)box(0,.39+.56*i/n,.03,.75-.39*i/n,.55/n,.04,light);
        } else if(k=="Spaceship" || k=="Aircraft") {
            bool space=k=="Spaceship";
            box(0,.27,0,.23,.34,.9,space?metal:light);
            part("Cone",0,.44,.44,.23,.27,.34,stone,0,90);
            box(0,.35,0,1,.08,.36,space?red:stone);
            box(0,.56,.14,.17,.22,.28,glass);
            box(0,.59,-.34,.07,.34,.19,red);
            for(int i=0;i<n;++i)box(.21*along(i,n),.31,-.48,.15/n,.19,.09,space?glass:gold);
        } else if(k=="Pipe") {
            part("Cylinder",-.5,.5,0,.79,1,.79,metal,-90);
            for(int i=0;i<n;++i)part("Cylinder",along(i,n)-.03,.5,0,1,.06,1,stone,-90);
        } else if(k=="Machine" || k=="Console") {
            box(0,0,0,1,.59,1,metal);
            box(0,.59,-.22,.93,.41,.5,stone);
            if(k=="Console")box(0,.65,.05,.79,.28,.08,glass);
            else for(int s:sides)post(s*.29,.61,.23,.2,.31,red);
            for(int i=0;i<n;++i)box(.87*along(i,n),.58,.26,.58/n,.06,.16,i%2?red:gold);
        } else require(false,"Unknown generator family.");
    }
};

Mesh familyParts(const QJsonObject &r, Clip *rig) {
    Parts parts(r["seed"].toInt());
    parts.rig=rig;
    parts.craft(r["kind"].toString(),r["detail"].toInt());
    V lo(1e6,1e6,1e6), hi(-1e6,-1e6,-1e6);
    for(const auto &face:parts.mesh)for(const auto &v:face.v)
        for(int i=0;i<3;++i) {lo[i]=qMin(lo[i],v.p[i]);hi[i]=qMax(hi[i],v.p[i]);}
    V scale(float(r["width"].toDouble()),float(r["height"].toDouble()),float(r["depth"].toDouble()));
    scale = scale / (hi-lo);
    for(auto &face:parts.mesh)for(auto &v:face.v)v.p=(v.p-V(0,lo.y(),0))*scale;
    if(rig)for(int i=1;i<rig->parts.size();++i)
        rig->parts[i].pivot=(rig->parts[i].pivot-V(0,lo.y(),0))*scale;
    return std::move(parts.mesh);
}
Mesh familyMesh(const QJsonObject &r) { return familyParts(r,nullptr); }

Mesh buildGraph(const QJsonObject &r,QVector<Mesh> snapshots) {
    const auto nodes=r["nodes"].toArray();
    Builder out(r["seed"].toInt());
    const auto palette=styleColors(0);
    // Keep sibling and random draw order. Primitives vary in tint only, and
    // embedded recipes share a seed. Other catalog parts get a seed per copy.
    QVector<QVector<int>> children(nodes.size()+1);
    snapshots.resize(nodes.size());
    for (int i=0;i<nodes.size();++i) {
        const auto n=nodes.at(i).toObject();
        children[n["parent"].toInt()].append(i);
        auto sub=n["recipe"].toObject();
        const auto source=n["source"].toString();
        const auto *g=catalogSource(source);
        auto &part=snapshots[i];
        if (!g) {
            if (source!="Group") primitive(part,source,1,{},0);
            continue;
        }
        if (sub.isEmpty()) continue;
        sub["seed"]=r["seed"];
        if(part.isEmpty())part=g->build(sub);
        if (sub.value("finish").toInt()) {
            sub["style"]=0;
            applyStyle(part,sub);
        }
    }
    std::function<void(int,QMatrix4x4)> emitChildren = [&](int parent,QMatrix4x4 base) {
        for(int i:children.at(parent)) {
            const auto n=nodes.at(i).toObject();
            auto source=n["source"].toString();
            const auto *g=catalogSource(source);
            auto val=[&](QString k){return float(n[k].toDouble());};
            for(int j=0;j<n["copies"].toInt();++j) {
                QMatrix4x4 local=base;
                float jitter=val("scatter");
                float x=val("x")+val("spacing")*j+out.noise()*jitter;
                float z=val("z")+out.noise()*jitter;
                local.translate(x,val("y"),z);
                local.rotate(val("turn"),0,1,0);
                local.scale(val("width"),val("height"),val("depth"));
                const auto tint=!g && source!="Group" ? out.tint(Parts::wood,1+.12f*out.noise()) : 0;
                const Mesh part=g && snapshots.at(i).isEmpty()
                    ? g->build(g->defaults(int(out.rng()%1000000))) : snapshots.at(i);
                int start=out.mesh.size(), material=n["material"].toInt();
                float shade=1+.065f*out.noise();
                for(auto face:part) {
                    if(face.mate>=0) face.mate+=start;
                    if(material) face.color=out.tint(QColor(palette[material-1].toString()).rgb(),shade);
                    else if (!g) face.color=tint;
                    for(auto &v:face.v) {
                        v.p=local.map(v.p);

                    }
                    out.mesh.append(face);
                }
                emitChildren(i+1,local);
            }
        }
    };
    QMatrix4x4 base;
    base.scale(float(r["scale"].toDouble()));
    emitChildren(0,base);
    return std::move(out.mesh);
}
Mesh graphMesh(const QJsonObject &r) {
    return buildGraph(r,{});
}
