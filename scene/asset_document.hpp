#pragma once
#include "document.hpp"
#include <QImage>
#include <QSet>
#include <QVector2D>

namespace author {
using V = QVector3D;
using UV = QVector2D;
struct Corner {
    V p;
    UV uv;
};
struct Triangle {
    Corner v[3];
    quint16 color = 0xffff;
    quint8 wire = 0, reserved = 0;
    int mate = -1, owner = 0;
    V normal() const {
        // Qt's absolute normalization threshold discards small but valid
        // fragments after clipping. Reject collinearity relative to edge size.
        const V a=v[1].p-v[0].p, b=v[2].p-v[0].p;
        const V n=V::crossProduct(a,b);
        const float area=n.length();
        const float scale=qMax(qMax(a.lengthSquared(),b.lengthSquared()),(a-b).lengthSquared());
        return area<=1e-6f*scale ? V{} : n/area;
    }
    void flip() { std::swap(v[1], v[2]); }
};
using Mesh = QVector<Triangle>;
struct Part {
    QString name;
    int parent = -1;
    V pivot;
    double length = 1;
};
struct Motion {
    V move, rotation, scale{1, 1, 1}, bend;
};
struct Clip {
    QVector<Part> parts{{"Model"}};
    QVector<QVector<Motion>> poses{{Motion{}}};
    int side = 16, views = 8, front = 0;
    double elevation = 15, fps = 8;
    bool loop = true, palette = true, outline = false, animated = true;
    QJsonObject mirror;
    bool active() const;
};
struct Sheet {
    QVector<QImage> frames;
    int views = 1;
    double height = 1, facing = 0, fps = 8;
    bool loop = true;
    int count() const { return frames.size() / views; }
    int side() const { return frames.isEmpty() ? 0 : frames.first().width(); }
    int bytes() const { return 24 + frames.size() * side() * side() * 9 / 8; }
};
struct Document {
    QJsonObject generator; // Present until the first manual edit or explicit bake.
    Mesh mesh;
    std::optional<V> pivot;
    Clip clip;
    QImage texture;
    bool mapped = false; // Preserve explicit mapping even before an image is assigned.
    Sheet sheet;
    void removePart(int index);
    QJsonObject animation() const;
    void setAnimation(const QJsonObject &data);
    Mesh posed(int index) const;
    Asset compile(const QString &name, bool billboard) const;
    static Document fromAsset(const Asset &asset);
    QByteArray metadata(const QByteArray &geometry) const;
    void readMetadata(QByteArray data, const QByteArray &geometry);
    void bake(int pose);
};
enum Selection { Model, Islands, Quads, Triangles, Edges, Vertices };
struct Pick {
    Selection mode = Model;
    QSet<int> items; // Face indices, or triangle * 3 + local edge/vertex.
    QSet<int> faces(const Mesh &mesh) const;
    QSet<int> corners(const Mesh &mesh, bool linked) const;
    void select(const Mesh &mesh, int face, int corner, bool toggle);
    void all(const Mesh &mesh);
    V center(const Mesh &mesh) const;
};

void require(bool ok, const QString &message);
quint16 pack565(QRgb rgb);
QRgb unpack565(quint16 code);
quint8 pack332(QRgb rgb);
QRgb unpack332(quint8 code);
QImage quantize(const QImage &source, bool mask);
QByteArray textureBytes(const QImage &image);
QImage readTexture(const QByteArray &bytes);
void project(Mesh &mesh, const QSet<int> &faces, int axis = -1);
QString checkUVs(const Mesh &mesh);
void colorsFromTexture(Mesh &mesh, const QImage &texture);
void transform(Mesh &mesh, const Pick &pick, bool linked, V center, V offset, QQuaternion rotation, V scale);
void primitive(Mesh &mesh, const QString &kind, double size, V position, quint16 color);
bool flatRegion(const Mesh &mesh, const QSet<int> &faces);
// One plan belongs to one immutable preview source and selection.
struct DecimationPlan {
    struct Step { V midpoint; QList<int> removed, corners; };
    Mesh source;
    QSet<int> selection;
    QList<Step> steps;
    bool solid = false;
};
void modelTool(Document &doc, Pick &pick, const QString &op, double amount, int axis, quint16 color,
               DecimationPlan *plan = nullptr);
// Triangle corners use 3*face + local index for both the canvas and MCP.
struct MeshReport {
    QSet<int> boundary, nonManifold, duplicates, degenerate, inverted, detached;
    int islands = 0;
    bool closed() const;
    QJsonObject json() const;
};
MeshReport inspectMesh(const Mesh &mesh);
void extendSelection(const Mesh &mesh, Pick &pick, const QString &command);
V dimensions(const Mesh &mesh, const Pick &pick);
void preciseTransform(Document &doc, const Pick &pick, bool linked, const QString &command, int axis, double value);
void stitchSolid(Mesh &mesh, float tolerance);
void inferPairs(Mesh &mesh);
void repairPairs(Mesh &mesh);
Mesh booleanMesh(const Mesh &mesh, const QSet<int> &selected, const QString &op);
QString exportAsset(const Asset &asset, const QString &path, bool source);
} // namespace author
