#include "appearance.hpp"
#include "studio_log.hpp"
#include "asset_workspace.hpp"
#include "uv_editor.hpp"
#include "canvas_panel.hpp"
#include "offscreen.hpp"
#include "ribbon.hpp"
#include <QButtonGroup>
#include <QActionGroup>
#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QLabel>
#include <QPushButton>
#include <QSettings>
#include <QTemporaryDir>
#include <QTest>
#include <QTabBar>

#define CHECK(test) do { if (!(test)) qFatal("Mesh check %d: %s", __LINE__, #test); } while (false)
using namespace author;

struct StudioTest {
    static void repairChecks() {
        Document box;
        primitive(box.mesh,"Box",1,{},0xffff);
        uv::execute(box,{{"op","autoUnwrap"},{"whole",true},{"sharp",true}},{64,64});
        box.texture=QImage(64,64,QImage::Format_ARGB32);
        box.texture.fill(Qt::green);
        auto original=box;
        box.mesh[0].flip();
        box.marks.pins={1};
        box.marks.locked={0};
        box.mesh.append(box.mesh.first());
        box.mesh.append(Triangle{});
        auto report=repairMesh(box);
        CHECK(report.after.closed() && report.removed.size()==2 && report.flipped.contains(0));
        CHECK(box.marks.pins.contains(2) && box.marks.locked.contains(0));
        CHECK(box.mesh[0].v[1].uv==original.mesh[0].v[1].uv && box.texture==original.texture);
        CHECK(uv::equal(Document::fromAsset(box.compile("Repair",false)),box));
        auto unchanged=box;
        try {repairMesh(box);CHECK(false);} catch(const QString &){CHECK(uv::equal(unchanged,box));}
        Document junction;
        auto add=[&](V a,V b,V c){
            Triangle t;t.v[0].p=a;t.v[1].p=b;t.v[2].p=c;junction.mesh<<t;
        };
        add({},{1,0,0},{0,1,0});
        add({1,0,0},{},{0,-1,0});
        add({},{1,0,0},{0,0,1});
        auto reordered=junction;
        std::swap(reordered.mesh[0],reordered.mesh[2]);
        auto branch=repairMesh(reordered);
        CHECK(branch.separated==QSet<int>({0,1}));
        auto fork=repairMesh(junction);
        CHECK(fork.before.nonManifold.size()==3 && fork.after.nonManifold.isEmpty());
        CHECK(junction.mesh.size()==3 && uv::Layout(junction).bad.isEmpty());
        CHECK(!fork.after.closed() && !fork.separated.isEmpty());
        junction.mesh.clear();
        add({},{1,0,0},{0,1,0});
        add({}, {-1,0,0},{0,-1,0});
        auto bow=repairMesh(junction);
        CHECK(bow.before.splitVertices.size()==1 && bow.after.splitVertices.isEmpty());
        CHECK(bow.after.boundary.size()==6 && junction.mesh.size()==2);
        junction.mesh={Triangle{}};
        try {repairMesh(junction);CHECK(false);} catch(const QString &){CHECK(junction.mesh.size()==1);}
    }
    static void mapping() {
        const QSize size(128,64);
        auto edit=[&](Document &d,QJsonObject op){uv::execute(d,op,size);};
        auto reject=[&](Document &d,QJsonObject op){
            auto original=d;
            try { edit(d,op); } catch(const QString &) { CHECK(uv::equal(original,d));return; }
            qFatal("Expected failed UV edit");
        };
        Document cube;
        primitive(cube.mesh,"Box",1,{},0xffff);
        auto original=cube.compile("Cube",false);
        reject(cube,{{"op","unwrap"},{"whole",true}});
        reject(cube,{{"op","markSeam"},{"edges",QJsonArray{36}}});
        reject(cube,{{"op","project"},{"faces",QJsonArray{0}}});
        reject(cube,{{"op","autoUnwrap"},{"whole",true},{"margin",1.25}});
        edit(cube,{{"op","suggestSeams"},{"whole",true}});
        CHECK(!cube.mapped && cube.marks.seams.size()==14);
        auto seams=Document::fromAsset(cube.compile("Cube",false));
        CHECK(seams.marks.seams==cube.marks.seams && !seams.mapped);
        const int edge=*seams.marks.seams.begin();
        edit(seams,{{"op","clearSeam"},{"edges",QJsonArray{edge}}});
        CHECK(seams.marks.seams.size()==12);
        edit(seams,{{"op","markSeam"},{"edges",QJsonArray{edge}}});
        edit(seams,{{"op","unwrap"},{"whole",true}});
        CHECK(seams.compile("Cube",false).mesh==original.mesh);
        CHECK(uv::Layout(seams,true).charts.size()==1 && uv::inspect(seams,size).problems().isEmpty());
        edit(cube,{{"op","autoUnwrap"},{"whole",true},{"sharp",true}});
        CHECK(uv::Layout(cube,true).charts.size()==6);
        CHECK(uv::inspect(cube,size).problems().isEmpty());
        Document copy=cube;
        edit(copy,{{"op","pin"},{"corners",QJsonArray{0}}});
        auto pinned=copy.mesh[0].v[0].uv;
        edit(copy,{{"op","pack"},{"whole",true}});
        CHECK(copy.mesh[0].v[0].uv==pinned);
        edit(copy,{{"op","unpin"},{"whole",true}});
        edit(copy,{{"op","lock"},{"faces",QJsonArray{0}}});
        edit(copy,{{"op","detail"},{"faces",QJsonArray{2}}});
        edit(copy,{{"op","pack"},{"whole",true}});
        CHECK(copy.mesh[0].v[0].uv==pinned && copy.marks.pins.isEmpty());
        CHECK(uv::equal(copy,Document::fromAsset(copy.compile("Locked",false))));
        copy=cube;
        edit(copy,{{"op","stack"},{"faces",QJsonArray{0,2}}});
        CHECK(copy.mesh[0].v[0].uv==copy.mesh[2].v[0].uv && uv::inspect(copy,size).overlap.isEmpty());
        edit(copy,{{"op","unstack"},{"whole",true}});
        CHECK(copy.marks.stacked.isEmpty() && uv::inspect(copy,size).overlap.isEmpty());
        auto shape=copy;
        edit(copy,{{"op","transform"},{"whole",true},{"degrees",360}});
        CHECK(uv::equal(copy,shape));
        reject(copy,{{"op","transform"},{"whole",true},{"sx",0}});
        copy.texture=QImage(size,QImage::Format_ARGB32);
        copy.texture.fill(Qt::black);
        for(int x=0;x<size.width();++x)for(int y=0;y<size.height();++y)
            copy.texture.setPixelColor(x,y,x<64?Qt::red:Qt::green);
        auto pixels=copy.texture;
        edit(copy,{{"op","transform"},{"whole",true},{"sx",-1},{"transfer",true}});
        CHECK(copy.texture!=pixels && copy.compile("Paint",false).mesh==original.mesh);
        edit(copy,{{"op","pad"},{"whole",true}});
        CHECK(uv::outline(copy,size).size()==size);
        Document patch;
        // A non-planar fan with an interior vertex forces the conformal solver.
        V ring[]={{-1,0,-1},{1,0,-1},{1,0,1},{-1,0,1}};
        for(int i=0;i<4;i++){
            Triangle t;t.v[0].p={0,.6f,0};t.v[1].p=ring[i];t.v[2].p=ring[(i+1)%4];
            patch.mesh<<t;
        }
        edit(patch,{{"op","unwrap"},{"whole",true}});
        CHECK(uv::inspect(patch,size).problems().isEmpty());
        edit(patch,{{"op","pin"},{"corners",QJsonArray{1,2}}});
        auto anchor=patch.mesh[0].v[1].uv;
        edit(patch,{{"op","relax"},{"whole",true}});
        CHECK(patch.mesh[0].v[1].uv==anchor);
        std::atomic_bool stop{true};
        auto before=patch;
        try {uv::execute(patch,{{"op","unwrap"},{"whole",true}},size,&stop);CHECK(false);}
        catch(const QString &){CHECK(uv::equal(patch,before));}
    }
    static void run() {
        repairChecks();
        mapping();
        QMainWindow host;
        host.resize(1320,820);
        host.show();
        auto library=readLibrary();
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
            {
                auto *canvas=w.canvas;
                auto command=[&](QString op){
                    auto *a=w.findChild<QAction *>("uv."+op);
                    CHECK(a);a->trigger();
                };
                auto waitForApply=[&]{
                    auto *apply=w.findChild<QPushButton *>("UVApply");
                    for(int i=0;i<200 && !apply->isEnabled();i++)QTest::qWait(10);
                    if(!apply->isEnabled())qWarning()<<w.status->text();
                    CHECK(apply->isEnabled() && apply->isVisible());
                };
                w.load(nullptr);
                primitive(doc.mesh,"Cylinder",1,{},0xffff);
                canvas->fit();
                w.openUV();
                QTest::qWait(50);
                CHECK(!doc.mapped && !w.uv->pending());
                // Pick an actual visible edge in the 3D pane, erase it, then cancel.
                command("seams");
                const auto mapPane=canvas->imageArea;
                const auto objectCenter=QPoint(mapPane.right()+mapPane.width()/2,mapPane.center().y());
                QPoint edge;
                for(int offset=0;offset<mapPane.width()/2 && !w.uv->pending();offset+=5) {
                    edge=objectCenter+QPoint(offset,0);
                    QTest::mouseClick(canvas,Qt::LeftButton,{},edge);
                }
                CHECK(w.uv->doc().marks.seams.size()==2 && !doc.mapped && doc.marks.empty());
                QTest::mouseClick(canvas,Qt::LeftButton,Qt::ShiftModifier,edge);
                CHECK(w.uv->doc().marks.seams.isEmpty());
                QTest::keyClick(canvas,Qt::Key_Escape);
                command("seams");
                CHECK(!w.uv->pending() && !w.revision);
                command("autoUnwrap");
                waitForApply();
                CHECK(!doc.mapped && w.uv->doc().mapped && w.uv->layout->charts.size()==3);
                CHECK(!w.libraryAction->isEnabled() && doc.marks.empty());
                QTest::qWait(50);
                auto center=[&](int f){
                    QPointF pt;
                    for(auto &v:w.uv->doc().mesh[f].v)
                        pt+=canvas->pixels.topLeft()+QPointF(v.uv.x()*canvas->pixels.width(),v.uv.y()*canvas->pixels.height());
                    return (pt/3).toPoint();
                };
                QTest::mouseClick(canvas,Qt::LeftButton,{},center(0));
                CHECK(w.currentPick().items.contains(0));
                shot("asset-uv");
                const auto unmodified=w.uv->doc();
                auto point=center(0);
                QTest::mouseMove(canvas,point);
                QTest::keyClick(canvas,Qt::Key_G);
                QTest::mouseMove(canvas,point+QPoint(16,0));
                QTest::mouseClick(canvas,Qt::LeftButton,{},point+QPoint(16,0));
                CHECK(!uv::equal(unmodified,w.uv->doc()) && !doc.mapped);
                w.history(false);
                CHECK(uv::equal(unmodified,w.uv->doc()));
                QTest::keyClick(canvas,Qt::Key_4);
                QTest::keyClick(canvas,Qt::Key_A);
                CHECK(w.currentPick().items.size()==doc.mesh.size());
                QTest::keyClick(canvas,Qt::Key_P);
                CHECK(w.uv->doc().marks.pins.size()==3*doc.mesh.size());
                w.history(false);
                CHECK(w.uv->doc().marks.pins.isEmpty());
                w.tabs->setCurrentIndex(TextureMode);
                CHECK(w.uv->pending() && !w.libraryAction->isEnabled());
                w.openUV();
                host.resize(900,650);
                QTest::qWait(80);
                shot("asset-uv-small");
                CHECK(!canvas->imageArea.isEmpty() && !w.findChild<QPushButton *>("UVCancel")->visibleRegion().isEmpty());
                QTest::keyClick(canvas,Qt::Key_Escape);
                CHECK(!doc.mapped && !w.uv->pending() && !w.revision);
                host.resize(1320,820);
                command("autoUnwrap");
                waitForApply();
                QTest::keyClick(canvas,Qt::Key_Return);
                CHECK(doc.mapped && w.revision==1 && !w.uv->pending());
                auto flat=doc.compile("Cylinder",false);
                CHECK(flat.uv.size()==doc.mesh.size()*24);
                CHECK(uv::equal(Document::fromAsset(flat),doc));
                w.history(false);
                CHECK(!doc.mapped && doc.marks.empty());
                w.history(true);
                CHECK(doc.mapped);
                command("all");
                command("lock");
                CHECK(w.uv->pending());
                w.change([&]{doc.mesh[0].color=0x1234;});
                w.uv->commit();
                CHECK(doc.marks.locked.isEmpty() && doc.mesh[0].color==0x1234);
                w.uv->discard();
                w.load(nullptr);
                primitive(doc.mesh,"Box",1,{},0xffff);
                canvas->fit();
                w.tabs->setCurrentIndex(TextureMode);
                w.chooseColor(qRgb(25,150,128));
                for(auto *b:w.findChildren<QPushButton *>())
                    if(b->text()=="New Texture" || b->accessibleName()=="New Texture"){b->click();break;}
                CHECK(!doc.texture.isNull());
                w.chooseColor(qRgb(255,215,56));
                QTest::qWait(50);
                auto paint=[&](QString brush,QPointF a,QPointF b){
                    for(auto *action:w.brush->actions())if(action->text()==brush)action->trigger();
                    CHECK(w.paintTool()==brush);
                    QTest::mousePress(canvas,Qt::LeftButton,{},a.toPoint());
                    QTest::mouseMove(canvas,b.toPoint());
                    QTest::mouseRelease(canvas,Qt::LeftButton,{},b.toPoint());
                };
                auto r=canvas->pixels;
                double side=r.width();
                auto c=r.center();
                paint("Rectangle",c-QPointF(.38,.38)*side,c+QPointF(.38,.38)*side);
                paint("Brush",c+QPointF(-.27,.26)*side,c+QPointF(.27,-.26)*side);
                shot("asset-texture");
                w.load(&library.constFind("crate").value(),"crate");
                w.resetPanels();
                QTest::qWait(70);
                CHECK(canvas->imageArea.isEmpty());
            }
            {
                const auto house=library.value("house");
                w.load(&house,"house");
                auto original=doc.compile("Before",false).pack();
                pick={Triangles,{}};
                w.updateUi();
                QTest::keyClick(w.canvas,Qt::Key_R,Qt::ControlModifier|Qt::ShiftModifier);
                CHECK(w.showingShape() && w.shape->mesh.size()==16 && w.report.closed());
                CHECK(!w.shapeAmount->isVisible() && w.applyShape->isEnabled());
                CHECK(doc.compile("Before",false).pack()==original);
                shot("mesh-repair");
                w.hasTarget=true;
                w.targetCurrent=[] { return false; };
                w.finishShape(true);
                CHECK(w.shape && doc.mesh.size()==20 && w.status->text().contains("target changed"));
                w.hasTarget=false;
                w.targetCurrent={};
                w.toolsPanel->toggleAction()->setChecked(false);
                w.tabs->setCurrentIndex(TextureMode);
                CHECK(w.shape && !w.showingShape());
                w.tabs->setCurrentIndex(ModelMode);
                CHECK(w.showingShape());
                QTest::keyClick(w.canvas,Qt::Key_Escape);
                CHECK(!w.shape && !w.revision && doc.compile("Before",false).pack()==original);
                action("Repair Mesh")->trigger();
                w.applyShape->click();
                CHECK(w.revision==1 && inspectMesh(doc.mesh).closed());
                action("Repair Mesh")->trigger();
                CHECK(!w.shape && w.status->text().contains("No mesh repairs"));
                w.history(false);
                CHECK(doc.compile("Before",false).pack()==original);
                w.openUV();
                QTest::qWait(50);
                auto *repair=w.findChild<QAction *>("uv.repair");
                CHECK(repair && !w.uv->layout->bad.isEmpty());
                shot("uv-invalid");
                w.findChild<QAction *>("uv.autoUnwrap")->trigger();
                for(int i=0;i<200 && w.uv->pending();i++)QTest::qWait(10);
                CHECK(!w.uv->pending() && doc.mesh.size()==20 && w.status->text().contains("Repair Mesh"));
                CHECK(StudioLog::sessionLines(20).join("\n").contains("UV edit blocked house autoUnwrap"));
                host.resize(900,650);
                repair->trigger();
                CHECK(w.uv->pending() && w.uv->doc().mesh.size()==16 && doc.mesh.size()==20);
                shot("uv-repair-small");
                w.history(false);
                CHECK(w.uv->doc().mesh.size()==20);
                w.history(true);
                CHECK(w.uv->doc().mesh.size()==16);
                w.uv->discard();
                CHECK(doc.compile("Before",false).pack()==original);
                QTest::keyClick(w.canvas,Qt::Key_R,Qt::ControlModifier|Qt::ShiftModifier);
                CHECK(w.uv->pending());
                w.tabs->setCurrentIndex(ModelMode);
                CHECK(w.uv->pending() && doc.mesh.size()==20);
                w.tabs->setCurrentIndex(UVMode);
                w.findChild<QAction *>("uv.autoUnwrap")->trigger();
                for(int i=0;i<200 && !w.uv->doc().mapped;i++)QTest::qWait(10);
                CHECK(w.uv->doc().mapped && !doc.mapped);
                w.hasTarget=true;
                w.targetCurrent=[] { return false; };
                w.uv->commit();
                CHECK(w.uv->pending() && doc.mesh.size()==20);
                w.hasTarget=false;
                w.targetCurrent={};
                w.uv->commit();
                CHECK(doc.mesh.size()==16 && inspectMesh(doc.mesh).closed() && doc.mapped);
                w.history(false);
                CHECK(doc.compile("Before",false).pack()==original);
                w.tabs->setCurrentIndex(ModelMode);
                action("Repair Mesh")->trigger();
                w.change([&]{doc.mesh[0].color=123;});
                CHECK(!w.shape && doc.mesh.size()==20 && doc.mesh[0].color==123);
                host.resize(1320,820);
                if(w.diagnostics->isChecked())w.diagnostics->trigger();
                w.operation->setCurrentIndex(0);
                w.load(&library.constFind("crate").value(),"crate");
                w.resetPanels();
                QTest::qWait(70);
            }
            shot("asset-tools");
            {
                auto *canvas = w.canvas;
                const auto initial = canvas->framing();
                const auto pos = canvas->rect().center();
                auto dragView = [&](Qt::KeyboardModifiers mods) {
                    QTest::mousePress(canvas,Qt::MiddleButton,mods,pos);
                    QTest::mouseRelease(canvas,Qt::MiddleButton,mods,pos+QPoint(36,-18));
                    return canvas->framing();
                };
                const auto orbit = dragView({});
                CHECK(orbit.yaw != initial.yaw && orbit.center == initial.center && orbit.span == initial.span);
                canvas->repaint();
                const auto pan = dragView(Qt::ShiftModifier);
                CHECK(pan.yaw == orbit.yaw && pan.center != orbit.center);
                const auto dolly = dragView(Qt::ControlModifier|Qt::ShiftModifier);
                CHECK(dolly.center != pan.center && dolly.span == initial.span);
                const auto close = dragView(Qt::ControlModifier);
                CHECK(close.span < initial.span);
                QWheelEvent wheel(pos,canvas->mapToGlobal(pos),{},{0,120},Qt::NoButton,{},Qt::NoScrollPhase,false);
                QApplication::sendEvent(canvas,&wheel);
                CHECK(canvas->span < close.span);
                CHECK(!canvas->before && canvas->gesture == Canvas::Idle);
                canvas->center = initial.center;
                canvas->span = initial.span;
                canvas->yaw = initial.yaw;
                canvas->pitch = initial.pitch;
                canvas->update();
            }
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
            select(Quads,6);
            w.useTool("Delete");
            w.diagnostics->trigger();
            action("Boundary")->trigger();
            CHECK(w.report.boundary.size()==4 && pick.items.size()==4);
            shot("mesh-diagnostics");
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
            action("Union")->trigger();
            select(Triangles,0);
            CHECK(!w.shape && doc.compile("Boxes",false).pack()==before);
            w.load(nullptr);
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
            auto *handle=w.toolsPanel->findChild<QLabel *>("PanelHandle");
            auto dropPoint=w.inspector->mapToGlobal(w.inspector->rect().center());
            QTest::mousePress(handle,Qt::LeftButton,{},QPoint(10,8));
            QTest::mouseMove(handle,handle->mapFromGlobal(dropPoint));
            QTest::mouseRelease(handle,Qt::LeftButton,{},handle->mapFromGlobal(dropPoint));
            QTest::qWait(50);
            auto *bar=w.findChild<QTabBar *>("DockTabs");
            CHECK(bar && bar->count()==2 && w.toolsPanel->isVisible());
            w.inspector->open();
            CHECK(w.inspector->isVisible() && !w.toolsPanel->isVisible());
            CHECK(w.showingShape() && w.shape->mesh.size()==4 && doc.mesh.size()==6);
            w.toolsPanel->open();
            CHECK(w.toolsPanel->isVisible() && w.shapeAmount->isVisible());
            shot("asset-group");
            w.finishShape(false);
            CHECK(!w.showingShape() && doc.mesh.size()==6);
            action("Decimate")->trigger();
            CHECK(w.showingShape());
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
            w.loop.quit();
        });
        CHECK(w.run(library).isEmpty());
        Workspace reopened(&host,library,"crate",0);
        QTimer::singleShot(50,&reopened,[&] {
            auto *bar=reopened.findChild<QTabBar *>("DockTabs");
            CHECK(bar && bar->count()==2 && reopened.toolsPanel->isVisible());
            reopened.resetPanels();
            CHECK(!dock_groups::groupOf(reopened.toolsPanel) && !dock_groups::groupOf(reopened.inspector));
            reopened.loop.quit();
        });
        CHECK(reopened.run(library).isEmpty());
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
    StudioLog::start(tmp.path());
    setTestFont(app);
    loadEditorAppearance();
    StudioTest::run();
}
