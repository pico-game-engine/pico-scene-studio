#include "pie_layout.hpp"
#include <QPainter>
#include <QPalette>
#include <QPainterPath>
#include <QSettings>
#include <QtMath>
#include <array>
#include <cmath>

namespace {
using C = PieCommand;
struct CommandInfo { const char *key, *label, *hint; };
constexpr CommandInfo commands[] = {
    {"move","Move","Activate the move handles for the selection."},
    {"rotate","Rotate","Activate the rotation handles for the selection."},
    {"scale","Scale","Activate the scale handles for the selection."},
    {"duplicate","Duplicate","Make a copy of the selection."},
    {"more","More…","Open additional commands for this selection."},
    {"properties","Properties","Show the selected object’s property sections. Expand a section to edit it."},
    {"placement","Placement","Edit this road or lot at its grid address."},
    {"frame","Frame","Center the view on the selection."},
    {"add-asset","Add Asset","Open the Asset Library to place an asset at the clicked ground position."},
    {"frame-scene","Frame Scene","Fit the entire scene in this view."},
    {"select","Select","Activate the last selection tool, Box Select or Lasso Select."},
    {"floor","Floor","Paint walkable floor on the Gameplay layer."},
    {"wall","Wall","Paint blocking walls on the Gameplay layer."},
    {"gem","Gem","Place a collectible gem on the Gameplay layer."},
    {"player-start","Player start","Set the starting tile for the player."},
    {"remove","Remove","Remove the selected objects from the scene."},
    {"reset-rotation","Reset rotation","Reset the selected prop’s rotation on all three axes."},
    {"quad","Quad View","Switch between Quad View and a single view."},
    {"sprites","Game and sprites…","Edit the tile game settings, player frames, gems and tiles."},
    {"nodes","Nodes","Open the selected prop’s object graph in the Node Editor."},
    {"transform-group","Transform Group…","Move, rotate or scale free props together around a pivot."},
    {"align","Align","Choose an axis to align the selected free props to the active prop."},
    {"distribute","Distribute","Choose an axis to space three or more free props evenly."},
    {"hide","Hide","Hide the selection in the editor."},
    {"isolate","Isolate","Hide unselected objects in the editor."},
    {"lock","Lock","Protect the selection from editing."},
    {"show-all","Show All","Restore objects hidden in the editor."},
    {"unlock-all","Unlock All","Unlock all locked objects in the editor."},
    {"reset-direction","Reset Direction","Reset the player’s starting heading to zero degrees."},
    {"scene-nodes","Scene Nodes","Open Scene rules in the Node Editor."},
    {"view","View","Choose the layout for the scene views."},
    {"add-rule","Add Rule","Insert a starter rule near the pointer."},
    {"trigger","Trigger","Choose the event that starts a rule."},
    {"condition","Condition","Choose a test for a branch in the rule."},
    {"action","Action","Choose an operation to run when the rule passes."},
    {"library","Node Library","Open the Node Library to browse presets and saved groups."},
    {"frame-all","Frame All","Fit the entire graph in the canvas."},
    {"edit","Edit","Edit this node’s value or choose a different operation."},
    {"add-connected","Add Connected","Choose a compatible node to connect to this rule."},
    {"save-group","Save Group","Save selected nodes as a reusable group."},
    {"delete","Delete","Remove the selected nodes and their connections."},
    {"add-action","Add Action","Add an event to an empty prop or choose an action for its current event."},
    {"copy-logic","Copy logic","Copy the prop’s event and actions for reuse on another prop."},
    {"paste-logic","Paste logic","Replace this prop’s event with the copied logic."},
    {"frame-object","Frame Object","Center the visible scene views on the prop."},
    {"check","Check rules","Check the current rules for errors."},
    {"presets","Start from…","Choose a preset for this prop’s interaction."},
    {"edit-asset","Edit Asset…","Open the source model, sprite or terrain for editing."},
    {"flow-edit","Edit Node","Open the linked level, screen editor or Game Flow inspector for this node."},
    {"flow-add","Add Node","Choose a new screen or level to add to Game Flow."},
    {"flow-play","Play Game","Preview the game from its starting point using the current flow."},
    {"flow-check","Check","Check Game Flow connections and player starts."},
    {"flow-save","Save Flow","Validate and save the current Game Flow to the project."},
    {"flow-scenes","Scenes","Show the project scenes you can add to Game Flow."},
    {"flow-setup","Title Menu Setup","Set up a title menu and its links to the game."},
    {"flow-links","Connect","Choose an output, then its destination or Disconnect."},
    {"node-designer","Open editor","Open the dedicated editor for this node."},
    {"route-integer","Route integer result…","Choose named exits and a fallback for this call."},
    {"edit-code","Edit Code","Edit this node or its shared level definition."},
    {"extrude","Extrude","Extend a flat region by Amount."},
    {"inset","Inset","Inset a flat region by Amount."},
    {"bevel","Bevel","Trim one shared edge by Amount."},
    {"subdivide","Subdivide","Divide the selected triangles."},
    {"mirror","Mirror","Reflect using the selected axis and Amount."},
    {"bridge","Bridge","Connect two selected boundary loops."},
    {"fill-hole","Fill hole","Close the selected boundary loop."},
    {"merge-vertices","Merge","Merge selected vertices at their center."},
    {"face-from-vertices","Make face","Create a face from the selected vertices."},
    {"pit","Pit","Drag across solid ground to cut a pit, drag a pit to move it or right-click it to restore ground."},
    {"tile-assets","Asset Library","Toggle the 2D tile library."},
    {"deselect","Deselect","Put the current brush or selection away."},
    {"pick-tile","Pick","Select the brush or object at this cell."},
    {"edit-tile","Edit here","Open the editor for this tile, sprite, pit or actor."},
};
static_assert(std::size(commands)==int(C::Count));

PieDefinition definition(const char *key, const char *name, QList<C> defaults, QList<C> extra) {
    return {key, name, defaults, defaults + extra};
}

const std::array<PieDefinition, int(PieContext::Count)> menus{{
    definition("object", "Scene object", {C::Move,C::Rotate,C::Scale,C::Duplicate,C::Nodes,C::Properties,C::Frame,C::More},
               {C::EditAsset,C::ResetRotation,C::Remove,C::Hide,C::Isolate,C::Lock}),
    definition("placement", "City placement", {C::Placement,C::Frame,C::More}, {C::Remove,C::Properties}),
    definition("canvas", "Empty canvas", {C::AddAsset,C::FrameScene,C::Select,C::SceneNodes,C::View,C::More},
               {C::Frame,C::Quad,C::ShowAll,C::UnlockAll}),
    definition("brushes", "Tile brushes", {C::Floor,C::Wall,C::Gem,C::PlayerStart,C::Pit,C::TileAssets,C::PickTile,C::EditTile}, {C::Sprites,C::Deselect}),
    definition("multiple", "Multiple objects", {C::Move,C::TransformGroup,C::Align,C::Distribute,C::Duplicate,C::Isolate,C::Frame,C::More},
               {C::Hide,C::Lock,C::Remove,C::Properties}),
    definition("start", "Player start", {C::Move,C::Rotate,C::Frame,C::ResetDirection,C::Properties}, {}),
    definition("graph", "Empty graph", {C::AddRule,C::Trigger,C::Condition,C::Action,C::Library,C::FrameAll},
               {C::CheckRules}),
    definition("scene-node", "Scene node", {C::Edit,C::AddConnected,C::Duplicate,C::SaveGroup,C::Frame,C::Delete},
               {C::Library,C::FrameAll,C::CheckRules}),
    definition("object-node", "Object node", {C::Edit,C::AddAction,C::CopyLogic,C::PasteLogic,C::SaveGroup,C::FrameObject,C::Presets,C::Delete},
               {C::FrameAll,C::CheckRules}),
    definition("asset", "Asset model", {C::Move,C::Rotate,C::Scale,C::Duplicate,C::Extrude,C::Inset,C::Bevel,C::Remove},
               {C::Frame,C::Quad,C::Select,C::Subdivide,C::Mirror}),
    definition("flow-graph", "Game Flow canvas", {C::FlowAdd,C::FlowSetup,C::FlowScenes,C::FrameAll,C::FlowCheck,C::FlowPlay},
               {C::FlowSave}),
    definition("flow-node", "Game Flow node", {C::FlowEdit,C::FlowLinks,C::FlowAdd,C::Delete,C::FrameAll,C::FlowPlay},
               {C::FlowScenes,C::FlowCheck,C::FlowSave,C::Frame}),
    definition("asset-faces", "Asset faces", {C::Move,C::Rotate,C::Scale,C::Duplicate,C::Extrude,C::Inset,C::Subdivide,C::Remove},
               {C::Frame,C::Quad,C::Select,C::Mirror,C::Bevel}),
    definition("asset-edges", "Asset edges", {C::Move,C::Rotate,C::Scale,C::Duplicate,C::Bevel,C::Bridge,C::FillHole,C::Remove},
               {C::Frame,C::Quad,C::Select,C::Mirror,C::Subdivide}),
    definition("asset-vertices", "Asset vertices", {C::Move,C::Rotate,C::Scale,C::Duplicate,C::MergeVertices,C::MakeFace,C::Frame,C::Remove},
               {C::Quad,C::Select,C::Mirror,C::Subdivide})
}};

bool modelMenu(PieContext context) {
    return context==PieContext::Asset || context==PieContext::AssetFaces ||
           context==PieContext::AssetEdges || context==PieContext::AssetVertices;
}

QString settingsKey(PieContext context) {
    return QStringLiteral("pieMenus/") + pieDefinition(context).key;
}

constexpr double radius = 118, hole = 24;
double wheelScale(QRect bounds) { return qMin(bounds.width(), bounds.height()) / 244.; }
}

const PieDefinition &pieDefinition(PieContext context) { return menus.at(int(context)); }
QString pieLabel(PieContext context, PieCommand command) {
    if (modelMenu(context) && command==C::Remove)
        return context==PieContext::AssetEdges || context==PieContext::AssetVertices ? "Delete faces" : "Delete";
    if (modelMenu(context) && command==C::Select) return "Select all";
    return QString::fromUtf8(commands[int(command)].label);
}

QString pieHint(PieContext context, PieCommand command) {
    if (modelMenu(context)) {
        if (command==C::Select) return "Select all visible model geometry.";
        if (command==C::Remove) return "Delete the selected faces from the model.";
        if (command==C::Duplicate) return "Copy the selected faces using the current axis and amount.";
        if (command==C::Frame) return "Fit the selected geometry, or the whole model if nothing is selected.";
    }
    if (context==PieContext::Start && command==C::Properties)
        return "Open the player’s starting position, eye height and heading.";
    if (context==PieContext::Canvas && command==C::More)
        return "Open library, framing, visibility and view commands.";
    if (context==PieContext::ObjectNode) {
        if (command==C::Delete) return "Clear the selected condition or action. Removing the trigger clears the entire event.";
        if (command==C::SaveGroup) return "Save this prop’s complete event as a reusable preset.";
    }
    if (context==PieContext::FlowNode && command==C::Delete)
        return "Remove this node and its connections from Game Flow. The scene file stays in the project.";
    return QString::fromUtf8(commands[int(command)].hint);
}

QString pieKey(PieCommand command) {return commands[int(command)].key;}

QList<PieCommand> loadPie(PieContext context) {
    const auto &menu = pieDefinition(context);
    const auto keys = QSettings("PicoGameEngine", "SceneStudio").value(settingsKey(context)).toStringList();
    QList<C> layout;
    for (const auto &key : keys) {
        for (auto cmd : menu.available) {
            if ((key == commands[int(cmd)].key || (key=="event" && cmd==C::Nodes)) && !layout.contains(cmd)) layout.append(cmd);
        }
        if (layout.size() == 8) break;
    }
    return layout.size() >= 2 ? layout : menu.defaults;
}

void savePie(PieContext context, const QList<PieCommand> &layout) {
    QSettings settings("PicoGameEngine", "SceneStudio");
    if (layout == pieDefinition(context).defaults) {
        settings.remove(settingsKey(context));
        return;
    }
    QStringList keys;
    for (auto cmd : layout) keys << commands[int(cmd)].key;
    settings.setValue(settingsKey(context), keys);
}

QRectF pieLabelRect(QRect bounds, int index, int count) {
    const double angle = qDegreesToRadians(index * 360. / count);
    const double scale = wheelScale(bounds);
    const QPointF center = QRectF(bounds).center() + QPointF(std::sin(angle), -std::cos(angle)) * (77 * scale);
    return QRectF(center.x()-36*scale, center.y()-22*scale, 72*scale, 44*scale);
}

int pieSector(QPointF point, QRect bounds, int count) {
    const QPointF d = (point - QRectF(bounds).center()) / wheelScale(bounds);
    const double r = std::hypot(d.x(), d.y());
    if (r < hole || r > radius) return -1;
    const double degrees = qRadiansToDegrees(std::atan2(d.x(), -d.y()));
    return qFloor((degrees + 360.) * count / 360. + .5) % count;
}

void paintPie(QPainter &p, QRect bounds, const QPalette &palette, PieContext context, const QList<C> &layout,
              int selected, bool editing, int existing) {
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    p.translate(QRectF(bounds).center());
    p.scale(wheelScale(bounds), wheelScale(bounds));
    const QRectF circle(-radius,-radius,2*radius,2*radius), center(-hole,-hole,2*hole,2*hole);
    const double span = 360. / layout.size();
    QPainterPath existingWedge;
    for (int i = 0; i < layout.size(); ++i) {
        const double start = 90 - i * span + span / 2;
        QPainterPath wedge;
        wedge.arcMoveTo(circle, start);
        wedge.arcTo(circle, start, -span);
        wedge.arcTo(center, start - span, span);
        wedge.closeSubpath();
        p.setPen(QPen(palette.mid().color(), 1));
        p.setBrush(i == selected ? palette.highlight() : palette.button());
        p.drawPath(wedge);
        if (i == existing && i != selected) existingWedge = wedge;
        if (editing) {
            p.setPen(palette.color(i == selected ? QPalette::HighlightedText : QPalette::ButtonText));
            p.drawText(pieLabelRect(QRect(-122,-122,244,244), i, layout.size()),
                       Qt::AlignCenter | Qt::TextWordWrap, pieLabel(context,layout[i]));
        }
    }
    if (!existingWedge.isEmpty()) {
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(palette.highlight().color(), 2.5, Qt::DashLine));
        p.drawPath(existingWedge);
    }
    p.setBrush(palette.base());
    p.setPen(palette.mid().color());
    p.drawEllipse(center);
    p.setPen(palette.text().color());
    if (!editing) p.drawText(center, Qt::AlignCenter, "×");
    p.restore();
}
