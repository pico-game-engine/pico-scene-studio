#include "project_assets.hpp"
#include "game_package.hpp"
#include "board.hpp"
#include <QCryptographicHash>
#include <QRegularExpression>
#include <QSaveFile>
#include <QDir>
#include "project.hpp"
#include <archive.h>
#include <archive_entry.h>
#include <cerrno>
#include <memory>

namespace GamePackage {
QString appName(const QString &projectName) {
    // Picoware imports the basename as a module. A shared namespace also keeps
    // projects named e.g. "math" from resolving to an existing firmware module.
    QString slug = projectName.normalized(QString::NormalizationForm_D);
    slug.remove(QRegularExpression("\\p{M}"));
    slug.replace(QRegularExpression("[^A-Za-z0-9]+"), "_");
    if (slug.endsWith('_')) slug.chop(1);
    if (slug.startsWith('_')) slug.remove(0,1);
    if (slug.isEmpty() || slug.size() > 192 || slug != projectName) {
        const auto id = QCryptographicHash::hash(projectName.toUtf8(), QCryptographicHash::Sha256).toHex().left(10);
        slug = (slug.isEmpty() ? QStringLiteral("Untitled") : slug.left(180)) + "_" + QString::fromLatin1(id);
    }
    return "Game_" + slug;
}

static la_ssize_t writeBytes(archive *zip, void *client, const void *data, size_t count) {
    auto *file = static_cast<QSaveFile *>(client);
    const auto written = file->write(static_cast<const char *>(data), qint64(count));
    if (written != qint64(count)) {
        archive_set_error(zip, EIO, "%s", qPrintable(file->errorString()));
        return -1;
    }
    return written;
}

static bool addFile(archive *zip, const QByteArray &path, const QByteArray &bytes) {
    std::unique_ptr<archive_entry, decltype(&archive_entry_free)> entry(archive_entry_new(), archive_entry_free);
    if (!entry) return false;
    archive_entry_set_pathname_utf8(entry.get(), path.constData());
    archive_entry_set_filetype(entry.get(), AE_IFREG);
    archive_entry_set_perm(entry.get(), 0644);
    archive_entry_set_size(entry.get(), bytes.size());
    return archive_write_header(zip,entry.get()) == ARCHIVE_OK &&
           archive_write_data(zip,bytes.constData(),bytes.size()) == bytes.size() &&
           archive_write_finish_entry(zip) == ARCHIVE_OK;
}

template<class Fill>
static QString writeZip(const QString &path, Fill fill) {
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly)) return file.errorString();
    std::unique_ptr<archive, decltype(&archive_write_free)> zip(archive_write_new(), archive_write_free);
    if (!zip) return "Could not allocate the ZIP writer.";
    if (archive_write_set_format_zip(zip.get()) != ARCHIVE_OK ||
        archive_write_set_bytes_per_block(zip.get(), 0) != ARCHIVE_OK ||
        archive_write_open(zip.get(), &file, nullptr, writeBytes, nullptr) != ARCHIVE_OK ||
        !fill(zip.get()) ||
        archive_write_close(zip.get()) != ARCHIVE_OK) {
        const char *reason = archive_error_string(zip.get());
        return reason ? QString::fromLocal8Bit(reason) : QStringLiteral("Could not write the ZIP contents.");
    }
    return file.commit() ? QString() : file.errorString();
}

QString archiveProject(const QString &path, const QString &manifest, const QStringList &scenes) {
    QString opening;
    auto error = projectOpeningScene(manifest,opening);
    if (!error.isEmpty()) return error;
    if (!scenes.contains(relativeProjectScene(manifest,opening))) return "The opening scene is missing from this archive.";
    const auto root = QFileInfo(manifest).absoluteDir();
    const bool managed=!project_assets::projectId(manifest).isEmpty();
    const auto sources=managed ? project_assets::sources(root) : QStringList{};
    const auto destination=root.relativeFilePath(QFileInfo(path).absoluteFilePath());
    if (destination==QFileInfo(manifest).fileName() || scenes.contains(destination) ||
        (managed && QStringList{"assets","graphs","prefabs"}.contains(destination.section('/',0,0))))
        return "Choose an archive outside the source folders.";
    if (managed) {
        project_assets::Store store(root);
        QList<project_assets::Entry> assets;
        error=store.inspect(scenes,assets);
        for(const auto &entry:assets)if(!entry.issue.isEmpty() && (!entry.uses.isEmpty() || !entry.parents.isEmpty()))return entry.issue;
        if (!error.isEmpty()) return error;
    }
    const auto result = writeZip(path,[&](archive *zip) {
        // Original artwork can be much larger than an editable scene.
        // Stream it so archiving never needs another whole copy in memory.
        auto store = [&](const QString &source, const QString &name) {
            QFile f(source);
            if (!f.open(QIODevice::ReadOnly)) return false;
            std::unique_ptr<archive_entry,decltype(&archive_entry_free)> entry(archive_entry_new(),archive_entry_free);
            if (!entry) return false;
            archive_entry_set_pathname_utf8(entry.get(),name.toUtf8().constData());
            archive_entry_set_filetype(entry.get(),AE_IFREG);
            archive_entry_set_perm(entry.get(),0644);
            const auto size=f.size();
            archive_entry_set_size(entry.get(),size);
            if (archive_write_header(zip,entry.get())!=ARCHIVE_OK) return false;
            while (!f.atEnd()) {
                const auto block=f.read(256*1024);
                if (block.isEmpty() || archive_write_data(zip,block.constData(),block.size())!=block.size()) return false;
            }
            return f.pos()==size && archive_write_finish_entry(zip)==ARCHIVE_OK;
        };
        if (!store(manifest,QFileInfo(manifest).fileName())) return false;
        for (const auto &name:sources) {
            if (!store(root.filePath(name),name)) {error="Could not archive "+name;return false;}
        }
        for (const auto &name : scenes) {
            const auto source = root.filePath(name);
            if (name.contains('\\') || relativeProjectScene(manifest,source)!=name || !store(source,name)) {
                error = "Could not archive " + name;
                return false;
            }
        }
        return true;
    });
    return error.isEmpty() ? result : error;
}

QString write(const QString &path, const QString &name, const QByteArray &app, bool tiles, bool arena, const QJsonObject &info, bool flow) {
    const auto inside = QByteArray(gamesDir) + name.toLatin1() + ".py";
    QString controls = tiles
        ? "Read the goal on the title screen. Press Center to start. Move with the arrows. After the game ends, press Center to restart."
        : arena ? "Move with Up/Down, turn with Left/Right and press Center to fire. Clear all rivals before your shield runs out. Press Center to restart."
        : "Use Up and Down to walk, Left and Right to turn, and Center to interact.";
    if (flow) {
        if (tiles) controls="Move with the arrows and follow the goal shown at the start of each level.";
        controls="Use Up and Down to choose a menu item and Center to select or continue. "+controls;
    }
    const auto readme = QString("%1\n%2\n\n"
        "1. Unzip the package on your computer.\n"
        "2. Copy %3 to the same path on your Picoware device storage. Create the games folder if needed. "
        "Check before replacing an existing game. If picoware/apps/%1.py exists, back it up off the card "
        "and move it out of Apps so Picoware loads the new version.\n"
        "3. Start Picoware and open %1 under Applications > Games.\n\n"
        "%4 Press Back to exit. If updating an installed game, restart Picoware before opening it.\n")
        .arg(name, GameTarget::read(info).label(), QString::fromLatin1(inside), controls).toUtf8();

    QString credits;
    for (const auto &key : {"title","author","version"}) {
        const auto text = info.value(key).toString().trimmed();
        if (!text.isEmpty()) credits += QString::fromLatin1(key) + "   " + text + "\n";
    }
    if (!credits.isEmpty()) credits += "\n";
    return writeZip(path,[&](archive *zip) {
        return addFile(zip,inside,app) && addFile(zip,"README.txt",credits.toUtf8()+readme);
    });
}
}
