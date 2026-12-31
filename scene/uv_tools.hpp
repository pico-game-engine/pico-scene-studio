#pragma once
#include "asset_document.hpp"
#include <QJsonArray>
#include <atomic>

namespace author::uv {
using Set = QSet<int>;
using Chart = QVector<int>;
struct Layout {
    QVector<int> opposite, vertex, island;
    QVector<Chart> charts;
    Set seams, boundary, bad;
    explicit Layout(const Document &d, bool infer = false);
    Set connected(Set faces) const;
    Set path(const Mesh &mesh, int from, int to, bool loop = false) const;
};
struct Report {
    Set collapsed, outside, overlap, flipped, tiny, bad;
    QVector<double> stretch;
    QJsonArray pairs;
    double coverage = 0;
    Set problems() const { return collapsed | outside | overlap | flipped | tiny | bad; }
    QString summary() const;
};
Report inspect(const Document &d, QSize size);
QJsonArray ids(Set values);
QJsonObject describe(const Document &d, QSize size);
QStringList commands();
bool equal(const Document &a, const Document &b);
void execute(Document &d, QJsonObject args, QSize size, const std::atomic_bool *cancel = nullptr);
QImage outline(const Document &d, QSize size);
} // namespace author::uv
