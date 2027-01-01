// Included in project_assets.cpp to use the same recovery transaction as shared audio.
QString actorChange(TileGame &game, const QString &operation, const Obj &actor) {
    const auto name = actor["name"].toString();
    if (game.uses.contains(name)) return "Edit this placement with move, layout, ungroup or removeUse.";
    if (operation == "add" || operation == "update") return game.editActor(actor, operation == "add");
    if (operation != "remove") return "Choose add, update or remove.";
    for (int i = 0; i < game.actors.size(); ++i)
        if (game.actors.at(i).name == name && actor.size() == 1) {
            game.actors.removeAt(i);
            return {};
        }
    return "Supply just the name of an existing actor.";
}

namespace {
struct TileLevel {
    Obj raw;
    TileGame game;
    logic::Graph graph;
    bool graphChanged = false, actorsChanged = false;
    QSet<QString> savedIds;
    int find(QString id) const {
        if (QUuid(id).isNull()) return -1;
        for (int i = 0; i < graph.size(); ++i)
            if (audioId(graph[i]) == id) return i;
        return -1;
    }
};
Arr movementList(const logic::Graph &graph) {
    Arr nodes;
    for (int index = 0; index < graph.size(); ++index) {
        const auto &n = graph[index];
        if (!logic::movementParameter(n)) continue;
        int root = logic::subgraphs::root(graph, index);
        auto trigger = root < 0 ? QString() : graph[root].op + " " + graph[root].value;
        nodes.append(
            Obj{{"index", index},
                {"nodeId", audioId(n)},
                {"op", n.op},
                {"value", n.value},
                {"trigger", trigger.trimmed()},
                {"label", QString("%1 · %2 %3 · %4").arg(index + 1).arg(n.op, n.value, trigger.trimmed())}});
    }
    return nodes;
}
using FileSet = QMap<QString, QByteArray>;
QString saveTileChange(const QString &manifest, const FileSet &old, const FileSet &next, Obj &reply,
                       ClipUndo &change) {
    if (next.isEmpty()) return "No changes to save.";
    auto issue = publishFiles(QFileInfo(manifest).absoluteDir(), old, next, reply);
    if (!issue.isEmpty()) return issue;
    change = {manifest, reply["backup"].toString(), {}};
    for (auto path : next.keys())
        change.files[path] = Obj{{"before", digest(old[path])}, {"after", digest(next[path])}};
    return {};
}

QString actorBatch(const Arr &batch, QMap<QString, TileLevel> &levels, Arr &review) {
    if (batch.isEmpty()) return "Add at least one actor change.";
    QSet<QPair<QString, QString>> seen;
    for (QJsonValue entry : batch) {
        const auto room = entry["room"].toString(), op = entry["operation"].toString();
        const auto actor = entry["actor"].toObject();
        const auto name = actor["name"].toString();
        if (!levels.contains(room) || entry.toObject().size() != 3)
            return "Choose a tile level, operation and actor for each change.";
        if (seen.contains({room, name})) return "Combine changes to " + name + " in " + room + ".";
        seen.insert({room, name});
        auto &level = levels[room];
        auto &game = level.game;
        auto get = [&]() -> Obj {
            for (const auto &a : std::as_const(game.actors))
                if (a.name == name) return a.json();
            return {};
        };
        const auto before = get();
        auto issue = actorChange(game, op, actor);
        if (!issue.isEmpty()) return room + " · " + name + " · " + issue;
        const auto after = get();
        if (before == after) continue;
        level.actorsChanged = true;
        review.append(
            Obj{{"room", room}, {"actor", name}, {"operation", op}, {"before", before}, {"after", after}});
    }
    return {};
}

// A link owns exactly one movement operand per use. The rest of the
// graph, including private callback names, remains local to each level.
QString movementEdit(const Obj &request, Obj &groups, QMap<QString, TileLevel> &levels,
                     const studio_nodes::Preset &preset, Arr &review) {
    const auto op = request["operation"].toString();
    const bool insert = op == "insert", create = op == "create" || insert, link = create || op == "link";
    const auto id =
        create ? QUuid::createUuid().toString(QUuid::WithoutBraces) : request["groupId"].toString();
    auto group = groups[id].toObject();
    if (!create && group.isEmpty()) return "Choose an existing movement group.";
    Arr uses = group["uses"].toArray();
    if (op == "remove") {
        if (!uses.isEmpty()) return "Unlink all uses before removing this group.";
        groups.remove(id);
        review.append(Obj{{"operation", "remove"}, {"name", group["name"]}});
        return {};
    }
    if (!link && op != "update" && op != "override" && op != "reset" && op != "unlink")
        return "Unknown movement operation.";
    auto targets = request["uses"].toArray();
    if (link && targets.isEmpty()) return "Choose at least one level.";
    auto part = logic::decode(preset.data.toArray());
    const int parameter = request["parameter"].toInt(-1);
    if (insert && (parameter < 0 || parameter >= part.size() || !logic::movementParameter(part[parameter])))
        return "Choose a movement parameter from an available preset.";
    if (create) {
        const auto name = request["name"].toString().trimmed();
        if (name.isEmpty() || name.size() > 80) return "Name the movement group (up to 80 characters).";
        for (QJsonValue g : groups)
            if (g["name"] == name) return "Choose a distinct movement group name.";
        group = {{"name", name}};
        if (insert) group["preset"] = preset.key();
    }
    const auto value = request["value"].toString();
    if ((op == "override" || op == "update") && value.isEmpty()) return "Enter a movement value.";
    if (op == "update" && uses.isEmpty()) return "Link a use before editing movement.";
    if (link) {
        for (QJsonValue t : targets) {
            const auto room = t["room"].toString();
            const auto target = t.toObject();
            for (auto k : target.keys())
                if (k != "room" && k != "local" && k != "nodeId" && k != "index")
                    return "Unknown use field " + k;
            if (target.contains("local") && !target["local"].isBool()) return "Local must be true or false.";
            if (int(target.contains("nodeId")) + int(target.contains("index")) != (insert ? 0 : 1))
                return insert ? "Use only room and optional local when inserting."
                              : "Use either nodeId or index.";
            if (!levels.contains(room)) return "Unknown tile level " + room;
            auto &level = levels[room];
            int i = t["index"].toInt(-1);
            if (insert) {
                i = level.graph.size() + parameter;
                studio_nodes::appendGroup(level.graph, part, preset.name, {}, GameKind::Tiles);
            } else if (t.toObject().contains("nodeId")) {
                i = level.find(t["nodeId"].toString());
            }
            if (i < 0 || i >= level.graph.size() || !logic::movementParameter(level.graph[i]))
                return room + " · Choose an available movement node.";
            auto &n = level.graph[i];
            const auto uid = audioId(n);
            for (QJsonValue g : groups)
                for (QJsonValue u : g["uses"].toArray())
                    if (u["room"] == room && u["nodeId"] == uid) return room + " · Already linked.";
            for (QJsonValue u : uses)
                if (u["room"] == room && u["nodeId"] == uid) return "Duplicate movement use.";
            if (!group.contains("op")) {
                group["op"] = n.op;
                group["value"] = value.isEmpty() ? n.value : value;
            }
            if (group["op"] != n.op) return "Choose matching actions in every level.";
            Obj use{{"room", room}, {"nodeId", uid}};
            if (t["local"].toBool()) use["override"] = n.value;
            uses.append(use);
            const auto before = n.value;
            n.value = use.value("override").toString(group["value"].toString());
            level.graphChanged |= insert || before != n.value || !level.savedIds.contains(uid);
            review.append(Obj{{"room", room},
                              {"index", i},
                              {"before", before},
                              {"after", n.value},
                              {"local", use.contains("override")}});
        }
    } else {
        bool matched = false;
        for (int j = 0; j < uses.size(); ++j) {
            auto use = uses[j].toObject();
            const auto room = use["room"].toString(), uid = use["nodeId"].toString();
            if (op != "update" && (request["room"] != room || request["nodeId"] != uid)) continue;
            matched = true;
            if (op == "unlink") {
                uses.removeAt(j);
                review.append(Obj{{"room", room}, {"operation", "unlink"}, {"nodeId", uid}});
                break;
            }
            if (!levels.contains(room)) return "Missing " + room + ". Unlink it first.";
            auto &level = levels[room];
            const int i = level.find(uid);
            if (i < 0 || !logic::movementParameter(level.graph[i]) || level.graph[i].op != group["op"])
                return room + " · Linked action changed. Unlink it first.";
            auto &n = level.graph[i];
            const auto before = n.value;
            if (op == "update" && before != use.value("override").toString(group["value"].toString()))
                return room + " · Saved value changed. Choose Override, Reset or Unlink before updating.";
            if (op == "override") use["override"] = value;
            if (op == "reset") use.remove("override");
            n.value = use.value("override").toString(op == "update" ? value : group["value"].toString());
            level.graphChanged |= n.value != before;
            uses[j] = use;
            review.append(Obj{{"room", room},
                              {"index", i},
                              {"before", before},
                              {"after", n.value},
                              {"local", use.contains("override")}});
        }
        if (!matched) return "Choose a linked use.";
        if (op == "update") group["value"] = value;
    }
    group["uses"] = uses;
    // Validate the shared value even if every use has a local override.
    if (!uses.isEmpty() && (link || op == "update")) {
        const auto test = Arr{QJsonValue(Arr{"start", "always", "", group["op"], group["value"]})};
        if (auto issue = validateRules(test, GameKind::Tiles); !issue.isEmpty()) return issue;
    }
    groups[id] = group;
    return {};
}
} // namespace

QString swapTileProject(ClipUndo &change) {
    const auto manifest = change.manifest;
    const auto root = QFileInfo(manifest).absoluteDir();
    FileSet original, next;
    for (auto file : change.files.keys()) {
        auto path = root.filePath(file), backup = root.filePath(change.backup + "/" + file);
        if (QFileInfo(path).canonicalFilePath() != path || QFileInfo(backup).canonicalFilePath() != backup)
            return "Missing or moved project file. History unchanged.";
        original[file] = readBytes(path);
        next[file] = readBytes(backup);
        if (digest(original[file]) != change.files.value(file)["after"] ||
            digest(next[file]) != change.files.value(file)["before"])
            return file + " changed since the edit. History unchanged.";
    }
    Obj result;
    return saveTileChange(manifest, original, next, result, change);
}

QString tileProject(const QString &manifest, const Obj &request, Obj &reply, ClipUndo &change) {
    const auto project = projectId(manifest);
    if (project.isEmpty() || QFileInfo(manifest).isSymLink()) return "Open a shared asset project first.";
    const auto root = QFileInfo(manifest).absoluteDir();
    const auto header = QFileInfo(manifest).fileName();
    const auto op = request["operation"].toString();
    const bool preview = request["preview"].toBool();
    FileSet old, next;
    old[header] = readBytes(manifest);
    auto doc = QJsonDocument::fromJson(old[header]).object();
    if (doc.contains("tileRuleLinks") && !doc["tileRuleLinks"].isObject()) return "Invalid movement library.";
    auto groups = doc["tileRuleLinks"].toObject();
    QByteArray review = digest(old[header]).toLatin1();
    auto args = request;
    for (auto key : {"revision", "preview", "confirm", "digest"})
        args.remove(key);
    args.remove("snapshot");
    QStringList allowed{"operation"};
    if (op == "batch")
        allowed << "batch";
    else if (op == "create" || op == "insert") {
        allowed << "name" << "uses" << "value";
        if (op == "insert") allowed << "parameter" << "preset";
    } else if (op != "inspect") {
        allowed << "groupId";
        if (op == "link") allowed << "uses";
        if (op == "override" || op == "update") allowed << "value";
        if (op == "override" || op == "reset" || op == "unlink") allowed << "room" << "nodeId";
    }
    for (auto k : args.keys())
        if (!allowed.contains(k)) return "Unexpected field " + k + " for " + op + ".";

    Store store(root);
    QMap<QString, TileLevel> levels;
    Arr listing, presets, changes;
    for (const auto &room : projectScenes(manifest)) {
        const auto path = root.filePath(room);
        if (QFileInfo(path).canonicalFilePath() != path || relativeProjectScene(manifest, path) != room)
            return "Invalid project level path.";
        auto data = readBytes(path);
        const auto raw = QJsonDocument::fromJson(data).object();
        if (!raw.contains("tiles")) continue;
        if (raw["assetProject"] != project || raw["version"] != 11) return "Upgrade " + room + " first.";
        old[room] = data;
        review += room.toUtf8() + digest(data).toLatin1();
        if (auto issue = store.decodeScene(data); !issue.isEmpty()) return room + " · " + issue;
        const auto fields = QJsonDocument::fromJson(data).object();
        auto &level = levels[room];
        level.raw = raw;
        if (!TileGame::read(fields["tiles"].toObject(), level.game)) return "Cannot load " + room;
        level.graph = logic::sceneGraph(fields["nodeLayout"].toArray(), level.game.rules, GameKind::Tiles);
        for (const auto &n : logic::decode(fields["nodeLayout"].toArray()))
            level.savedIds.insert(audioId(n));
        if (op == "inspect") {
            Arr actors;
            for (const auto &a : std::as_const(level.game.actors))
                if (!level.game.uses.contains(a.name)) actors.append(a.json());
            auto nodes = movementList(level.graph);
            for (int j = 0; j < nodes.size(); ++j) {
                auto n = nodes[j].toObject();
                if (!level.savedIds.contains(n.value("nodeId").toString())) n.remove("nodeId");
                nodes[j] = n;
            }
            listing.append(
                Obj{{"room", room}, {"title", level.game.title}, {"actors", actors}, {"nodes", nodes}});
        }
    }
    const auto snapshot = digest(review);
    if (request.contains("snapshot") && request["snapshot"] != snapshot)
        return "The project changed. Reopen this tool to refresh the saved levels.";
    review += QJsonDocument(args).toJson(QJsonDocument::Compact);
    studio_nodes::Preset preset;
    if (op == "inspect" || op == "insert")
        for (const auto &p : studio_nodes::sceneLibrary(GameKind::Tiles, manifest)) {
            if (!p.available || p.clip() || p.object() || p.block >= 0) continue;
            auto nodes = movementList(logic::decode(p.data.toArray()));
            if (nodes.isEmpty()) continue;
            for (int j = 0; j < nodes.size(); ++j) {
                auto n = nodes[j].toObject();
                n.remove("nodeId");
                nodes[j] = n;
            }
            presets.append(Obj{{"key", p.key()}, {"name", p.name}, {"nodes", nodes}});
            if (op == "insert" && p.key() == request["preset"]) {
                preset = p;
                review += QJsonDocument(p.data.toArray()).toJson(QJsonDocument::Compact);
            }
        }
    if (op == "inspect") {
        reply = {{"snapshot", snapshot}, {"levels", listing}, {"groups", groups}, {"presets", presets}};
        return {};
    }
    const auto token = digest(review);
    if (!preview && (!request["confirm"].toBool() || token != request["digest"]))
        return "Preview this exact change again before applying.";
    auto issue = op == "batch" ? actorBatch(request["batch"].toArray(), levels, changes)
                               : movementEdit(request, groups, levels, preset, changes);
    if (!issue.isEmpty()) return issue;
    if (groups != doc["tileRuleLinks"].toObject()) {
        doc["tileRuleLinks"] = groups;
        next[header] = QJsonDocument(doc).toJson();
    }
    for (auto it = levels.begin(); it != levels.end(); ++it) {
        auto &level = it.value();
        if (!level.graphChanged && !level.actorsChanged) continue;
        if (level.graphChanged) issue = logic::compile(level.graph, GameKind::Tiles, level.game.rules);
        if (issue.isEmpty()) issue = level.game.validateComposites();
        if (issue.isEmpty()) issue = level.game.terrainIssue();
        if (!issue.isEmpty()) return it.key() + " · " + issue;
        next[it.key()] = {};
    }
    if (next.isEmpty()) return "No changes to save.";
    reply = {{"digest", token},
             {"preview", preview},
             {"changes", changes},
             {"files", Arr::fromStringList(next.keys())}};
    if (preview) return {};
    for (auto it = levels.begin(); it != levels.end(); ++it) {
        auto &level = it.value();
        if (!next.contains(it.key())) continue;
        auto body = level.raw["tiles"].toObject();
        if (level.graphChanged) {
            auto fields =
                QJsonDocument(Obj{{"rules", level.game.rules}, {"nodeLayout", logic::encode(level.graph)}})
                    .toJson();
            issue = store.encodeScene(fields, project, QFileInfo(it.key()).completeBaseName());
            if (!issue.isEmpty()) return issue;
            const auto encoded = QJsonDocument::fromJson(fields).object();
            body["rules"] = encoded["rules"];
            level.raw["nodeLayout"] = encoded["nodeLayout"];
        }
        if (level.actorsChanged) body["actors"] = level.game.json().value("actors");
        level.raw["tiles"] = body;
        next[it.key()] = QJsonDocument(level.raw).toJson();
        if (next[it.key()].size() > limit) return "Scene exceeds 32 MiB.";
    }
    return saveTileChange(manifest, old, next, reply, change);
}
