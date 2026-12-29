#pragma once
#include "game_package.hpp"
#include <QDir>
#include <QFile>
#include <QProcess>
#include <QTemporaryDir>
#include <memory>

namespace king {
// Only Studio resources belong in the script. Keep the project's JSON on stdin.
// The player is larger than the maximum Windows command line.
class DesktopPython {
    std::unique_ptr<QTemporaryDir> folder;
public:
    QProcess proc;

    DesktopPython() {
        QObject::connect(&proc, &QProcess::finished, &proc, [this] { folder.reset(); });
    }
    ~DesktopPython() {
        if (proc.state() == QProcess::NotRunning) return;
        proc.closeWriteChannel();
        if (!proc.waitForFinished(500)) {
            proc.kill();
            proc.waitForFinished();
        }
    }

    QString launch(const QString &task, const QByteArray &program, QStringList args, bool noSite = false) {
        if (proc.state() != QProcess::NotRunning) return task + " is already running.";
        // Windows installations commonly provide python.exe and a separate
        // Microsoft Store alias for python3.exe.
#ifdef Q_OS_WIN
        auto python = GamePackage::findTool("python");
        if (python.isEmpty()) python = GamePackage::findTool("python3");
#else
        auto python = GamePackage::findTool("python3");
        if (python.isEmpty()) python = GamePackage::findTool("python");
#endif
        if (python.isEmpty()) return task + " requires Python 3. Install it on PATH and restart Studio.";
        folder = std::make_unique<QTemporaryDir>(QDir::temp().filePath("studio-python-XXXXXX"));
        if (!folder->isValid()) return task + " needs a writable temporary folder.";
        QFile script(folder->filePath("player.py"));
        if (program.isEmpty() || !script.open(QIODevice::WriteOnly | QIODevice::NewOnly) ||
            script.write(program) != program.size() || !script.flush())
            return task + " could not prepare the temporary Python script. Check free space and permissions.";
        script.close();
        QStringList flags{"-I", "-X", "utf8"};
        if (noSite) flags << "-S";
        flags << script.fileName();
        proc.start(python, flags + args);
        if (proc.waitForStarted(4000)) return {};
        return task + " could not start Python 3. Check the interpreter on PATH. " + proc.errorString();
    }
    QString failure(const QString &task) {
        auto detail = QString::fromUtf8(proc.readAllStandardError()).trimmed().section('\n', -1);
        return task + " failed. Check Python 3 on PATH. " + (detail.isEmpty() ? proc.errorString() : detail);
    }
};
}
