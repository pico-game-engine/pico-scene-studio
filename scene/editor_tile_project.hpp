// QUndoStack has no way to veto an undo. Check and publish the file swap
// before moving the cursor, so a failed review leaves the entry available.
class TileProjectEdit final : public QUndoCommand {
  public:
    mutable project_assets::ClipUndo change;
    TileProjectEdit(QString label, project_assets::ClipUndo saved)
        : QUndoCommand(label), change(std::move(saved)) {}
};

QString Editor::tileProjectReady() {
    if (!scene.tiles || project.isEmpty() || recovered || stop->isEnabled() || projectPlayer ||
        isWindowModified() || nodeEditor->pending() || nodeEditor->designerPending() ||
        nodeEditor->flowEditor->pending())
        return "Stop Play and save the tile level and editor drafts first.";
    if (sceneChangedOnDisk()) return "The current level changed on disk. Reopen it before editing.";
    if (auto *tab = pendingRoomTool())
        return "Apply or cancel " + tab->windowTitle() + " before changing levels.";
    return {};
}

QString Editor::refreshTileProject(const project_assets::ClipUndo &change) {
    ++revision;
    if (change.files.contains(relativeProjectScene(project, file))) {
        Scene next;
        auto assets = library;
        const auto issue = readSceneFile(file, assets, next);
        if (!issue.isEmpty() || !next.tiles) return "Saved. Reload the current level. " + issue;
        *scene.tiles = std::move(*next.tiles);
        scene.tiles->saveFile = file;
        scene.nodeLayout = next.nodeLayout;
        savedSceneHash = sceneFileHash(file);
        nodeEditor->reload();
        tileWorkspace->updateRules();
        tileWorkspace->refresh();
    }
    history.setClean();
    return {};
}

QString Editor::stepHistory(bool back) {
    const int index = history.index() - (back ? 1 : 0);
    if (index < 0 || index >= history.count()) return "No history entry available.";
    auto *edit = dynamic_cast<const TileProjectEdit *>(history.command(index));
    if (edit) {
        if (auto issue = tileProjectReady(); !issue.isEmpty()) return issue;
        if (edit->change.manifest != project) return "Project changed.";
        if (auto issue = project_assets::swapTileProject(edit->change); !issue.isEmpty()) return issue;
    }
    if (back)
        history.undo();
    else
        history.redo();
    return edit ? refreshTileProject(edit->change) : QString{};
}

QString Editor::tileProjectCommand(const QJsonObject &request, QJsonObject &reply) {
    const auto op = request["operation"].toString();
    if (op != "inspect") {
        if (request["revision"].toInt(-1) != revision) return "Supply the current editor revision.";
        if (auto issue = tileProjectReady(); !issue.isEmpty()) return issue;
    }
    project_assets::ClipUndo change;
    auto issue = project_assets::tileProject(project, request, reply, change);
    if (!issue.isEmpty() || change.files.isEmpty()) return issue;
    const auto label = op == "batch" ? QString("Batch edit actors") : QString("Shared movement · ") + op;
    history.push(new TileProjectEdit(label, change));
    return refreshTileProject(change);
}

void Editor::showTileProject(bool actors, QString preset, int index) {
    if (index >= 0 && (sceneChangedOnDisk() || isWindowModified() || nodeEditor->pending())) {
        statusBar()->showMessage("Save or reopen this level before sharing a node.", 8000);
        return;
    }
    project_assets::tileProjectDialog(
        this,
        [this, original = project](QJsonObject request, QJsonObject &reply) -> QString {
            if (original != project) return "The project changed. Reopen the tool.";
            request["revision"] = revision;
            return tileProjectCommand(request, reply);
        },
        relativeProjectScene(project, file), actors, preset, index);
}
