#include "appearance.hpp"
#include "asset_workspace.hpp"
#include "asset_generator.hpp"
#include "canvas_panel.hpp"
#include "editor_view.hpp"
#include "viewport.hpp"
#include "tool_form.hpp"
#include <QPlainTextEdit>
#include <QPainter>
#include "offscreen.hpp"
#include "ribbon.hpp"
#include <QButtonGroup>
#include <QActionGroup>
#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QLabel>
#include <QMenu>
#include <QPushButton>
#include <QSettings>
#include <QTemporaryDir>
#include <QTest>
#include <QThreadPool>

#define CHECK(test) do { if (!(test)) qFatal("Mesh check %d: %s", __LINE__, #test); } while (false)
using namespace author;

struct StudioTest {
    static void checkGrid() {
        EditorView view;
        EditorCamera camera{{0,.5f,3},{1,0,0},{0,1,0},{0,0,-1},{640,360},1,false,.01f};
        auto draw=[&](float unit) {
            view.beginAsset(camera,ViewportShading::Solid,unit);
            return view.image().copy();
        };
        auto background=draw(1);
        CHECK(background!=draw(0));
        CHECK(background==draw(1));
        CHECK(background==draw(1));
        const float uv[6]{};
        // A face below the construction plane must be visible and pickable.
        view.assetFace(9,{-1,-.5f,-1},{1,-.5f,-1},{0,-.5f,1},uv,0xffff,{},false);
        auto pixel=camera.project(camera.toView({0,-.5f,0})).toPoint();
        CHECK(view.pick(pixel)==9);
        auto image=view.image().copy();
        QPainter outline(&image);
        view.paintSelection(outline,image.rect(),{9},true);
        outline.end();
        CHECK(image!=view.image());
        CHECK(draw(1)==background && view.pick(pixel)==-1);
        CHECK(draw(.1f)!=background);
        camera.eye.setX(.25f);
        CHECK(draw(1)!=background);
        camera.eye.setX(0);
        CHECK(draw(1)==background);
        camera.size=QSize(320,180);
        CHECK(draw(1).size()==camera.size);
        camera.orthographic=true;
        camera.span=3;
        CHECK(draw(1)!=draw(0));
        camera={{400,4,0},{1,0,0},{0,0,-1},{0,-1,0},{1920,1080},1,true,.05f};
        for (float x : {-400.f,400.f}) {
            camera.eye.setX(x);
            for (float span : {1.f,2.f}) {
                camera.span=span;
                const auto grid=draw(1);
                const int center=grid.width()/2;
                CHECK(qGreen(grid.pixel(center,290))>56);
                CHECK(qGreen(grid.pixel(center-1,290))>56);
                CHECK(qGreen(grid.pixel(center+3,290))==56);
            }
        }
    }
    static void checkSceneFrames(const Library &library) {
        Scene scene;
        scene.objects={{"crate",{0,0}},{"crate",{.9,.7}},{"tree",{-2,1}},{"crate",{3,-1}}};
        Preview view(scene,library);
        view.resize(640,360);
        view.show();
        view.resetScene();
        view.setSelected(0,{0});
        auto capture=[&] { return view.grab().toImage(); };
        auto before=capture();
        CHECK(before==capture());
        const auto ground=view.groundAt({260,170});
        auto *pool=QThreadPool::globalInstance();
        const int threads=pool->maxThreadCount();
        pool->setMaxThreadCount(1);
        view.refreshFrame();
        CHECK(before==capture() && ground==view.groundAt({260,170}));
        pool->setMaxThreadCount(threads);
        // Every partial shadow update must equal a fresh rebuild, including
        // removal of the old caster and receiver when an object moves away.
        for (double x : {1., 2.5, -1.5, 0.}) {
            scene.objects[0].position.setX(x);
            view.updateObjects({0});
            auto partial=capture();
            view.syncVisibility();
            view.refreshFrame();
            CHECK(partial==capture());
        }
        CHECK(before==capture());
        const auto start=view.rect().center();
        QTest::mousePress(&view,Qt::RightButton,Qt::NoModifier,start);
        view.lastRenderMs=-1;
        const double heading=view.view().heading;
        for (int i=1;i<=6;++i) {
            QPoint pos=start+QPoint(i*10,0);
            QMouseEvent move(QEvent::MouseMove,pos,view.mapToGlobal(pos),Qt::NoButton,
                             Qt::RightButton,Qt::NoModifier);
            QApplication::sendEvent(&view,&move);
        }
        CHECK(view.view().heading!=heading && view.lastRenderMs==-1);
        view.groundAt(start);
        CHECK(view.lastRenderMs>=0);
        QTest::mouseRelease(&view,Qt::RightButton,Qt::NoModifier,start+QPoint(80,0));
        auto finalFrame=capture();
        view.refreshFrame();
        CHECK(finalFrame!=before && finalFrame==capture());
    }
    static void checkEdgeVisibility(Workspace &w) {
        w.load(nullptr);
        auto *c=w.canvas;
        w.grid->setChecked(false);
        w.culling->setChecked(false);
        w.tools->button(0)->setChecked(true);
        for (bool perspective : {false,true}) {
            Triangle rear,front;
            rear.v[0].p={-2,0,0}; rear.v[1].p={2,0,0}; rear.v[2].p={0,-1,0};
            front.v[0].p={.5f,-.5f,1}; front.v[1].p={1.5f,-.5f,1}; front.v[2].p={1,.6f,1};
            if (perspective) {
                rear.v[0].p={-.7f,0,2};
                rear.v[1].p={1.5f,0,-2};
            }
            w.state.doc.mesh=perspective ? Mesh{rear} : Mesh{rear,front};
            w.camera->setCurrentIndex(perspective ? Canvas::Perspective : Canvas::Orthographic);
            c->yaw=c->pitch=0;
            c->span=4;
            c->center={};
            c->shading=ViewportShading::Solid;
            const QPoint center(c->width()/2,c->height()/2);
            const QPoint point=center+QPoint(perspective ? 0 : c->height()/4,0);
            for (bool xray : {false,true}) {
                w.xray->setChecked(xray);
                w.state.pick={Edges,{0}};
                w.updateUi();
                const auto frame=c->grab().toImage();
                auto highlighted=[&](QPoint p) {
                    return frame.pixelColor(p*frame.devicePixelRatio())==QColor("#ffd061");
                };
                CHECK(highlighted(center));
                CHECK(highlighted(point)==(xray || perspective));
                w.state.pick.items.clear();
                w.updateUi();
                c->repaint();
                QTest::mouseClick(c,Qt::LeftButton,Qt::NoModifier,point);
                CHECK(w.state.pick.items.contains(0)==(xray || perspective));
            }
        }
    }
    static void checkPaneLifetime(Workspace &w) {
        auto *canvas=w.canvas;
        auto view=[&](int index) {
            w.camera->setCurrentIndex(index);
            canvas->repaint();
        };
        view(Canvas::Quad);
        for (const auto &pane:canvas->panes) CHECK(pane);
        view(Canvas::Perspective);
        CHECK(canvas->panes[0]);
        for (int i=1;i<4;++i) CHECK(!canvas->panes[i]);

        // A camera change during a pan must keep its source alive until release.
        view(Canvas::Quad);
        QPoint start(canvas->width()*3/4,canvas->height()*3/4);
        QTest::mousePress(canvas,Qt::MiddleButton,Qt::NoModifier,start);
        CHECK(canvas->gesture==Canvas::Pan && canvas->activePane==3);
        view(Canvas::Front);
        CHECK(canvas->panes[3]);
        QTest::mouseRelease(canvas,Qt::MiddleButton,Qt::NoModifier,start+QPoint(5,2));
        canvas->repaint();
        CHECK(canvas->gesture==Canvas::Idle && !canvas->panes[3]);
        view(Canvas::Perspective);
        w.tabs->setCurrentIndex(BillboardMode);
        canvas->repaint();
        CHECK(!canvas->panes[0]);
        w.tabs->setCurrentIndex(ModelMode);
        canvas->fit();
        canvas->repaint();
        CHECK(canvas->panes[0]);
    }
    static void checkLibraryWarnings(Workspace &w) {
        QAction *open=nullptr;
        for (auto *a:w.findChildren<QAction*>())
            if (a->text().startsWith("Open Library Asset")) open=a;
        auto *tabs=static_cast<ToolShelf*>(w.findChild<QTabWidget*>("StudioTools"));
        CHECK(open && tabs);
        const auto before=w.state.doc.compile("Original",false).pack();
        w.libraryWarnings={"import-broken.json — Invalid JSON"};
        for (int i=0;i<2;++i) {
            open->trigger();
            CHECK(tabs->count()==1);
            auto *form=tabs->form(0);
            auto *issues=form->findChild<QPlainTextEdit*>("LibraryWarnings");
            CHECK(issues && issues->isReadOnly() && issues->toPlainText().contains(w.libraryWarnings.first()));
            form->reject();
            QTest::qWait(20); // Let the shelf close and the canvas reclaim its space.
            CHECK(!tabs->count() && w.state.doc.compile("Original",false).pack()==before);
        }
        w.libraryWarnings.clear();
    }
    static void checkTexture(Workspace &w, const std::function<void(QString)> &shot) {
        auto click = [&](QString name) {
            for (auto *button : w.findChildren<QPushButton *>())
                if (button->text() == name || button->accessibleName() == name) {
                    button->click();
                    return;
                }
            qFatal("Missing UV command %s", qPrintable(name));
        };
        auto brush = [&](QString name) {
            for (auto *action : w.brush->actions())
                if (action->text() == name) {
                    action->trigger();
                    return;
                }
            qFatal("Missing brush");
        };
        auto &doc = w.state.doc;
        auto *c = w.canvas;
        w.primitiveType->setCurrentText("Box");
        w.load(nullptr);
        w.tabs->setCurrentIndex(TextureMode);
        w.chooseColor(qRgb(255,255,255));
        click("New Texture");
        w.tabs->setCurrentIndex(ModelMode);
        w.addPrimitive->click();
        w.tabs->setCurrentIndex(TextureMode);
        CHECK(doc.mapped);
        w.uvMove[0]->setValue(.125);
        click("Apply UV transform");
        auto mapped = doc.compile("Box", false).uv;
        CHECK(mapped.size() == 288);
        click("Bake to face colors");
        CHECK(doc.texture.isNull() && doc.compile("Box", false).uv == mapped);
        w.undo->trigger();
        CHECK(!doc.texture.isNull());
        w.tabs->setCurrentIndex(TextureMode);
        w.undo->trigger();
        auto revision = w.revision;
        brush("Fill");
        c->repaint();
        QTest::mouseClick(c, Qt::LeftButton, {}, c->pixels.center().toPoint());
        CHECK(w.revision == revision && w.redo->isEnabled());
        w.load(nullptr);
        w.startGenerator();
        for (auto &g : generators())
            if (g.defaults()["kind"] == "Building") {
                w.regenerate(styledRecipe(g.defaults(), generatorStyles().size()-1,
                                         {"#ffffff","#ffffff","#ffffff","#ffffff","#ffffff","#ffffff"}));
                break;
            }
        w.tabs->setCurrentIndex(TextureMode);
        const auto recipe = doc.generator;
        CHECK(!recipe.isEmpty() && doc.mesh.at(0).color == 0xffff);
        w.currentPick().items = {0};
        revision = w.revision;
        click("Clear face tint");
        CHECK(w.revision == revision && doc.generator == recipe);

        w.load(nullptr);
        w.chooseColor(qRgb(255,255,255));
        w.addPrimitive->click();
        w.tabs->setCurrentIndex(TextureMode);
        w.chooseColor(qRgb(0,148,133));
        click("New Texture");
        w.resetPanels();
        w.parentWidget()->resize(1320, 900);
        w.camera->setCurrentIndex(Canvas::Perspective);
        w.grid->setChecked(false);
        c->shading = ViewportShading::TexturedEdges;
        c->yaw = 34;
        c->pitch = 24;
        c->fit();
        QTest::qWait(50);
        auto at = [&](double u, double v) {
            return (c->pixels.topLeft() + QPointF(u*c->pixels.width(), v*c->pixels.height())).toPoint();
        };
        auto drag = [&](QPoint a, QPoint b) {
            QTest::mousePress(c, Qt::LeftButton, {}, a);
            QTest::mouseMove(c, b);
            QTest::mouseRelease(c, Qt::LeftButton, {}, b);
        };
        const Mesh original = doc.mesh;
        w.chooseColor(qRgb(255,204,64));
        brush("Rectangle");
        drag(at(.12,.12), at(.88,.88));
        brush("Brush");
        w.brushSize->setValue(5);
        drag(at(.17,.3), at(.83,.7));
        c->repaint();
        CHECK(original.isSharedWith(doc.mesh) && w.past.last().doc.mesh.isSharedWith(doc.mesh));
        shot("asset-texture");
        CHECK(!c->convertedTexture.isNull());
        const auto textureKey = c->convertedTexture.cacheKey();
        c->repaint();
        CHECK(textureKey == c->convertedTexture.cacheKey());
        click("Select UV issues");
        CHECK(w.currentPick().items.size() == 2);
        w.currentPick().items.clear();
        click("Unwrap UVs");
        CHECK(checkUVs(doc.mesh).contains("passed"));
        const auto texture = doc.texture;
        const auto unwrapped = doc.compile("Box", false).uv;
        c->setFocus();
        QTest::keyClick(c, Qt::Key_4);
        CHECK(w.uvTool->currentIndex() == 4 && !w.brush->checkedAction());
        w.tabs->setCurrentIndex(BillboardMode);
        CHECK(w.brush->checkedAction() && w.paintTool() == "Brush");
        w.tabs->setCurrentIndex(TextureMode);
        CHECK(!w.brush->checkedAction());
        c->repaint();
        const auto &face = doc.mesh.at(0);
        const UV mid = (face.v[0].uv + face.v[1].uv + face.v[2].uv) / 3;
        const QPoint start = at(mid.x(), mid.y()), end = start + QPoint(18, 12);
        w.currentPick().items = uvIsland(doc.mesh, 0, {});
        w.updateUi();
        shot("asset-uv-layout");
        w.currentPick().items.clear();
        QTest::mousePress(c, Qt::LeftButton, {}, start);
        QTest::mouseMove(c, end);
        CHECK(w.currentPick().items.size() == 2 && doc.compile("Box", false).uv != unwrapped);
        QTest::keyClick(c, Qt::Key_Escape);
        QTest::mouseRelease(c, Qt::LeftButton, {}, end);
        CHECK(doc.compile("Box", false).uv == unwrapped);
        drag(start, end);
        CHECK(doc.compile("Box", false).uv != unwrapped && doc.texture == texture);
        w.undo->trigger();
        CHECK(doc.compile("Box", false).uv == unwrapped);
        QTest::keyClick(c, Qt::Key_2);
        UV vertex = doc.mesh.at(0).v[0].uv;
        auto pos = at(vertex.x(), vertex.y());
        QTest::mouseClick(c, Qt::LeftButton, {}, pos);
        CHECK(w.currentPick().mode == Vertices && w.currentPick().items.size() == 1);
        click("Pin UVs");
        drag(pos, pos + QPoint(24,18));
        CHECK(doc.compile("Box", false).uv == unwrapped && !w.state.pins.isEmpty());
        click("Clear pins");
        drag(pos, pos + QPoint(24,18));
        CHECK(doc.compile("Box", false).uv != unwrapped);
        w.undo->trigger();
        QTest::keyClick(c, Qt::Key_3);
        UV edge = (doc.mesh.at(0).v[0].uv + doc.mesh.at(0).v[1].uv) / 2;
        pos = at(edge.x(), edge.y());
        QTest::mouseClick(c, Qt::LeftButton, {}, pos);
        CHECK(w.currentPick().mode == Edges && w.currentPick().items.size() == 1);
        click("Mark UV seam");
        CHECK(w.state.seams == w.currentPick().items);
        click("Clear seams");
        CHECK(w.state.seams.isEmpty());
        c->zoom = 2;
        c->pan = {14,11};
        w.inspector->toggleAction()->setChecked(false);
        w.tabs->setCurrentIndex(ModelMode);
        w.tabs->setCurrentIndex(TextureMode);
        click("Show UV Inspector");
        CHECK(c->zoom == 2 && c->pan == QPointF(14,11) && doc.texture == texture);
        QTest::keyClick(c, Qt::Key_0);
        CHECK(w.brush->checkedAction() && w.paintTool() == "Brush");
        QTest::keyClick(c, Qt::Key_1);
        brush("Pencil");
        CHECK(w.uvTool->currentIndex() == 0 && w.paintTool() == "Pencil");
        c->repaint();
        const auto imagePoint = c->imageArea.center();
        QTest::mousePress(c, Qt::LeftButton, {}, imagePoint);
        CHECK(c->before.has_value());
        w.tabs->setCurrentIndex(BillboardMode);
        QTest::mouseRelease(c, Qt::LeftButton, {}, imagePoint);
        CHECK(!c->before && doc.texture == texture);
        w.tabs->setCurrentIndex(TextureMode);
        w.parentWidget()->resize(920, 680);
        QTest::qWait(50);
        QMenu *menu = nullptr;
        for (auto *candidate : w.findChildren<QMenu *>())
            if (candidate->title() == "UV mapping") menu = candidate;
        CHECK(menu && menu->title() == "UV mapping");
        for (auto *item : menu->actions())
            if (item->text() == "Snap to texels") item->trigger();
        CHECK(doc.compile("Box", false).uv != unwrapped);
        w.undo->trigger();
        CHECK(doc.compile("Box", false).uv == unwrapped);
    }

    static void run() {
        checkGrid();
        QMainWindow host;
        host.resize(1320,820);
        host.show();
        auto library=readLibrary();
        checkSceneFrames(library);
        Workspace w(&host,library,"crate",0);
        auto &doc=w.state.doc;
        auto &pick=w.state.pick;
        auto shot=[&](QString name) {
            const auto directory=qEnvironmentVariable("STUDIO_MESH_CAPTURE");
            if (directory.isEmpty()) return;
            QTest::qWait(70);
            CHECK(host.grab().save(QDir(directory).filePath(name+".png")));
        };
        auto action=[&](QString text) -> QAction* {
            for (auto *a:w.meshRibbon->findChildren<QAction*>())
                if (a->text()==text) return a;
            qFatal("Missing action %s",qPrintable(text));
        };
        auto button=[&](QString text) -> QPushButton* {
            for (auto *b:w.findChildren<QPushButton*>()) if (b->text()==text) return b;
            qFatal("Missing button %s",qPrintable(text));
        };
        auto select=[&](Selection mode,int face,int corner=0) {
            pick={mode,{}};
            pick.select(doc.mesh,face,corner,false);
            w.updateUi();
        };
        QTimer::singleShot(100,&w,[&] {
            checkLibraryWarnings(w);
            checkPaneLifetime(w);
            shot("asset-tools");
            w.orbit->trigger();
            shot("asset-orbit");
            w.orbit->trigger();
            select(Quads,0);
            w.chooseColor(QColor("#ef8727").rgb());
            w.useTool("Paint faces");
            w.tools->button(1)->click();
            shot("asset-model");
            w.load(nullptr);
            w.chooseColor(QColor("#5a94b8").rgb());
            shot("mesh-empty");
            w.addPrimitive->click();
            CHECK(doc.mesh.size()==12);
            select(Quads,6);
            QTimer::singleShot(80,&w,[&] {
                auto *pie=host.findChild<QWidget*>("CanvasPie");
                CHECK(pie);
                shot("mesh-pie");
                QTest::keyClick(pie,Qt::Key_Escape);
            });
            QTest::keyClick(w.canvas,Qt::Key_F10,Qt::ShiftModifier);
            QTest::keyClick(w.canvas,Qt::Key_I);
            CHECK(w.showingShape());
            w.applyShape->click();
            QTest::keyClick(w.canvas,Qt::Key_E);
            CHECK(w.showingShape());
            shot("mesh-extrude");
            w.finishShape(false);
            w.history(false);
            select(Edges,6,1);
            action("Edge ring")->trigger();
            CHECK(pick.items.size()==8);
            select(Edges,6,1);
            QTest::keyClick(w.canvas,Qt::Key_B,Qt::ControlModifier);
            CHECK(w.showingShape() && inspectMesh(w.shape->mesh).closed());
            shot("mesh-bevel");
            w.finishShape(false);
            select(Vertices,6,1);
            CHECK(pick.items.size()>1);
            w.vertexInfo->setChecked(true);
            shot("mesh-vertices");
            w.vertexInfo->setChecked(false);
            select(Quads,6);
            w.useTool("Delete");
            w.diagnostics->trigger();
            action("Boundary")->trigger();
            CHECK(w.report.boundary.size()==4 && pick.items.size()==4);
            shot("mesh-diagnostics");
            w.diagnostics->trigger();
            CHECK(!w.inspectedMesh.capacity() && w.report.boundary.isEmpty() && !w.report.islands);
            w.diagnostics->trigger();
            CHECK(w.report.boundary.size()==4);
            action("Fill Hole")->trigger();
            CHECK(w.report.closed());
            w.history(false);
            CHECK(w.report.boundary.size()==4);
            w.history(false);
            CHECK(w.report.closed());
            w.diagnostics->trigger();
            select(Model,0);
            action("Precision")->trigger();
            w.precisionValue->setValue(2);
            button("Apply precision")->click();
            CHECK(dimensions(doc.mesh,pick).x()==2);
            w.history(false);
            CHECK(dimensions(doc.mesh,pick).x()==1);
            w.precision->setCurrentText("Snap to vertex");
            w.pickVertex->click();
            QTest::keyClick(w.canvas,Qt::Key_Escape);
            CHECK(!w.pickVertex->isChecked());
            w.amount->setValue(.3);
            w.useTool("Duplicate");
            CHECK(doc.mesh.size()==24);
            auto before=doc.compile("Boxes",false).pack();
            // Project an existing vertex to the center of the canvas. Picking
            // it must leave the duplicate selected until Apply precision.
            const auto selected=pick.items;
            const auto target=doc.mesh.first().v[0].p;
            w.canvas->center=target;
            w.xray->setChecked(true);
            w.pickVertex->click();
            w.canvas->repaint();
            QTest::mouseClick(w.canvas,Qt::LeftButton,Qt::NoModifier,w.canvas->rect().center());
            CHECK(!w.pickVertex->isChecked() && pick.items==selected && w.precisionValue->value()<36);
            button("Apply precision")->click();
            CHECK(doc.mesh[12].v[0].p==target);
            w.history(false);
            CHECK(doc.compile("Boxes",false).pack()==before);
            w.xray->setChecked(false);
            w.canvas->fit();
            action("Flip winding")->trigger();
            const auto reversed=doc.compile("Boxes",false).pack();
            action("Difference")->trigger();
            CHECK(w.showingShape() && !w.shape->error.isEmpty() && !w.applyShape->isEnabled());
            QTest::keyClick(w.canvas,Qt::Key_Escape);
            CHECK(!w.shape && doc.compile("Boxes",false).pack()==reversed);
            action("Recalculate normals")->trigger();
            CHECK(doc.compile("Boxes",false).pack()==before);
            w.history(false);
            CHECK(doc.compile("Boxes",false).pack()==reversed);
            w.history(false);
            CHECK(doc.compile("Boxes",false).pack()==before);
            for (auto op:{"Intersection","Difference","Union"}) {
                action(op)->trigger();
                CHECK(w.showingShape() && w.shape->error.isEmpty() && !w.shapeAmount->isVisible());
                CHECK(!w.libraryAction->isEnabled());
                w.tabs->setCurrentIndex(TextureMode);
                CHECK(w.shape && !w.showingShape());
                w.tabs->setCurrentIndex(ModelMode);
                w.toolsPanel->toggleAction()->trigger();
                w.toolsPanel->toggleAction()->trigger();
                CHECK(w.showingShape());
                QTest::keyClick(w.canvas,Qt::Key_Escape);
                CHECK(!w.shape && doc.compile("Boxes",false).pack()==before);
                action(op)->trigger();
                const auto count=w.shape->mesh.size();
                QTest::keyClick(w.canvas,Qt::Key_Return);
                CHECK(!w.shape && doc.mesh.size()==count && inspectMesh(doc.mesh).closed());
                w.history(false);
                CHECK(doc.compile("Boxes",false).pack()==before);
            }
            // The two bottom quads are independent even though their projections overlap.
            pick={Triangles,{0,1,12,13}};
            w.updateUi();
            w.amount->setValue(.1);
            action("Inset")->trigger();
            CHECK(w.showingShape() && w.applyShape->isEnabled());
            const auto inset=w.shape->mesh;
            CHECK(inset.size()==40 && qAbs(inset[0].v[0].p.x()+.4f)<1e-5f);
            w.applyShape->click();
            CHECK(doc.mesh.size()==40 && doc.mesh[0].v[0].p==inset[0].v[0].p);
            w.history(false);
            CHECK(doc.compile("Boxes",false).pack()==before);
            pick={Triangles,selected};
            w.updateUi();
            action("Union")->trigger();
            select(Triangles,0);
            CHECK(!w.shape && doc.compile("Boxes",false).pack()==before);
            w.load(nullptr);
            w.primitiveType->setCurrentText("Sphere");
            w.addPrimitive->click();
            select(Model,0);
            w.amount->setValue(.2);
            w.useTool("Duplicate");
            const auto spheres=doc.compile("Pair",false).pack();
            for (auto op:{"Intersection","Difference","Union"}) {
                action(op)->trigger();
                CHECK(w.showingShape() && w.applyShape->isEnabled() && inspectMesh(w.shape->mesh).closed());
                w.finishShape(false);
                CHECK(doc.compile("Pair",false).pack()==spheres);
            }
            w.load(nullptr);
            w.primitiveType->setCurrentText("Octahedron");
            w.addPrimitive->click();
            for (int i=0;i<4;++i) {
                select(Model,0);
                w.useTool("Subdivide");
            }
            CHECK(doc.mesh.size()==2048);
            select(Model,0);
            action("Decimate")->trigger();
            for (int percent:{80,20,60,90,50}) {
                w.shapeAmount->setValue(percent);
                CHECK(w.showingShape() && w.applyShape->isEnabled());
                auto reference=doc;
                auto selection=pick;
                modelTool(reference,selection,"Decimate",percent,0,0xffff);
                auto preview=doc;
                preview.mesh=w.shape->mesh;
                CHECK(preview.compile("Preview",false).pack()==reference.compile("Preview",false).pack());
            }
            w.finishShape(false);
            CHECK(doc.mesh.size()==2048);
            action("Decimate")->trigger();
            const auto middle=w.canvas->rect().center();
            QTest::mousePress(w.canvas,Qt::LeftButton,Qt::NoModifier,middle);
            CHECK(w.canvas->gesture==Canvas::Shape);
            w.amount->setValue(35);
            w.amount->setValue(50);
            CHECK(w.shape->queued);
            // The final release position is newer than both queued values.
            auto last=doc;
            auto lastPick=pick;
            modelTool(last,lastPick,"Decimate",60,0,0xffff);
            QTest::mouseRelease(w.canvas,Qt::LeftButton,Qt::NoModifier,middle-QPoint(0,20));
            QTest::qWait(10);
            CHECK(!w.shape && doc.compile("Kept",false).pack()==last.compile("Kept",false).pack());
            w.history(false);
            CHECK(doc.mesh.size()==2048);
            action("Decimate")->trigger();
            QTest::mousePress(w.canvas,Qt::LeftButton,Qt::NoModifier,middle);
            w.amount->setValue(40);
            CHECK(w.shape->queued);
            QTest::keyClick(w.canvas,Qt::Key_Escape);
            QTest::qWait(10);
            CHECK(!w.shape && doc.mesh.size()==2048);
            w.diagnostics->trigger();
            CHECK(w.inspectedMesh.size()==2048);
            w.tabs->setCurrentIndex(TextureMode);
            CHECK(!w.inspectedMesh.capacity());
            w.tabs->setCurrentIndex(ModelMode);
            CHECK(w.inspectedMesh.size()==2048);
            w.load(nullptr);
            CHECK(!w.inspectedMesh.capacity() && !w.report.islands);
            w.diagnostics->trigger();
            w.primitiveType->setCurrentText("Pyramid");
            w.addPrimitive->click();
            host.resize(920,680);
            w.canvas->setFocus();
            QTest::qWait(100);
            QTest::keyClick(w.canvas,Qt::Key_F10);
            QTest::keyClick(w.canvas,Qt::Key_1);
            QTest::qWait(50);
            bool badge=false;
            for (auto *l:w.meshRibbon->findChildren<QLabel*>())
                if (l->isVisible() && l->styleSheet().contains("#ffe5a0")) badge=true;
            CHECK(badge);
            QTest::keyClick(w.canvas,Qt::Key_Escape);
            action("Decimate")->trigger();
            CHECK(w.showingShape() && w.shapeAmount->isVisible() && w.applyShape->isVisible());
            CHECK(w.shape->mesh.size()==4 && doc.mesh.size()==6 && w.stats->text().contains("KiB"));
            w.shapeAmount->setValue(100);
            CHECK(!w.applyShape->isEnabled());
            w.shapeAmount->setValue(50);
            w.applyShape->click();
            CHECK(doc.mesh.size()==4 && inspectMesh(doc.mesh).closed());
            QTest::keyClick(w.canvas,Qt::Key_Z,Qt::ControlModifier);
            CHECK(doc.mesh.size()==6);
            w.load(&library.constFind("crate").value(),"crate");
            w.tabs->setCurrentIndex(AnimationMode);
            w.bakeBillboard(false);
            w.apply->setCurrentIndex(All);
            w.validateAssignment=[](bool all,bool billboard) {
                CHECK(all && billboard);
                return QString("Target changed");
            };
            auto size=library.size();
            w.saveAsset();
            CHECK(w.status->text().contains("Target changed") && w.savedKey.isEmpty() && library.size()==size);
            w.tabs->setCurrentIndex(ModelMode);
            checkEdgeVisibility(w);
            checkTexture(w, shot);
            w.loop.quit();
        });
        CHECK(w.run(library).isEmpty());
    }
};

int main(int argc,char **argv) {
    QTemporaryDir tmp;
    CHECK(tmp.isValid());
    qputenv("XDG_CONFIG_HOME",tmp.path().toUtf8());
    qputenv("XDG_DATA_HOME",tmp.path().toUtf8());
    prepareWidgetTests();
    QApplication app(argc,argv);
    QSettings::setPath(QSettings::NativeFormat,QSettings::UserScope,tmp.path());
    setTestFont(app);
    loadEditorAppearance();
    StudioTest::run();
}
