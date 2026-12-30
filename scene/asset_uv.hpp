#pragma once
#include "asset_document.hpp"

namespace author {
struct UVReport {
    QList<int> collapsed, outside, overlap; // First intersecting pair, excluding touching boundaries.
    QString summary() const;
    QJsonObject json() const;
};
UVReport inspectUVs(const Mesh &mesh);
void ensureMapping(Document &doc);
enum class UVAction { Project, Transform, Snap, Unwrap, Pack, Stitch, ClearTint, Bake };
struct UVEdit {
    UVAction action = UVAction::Transform;
    int axis = -1;
    double u = 0, v = 0, degrees = 0, scale = 1;
    QSize resolution{64, 64};
    QSet<int> pins, seams; // Draft-local triangle corner and directed edge IDs.
};
QSet<int> uvIsland(const Mesh &mesh, int face, const QSet<int> &seams);
// Validates the full operation before changing the document. False means no edit.
bool applyUVEdit(Document &doc, Pick pick, const UVEdit &edit);
}
