#pragma once
#include "play_geometry.hpp"
#include <QQuaternion>

// Keep both the inflate window and the native Triangle3D allocation within
// 512 bytes. Each triangle takes 38 bytes on SD and 40 in the native mesh.
inline constexpr int playBatchFaces=512/40;
inline constexpr int playFaceBytes=9*4+2;
inline constexpr int pageDirectoryThreshold=1000;
inline constexpr int pageCellPitch=84;
inline constexpr int pageBlockCount=24;

// PicoCalc streaming keeps the partition directory and pins complete render
// batches up to _cache_left. Collision data is read separately, on demand.
struct PlayGeometryCost {
    qint64 nodes=0, batches=0, cache=0;
    bool approximate=false;
    qint64 directory() const { return nodes*32+((nodes+15)/16)*64; }
    void addBatch(qint64 bytes) {
        ++batches;
        cache=qMin<qint64>(65536,cache+256+64*(bytes/playFaceBytes));
    }
};

PlayGeometryCost playGeometryCost(const QVector<PlayFace> &faces,bool shadows);

inline QVector3D playVertex(const QQuaternion &rotation,const std::array<double,3> &scale,const float *v) {
    return rotation.rotatedVector({float(v[0]*scale[0]),float(v[1]*scale[1]),float(v[2]*scale[2])});
}
