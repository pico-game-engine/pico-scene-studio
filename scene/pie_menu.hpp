#pragma once
#include <QHash>
#include <QPoint>

class QAction;
class QWidget;

enum class PieContext { Object, Placement, Canvas, Brushes, Multiple, Start, Graph, SceneNode, ObjectNode, Asset, FlowGraph, FlowNode, AssetFaces, AssetEdges, AssetVertices, Count };
enum class PieCommand {
    Move, Rotate, Scale, Duplicate, More, Properties, Placement, Frame, AddAsset,
    FrameScene, Select, Floor, Wall, Gem, PlayerStart, Remove, ResetRotation,
    Quad, Sprites, Nodes, TransformGroup, Align, Distribute, Hide, Isolate, Lock,
    ShowAll, UnlockAll, ResetDirection, SceneNodes, View, AddRule, Trigger, Condition,
    Action, Library, FrameAll, Edit, AddConnected, SaveGroup, Delete, AddAction,
    CopyLogic, PasteLogic, FrameObject, CheckRules, Presets, EditAsset, FlowEdit, FlowAdd, FlowPlay, FlowCheck, FlowSave, FlowScenes, FlowSetup, FlowLinks, NodeDesigner, RouteInteger, EditCode, Extrude, Inset, Bevel, Subdivide, Mirror, Bridge, FillHole, MergeVertices, MakeFace, Pit, TileAssets, Deselect, PickTile, EditTile, Count
};

void showPieMenu(QWidget *view, QPoint global, PieContext context, const QHash<PieCommand, QAction *> &actions, int selectionCount = 1);
void editPieMenus(QWidget *parent);
