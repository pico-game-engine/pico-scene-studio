// Generator recipes are self-contained. No graph operation reads a project or executes code.
const QStringList &generatorStyles() {
    static const QStringList names{"Original","Medieval","Fantasy","Modern","Industrial",
                                   "Science fiction","Cartoon","Retro low-poly","Custom"};
    return names;
}
QJsonArray styleColors(int style) {
    // Timber, masonry, accent, foliage, metal, light.
    static const char *palettes[] = {
        "965732 bcb4a0 b74032 589542 506477 ffc356",
        "794728 dcc396 963d2d 63843c 474655 ffd683",
        "63417c b4a4dc 416bc4 38ab92 393e64 ffba52",
        "9f7753 d8dfe0 238295 659e61 354053 f5ce78",
        "705039 9b9b8f e87b20 697441 3d4851 fce257",
        "464375 9baccb 29c7e4 42d095 212d46 fa5891",
        "bb652f fde7a3 ee454e 6acd3d 514177 ffe437",
        "834c53 c8a980 bd5444 729a50 42435b f8c65c"
    };
    QJsonArray colors;
    for (auto value : QString::fromLatin1(palettes[qBound(0,style,7)]).split(' ')) colors.append("#"+value);
    return colors;
}
QJsonObject styledRecipe(QJsonObject recipe, int style, QJsonArray custom) {
    recipe = editableRecipe(recipe);
    recipe["version"] = 3;
    recipe["style"] = style;
    recipe["colors"] = custom;
    require(generatorFor(recipe), "Choose a style or six #RRGGBB colors for Custom.");
    return recipe;
}

static const QString favoriteKey = "assetWorkspace/favoriteGenerators";
QStringList generatorFavorites() {
    return QSettings("PicoGameEngine","SceneStudio").value(favoriteKey).toStringList();
}
QString favoriteGenerator(const QString &kind, bool on, bool preview) {
    bool found = false;
    for (const auto &g : generators()) if (g.name == kind) found = true;
    if (!found) return "Choose an existing generator.";
    auto list = generatorFavorites();
    list.removeAll(kind);
    if (on) list.append(kind);
    if (!preview) QSettings("PicoGameEngine","SceneStudio").setValue(favoriteKey,list);
    return {};
}

const QVector<Parameter> &componentFields() {
    static const QVector<Parameter> fields{
        {"x","Move X",0,-50,50,2}, {"y","Lift",0,-50,50,2}, {"z","Move Z",0,-50,50,2},
        {"width","Scale X",1,.05,12,2}, {"height","Scale Y",1,.05,12,2}, {"depth","Scale Z",1,.05,12,2},
        {"turn","Yaw °",0,-180,180}, {"copies","Copies",1,1,12}, {"spacing","Spacing",1.3,0,20,2},
        {"scatter","Scatter",0,0,10,2},
        {"material","Material",0,0,6,0,{"Inherit","Timber","Masonry","Accent","Foliage","Metal","Light"},true}
    };
    return fields;
}
QStringList componentSources() {
    static const auto list = [] {
        QStringList items{"Group","Box","Cylinder","Sphere","Pyramid","Wedge","Cone","Octahedron"};
        for (const auto &g : generators()) if (g.build != graphMesh) items << g.name;
        return items;
    }();
    return list;
}
namespace {
QJsonObject component(QString source, int parent, int index) {
    QJsonObject n{{"source",source},{"recipe",QJsonObject{}},{"parent",parent},{"px",210*index},{"py",0},{"expose",QJsonArray{}}};
    for (const auto &f : componentFields()) n[f.key] = f.initial;
    return n;
}
const Generator *catalogSource(const QString &source) {
    for (const auto &g : generators()) if (g.name == source && g.build != graphMesh) return &g;
    return nullptr;
}
int sourceCost(const QString &source) {
    static const auto costs = [] {
        QMap<QString,int> result;
        for (const auto &source : componentSources()) {
            Mesh mesh;
            if (auto *g = catalogSource(source)) mesh = g->build(g->defaults());
            else if (source != "Group") primitive(mesh,source,1,{},0xffff);
            result.insert(source,int(mesh.size()));
        }
        return result;
    }();
    return costs.value(source);
}
bool validGraph(const QJsonObject &r,QVector<Mesh> *snapshots) {
    const auto nodes = r["nodes"].toArray();
    if (nodes.isEmpty() || nodes.size()>32) return false;
    if(snapshots)snapshots->resize(nodes.size());
    int total=0, work=0;
    for (int i=0;i<nodes.size();++i) {
        const auto n = nodes[i].toObject();
        auto source = n["source"].toString();
        auto snapshot=n["recipe"].toObject();
        if (!n["recipe"].isObject()) return false;
        if (!snapshot.isEmpty() && (!catalogSource(source) || snapshot["kind"]!=source || !generatorFor(snapshot))) return false;
        if (n.size()!=componentFields().size()+6 || !componentSources().contains(source) || !n["expose"].isArray()) return false;
        for (auto key : {"px","py"})
            if (!n[key].isDouble() || qAbs(n[key].toDouble())>100000) return false;
        QSet<QString> keys;
        for (const auto &field : componentFields()) {
            auto v=n[field.key];
            if (!v.isDouble() || v.toDouble()<field.minimum || v.toDouble()>field.maximum ||
                (!field.decimals && v.toDouble()!=qRound(v.toDouble()))) return false;
            keys.insert(field.key);
        }
        for (auto key : n["expose"].toArray()) if (!keys.remove(key.toString())) return false;
        int copies=1, depth=0;
        double extent=25;
        for (int at=i+1;at!=0;) {
            if (at<1 || at>nodes.size() || ++depth>12) return false;
            const auto p=nodes[at-1].toObject();
            int count=p["copies"].toInt(-1);
            if (count<1 || count>12 || (copies*=count)>128) return false;
            extent=extent*std::max({p["width"].toDouble(),p["height"].toDouble(),p["depth"].toDouble()})
                +qAbs(p["x"].toDouble())+qAbs(p["y"].toDouble())+qAbs(p["z"].toDouble())+
                (count-1)*p["spacing"].toDouble()+2*p["scatter"].toDouble();
            if (extent*r["scale"].toDouble()>30000) return false;
            at=p["parent"].toInt(-1);
        }
        work+=copies;
        if(snapshot.isEmpty())total+=copies*sourceCost(source);
        else {
            // Validate the actual seed used for every copy and hand off the
            // unstyled mesh only for this generation request.
            snapshot["seed"]=r["seed"];
            auto mesh=catalogSource(source)->build(snapshot);
            total+=copies*mesh.size();
            if(snapshots)(*snapshots)[i]=std::move(mesh);
        }
        if (work>256 || total>2048) return false;
    }
    return total>0;
}
QString parameterKey(int index,QString key) {return QString("part%1.%2").arg(index).arg(key);}
}
QVector<Parameter> exposedFields(const QJsonObject &r) {
    QVector<Parameter> fields;
    int index=0;
    for (auto value : r["nodes"].toArray()) {
        auto n=value.toObject();
        ++index;
        for (auto field : componentFields()) if (n["expose"].toArray().contains(field.key)) {
            field.key=parameterKey(index,field.key);
            field.label=QString("#%1 %2").arg(index).arg(field.label);
            fields.append(field);
        }
    }
    return fields;
}
double fieldValue(const QJsonObject &recipe, const QString &key) {
    if (!key.contains('.')) return recipe[key].toDouble();
    int index=key.section('.',0,0).mid(4).toInt()-1;
    return recipe["nodes"].toArray().at(index).toObject()[key.section('.',1)].toDouble();
}
void setField(QJsonObject &r, const QString &key, double value) {
    if (!key.contains('.')) { r[key]=value; return; }
    int index=key.section('.',0,0).mid(4).toInt()-1;
    auto nodes=r["nodes"].toArray();
    auto n=nodes.at(index).toObject();
    n[key.section('.',1)]=value;
    nodes[index]=n;
    r["nodes"]=nodes;
}

QJsonObject graphEdit(const QJsonObject &recipe, const QJsonObject &command) {
    auto kind=generatorFor(recipe);
    require(kind,"Invalid source recipe.");
    const auto op=command["op"].toString();
    for (auto it=command.begin(); it!=command.end(); ++it) {
        const auto key=it.key();
        require(key=="op" || (op=="add" && (key=="source" || key=="parent")) ||
                ((op=="edit" || op=="remove") && key=="index") ||
                ((op=="add" || op=="edit") && key=="values"),
                "Unexpected graph command field: "+key);
    }
    if (op=="create") {
        require(kind->build!=graphMesh,"This recipe already has a graph. Edit its components instead.");
        auto r=generators().last().defaults(recipe["seed"].toInt());
        r["uv"]=recipe["uv"];
        if (recipe["locks"].toArray().contains("seed")) r["locks"]=QJsonArray{"seed"};
        auto n=component(kind->name,0,1);
        n["recipe"]=recipe;
        r["nodes"]=QJsonArray{n};
        return styledRecipe(r,recipe["style"].toInt(),recipe["colors"].toArray());
    }
    require(kind->build==graphMesh,"Open a custom generator graph.");
    auto r=recipe;
    auto nodes=r["nodes"].toArray();
    int index=command["index"].toInt(-1);
    require(op=="add" || (index>0 && index<=nodes.size()),"Choose a component. The Model root is protected.");
    if (op=="add") {
        int p=command.value("parent").toInt(command.contains("parent")?-1:0);
        require(p>=0 && p<=nodes.size(),"Choose an existing parent.");
        const auto source=command["source"].toString();
        require(componentSources().contains(source),"Choose an existing component source.");
        auto n=component(source,p,nodes.size()+1);
        const auto parent=p ? nodes.at(p-1).toObject() : QJsonObject{};
        n["px"]=parent["px"].toDouble()+220;
        double top=parent["py"].toDouble();
        bool occupied;
        do {
            occupied=false;
            for (auto v : nodes) {
                auto other=v.toObject();
                if (qAbs(n["px"].toDouble()-other["px"].toDouble())<175 && qAbs(top-other["py"].toDouble())<105) {
                    occupied=true;
                    top+=118;
                    break;
                }
            }
        } while (occupied);
        n["py"]=top;
        nodes.append(n);
        index=nodes.size();
    } else require(op=="edit" || op=="remove","Choose create, add, edit or remove.");
    if (op=="remove") {
        require(nodes.size()>1,"Keep one component to produce a mesh.");
        nodes.removeAt(index-1);
        for (int i=0;i<nodes.size();++i) {
            auto n=nodes.at(i).toObject();
            int p=n["parent"].toInt();
            require(p!=index,"Reconnect child nodes to Model before removing this component.");
            if (p>index) { n["parent"]=p-1; nodes[i]=n; }
        }
    } else {
        auto n=nodes.at(index-1).toObject();
        require(!command.contains("values") || command["values"].isObject(),"Supply node values as an object.");
        auto values=command["values"].toObject();
        require(op!="edit" || !values.isEmpty(),"Supply component settings in values.");
        require(op!="add" || (!values.contains("source") && !values.contains("parent")),
                "Specify source and parent directly on the add command.");
        if (values.contains("source") && n["source"]!=values["source"]) n["recipe"]=QJsonObject{};
        for (auto it=values.begin();it!=values.end();++it) {
            require(n.contains(it.key()),"Unknown component setting.");
            n[it.key()]=it.value();
        }
        nodes[index-1]=n;
    }
    r["nodes"]=nodes;
    // Keep references to exposed controls stable when indices shift.
    QJsonArray locks;
    QJsonObject ranges;
    QSet<QString> active;
    for (auto f : kind->fields+exposedFields(r)) active.insert(f.key);
    active.insert("seed");
    auto ordered=active.values();
    ordered.sort();
    for (auto key : ordered) {
        auto oldKey=key;
        if (op=="remove" && key.contains('.')) {
            int id=key.section('.',0,0).mid(4).toInt();
            if (id>=index) oldKey=parameterKey(id+1,key.section('.',1));
        }
        if (recipe["locks"].toArray().contains(oldKey)) locks.append(key);
        if (recipe["ranges"].toObject().contains(oldKey)) ranges[key]=recipe["ranges"].toObject()[oldKey];
    }

    r["locks"]=locks;
    r["ranges"]=ranges;
    require(generatorFor(r),"Check component values and wires. Keep a tree of up to 32 nodes and 2,048 triangles.");
    return r;
}
