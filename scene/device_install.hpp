#pragma once
#include <QJsonObject>
#include <QString>
#include <QByteArray>
#include <QStringList>

class QWidget;
namespace GamePackage { struct Build; }

struct InstallResult {
    QString device, error;
    bool cancelled = false;
    QString conflict, legacy;
};

struct InstallRequest {
    QString port, approved, legacyApproved;
};

QStringList picoCalcPorts(QString &error);
InstallResult installOnPicoCalc(QWidget *parent, const QString &name, const GamePackage::Build &game,
                                const InstallRequest *request=nullptr);

QString testInstalledGame(QWidget *parent, const QString &app, const GamePackage::Build &game,
                          const QJsonObject &request, QJsonObject &result,const QByteArray &route={});
