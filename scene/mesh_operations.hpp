#pragma once
#include <QStringList>

namespace author {
struct MeshOperation {
    const char *group, *name, *hint, *key = "";
};
inline constexpr MeshOperation meshOperations[] = {
    {"Shape", "Extrude", "Extend a flat region by Amount", "E"},
    {"Shape", "Inset", "Inset a flat region by Amount", "I"},
    {"Shape", "Bevel", "Trim one shared edge by Amount in Edges mode", "Ctrl+B"},
    {"Shape", "Subdivide", "Divide selected triangles"},
    {"Edit", "Duplicate", "Copy along the chosen axis by Amount", "Shift+D"},
    {"Edit", "Mirror", "Copy across the axis plane at Amount"},
    {"Edit", "Delete", "Delete selected faces", "Del"},
    {"Connect", "Merge Vertices", "Combine selected vertices in Vertices mode"},
    {"Connect", "Face from vertices", "Make a face in Vertices mode"},
    {"Connect", "Fill Hole", "Fill a boundary loop in Edges mode"},
    {"Connect", "Bridge", "Connect two boundary loops in Edges mode"},
    {"Faces", "Join as Quad", "Pair two coplanar triangles"},
    {"Faces", "Split into Triangles", "Unpair a quad"},
    {"Faces", "Wireframe", "Toggle wireframe for selected faces"},
    {"Faces", "Flip winding", "Reverse selected faces"},
    {"Faces", "Recalculate normals", "Correct face orientation"},
    {"Optimize", "Repair Mesh", "Preview whole-mesh repairs for non-manifold geometry, duplicates and winding", "Ctrl+Shift+R"},
    {"Optimize", "Cleanup", "Clean selected geometry"},
    {"Optimize", "Decimate", "Keep Amount percent of the selection"},
    {"Solids", "Union", "Combine the selected and remaining solids"},
    {"Solids", "Difference", "Cut the remaining solid from the selection"},
    {"Solids", "Intersection", "Keep the overlap of two solids"},
};
inline const QStringList meshSelections{"Edge loop","Edge ring","Boundary","Grow","Shrink"};
inline const QStringList precisionTools{"Set dimension","Align minimum","Align center","Align maximum","Snap to grid","Snap to vertex"};
inline bool booleanTool(const QString &op) {
    return op=="Union" || op=="Difference" || op=="Intersection";
}
inline bool fixedPreview(const QString &op) {
    return booleanTool(op) || op=="Repair Mesh";
}
inline bool interactiveShape(const QString &op) {
    return fixedPreview(op) || op=="Decimate" || op=="Extrude" || op=="Inset" || op=="Bevel";
}
inline const QStringList primitives{"Box", "Plane", "Triangle", "Pyramid", "Cone", "Torus", "Sphere", "Cylinder",
                                    "Capsule", "Wedge", "Octahedron"};
inline QStringList meshOperationNames() {
    QStringList names;
    for (const auto &op : meshOperations) names << op.name;
    return names;
}
}
