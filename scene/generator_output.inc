// Per-instance planning targets. The packaged game has its own scene-wide checks.
QStringList detailProfiles() { return {"Minimal","Low","Standard","Detailed"}; }
static int triangleTarget(const QString &profile) {
    int index=detailProfiles().indexOf(profile);
    require(index>=0,"Choose Minimal, Low, Standard or Detailed.");
    return 64 << index;
}

QJsonObject budget(const Document &doc,const QString &profile) {
    const int faces=doc.mesh.size(), target=triangleTarget(profile);
    const int texture=int(doc.texture.width()*doc.texture.height()*2);
    return {{"profile",profile},{"target",target},{"triangles",faces},{"overTarget",faces>target},
            // As in writeGroup, before clipping, shadows and partitioning.
            {"packedFaceBytes",faces*playFaceBytes},{"streamChunks",(faces+playBatchFaces-1)/playBatchFaces},
            {"geometryBytes",faces*40},{"uvBytes",doc.mapped?faces*24:0},{"textureBytes",texture},
            {"sheetBytes",doc.sheet.count()?doc.sheet.bytes():0},{"directions",doc.sheet.count()?doc.sheet.views:0},
            {"poses",doc.sheet.count()},{"editorLimit",2048}};
}

// Lower only construction counts, never dimensions, identity, transforms or graph topology.
static bool simplify(QJsonObject &r) {
    bool changed=false;
    const auto locks=r.value("locks").toArray();
    const auto ranges=r.value("ranges").toObject();
    for(const auto &f:generatorFor(r)->fields) {
        if(!QStringList{"detail","tiers","windows","sides"}.contains(f.key) || locks.contains(f.key))continue;
        int next=r[f.key].toInt()-1;
        auto range=ranges[f.key].toArray();
        if(!range.isEmpty())next=qMin(next,range[1].toInt());
        if(next<f.minimum || (!range.isEmpty() && next<range[0].toInt()))continue;
        r[f.key]=next;
        changed=true;
    }
    auto nodes=r.value("nodes").toArray();
    for(int i=0;i<nodes.size();++i) {
        auto n=nodes[i].toObject(), snapshot=n["recipe"].toObject();
        if(snapshot.isEmpty() || !simplify(snapshot))continue;
        n["recipe"]=snapshot;
        nodes[i]=n;
        changed=true;
    }
    if(!nodes.isEmpty())r["nodes"]=nodes;
    return changed;
}

QJsonObject fitDetail(QJsonObject recipe,const QString &profile) {
    const int target=triangleTarget(profile);
    auto candidate=recipe;
    int best=generate(recipe).mesh.size();
    while(best>target && simplify(candidate) && generatorFor(candidate)) {
        const int count=generate(candidate).mesh.size();
        if(count<best) {
            best=count;
            recipe=candidate;
        }
    }
    return recipe;
}

bool canWalk(const QJsonObject &recipe) {
    return QStringList{"Guard","Humanoid","Peasant","Skeleton"}.contains(recipe["kind"].toString());
}
void walkCycle(Document &doc) {
    require(canWalk(doc.generator) && generatorFor(doc.generator),"Walk needs a Guard, Humanoid, Peasant or Skeleton recipe.");
    auto &c=doc.clip;
    c=Clip{};
    doc.mesh=familyParts(doc.generator,&c);
    applyStyle(doc.mesh,doc.generator);
    c.front=1;
    c.fps=5;
    c.poses.clear();
    for(int sign:{1,-1}) {
        QVector<Motion> pose(c.parts.size());
        for(int i=1;i<pose.size();++i)
            pose[i].rotation.setX(sign*(i<=2?1:-1)*(i%2?25:-20));
        c.poses.append(pose);
    }
}

void generatedBoard(Document &doc,bool walking,int views,int size) {
    require((views==1 || views==4 || views==8) && (size==8 || size==16),
            "Choose 1, 4 or 8 directions and 8 or 16 pixels.");
    auto copy=doc;
    if(walking)walkCycle(copy);
    copy.clip.views=views;
    copy.clip.side=size;
    copy.clip.front=1;
    copy.bake(0);
    doc.sheet=copy.sheet;
}

static const QString recoveryKey="assetWorkspace/lastRecipe";
QJsonObject lastRecipe() {
    auto data=QSettings("PicoGameEngine","SceneStudio").value(recoveryKey).toByteArray();
    auto r=QJsonDocument::fromJson(data).object();
    return generatorFor(r)?r:QJsonObject{};
}
void rememberRecipe(const QJsonObject &recipe) {
    QSettings("PicoGameEngine","SceneStudio").setValue(recoveryKey,QJsonDocument(recipe).toJson(QJsonDocument::Compact));
}
