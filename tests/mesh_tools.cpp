#include "appearance.hpp"
#include "asset_workspace.hpp"
#include "canvas_panel.hpp"
#include "offscreen.hpp"
#include "ribbon.hpp"
#include <QButtonGroup>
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
    static void run() {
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
    setTestFont(app);
    loadEditorAppearance();
    StudioTest::run();
}
