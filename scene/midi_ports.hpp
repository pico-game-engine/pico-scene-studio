#pragma once
#include <QString>
#include <QJsonArray>
#include <QByteArray>
#include <memory>

namespace studio_midi {
QString resolveInput(const QJsonArray &inputs,const QString &saved);
QString rememberInput(const QJsonArray &inputs,const QString &label);
class Ports {
    struct Impl;
    std::unique_ptr<Impl> state;
public:
    Ports();
    ~Ports();
    QString connect(const QString &input,const QString &output);
    QByteArray receive();
    bool subscribed(const QString &input) const;
    bool send(const QByteArray &data);
    void panic();
};
}
