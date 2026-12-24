#pragma once
#include <QString>
#include <QByteArray>
#include <memory>

namespace studio_midi {
class Ports {
    struct Impl;
    std::unique_ptr<Impl> state;
public:
    Ports();
    ~Ports();
    QString connect(const QString &input,const QString &output);
    QByteArray receive();
    bool send(const QByteArray &data);
    void panic();
};
}
