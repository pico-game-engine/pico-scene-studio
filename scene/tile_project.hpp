#pragma once
#include "shared_audio.hpp"
#include <QJsonArray>
struct TileGame;
namespace project_assets {
QString actorChange(TileGame &game, const QString &operation, const QJsonObject &actor);
QString tileProject(const QString &manifest, const QJsonObject &request, QJsonObject &reply,
                    ClipUndo &change);
QString swapTileProject(ClipUndo &change);
void tileProjectDialog(QWidget *parent, ClipCommand command, QString room, bool actors, QString preset = {},
                       int index = -1);
} // namespace project_assets
