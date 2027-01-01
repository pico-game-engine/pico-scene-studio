#include "studio_icons.hpp"
#include "asset_icons.hpp"
#include "command_strip.hpp"
#include <QApplication>
#include <QEvent>
#include <QDialogButtonBox>
#include "appearance.hpp"
#include <QPointer>
#include <QPainterPath>

namespace studio_icons {
// Same grid, stroke and palette-aware icon engine as the viewport and Asset Editor.
QIcon glyph(Mark mark) {
    using M=Mark;
    QPixmap mask(72,72);
    mask.fill(Qt::transparent);
    QPainter p(&mask);
    p.scale(3,3);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(QPen(Qt::white,1.8,Qt::SolidLine,Qt::RoundCap,Qt::RoundJoin));
    auto line=[&](QPolygonF path){p.drawPolyline(path);};
    auto box=[&](int x,int y,int w,int h){p.drawRoundedRect(QRectF(x,y,w,h),1.5,1.5);};
    auto tick=[&]{line({{7,12},{11,16},{17,9}});};
    switch(mark) {
    case M::Search:
        p.drawEllipse(3,3,13,13);p.drawLine(14,14,21,21);break;
    case M::Ribbon:
        box(2,4,20,16);p.drawLine(2,9,22,9);
        for(int x:{8,15})p.drawLine(x,12,x,17);
        break;
    case M::More:
        p.setBrush(Qt::white);for(int x:{5,12,19})p.drawEllipse(QPoint(x,12),1,1);break;
    case M::Issues:
        p.drawPolygon(QPolygonF{{12,3},{22,21},{2,21}});
        p.drawLine(12,10,12,14);p.drawPoint(12,17);break;
    case M::Stop:
        p.setBrush(Qt::white);box(5,5,14,14);break;
    case M::Check:
        p.drawEllipse(2,2,20,20);tick();break;
    case M::TestDevice:
    case M::Device:
        box(5,2,14,20);p.drawLine(10,19,14,19);
        if(mark==M::TestDevice){p.translate(0,-2);tick();}
        else {p.drawLine(12,6,12,15);line({{8,11},{12,15},{16,11}});}
        break;
    case M::Debug:
        box(7,7,10,14);box(9,4,6,3);p.drawLine(12,12,12,20);
        for(int i:{-1,1}) {
            p.drawLine(12+2*i,4,12+5*i,2);
            for(int y:{10,14,18})p.drawLine(12+5*i,y,12+9*i,y+(y-14)/2);
        }
        break;
    case M::Inspector:
        box(2,3,20,15);
        line({{4,11},{8,11},{10,7},{13,15},{16,11},{20,11}});p.drawLine(8,21,16,21);break;
    case M::Build:
        p.drawPolygon(QPolygonF{{3,7},{12,2},{21,7},{21,17},{12,22},{3,17}});
        line({{3,7},{12,12},{21,7}});p.drawLine(12,12,12,22);p.drawLine(8,5,17,10);break;
    case M::Terminal:
        box(2,4,20,16);line({{6,9},{9,12},{6,15}});p.drawLine(12,15,17,15);break;
    case M::Settings:
        for(int y:{5,12,19}) {
            int x=y==12?16:8;
            p.drawLine(3,y,x-2,y);p.drawLine(x+2,y,21,y);p.drawEllipse(QPoint(x,y),2,2);
        }
        break;
    case M::Live:
        p.drawPolygon(QPolygonF{{14,2},{4,14},{11,14},{10,22},{20,10},{13,10}});break;
    case M::Map:
        p.drawPolygon(QPolygonF{{2,6},{9,3},{15,6},{22,3},{22,18},{15,21},{9,18},{2,21}});
        p.drawLine(9,3,9,18);p.drawLine(15,6,15,21);break;
    case M::City:
        line({{2,21},{2,9},{9,9},{9,3},{17,3},{17,13},{22,13},{22,21},{2,21}});
        for(int y:{7,11,15})p.drawLine(12,y,14,y);p.drawLine(5,13,5,16);break;
    case M::Road:
        p.drawLine(3,21,8,3);p.drawLine(21,21,16,3);for(int y:{4,11,18})p.drawLine(12,y,12,y+2);break;
    case M::Plot:
    case M::Home:
        line({{2,11},{12,3},{22,11}});line({{5,9},{5,20},{19,20},{19,9}});
        line({{10,20},{10,14},{14,14},{14,20}});break;
    case M::Terrain:
        line({{2,19},{10,5},{18,19},{2,19}});line({{13,10},{16,6},{22,19},{18,19}});
        line({{7,11},{10,12},{13,11}});break;
    case M::Scatter:
        for(auto c:{QPoint(5,6),QPoint(13,4),QPoint(19,11),QPoint(8,14),QPoint(15,20)})p.drawEllipse(c,2,2);
        break;
    case M::Hide:
    case M::Eye: {
        QPainterPath eye;
        eye.moveTo(2,12);eye.cubicTo(7,3,17,3,22,12);eye.cubicTo(17,21,7,21,2,12);
        p.drawPath(eye);p.drawEllipse(9,9,6,6);
        if(mark==M::Hide)p.drawLine(3,3,21,21);
        break;
    }
    case M::Lock:
        box(5,10,14,11);p.drawArc(8,2,8,12,0,180*16);p.drawLine(8,8,8,10);p.drawLine(16,8,16,10);
        p.drawLine(12,14,12,17);break;
    case M::Isolate:
    case M::Group:
        for(int i=0;i<4;i++){line({{3,8},{3,3},{8,3}});p.translate(24,0);p.rotate(90);}
        if(mark==M::Isolate)box(8,8,8,8);else {box(6,6,7,7);box(11,11,7,7);}
        break;
    case M::AlignX: case M::AlignY: case M::AlignZ:
    case M::SpaceX: case M::SpaceY: case M::SpaceZ: {
        bool align=mark<=M::AlignZ;
        int axis=int(mark)-int(align?M::AlignX:M::SpaceX);
        p.translate(12,12);p.rotate(axis==1?90:axis==2?-45:0);
        if(align) {
            p.drawLine(-9,-9,-9,9);box(-5,-6,9,4);box(-5,2,14,4);
        } else {
            p.drawLine(-9,-8,-9,8);p.drawLine(9,-8,9,8);box(-3,-6,6,12);
        }
        break;
    }
    case M::Link:
        p.translate(12,12);p.rotate(-45);box(-11,-4,9,8);box(2,-4,9,8);p.drawLine(-5,0,5,0);break;
    case M::Paste:
        box(5,5,14,16);p.setBrush(Qt::white);box(9,2,6,4);p.drawLine(9,11,15,11);p.drawLine(9,15,13,15);break;
    case M::Pin:
        p.drawPolygon(QPolygonF{{14,2},{22,10},{18,11},{14,15},{14,19},{5,10},{9,10},{13,6}});
        p.drawLine(9,15,3,21);break;
    case M::Star:
        p.drawPolygon(QPolygonF{{12,2},{15,9},{22,9},{16,14},{18,21},{12,17},{6,21},{8,14},{2,9},{9,9}});break;
    case M::Add:
        p.drawLine(4,12,20,12);p.drawLine(12,4,12,20);break;
    case M::Close:
        p.drawLine(5,5,19,19);p.drawLine(19,5,5,19);break;
    case M::Up: case M::Down:
        if(mark==M::Down){p.translate(24,24);p.rotate(180);}
        line({{5,15},{12,8},{19,15}});break;
    case M::Expand: case M::Return:
        if(mark==M::Return){p.translate(24,24);p.rotate(180);}
        line({{10,5},{19,5},{19,14}});p.drawLine(5,19,19,5);break;
    case M::Dock:
        box(2,4,20,16);p.drawLine(9,4,9,20);p.fillRect(4,6,3,12,Qt::white);break;
    case M::List:
        for(int y:{6,12,18}){p.drawPoint(4,y);p.drawLine(9,y,20,y);}break;
    case M::Gauge:
        p.drawArc(3,5,18,18,-20*16,220*16);p.drawLine(12,15,17,10);p.drawLine(5,19,19,19);break;
    case M::Arrange:
        box(2,9,6,6);box(16,3,6,6);box(16,15,6,6);
        line({{16,6},{12,6},{12,18},{16,18}});p.drawLine(8,12,12,12);break;
    case M::Pit:
        line({{2,8},{6,8},{6,19},{2,19}});line({{22,8},{18,8},{18,19},{22,19}});
        p.drawLine(12,3,12,16);line({{9,13},{12,16},{15,13}});break;
    case M::Floor:
        for(int x:{3,13})for(int y:{3,13})box(x,y,8,8);break;
    case M::Wall:
        box(2,3,20,18);for(int y:{9,15})p.drawLine(2,y,22,y);
        for(int y:{3,15})p.drawLine(12,y,12,y+6);
        for(int x:{7,17})p.drawLine(x,9,x,15);break;
    case M::Gem:
        p.drawPolygon(QPolygonF{{2,10},{7,4},{17,4},{22,10},{12,21}});
        p.drawLine(2,10,22,10);line({{7,4},{12,21},{17,4}});break;
    case M::Flag:
        p.drawLine(4,3,4,21);p.drawPolygon(QPolygonF{{4,4},{20,4},{16,9},{20,14},{4,14}});break;
    case M::Audio:
        for(int x:{4,8,12,16,20}) {
            int h=x==12?9:x==8?5:x==16?6:2;
            p.drawLine(x,12-h,x,12+h);
        }
        break;
    case M::Music:
        line({{8,17},{8,6},{20,3},{20,14}});
        p.drawLine(8,10,20,7);
        p.setBrush(Qt::white);
        p.drawEllipse(2,15,6,5);p.drawEllipse(14,12,6,5);break;
    case M::Midi:
        p.drawRoundedRect(2,5,20,14,2,2);
        for(int x:{7,12,17}) p.drawLine(x,5,x,19);
        for(int x:{7,12}) p.fillRect(x-2,5,4,8,Qt::white);
        break;
    case M::Tracker:
        p.drawRect(3,3,18,18);
        for(int x:{9,15}) p.drawLine(x,3,x,21);
        for(int y:{7,12,17}) p.drawLine(5,y,7,y);
        p.drawLine(11,12,13,12);p.drawLine(17,17,19,17);
        break;
    case M::Loop:
        line({{3,11},{3,8},{5,6},{20,6}});
        line({{17,3},{20,6},{17,9}});
        line({{21,13},{21,16},{19,18},{4,18}});
        line({{7,15},{4,18},{7,21}});break;
    case M::Rest:
        line({{3,9},{6,9},{11,5},{11,19},{6,15},{3,15},{3,9}});
        p.drawLine(15,9,21,15);p.drawLine(15,15,21,9);break;
    case M::Dice:
        box(3,3,18,18);p.setBrush(Qt::white);
        for(int i:{7,12,17})p.drawEllipse(QPoint(i,i),1,1);break;
    }
    p.end();
    return editorToolIcon(mask);
}

// Shared names also cover buttons produced by the editor's dialog builders.
// Keep explicit icons (including Blender and user artwork) intact.
QIcon commandIcon(QString text) {
    using M=Mark;
    using I=author::Icon;
    text.remove('&');
    text=text.section('\t',0,0).trimmed();
    if(text.endsWith(" ▾"))text.chop(2);
    if(text.endsWith("…"))text.chop(1);
    if(text.endsWith(" ↗"))text.chop(2);
    if(text.isEmpty())return {};
    // The icon engine tints cached masks with the active theme on each paint.
    static const auto catalog=[] {
        QHash<QString,QIcon> icons;
        auto bind=[&](QString names,const QIcon &icon) {
            for(const auto &name:names.split('|'))icons.insert(name.toCaseFolded(),icon);
        };
        auto mark=[&](QString names,M m){bind(names,glyph(m));};
        auto asset=[&](QString names,I i){bind(names,author::icon(i));};
        mark("Add|Add Rule|Add Action|Add Node|Add Connected|Add Button|Add keyframe|Add layer|Add Slice|Add transition|Insert Group|Add event",M::Add);
        mark("Apply|Apply tool|Apply transform|Apply UV transform|Check project|Check|Check rules|Check UVs|Finish|OK|Use preset|Use on prop|Keep existing frames|Assign|Assign to Slice|Set value|Update part",M::Check);
        mark("Search|Search commands",M::Search);
        mark("Ribbon",M::Ribbon);
        mark("More",M::More);
        mark("Problems|Blocked|Show issue|Show node",M::Issues);
        mark("Check Game|Check Game Compatibility",M::TestDevice);
        mark("Install on PicoCalc|Back Up and Install",M::Device);
        mark("Build|Build Picoware App|Package Game|Package and Reveal",M::Build);
        mark("Build Output|View Log",M::Terminal);
        mark("Debug Scene|Clear breakpoint|Breakpoint",M::Debug);
        mark("Play Inspector",M::Inspector);
        mark("Stop",M::Stop);
        mark("Audio Studio|Test FX|Sound FX",M::Audio);
        mark("Expand Graph",M::Expand);
        mark("Minimap",M::Map);
        // Keep the cutscene shortcut distinct from the adjacent Presets stack.
        QPixmap slate(72,72);
        slate.fill(Qt::transparent);
        QPainter pen(&slate);
        pen.scale(3,3);
        pen.setRenderHint(QPainter::Antialiasing);
        pen.setPen(QPen(Qt::white,1.7,Qt::SolidLine,Qt::RoundCap,Qt::RoundJoin));
        pen.drawRoundedRect(QRectF(3,9,18,12),1.5,1.5);
        pen.drawPolygon(QPolygonF{{3,9},{2,5},{20,1.5},{21,5.5}});
        for(int x:{6,12,18})pen.drawLine(QPointF(x,4.2-(x-6)*.19),QPointF(x-2,8.7-(x-6)*.19));
        pen.drawPolygon(QPolygonF{{10,12.5},{15,15},{10,17.5}});
        pen.end();
        bind("Cutscene Editor",editorToolIcon(slate));
        mark("Music",M::Music);
        mark("Arrange",M::List);
        mark("MIDI",M::Midi);
        mark("Tracker|Tracker Import",M::Tracker);
        mark("Subgraphs",M::Link);
        mark("Actors",M::Group);
        mark("Game and sprites",M::Settings);
        mark("HUD",M::Gauge);
        mark("Loop",M::Loop);
        mark("Rest",M::Rest);
        mark("Mutate",M::Scatter);
        mark("Use track",M::Check);
        mark("Add on start|Add on pickup|Add on hit",M::Add);
        mark("Oct −",M::Down);mark("Oct +",M::Up);
        mark("Live node updates",M::Live);
        mark("Resource budget|Budget",M::Gauge);
        mark("Paste|Paste logic",M::Paste);
        mark("Pin|Unpin",M::Pin);
        mark("Favorite assets",M::Star);
        mark("Object|Properties|Object Properties|Settings|Game and sprites|Transform|Configure|Package profile|Editor Settings|Title Menu Setup",M::Settings);
        mark("World Map|Open full PicoGTA map",M::Map);
        mark("Generate PicoGTA block",M::City);
        mark("Add road segment",M::Road);
        mark("Add building lot",M::Plot);
        mark("Generate Terrain|Regenerate Active Terrain|Generate",M::Terrain);
        mark("Scatter Assets|Scatter",M::Scatter);
        mark("Randomize|Randomize seed",M::Dice);
        mark("Hide Selection|Hide",M::Hide);
        mark("Visibility|Show All|Show all faces|Display|Preview",M::Eye);
        mark("Lock Selection|Lock",M::Lock);
        mark("Isolate Selection|Isolate",M::Isolate);
        mark("Transform Group|Group",M::Group);
        mark("Insert Linked Prefab|Linked Properties|Apply to Linked Props|Set destination",M::Link);
        mark("Arrange Nodes",M::Arrange);
        mark("Cancel|Close|Clear|Clear search|Clear route|None|Clear face tint|Clear parts and poses",M::Close);
        mark("Getting started|Set as opening scene",M::Home);
        mark("Contents|Article|First steps|Rooms|Project Explorer",M::List);
        mark("Floor",M::Floor);mark("Wall",M::Wall);mark("Pit",M::Pit);mark("Gem",M::Gem);mark("Player start",M::Flag);
        for(int i=0;i<3;++i) {
            const QString axis=QString("XYZ").mid(i,1);
            mark("Align "+axis+" to Active|Align "+axis,M(int(M::AlignX)+i));
            mark("Distribute along "+axis+"|Space "+axis,M(int(M::SpaceX)+i));
        }
        asset("New|New Game|New Asset|Create project",I::New);
        asset("Browse|Open|Open Level|Open selected|Open Log Folder|Open output folder|Project Browser|Choose Image",I::Open);
        asset("Save|Save as|Save Group|Save Flow|Save layout|Save Prop Prefab|Save Terrain to Library|Save track",I::Save);
        asset("Restore layout|Restore Defaults|Reset|Refresh|Retry|Reset Direction|Recover scene|Revert|Revert Flow|Revert Linked Prop",I::Return);
        asset("Export|Export WAV|Export PNG|Export C++ header",I::Export);
        asset("Bake to Mesh|Bake Chunk to Library|Bake to face colors|Review bake",I::Bake);
        asset("Delete|Delete keyframe|Delete pose|Delete Node|Delete Nodes|Remove|Remove object|Remove Terrain|Remove Slice|Remove Image|Remove Last Button",I::Delete);
        asset("Edit|Edit Node|Edit Menu|Edit Logo|Edit layer|Edit grid placement|Asset Editor",I::Pencil);
        asset("Copy|Copy logic|Duplicate|Duplicate Nodes|Duplicate pose",I::Duplicate);
        asset("Undo",I::Undo);asset("Redo",I::Redo);
        asset("Back|Earlier|Previous",I::Previous);
        asset("Next|Later|Forward|Step|Continue to editor",I::Next);
        asset("Run|Play|Create and Play|Play Game|Play Scene|Resume|Play / Pause",I::Play);
        asset("Pause",I::Pause);
        asset("Start from|Presets|Gallery",I::Frames);
        asset("Import|Import PicoGTA models",I::Import);
        asset("Insert Prop Prefab",I::Part);
        asset("UI Designer|Panels",I::Panels);
        asset("Pick in view|Pick second in view|Set pivot from XYZ",I::Picker);
        asset("Sculpt",I::Brush);asset("Fill",I::Fill);asset("Color",I::Paint);
        asset("Mirror frame|Invert",I::Mirror);asset("Project UVs",I::UV);
        asset("Align to Slope|Snap Selection",I::Snap);
        bind("Node Editor|Object Nodes|Scene Nodes",viewportIcon(ViewportIcon::Nodes));
        bind("Game Flow",viewportIcon(ViewportIcon::Flow));
        bind("Game Settings",viewportIcon(ViewportIcon::Hud));
        bind("Node Library|Asset Library",viewportIcon(ViewportIcon::Library));
        bind("Frame All|Frame Scene|Focus game|All",zoomToSceneIcon());
        bind("Frame|Frame Selection|Center Object|Use selection center",viewportIcon(ViewportIcon::Selection));
        bind("Add Asset|Add to scene|Drag into view|Add at cursor",viewportIcon(ViewportIcon::AddAsset));
        return icons;
    }();
    return catalog.value(text.toCaseFolded());
}

namespace {
class ButtonIcons final : public QObject {
  public:
    using QObject::QObject;
    bool eventFilter(QObject *obj,QEvent *event) override {
        if(event->type()!=QEvent::Polish)return false;
        if(auto *box=qobject_cast<QDialogButtonBox*>(obj)) {
            for(auto *button:box->buttons())if(box->buttonRole(button)==QDialogButtonBox::ApplyRole) {
                box->setProperty("studioDraft",true);
                button->setProperty("studioApply",true);
            }
            return false;
        }
        auto *b=qobject_cast<QAbstractButton*>(obj);
        if(auto *push=qobject_cast<QPushButton*>(b)) {
            if(push->text()=="Apply" || push->property("studioApply").toBool()) {
                push->setProperty("studioApply",true);
                if(push->text().startsWith("Apply"))
                    push->setIcon(editorToolIcon(glyph(Mark::Check).pixmap(32),true));
            }
        }
        if(!b || !b->icon().isNull())return false;
        auto *tool=qobject_cast<QToolButton*>(b);
        if(!tool && !qobject_cast<QPushButton*>(b))return false;
        auto icon=commandIcon(b->text());
        if(icon.isNull())return false;
        if(tool) {
            if(auto *action=tool->defaultAction())action->setIcon(icon);
            tool->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        }
        b->setIcon(icon);
        return false;
    }
};
}
void installButtonIcons() {
    static QPointer<ButtonIcons> icons;
    if(icons)return;
    icons=new ButtonIcons(qApp);
    qApp->installEventFilter(icons);
}
} // namespace studio_icons
