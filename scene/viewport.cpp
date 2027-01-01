#include "cutscene.hpp"
#include "asset_document.hpp"
#include "gameplay.hpp"
#include "play_collision.hpp"
#include "viewport.hpp"
#include "canvas_feedback.hpp"
#include "navigation.hpp"
#include "input_map.hpp"
#include "expression.hpp"
#include "pickup_sound.hpp"
#include <QApplication>
#include <QRandomGenerator>
#include <QJsonDocument>
#include <QContextMenuEvent>
#include <QVector3D>
#include <QWheelEvent>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QtMath>
#include <algorithm>
#include <limits>

LayoutView::LayoutView(const Scene &s, const Library &lib) : scene(s), library(lib) {
    setFocusPolicy(Qt::StrongFocus);
    setMinimumSize(250, 250);
    setCursor(Qt::OpenHandCursor);
}
QTransform LayoutView::grid() const {
    QTransform t;
    t.translate(width() / 2., height() / 2.);
    const double unit = std::min(width(), height()) / (2. * worldRadius + 2);
    t.scale(unit * zoom, unit * zoom);
    return t.translate(-center.x(), -center.y());
}
static QPainterPath localFootprint(const Asset &asset, const pico_studio::v4::Tilt &tilt) {
    QPainterPath path;
    if (!asset.billboard.isEmpty()) {
        const double radius = asset.worldHeight / 2;
        path.addEllipse(QPointF(), radius, radius);
        return path;
    }
    path.setFillRule(Qt::WindingFill);
    for (const auto &f : asset.faces) {
        QPolygonF tri;
        for (int k : {0, 3, 6}) {
            const Vector point = tilt.vertex(f.v + k);
            tri << QPointF(point.x, point.z);
        }
        // Give every projected triangle the same winding for the union.
        const auto a = tri[1] - tri[0], b = tri[2] - tri[0];
        if (a.x() * b.y() - a.y() * b.x() < 0)
            std::swap(tri[1], tri[2]);
        path.addPolygon(tri);
        path.closeSubpath();
    }
    return path.simplified();
}
QPainterPath LayoutView::footprint(const Object &obj) const {
    QTransform placement;
    placement.translate(obj.position.x(), obj.position.y());
    placement.rotate(obj.angle);

    const Asset &asset = library.constFind(obj.asset).value();
    if (obj.terrain) {
        const auto &t=*obj.terrain;
        QPainterPath bounds;
        bounds.addRect(-t.width*.5,-t.depth*.5,t.width,t.depth);
        placement.scale(obj.scale[0],obj.scale[2]);
        return placement.map(bounds);
    }
    OutlineKey key{obj.asset, obj.rotationX, obj.rotationZ, obj.scale};
    // Upright instances share one outline even when their lot dimensions differ.
    // Tilted meshes must be scaled in 3D before projection onto the map.
    if (!asset.billboard.isEmpty() || (key.pitch == 0 && key.roll == 0)) {
        placement.scale(obj.scale[0], obj.scale[2]);
        key = {obj.asset, 0, 0, {1, 1, 1}};
    }

    auto *outline = outlines.object(key);
    if (!outline) {
        const Vector scale(key.scale[0], key.scale[1], key.scale[2]);
        outline = new QPainterPath(localFootprint(asset, {float(key.pitch), float(key.roll), scale}));
        outlines.insert(key, outline);
    }
    return placement.map(*outline);
}
static void marker(QPainter &p, QPointF pos, double angle, QColor color) {
    p.save();
    p.translate(pos);
    p.rotate(angle);
    p.setBrush(color);
    p.setPen(Qt::NoPen);
    p.drawPolygon(QPolygonF{{10, 0}, {-6, -6}, {-3, 0}, {-6, 6}});
    p.restore();
}
GizmoFrame LayoutView::gizmoFrame() const {
    const auto t = grid();
    if (selected==-1) {
        GizmoFrame frame{t.map(scene.spawn), {1,0}, {}, {0,1}, 1./t.m11()};
        frame.yawOnly=true;
        frame.startHeading=scene.heading;
        return frame;
    }
    const Object &obj = scene.objects[selected];
    GizmoFrame frame{t.map(obj.position), {1, 0}, {}, {0, 1}, 1. / t.m11()};
    frame.scaleOrientation = obj.orientation();
    frame.yawOnly = obj.terrain || !library.constFind(obj.asset)->billboard.isEmpty();
    return frame;
}
const EditorView &LayoutView::renderSurface(const QTransform &transform) const {
    const QColor ink = palette().text().color();
    if (!surface.dirty && surface.transform == transform && surface.renderer.image().size() == size() &&
        surface.selection == selectedObjects && surface.ink == ink)
        return surface.renderer;

    // Looking straight down, world X goes right and Z goes down, exactly as in grid().
    const EditorCamera camera{{float(center.x()), 0, float(center.y())}, {1,0,0}, {0,0,-1}, {0,-1,0},
                              size(), float(height()/transform.m11()), true, std::numeric_limits<float>::lowest()};
    surface.renderer.beginLayout(camera, shading.value_or(ViewportShading::Textured));
    const QRectF visible = transform.inverted().mapRect(rect());
    for (int i = 0; i < scene.objects.size(); ++i) {
        const auto &object = scene.objects[i];
        if (object.editor->hidden || (!shading && !object.terrain)) continue;
        const auto &asset = library.constFind(object.asset).value();
        if (!asset.billboard.isEmpty()) continue;
        // Edge-on surfaces can have an empty footprint but still contribute wire edges.
        const QRectF bounds = footprint(object).controlPointRect();
        if (bounds.isEmpty() || visible.intersects(bounds))
            surface.renderer.layoutMesh(i, object, asset, selectedObjects.contains(i));
    }
    surface.renderer.finishWireframe(ink);
    surface.selection = selectedObjects;
    surface.transform = transform;
    surface.ink = ink;
    surface.dirty = false;
    return surface.renderer;
}

void LayoutView::paintEvent(QPaintEvent *) {
    QPainter p(this);
    p.fillRect(rect(), palette().base());
    p.setRenderHint(QPainter::Antialiasing);
    const auto t = grid();
    const QRectF visible = t.inverted().mapRect(rect());
    const int step = t.m11() >= 5 ? 1 : (t.m11() >= 1 ? 7 : roadSpacing);
    auto gridLines = [&](int spacing, QColor color) {
        p.setPen(color);
        for (int i = -worldRadius; i <= worldRadius; i += spacing) {
            if (i >= visible.left() && i <= visible.right())
                p.drawLine(t.map(QPointF(i, -worldRadius)), t.map(QPointF(i, worldRadius)));
            if (i >= visible.top() && i <= visible.bottom())
                p.drawLine(t.map(QPointF(-worldRadius, i)), t.map(QPointF(worldRadius, i)));
        }
    };
    if (!shading && scene.hasTerrain()) p.drawImage(QPoint(),renderSurface(t).image());
    if (gridVisible) {
        gridLines(step, palette().button().color());
        gridLines(roadSpacing, palette().mid().color());
    }
    if (shading) p.drawImage(QPoint(), renderSurface(t).image());
    for (int i = 0; i < scene.objects.size(); ++i) {
        const auto &obj = scene.objects[i];
        if (obj.editor->hidden) continue;
        const bool active = selectedObjects.contains(i);
        p.setPen(QPen(active ? QColor("#ffe29b") : QColor("#91b5ac"), active ? 2 : 1));
        p.setBrush(active ? QColor("#917850") : QColor("#537c73"));
        const Asset &asset = library.constFind(obj.asset).value();
        if (!shading || !asset.billboard.isEmpty()) {
            if (obj.terrain || shading == ViewportShading::Wireframe) p.setBrush(Qt::NoBrush);
            p.drawPath(t.map(footprint(obj)));
        }
        p.drawEllipse(t.map(obj.position), 2, 2);
        if (obj.placement && obj.placement->kind == pico_studio::GridKind::Road) {
            QPolygonF centerline;
            for (int step = 0; step <= 20; ++step) {
                pico_studio::RoadSample sample;
                pico_studio::sampleRoad(*obj.placement, step / 20.f, 0, sample);
                centerline << t.map(QPointF(sample.x, sample.z));
            }
            p.setPen(QPen(active ? QColor("#ffe29b") : QColor("#bdccba"), 1, Qt::DashLine));
            p.drawPolyline(centerline);
        }
        if (active && !asset.billboard.isEmpty()) {
            const double yaw = qDegreesToRadians(obj.angle + asset.viewZeroDegrees);
            const QPointF origin = t.map(obj.position);
            p.drawLine(origin, origin + QPointF(std::cos(yaw), std::sin(yaw)) * 16);
        }
    }
    // Draw selected footprints last so later props cannot cover their edges.
    for(int i:selectedObjects)if(i>=0 && i<scene.objects.size()) {
        const auto &obj=scene.objects.at(i);
        if(obj.editor->hidden)continue;
        const auto box=t.map(footprint(obj)).boundingRect().united(QRectF(t.map(obj.position)-QPointF(5,5),QSizeF(10,10)));
        canvas_feedback::border(p,box.adjusted(-2,-2,2,2));
    }
    if(inspectorBox && selected>=0 && selected<scene.objects.size()) {
        const auto &b=*inspectorBox;
        const auto origin=scene.objects.at(selected).position-QPointF(b.width/2,b.depth/2);
        p.setPen(QPen(palette().highlight().color(),2,Qt::DashLine));
        auto fill=palette().highlight().color();fill.setAlpha(40);
        p.setBrush(fill);
        p.drawRect(t.mapRect(QRectF(origin,QSizeF(b.width,b.depth))));
    }
    const auto spawn = t.map(scene.spawn);
    if (selected == -1) {
        if (showHandles() && gizmo.currentTool()==TransformTool::Rotate)
            gizmo.paint(p,gizmoFrame());
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(QColor("#ffe29b"), 2));
        p.drawEllipse(spawn, 12, 12);
    }
    marker(p, spawn, scene.heading, QColor("#f5c879"));
    if (QLineF(eye, scene.spawn).length() > 0.01 || std::abs(heading - scene.heading) > 0.01)
        marker(p, t.map(eye), heading, QColor("#84e4cf"));
    if (showHandles() && selected >= 0 && selected < scene.objects.size() && !scene.objects[selected].placement)
        gizmo.paint(p, gizmoFrame());
    if (terrainCursor) {
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(QColor("#ffda72"),2));
        double r=terrainCursor->radius*t.m11();
        p.drawEllipse(t.map(terrainCursor->center),r,r);
    }
    if(blocker>=0 && blocker<scene.objects.size()) {
        p.save();p.setPen(QPen(QColor("#ff7868"),3));p.setBrush(QColor(245,80,50,80));
        p.drawPath(t.map(footprint(scene.objects[blocker])));p.restore();
    }
    drawSelectionRegion(p);
}
void LayoutView::fit() {
    gizmo.release();
    center = {};
    zoom = 1;
    update();
}
void LayoutView::frameContents() {
    QRectF bounds(scene.spawn - QPointF(1,1), QSizeF(2,2));
    for (const Object &object : scene.objects)
        if (!object.editor->hidden) bounds |= footprint(object).boundingRect();
    frameBounds(bounds, 32.);
}
void LayoutView::frameSelection() {
    frameItems(selected == -1 ? QSet<int>{-1} : selectedObjects);
}
void LayoutView::frameItems(const QSet<int> &items) {
    if (items.isEmpty()) return;
    if (items.contains(-1)) {
        frameBounds(QRectF(scene.spawn, QSizeF(0, 0)), 8.);
        return;
    }
    QRectF bounds;
    for (int index : items) {
        const auto &obj = scene.objects[index];
        const QRectF marker(obj.position - QPointF(.1, .1), QSizeF(.2, .2));
        bounds |= marker.united(footprint(obj).boundingRect());
    }
    frameBounds(bounds, 8.);
}
void LayoutView::frameBounds(const QRectF &bounds, double minimumSpan) {
    gizmo.release();
    center = bounds.center();
    const double span = std::max({minimumSpan, bounds.width()*1.1, bounds.height()*1.1});
    zoom = std::clamp((2.*worldRadius+2)/span, 0.25, 384.);
    update();
}
void LayoutView::wheelEvent(QWheelEvent *e) {
    if (gizmo.active() || drag || panButton != Qt::NoButton)
        return;
    zoomAt(view_nav::magnification(*e), e->position());
    e->accept();
}
void LayoutView::zoomBy(double factor) {
    zoomAt(factor, QRectF(rect()).center());
}
void LayoutView::zoomAt(double factor, QPointF pixel) {
    const auto anchor = grid().inverted().map(pixel);
    zoom = std::clamp(zoom * factor, 0.25, 384.);
    center += anchor - grid().inverted().map(pixel);
    update();
}
std::optional<QVector3D> LayoutView::placementAt(QPointF pixel) const {
    const auto p = grid().inverted().map(pixel);
    if (std::abs(p.x()) > worldRadius || std::abs(p.y()) > worldRadius) return {};
    return QVector3D(p.x(), scene.ground(p), p.y());
}
void LayoutView::cancelDrag() {
    cancelRegion();
    gizmo.release();
    drag.reset();
    panButton = Qt::NoButton;
    setCursor(Qt::OpenHandCursor);
}
int LayoutView::hitAt(QPointF pixel) const {
    const auto t = grid();
    if (QLineF(pixel, t.map(scene.spawn)).length() <= 12)
        return -1;
    const auto pos = t.inverted().map(pixel);
    // Billboard markers overlay the mesh image. A mesh origin is a fallback
    // for small or edge-on props, never a reason to pick through a visible face.
    int origin = -2;
    for (int i = scene.objects.size() - 1; i >= 0; --i) {
        const auto &obj = scene.objects[i];
        if (!obj.selectable() || (!shading && obj.terrain)) continue;
        const bool near = QLineF(pixel, t.map(obj.position)).length() <= 7;
        if (!shading || !library.constFind(obj.asset)->billboard.isEmpty()) {
            if (near || footprint(obj).contains(pos)) return i;
        } else if (near && origin == -2) origin = i;
    }
    if (shading || scene.hasTerrain()) {
        const int mesh = renderSurface(t).pick({qFloor(pixel.x()), qFloor(pixel.y())});
        if (mesh >= 0) return scene.objects[mesh].selectable() ? mesh : -2;
    }
    return origin;
}
QSet<int> LayoutView::objectsInRegion(const QPainterPath &path) const {
    const auto world = grid().inverted().map(path);
    QSet<int> hits;
    for (int i = 0; i < scene.objects.size(); ++i) {
        const Object &obj = scene.objects[i];
        if (obj.selectable() && (world.contains(obj.position) || world.intersects(footprint(obj))))
            hits.insert(i);
    }
    return hits;
}
void LayoutView::contextMenuEvent(QContextMenuEvent *e) {
    const int hit = e->reason() == QContextMenuEvent::Keyboard ? selected : hitAt(e->pos());
    if (assetMenu)
        assetMenu(hit, e->globalPos());
}
void LayoutView::mousePressEvent(QMouseEvent *e) {
    if (gizmo.active() || drag || panButton != Qt::NoButton ||
        (e->button() != Qt::LeftButton && e->button() != Qt::MiddleButton))
        return;
    if (e->button() == Qt::LeftButton && !e->modifiers().testFlag(Qt::ControlModifier) && selected >= 0 && !scene.objects[selected].placement &&
        gizmo.press(gizmoFrame(), selected, scene.objects[selected], e->position())) {
        setCursor(Qt::ClosedHandCursor);
        return;
    }
    const auto pos = grid().inverted().map(e->position());
    const int hit = hitAt(e->position());
    if (e->button()==Qt::LeftButton && gizmo.currentTool()==TransformTool::Rotate) {
        if (hit==-1) select(-1);
        if (selected==-1 && gizmo.pressStart(gizmoFrame(),e->position())) {
            setCursor(Qt::ClosedHandCursor);
            return;
        }
    }
    if (e->button() == Qt::MiddleButton || hit == -2) {
        panButton = e->button();
        grabOffset = pos;
        setCursor(Qt::ClosedHandCursor);
        return;
    }
    select(hit);
    if (hit >= 0 && scene.objects[hit].placement) return;
    drag = Drag{e->position(), hit < 0 ? scene.spawn : scene.objects[hit].position,
                hit >= 0 && e->modifiers().testFlag(Qt::ControlModifier)};
    setCursor(Qt::ClosedHandCursor);
}
void LayoutView::dragTo(QPointF pixel) {
    if (!drag) return;
    const auto delta = pixel - drag->press;
    if (drag->copy) {
        if (delta.manhattanLength() < QApplication::startDragDistance()) return;
        drag->copy = false;
        if (!duplicate || duplicate() < 0) { cancelDrag(); return; }
    }
    const auto pos = drag->start + delta / grid().m11();
    move({std::clamp(pos.x(), -double(worldRadius), double(worldRadius)),
          std::clamp(pos.y(), -double(worldRadius), double(worldRadius))});
}
void LayoutView::mouseMoveEvent(QMouseEvent *e) {
    if (gizmo.active()) gizmo.move(e->position());
    else if (panButton != Qt::NoButton) {
        center += grabOffset - grid().inverted().map(e->position());
        update();
    } else if (e->buttons().testFlag(Qt::LeftButton)) dragTo(e->position());
}
void LayoutView::mouseReleaseEvent(QMouseEvent *e) {
    if (panButton != Qt::NoButton) {
        if (e->button() != panButton) return;
        center += grabOffset - grid().inverted().map(e->position());
        update();
    } else if (e->button() != Qt::LeftButton) return;
    else if (gizmo.active()) gizmo.move(e->position());
    else dragTo(e->position());
    cancelDrag();
}

Preview::Preview(const Scene &s, const Library &lib, Pane type) : pane(type), library(lib), scene(s) {
    setMinimumSize(160, 128);
    setFocusPolicy(Qt::StrongFocus);
    clock.setInterval(33);
    connect(&clock, &QTimer::timeout, this, [this] { step(); });
}
void Preview::syncFixedPane() {
    if (!isHidden()) {
        rebuild(scene);
        if (needsFrame)
            frameScene();
    } else {
        endDrag();
        game.reset();
        billboardData.clear();
    }
}

const Scene &Preview::visibleScene() const {
    if (isPlaying() && actors) return actors->level;
    return visiting() ? world.rooms.constFind(currentRoom).value() : scene;
}
void Preview::rebuild(const Scene &) {
    if (mode!=Editing && actors && currentRoom==world.entry)
        actors->rebuildObjects(scene,library,isPaused() ? pausedPlayer.eye : camera.eye);
    buildLevel(visibleScene());
}

void Preview::buildLevel(const Scene &s) {
    cancelRegion();
    endDrag();
    if (pane != Pane::Free && isHidden())
        return;
    game = std::make_unique<Game>("Preview", Vector(2*worldRadius, 2*worldRadius), &draw);
    auto *level = new EditorView("Scene", Vector(2 * worldRadius, 2 * worldRadius), game.get());
    game->level_add(level);
    level->setClearAllowed(false);
    billboardData.clear();
    eventObjects.clear();
    previewError.clear();
    for (int i = 0; i < s.objects.size(); ++i) {
        const auto &obj = s.objects[i];
        const auto model=library.constFind(obj.asset);
        if (model==library.cend() || !addSceneObject(*level,obj,model.value())) {
            // Entity slots are scene indices. Never slide later objects into a
            // failed slot or allow playback against an incomplete level.
            previewError=QString("Cannot build preview for object #%1 (%2). Check the asset and available memory.")
                .arg(i+1).arg(obj.asset);
            qWarning().noquote()<<previewError;
            break;
        }
        const auto &asset=model.value();
        if (!obj.event.trigger.isEmpty()) eventObjects.append(i);
        if (!asset.billboard.isEmpty()) billboardData.insert(i, asset.billboard);
        else applyMaterial(*level->getEntity(level->getEntityCount()-1)->sprite_3d, asset);
    }
    game->start();
    if (!previewError.isEmpty()) {
        eventObjects.clear();
        billboardData.clear();
        update();
        return;
    }
    if (isPlaying()) restoreHidden();
    else syncVisibility();
    render();
}
QQuaternion Preview::viewRotation() const {
    // In the engine's level camera space +X is forward and +Z is right.
    return QQuaternion::fromAxisAndAngle(0, 0, 1, -camera.pitch) *
           QQuaternion::fromAxisAndAngle(0, 1, 0, camera.heading);
}
void Preview::syncActors() {
    if(actors->renderDirty.isEmpty())return;
    for(auto id:actors->renderDirty) {
        const int i=actors->indexOf(id);
        if(i>=0)syncObject(i,actors->level.objects.at(i));
    }
    actors->renderDirty.clear();
    editorLevel()->invalidateShadows();
}

void Preview::syncObject(int index, const Object &obj) {
    if (!previewError.isEmpty()) return;
    auto *entity = game->current_level->getEntity(index);
    const Asset &asset = library.constFind(obj.asset).value();
    if (!asset.billboard.isEmpty()) {
        auto *billboard = static_cast<pico_studio::SceneBillboard *>(entity);
        billboard->place(obj.position.x(), obj.position.y(), obj.height, obj.angle, 1, obj.axisScale());
        return;
    }
    const auto faces = obj.terrain ? obj.terrain->faces() : asset.faces;
    const pico_studio::v4::Tilt tilt(obj.rotationX, obj.rotationZ, obj.axisScale());
    for (int i = 0; i < faces.size(); ++i) {
        const auto &face = faces[i];
        const Vector v[] = {tilt.vertex(face.v), tilt.vertex(face.v+3), tilt.vertex(face.v+6)};
        entity->sprite_3d->updateTriangle(i, v[0].x, v[0].y, v[0].z,
            v[1].x, v[1].y, v[1].z, v[2].x, v[2].y, v[2].z, face.color, false);
    }
    pico_studio::v4::setTransform(*entity, obj.position.x(), obj.position.y(), obj.angle, 1,
                                  obj.height);
}
void Preview::syncVisibility() {
    if (!game || isPlaying()) return;
    auto *level = editorLevel();
    level->hiddenObjects.clear();
    for (int i = 0; i < scene.objects.size(); ++i)
        if (scene.objects[i].editor->hidden) level->hiddenObjects.insert(i);
    level->invalidateShadows();
}
// Play compacts scenery and may add temporary instances. Editor selections
// always refer to authored objects, never to the current render slots.
static int mappedIndex(const Scene &from, const Scene &to, int index) {
    if (index<0 || index>=from.objects.size()) return -1;
    return &from==&to ? index : to.objectIndex(from.objects.at(index).id);
}

void Preview::updateObjects(const QSet<int> &indices) {
    if (!game || visiting())
        return;
    if (!previewError.isEmpty()) { rebuild(scene); return; }
    if (mode!=Editing && actors && currentRoom==world.entry &&
        actors->updateObjects(scene,indices,isPaused() ? pausedPlayer.eye : camera.eye) && isPlaying()) {
        buildLevel(actors->level);
        return;
    }
    editorLevel()->invalidateShadows();
    for (int index : indices) {
        const auto &obj=scene.objects.at(index);
        const int slot=mappedIndex(scene,visibleScene(),index);
        if (slot>=0) syncObject(slot,obj);
    }
    render();
}
void Preview::resetNavigation() {
    endDrag();
    keys.clear();
    liftY.reset();
    orbitMouse.reset();
    lookPress.reset();
    looking = false;
    if (pane == Pane::Free) {
        elapsed.start();
        clock.start();
        setFocus();
    }
}
void Preview::resetScene() {
    cutPlayback={};cutOrigins.clear();setView.reset();
    mode = Editing;
    actors.reset();
    world={}; currentRoom.clear();
    switch (pane) {
    case Pane::Top:
        camera = {{}, -90., 0., -90.};
        break;
    case Pane::Left:
        camera = {{}, 0., 0., 0.};
        break;
    case Pane::Front:
        camera = {{}, -90., 0., 0.};
        break;
    case Pane::Free:
        camera = {{}, 40., 0., -30.};
        break;
    }
    needsFrame = true;
    rebuild(scene);
    frameScene();
}
EditorView *Preview::editorLevel() const { return static_cast<EditorView *>(game->current_level); }
EditorCamera Preview::viewCamera() const {
    const bool parallel = !isPlaying() && orthographic;
    const auto inverse = viewRotation().conjugated();
    // A one-unit vertical span at depth one gives a 53 degree perspective field of view.
    return {{float(camera.eye.x()), float(camera.height), float(camera.eye.y())},
            inverse.rotatedVector({0, 0, 1}),
            inverse.rotatedVector({0, 1, 0}),
            inverse.rotatedVector({1, 0, 0}),
            imageRect().size(),
            float(parallel ? orbitDistance : 1.),
            parallel,
            pane == Pane::Free ? .05f : std::numeric_limits<float>::lowest()};
}
QVector3D Preview::orbitPivot() const {
    const auto view = viewCamera();
    return view.eye + view.forward * orbitDistance;
}
void Preview::setEye(QVector3D eye) {
    camera.eye = {eye.x(), eye.z()};
    camera.height = eye.y();
}
void Preview::cameraChanged() {
    render();
    if (changed)
        changed();
}
void Preview::toggleProjection() {
    if (isPlaying() || pane != Pane::Free)
        return;
    endDrag();
    orthographic = !orthographic;
    cameraChanged();
}
void Preview::snapView(int axis, int sign) {
    const auto pivot = orbitPivot();
    orthographic = true;
    // Front is viewed from +Z, right from +X, and top from +Y.
    switch (axis) {
    case 0:
        camera.heading = sign > 0 ? 180 : 0;
        break;
    case 1:
        camera.heading = -90;
        break;
    case 2:
        camera.heading = -90 * sign;
        break;
    }
    camera.pitch = axis == 1 ? -90 * sign : 0;
    setEye(pivot - viewCamera().forward * orbitDistance);
    cameraChanged();
}
void Preview::frameScene() {
    frameObjects(nullptr);
}
void Preview::frameSelection() {
    frameItems(selected == -1 ? QSet<int>{-1} : selectedObjects);
}
void Preview::frameItems(const QSet<int> &items) {
    if (!items.isEmpty()) frameObjects(&items);
}
void Preview::frameWorld() {
    frameBounds({-worldRadius, -heightLimit, -worldRadius}, {worldRadius, heightLimit, worldRadius}, 12.);
}
void Preview::frameObjects(const QSet<int> *items) {
    if (!game || isPlaying()) return;
    QVector3D low(scene.spawn.x(), scene.ground(scene.spawn), scene.spawn.y());
    QVector3D high = low;
    bool haveBounds = !items || items->contains(-1);
    const int count = editorLevel()->getEntityCount();
    for (int i = 0; i < count; ++i) {
        if (editorLevel()->hiddenObjects.contains(i) || (items && !items->contains(i))) continue;
        const auto &e = *editorLevel()->getEntity(i);
        const QVector3D a(e.aabb_min.x, e.aabb_min.y, e.aabb_min.z);
        const QVector3D b(e.aabb_max.x, e.aabb_max.y, e.aabb_max.z);
        if (!haveBounds) {
            low = a;
            high = b;
            haveBounds = true;
        } else {
            for (int k = 0; k < 3; ++k) {
                low[k] = std::min(low[k], a[k]);
                high[k] = std::max(high[k], b[k]);
            }
        }
    }
    if (haveBounds) frameBounds(low, high, low == high ? 12. : .5, items != nullptr);
}
QRect Preview::navigationRect() const {
    if (pane != Pane::Free) return {};
    auto *bar = findChild<QWidget *>("CanvasNavigation", Qt::FindDirectChildrenOnly);
    return bar && bar->isVisible() ? bar->geometry() : QRect{};
}
void Preview::frameBounds(QVector3D low, QVector3D high, double minimumDistance, bool selection) {
    if (isPlaying() || !game || imageRect().isEmpty()) return;
    needsFrame = false;
    resetNavigation();
    const auto view = viewCamera();
    const auto pivot = (low + high) * .5f;
    const double aspect = double(width()) / height();
    // Keep the orbit pivot centered, with the selected bounds above the
    // navigation strip even in the smaller free pane of Quad View.
    const auto bar = navigationRect();
    const double verticalFit = selection && !bar.isEmpty()
        ? std::max(2.4, height() / std::max(1., bar.top() - height() * .5 - 4.)) : 2.4;
    orbitDistance = minimumDistance;
    for (float x : {low.x(), high.x()})
        for (float y : {low.y(), high.y()})
            for (float z : {low.z(), high.z()}) {
                const auto p = QVector3D(x, y, z) - pivot;
                const double span = std::max(2.4 * std::abs(QVector3D::dotProduct(view.right, p)) / aspect,
                                             verticalFit * std::abs(QVector3D::dotProduct(view.up, p)));
                const double front = -QVector3D::dotProduct(view.forward, p);
                if (pane == Pane::Free)
                    orbitDistance = std::max({orbitDistance, front + .2, span + std::max(0., front)});
                else
                    orbitDistance = std::max(orbitDistance, span);
            }
    setEye(pivot - view.forward * orbitDistance);
    cameraChanged();
}
std::optional<int> Preview::setMode(Mode next) {
    if (next == mode) return {};
    if (next == Playing) {
        if (mode == Editing) {
            failed=false; state={}; openTargets.clear(); inventory.clear(); completed.clear(); inside.clear(); prompt.clear(); message.clear(); ending.clear();
            currentRoom=world.entry;
        } else if (currentRoom!=world.entry || actors) {
            mode=Playing;
            if (actors && currentRoom==world.entry) {
                actors->subscribe(scene,library);
                actors->level.rules=scene.rules;
                actors->rebuildObjects(scene,library,pausedPlayer.eye);
            }
            buildLevel(visibleScene());
            mode=Paused;
        }
        if (!previewError.isEmpty()) return -1;
        const auto &candidate = actors ? actors->level : currentRoom==world.entry ? scene : world.rooms.constFind(currentRoom).value();
        auto blocker = mode==Editing
            ? startBlocker(candidate,library,*editorLevel(),completed.value(currentRoom))
            : blockerAt(pausedPlayer.eye,&candidate);
        if (blocker) {
            if (actors) {
                const auto &authored=currentRoom==world.entry ? scene : world.rooms.constFind(currentRoom).value();
                blocker=mappedIndex(candidate,authored,*blocker);
            }
            if (currentRoom!=world.entry || actors) buildLevel(scene);
            return blocker;
        }
        inspectionCamera = camera;
        if (mode == Editing) {
            arena.reset();
            if (scene.arena) arena.emplace(scene,library);
            beforePlay = {camera, orbitDistance, orthographic};
            for (auto it = billboardData.cbegin(); it != billboardData.cend(); ++it)
                static_cast<pico_studio::SceneBillboard *>(editorLevel()->getEntity(it.key()))->setTime(0);
            camera = {scene.spawn, scene.heading, scene.eyeHeight};
        } else {
            camera = pausedPlayer;
        }
    } else if (next == Paused) {
        releaseInputs();
        pausedPlayer = camera;
        camera = inspectionCamera;
    } else {
        camera = beforePlay.pose;
        orbitDistance = beforePlay.orbitDistance;
        orthographic = beforePlay.orthographic;
    }
    const bool starting = next==Playing && mode==Editing;
    mode = next;
    if (starting) {
        state.openSettings(world.target.settingsKey);
        state.controls.project=game_input::resolve(world.target.inputs,"desktop");
        startActors();
        state.random=QRandomGenerator::global()->bounded(65536);
        state.inherit(carry,inventory);
        carry={};
        runRules("start");
    }
    if(next!=Playing){setView.reset();cutPlayback={};cutOrigins.clear();}
    if (next!=Playing && (currentRoom!=world.entry || actors || !previewError.isEmpty())) buildLevel(scene);
    if (next==Editing) actors.reset();
    if (next!=Playing) {
        tracks.stop();
        state.controls.held.clear();
    } else tracks.sync(state);
    if (next==Playing) { restoreHidden(); updateFeedback(false); tickArena(0,false); }
    else {
        syncVisibility();
        if (next==Editing) { arena.reset(); world={}; currentRoom.clear(); }
    }
    resetNavigation();
    render();
    return {};
}

std::optional<int> Preview::blockerAt(QPointF p, const Scene *candidate) const {
    if (!previewError.isEmpty()) return -1;
    return playerBlocker(candidate ? *candidate : visibleScene(), library, *editorLevel(), p,
                         completed.value(currentRoom), openTargets,-1,state.solidity,&state.room);
}
bool Preview::walkable(QPointF p) const {
    const auto &room = visibleScene();
    if (room.hasTerrain() && room.ground(p)-room.ground(camera.eye) > QLineF(p,camera.eye).length()+.00001)
        return false; // Walk down steep banks, but reject climbs over 45 degrees.
    return std::abs(p.x()) <= worldRadius && std::abs(p.y()) <= worldRadius && !(arena && arena->occupied(p)) && !blockerAt(p);
}
// The edit preview and live player use the same interpolation. The source
// stays immutable so seeking backwards never accumulates a transform.
static Object cutPose(const Object &origin,const QList<KeyPose> &path,int at) {
    const auto key=cutscene::Playback::sample(path,at);
    auto obj=origin;
    obj.position+=key.point;obj.angle+=key.yaw;obj.height+=key.height;
    for(auto &s:obj.scale) s*=key.scale;
    return obj;
}

void Preview::scrubCut(Scene &copy,const Scene &source,const cutscene::Playback &plan,int at) {
    camera={source.spawn,source.heading,source.eyeHeight,0};
    for(auto i=plan.tracks.begin();i!=plan.tracks.end();++i) {
        if(i.key()=="camera") {
            auto key=cutscene::Playback::sample(*i,at);
            camera={key.point,key.yaw,key.height,0};
        } else {
            const int index=source.objectIndex(QUuid(i.key()));
            if(index>=0) copy.objects[index]=cutPose(source.objects[index],*i,at);
        }
    }
    orthographic=false;gridVisible=false;
    rebuild(copy);
    render();
}

void Preview::stepCut(int ms,bool skip) {
    auto &room=state.room;
    const auto &plan=cutPlayback.load(room.cut);
    const int before=room.cutTime;
    const int at=plan.advance(before,ms,skip);
    room.cutTime=at;
    if(before<0) {
        keys.clear();state.controls.held.clear();cutOrigins.clear();
    }
    if(actors) for(auto i=plan.tracks.begin();i!=plan.tracks.end();++i) {
        if(i.key()=="camera") continue;
        const QUuid id(i.key());
        const int index=actors->indexOf(id);
        if(index<0 || actors->destroyed.contains(id)) continue;
        const auto old=actors->level.objects.at(index);
        if(before<0) {
            cutOrigins.insert(id,old);
            actors->motion.remove(id);
            actors->changed.insert(id);
        }
        if(!cutOrigins.contains(id)) continue;
        actors->level.objects[index]=cutPose(cutOrigins[id],*i,at);
        actors->renderDirty.insert(id);
        actors->inherit(old);
    }
    if(actors) syncActors();
    plan.playCues(state,ms,before,at,skip,message,messageTime);
    tracks.sync(state);
    if(at>=plan.duration) {
        setView.reset();
        room.cut={};room.cutTime=-1;cutOrigins.clear();
        state.counters[plan.name+"Skipped"]=int(skip);
        const auto done="signal:"+plan.name+"Done";
        cutPlayback={};
        runRules(done);
    }
    render();
    if(changed) changed();
}

void Preview::step(qint64 frameMs) {
    if(!previewError.isEmpty() || (debugger && debugger->paused)) return;
    if(frameMs<0) frameMs=elapsed.restart();
    const double dt = std::min<qint64>(frameMs, 50) / 1000.;
    if (isPlaying() && (!ending.isEmpty() || !state.dialogue.isEmpty() || !state.room.panel.isEmpty())) {
        state.profiler.clock.invalidate();
        return;
    }
    if(isPlaying() && !state.room.cut.isEmpty()) {
        stepCut(int(qMin<qint64>(60000,frameMs)),false);
        return;
    }
    if (drawingRegion() || startDrag || drag || gizmo.active() || liftY || orbitMouse || (looking && rightOrbit))
        return; // Hold the view steady while positioning an instance.
    const int turn = int(keys.contains(Qt::Key_Right)) - int(keys.contains(Qt::Key_Left));
    camera.heading = std::remainder(camera.heading + turn * 100 * dt, 360.);
    const int forward = int(keys.contains(Qt::Key_W) || keys.contains(Qt::Key_Up)) -
                        int(keys.contains(Qt::Key_S) || keys.contains(Qt::Key_Down));
    const int side = int(keys.contains(Qt::Key_D)) - int(keys.contains(Qt::Key_A));
    const double a = qDegreesToRadians(camera.heading);
    if (!isPlaying()) {
        const int lift = int(keys.contains(Qt::Key_E)) - int(keys.contains(Qt::Key_Q));
        if (!forward && !side && !lift && !turn)
            return;
        const double tilt = qDegreesToRadians(camera.pitch);
        QVector3D delta(forward * std::cos(tilt) * std::cos(a) - side * std::sin(a),
                        forward * std::sin(tilt) + lift,
                        forward * std::cos(tilt) * std::sin(a) + side * std::cos(a));
        delta = delta.normalized() * (keys.contains(Qt::Key_Shift) ? 14.0 : 4.0) * dt;
        camera.eye += QPointF(delta.x(), delta.z());
        camera.height += delta.y();
        render();
        if (changed)
            changed();
        return;
    }
    state.profiler.frame();
    auto &tools=state.room;
    tools.tick(int(frameMs));
    const auto held=state.controls.active();
    for(const auto &name:held) runRules("held:"+name);
    if(!ending.isEmpty() || !state.dialogue.isEmpty()) {render();return;}
    if (state.audioActive() || !state.effectCooldowns.isEmpty() || !state.timers.isEmpty()) {
        state.advance(int(qMin<qint64>(frameMs,3600000)),[this](const QString &event){runRules(event);},
            [this](const QString &event,QUuid owner){
                const auto previous=instance;
                instance=owner;
                runRules(event);
                instance=previous;
            });
        if (!ending.isEmpty() || !state.dialogue.isEmpty() || !state.room.panel.isEmpty()) { render(); if (changed) changed(); return; }
    }
    if(!tools.panel.isEmpty()) {render();return;}
    const double speed = tools.speed * dt / std::max(1.0, std::hypot(forward, side));
    QPointF delta((forward * std::cos(a) - side * std::sin(a)) * speed,
                        (forward * std::sin(a) + side * std::cos(a)) * speed);
    const auto &room = visibleScene();
    if(tools.gravity && dt>0) {
        QPointF diff=delta/dt-tools.velocity;
        const double change=dt*(delta.isNull()?tools.drag:tools.acceleration);
        tools.velocity+=diff*qMin(1.,change/qMax(.0001,std::hypot(diff.x(),diff.y())));
        delta=tools.velocity*dt;
    }
    const double length = std::hypot(delta.x(),delta.y());
    if (room.hasTerrain() && length > .00001) {
        const double grade = (room.ground(camera.eye+delta)-room.ground(camera.eye))/length;
        delta *= std::clamp(1.0-grade*.25,.85,1.15);
    }
    if (delta.x() != 0 && walkable({camera.eye.x() + delta.x(), camera.eye.y()}))
        camera.eye.rx() += delta.x();
    if (delta.y() != 0 && walkable({camera.eye.x(), camera.eye.y() + delta.y()}))
        camera.eye.ry() += delta.y();
    if (actors) {
        sensorDelta=qBound(0,int(frameMs),250);
        stepActors(dt);
        tools.cues.append(actors->cues);
        actors->cues.clear();
    }
    const auto cues=tools.cues;
    tools.cues.clear();
    for(auto cue:cues) {
        if(cue.startsWith('?')) {
            const auto f=cue.mid(1).split('~');
            int hit=0;
            if(f.size()!=3 || !CounterExpression(f[0],state.counters).evaluate(true,hit)) continue;
            cue=f[hit?1:2];
        }
        state.record("Animation cue · "+cue);
        runRules("signal:"+cue);
        if(restored || !ending.isEmpty() || !state.dialogue.isEmpty() || !tools.panel.isEmpty()) {render();return;}
    }
    if(tools.gravity) {
        const double previous=tools.feet;
        double floor=qMax<double>(room.ground(camera.eye),editorLevel()->roadHeight(camera.eye.x(),camera.eye.y()));
        tools.vertical-=tools.gravity*dt;
        tools.feet+=tools.vertical*dt;
        tools.ride={};
        for(auto it=tools.boxes.cbegin();it!=tools.boxes.cend();++it) {
            const int i=room.objectIndex(it.key());
            if(i<0 || it->kind=="sensor" || !(it->mask&1) || !state.solidity.value(it.key(),true) || openTargets.contains(it.key())) continue;
            const auto &o=room.objects[i];
            if(!it->contains(camera.eye-o.position,.2)) continue;
            double bottom=o.height+it->offset,top=bottom+it->height;
            if(it->kind=="solid" && previous+1.4<=bottom && tools.feet+1.4>=bottom) {
                tools.vertical=0;tools.feet=bottom-1.4;
            }
            if(top>floor && previous>=top-.001 && tools.feet<=top) {
                floor=top;tools.ride=it.key();
            }
        }
        tools.grounded=tools.feet<=floor && tools.vertical<=0;
        if(tools.grounded) {tools.feet=floor;tools.vertical=0;}
    }
    if(actors && !tools.avatar.isNull()) {
        int i=actors->level.objectIndex(tools.avatar);
        if(i>=0) {
            auto &o=actors->level.objects[i];o.position=camera.eye;
            const auto &base=currentRoom==world.entry ? scene : world.rooms.constFind(currentRoom).value();
            int original=base.objectIndex(o.id);
            o.angle=camera.heading+(original>=0?base.objects[original].angle:0);
            o.height=tools.gravity?tools.feet:room.ground(camera.eye);syncObject(i,o);
        }
    }
    if (!openTargets.isEmpty()) advanceTargets(int(qMin<qint64>(frameMs,300000)));
    updateFeedback(false);
    tickArena(dt, false);
    for (auto it = billboardData.cbegin(); it != billboardData.cend(); ++it)
        static_cast<pico_studio::SceneBillboard *>(game->current_level->getEntity(it.key()))->advanceTime(dt);
    game->update();
    render();
    if (changed)
        changed();
}
void Preview::render() {
    if (!game || game->current_level->getEntityCount() != visibleScene().objects.size() || imageRect().isEmpty())
        return;
    // Keep the live level, player pose and actors intact behind a separate camera.
    const auto key=isPlaying()?state.room.cut.value("setRoom").toString():QString();
    if(!key.isEmpty() && world.sets.contains(key)) {
        const Scene &stage=world.sets.constFind(key).value();
        if(!setView || &setView->scene!=&stage) {
            setView=std::make_unique<Preview>(stage,library);
            setView->buildLevel(stage);
            if (!setView->previewError.isEmpty()) {
                previewError=setView->previewError;
                update();
                return;
            }
            setView->editorLevel()->hiddenObjects.clear();
        }
    } else setView.reset();
    auto *output=setView?setView.get():this;
    auto view = viewCamera();
    if (isPlaying()) {
        for(auto it=state.room.machines.cbegin();it!=state.room.machines.cend();++it) {
            int i=visibleScene().objectIndex(it.key());
            if(it->pose>0 && billboardData.contains(i))
                static_cast<pico_studio::SceneBillboard *>(editorLevel()->getEntity(i))->selectPose(it->pose-1);
        }
        double floor=state.room.gravity?state.room.feet:std::max<double>(visibleScene().ground(camera.eye),editorLevel()->roadHeight(camera.eye.x(),camera.eye.y()));
        camera.height=visibleScene().eyeHeight+floor;
        auto pose=state.room.view({camera.eye,camera.height,camera.heading});
        if(!state.room.cut.isEmpty()) {
            const auto &paths=cutPlayback.load(state.room.cut).tracks;
            auto path=paths.constFind("camera");
            if(path!=paths.cend()) {
                auto key=cutscene::Playback::sample(*path,qMax(0,state.room.cutTime));
                pose={key.point,key.height,key.yaw};
            }
        }

        pico_studio::v4::setView(*output->game->getCamera(),pose.eye.x(),pose.eye.y(),pose.yaw,pose.y);
        auto a=qDegreesToRadians(pose.yaw);
        view.eye={float(pose.eye.x()),float(pose.y),float(pose.eye.y())};
        view.forward={float(cos(a)),0,float(sin(a))};view.right={float(-sin(a)),0,float(cos(a))};
        view.size = world.target.display.size();
        view.nearDepth = .1f;
    }
    QElapsedTimer timer;
    timer.start();
    auto selection=visiting() ? QSet<int>{} : selectedObjects;
    if (isPlaying() && actors && !visiting()) {
        selection.clear();
        for (int index : selectedObjects) {
            const int slot=mappedIndex(scene,visibleScene(),index);
            if (slot>=0) selection.insert(slot);
        }
    }
    output->editorLevel()->drawScene(*output->game,setView?setView->scene:visibleScene(),library,view,
        setView?QSet<int>{}:selection,isPlaying(),gridVisible,shading,world.target.display.monochrome());
    if (isPlaying() && arena) editorLevel()->drawArena(*arena,library);
    lastRenderMs = timer.nsecsElapsed()/1e6;
    update();
}
void Preview::resizeEvent(QResizeEvent *event) {
    QWidget::resizeEvent(event);
    if (!isPlaying())
        render();
}
void Preview::setSelected(int index, const QSet<int> &objects) {
    if (selected == index && selectedObjects == objects)
        return;
    endDrag();
    selected = index;
    selectedObjects = objects;
    render();
}
QRect Preview::imageRect() const {
    if (!isPlaying())
        return rect();
    return world.target.display.fit(rect());
}
QPoint Preview::framePixel(QPointF pixel) const {
    const QRect target = imageRect();
    if (!target.contains(pixel.toPoint()))
        return {-1, -1};
    const QPoint local = pixel.toPoint() - target.topLeft();
    const QSize size = editorLevel()->image().size();
    return {int((local.x() + .5) * size.width() / target.width()),
            int((local.y() + .5) * size.height() / target.height())};
}
std::optional<QVector3D> Preview::placementAt(QPointF pixel) const {
    return projectPlacement(pixel, false);
}
std::optional<QVector3D> Preview::groundAt(QPointF pixel) const {
    return projectPlacement(pixel, true);
}
std::optional<QVector3D> Preview::projectPlacement(QPointF pixel, bool groundOnly) const {
    if (visiting() || !game || !imageRect().contains(pixel.toPoint())) return {};
    auto view = viewCamera();
    const auto frame = framePixel(pixel);
    view.size = editorLevel()->image().size();
    if (view.size.isEmpty()) return {};
    const QPointF sample = QPointF(frame) + QPointF(.5, .5);
    float depth = editorLevel()->depthAt(frame);
    if (scene.hasTerrain() && (groundOnly || !std::isfinite(depth))) {
        auto origin = view.eye + view.offsetAt(sample,0);
        auto direction = view.offsetAt(sample,1) - view.offsetAt(sample,0);
        if (auto hit = scene.intersectGround(origin, direction, view.nearDepth)) return hit;
    }
    if (groundOnly || !std::isfinite(depth)) {
        const auto origin = view.eye + view.offsetAt(sample, 0);
        const auto direction = view.offsetAt(sample, 1) - view.offsetAt(sample, 0);
        if (std::abs(direction.y()) > .0001f)
            depth = -origin.y() / direction.y();
        else if (view.orthographic)
            depth = orbitDistance; // Front and side views place on their editing plane.
        else return {};
        if (depth < view.nearDepth) return {};
    }
    auto p = view.eye + view.offsetAt(sample, depth);
    if (groundOnly) p.setY(0);
    if (std::abs(p.x()) > worldRadius || std::abs(p.z()) > worldRadius ||
        std::abs(p.y()) > heightLimit) return {};
    return p;
}
int Preview::hitAt(QPointF pixel) const {
    // Match the layout view's -1 start marker and -2 empty space.
    if (hitsStart(pixel)) return -1;
    return objectAt(pixel);
}
bool Preview::hitsStart(QPointF pixel) const {
    const auto start=startPixel();
    return start && QLineF(*start,pixel).length()<=13;
}
int Preview::objectAt(QPointF pixel) const {
    const int hit = game && !visiting() ? mappedIndex(visibleScene(),scene,editorLevel()->pick(framePixel(pixel))) : -1;
    return hit >= 0 && scene.objects[hit].selectable() ? hit : -2;
}
QSet<int> Preview::objectsInRegion(const QPainterPath &path) const {
    QSet<int> hits;
    const QRect target = imageRect();
    if (visiting() || !game || target.isEmpty()) return hits;
    const auto *level = editorLevel();
    const auto &image = level->image();
    QTransform toFrame;
    toFrame.scale(double(image.width()) / target.width(), double(image.height()) / target.height());
    toFrame.translate(-target.x(), -target.y());
    const QRegion mask(toFrame.map(path).toFillPolygon().toPolygon(), Qt::OddEvenFill);
    for (const QRect &span : mask.intersected(image.rect())) {
        for (int y = span.top(); y <= span.bottom(); ++y)
            for (int x = span.left(); x <= span.right(); ++x) {
                const int id = level->pick({x, y});
                if (id>=0) hits.insert(id);
            }
    }
    QSet<int> authored;
    for (int id : hits) {
        const int index=mappedIndex(visibleScene(),scene,id);
        if (index>=0 && scene.objects[index].selectable()) authored.insert(index);
    }
    return authored;
}
// Exact right angles must leave the perpendicular coordinate untouched. Even
// a tiny cosine residual would make the editor snap an otherwise stationary axis.
static double axisComponent(double value) {
    return std::abs(value) < 1e-12 ? 0. : value;
}

std::optional<QPointF> Preview::startPixel() const {
    if (!game || isPlaying() || visiting()) return {};
    const auto view=viewCamera();
    const auto pos=view.toView({float(scene.spawn.x()),float(scene.ground(scene.spawn)),float(scene.spawn.y())});
    if (pos.z()<view.nearDepth) return {};
    const auto pixel=view.project(pos);
    if (!rect().adjusted(-14,-14,14,14).contains(pixel.toPoint())) return {};
    return pixel;
}

void Preview::paintStart(QPainter &p) const {
    const auto point=startPixel();
    if (!point) return;
    const auto view=viewCamera();
    const double yaw=qDegreesToRadians(scene.heading);
    const auto origin=view.toView({float(scene.spawn.x()),float(scene.ground(scene.spawn)),float(scene.spawn.y())});
    const QVector3D forward(std::cos(yaw),0,std::sin(yaw));
    const QVector3D direction(QVector3D::dotProduct(forward,view.right),
                              QVector3D::dotProduct(forward,view.up),
                              QVector3D::dotProduct(forward,view.forward));
    const auto delta=view.project(origin+direction*(.05f*origin.z()))-*point;
    const bool active=selected==-1;
    const QColor gold("#ffcf72");
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    p.setBrush(QColor("#182329"));
    p.setPen(QPen(active ? Qt::white : gold,active ? 2.5 : 1.5));
    p.drawEllipse(*point,12,12);
    if (delta.manhattanLength()>.001)
        marker(p,*point,qRadiansToDegrees(std::atan2(delta.y(),delta.x())),gold);
    else {
        p.setBrush(gold);
        p.drawEllipse(*point,4,4);
    }
    if (active) {
        const bool rotating=showHandles() && gizmo.currentTool()==TransformTool::Rotate;
        const QString label=rotating ? QString("Player start  ·  %1°").arg(scene.heading,0,'f',1) : "Player start";
        const int gap=rotating ? 45 : 17;
        const int w=p.fontMetrics().horizontalAdvance(label)+16;
        QRectF tag(std::clamp(point->x()-w/2.,0.,std::max(0.,double(width()-w))),
                   point->y()<gap+25 ? point->y()+gap : point->y()-gap-24,w,24);
        p.setPen(Qt::NoPen);
        p.setBrush(gold);
        p.drawRoundedRect(tag,5,5);
        p.setPen(QColor("#182329"));
        p.drawText(tag,Qt::AlignCenter,label);
    }
    p.restore();
}

void Preview::dragStart(QPointF pixel) {
    if (!startDrag || !moveStart) return;
    const auto delta=pixel-startDrag->press;
    const auto from=groundAt(startDrag->press), to=groundAt(pixel);
    if (!from || !to) return;
    const auto shift=*to-*from;
    auto target=startDrag->origin+QPointF(shift.x(),shift.z());
    if (delta.manhattanLength()<QApplication::startDragDistance()) target=startDrag->origin;
    target.setX(std::clamp(target.x(),-double(worldRadius),double(worldRadius)));
    target.setY(std::clamp(target.y(),-double(worldRadius),double(worldRadius)));
    moveStart(target);
}

void Preview::mouseDoubleClickEvent(QMouseEvent *e) {
    if (!isPlaying() && e->button()==Qt::MiddleButton) {
        orbitMouse.reset();
        endDrag();
        frameScene();
        e->accept();
        return;
    }
    QWidget::mouseDoubleClickEvent(e);
}

void Preview::mousePressEvent(QMouseEvent *e) {
    if (!isPlaying() && pickRuleTarget && e->button()==Qt::LeftButton && pickRuleTarget(objectAt(e->position()))) {
        e->accept();return;
    }
    if (isPlaying() && (!state.dialogue.isEmpty() || !state.room.panel.isEmpty())) {e->accept();return;}
    if (isPlaying() && !ending.isEmpty()) { e->accept(); return; }
    if (isPlaying() && arena && e->button()==Qt::LeftButton) {
        setFocus(); tickArena(0,true); render(); e->accept(); return;
    }
    if (!isPlaying() && e->button() == Qt::MiddleButton) {
        endDrag();
        setFocus();
        orbitMouse = e->position();
        navigation = view_nav::middle(e->modifiers(), pane == Pane::Free);
        if (navigation == Navigation::Zoom && game) {
            zoomAnchor = e->position();
            zoomDepth = editorLevel()->depthAt(framePixel(zoomAnchor));
        }
        setCursor(navigation==Navigation::Zoom ? Qt::SizeVerCursor : Qt::ClosedHandCursor);
        update();
        e->accept();
        return;
    }
    if (pane == Pane::Free && !isPlaying() && e->buttons().testFlags(Qt::LeftButton | Qt::RightButton) &&
        (e->button() == Qt::LeftButton || e->button() == Qt::RightButton)) {
        // Either button can arrive first. Cancel its pending single-button action.
        const int keepSelection = drag && !drag->moving ? drag->previousSelection : selected;
        const auto keepObjects = drag && !drag->moving ? drag->previousObjects : selectedObjects;
        endDrag();
        lookPress.reset();
        looking = false;
        if (selectRegion && !keepObjects.isEmpty() && selectedObjects != keepObjects)
            selectRegion(keepObjects, SelectOperation::Replace);
        if (select && selected != keepSelection)
            select(keepSelection);
        setFocus();
        liftY = e->position().y();
        setCursor(Qt::SizeVerCursor);
        e->accept();
        return;
    }
    if (e->button() == Qt::RightButton) {
        setFocus();
        lookPress = lastLook = e->position();
        rightOrbit = !isPlaying() && pane == Pane::Free && !e->modifiers().testFlag(Qt::AltModifier);
        looking = false;
        e->accept();
        return;
    }
    if (e->button() == Qt::LeftButton) {
        setFocus();
        const int axis = isPlaying() || pane != Pane::Free
                             ? 0
                             : orientationAxisAt(e->position() - QPointF(width() - 49, 49), viewRotation());
        if (axis) {
            snapView(std::abs(axis) - 1, axis > 0 ? 1 : -1);
            setFocus();
            e->accept();
            return;
        }
        if (select && !e->modifiers().testFlag(Qt::ControlModifier) && hitsStart(e->position())) {
            select(-1);
            if (gizmo.currentTool()==TransformTool::Rotate) {
                if (auto frame=gizmoFrame()) gizmo.pressStart(*frame,e->position());
            } else startDrag=StartDrag{e->position(),scene.spawn};
            setCursor(Qt::ClosedHandCursor);
            e->accept();
            return;
        }
        const auto frame = gizmoFrame();
        if (frame && !e->modifiers().testFlag(Qt::ControlModifier) && imageRect().contains(e->position().toPoint()) &&
            (frame->startHeading ? gizmo.pressStart(*frame,e->position()) :
             gizmo.press(*frame, selected, scene.objects[selected], e->position()))) {
            setCursor(Qt::ClosedHandCursor);
            e->accept();
            return;
        }
        const int hit = objectAt(e->position());
        if (hit >= 0 && select) {
            const int previousSelection = selected;
            const auto previousObjects = selectedObjects;
            select(hit);
            // Remember a grid hit for a possible two-button camera lift too.
            const double yaw = qDegreesToRadians(camera.heading);
            const double depth = editorLevel()->depthAt(framePixel(e->position()));
            drag = Drag{hit,
                        previousSelection, previousObjects,
                        e->position(),
                        scene.objects[hit].position,
                        {axisComponent(std::cos(yaw)), axisComponent(std::sin(yaw))},
                        scene.objects[hit].height,
                        depth,
                        viewCamera().unitsPerPixel(depth),
                        pane == Pane::Free && e->modifiers().testFlag(Qt::ShiftModifier),
                        e->modifiers().testFlag(Qt::ControlModifier)};
            e->accept();
            return;
        }
    }
    QWidget::mousePressEvent(e);
}
void Preview::dragTo(QPointF pixel) {
    if (!drag || !moveObject || scene.objects[drag->index].placement)
        return;
    const auto delta = pixel - drag->press;
    if (!drag->moving && delta.manhattanLength() < QApplication::startDragDistance())
        return;
    if (drag->copy) {
        auto copy = *drag; // Rebuilding the preview for the new objects ends the old drag.
        copy.index = duplicate ? duplicate() : -1;
        if (copy.index < 0) { endDrag(); return; }
        copy.copy = false;
        drag = copy;
    }
    auto &d = *drag;
    d.moving = true;
    setCursor(Qt::ClosedHandCursor);
    const QPointF right(-d.forward.y(), d.forward.x());
    QPointF pos = d.position + right * (delta.x() * d.unitsPerPixel);
    const double up = -delta.y() * d.unitsPerPixel;
    double height = d.height;
    if (d.alongGround)
        pos += d.forward * (viewCamera().orthographic ? up : std::max(0.1 - d.depth, up));
    else {
        const double tilt = qDegreesToRadians(camera.pitch);
        height += up * axisComponent(std::cos(tilt));
        pos -= d.forward * (up * axisComponent(std::sin(tilt)));
    }
    const auto bound = [](double n) {
        return std::clamp(n, -double(worldRadius), double(worldRadius));
    };
    moveObject(d.index, {bound(pos.x()), bound(pos.y())}, std::clamp(height, -double(heightLimit), double(heightLimit)));
}
void Preview::wheelEvent(QWheelEvent *e) {
    if (isPlaying() && !ending.isEmpty()) { e->accept(); return; }
    if (isPlaying() || startDrag || drag || gizmo.active() || lookPress || liftY || orbitMouse || !game) {
        e->ignore();
        return;
    }
    const double factor = view_nav::magnification(*e);
    if (factor == 1) {
        e->ignore();
        return;
    }
    zoomAt(1 / factor, e->position(), editorLevel()->depthAt(framePixel(e->position())));
    e->accept();
}
void Preview::zoomBy(double factor) {
    if (!isPlaying() && game && !imageRect().isEmpty())
        zoomAt(factor, QRectF(imageRect()).center(), orbitDistance);
}
void Preview::zoomAt(double factor, QPointF pixel, float depth) {
    const auto view = viewCamera();
    if (!std::isfinite(depth)) {
        const auto ray = view.offsetAt(pixel, 1);
        const float dy = orthographic ? view.forward.y() : ray.y();
        const float originY = view.eye.y() + (orthographic ? ray.y() - view.forward.y() : 0);
        const float ground = std::abs(dy) > 1e-5 ? -originY / dy : -1;
        depth = ground > .1 && ground < 4 * orbitDistance ? ground : orbitDistance;
    }
    const auto anchor = view.eye + view.offsetAt(pixel, depth);
    const double newDistance = std::clamp(orbitDistance * factor, .15, 5000.);
    const float ratio = newDistance / orbitDistance;
    orbitDistance = newDistance;
    setEye(anchor - viewCamera().offsetAt(pixel, pane == Pane::Free ? depth * ratio : depth));
    cameraChanged();
}
void Preview::liftCamera(double y) {
    const double dy = *liftY - y;
    liftY = y;
    if (dy == 0)
        return;
    camera.height += 8.0 * dy / imageRect().height();
    render();
}
void Preview::orbitTo(QPointF pixel) {
    const auto delta = pixel - *orbitMouse;
    if (delta.isNull()) return;
    orbitMouse = pixel;
    moveCamera(navigation, delta);
}
bool Preview::navigateView(Navigation motion, QPointF delta, bool dryRun) {
    if (!game || isPlaying() || imageRect().isEmpty() || drawingRegion() || startDrag || drag ||
        gizmo.active() || orbitMouse || liftY || lookPress || pane != Pane::Free) return false;
    if (!dryRun) {
        zoomAnchor = QRectF(imageRect()).center();
        zoomDepth = orbitDistance;
        moveCamera(motion, delta);
    }
    return true;
}
void Preview::moveCamera(Navigation motion, QPointF delta) {
    if (motion == Navigation::Zoom) {
        const double before = orbitDistance;
        zoomAt(view_nav::zoomFactor(delta.y()), zoomAnchor, zoomDepth);
        if (pane == Pane::Free) zoomDepth *= orbitDistance / before;
        return;
    }
    const auto view = viewCamera();
    if (motion == Navigation::Orbit) {
        const auto pivot = orbitPivot();
        camera.heading = std::remainder(camera.heading - delta.x() * view_nav::degreesPerPixel, 360.);
        camera.pitch = std::clamp(camera.pitch + delta.y() * view_nav::degreesPerPixel, -90., 90.);
        setEye(pivot - viewCamera().forward * orbitDistance);
    } else {
        setEye(view.eye + view_nav::translation(motion, view, orbitDistance, delta));
    }
    cameraChanged();
}
void Preview::lookTo(QPointF pixel) {
    if (!looking && (pixel - *lookPress).manhattanLength() < QApplication::startDragDistance()) return;
    looking = true;
    if (isPlaying() && arena) {
        camera.heading=std::remainder(camera.heading+(pixel-lastLook).x()*.3,360.);
        lastLook=pixel; tickArena(0,false); render(); return;
    }
    if (isPlaying() || pane != Pane::Free || pixel == lastLook) return;
    setCursor(Qt::ClosedHandCursor);
    const auto delta = pixel - lastLook;
    lastLook = pixel;
    if (rightOrbit) return moveCamera(Navigation::Orbit, delta);
    camera.heading = std::remainder(camera.heading + delta.x() * .3, 360.);
    camera.pitch = std::clamp(camera.pitch - delta.y() * .3, -89., 89.);
    cameraChanged();
}
void Preview::mouseMoveEvent(QMouseEvent *e) {
    if (isPlaying() && !ending.isEmpty()) { e->accept(); return; }
    if (startDrag) {
        dragStart(e->position());
        e->accept();
        return;
    }
    if (orbitMouse) {
        orbitTo(e->position());
        e->accept();
        return;
    }
    if (liftY) {
        liftCamera(e->position().y());
        e->accept();
        return;
    }
    if (lookPress && e->buttons().testFlag(Qt::RightButton)) {
        lookTo(e->position());
        e->accept();
        return;
    }
    if (gizmo.active())
        gizmo.move(e->position());
    else if (e->buttons().testFlag(Qt::LeftButton))
        dragTo(e->position());
}
void Preview::mouseReleaseEvent(QMouseEvent *e) {
    if (isPlaying() && !ending.isEmpty()) { e->accept(); return; }
    if (startDrag && e->button()==Qt::LeftButton) {
        dragStart(e->position());
        endDrag();
        e->accept();
        return;
    }
    if (orbitMouse && e->button() == Qt::MiddleButton) {
        orbitTo(e->position());
        orbitMouse.reset();
        update();
        unsetCursor();
        e->accept();
        return;
    }
    if (liftY && (e->button() == Qt::LeftButton || e->button() == Qt::RightButton)) {
        liftCamera(e->position().y());
        liftY.reset();
        unsetCursor();
        e->accept();
        return;
    }
    if (lookPress && e->button() == Qt::RightButton) {
        lookTo(e->position());
        const bool click = !looking;
        lookPress.reset();
        looking = false;
        unsetCursor();
        update();
        if (click && assetMenu)
            assetMenu(hitAt(e->position()), e->globalPosition().toPoint());
        e->accept();
        return;
    }
    if (e->button() == Qt::LeftButton && (gizmo.active() || drag)) {
        if (gizmo.active())
            gizmo.move(e->position());
        else
            dragTo(e->position());
        endDrag();
        e->accept();
        return;
    }
    QWidget::mouseReleaseEvent(e);
}
void Preview::endDrag() {
    startDrag.reset();
    gizmo.release();
    drag.reset();
    unsetCursor();
}
void Preview::contextMenuEvent(QContextMenuEvent *e) {
    if (isPlaying() && !ending.isEmpty()) { e->accept(); return; }
    if (e->reason() == QContextMenuEvent::Mouse) {
        e->accept();
        return;
    }
    const int hit = e->reason() == QContextMenuEvent::Keyboard ? selected : hitAt(e->pos());
    if (assetMenu)
        assetMenu(hit, e->globalPos());
}
std::optional<GizmoFrame> Preview::gizmoFrame() const {
    if (!game || visiting() || !showHandles() || selected < -1 || selected >= scene.objects.size())
        return {};
    if (isPlaying()) {
        const int slot=mappedIndex(scene,visibleScene(),selected);
        if (slot<0 || editorLevel()->hiddenObjects.contains(slot)) return {};
    }
    const auto *object=selected>=0 ? &scene.objects[selected] : nullptr;
    if (object ? object->placement.has_value() : gizmo.currentTool()!=TransformTool::Rotate) return {};
    const auto view = viewCamera();
    const auto pos=object ? object->position : scene.spawn;
    const auto position = view.toView({float(pos.x()), object ? float(object->height) : 0.f, float(pos.y())});
    if (position.z() < view.nearDepth)
        return {};
    const QRect target = imageRect();
    const QPointF pivot = target.topLeft() + view.project(position);
    GizmoFrame frame{pivot, {}, {}, {}, view.unitsPerPixel(position.z()), view.right, view.up};
    frame.forward = view.forward;
    frame.viewport = target;
    if (gizmo.currentTool() == TransformTool::Scale) {
        const auto bar = navigationRect();
        if (!bar.isEmpty() && pivot.x() >= bar.left() - 60 && pivot.x() <= bar.right() + 60)
            frame.viewport.setBottom(bar.top());
    }
    if (!view.orthographic) {
        frame.perspectiveOffset = (pivot - QRectF(target).center()) / target.height();
        frame.perspectiveDepth = position.z();
    }
    if (!object) {
        frame.yawOnly=true;
        frame.startHeading=scene.heading;
        return frame;
    }
    frame.scaleOrientation = object->orientation();
    frame.yawOnly = object->terrain || !library.constFind(object->asset)->billboard.isEmpty();
    auto guide = [&](QVector3D axis) {
        const auto v = frame.projectAxis(axis);
        const double length = std::hypot(v.x(), v.y());
        return length < 0.04 ? QPointF{} : v / length;
    };
    frame.x = guide({1,0,0});
    frame.y = guide({0,1,0});
    frame.z = guide({0,0,1});
    return frame;
}
void Preview::paintEvent(QPaintEvent *) {
    QPainter p(this);
    p.fillRect(rect(), QColor("#152026"));
    if (!previewError.isEmpty()) {
        p.setPen(Qt::white);
        p.drawText(rect().adjusted(12,12,-12,-12),Qt::AlignCenter|Qt::TextWordWrap,previewError);
        return;
    }
    if (!game)
        return;
    if (isPlaying()) {
        auto frame=(setView?setView.get():this)->editorLevel()->image();
        if (frame.isNull()) return;
        QPainter overlay(&frame);
        overlay.setFont(font());
        paintHud(overlay,world.target.display.safeArea());
        overlay.end();
        world.target.display.present(p,rect(),frame);
        return;
    }
    const auto target = imageRect();
    p.setClipRect(target);
    p.drawImage(target, editorLevel()->image());
    if(cleanPreview)return;
    editorLevel()->paintSelection(p,target,selectedObjects);
    if ((orbitMouse && navigation == Navigation::Orbit) || (looking && rightOrbit)) {
        p.setPen(QPen(QColor("#123429"),1.5));
        p.setBrush(QColor("#63edb0"));
        p.drawEllipse(rect().center(),4,4);
    }
    if (const auto frame = gizmoFrame())
        gizmo.paint(p, *frame);
    paintStart(p);
    if(blocker>=0 && blocker<scene.objects.size()) if(auto pos=startPixel()) {
        p.save();p.setPen(QPen(QColor("#ff7868"),3));p.setBrush(Qt::NoBrush);
        p.drawEllipse(*pos,21,21);p.drawText(*pos+QPointF(18,-21),QString("Start overlaps #%1").arg(blocker));p.restore();
    }
    if (terrainCursor && !isPlaying()) {
        auto view=viewCamera();
        QPolygonF ring;
        for (int i=0;i<=64;++i) {
            double a=M_PI*i/32;
            auto point=terrainCursor->center+terrainCursor->radius*QPointF(std::cos(a),std::sin(a));
            auto v=view.toView({float(point.x()),float(scene.ground(point)),float(point.y())});
            if (v.z()<view.nearDepth) { ring.clear(); break; }
            ring.append(view.project(v));
        }
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(QPen(QColor("#173441"),4));
        p.drawPolyline(ring);
        p.setPen(QPen(QColor("#ffda72"),2));
        p.drawPolyline(ring);
    }
    if (!isPlaying() && pane == Pane::Free)
        drawOrientation(p, QPointF(width() - 49, 49), viewRotation());
    drawSelectionRegion(p);
}
bool Preview::event(QEvent *e) {
    if(e->type()==QEvent::WindowDeactivate && isPlaying()) {
        keys.clear();
        releaseInputs();
    }
    if(isPlaying() && (e->type()==QEvent::ShortcutOverride || e->type()==QEvent::KeyPress)) {
        auto *key=static_cast<QKeyEvent*>(e);
        if(state.controls.mapped(key->key())) {
            if(e->type()==QEvent::KeyPress) keyPressEvent(key);
            e->accept();
            return true;
        }
    }
    return SelectionView::event(e);
}
void Preview::keyPressEvent(QKeyEvent *e) {
    if(isPlaying() && !state.room.cut.isEmpty() && e->key()!=Qt::Key_Escape) {
        if(!e->isAutoRepeat() && (e->key()==Qt::Key_Return || e->key()==Qt::Key_Enter)) stepCut(0,true);
        e->accept();return;
    }
    if(isPlaying() && !state.room.panel.isEmpty()) {
        if(!e->isAutoRepeat()) {
            auto signal=state.room.choose(e->key(),inventory.size());
            if(!signal.isEmpty()) runRules(signal);
            elapsed.restart();render();
        }
        e->accept();return;
    }
    if (!isPlaying() && e->key()==Qt::Key_Escape && pickRuleTarget && pickRuleTarget(-1)) { e->accept();return; }
    if (isPlaying() && !state.dialogue.isEmpty()) {
        if (state.dialogueKey(e->key(),e->isAutoRepeat())) runRules(state.answer());
        render(); e->accept();return;
    }
    if (isPlaying() && !ending.isEmpty()) {
        if (!e->isAutoRepeat() && (e->key()==Qt::Key_Return || e->key()==Qt::Key_Enter))
        {
            if (levelEnded) levelEnded(currentRoom,failed);
            else restartGame();
        }
        e->accept();
        return;
    }
    if(isPlaying() && state.controls.mapped(e->key())) {
        if(!e->isAutoRepeat()) {
            const auto name=state.controls.press(e->key());
            if(!name.isEmpty()) runRules("pressed:"+name);
        }
        e->accept();render();return;
    }
    if (isPlaying() && arena && e->key()==Qt::Key_Space) {
        if (!e->isAutoRepeat()) { tickArena(0,true); render(); }
        e->accept(); return;
    }
    if (isPlaying() && e->key()==Qt::Key_E) {
        if (!e->isAutoRepeat()) { keys.insert(Qt::Key_E); updateFeedback(true); render(); }
        e->accept(); return;
    }
    if (pane == Pane::Free && !isPlaying() && e->modifiers().testFlag(Qt::KeypadModifier)) {
        const int sign = e->modifiers().testFlag(Qt::ControlModifier) ? -1 : 1;
        switch (e->key()) {
        case Qt::Key_5:
            if (!e->isAutoRepeat())
                toggleProjection();
            return;
        case Qt::Key_1:
            snapView(2, sign);
            return;
        case Qt::Key_3:
            snapView(0, sign);
            return;
        case Qt::Key_7:
            snapView(1, sign);
            return;
        }
    }
    if (clock.isActive()) {
        keys.insert(e->key());
        e->accept();
    } else
        QWidget::keyPressEvent(e);
}
void Preview::keyReleaseEvent(QKeyEvent *e) {
    if(isPlaying() && !e->isAutoRepeat()) {
        const auto name=state.controls.release(e->key());
        if(!name.isEmpty()) {runRules("released:"+name);render();}
    }
    if (!e->isAutoRepeat())
        keys.remove(e->key());
    if(isPlaying() && e->key()==Qt::Key_E && !e->isAutoRepeat() && actors && !actors->watches.isEmpty())collisions();
}
void Preview::releaseInputs() {
    if(!isPlaying()) return;
    if(debugger && debugger->paused) {
        state.controls.held.clear();
        return;
    }
    for(const auto &name:state.controls.releaseAll()) runRules("released:"+name);
}
void Preview::focusOutEvent(QFocusEvent *e) {
    releaseInputs();
    endDrag();
    keys.clear();
    liftY.reset();
    orbitMouse.reset();
    lookPress.reset();
    looking = false;
    QWidget::focusOutEvent(e);
}

void Preview::restoreHidden() {
    auto *level=editorLevel();
    level->hiddenObjects.clear();
    const auto &objects=visibleScene().objects;
    if (actors) for (auto id:actors->destroyed) {
        const int i=visibleScene().objectIndex(id);
        if (i>=0) level->hiddenObjects.insert(i);
    }
    for (auto id:state.hidden) {
        const int index=visibleScene().objectIndex(id);
        if (index>=0) level->hiddenObjects.insert(index);
    }
    if (visibleScene().arena)
        for (int i=0;i<objects.size();++i)
            if (objects[i].asset=="humanoid") level->hiddenObjects.insert(i);
    for (auto it=openTargets.cbegin();it!=openTargets.cend();++it) {
        const int i=visibleScene().objectIndex(it.key());
        if (i>=0) level->hiddenObjects.insert(i);
    }
    for (int i : eventObjects)
        if (objects[i].event.remove && completed.value(currentRoom).contains(objects[i].event.id))
            level->hiddenObjects.insert(i);
    level->invalidateShadows();
}

static QJsonObject enemyHealth(const ActorRoom &actors,const PlayState &state) {
    QMap<QUuid,int> targets;
    for(const auto &value:actors.level.rules) {
        const auto row=value.toArray();
        for(int i=3;i+1<row.size();i+=2) if(row[i]=="strike") {
            auto arg=row[i+1].toString();
            targets[QUuid(arg.section('|',0,0))]=arg.section('|',1).section(',',0,0).toInt();
        }
    }
    QJsonObject result;
    for(const auto &prop:actors.level.objects) {
        const int initial=targets.value(actors.prototypes.value(prop.id,prop.id));
        if(!initial) continue;
        auto id=prop.id.toString(QUuid::WithoutBraces);
        result[id]=QJsonObject{{"name",prop.instanceName.isEmpty()?prop.asset:prop.instanceName},
                               {"hp",state.counters.value("@"+id+".$hp",initial)},{"maximum",initial}};
    }
    return result;
}

QString Preview::inspectPlay() const {
    if (mode==Editing) return {};
    QStringList lines{mode==Paused ? "Paused" : "Playing", currentRoom};
    const auto &room=currentRoom==world.entry ? scene : world.rooms.constFind(currentRoom).value();
    const auto propLabel=[&room](const QUuid &id) {
        const int index=room.objectIndex(id);
        return index>=0 ? QString("#%1").arg(index+1)
                        : QString("spawned %1").arg(id.toString(QUuid::WithoutBraces).left(8));
    };
    if(arena && arena->rules.magazine) lines<<QString("Ammo %1/%2").arg(arena->ammo).arg(arena->rules.magazine);
    if (arena) lines<<QString("Score %1    Shield %2").arg(arena->score).arg(arena->shield);
    for (auto it=openTargets.cbegin();it!=openTargets.cend();++it) {
        const int i=room.objectIndex(it.key());
        if (i>=0) lines<<QString("Open   %1 #%2   %3").arg(library.constFind(room.objects[i].asset)->name).arg(i+1)
            .arg(it.value() ? QString::number(it.value()/1000.,'f',1)+" s" : "Waiting for player");
    }
    if (actors) {
        const auto enemies=enemyHealth(*actors,state);
        for(auto it=enemies.begin();it!=enemies.end();++it) {
            auto value=it.value().toObject();
            lines<<QString("%1 %2 · HP %3/%4").arg(value["name"].toString(),propLabel(QUuid(it.key())))
                .arg(value["hp"].toInt()).arg(value["maximum"].toInt());
        }
        lines<<QString("Active props   %1 / %2 placed   Render %3 ms").arg(actors->level.objects.size()-actors->destroyed.size())
            .arg(actors->fixed+actors->scenery.size()-actors->prototypes.size()).arg(lastRenderMs,0,'f',2);
        for(auto it=actors->motion.cbegin();it!=actors->motion.cend();++it) {
            const auto prefix=QString("Prop %1 · ").arg(propLabel(it.key()));
            if(it->track.isEmpty()) lines<<prefix+it->mode+QString(" · waypoint %1").arg(it->waypoint+1);
            else {
                const auto frames=it->track.split(';');
                int frame=0;
                for(auto &key:frames) if(key.section(',',0,0).toInt()<=it->phase) ++frame;
                lines<<prefix+QString("keyframe %1/%2 · %3 ms · %4").arg(frame).arg(frames.size()).arg(int(it->phase))
                    .arg(frame==frames.size()?"finished":mode==Paused?"paused":"playing");
            }
        }
        if (actors->fps) lines<<QString("Budget   %1 ms · device free heap ≥ %2 KB").arg(1000./actors->fps,0,'f',1).arg(actors->minKB);
    }
    if(state.profiler.enabled) lines<<state.profiler.summary();
    if(state.room.gravity) lines<<QString("Feet %1 · %2").arg(state.room.feet,0,'f',2).arg(state.room.grounded?"grounded":"airborne");
    for(auto i=state.room.machines.begin();i!=state.room.machines.end();++i)
        lines<<QString("Prop %1 · %2").arg(propLabel(i.key()),i->state);
    auto detail=state.describe(inventory);
    if (detail.contains('-')) for (int i=0;i<room.objects.size();++i) {
        const auto &obj=room.objects[i];
        detail.replace(obj.id.toString(QUuid::WithoutBraces),QString("%1 #%2").arg(obj.asset).arg(i+1));
    }
    lines<<detail;
    return lines.join('\n');
}

void Preview::advanceTargets(int ms) {
    // Defer closing under the player. A fresh activation replaces the deadline.
    bool changed=false;
    for (auto it=openTargets.begin();it!=openTargets.end();) {
        it.value()=qMax(0,it.value()-ms);
        if (it.value()>0) { ++it; continue; }
        const int i=visibleScene().objectIndex(it.key());
        if (i>=0 && previewError.isEmpty() && playerBlocker(visibleScene(),library,*editorLevel(),camera.eye,
                                  completed.value(currentRoom),{},i,state.solidity)) {
            ++it;
            continue;
        }
        it=openTargets.erase(it);
        changed=true;
    }
    if (changed) restoreHidden();
}

bool Preview::runRules(const QString &trigger) {
    restored=false;
    if (!ending.isEmpty() || !state.dialogue.isEmpty() || !state.room.panel.isEmpty()) return false;
    if (visibleScene().rules.isEmpty()) return true;
    // A touch prop is passable by default. Toggle its effective value, not
    // the default for an ordinary wall.
    state.playerPose={camera.eye,camera.height,camera.heading};
    if (trigger=="start") {
        state.room.feet=visibleScene().ground(camera.eye);
        for (const auto &obj:visibleScene().objects)
            if (obj.event.trigger=="touch") state.solidity.insert(obj.id,false);
    }
    const auto hidden=state.hidden;
    RuleContext ctx{inventory,message,ending,arena ? arena->score : 0,
                    arena ? &arena->shield : nullptr,arena ? arena->rules.shield : 0};
    ctx.beforeAction=[this](int row,const QString &line){
        if(debugger && debugger->stop(state,row,line)) elapsed.restart();
    };
    if(actors && !actors->watches.isEmpty())ctx.notifyProp=[this](QString kind,QUuid id,QString arg){
        actors->notify(kind,id,arg);
    };
    ctx.instance=instance;
    if (actors && !instance.isNull()) ctx.source=actors->prototypes.value(instance,instance);
    const bool allowed=ctx.run(visibleScene().rules,trigger,state);
    if (actors && !ctx.commands.isEmpty()) {
        bool rebuild=false;
        for (const auto &cmd:ctx.commands) rebuild|=actors->command(cmd.first,cmd.second,state);
        if (rebuild) {
            buildLevel(actors->level);
            actors->renderDirty.clear();
        } else {
            syncActors();
            restoreHidden();
        }
    }
    if (actors) for (auto id:actors->destroyed) {state.solidity[id]=false;state.disabled.insert(id);}
    if (hidden!=state.hidden) restoreHidden();
    if (!state.request.isEmpty()) progress();
    if (ending.isEmpty()) tracks.sync(state); else tracks.stop();
    if (ctx.failed) failed=true;
    if (ctx.chime) playChime(chime,this);
    if (ctx.notified) messageTime.start();
    if (!ending.isEmpty() || !state.dialogue.isEmpty() || !state.room.panel.isEmpty()) {
        keys.clear();state.controls.held.clear();state.profiler.clock.invalidate();
    }
    return allowed;
}

QJsonObject Preview::flowState() const {
    auto data=state.snapshot(inventory);
    if(actors) data["enemies"]=enemyHealth(*actors,state);
    if(arena) {
        QJsonObject hp;
        for(int i=0;i<arena->rivals.size();++i) hp[arena->names[i]]=arena->rivals[i].hp;
        data["arena"]=QJsonObject{{"ammo",arena->ammo},{"cooldown",arena->cooldown},{"rivals",hp}};
    }
    return data;
}

void Preview::tickArena(double dt, bool fire) {
    if (!arena || !ending.isEmpty() || !state.dialogue.isEmpty()) return;
    const int score=arena->score, shield=arena->shield;
    const bool hit=arena->advance(dt,camera.eye,qDegreesToRadians(camera.heading),fire);
    if(arena->reloaded) runRules("reload");
    if(arena->fired) runRules("fire");
    if(hit) {
        if(QGuiApplication::platformName()!="offscreen") playChime(chime,this);
        runRules("hit");
        runRules("rivalHit:"+arena->names[arena->hitRival]);
    } else if(arena->fired) runRules("miss");
    if (arena->score!=score) {
        runRules("out");
        runRules("rivalOut:"+arena->names[arena->hitRival]);
    }
    if (arena->shield<shield) runRules("damage");
    if (!ending.isEmpty()) return;
    if (arena->score==arena->rivals.size()) ending="Arena cleared!";
    else if (arena->shield<=0) { failed=true; ending="Shield depleted"; }
    if (!ending.isEmpty()) { state.timers.clear(); keys.clear(); }
}

void Preview::restartGame() {
    failed=false; state={}; openTargets.clear();
    state.openSettings(world.target.settingsKey);
        state.controls.project=game_input::resolve(world.target.inputs,"desktop");
    state.random=QRandomGenerator::global()->bounded(65536);
    inventory.clear(); completed.clear(); inside.clear();
    keys.clear(); ending.clear(); message.clear(); prompt.clear();
    currentRoom = world.entry;
    camera = {scene.spawn, scene.heading, scene.eyeHeight};
    if (scene.arena) arena.emplace(scene,library);
    tickArena(0,false);
    startActors();
    if (!actors) buildLevel(scene);
    runRules("start");
    updateFeedback(false);
    render();
}

void Preview::updateFeedback(bool interact) {
    if (!previewError.isEmpty()) return;
    if (!ending.isEmpty() || !state.dialogue.isEmpty()) return;
    if (!state.room.panel.isEmpty()) return;
    restored=false;
    if (actors && (!actors->triggers.isEmpty() || !actors->watches.isEmpty() || !actors->pending.isEmpty())) {
        collisions();
        if (restored || !ending.isEmpty() || !state.dialogue.isEmpty() || !state.room.panel.isEmpty()) return;
    }
    for (const auto &event:state.zoneEvents(visibleScene().rules,camera.eye)) {
        runRules(event);
        if (restored || !ending.isEmpty() || !state.dialogue.isEmpty()) return;
    }
    if (!message.isEmpty() && messageTime.elapsed()>=2500) message.clear();
    const auto &objects=visibleScene().objects;
    auto *level=editorLevel();
    int nearest=-1, touched=-1;
    const double ground = state.room.gravity?state.room.feet:std::max<double>(visibleScene().ground(camera.eye), editorLevel()->roadHeight(camera.eye.x(), camera.eye.y()));
    double best=1.4*1.4;
    QSet<QString> nearby;
    for (int i : eventObjects) {
        const auto &rule=objects[i].event;
        if (state.disabled.contains(objects[i].id) || openTargets.contains(objects[i].id) || completed.value(currentRoom).contains(rule.id)) continue;
        auto *ent=level->getEntity(i);
        if (ent->aabb_max.y < ground || ent->aabb_min.y > ground+1.4) continue;
        const auto p=camera.eye;
        double dx=std::max({0.,ent->aabb_min.x-p.x(),p.x()-ent->aabb_max.x});
        double dz=std::max({0.,ent->aabb_min.z-p.y(),p.y()-ent->aabb_max.z});
        double distance=dx*dx+dz*dz;
        if (rule.trigger=="touch" && distance<=.25*.25) {
            if (inside.contains(rule.id)) nearby.insert(rule.id);
            else if (touched<0) touched=i;
        }
        if (rule.trigger=="interact" && distance<=best && (nearest<0 || distance<best)) {
            nearest=i; best=distance;
        }
    }
    inside=nearby;
    prompt.clear();
    if (nearest>=0) {
        const auto &label=objects[nearest].event.prompt;
        prompt="E: "+(label.isEmpty() ? QString("Interact") : label);
    }
    int chosen=interact && nearest>=0 ? nearest : touched;
    if (chosen<0) return;
    const auto rule=objects[chosen].event;
    if (chosen==touched) inside.insert(rule.id);
    instance=objects[chosen].id;
    const auto source=actors ? actors->prototypes.value(instance,instance) : instance;
    const auto owner=instance;
    const auto suffix=":"+source.toString(QUuid::WithoutBraces);
    auto dispatch=[&](const QString &event) {
        instance=owner;
        const bool ok=runRules(event+suffix);
        instance={};
        return ok;
    };
    if (!dispatch("object")) return;
    level=editorLevel();
    bool passed=rule.required.isEmpty() || inventory.contains(rule.required);
    if (!passed || !rule.message.isEmpty()) message=passed ? rule.message : rule.otherwise;
    messageTime.start();
    state.record(QString("%1 #%2  %3%4").arg(library.constFind(objects[chosen].asset)->name).arg(chosen+1)
                 .arg(rule.trigger,passed ? QString() : " · needs "+rule.required+" × 1 · actual "+QString::number(state.quantity(inventory,rule.required))));
    if (!passed) {dispatch("denied");return;}
    // A live edit can obstruct the return door after Play's initial checks.
    // Reject the transition before granting items or consuming a one-shot event.
    if (!rule.finish && !rule.destination.isEmpty()) {
        const auto dest = world.rooms.constFind(rule.destination);
        if (dest == world.rooms.cend()) {
            message="Stop and restart Play to load the destination."; return;
        }
        const auto &target = rule.destination == world.entry ? scene : dest.value();
        auto removed = completed.value(rule.destination);
        if (rule.destination == currentRoom && rule.remove) removed.insert(rule.id);
        if (!playerStartError(target, library, removed).isEmpty()) {
            message="Destination blocked. Check Player start."; return;
        }
    }
    if (rule.sound) playChime(chime, this);
    if (!rule.give.isEmpty()) state.give(inventory,rule.give);
    if (rule.once || rule.remove) {
        completed[currentRoom].insert(rule.id);
        if (chosen==nearest) prompt.clear();
    }
    if (rule.remove) { if(actors)actors->notify("destroy",owner);level->hiddenObjects.insert(chosen); level->invalidateShadows(); }
    if (!rule.openTarget.isNull()) {
        openTargets[rule.openTarget]=rule.openSeconds*1000;
        restoreHidden();
    }
    if(!dispatch("success") || restored) return;
    runRules(rule.trigger);
    if (restored || !state.dialogue.isEmpty()) return;
    if (!rule.give.isEmpty()) runRules("pickup");
    if (restored || !state.dialogue.isEmpty() || !ending.isEmpty()) return;
    if (rule.finish) {
        state.timers.clear();
        ending = message.isEmpty() ? QStringLiteral("Level complete") : message;
        keys.clear();
        return;
    }
    if (!rule.destination.isEmpty()) {
        if(state.remember) {
            // Keep room-local values only. Carry current global progress through
            // the door and freeze local timers until the next visit.
            const auto snapshot=state.snapshot(inventory);
            QJsonObject visit,local,gates;
            for(auto key:{"roomTools","keys","profile","timers","hidden","disabled","solid"})
                visit[key]=snapshot[key];
            for(auto i=state.counters.cbegin();i!=state.counters.cend();++i)
                if(i.key().startsWith("@") || i.key().startsWith("local.")) local[i.key()]=i.value();
            QJsonArray flags;
            for(auto f:state.flags) if(f.startsWith("local.")) flags.append(f);
            visit["counts"]=local;visit["localFlags"]=flags;
            for(auto i=openTargets.cbegin();i!=openTargets.cend();++i) gates[i.key().toString()]=i.value();
            visit["gates"]=gates;
            if(actors) visit["dynamic"]=actors->save();
            state.visits[currentRoom]=visit;
        }
        openTargets.clear();
        state.leaveRoom();
        state.record(currentRoom+" → "+rule.destination+" · "+state.describe(inventory).section('\n',0,0));
        currentRoom=rule.destination;
        inside.clear(); prompt.clear();
        actors.reset();
        const auto &room=visibleScene();
        camera={room.spawn,room.heading,room.eyeHeight};
        startActors();
        if (!actors) buildLevel(room);
        const auto visit=state.visits.take(currentRoom).toObject();
        if(visit.isEmpty()) runRules("start");
        else {
            auto data=state.snapshot(inventory);
            for(auto key:{"roomTools","keys","profile","timers","hidden","disabled","solid"}) data[key]=visit[key];
            data["remember"]=true;
            const auto local=visit["counts"].toObject(),gates=visit["gates"].toObject();
            auto counts=data["counters"].toObject();
            for(auto i=local.begin();i!=local.end();++i) counts[i.key()]=i.value();
            data["counters"]=counts;
            if(!state.restore(data,inventory) || (actors && !actors->restore(visit["dynamic"].toObject()))) {
                message="Invalid room snapshot";return;
            }
            for(auto f:visit["localFlags"].toArray()) state.flags.insert(f.toString());
            for(auto i=gates.begin();i!=gates.end();++i) openTargets[QUuid(i.key())]=i.value().toInt();
            state.room.feet=visibleScene().ground(camera.eye);
            state.room.velocity={};state.room.vertical=0;state.room.grounded=true;state.room.ride={};
            if(actors) {actors->contacts.clear();buildLevel(actors->level);}
            restoreHidden();
            runRules("revisit");
        }
    }
}

void Preview::paintHud(QPainter &p, QRect target) const {
    if (target.isEmpty()) return;
    p.save();
    p.translate(target.topLeft());
    const int width=target.width(),height=target.height();
    const QRect area(0,0,width,height);
    const int textSize=height<100 ? 8 : 12;
    QFont font=p.font(); font.setPixelSize(textSize); p.setFont(font);
    if (!ending.isEmpty()) {
        p.fillRect(area, QColor(14,32,38,218));
        p.setPen(QColor("#ffe6a4"));
        font.setBold(true); font.setPixelSize(height<100 ? 10 : 19); p.setFont(font);
        p.drawText(QRect(4,0,width-8,height/2), Qt::AlignBottom|Qt::AlignHCenter|Qt::TextWordWrap|Qt::TextWrapAnywhere, ending);
        font.setBold(false); font.setPixelSize(textSize); p.setFont(font); p.setPen(Qt::white);
        p.drawText(QRect(0,height/2+3,width,20), Qt::AlignCenter, levelEnded ? "Enter to continue" : "Enter to play again");
        p.restore();
        return;
    }
    if (!state.dialogue.isEmpty()) {
        drawDialogue(p,area,state);
        p.restore();return;
    }
    p.save();
    if (!state.room.panel.isEmpty() && (width<264 || height<218)) {
        const auto parts=state.room.panel.split('|');
        const bool bag=parts.value(0)=="inventory";
        auto labels=bag ? inventory.values() : parts.mid(5);
        if (bag) labels.sort();
        const int selected=state.room.selected;
        const int row=qMin(32,height/6);
        p.fillRect(area,QColor("#112834"));
        auto line=[&](int n,QString text,bool active=false) {
            const QRect r(0,n*row,width,row);
            if (active) p.fillRect(r,Qt::white);
            p.setPen(active ? Qt::black : Qt::white);
            p.drawText(r.adjusted(3,0,-3,0),Qt::AlignVCenter,p.fontMetrics().elidedText(text,Qt::ElideRight,width-6));
        };
        line(0,parts.value(1));
        const int start=selected/4*4;
        for (int i=start;i<qMin(start+4,int(labels.size()));++i)
            line(i-start+1,bag ? labels[i]+" ×"+QString::number(state.quantity(inventory,labels[i]))
                               : labels[i].section('=',0,0),i==selected);
        line(5,bag ? "Enter to close" : "Arrows + Enter");
    } else {
        p.scale(width/320.,height/320.);
        state.room.draw(p,state,inventory);
    }
    p.restore();
    if(!state.room.panel.isEmpty()) {p.restore();return;}
    if (arena) {
        p.save();
        p.scale(width/320.,height/320.);
        arena->paint(p,camera.eye,qDegreesToRadians(camera.heading));
        p.restore();
    }
    drawWidgets(p,area,state,inventory,true);
    const QFontMetrics metrics(font);
    const auto &hud=world.hud;
    int bottom=height-4;
    const QColor panel("#18232b");
    if (!hud.item.isEmpty() && inventory.contains(hud.item)) {
        const int w=std::min(width-8,metrics.horizontalAdvance(hud.item)+22);
        int x=hud.corner.endsWith("right") ? width-4-w : 4;
        int y=hud.corner.startsWith("Bottom") ? height-22 : 4;
        p.fillRect(x,y,w,18,panel); p.setPen(Qt::white);
        p.drawText(x+18,y+13,hud.item);
        const QColor gold("#ffcd40");
        p.fillRect(x+3,y+5,6,6,gold); p.fillRect(x+8,y+7,6,2,gold); p.fillRect(x+12,y+8,2,4,gold);
        if (y==height-22) bottom=y-2;
    }
    for (const auto &label : {prompt,message}) {
        if (label.isEmpty()) continue;
        int w=std::min(width-8,metrics.horizontalAdvance(label)+10);
        QRect text=metrics.boundingRect(QRect(0,0,w-8,height),Qt::TextWordWrap|Qt::TextWrapAnywhere,label);
        int h=text.height()+4; QRect r((width-w)/2,bottom-h,w,h);
        p.fillRect(r,panel); p.setPen(Qt::white);
        p.drawText(r.adjusted(4,2,-4,-2),Qt::AlignCenter|Qt::TextWordWrap|Qt::TextWrapAnywhere,label);
        bottom=r.top()-2;
    }
    p.restore();
}

void Preview::progress() {
    const auto request=state.request;
    state.request.clear();
    auto notify=[&](QString text){message=text;messageTime.start();state.record(text);};
    QByteArray identity;
    if(request=="save" || request=="load" || request=="deleteSave") {
        auto current=world;
        current.rooms[current.entry]=scene;
        identity=saveSchema(current,library);
        if(request=="deleteSave") {notify(state.deleteSlot(identity)?"Save deleted":state.slotError);return;}
    }
    if (request=="checkpoint" || request=="save") {
        auto data=state.snapshot(inventory);
        data["room"]=currentRoom;
        if (actors) data["dynamic"]=actors->save();
        QJsonObject openings;
        for (auto it=openTargets.cbegin();it!=openTargets.cend();++it)
            openings[it.key().toString()]=it.value();
        data["open"]=openings;
        data["pose"]=QJsonArray{camera.eye.x(),camera.eye.y(),camera.heading,camera.height};
        QJsonObject done;
        for (auto i=completed.cbegin();i!=completed.cend();++i) done[i.key()]=QJsonArray::fromStringList(i.value().values());
        data["done"]=done;
        data["inside"]=QJsonArray::fromStringList(inside.values());
        if (arena) {
            QJsonArray hp;
            for (const auto &r:arena->rivals) hp.append(r.hp);
            data["ammo"]=arena->ammo;data["cooldown"]=arena->cooldown;
            data["hp"]=hp; data["shield"]=arena->shield; data["score"]=arena->score;
        }
        if (request=="checkpoint") {state.checkpoint=data;notify("Checkpoint set");}
        else notify(state.writeSlot(identity,data) ? "Game saved" : state.slotError);
        return;
    }
    const auto data=request=="respawn" ? state.checkpoint : state.readSlot(identity);
    const auto room=data["room"].toString();
    const auto pose=data["pose"].toArray(),hp=data["hp"].toArray();
    std::optional<ActorRoom> loaded;
    if (room==world.entry || world.rooms.contains(room)) {
        const auto &base=room==world.entry ? scene : world.rooms.constFind(room).value();
        if (loaded.emplace().start(base,library)) {
            if (!loaded->restore(data["dynamic"].toObject())) {notify("Incompatible actor data in save");return;}
        } else loaded.reset();
    }
    if (pose.size()!=4 || (room!=world.entry && !world.rooms.contains(room)) ||
        (arena && hp.size()!=arena->rivals.size()) || !state.restore(data,inventory)) {
        notify(request=="respawn" ? "No checkpoint" : state.slotError.isEmpty() ? "Incompatible save for this game" : state.slotError);return;
    }
    completed.clear(); inside.clear(); openTargets.clear();
    const auto openings=data["open"].toObject();
    for (auto it=openings.begin();it!=openings.end();++it)
        openTargets[QUuid(it.key())]=std::clamp(it.value().toInt(),0,300000);
    const auto done=data["done"].toObject();
    for (auto i=done.begin();i!=done.end();++i)
        for (auto id:i.value().toArray()) completed[i.key()].insert(id.toString());
    for (auto id:data["inside"].toArray()) inside.insert(id.toString());
    currentRoom=room;
    actors=std::move(loaded);
    const auto &level=visibleScene();
    camera={{pose[0].toDouble(),pose[1].toDouble()},pose[2].toDouble(),pose[3].toDouble()};
    if (arena) {
        arena.emplace(level,library);
        arena->ammo=qBound(0,data["ammo"].toInt(arena->rules.magazine),arena->rules.magazine);
        arena->cooldown=qBound(0.,data["cooldown"].toDouble(),10.);
        arena->shield=data["shield"].toInt();
        arena->score=data["score"].toInt();
        for (int i=0;i<hp.size();++i) arena->rivals[i].hp=hp[i].toInt();
    }
    keys.clear();prompt.clear();failed=false;
    if (actors) actors->stream(camera.eye);
    buildLevel(level);restoreHidden();
    restored=true;
    notify(request=="respawn" ? "Respawned" : "Game loaded");
}

void Preview::updateRules() {
    if (mode==Editing) return;
    // The working actor level is a copy. Keep the player and in-flight events intact.
    if(currentRoom==world.entry) {
        if(!actors)startActors();
        else {
            actors->level.rules=scene.rules;
            actors->subscribe(scene,library);
            if(actors->radius) {
                actors->rebuildObjects(scene,library,isPaused()?pausedPlayer.eye:camera.eye);
                if(isPlaying())buildLevel(actors->level);
            }
        }
    }
    if (world.rooms.contains(world.entry)) world.rooms[world.entry].rules=scene.rules;
}

void Preview::startActors() {
    actors.reset();
    const auto &base=visibleScene();
    if (!actors.emplace().start(base,library)) { actors.reset(); return; }
    actors->stream(camera.eye);
    buildLevel(actors->level);
}

void Preview::stepActors(double dt) {
    const int riding=actors->level.objectIndex(state.room.ride);
    const auto old=riding>=0 ? actors->level.objects[riding].position : QPointF();
    actors->advance(dt,camera.eye);
    if(riding>=0) {
        const auto next=camera.eye+actors->level.objects[riding].position-old;
        if(walkable(next)) camera.eye=next;
    }
    QList<QUuid> finished;
    for(auto i=actors->motion.cbegin();i!=actors->motion.cend();++i)
        if(i->finished()) finished<<i.key();
    if (actors->stream(camera.eye)) {
        buildLevel(actors->level);
        actors->renderDirty.clear();
    } else syncActors();
    for(auto id:finished)actors->motion.remove(id);
}

void Preview::collisions() {
    if (!previewError.isEmpty()) return;
    auto &room=*actors;
    QSet<QString> now;
    const int dt=sensorDelta;
    sensorDelta=0;
    for(auto &l:room.latches)l.wait=qMax(0,l.wait-dt);
    auto active=[&](QUuid id) {
        const int i=room.indices.value(id,-1);
        if(i<0 || room.destroyed.contains(id) || openTargets.contains(id))return -1;
        const auto &e=room.level.objects.at(i).event;
        return e.remove && completed.value(currentRoom).contains(e.id)?-1:i;
    };
    std::optional<double> playerGround;
    QHash<QPair<int,int>,bool> overlaps;
    auto bounds=[&](int k,Vector &low,Vector &high) {
        if(k<0) {
            if(!playerGround)playerGround=state.room.gravity?state.room.feet:room.level.ground(camera.eye);
            const auto ground=*playerGround;
            low={float(camera.eye.x()-.25),float(ground),float(camera.eye.y()-.25)};
            high={float(camera.eye.x()+.25),float(ground+1.4),float(camera.eye.y()+.25)};
            return HitBox{1,255};
        }
        const auto &obj=room.level.objects.at(k);
        if(state.room.boxes.contains(obj.id)) {
            const auto box=state.room.boxes.value(obj.id);
            low={float(obj.position.x()-box.width/2),float(obj.height+box.offset),float(obj.position.y()-box.depth/2)};
            high={float(low.x+box.width),float(low.y+box.height),float(low.z+box.depth)};
            return box;
        }
        auto ent=editorLevel()->getEntity(k);
        low=ent->aabb_min;high=ent->aabb_max;
        return HitBox{};
    };
    auto intersects=[&](int i,int j) {
        const QPair<int,int> pair{i,j};
        const auto found=overlaps.constFind(pair);
        if(found!=overlaps.cend())return found.value();
        Vector a,b,c,d;
        const auto left=bounds(i,a,b);
        const bool far=j<0 && (a.x>float(camera.eye.x()+.25) || b.x<float(camera.eye.x()-.25) ||
                              a.z>float(camera.eye.y()+.25) || b.z<float(camera.eye.y()-.25));
        const bool hit=!far && left.meets(bounds(j,c,d)) &&
            a.x<=d.x && a.y<=d.y && a.z<=d.z && b.x>=c.x && b.y>=c.y && b.z>=c.z;
        if(!room.watches.isEmpty() && overlaps.size()<512)overlaps.insert(pair,hit);
        return hit;
    };
    const QList<QUuid> player{QUuid()};
    for(const auto &event:room.triggers) {
        const auto ids=event.section(':',1).split('|');
        const auto others=ids.size()==1?player:room.instances.value(QUuid(ids[1]));
        for(auto id:room.instances.value(QUuid(ids[0]))) {
            int i=active(id);
            if(i<0)continue;
            for(auto partner:others) {
                int j=active(partner);
                if((j<0 && !partner.isNull()) || !intersects(i,j))continue;
                const auto key=event+id.toString()+(j>=0?partner.toString():QString());
                now.insert(key);
                if(!room.contacts.contains(key))room.enqueue(event,id);
            }
        }
    }
    room.contacts=now;
    for(const auto &w:room.watches) {
        const auto &s=w.spec;
        const auto &k=s.kind;
        if(!s.cm && k!="contact" && k!="exit" && k!="stay" && w.other.isNull())continue;
        const auto others=w.other.isNull()?player:room.instances.value(w.other);
        for(auto id:room.instances.value(w.owner)) {
            const int i=active(id);
            if(i<0)continue;
            const auto &obj=room.level.objects.at(i);
            for(auto other:others) {
                const auto key=w.event+id.toString()+(other.isNull()?QString():other.toString());
                auto &l=room.latches[key];
                const int j=active(other);
                const auto delta=obj.position-camera.eye;
                const double distance2=QPointF::dotProduct(delta,delta);
                bool hit=false;
                if(!s.cm) hit=(j>=0 || other.isNull()) && intersects(i,j);
                else {
                    const double range=s.cm*.01+(l.inside?.05:0.);
                    hit=distance2<=range*range;
                    if(hit && s.angle) {
                        const double a=qDegreesToRadians(k=="look"?camera.heading:obj.angle+180.);
                        hit=QPointF::dotProduct(delta,{cos(a),sin(a)})>=sqrt(distance2)*cos(qDegreesToRadians(s.angle*.5))-1e-7 &&
                            navigation::clear(camera.eye,obj.position,room.obstacles,true);
                    }
                }
                bool fire=hit && !l.inside;
                if(k=="leave" || k=="lost" || k=="exit" || k=="separate")fire=!hit && l.inside;
                if(k=="hold" || k=="release") {
                    const bool pressed=hit && keys.contains(Qt::Key_E);
                    if(k=="release")fire=hit && l.inside && !pressed;
                    else {
                        const auto previous=l.elapsed;
                        l.elapsed=pressed?qMin(s.ms,previous+dt):0;
                        fire=previous<s.ms && l.elapsed>=s.ms;
                    }
                    hit=pressed;
                } else if(s.ms) {
                    l.elapsed=hit?l.elapsed+dt:0;
                    fire=hit && (!l.inside || l.elapsed>=s.ms);
                    if(fire)l.elapsed=0;
                }
                l.inside=hit;
                if(fire)room.fire(w,id,key);
            }
        }
    }
    // Drain only the current batch. Actions can enqueue new signals, open
    // dialogue or replace the room. Keep unconsumed edges for the next tick.
    if(room.pendingOverflow) {
        state.record("Object event limit reached");
        room.pendingOverflow=false;
    }
    int count=qMin(64,int(room.pending.size()));
    while(count-- && !room.pending.isEmpty() && ending.isEmpty() && state.dialogue.isEmpty() && state.room.panel.isEmpty()) {
        auto event=room.pending.takeFirst();
        instance=event.second;
        runRules(event.first);
        instance={};
        if(restored || !actors)return;
    }
}
