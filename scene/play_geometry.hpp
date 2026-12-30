#pragma once
#include <QTextStream>
#include <QRectF>
#include <QVector3D>
#include <QVector>
#include <array>

struct PlayFace {
    std::array<QVector3D, 3> points;
    quint16 color;
    int owner = -1; // Removable object index, or permanent geometry.
};

struct ShadowPatch {
    PlayFace face;
    int caster;
    int receiver; // Input triangle index, or -1 for the ground.
};

QString encodePlayMesh(const QByteArray &bytes);
void writePageShape(QTextStream &out,const QVector3D &low,const QVector3D &high,const QByteArray &faces);
void writeCollider(QTextStream &out,float x,float z,float height,const QVector3D &low,
                   const QVector3D &high,const QByteArray &faces);
QRectF shadowFootprint(QVector3D low, QVector3D high);
QVector<ShadowPatch> meshShadows(const QVector<PlayFace> &faces);
void writePlayGeometry(QTextStream &out, const QVector<PlayFace> &faces, bool shadows);
