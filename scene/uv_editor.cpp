#include "uv_editor.hpp"
#include "asset_controls.hpp"
#include "editor_view.hpp"
#include "ribbon.hpp"
#include "studio_icons.hpp"
#include "canvas_panel.hpp"
#include <QtConcurrent/QtConcurrentRun>
#include <QFileDialog>
#include <QKeyEvent>
#include <QMenu>
#include <QSettings>
#include <QStatusBar>
#include <QToolBar>
#include <QTabBar>
#include <QtMath>

namespace author {
using namespace controls;
using uv::Set;
namespace {
bool sameGeometry(const Mesh &a, const Mesh &b) {
    if (a.size() != b.size()) return false;
    for (int i = 0; i < a.size(); ++i)
        for (int j = 0; j < 3; ++j)
            if (a[i].v[j].p != b[i].v[j].p) return false;
    return true;
}
int nextCorner(int k) {
    return k / 3 * 3 + (k + 1) % 3;
}
double distance(QPointF p, QPointF a, QPointF b) {
    auto ab = b - a;
    double t = qBound(0., QPointF::dotProduct(p - a, ab) / qMax(1e-12, QPointF::dotProduct(ab, ab)), 1.);
    return QLineF(p, a + ab * t).length();
}
} // namespace
UVEditor::UVEditor(Workspace &workspace, QHBoxLayout *page, QVBoxLayout *left, QVBoxLayout *right)
    : QObject(&workspace), w(workspace), canvas(*workspace.canvas) {
    tool =
        combo(page, {"Select", "Seams", "Erase seam", "Box", "Lasso", "Move", "Rotate", "Scale", "Cursor"}, "UV tool");
    component = combo(page, {"Vertex", "Edge", "Face", "Island"}, "UV selection");
    component->setCurrentIndex(3);
    target = combo(page, {"Whole mesh", "Selection"}, "Unwrap, projection and pack scope");
    view = combo(page, {"Split", "UV only", "3D only"}, "UV view");
    for (auto *box : {tool, component, target, view}) {
        int width = 0;
        for (int i = 0; i < box->count(); i++)
            width = qMax(width, box->fontMetrics().horizontalAdvance(box->itemText(i)));
        box->setFixedWidth(width + 36);
    }
    connect(view, &QComboBox::currentIndexChanged, this, [this](int i) {
        pane = i;
        canvas.update();
    });
    w.addToolBarBreak();
    bar = w.addToolBar("UV tools");
    bar->setObjectName("AssetUVBar");
    bar->setMovable(false);
    auto *ribbon = new SceneRibbon(&w, {"UV"}, "uv/");
    ribbon->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    bar->addWidget(ribbon);
    ribbon->problems->hide();
    QList<QPointer<QAction>> commands;
    using studio_icons::Mark;
    SceneRibbon::Group *group = ribbon->group(0, "Unwrap");
    auto add = [&](QString op, QString name, Mark icon, QString hint = {}, bool large = false) {
        auto *action = new QAction(studio_icons::glyph(icon), name, this);
        action->setObjectName("uv." + op);
        action->setToolTip(hint.isEmpty() ? name : name + " · " + hint);
        action->setProperty("commandName", name);
        actions[op] = action;
        group->action(action, name, action->icon(), large);
        commands << action;
        connect(action, &QAction::triggered, this, [this, op] {
            if (w.mode() != UVMode)
                return;
            canvas.setFocus();
            trigger(op);
        });
    };
    add("seams", "Seams", Mark::Road, "Draw cuts in either view. Shift erases. Ctrl connects edges.", true);
    actions["seams"]->setCheckable(true);
    add("unwrap", "Unwrap", Mark::Map, "U · Open along marked seams and pack", true);
    add("autoUnwrap", "Auto Unwrap", Mark::Dice, "Suggest cuts, unfold and pack", true);
    add("pack", "Pack", Mark::Arrange, "Fit islands with pixel margins");
    add("repair","Repair Mesh",Mark::Issues,"Preview whole-mesh repairs · Ctrl+Shift+R");
    add("check", "Check UVs", Mark::Check, "Find and frame problems");
    add("paint", "Paint", Mark::Return, "Open Texture after applying");
    group = ribbon->group(0, "Cuts");
    add("suggestSeams", "Suggest seams", Mark::Road);
    add("inferSeams", "Seams from UVs", Mark::Map, "Replace cuts with existing UV boundaries");
    add("loop", "Edge loop", Mark::Loop);
    add("markSeam", "Mark seam", Mark::Add);
    add("clearSeam", "Clear seam", Mark::Close);
    add("split", "Split", Mark::Group, "Cut around selected faces");
    add("stitch", "Stitch", Mark::Link, "Join corresponding sides of selected edges");
    group = ribbon->group(0, "Select");
    add("all", "Select all", Mark::Expand);
    add("none", "Deselect", Mark::Close);
    add("linked", "Linked", Mark::Link, "L · Expand to islands");
    add("model", "From Model", Mark::Map);
    add("frame", "Frame", Mark::Eye, "F · Frame selection");
    group = ribbon->group(0, "Arrange");
    add("pin", "Pin", Mark::Pin);
    add("unpin", "Unpin", Mark::Close);
    add("relax", "Relax", Mark::Live);
    add("mirrorU", "Mirror U", Mark::AlignX);
    add("mirrorV", "Mirror V", Mark::AlignY);
    add("alignU", "Align U", Mark::AlignX);
    add("alignV", "Align V", Mark::AlignY);
    add("straighten", "Straighten", Mark::SpaceX, "Fit selected vertices to a straight line");
    add("snap", "Snap pixels", Mark::Plot);
    add("transform", "Transform", Mark::Settings, "Use Inspector values");
    add("project", "Project UVs", Mark::Floor);
    group = ribbon->group(0, "Islands");
    add("lock", "Lock", Mark::Lock, "Keep in place during pack and unwrap");
    add("unlock", "Unlock", Mark::Close);
    add("detail", "More detail", Mark::Star, "Increase density on next pack");
    add("normalDensity", "Normal density", Mark::Gauge);
    add("stack", "Stack", Mark::Group, "Share pixels between matching islands");
    add("unstack", "Unstack", Mark::Expand);
    add("copy", "Copy shape", Mark::Paste);
    add("pad", "Pad paint", Mark::Plot);
    add("outline", "Save outline…", Mark::Map);
    ribbon->finish(commands);
    if (!QSettings("PicoGameEngine", "SceneStudio").contains("uv/ribbon/state"))
        ribbon->setMode(SceneRibbon::Compact);
    search = w.commandSearch(ribbon, left, commands, "UV");
    auto pair = [&](QVBoxLayout *panel, QString a, QString b) {
        auto *line = row(panel);
        for (auto op : {a, b}) {
            auto *action = actions[op];
            auto *btn = button(line, action->text(), [action] { action->trigger(); });
            btn->setToolTip(action->toolTip());
        }
    };
    repairNotice=label(left,{});
    repairNotice->setObjectName("UVRepairNotice");
    repairButton=button(left,"Repair Mesh",[this]{actions["repair"]->trigger();});
    repairButton->setToolTip(actions["repair"]->toolTip());
    title(left, "1   Choose cuts");
    method = combo(left, {"Sharp edges", "Fewer cuts"}, "Automatic seams");
    button(left, "Suggest seams", [this] { trigger("suggestSeams"); });
    button(left, "Seams from UVs", [this] { trigger("inferSeams"); });
    pair(left, "markSeam", "clearSeam");
    cutBoundary = check(left, "Cut selection boundary");
    automatic = check(left, "Live unwrap after cuts");
    title(left, "2   Unwrap and pack");
    resolution = combo(left, {"64 × 64", "128 × 64", "128 × 128"}, "UV image size");
    gap = number(left, "Margin (px)", 1, 0, 16, 0);
    button(left, "Auto Unwrap", [this] { trigger("autoUnwrap"); });
    button(left, "Unwrap", [this] { trigger("unwrap"); });
    pair(left, "relax", "pack");
    transfer = check(left, "Transfer paint (lossy)");
    title(left, "3   Inspect");
    overlay = combo(left, {"Texture", "Checker", "Stretch", "Area density", "Problems"}, "UV overlay");
    issues = combo(left, {"All issues", "Overlap", "Collapsed", "Outside", "Flipped", "Subpixel", "Invalid mesh"},
                   "Find faces");
    pair(left, "check", "frame");
    summary = label(left, {});
    left->addStretch();
    title(right, "Selection");
    notice = label(right, {});
    pair(right, "linked", "model");
    pair(right, "pin", "unpin");
    pair(right, "lock", "unlock");
    title(right, "Transform");
    pivot = combo(right, {"Selection center", "Island centers", "Cursor"}, "UV pivot");
    dx = number(right, "U (px)");
    dy = number(right, "V (px)");
    turn = number(right, "Degrees", 0, -360, 360);
    sx = number(right, "Scale U", 1);
    sy = number(right, "Scale V", 1);
    snap = check(right, "Snap to pixels");
    button(right, "Preview transform", [this] { trigger("transform"); });
    title(right, "Projection");
    axis = combo(right, {"Box", "Planar X", "Planar Y", "Planar Z"}, "UV projection");
    button(right, "Preview projection", [this] { trigger("project"); });
    right->addStretch();

    footer = new QWidget;
    auto *line = new QHBoxLayout(footer);
    line->setContentsMargins(0, 0, 4, 0);
    cancel = button(line, "Cancel", [this] { discard(); });
    apply = button(line, "Apply", [this] { commit(); });
    apply->setProperty("studioApply", true);
    apply->setObjectName("UVApply");
    cancel->setObjectName("UVCancel");
    w.statusBar()->addPermanentWidget(footer);
    connect(tool, &QComboBox::currentIndexChanged, this, [this] {
        w.resetNavigation();
        actions["seams"]->setChecked(seams());
        canvas.setFocus();
        w.updateUi();
    });
    connect(component, &QComboBox::currentIndexChanged, this, [this] {
        selectedEdges.clear();
        selectedCorners.clear();
        if (seams())
            tool->setCurrentIndex(0);
        canvas.update();
    });
    connect(overlay, &QComboBox::currentIndexChanged, this, [this] { refresh(); });
    connect(resolution, &QComboBox::activated, this, [this](int i) {
        w.textureSize->setCurrentIndex(i);
        refresh();
    });
    connect(&task, &QFutureWatcher<Result>::finished, this, [this] {
        if (working && task.isFinished())
            finish(task.result());
    });
}
UVEditor::~UVEditor() {
    if (stop)
        stop->store(true);
}
const Document &UVEditor::doc() const {
    if (!stale && live)
        return *live;
    if (!stale && draft)
        return *draft;
    return w.state.doc;
}
QSize UVEditor::size() const {
    if (!doc().texture.isNull())
        return doc().texture.size();
    return w.textureSize->currentData().toSize();
}
bool UVEditor::seams() const {
    return tool->currentIndex() == 1 || tool->currentIndex() == 2;
}
void UVEditor::reset() {
    if (stop)
        stop->store(true);
    working = stale = keyboard = false;
    oldSelection.reset();
    undo.clear();
    redo.clear();
    draft.reset();
    live.reset();
    layout.reset();
    drag.clear();
    last.clear();
    repairSummary.clear();
    stroke.clear();
    hovered.clear();
    selectedCorners.clear();
    selectedEdges.clear();
    baseRevision = cachedRevision = hover = anchor = -1;
    savedPan = {};
    savedZoom = 1;
    cursor = {.5, .5};
}
void UVEditor::invalidate() {
    stale = draft.has_value();
    live.reset();
    drag.clear();
    if (stop)
        stop->store(true);
    working = false;
    hover = anchor = -1;
    hovered.clear();
    selectedCorners.clear();
    selectedEdges.clear();
    cachedRevision = -1;
    last = "Blocked · Asset changed. Cancel the previous UV preview.";
}
void UVEditor::discard() {
    auto prior = oldSelection;
    bool restore = !stale && baseRevision >= 0;
    reset();
    if (restore)
        w.state.uvPick = prior;
    w.updateUi();
    canvas.setFocus();
}
void UVEditor::commit() {
    if (!draft || working || !drag.isEmpty())
        return;
    if (stale || baseRevision != w.revision || (w.hasTarget && w.targetCurrent && !w.targetCurrent())) {
        w.message("Blocked · Original target changed. Cancel and reopen UVs.");
        return;
    }
    const bool repaired = !sameGeometry(draft->mesh, w.state.doc.mesh);
    if (repaired) qInfo().noquote() << "Repair Mesh applied in UV" << w.currentKey << repairSummary;
    auto result = std::move(*draft);
    reset();
    if (uv::equal(result, w.state.doc))
        w.updateUi();
    else
        w.change([&] {
            if (repaired) {
                w.state.pick={Triangles,{}};
                w.state.isolation.clear();
            }
            w.state.doc = std::move(result);
        });
    canvas.setFocus();
}
void UVEditor::history(bool forward) {
    auto &source = forward ? redo : undo;
    if (working || stale || source.isEmpty())
        return;
    (forward ? undo : redo) << doc();
    if (!sameGeometry(source.last().mesh, doc().mesh)) clearComponents();
    draft = source.takeLast();
    cachedRevision = -1;
    last.clear();
    w.updateUi();
}
void UVEditor::clearComponents(){
    w.state.uvPick.reset();
    selectedCorners.clear();
    selectedEdges.clear();
    stroke.clear();
    hovered.clear();
    hover=anchor=-1;
}
void UVEditor::refresh() {
    if (w.mode() != UVMode)
        return;
    cachedRevision = w.revision;
    layout.emplace(doc(), true);
    report = uv::inspect(doc(), size());
    const bool invalid=!report.bad.isEmpty();
    repairButton->setVisible(invalid);
    const bool repaired = draft && !repairSummary.isEmpty() && !sameGeometry(doc().mesh, w.state.doc.mesh);
    repairNotice->setVisible(invalid || repaired);
    if (invalid)
        repairNotice->setText(QString("Unwrap blocked · %1 invalid faces. Review the whole mesh before cutting.").arg(report.bad.size()));
    else if (repaired)
        repairNotice->setText(repairSummary);
    checker = {};
    if (overlay->currentIndex() == 1 || doc().texture.isNull()) {
        checker = QImage(size(), QImage::Format_RGB16);
        for (int y = 0; y < checker.height(); y++)
            for (int x = 0; x < checker.width(); x++)
                checker.setPixelColor(x, y, ((x / 4 + y / 4) % 2) ? QColor("#485459") : QColor("#78888a"));
    }
    summary->setText(invalid ? "Choose Repair Mesh to preview corrections." : doc().mapped ? QString("%1 islands · %2% area\n%3")
                                        .arg(layout->charts.size())
                                        .arg(report.coverage * 100, 0, 'f', 1)
                                        .arg(report.summary())
                                  : "No UVs yet. Use Auto Unwrap or mark cuts in 3D.");
    canvas.update();
}
void UVEditor::sync() {
    visible = w.mode() == UVMode;
    bar->setVisible(visible);
    footer->setVisible(visible);
    if (!visible) {
        drag.clear();
        live.reset();
        stroke.clear();
        keyboard = false;
    }
    if (pending()) {
        for (auto *action : {w.libraryAction, w.projectAction, w.exportAction, w.blenderAction})
            action->setEnabled(false);
        w.save->setEnabled(false);
        if (!visible)
            w.message("UV preview paused. Return to UV to apply or cancel.");
    }
    if (!visible)
        return;
    if(w.state.uvPick)w.state.uvPick->items.removeIf([this](int i){return i<0 || i>=doc().mesh.size();});
    if (cachedRevision >= 0 && cachedRevision != w.revision) {
        hover = anchor = -1;
        hovered.clear();
        selectedCorners.clear();
        selectedEdges.clear();
    }
    if (!layout || cachedRevision != w.revision || resolution->currentIndex() != w.textureSize->currentIndex()) {
        resolution->setCurrentIndex(w.textureSize->currentIndex());
        resolution->setEnabled(doc().texture.isNull());
        selectedCorners.removeIf([this](int k) { return k >= 3 * doc().mesh.size(); });
        selectedEdges.removeIf([this](int k) { return k >= 3 * doc().mesh.size(); });
        refresh();
    }
    if (pending()) {
        w.undo->setEnabled(!working && !stale && !undo.isEmpty());
        w.redo->setEnabled(!working && !stale && !redo.isEmpty());
    }
    cancel->setEnabled(pending() || stale);
    apply->setEnabled(draft && !working && !stale && drag.isEmpty());
    if (draft && doc().mesh.size() != w.state.doc.mesh.size())
        w.stats->setText(QString("Preview · %1 → %2 triangles · %3 selected")
                         .arg(w.state.doc.mesh.size()).arg(doc().mesh.size()).arg(w.currentPick().items.size()));
    notice->setText(QString("%1 faces · %2 seams · %3 pins")
                        .arg(w.currentPick().items.size())
                        .arg(doc().marks.seams.size() / 2)
                        .arg(doc().marks.pins.size()));
    QString hint = seams() ? "Drag edges to mark · Shift erases · Ctrl joins · Alt follows a loop"
                           : "Select in either view · Shift adds · G move · R rotate · S scale · U unwrap";
    if (!doc().mapped && !seams())
        hint = "Start with Auto Unwrap or draw Seams on the model, then press U.";
    if (!report.bad.isEmpty())hint="Invalid mesh · Choose Repair Mesh to preview corrections.";
    if (!last.isEmpty())
        hint = last;
    if (last == "UV preview · Apply or Cancel")
        hint = "UV preview · " + report.summary() + " · Apply or Cancel";
    if (draft && !doc().texture.isNull() && !stale && !last.startsWith("Blocked") && !last.startsWith("Repair"))
        hint = transfer->isChecked()
                   ? "Preview · Transferring paint can lose pixels. Inspect before Apply."
                   : "Preview · Remapping changes where existing paint appears. Inspect before Apply.";
    w.message(working ? "Computing UVs… Cancel to stop." : hint);
}
void UVEditor::finish(Result result) {
    working = false;
    if (!result.error.isEmpty()) {
        last = "Blocked · " + result.error;
        if(!result.error.startsWith("No mesh repairs"))
            qWarning().noquote()<<"UV edit blocked"<<w.currentKey<<lastOperation<<doc().mesh.size()
                                <<"triangles ·"<<report.bad.size()<<"invalid faces ·"<<result.error;
    }
    else if (!uv::equal(result.doc, doc())) {
        undo << doc();
        if (undo.size() > 32)
            undo.removeFirst();
        redo.clear();
        draft = std::move(result.doc);
        cachedRevision = -1;
        last = "UV preview · Apply or Cancel";
    } else
        last = "UVs unchanged";
    w.updateUi();
    if (visible)
        canvas.setFocus();
}
void UVEditor::run(QJsonObject request) {
    if (working || stale || task.isRunning()) {
        w.message("Finish or cancel the current preview first.");
        return;
    }
    if (!draft) {
        baseRevision = w.revision;
        oldSelection = w.state.uvPick;
    }
    lastOperation=request["op"].toString();
    request["transfer"] = transfer->isChecked();
    const QString op = request["op"].toString();
    const bool solve = op == "unwrap" || op == "autoUnwrap" || op == "pack" || op == "relax" || op == "unstack";
    auto execute = [d = doc(), request, dimensions = size(),
                    flag = stop = std::make_shared<std::atomic_bool>(false)]() mutable {
        try {
            uv::execute(d, request, dimensions, flag.get());
            return Result{std::move(d), {}};
        } catch (const QString &error) {
            return Result{{}, error};
        }
    };
    if (solve) {
        working = true;
        task.setFuture(QtConcurrent::run(std::move(execute)));
        w.updateUi();
    } else {
        finish(execute());
        if (automatic->isChecked() && (op == "markSeam" || op == "clearSeam") && !last.startsWith("Blocked"))
            trigger("unwrap");
    }
}

void UVEditor::trigger(QString op) {
    if (working || !layout || !drag.isEmpty() || stale)
        return;
    if(op=="repair"){
        if(w.shape || !w.state.isolation.isEmpty()){
            w.message("Return to Model to finish the preview or show all faces first.");
            return;
        }
        auto next=doc();
        lastOperation="Repair Mesh";
        try {
            auto result=repairMesh(next);
            if(!draft){baseRevision=w.revision;oldSelection=w.state.uvPick;}
            clearComponents();
            repairSummary = "Repair preview · " + result.summary();
            finish({std::move(next),{}});
            last = repairSummary;
            w.message(last);
        } catch(const QString &error){finish({{},error});}
        return;
    }
    auto faces = w.currentPick().items;
    if (op == "seams") {
        tool->setCurrentIndex(seams() ? 0 : 1);
        return;
    }
    if (op == "paint") {
        if (pending()) {
            w.message("Apply or cancel the UV preview before painting.");
            return;
        }
        w.tabs->setCurrentIndex(TextureMode);
        return;
    }
    if (op == "frame") {
        frame();
        return;
    }
    if (op == "model") {
        if (!sameGeometry(doc().mesh, w.state.doc.mesh)) {
            w.message("Apply the repair before copying the Model selection.");
            return;
        }
        selectFaces(w.state.pick.faces(doc().mesh));
        return;
    }
    if (op == "none") {
        selectFaces({});
        return;
    }
    if (op == "all") {
        for (int i = 0; i < doc().mesh.size(); i++)
            faces << i;
        selectFaces(faces);
        return;
    }
    if (op == "linked") {
        if (hover >= 0)
            faces << hover / 3;
        selectFaces(layout->connected(faces));
        return;
    }
    if (op == "loop") {
        int edge = hover >= 0 ? hover : anchor;
        if (edge < 0) {
            w.message("Pick an edge first.");
            return;
        }
        run({{"op", "markSeam"}, {"edges", uv::ids(layout->path(doc().mesh, edge, edge, true))}});
        return;
    }
    if (op == "check") {
        const Set sets[] = {report.problems(), report.overlap, report.collapsed, report.outside,
                            report.flipped,    report.tiny,    report.bad};
        selectFaces(sets[issues->currentIndex()]);
        overlay->setCurrentIndex(4);
        frame();
        w.message(!report.bad.isEmpty() ? "Invalid mesh · Choose Repair Mesh to preview corrections."
                  : doc().mapped ? report.summary() : "Unwrap or project the mesh first.");
        return;
    }
    if (op == "outline") {
        if (!doc().mapped) {
            w.message("Unwrap first.");
            return;
        }
        const auto image = uv::outline(doc(), size());
        auto file = QFileDialog::getSaveFileName(&w, "Save UV outline", "outline.png", "PNG (*.png)");
        if (!file.isEmpty() && !image.save(file, "PNG"))
            w.message("Could not save outline.");
        return;
    }
    QJsonObject args{{"op", op},
                     {"margin", int(gap->value())},
                     {"sharp", !method->currentIndex()},
                     {"cutBoundary", cutBoundary->isChecked()},
                     {"axis", axis->currentIndex() - 1}};
    const bool scoped = op == "project" || op == "suggestSeams" || op == "unwrap" || op == "autoUnwrap" || op == "pack";
    if (op == "pad" || (scoped && target->currentIndex() == 0))
        args["whole"] = true;
    else if (op == "clearSeam" || op == "markSeam" || op == "stitch")
        args["edges"] = uv::ids(selectedEdges);
    else if (!scoped && !selectedCorners.isEmpty())
        args["corners"] = uv::ids(selectedCorners);
    else
        args["faces"] = uv::ids(faces);
    if (op == "transform" || op.startsWith("mirror")) {
        args["op"] = "transform";
        args["snap"] = snap->isChecked();
        args["pivot"] = pivot->currentIndex() == 2 ? "cursor" : pivot->currentIndex() == 1 ? "island" : "center";
        args["u"] = cursor.x();
        args["v"] = cursor.y();
        if (op == "transform") {
            args["dx"] = dx->value();
            args["dy"] = dy->value();
            args["degrees"] = turn->value();
            args["sx"] = sx->value();
            args["sy"] = sy->value();
        } else
            args[op == "mirrorU" ? "sx" : "sy"] = -1;
    }
    run(args);
}
void UVEditor::selectFaces(Set faces) {
    selectedCorners.clear();
    selectedEdges.clear();
    w.state.uvPick = Pick{Triangles, faces};
    w.updateUi();
}
void UVEditor::pick(int key, bool toggle) {
    if (key < 0) {
        if (!toggle)
            selectFaces({});
        return;
    }
    if (component->currentIndex() >= 2) {
        Set add{key / 3};
        if (component->currentIndex() == 3)
            add = layout->connected(add);
        auto faces = w.currentPick().items;
        if (!toggle)
            selectFaces(add);
        else
            selectFaces(faces.contains(key / 3) ? faces - add : faces | add);
        return;
    }
    if (!toggle) {
        selectedCorners.clear();
        selectedEdges.clear();
    }
    Set verts;
    if (component->currentIndex() == 1) {
        anchor = key;
        if (selectedEdges.contains(key))
            selectedEdges.remove(key);
        else
            selectedEdges << key;
        for (int edge : selectedEdges)
            verts << layout->vertex[edge] << layout->vertex[nextCorner(edge)];
    } else {
        for (int i : selectedCorners)
            verts << layout->vertex[i];
        int v = layout->vertex[key];
        if (verts.contains(v))
            verts.remove(v);
        else
            verts << v;
    }
    Set faces;
    selectedCorners.clear();
    for (int i = 0; i < layout->vertex.size(); i++)
        if (verts.contains(layout->vertex[i])) {
            selectedCorners << i;
            faces << i / 3;
        }
    w.state.uvPick = Pick{Triangles, faces};
    w.updateUi();
}
QPointF UVEditor::mapPoint(UV p) const {
    return image.topLeft() + QPointF(p.x() * image.width(), p.y() * image.height());
}
void UVEditor::frame() {
    if (!doc().mapped || canvas.imageArea.isEmpty())
        return;
    auto faces = w.currentPick().items;
    QPolygonF points;
    for (int f : faces)
        for (auto &v : doc().mesh[f].v)
            points << mapPoint(v.uv);
    auto bounds = points.boundingRect();
    if (points.isEmpty()) {
        canvas.zoom = 1;
        canvas.pan = {};
    } else {
        double old = canvas.zoom;
        canvas.zoom = qBound(.25,
                             old * .82 *
                                 qMin(canvas.imageArea.width() / qMax(1., bounds.width()),
                                      canvas.imageArea.height() / qMax(1., bounds.height())),
                             32.);
        canvas.pan = (image.center() - bounds.center()) * (canvas.zoom / old);
    }
    canvas.update();
}
void UVEditor::draw(QPainter &p, QRect area) {
    if (!layout)
        return;
    const auto dimensions = size();
    double scale = canvas.zoom * qMax(.1, qMin((area.width() - 32.) / dimensions.width(),
                                               (area.height() - 48.) / dimensions.height()));
    image = {QPointF(), QSizeF(dimensions) * scale};
    image.moveCenter(area.center() + canvas.pan);
    canvas.imageArea = area;
    canvas.pixels = image;
    p.fillRect(divider, QColor("#59747a"));
    p.save();
    p.setClipRect(area);
    p.fillRect(area, QColor("#20292f"));
    const auto &d = doc();
    if (!d.mapped) {
        p.setPen(QColor("#c1dad8"));
        p.drawText(area.adjusted(14, 12, -14, -12), Qt::AlignCenter | Qt::TextWordWrap,
                   d.mesh.isEmpty() ? "Create a mesh in Model first."
                   : !report.bad.isEmpty() ? "Unwrap blocked\n\nChoose Repair Mesh to review the changes."
                                    : "No UV map yet\n\nChoose Auto Unwrap or mark seams on the model and press U.");
        p.restore();
        return;
    }
    p.drawImage(image, checker.isNull() ? d.texture : checker);
    if (w.grid->isChecked() && scale >= 6) {
        p.setPen(QColor(0, 0, 0, 60));
        for (int i = 0; i <= dimensions.width(); i++)
            p.drawLine(image.topLeft() + QPointF(scale * i, 0), image.bottomLeft() + QPointF(scale * i, 0));
        for (int i = 0; i <= dimensions.height(); i++)
            p.drawLine(image.topLeft() + QPointF(0, scale * i), image.topRight() + QPointF(0, scale * i));
    }
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(QColor("#97aaa9"));
    p.drawRect(image);
    const auto &selection = w.currentPick().items;
    auto problems = report.problems();
    QPolygonF selected;
    for (int f = 0; f < d.mesh.size(); ++f) {
        const auto &t = d.mesh[f];
        QPolygonF poly;
        for (auto &v : t.v)
            poly << mapPoint(v.uv);
        const bool chosen = selection.contains(f);
        QColor tint = QColor::fromHsv((layout->island[f] * 71 + 181) % 360, 170, 235, 65);
        if (overlay->currentIndex() == 2)
            tint = QColor::fromHsv(qBound(0, int(125. / qMax(1., report.stretch.value(f))), 125), 220, 230, 190);
        if (overlay->currentIndex() == 3) {
            auto a = poly[1] - poly[0], b = poly[2] - poly[0];
            double length = V::crossProduct(t.v[1].p - t.v[0].p, t.v[2].p - t.v[0].p).length();
            double density = std::sqrt(qAbs(a.x() * b.y() - a.y() * b.x()) / qMax(1e-12, length)) / scale;
            tint = QColor::fromHsv(qBound(0, int(230. - qMin(230., 4 * density)), 230), 200, 230, 180);
        }
        if (overlay->currentIndex() == 4 && problems.contains(f))
            tint = QColor(245, 72, 48, 180);
        if (chosen)
            tint = QColor(255, 172, 46, 130);
        if (hovered.contains(f))
            tint = QColor(93, 220, 247, 135);
        p.setBrush(tint);
        p.setPen(Qt::NoPen);
        p.drawPolygon(poly);
        for (int j = 0; j < 3; j++) {
            int k = f * 3 + j;
            bool hot = (seams() || component->currentIndex() == 1) && k == hover;
            bool cut = layout->seams.contains(k) || layout->boundary.contains(k);
            bool mark = d.marks.seams.contains(k) || stroke.contains(k);
            auto color = hot                                   ? QColor("#ffffff")
                         : chosen || selectedEdges.contains(k) ? QColor("#ffcb61")
                         : mark                                ? QColor("#ff7770")
                         : cut                                 ? QColor("#77e4e6")
                                                               : QColor(151, 213, 225, 123);
            p.setPen(QPen(color, hot ? 3. : cut || chosen ? 1.7 : 1.));
            p.drawLine(poly[j], poly[(j + 1) % 3]);
            if (chosen && (selectedCorners.isEmpty() || selectedCorners.contains(k)))
                selected << poly[j];
            if (d.marks.pins.contains(k) || component->currentIndex() == 0 || selectedCorners.contains(k)) {
                p.setBrush(d.marks.pins.contains(k)      ? QColor("#ff4b80")
                           : selectedCorners.contains(k) ? QColor("#ffc354")
                                                         : Qt::white);
                p.setPen(QColor("#28323b"));
                p.drawEllipse(poly[j], 3., 3.);
            }
        }
    }
    p.setBrush(Qt::NoBrush);
    if (pivot->currentIndex() == 2) {
        p.setPen(Qt::white);
        p.drawEllipse(mapPoint(UV(cursor)), 6., 6.);
    }
    if (!selected.isEmpty() && tool->currentIndex() >= 5 && tool->currentIndex() <= 7) {
        auto center = pivot->currentIndex() == 2 ? mapPoint(UV(cursor)) : selected.boundingRect().center();
        p.setPen(QPen(Qt::white, 2));
        p.drawEllipse(center, 7., 7.);
        if (tool->currentText() == "Rotate")
            p.drawEllipse(center, 36., 36.);
        else {
            p.setPen(QPen(QColor("#ff8765"), 3));
            p.drawLine(center, center + QPointF(44, 0));
            p.setPen(QPen(QColor("#83eab1"), 3));
            p.drawLine(center, center + QPointF(0, 44));
        }
        if (drag.isEmpty())
            dragCenter = center;
    }
    if (drag == "Box" || drag == "Lasso") {
        p.setPen(QPen(Qt::white, 1, Qt::DashLine));
        if (drag == "Box")
            p.drawRect(QRectF(origin, mouse).normalized());
        else
            p.drawPolyline(polygon);
    }
    p.setPen(QColor("#dce8e7"));
    p.drawText(area.adjusted(9, 4, -6, -4), Qt::AlignLeft | Qt::AlignTop,
               QString("%1 × %2   ·   %3 islands%4")
                   .arg(dimensions.width())
                   .arg(dimensions.height())
                   .arg(layout->charts.size())
                   .arg(pending() ? "   ·   Preview" : ""));
    p.restore();
}
void UVEditor::drawModel(QPainter &p, const EditorCamera &cam, EditorView &r) {
    if (!layout)
        return;
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    if (!hovered.isEmpty())
        r.paintSelection(p, r.image().rect(), hovered, true);
    auto &mesh = doc().mesh;
    if (seams()) {
        p.setPen(QPen(QColor(119, 228, 230, 160), 1.25));
        for (int k = 0; k < layout->opposite.size(); k++) {
            int twin = layout->opposite[k];
            const auto &t = mesh[k / 3];
            if (twin < k || t.mate == twin / 3)
                continue;
            auto a = cam.toView(t.v[k % 3].p), b = cam.toView(t.v[(k + 1) % 3].p);
            if (qMin(a.z(), b.z()) < cam.nearDepth)
                continue;
            auto u = cam.project(a), v = cam.project(b);
            if (w.xray->isChecked() || (a.z() + b.z()) * .5 <= r.depthAt(((u + v) * .5).toPoint()) + canvas.span * .015)
                p.drawLine(u, v);
        }
    }
    auto cuts = doc().marks.seams | stroke | selectedEdges;
    if (hover >= 0 && (seams() || component->currentIndex() == 1))
        cuts << hover;
    for (int k : cuts) {
        if (k < 0 || k >= layout->opposite.size())
            continue;
        int twin = layout->opposite[k];
        const auto &t = mesh[k / 3];
        auto a = cam.toView(t.v[k % 3].p), b = cam.toView(t.v[(k + 1) % 3].p);
        if (qMin(a.z(), b.z()) < cam.nearDepth)
            continue;
        auto u = cam.project(a), v = cam.project(b);
        bool hot = hover == k || (twin >= 0 && twin == hover);
        p.setPen(QPen(hot                         ? QColor("#ffffff")
                      : selectedEdges.contains(k) ? QColor("#ffc556")
                                                  : QColor("#ff635b"),
                      hot ? 3.5 : 2.5));
        if (w.xray->isChecked() || (a.z() + b.z()) * .5 <= r.depthAt(((u + v) * .5).toPoint()) + canvas.span * .015)
            p.drawLine(u, v);
    }
    p.restore();
}
int UVEditor::hit(QPointF pos, QVector<int> *all) const {
    if (!doc().mapped || !layout)
        return -1;
    int result = -1;
    double best = 9;
    const auto &mesh = doc().mesh;
    for (int f = 0; f < mesh.size(); ++f) {
        QPolygonF poly;
        for (auto &v : mesh[f].v)
            poly << mapPoint(v.uv);
        if (seams() || component->currentIndex() < 2) {
            for (int j = 0; j < 3; j++) {
                double dist = seams() || component->currentIndex() == 1 ? distance(pos, poly[j], poly[(j + 1) % 3])
                                                                        : QLineF(pos, poly[j]).length();
                if (dist < best) {
                    result = f * 3 + j;
                    best = dist;
                }
            }
        } else if (poly.containsPoint(pos, Qt::OddEvenFill)) {
            result = f * 3;
            if (all)
                all->append(result);
        }
    }
    return result;
}
void UVEditor::updateHover(int k) {
    if (k >= layout->opposite.size())
        k = -1;
    if (hover == k)
        return;
    hover = k;
    hovered.clear();
    if (k >= 0) {
        hovered << k / 3;
        if (component->currentIndex() == 3 && !seams())
            hovered = layout->connected(hovered);
        if (drag == "seam")
            stroke << k;
    }
    canvas.update();
}
void UVEditor::hoverModel(QPointF local, int face, const EditorCamera &cam, EditorView &r) {
    if (!layout)
        return;
    int k = face < 0 || face >= doc().mesh.size() ? -1 : 3 * face;
    if (seams() || component->currentIndex() < 2) {
        double best = 11;
        k = -1;
        const auto &m = doc().mesh;
        for (int i = 0; i < m.size() * 3; i++) {
            const auto &t = m[i / 3];
            if (seams() && (layout->opposite[i] < 0 || t.mate == layout->opposite[i] / 3))
                continue;
            auto a = cam.toView(t.v[i % 3].p), b = cam.toView(t.v[(i + 1) % 3].p);
            if (qMin(a.z(), b.z()) < cam.nearDepth)
                continue;
            auto u = cam.project(a), v = cam.project(b);
            bool edge = seams() || component->currentIndex() == 1;
            double dist = edge ? distance(local, u, v) : QLineF(local, u).length();
            if (dist >= best)
                continue;
            if (!w.xray->isChecked() && i / 3 != face &&
                (edge ? (a.z() + b.z()) * .5 : a.z()) >
                    r.depthAt((edge ? (u + v) * .5 : u).toPoint()) + canvas.span * .015)
                continue;
            k = i;
            best = dist;
        }
    }
    updateHover(k);
}
void UVEditor::pressModel(QPointF pos, int face, const EditorCamera &cam, QPointF local, EditorView &r,
                          Qt::KeyboardModifiers mods) {
    hoverModel(local, face, cam, r);
    begin(hover, pos, mods, false);
}
void UVEditor::press(QPointF pos, Qt::KeyboardModifiers mods) {
    if (divider.contains(pos.toPoint())) {
        origin = pos;
        drag = "divider";
        return;
    }
    QVector<int> hits;
    int k = hit(pos, &hits);
    if (hits.size() > 1 && !seams() && tool->currentIndex() == 0) {
        QMenu choices(&canvas);
        for (int i : hits)
            choices.addAction(QString("Island %1 · Face %2").arg(layout->island[i / 3] + 1).arg(i / 3 + 1), this,
                              [this, i, mods] { pick(i, mods.testFlag(Qt::ShiftModifier)); });
        choices.exec(canvas.mapToGlobal(pos.toPoint()));
        return;
    }
    begin(k, pos, mods, true);
}
void UVEditor::begin(int k, QPointF pos, Qt::KeyboardModifiers mods, bool inMap) {
    if (keyboard) {
        release(pos);
        return;
    }
    if (working || stale || !layout)
        return;
    additive = mods.testFlag(Qt::ShiftModifier);
    origin = mouse = pos;
    constraint.clear();
    if (seams()) {
        if (k < 0)
            return;
        drag = "seam";
        erase = additive || tool->currentIndex() == 2;
        stroke = {k};
        if (mods.testFlag(Qt::AltModifier))
            stroke = layout->path(doc().mesh, k, k, true);
        else if (mods.testFlag(Qt::ControlModifier) && anchor >= 0)
            stroke = layout->path(doc().mesh, anchor, k);
        anchor = k;
        canvas.update();
        return;
    }
    if (!inMap || !tool->currentIndex()) {
        pick(k, additive);
        return;
    }
    if (tool->currentText() == "Cursor") {
        cursor = {(pos.x() - image.left()) / image.width(), (pos.y() - image.top()) / image.height()};
        pivot->setCurrentIndex(2);
        canvas.update();
        return;
    }
    if (tool->currentIndex() >= 5) {
        if (w.currentPick().items.isEmpty()) {
            pick(k, false);
            return;
        }
        auto offset = pos - dragCenter;
        if (tool->currentText() != "Rotate") {
            if (distance(offset, {10, 0}, {44, 0}) < 6)
                constraint = "U";
            if (distance(offset, {0, 10}, {0, 44}) < 6)
                constraint = "V";
        }
    }
    polygon = {pos};
    drag = tool->currentText();
}
QJsonObject UVEditor::transform(QPointF p) const {
    QJsonObject args{{"op", "transform"},
                     {"snap", snap->isChecked()},
                     {"pivot", pivot->currentIndex() == 2   ? "cursor"
                               : pivot->currentIndex() == 1 ? "island"
                                                            : "center"},
                     {"u", cursor.x()},
                     {"v", cursor.y()}};
    if (selectedCorners.isEmpty())
        args["faces"] = uv::ids(w.currentPick().items);
    else
        args["corners"] = uv::ids(selectedCorners);
    auto delta = p - origin;
    if (drag == "Move") {
        args["dx"] = constraint == "V" ? 0. : delta.x() * size().width() / image.width();
        args["dy"] = constraint == "U" ? 0. : delta.y() * size().height() / image.height();
    } else if (drag == "Rotate") {
        args["degrees"] = QLineF(dragCenter, origin).angle() - QLineF(dragCenter, p).angle();
    } else {
        double start = QLineF(dragCenter, origin).length();
        double factor = qMax(.001, start > 5 ? QLineF(dragCenter, p).length() / start : 1 + delta.x() / 80);
        if (constraint != "V")
            args["sx"] = factor;
        if (constraint != "U")
            args["sy"] = factor;
    }
    return args;
}
bool UVEditor::move(QPointF pos) {
    mouse = pos;
    if (!layout)
        return true;
    if (drag == "divider") {
        bool vertical = divider.height() > divider.width();
        double length = vertical ? canvas.imageArea.width() : canvas.imageArea.height();
        split = qBound(.18,
                       split * (vertical ? pos.x() - canvas.imageArea.left() : pos.y() - canvas.imageArea.top()) /
                           qMax(1., length),
                       .82);
        canvas.update();
        return true;
    }
    if (drag == "Lasso" || drag == "Box") {
        if (drag == "Lasso" && QLineF(polygon.last(), pos).length() > 2)
            polygon << pos;
        canvas.update();
        return true;
    }
    if (drag.isEmpty() || drag == "seam") {
        if (!canvas.imageArea.contains(pos.toPoint()))
            return false;
        updateHover(hit(pos));
        return true;
    }
    live.reset();
    auto copy = doc();
    try {
        uv::execute(copy, transform(pos), size());
        live = std::move(copy);
    } catch (const QString &error) {
        w.message("Blocked · " + error);
    }
    canvas.update();
    return true;
}
void UVEditor::release(QPointF pos) {
    auto action = drag;
    keyboard = false;
    live.reset();
    if (action == "seam") {
        drag.clear();
        run({{"op", erase ? "clearSeam" : "markSeam"}, {"edges", uv::ids(stroke)}});
        stroke.clear();
    } else if (action == "Box" || action == "Lasso") {
        drag.clear();
        auto inside = [&](QPointF p) {
            return action == "Box" ? QRectF(origin, pos).normalized().contains(p)
                                   : polygon.containsPoint(p, Qt::OddEvenFill);
        };
        Set faces = additive ? w.currentPick().items : Set{};
        if (!additive) {
            selectedCorners.clear();
            selectedEdges.clear();
        }
        Set vertices;
        const auto &m = doc().mesh;
        for (int f = 0; f < m.size(); f++) {
            QPointF center;
            for (int j = 0; j < 3; j++) {
                auto a = mapPoint(m[f].v[j].uv), b = mapPoint(m[f].v[(j + 1) % 3].uv);
                center += a;
                int k = f * 3 + j;
                if (component->currentIndex() == 0 && inside(a))
                    vertices << layout->vertex[k];
                if (component->currentIndex() == 1 && inside((a + b) * .5)) {
                    selectedEdges << k;
                    vertices << layout->vertex[k] << layout->vertex[nextCorner(k)];
                }
            }
            if (component->currentIndex() >= 2 && inside(center / 3))
                faces << f;
        }
        for (int i = 0; i < m.size() * 3; i++)
            if (vertices.contains(layout->vertex[i])) {
                faces << i / 3;
                selectedCorners << i;
            }
        if (component->currentIndex() == 3)
            faces = layout->connected(faces);
        w.state.uvPick = Pick{Triangles, faces};
        w.updateUi();
    } else if (action == "divider")
        drag.clear();
    else if (!action.isEmpty()) {
        auto request = transform(pos);
        drag.clear();
        if (QLineF(origin, pos).length() > 1)
            run(request);
    }
    canvas.update();
}
void UVEditor::menu(QPoint at) {
    QMenu menu(&canvas);
    for (auto key : {"seams", "markSeam", "clearSeam", "loop", "unwrap", "autoUnwrap", "pack", "linked", "pin", "unpin",
                     "split", "stitch", "check"})
        menu.addAction(actions[key]);
    menu.exec(canvas.mapToGlobal(at));
}
bool UVEditor::key(QKeyEvent *e) {
    const int key = e->key();
    if (key == Qt::Key_Escape) {
        if (!drag.isEmpty()) {
            drag.clear();
            stroke.clear();
            live.reset();
            keyboard = false;
            w.updateUi();
        } else if (pending() || stale)
            discard();
        else
            return false;
        return true;
    }
    if (key == Qt::Key_Menu || (key == Qt::Key_F10 && e->modifiers() == Qt::ShiftModifier)) {
        menu(canvas.rect().center());
        return true;
    }
    if(QKeySequence(e->keyCombination())==QKeySequence("Ctrl+Shift+R")) {
        if(!e->isAutoRepeat())trigger("repair");
        return true;
    }
    if (QKeySequence(e->keyCombination()) == QKeySequence("Ctrl+Shift+P")) {
        search();
        return true;
    }
    if (e->modifiers() & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier))
        return false;
    if (key == Qt::Key_Return || key == Qt::Key_Enter) {
        if (keyboard)
            release(mouse);
        else
            commit();
        return true;
    }
    if (!drag.isEmpty()) {
        if (key == Qt::Key_X || key == Qt::Key_Y) {
            constraint = key == Qt::Key_X ? "U" : "V";
            if (keyboard)
                move(mouse);
        }
        return true;
    }
    if (key >= Qt::Key_1 && key <= Qt::Key_4) {
        component->setCurrentIndex(key - Qt::Key_1);
        tool->setCurrentIndex(0);
        return true;
    }
    switch (key) {
    case Qt::Key_A:
        trigger(e->modifiers().testFlag(Qt::ShiftModifier) ? "none" : "all");
        break;
    case Qt::Key_B:
        tool->setCurrentText("Box");
        break;
    case Qt::Key_L:
        trigger("linked");
        break;
    case Qt::Key_F:
        frame();
        break;
    case Qt::Key_U:
        trigger("unwrap");
        break;
    case Qt::Key_P:
        trigger(e->modifiers().testFlag(Qt::ShiftModifier) ? "unpin" : "pin");
        break;
    case Qt::Key_G:
    case Qt::Key_R:
    case Qt::Key_S: {
        if (working || stale || !doc().mapped || w.currentPick().items.isEmpty() || canvas.imageArea.isEmpty())
            return true;
        tool->setCurrentText(key == Qt::Key_G ? "Move" : key == Qt::Key_R ? "Rotate" : "Scale");
        canvas.repaint();
        origin = mouse;
        drag = tool->currentText();
        keyboard = true;
        constraint.clear();
        break;
    }
    default:
        return false;
    }
    return true;
}
} // namespace author
