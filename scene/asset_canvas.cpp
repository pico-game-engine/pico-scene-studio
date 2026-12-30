#include "asset_workspace.hpp"
#include "mesh_operations.hpp"
#include "editor_view.hpp"
#include "pie_menu.hpp"
#include "canvas_panel.hpp"
#include <QApplication>
#include <QButtonGroup>
#include <QCheckBox>
#include <QComboBox>
#include <QContextMenuEvent>
#include <QDoubleSpinBox>
#include <QMouseEvent>
#include <QAction>
#include <QMenu>
#include <QPushButton>
#include <QRegion>
#include <QtMath>
#include <map>
#include <set>
#include <tuple>
#include <utility>

namespace author {
struct Canvas::Pane {
    EditorCamera camera{};
    EditorView renderer;
    // Keep the existing color, depth and pick buffers together. The mesh and
    // sets share Qt storage with the document until an edit detaches them.
    Mesh mesh;
    QSet<int> marks, isolation;
    QList<int> visible;
    qint64 textureKey = 0;
    ViewportShading shading{};
    bool grid = false, culling = false;
    QRect bounds;
    QQuaternion orientation;
    int kind = Perspective;
    std::optional<GizmoFrame> frame;
};
Canvas::Canvas(Workspace *workspace) : QWidget(workspace), w(*workspace) {
    setFocusPolicy(Qt::StrongFocus);
    setMinimumSize(260, 240);
    setObjectName("AssetCanvas");
    gizmo.apply = [this](int, const Object &o) {
        if (!before) return;
        auto &s = w.state;
        s.doc.mesh = before->doc.mesh;
        V pivot = s.doc.pivot.value_or(s.pick.center(s.doc.mesh));
        V translation(o.position.x(), o.height, o.position.y());
        if (w.snapStep > 0)
            for (int i = 0; i < 3; i++)
                translation[i] = std::round(translation[i] / w.snapStep) * w.snapStep;
        transform(s.doc.mesh, s.pick, w.linked->isChecked(), pivot, translation, o.orientation(),
                  V(o.scale[0], o.scale[1], o.scale[2]));
        update();
    };
}
void Canvas::fit(bool selection) {
    const auto &mesh = w.state.doc.mesh;
    Pick pick = w.currentPick();
    if (!selection || pick.items.isEmpty()) {
        pick = {};
        pick.all(mesh);
    }
    center = pick.center(mesh);
    double extent = 0;
    for (int k : pick.corners(mesh, false))
        extent = qMax(extent, double((mesh[k / 3].v[k % 3].p - center).length() * 2.6));
    if (extent > 0) span = qMax(.01, extent);
    if (mesh.isEmpty()) span = 3;
    imageActive = w.mode() == BillboardMode || (w.mode() == TextureMode && mesh.isEmpty());
    update();
}
void Canvas::fitActive() {
    if (!imageActive) return fit();
    zoom = 1;
    pan = {};
    update();
}
QPointF Canvas::viewAngles(int kind) const {
    switch (kind) {
    case Top:
        return {0, 90};
    case Bottom:
        return {0, -90};
    case Left:
        return {-90, 0};
    case Right:
        return {90, 0};
    case Front:
        return {0, 0};
    case Back:
        return {180, 0};
    case Isometric:
        return {45, 35.26438968};
    default:
        return {yaw, pitch};
    }
}
// A projected edge is linear in reciprocal depth in perspective. Use the
// same sample position, tolerance and interpolation for ink and picking.
static bool edgeVisible(const EditorCamera &cam, const EditorView &r, QPointF pixel,
                        float a, float b, double t, double tolerance) {
    const double z = cam.orthographic ? a*(1-t) + b*t : 1 / ((1-t)/a + t/b);
    return z <= r.depthAt(pixel.toPoint()) + tolerance;
}

static bool clipNear(V &a, V &b, float nearDepth) {
    if (a.z() < nearDepth && b.z() < nearDepth) return false;
    if (a.z() < nearDepth || b.z() < nearDepth) {
        V cut = a + (b-a)*((nearDepth-a.z())/(b.z()-a.z()));
        cut.setZ(nearDepth);
        if (a.z() < nearDepth) a = cut;
        else b = cut;
    }
    return true;
}

template<class Draw>
static void visibleSpans(const EditorCamera &cam, const EditorView &r, QPointF u, QPointF v,
                         float a, float b, double tolerance, bool xray, Draw draw) {
    const QPointF delta = v-u;
    double enter, leave;
    if (!cam.clipLine(u,delta,enter,leave)) return;
    if (xray) {
        draw(QLineF(u+enter*delta,u+leave*delta));
        return;
    }
    // Sample at most one pixel apart, and batch consecutive visible samples.
    const int count = qMax(1, qCeil((leave-enter)*qMax(std::abs(delta.x()),std::abs(delta.y()))));
    const double step = (leave-enter)/count;
    int first = -1;
    for (int i=0; i<=count; ++i) {
        const double t = enter + (i+.5)*step;
        if (i<count && edgeVisible(cam,r,u+t*delta,a,b,t,tolerance)) {
            if (first<0) first=i;
        } else if (first>=0) {
            draw(QLineF(u+(enter+first*step)*delta,u+(enter+i*step)*delta));
            first=-1;
        }
    }
}

void Canvas::drawModel(QPainter &p, QRect area, int index, int kind, const Mesh &m, const QImage &tex) {
    if (area.width() < 2 || area.height() < 2) return;
    if (!panes[index]) panes[index] = std::make_shared<Pane>();
    auto &pane = *panes[index];
    pane.bounds = area;
    pane.frame.reset();
    auto &r = pane.renderer;
    auto &s = w.state;
    pane.kind = kind;
    auto angles = viewAngles(kind);
    auto q = QQuaternion::fromEulerAngles(-angles.y(), angles.x(), 0);
    V forward = q.rotatedVector({0, 0, -1}), right = q.rotatedVector({1, 0, 0}), up = q.rotatedVector({0, 1, 0});
    float size = span * qMax(1., double(area.height()) / area.width());
    const EditorCamera cam = {center - forward * size * 1.35, right,     up,          forward, area.size(),
           kind ? size : 1.f / 1.35f,      kind != 0, size * .001f};
    auto project = [&](V pt) { return cam.project(cam.toView(pt)); };
    const bool shaping = w.showingShape();
    const auto &pick = shaping && w.shape->error.isEmpty() ? w.shape->result : w.currentPick();
    auto selected = pick.faces(m);
    p.save();
    p.setClipRect(area);
    p.translate(area.topLeft());
    float unit = std::pow(10., std::round(std::log10(span / 24)));
    const bool grid = w.grid->isChecked(), cull = w.culling->isChecked();
    const auto isolation = w.mode()==ModelMode ? s.isolation : QSet<int>{};
    QSet<int> marks;
    if (w.mode()==AnimationMode) {
        if (s.part>0)
            for (int i=0; i<m.size(); ++i)
                if (m[i].owner==s.part) marks.insert(i);
    } else if (w.mode()==ModelMode && pick.mode!=Model && pick.mode<Edges) marks=selected;

    // A format conversion can create a new QImage on every paint. Track the
    // source revision so unchanged textured meshes also reuse the raster.
    const auto textureKey = tex.isNull() ? 0 : s.doc.texture.cacheKey();
    const bool reuse = pane.camera==cam && pane.mesh.isSharedWith(m) &&
        pane.shading==shading && pane.grid==grid && pane.culling==cull &&
        pane.isolation==isolation && pane.marks==marks && pane.textureKey==textureKey;
    if (!reuse) {
        pane.camera=cam;
        pane.mesh=m;
        pane.shading=shading;
        pane.grid=grid;
        pane.culling=cull;
        pane.isolation=isolation;
        pane.marks=marks;
        pane.textureKey=textureKey;
        r.beginAsset(cam, shading, grid ? unit : 0);
        pane.visible.clear();
        pane.visible.reserve(m.size());
        for (int i=0; i<m.size(); ++i) {
            if (!isolation.isEmpty() && !isolation.contains(i)) continue;
            const auto &t=m[i];
            V a=t.v[0].p, b=t.v[1].p, c=t.v[2].p;
            if (cull && V::dotProduct(t.normal(),cam.orthographic ? -forward : cam.eye-a)<=0) continue;
            float uv[6];
            for (int j=0; j<3; ++j) {
                uv[j*2]=t.v[j].uv.x();
                uv[j*2+1]=t.v[j].uv.y();
            }
            pane.visible.append(i);
            r.assetFace(i,a,b,c,uv,t.color,tex,marks.contains(i));
        }
        r.finishWireframe();
    }
    p.drawImage(0,0,r.image());
    if (w.mode()==ModelMode && pick.mode<Edges) r.paintSelection(p,r.image().rect(),selected,true);
    if (w.mode()==AnimationMode && s.part>0) r.paintSelection(p,r.image().rect(),marks,true);
    p.setRenderHint(QPainter::Antialiasing);
    // A vertex can occur in many triangle corners, including UV seams.
    // Merge only the display records. Picking still uses the original IDs.
    struct Marker { QPointF pixel; int selected=-1; };
    using Position=std::tuple<float,float,float>;
    auto position=[](V v) { return Position{v.x(),v.y(),v.z()}; };
    std::map<Position,Marker> markers;
    std::set<std::pair<Position,Position>> markedEdges;
    QList<QLineF> lines;
    const bool vertices=pick.mode==Vertices || w.pickVertex->isChecked();
    QList<QPair<QLineF,QColor>> findings;
    QList<QPointF> duplicateMarkers;
    const bool diagnostics = w.mode()==ModelMode && w.diagnostics->isChecked() && !s.generating();
    const bool normals = w.normals->isChecked(), lengths = w.lengths->isChecked();
    const bool xray = w.xray->isChecked();
    for (int i : std::as_const(pane.visible)) {
        const auto &t=m[i];
        const bool chosen=selected.contains(i);
        const bool edges=t.wire || pick.mode==Edges || (chosen && pick.mode!=Model && pick.mode!=Vertices);
        if (!vertices && !edges && !normals && !diagnostics && !(lengths && chosen)) continue;
        V view[3];
        for (int j=0;j<3;++j) view[j]=cam.toView(t.v[j].p);
        if (normals) {
            V mid=(t.v[0].p+t.v[1].p+t.v[2].p)/3;
            V start=cam.toView(mid), end=cam.toView(mid+t.normal()*size*.07);
            if (clipNear(start,end,cam.nearDepth)) {
                p.setPen(QPen(QColor("#50e4ff"),1.4));
                p.drawLine(cam.project(start),cam.project(end));
            }
        }
        for (int j=0;j<3;++j) {
            auto a=t.v[j].p, b=t.v[(j+1)%3].p;
            const bool corner = pick.mode==Vertices || pick.mode==Edges;
            const bool marked = corner ? pick.items.contains(i*3+j) : chosen && pick.mode!=Model;
            V start=view[j], end=view[(j+1)%3];
            if (vertices && start.z()>=cam.nearDepth) {
                const auto pixel=cam.project(start);
                if (xray || start.z()<=r.depthAt(pixel.toPoint())+span*.01) {
                    auto &marker=markers.try_emplace(position(a),Marker{pixel}).first->second;
                    if (marked && marker.selected<0) marker.selected=i*3+j;
                }
            }
            if (!(edges || diagnostics || (lengths && chosen)) || !clipNear(start,end,cam.nearDepth)) continue;
            const auto u=cam.project(start), v=cam.project(end);
            if (diagnostics) {
                const auto &report=w.report;
                if (j==0 && (report.duplicates.contains(i) || report.degenerate.contains(i))) {
                    auto mid=cam.toView((a+b+t.v[2].p)/3);
                    if (mid.z()>=cam.nearDepth) duplicateMarkers << cam.project(mid);
                }
                QColor issue;
                if (report.boundary.contains(3*i+j) || report.nonManifold.contains(3*i+j)) issue=QColor("#ff4040");
                else if (report.degenerate.contains(i) || report.duplicates.contains(i)) issue=QColor("#ff60db");
                else if (report.inverted.contains(i)) issue=QColor("#ff8b20");
                else if (report.detached.contains(i)) issue=QColor("#42eaff");
                if (issue.isValid()) findings.append({QLineF(u,v),issue});
            }
            if (edges) {
                const bool highlight=marked && pick.mode==Edges;
                bool draw=true;
                if (highlight) {
                    auto first=position(a),last=position(b);
                    if (first>last) std::swap(first,last);
                    draw=markedEdges.emplace(first,last).second;
                } else p.setPen(QPen(marked ? QColor("#ffc24a") : QColor("#446679"),marked ? 2 : 1));
                if (draw) visibleSpans(cam,r,u,v,start.z(),end.z(),span*.01,xray,[&](QLineF line) {
                    if (highlight) lines.append(line);
                    else p.drawLine(line);
                });
            }
            if (lengths && chosen && (xray || edgeVisible(cam,r,(u+v)*.5,start.z(),end.z(),.5,span*.01))) {
                p.setPen(Qt::white);
                p.drawText((u+v)*.5,QString::number((b-a).length(),'g',3));
            }
        }
    }
    if (!lines.isEmpty()) {
        p.setPen(QPen(QColor("#142331"),5,Qt::SolidLine,Qt::RoundCap));
        p.drawLines(lines);
        p.setPen(QPen(QColor("#ffd061"),3,Qt::SolidLine,Qt::RoundCap));
        p.drawLines(lines);
    }
    if (!markers.empty()) {
        // Rasterize each marker style once at the display scale. Draw the
        // selected layer last in case two points project to the same pixel.
        for (bool selectedLayer:{false,true}) {
            const auto scale=p.device()->devicePixelRatioF();
            const int side=qCeil(14*scale);
            QImage stamp(side,side,QImage::Format_ARGB32_Premultiplied);
            stamp.setDevicePixelRatio(scale);
            stamp.fill(Qt::transparent);
            QPainter ink(&stamp);
            ink.setRenderHint(QPainter::Antialiasing);
            ink.setPen(QPen(QColor("#142331"),selectedLayer?2:1));
            ink.setBrush(selectedLayer ? QColor("#ffd061") : QColor("#d4edf3"));
            const int radius=selectedLayer?5:4;
            ink.drawEllipse(QPointF(7,7),radius,radius);
            ink.end();
            p.setPen(Qt::white);
            for (const auto &[key,marker]:markers) {
                if ((marker.selected>=0)!=selectedLayer) continue;
                p.drawImage(marker.pixel-QPointF(7,7),stamp);
                if (selectedLayer && w.vertexInfo->isChecked()) {
                    auto [x,y,z]=key;
                    p.drawText(marker.pixel+QPointF(6,-6),
                        QString("#%4 (%1, %2, %3)").arg(x,0,'g',4).arg(y,0,'g',4).arg(z,0,'g',4).arg(marker.selected));
                }
            }
        }
    }
    for (const auto &finding:findings) {
        p.setPen(QPen(finding.second,2.5));
        p.drawLine(finding.first);
    }
    if (!duplicateMarkers.isEmpty()) {
        p.setPen(QPen(QColor("#142331"),1.5));
        p.setBrush(QColor("#ff60db"));
        for (auto center:duplicateMarkers) p.drawEllipse(center,4,4);
    }
    if (shaping && !booleanTool(w.shape->tool) && !w.orbit->isChecked() && !w.panView->isChecked()) {
        auto focus = w.shape->target.center(s.doc.mesh);
        if (!selected.isEmpty() && w.shape->error.isEmpty()) focus = pick.center(m);
        if (cam.toView(focus).z() >= cam.nearDepth) {
            p.save();
            p.translate(project(focus));
            const QColor accent(w.shape->error.isEmpty() ? "#74f0bf" : "#ff876b");
            p.setPen(QPen(accent, 2));
            p.setBrush(QColor("#162a31"));
            p.drawEllipse(QPointF(), 14, 14);
            p.setPen(QPen(accent, 2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            p.drawLine(0,-8,0,8);
            p.drawPolyline(QPolygonF{{-4,-4},{0,-8},{4,-4}});
            p.drawPolyline(QPolygonF{{-4,4},{0,8},{4,4}});
            p.restore();
        }
    }
    if (!selected.isEmpty() && w.mode() == ModelMode && w.tools->checkedId() > 0 && !w.orbit->isChecked() &&
        !w.panView->isChecked()) {
        V pivot = s.doc.pivot.value_or(pick.center(m));
        V pos = cam.toView(pivot);
        if (pos.z() >= cam.nearDepth) {
            GizmoFrame frame{cam.project(pos), {}, {}, {}, cam.unitsPerPixel(pos.z()), right, up};
            frame.viewport = QRect(QPoint(), area.size());
            frame.forward = forward;
            if (!kind) {
                frame.perspectiveDepth = pos.z();
                frame.perspectiveOffset = (frame.pivot - frame.viewport.center()) / area.height();
            }
            auto guide = [&](V axis) {
                auto v = frame.projectAxis(axis);
                double n = hypot(v.x(), v.y());
                return n < .04 ? QPointF() : v / n;
            };
            frame.x = guide({1, 0, 0});
            frame.y = guide({0, 1, 0});
            frame.z = guide({0, 0, 1});
            pane.frame = frame;
            gizmo.paint(p, frame);
        }
    }
    // The scene gizmo takes +X forward, +Z right. This camera uses -Z forward, +X right.
    pane.orientation = QQuaternion::fromAxisAndAngle(0, 1, 0, -90) * q.conjugated();
    if (gesture == Orbit && index == activePane) {
        p.setPen(QPen(QColor("#123429"), 1.5));
        p.setBrush(QColor("#63edb0"));
        p.drawEllipse(QRect(QPoint(), area.size()).center(), 4, 4);
    }
    if (w.orientation->isChecked() && (view != Quad || kind == Perspective))
        drawOrientation(p, {double(area.width() - 49), 49}, pane.orientation);
    if (view == Quad) {
        p.setPen(QColor("#b2cdd8"));
        p.drawText(12, index == 0 && w.mode() != TextureMode ? 53 : 21,
                   QStringList{"Perspective", "Orthographic", "Top", "Left", "Front"}[kind]);
    }
    if (m.isEmpty() && w.state.generating())
        p.drawText(QRect(QPoint(), area.size()), Qt::AlignCenter, "Choose a generator or preset · Ctrl+F to search");
    p.restore();
}
QImage &Canvas::image() {
    auto &s = w.state;
    if (w.mode() == BillboardMode && !s.doc.sheet.frames.isEmpty())
        return s.doc.sheet.frames[s.frame * s.doc.sheet.views + s.direction];
    return s.doc.texture;
}
void Canvas::drawPixels(QPainter &p, QRect area) {
    pixels = {};
    p.save();
    p.setClipRect(area);
    imageArea = area;
    const bool uvOnly = w.mode() == TextureMode && w.state.doc.mapped && image().isNull();
    if ((w.mode() == BillboardMode && w.state.doc.sheet.frames.isEmpty()) || (!uvOnly && image().isNull())) {
        p.setPen(Qt::white);
        p.drawText(area.adjusted(6, 0, -6, 0), Qt::AlignCenter | Qt::TextWordWrap,
                   w.mode() == BillboardMode ? "New Billboard or Bake from Model" : "New Texture or Import image…");
        p.restore();
        return;
    }
    const QSize img = uvOnly ? w.textureSize->currentData().toSize() : image().size();
    double scale = zoom * qMax(.1, qMin((area.width() - 32.) / img.width(), (area.height() - 32.) / img.height()));
    pixels = QRectF(QPointF(), QSizeF(img) * scale);
    pixels.moveCenter(area.center() + pan);
    auto point = [&](double x, double y) { return pixels.topLeft() + QPointF(x, y) * scale; };
    // RGB565 is opaque. Only empty maps and masked billboard frames need backing.
    if (uvOnly || w.mode() == BillboardMode) {
        p.fillRect(pixels, QColor("#5d6b73"));
        for (int y = 0; y < img.height(); y++)
            for (int x = y % 2; x < img.width(); x += 2)
                p.fillRect(QRectF(point(x, y), point(x + 1, y + 1)), QColor("#48575e"));
    }
    if (!uvOnly) p.drawImage(pixels, image());
    if (w.grid->isChecked() && scale >= 6) {
        p.setPen(QColor(0, 0, 0, 65));
        for (int x = 0; x <= img.width(); x++)
            p.drawLine(point(x, 0), point(x, img.height()));
        for (int y = 0; y <= img.height(); y++)
            p.drawLine(point(0, y), point(img.width(), y));
    }
    if (w.mode() == TextureMode && w.uvOverlay->isChecked()) {
        const auto &m = w.state.doc.mesh; // Writable indexing detaches the cached 3D mesh.
        const auto &pick = w.currentPick();
        const auto ids = pick.faces(m);
        auto at = [&](int k) {
            const auto uv = m[k / 3].v[k % 3].uv;
            return point(uv.x() * img.width(), uv.y() * img.height());
        };
        for (int pass = 0; pass < 2; pass++) {
            if (pass && ids.isEmpty()) break;
            p.setPen(QPen(pass ? QColor("#ffb833") : QColor(50, 173, 226, 150), pass ? 2 : 1));
            for (int i = 0; i < m.size(); i++)
                if (ids.contains(i) == bool(pass)) {
                    const QPointF polygon[] = {at(i * 3), at(i * 3 + 1), at(i * 3 + 2)};
                    p.drawPolygon(polygon, 3);
                }
        }
        auto edge = [&](int k) { p.drawLine(at(k), at(k / 3 * 3 + (k + 1) % 3)); };
        p.setPen(QPen(QColor("#ff6684"), 2, Qt::DashLine));
        for (int k : w.state.seams) edge(k);
        p.setPen(QPen(QColor("#ffe998"), 3));
        if (pick.mode == Edges)
            for (int k : pick.items) edge(k);
        if (pick.mode == Vertices)
            for (int k : pick.items) p.drawEllipse(at(k), 3, 3);
        p.setPen(QPen(QColor("#ec62ff"), 2));
        for (int k : w.state.pins) p.drawRect(QRectF(at(k) - QPointF(3,3), QSizeF(6,6)));
    }
    p.restore();
}
void Canvas::paintEvent(QPaintEvent *) {
    QPainter p(this);
    p.fillRect(rect(), QColor("#30383c"));
    const bool pixelsOnly = w.mode() == BillboardMode || (w.mode() == TextureMode && w.state.doc.mesh.isEmpty());
    const int paneCount = pixelsOnly ? 0 : (view == Quad ? 4 : 1);
    for (int i = 0; i < int(panes.size()); ++i) {
        // A drag still needs its original pane until stopGesture schedules the next paint.
        if (i >= paneCount && (gesture == Idle || i != activePane))
            panes[i].reset();
        else if (panes[i])
            panes[i]->bounds = {};
    }
    pixels = {};
    imageArea = {};
    QRect area = rect();
    if (w.mode() == TextureMode) {
        area.adjust(0, 38, 0, -56);
        QRegion freeColumns(area);
        for (auto *panel : {w.toolsPanel, w.inspector}) {
            if (!panel->isExpandedOverlay()) continue;
            const QRect bounds(mapFromGlobal(panel->mapToGlobal(QPoint())), panel->size());
            if (area.intersects(bounds))
                freeColumns -= QRect(bounds.left(), area.top(), bounds.width(), area.height());
        }
        // A floating panel can divide the canvas into separate usable columns.
        QRect widest, next;
        for (QRect gap : freeColumns) {
            if (gap.width() > widest.width()) std::swap(widest, gap);
            if (gap.width() > next.width()) next = gap;
        }
        if (widest.width() >= 96) area = widest;
        if (w.state.doc.mesh.isEmpty()) {
            drawPixels(p, area);
            return;
        }
        QRect texture = area;
        if (next.width() > area.width() / 2) {
            texture = next;
            if (texture.left() > area.left()) std::swap(texture, area);
        } else if (area.height() > area.width() * 1.5) {
            texture.setBottom(area.center().y());
            area.setTop(texture.bottom() + 2);
        } else {
            texture.setRight(area.center().x());
            area.setLeft(texture.right() + 2);
        }
        drawPixels(p, texture);
    } else if (w.mode() == BillboardMode || view == Quad) {
        for (auto *panel : {w.toolsPanel, w.inspector}) {
            if (!panel->isExpandedOverlay()) continue;
            QRect bounds(mapFromGlobal(panel->mapToGlobal(QPoint())), panel->size());
            if (bounds.left() < 20 && bounds.right() < width() / 2) area.setLeft(bounds.right() + 1);
            if (bounds.right() > width() - 20 && bounds.left() > width() / 2) area.setRight(bounds.left() - 1);
        }
        area.adjust(0, 38, 0, -56);
        if (w.mode() == BillboardMode) {
            drawPixels(p, area);
            return;
        }
    }
    auto &doc = w.state.doc;
    auto m = w.mode() == AnimationMode ? doc.posed(w.state.pose)
           : w.showingShape() && w.shape->error.isEmpty() ? w.shape->mesh : doc.mesh;
    QImage tex;
    if (shading==ViewportShading::Textured || shading==ViewportShading::TexturedEdges) {
        if (convertedKey != doc.texture.cacheKey()) {
            convertedTexture = doc.texture.convertToFormat(QImage::Format_RGB16);
            convertedKey = doc.texture.cacheKey();
        }
        tex = convertedTexture;
    }
    if (view == Quad) {
        for (int i = 0; i < 4; i++) {
            int x = area.width() / 2, y = area.height() / 2;
            drawModel(p, QRect(area.left() + i % 2 * x, area.top() + i / 2 * y, x - 1, y - 1), i, (i + 2) % 5, m,
                      tex);
        }
    } else
        drawModel(p, area, 0, view, m, tex);
}
QPoint Canvas::pixel(QPointF p) {
    auto offset = p - pixels.topLeft();
    auto &img = image();
    return {qFloor(offset.x() * img.width() / pixels.width()), qFloor(offset.y() * img.height() / pixels.height())};
}
void Canvas::stroke(QPoint pt, bool erase) {
    auto &img = image();
    if (!img.valid(pt)) return;
    auto mode = w.paintTool();
    bool mask = w.mode() == BillboardMode;
    QRgb c = mask ? unpack332(pack332(w.ink)) : unpack565(pack565(w.ink));
    if (erase || mode == "Eraser") c = mask ? 0 : qRgb(255, 255, 255);
    if (mode == "Picker" && !erase) {
        w.chooseColor(img.pixel(pt));
        return;
    }
    if (mode == "Fill" && !erase) {
        auto old = img.pixel(pt);
        if (old == c) return;
        QList<QPoint> todo{pt};
        while (!todo.isEmpty()) {
            auto p = todo.takeLast();
            if (!img.valid(p) || img.pixel(p) != old) continue;
            img.setPixel(p, c);
            for (auto delta : {QPoint(1, 0), QPoint(-1, 0), QPoint(0, 1), QPoint(0, -1)})
                todo << p + delta;
        }
    } else {
        bool shape = !erase && (mode == "Line" || mode == "Rectangle");
        if (shape)
            img = mask ? before->doc.sheet.frames[w.state.frame * w.state.doc.sheet.views + w.state.direction]
                       : before->doc.texture;
        QPainter p(&img);
        p.setCompositionMode(QPainter::CompositionMode_Source);
        p.setPen(QPen(QColor::fromRgba(c), mode == "Brush" ? w.brushSize->value() : 1, Qt::SolidLine, Qt::SquareCap));
        if (shape && mode == "Rectangle")
            p.drawRect(QRect(firstPixel, pt).normalized().adjusted(0, 0, -1, -1));
        else
            p.drawLine(shape ? firstPixel : previous, pt);
    }
    previous = pt;
    update();
}
void Canvas::pickUV(QMouseEvent *e) {
    const auto &mesh = w.state.doc.mesh;
    if (!w.state.doc.mapped) {
        w.message("Choose Project UVs first.");
        return;
    }
    const int tool = w.uvTool->currentIndex();
    const auto mode = tool == 2 ? Vertices : tool == 3 ? Edges : Triangles;
    auto &pick = w.currentPick();
    const auto prior = pick.faces(mesh);
    const auto pos = e->position();
    int hit = -1;
    double best = 9;
    // Prefer the triangle picked in 3D when several faces share a pattern.
    for (int i = 0; i < mesh.size(); ++i) {
        QPointF tri[3];
        for (int j = 0; j < 3; ++j) {
            auto uv = mesh[i].v[j].uv;
            tri[j] = pixels.topLeft() + QPointF(uv.x() * pixels.width(), uv.y() * pixels.height());
        }
        if (mode == Triangles) {
            if (!QPolygonF{tri[0], tri[1], tri[2]}.containsPoint(pos, Qt::OddEvenFill)) continue;
            if (hit < 0 || prior.contains(i)) hit = i;
            if (prior.contains(i)) break;
        } else {
            for (int j = 0; j < 3; ++j) {
                const auto ab = tri[(j + 1) % 3] - tri[j];
                const double t = mode == Vertices ? 0 : qBound(0., QPointF::dotProduct(pos - tri[j], ab)
                                                            / qMax(1e-12, QPointF::dotProduct(ab, ab)), 1.);
                const double distance = QLineF(tri[j] + t * ab, pos).length();
                if (distance < best || (distance == best && prior.contains(i))) {
                    hit = 3 * i + j;
                    best = distance;
                }
            }
        }
    }
    const bool toggle = e->modifiers() & (Qt::ShiftModifier | Qt::ControlModifier);
    if (pick.mode != mode || (hit < 0 && !toggle)) pick = {mode, {}};
    if (hit >= 0) {
        const auto group = tool == 4 ? uvIsland(mesh, hit, w.state.seams) : QSet<int>{hit};
        if (toggle && pick.items.contains(hit)) pick.items.subtract(group);
        else if (toggle) pick.items.unite(group);
        else if (!pick.items.contains(group)) pick.items = group;
        if (pick.items.contains(hit)) {
            before = w.state;
            gesture = MoveUV;
        }
    }
    w.updateUi();
}
void Canvas::dragUV(QPointF position) {
    const auto delta = position - start;
    w.state.doc = before->doc;
    if (!pixels.isEmpty() && delta.manhattanLength() >= QApplication::startDragDistance()) {
        UVEdit edit;
        edit.u = delta.x() / pixels.width();
        edit.v = delta.y() / pixels.height();
        edit.pins = w.state.pins;
        try {
            applyUVEdit(w.state.doc, w.currentPick(), edit);
        } catch (const QString &error) {
            w.message("Blocked · " + error);
        }
    }
    update();
}
void Canvas::mousePressEvent(QMouseEvent *e) {
    if (gesture != Idle) return;
    setFocus();
    start = previous = e->pos();
    lastPosition = e->position();
    dragButton = e->button();
    snapAxis = 0;
    // A zoomed texture can extend beyond its pane. Keep the 3D half pickable.
    if (imageArea.contains(start)) {
        imageActive = !w.orbit->isChecked();
        if (e->button() == Qt::MiddleButton || (e->button() == Qt::LeftButton && w.panView->isChecked())) {
            setCursor(Qt::ClosedHandCursor);
            gesture = PanImage;
            return;
        }
        if (dragButton == Qt::LeftButton && w.orbit->isChecked()) return;
        if (dragButton == Qt::LeftButton && w.mode() == TextureMode && w.uvTool->currentIndex()) {
            if (!pixels.isEmpty()) pickUV(e);
            else w.message("Choose Project UVs first.");
            return;
        }
        if (!pixels.contains(start)) return;
        if (image().isNull()) {
            w.message("UV map only. Choose New Texture or Import image… to paint.");
            return;
        }
        w.playback.stop();
        w.updateUi();
        firstPixel = previous = pixel(start);
        if (w.paintTool() == "Picker" && e->button() == Qt::LeftButton) {
            stroke(firstPixel, false);
            return;
        }
        before = w.state;
        gesture = Paint;
        stroke(firstPixel, e->button() == Qt::RightButton);
        return;
    }
    for (int i = 0; i < 4; i++)
        if (panes[i] && panes[i]->bounds.contains(start)) {
            imageActive = false;
            activePane = i;
            auto &pane = *panes[i];
            auto local = start - pane.bounds.topLeft();
            const bool free = view != Quad || pane.kind == Perspective;
            const auto offset = local - QPoint(pane.bounds.width() - 49, 49);
            bool compass = free && w.orientation->isChecked() && QPointF::dotProduct(offset, offset) <= 42 * 42;
            if (dragButton == Qt::RightButton || (dragButton == Qt::LeftButton && compass)) {
                // A click opens the wheel or snaps to an axis. A drag must not do either.
                if (dragButton == Qt::LeftButton) snapAxis = orientationAxisAt(offset, pane.orientation);
                gesture = PendingOrbit;
                return;
            }
            if (dragButton == Qt::MiddleButton ||
                (dragButton == Qt::LeftButton && (w.orbit->isChecked() || w.panView->isChecked()))) {
                const bool middle = dragButton == Qt::MiddleButton;
                if (middle && e->modifiers().testFlags(Qt::ShiftModifier | Qt::ControlModifier)) {
                    gesture = Zoom;
                    zoomAnchor = anchorAt(i, e->position());
                } else {
                    const bool orbit = middle ? e->modifiers().testFlag(Qt::ShiftModifier) : w.orbit->isChecked();
                    if (orbit && !free) activePane = 3;
                    gesture = orbit ? Orbit : Pan;
                }
                setCursor(gesture == Zoom ? Qt::SizeVerCursor : Qt::ClosedHandCursor);
                update();
                return;
            }
            if (dragButton != Qt::LeftButton) return;
            if (w.showingShape()) {
                if (booleanTool(w.shape->tool)) return;
                gesture = Shape;
                shapeMoved = false;
                initialAmount = w.amount->value();
                const auto depth = pane.camera.toView(w.state.pick.center(w.state.doc.mesh)).z();
                dragScale = w.shape->tool=="Decimate" ? .5 : pane.camera.unitsPerPixel(qMax(depth, pane.camera.nearDepth));
                setCursor(Qt::SizeVerCursor);
                return;
            }
            if (!w.pickVertex->isChecked() && pane.frame && gizmo.press(*pane.frame, 0, Object{}, local)) {
                gesture = Handle;
                before = w.state;
                return;
            }
            auto &s = w.state;
            auto &m = s.doc.mesh;
            auto &cam = pane.camera;
            auto &pick = w.currentPick();
            int face = pane.renderer.pick(local), corner = 0;
            const bool targeting=w.pickVertex->isChecked();
            if (w.mode() == TextureMode && pick.mode >= Edges) pick = {Triangles, {}};
            if (targeting || pick.mode >= Edges) {
                face = -1;
                float best = 12;
                for (int k = 0; k < m.size() * 3; k++) {
                    if (w.mode() == ModelMode && !s.isolation.isEmpty() && !s.isolation.contains(k / 3)) continue;
                    const auto &faceData = m.at(k / 3);
                    V a = cam.toView(faceData.v[k % 3].p), b = cam.toView(faceData.v[(k + 1) % 3].p);
                    if (targeting || pick.mode==Vertices) {
                        if (a.z()<cam.nearDepth) continue;
                        b=a;
                    } else if (!clipNear(a,b,cam.nearDepth)) continue;
                    QPointF u = cam.project(a), ab = cam.project(b) - u;
                    double t =
                        targeting || pick.mode == Vertices
                            ? 0
                            : qBound(0., QPointF::dotProduct(local - u, ab) / qMax(1e-8, QPointF::dotProduct(ab, ab)),
                                     1.);
                    auto p = u + t * ab;
                    float dist = QLineF(p, local).length();
                    if (dist >= best) continue;
                    if (!w.xray->isChecked() && !edgeVisible(cam,pane.renderer,p,a.z(),b.z(),t,span*.01)) continue;
                    best = dist;
                    face = k / 3;
                    corner = k % 3;
                }
            }
            if (targeting) {
                if (face<0) { w.message("Click a visible vertex or press Esc."); return; }
                w.precisionValue->setValue(face*3+corner);
                w.pickVertex->setChecked(false);
                w.message("Target vertex selected. Choose Apply precision to snap.");
                return;
            }
            pick.select(m, face, corner, e->modifiers() & (Qt::ControlModifier | Qt::ShiftModifier));
            w.updateUi();
            return;
        }
}
V Canvas::anchorAt(int i, QPointF position) const {
    const auto &pane = *panes[i];
    const auto &cam = pane.camera;
    auto local = position - pane.bounds.topLeft();
    float depth = pane.renderer.depthAt(local.toPoint());
    if (!std::isfinite(depth)) depth = cam.toView(center).z();
    return cam.eye + cam.offsetAt(local, depth);
}
void Canvas::zoomAt(double factor, V anchor) {
    double old = span;
    span = qBound(.0001, span * factor, 1e7);
    center += (anchor - center) * (1 - span / old);
    update();
}
void Canvas::navigate(QPointF position) {
    auto delta = position - lastPosition;
    if (delta.isNull()) return;
    if (gesture == PendingOrbit) {
        if (delta.manhattanLength() < QApplication::startDragDistance()) return;
        if (view == Quad) activePane = 3;
        gesture = Orbit;
        setCursor(Qt::ClosedHandCursor);
    }
    if (gesture == Orbit) {
        // Leave an aligned single view at its current angle. The three
        // drafting views in Quad stay aligned while the fourth rotates.
        if (view != Quad && view != Perspective && view != Orthographic) {
            auto angles = viewAngles(view);
            yaw = angles.x();
            pitch = angles.y();
            w.camera->setCurrentIndex(Orthographic);
        }
        // Scene heading and pitch describe the look direction. The asset
        // stores the inverse rotation of the camera around its target.
        yaw = std::remainder(yaw + delta.x() * .3, 360.);
        pitch = qBound(-90., pitch - delta.y() * .3, 90.);
    } else if (gesture == Pan) {
        const auto &c = panes[activePane]->camera;
        center += (c.up * delta.y() - c.right * delta.x()) * c.unitsPerPixel(c.toView(center).z());
    } else if (gesture == PanImage)
        pan += delta;
    else if (gesture == Zoom)
        zoomAt(std::exp(qBound(-2., delta.y() * .012, 2.)), zoomAnchor);
    lastPosition = position;
    update();
}
void Canvas::dragShape(QMouseEvent *event) {
    if (!w.showingShape()) return;
    const auto dy = start.y() - event->position().y();
    if (!shapeMoved && std::abs(dy) < 2) return;
    shapeMoved = true;
    const bool fine = event->modifiers().testFlag(Qt::ShiftModifier);
    double value = initialAmount + dy * dragScale * (fine ? .1 : 1.);
    if (!fine && w.shape->tool!="Decimate" && w.snapStep > 0) value = std::round(value/w.snapStep) * w.snapStep;
    w.amount->setValue(value);
}
void Canvas::mouseMoveEvent(QMouseEvent *e) {
    if (gesture == Idle) return;
    if (gesture == Shape) {
        dragShape(e);
        return;
    }
    if (gesture == MoveUV) {
        dragUV(e->position());
        return;
    }
    if (gesture == Paint) {
        if (!imageArea.contains(e->pos()) || pixels.isEmpty()) return;
        stroke(pixel(e->position()), dragButton == Qt::RightButton);
    } else if (gesture == Handle)
        gizmo.move(e->pos() - panes[activePane]->bounds.topLeft());
    else
        navigate(e->position());
}
void Canvas::stopGesture() {
    gesture = Idle;
    dragButton = Qt::NoButton;
    unsetCursor();
    update();
}
void Canvas::mouseDoubleClickEvent(QMouseEvent *e) {
    if (e->button() == Qt::MiddleButton && !before) {
        stopGesture();
        imageActive = imageArea.contains(e->pos());
        fitActive();
    } else
        QWidget::mouseDoubleClickEvent(e);
}
void Canvas::mouseReleaseEvent(QMouseEvent *e) {
    if (gesture == Idle || dragButton != e->button()) return;
    if (gesture == Shape) {
        dragShape(e);
        if (w.showingShape() && w.shape->queued) w.previewShape();
        stopGesture();
        if (shapeMoved && w.showingShape() && w.shape->error.isEmpty()) w.finishShape(true);
        return;
    }
    if (gesture == MoveUV) {
        dragUV(e->position());
        const bool changed = !w.state.doc.mesh.isSharedWith(before->doc.mesh);
        stopGesture();
        if (changed) w.record(std::move(*before));
        before.reset();
        if (changed) w.reportUVs();
        return;
    }
    if (gesture == Paint) {
        // Qt can coalesce the final move. Do not start a second flood fill.
        const bool erase = dragButton == Qt::RightButton;
        if (imageArea.contains(e->pos()) && !pixels.isEmpty() && (erase || w.paintTool() != "Fill")) {
            const auto end = pixel(e->position());
            if (end != previous) stroke(end, erase);
        }
        const auto &original = w.mode() == BillboardMode
            ? before->doc.sheet.frames.at(w.state.frame * before->doc.sheet.views + w.state.direction)
            : before->doc.texture;
        if (image() == original) {
            image() = original;
            before.reset();
        }
    } else if (gesture != Handle)
        navigate(e->position());
    const bool click = gesture == PendingOrbit;
    gizmo.release();
    stopGesture();
    if (before) {
        w.record(*before);
        before.reset();
    }
    if (click && e->button() == Qt::RightButton && w.mode() == ModelMode)
        pie(e->globalPosition().toPoint());
    else if (click && snapAxis) {
        auto angles = viewAngles(snapAxis == 1    ? Right
                                 : snapAxis == -1 ? Left
                                 : snapAxis == 2  ? Top
                                 : snapAxis == -2 ? Bottom
                                 : snapAxis == 3  ? Front
                                                  : Back);
        yaw = angles.x();
        pitch = angles.y();
        if (view != Quad) w.camera->setCurrentIndex(Orthographic);
    }
}
void Canvas::wheelEvent(QWheelEvent *e) {
    if (gesture != Idle) return;
    const double steps = e->pixelDelta().y() ? e->pixelDelta().y() / 100. : e->angleDelta().y() / 120.;
    if (!steps) return;
    if (w.mode() == BillboardMode || (w.mode() == TextureMode && imageArea.contains(e->position().toPoint()))) {
        imageActive = true;
        const double old = zoom;
        zoomBy(std::pow(.8, qBound(-8., steps, 8.)), true);
        pan += (e->position() - pixels.center()) * (1 - zoom / old);
        return;
    }
    for (int i = 0; i < 4; i++)
        if (panes[i] && panes[i]->bounds.contains(e->position().toPoint())) {
            imageActive = false;
            zoomAt(std::pow(1.25, qBound(-8., steps, 8.)), anchorAt(i, e->position()));
            return;
        }
}
void Canvas::zoomBy(double factor, bool image) {
    if (image) {
        zoom = qBound(.25, zoom * factor, 32.);
        update();
    } else
        zoomAt(1 / factor, center);
}
void Canvas::keyPressEvent(QKeyEvent *e) {
    if (w.shape && w.mode()==ModelMode && e->key()==Qt::Key_Escape) {
        w.finishShape(false);
        return;
    }
    if (gesture!=Idle) return;
    if (e->key() == Qt::Key_F && !e->modifiers()) {
        if (w.mode() == BillboardMode || w.state.doc.mesh.isEmpty())
            fitActive();
        else
            fit(true);
        return;
    }
    if (w.mode() == TextureMode && !e->modifiers() && e->key() >= Qt::Key_0 && e->key() <= Qt::Key_4) {
        w.uvTool->setCurrentIndex(e->key() - Qt::Key_0);
        return;
    }
    if (w.mode() != ModelMode) {
        QWidget::keyPressEvent(e);
        return;
    }
    if (w.showingShape() && (e->key()==Qt::Key_Return || e->key()==Qt::Key_Enter)) {
        w.finishShape(true);
        return;
    }
    if (w.state.generating() && e->matches(QKeySequence::Find)) {
        w.focusGenerators();
        return;
    }
    if (!w.state.generating() && !e->modifiers() && e->key()>=Qt::Key_0 && e->key()<=Qt::Key_4) {
        constexpr Selection modes[]{Model, Vertices, Edges, Quads, Triangles};
        w.selection->setCurrentIndex(modes[e->key()-Qt::Key_0]);
        return;
    }
    if (e->key()==Qt::Key_Menu || (e->key()==Qt::Key_F10 && e->modifiers()==Qt::ShiftModifier)) {
        if (!e->isAutoRepeat()) pie(mapToGlobal(rect().center()));
        return;
    }
    if (!w.state.generating() && QKeySequence(e->keyCombination())==QKeySequence("Ctrl+D")) {
        if (!e->isAutoRepeat()) w.meshActions.value("Duplicate")->trigger();
        return;
    }
    if (e->matches(QKeySequence::SelectAll)) {
        w.state.pick.all(w.state.doc.mesh);
        w.updateUi();
    } else {
        for (const auto &op : meshOperations) {
            if (!*op.key || (w.state.generating() && e->key()!=Qt::Key_Delete)) continue;
            if (QKeySequence(e->keyCombination()) == QKeySequence(op.key)) {
                if (!e->isAutoRepeat()) w.meshActions.value(op.name)->trigger();
                return;
            }
        }
        QWidget::keyPressEvent(e);
    }
}
void Canvas::contextMenuEvent(QContextMenuEvent *e) {
    // Mouse release already distinguishes a right click from an orbit drag.
    if (e->reason()==QContextMenuEvent::Keyboard && w.mode()==ModelMode && gesture==Idle)
        pie(mapToGlobal(rect().center()));
    else if (w.mode()!=ModelMode) { QWidget::contextMenuEvent(e); return; }
    e->accept();
}
void Canvas::pie(QPoint point) {
    using C = PieCommand;
    QMenu menu;
    QHash<C, QAction *> actions;
    const std::array tools{C::Move,C::Rotate,C::Scale};
    for (size_t i=0;i<tools.size();++i) {
        auto *button=w.tools->button(int(i)+1);
        auto *action=menu.addAction(button->text(),button,&QAbstractButton::click);
        action->setEnabled(button->isEnabled());
        actions[tools[i]]=action;
    }
    const QMap<C,QString> geometryTools{{C::Duplicate,"Duplicate"}, {C::Remove,"Delete"},
        {C::Extrude,"Extrude"}, {C::Inset,"Inset"}, {C::Bevel,"Bevel"}, {C::Subdivide,"Subdivide"}, {C::Mirror,"Mirror"},
        {C::Bridge,"Bridge"}, {C::FillHole,"Fill Hole"}, {C::MergeVertices,"Merge Vertices"},
        {C::MakeFace,"Face from vertices"}};
    actions[C::Frame] = menu.addAction("Frame", this, [this] { fit(true); });
    actions[C::Quad] =
        menu.addAction("Quad View", this, [this] { w.camera->setCurrentIndex(view == Quad ? Perspective : Quad); });
    actions[C::Select] = menu.addAction("Select all", this, [this] {
        w.state.pick.all(w.state.doc.mesh);
        w.updateUi();
    });
    const auto &state=w.state;
    const bool geometry=!state.doc.mesh.isEmpty();
    actions[C::Frame]->setEnabled(geometry);
    actions[C::Select]->setEnabled(geometry);
    QString reason;
    if (state.pick.faces(state.doc.mesh).isEmpty()) reason="Select geometry first.";
    else if (!state.isolation.isEmpty()) reason="Show all faces before changing topology.";
    else if (state.doc.clip.active()) reason="Clear parts and poses before changing topology.";
    for (auto it=geometryTools.cbegin(); it!=geometryTools.cend(); ++it) {
        auto *source = w.meshActions.value(it.value());
        auto *action = menu.addAction(source->icon(), it.value(), source, &QAction::trigger);
        auto why = reason;
        if (why.isEmpty() && state.generating() && interactiveShape(it.value()))
            why = "Choose Bake to Mesh first.";
        if (why.isEmpty() && it.key()==C::Bevel && state.pick.mode!=Edges)
            why = "Pick a shared edge in Edges mode.";
        action->setEnabled(why.isEmpty());
        action->setStatusTip(why);
        actions[it.key()] = action;
    }
    const auto context = state.pick.mode == Edges ? PieContext::AssetEdges
                       : state.pick.mode == Vertices ? PieContext::AssetVertices
                       : state.pick.mode == Quads || state.pick.mode == Triangles ? PieContext::AssetFaces
                       : PieContext::Asset;
    showPieMenu(this, point, context, actions);
}
} // namespace author
