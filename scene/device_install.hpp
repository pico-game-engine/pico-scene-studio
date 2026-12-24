#pragma once
#include <QString>
#include <QByteArray>
#include <QStringList>

class QWidget;

struct InstallResult {
    QString device, error;
    bool cancelled = false;
    QString conflict, legacy;
};

struct InstallRequest {
    QString port, approved, legacyApproved;
};

QStringList picoCalcPorts(QString &error);
InstallResult installOnPicoCalc(QWidget *parent, const QString &name, const QByteArray &app,
                                const InstallRequest *request=nullptr);
