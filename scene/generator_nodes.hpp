#pragma once
#include <QJsonObject>
#include <QWidget>
#include <functional>

namespace studio_nodes {
// Host adapter for a generator document on the shared Node Editor canvas.
struct GeneratorView {
    QWidget *canvas;
    std::function<void(const QJsonObject &,int)> load;
    std::function<void()> frame;
};
GeneratorView generatorView(std::function<void(int)> select, std::function<void(int)> add,
                            std::function<void(int)> remove, std::function<void(QJsonObject)> commit,
                            std::function<void(QString)> report);
}
