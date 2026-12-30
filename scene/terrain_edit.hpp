#pragma once
#include "document.hpp"

// Snapshot for batches of queries while resnapping or scattering props.
class TerrainSampler {
    struct Surface {
        std::shared_ptr<const Terrain> land;
        QTransform inverse;
        double base, rise;
    };
    QVector<Surface> surfaces;
public:
    explicit TerrainSampler(const Scene &room);
    double ground(QPointF p) const;
    QVector3D normal(QPointF p) const;
};

// For a stroke, preserve the original samples in protected cells. Placement
// changes instead level the affected corners. Returns the number changed.
int gradeCity(Terrain &land, const Object &surface, const QVector<Object> &objects,
              const Terrain *original=nullptr, int first=0, int end=-1);
QString gradePlacement(Scene &draft, int first, int end, QJsonArray &affected);
