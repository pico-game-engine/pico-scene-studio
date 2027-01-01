#pragma once
#include <QJsonObject>
#include <functional>
class QWidget;
struct TileGame;
namespace logic {
struct Graph;
}

namespace flight_editor {
QJsonObject fields(const QString &value);
QString patch(const QString &op, QString &value, const QJsonObject &request);
QString sample(const TileGame &game, const logic::Graph &graph, const QJsonArray &rules,
               const QJsonObject &request, QJsonObject &frame);
void open(QWidget *owner, const TileGame &game, const logic::Graph &graph, int index,
          std::function<QString(const logic::Graph &)> commit);
} // namespace flight_editor
