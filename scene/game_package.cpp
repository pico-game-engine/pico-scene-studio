#include "project_assets.hpp"
#include "game_package.hpp"
#include "board.hpp"
#include <QCryptographicHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QSaveFile>
#include <QProcess>
#include <QTemporaryDir>
#include <QStandardPaths>
#include <QDir>
#include "project.hpp"
#include <archive.h>
#include <archive_entry.h>
#include <cerrno>
#include <memory>

namespace GamePackage {
QString findTool(const QString &name) {
    auto path=QStandardPaths::findExecutable(name);
    if(!path.isEmpty()) return path;
    QStringList paths{QDir::home().filePath(".local/bin")};
#ifdef Q_OS_MACOS
    paths<<"/opt/homebrew/bin"<<"/usr/local/bin";
#endif
    if(name=="mpy-cross") paths<<QDir::home().filePath("pico/micropython/mpy-cross/build");
    return QStandardPaths::findExecutable(name,paths);
}

QString compilePlayer(Build &game, const QString &compiler, bool adventure) {
    if (compiler.isEmpty())
        return "Standalone adventure export requires mpy-cross. Install the version for your firmware on PATH and restart Studio.";
    QTemporaryDir dir;
    // Keep source names and optimization flags stable for existing package hashes.
    const QString base = adventure ? "king" : "player";
    QFile source(dir.filePath(base+".py"));
    if (!dir.isValid() || !source.open(QIODevice::WriteOnly) ||
        source.write(game.module)!=game.module.size() || !source.flush())
        return "Cannot prepare the player for mpy-cross. Check temporary storage.";
    source.close();
    QProcess process;
    process.setWorkingDirectory(dir.path());
    process.setProcessChannelMode(QProcess::MergedChannels);
    QStringList args;
    if (!adventure) args << "-O2";
    args << "-o" << base+".mpy" << base+".py";
    process.start(compiler, args);
    if (!process.waitForFinished(30000) || process.exitStatus()!=QProcess::NormalExit || process.exitCode()!=0) {
        const auto output=QString::fromUtf8(process.readAll().right(1024)).trimmed();
        const auto detail=output.isEmpty() ? process.errorString() : output;
        if (process.state()!=QProcess::NotRunning) { process.kill(); process.waitForFinished(); }
        return "mpy-cross failed. Check the compiler on PATH and retry. "+detail;
    }
    QFile bytecode(dir.filePath(base+".mpy"));
    if (!bytecode.open(QIODevice::ReadOnly)) return "mpy-cross produced no player. Check the compiler on PATH.";
    const auto module=bytecode.readAll();
    if (module.size()<=4 || !module.startsWith("M\x06") || (module[2]&0xfc) || quint8(module[3])>31)
        return "Expected portable MicroPython v6 bytecode from mpy-cross. Install the version for your firmware.";
    game.module=module;
    game.extension=".mpy";
    return {};
}

static QString sha256(const QByteArray &bytes) {
    return QString::fromLatin1(QCryptographicHash::hash(bytes,QCryptographicHash::Sha256).toHex());
}

QString Build::moduleDigest() const { return sha256(module); }
QString Build::dataDigest() const { return sha256(data); }
QString Build::digest() const { return sha256((extension+moduleDigest()+dataDigest()).toLatin1()); }

QJsonObject Build::details(const QString &name) const {
    const auto base="/sd/"+QString::fromLatin1(gamesDir)+name;
    const auto save=base+(standaloneAdventure?".sav":checkpointSchema.isEmpty()?".py.<slot>.sav":".flow.sav");
    return {{"appId",name},{"savePath",save},{"checkpointSchema",checkpointSchema},{"app",name},{"digest",digest()},{"bytes",size()},{"sdPath",base+extension},
            {"compiled",extension==".mpy"},{"moduleDigest",moduleDigest()},{"moduleBytes",module.size()},
            {"dataPath",base+".dat"},{"dataDigest",dataDigest()},{"dataBytes",data.size()}};
}

QStringList Build::paths(const QString &name) const {
    const auto info=details(name);
    return {"Games entry   "+name,"Player   "+info["sdPath"].toString(),
            "Data   "+info["dataPath"].toString(),"Save   "+info["savePath"].toString()};
}

bool validAppId(const QString &id) {
    static const QRegularExpression allowed(R"(\AGame_[A-Za-z0-9_]{1,192}\z)");
    return allowed.match(id).hasMatch();
}

QString projectApp(const QString &manifest,const QJsonObject &settings,bool standaloneAdventure) {
    if(settings.contains("appId"))return settings.value("appId").toString();
    if(standaloneAdventure)
        return settings["king"].toBool()?"Game_SlightlyDeadKing":appName(settings["title"].toString("Adventure").replace(QRegularExpression("[^ -~]"),"?").left(36));
    const auto base=QFileInfo(manifest).completeBaseName();
    return appName(base.isEmpty()?"Untitled":base);
}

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

QString archiveProject(const QString &path, const QString &manifest, const QStringList &scenes,
                       const QString &replacement,const QByteArray &roomBytes,bool preview) {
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
    if(!replacement.isEmpty() && (!managed || !scenes.contains(replacement) || roomBytes.isEmpty()))
        return "The recovered room is no longer part of this project.";
    if(preview)return {};
    const auto result = writeZip(path,[&](archive *zip) {
        QJsonObject checksums;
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
            QCryptographicHash hash(QCryptographicHash::Sha256);
            while (!f.atEnd()) {
                const auto block=f.read(256*1024);
                hash.addData(block);
                if (block.isEmpty() || archive_write_data(zip,block.constData(),block.size())!=block.size()) return false;
            }
            checksums[name]=QString::fromLatin1(hash.result().toHex());
            return f.pos()==size && archive_write_finish_entry(zip)==ARCHIVE_OK;
        };
        if (!store(manifest,QFileInfo(manifest).fileName())) return false;
        for (const auto &name:sources) {
            if (!store(root.filePath(name),name)) {error="Could not archive "+name;return false;}
        }
        for (const auto &name : scenes) {
            const auto source = root.filePath(name);
            if (name.contains('\\') || relativeProjectScene(manifest,source)!=name ||
                !(name==replacement ? addFile(zip,name.toUtf8(),roomBytes) : store(source,name))) {
                error = "Could not archive " + name;
                return false;
            }
        }
        if(!replacement.isEmpty()) checksums[replacement]=sha256(roomBytes);
        return addFile(zip,"studio-checksums.json",QJsonDocument(checksums).toJson(QJsonDocument::Compact));
    });
    return error.isEmpty() ? result : error;
}

QString write(const QString &path, const QString &name, const Build &game, bool tiles, bool arena, const QJsonObject &info, bool flow) {
    if(!QRegularExpression(R"(\A[A-Za-z0-9_]+\z)").match(name).hasMatch())return "Invalid module name.";
    const auto base = QByteArray(gamesDir) + name.toLatin1();
    const auto inside = base + game.extension.toLatin1();
    const auto assets = base + ".dat";
    QString controls = tiles
        ? "Read the goal on the title screen. Press Center to start. Move with the arrows. After the game ends, press Center to restart."
        : arena ? "Move with Up/Down, turn with Left/Right and press Center to fire. Clear all rivals before your shield runs out. Press Center to restart."
        : "Use Up and Down to walk, Left and Right to turn, and Center to interact.";
    if (flow) {
        if (info["hasTileLevels"].toBool(tiles)) {
            if(!info["has3DLevels"].toBool())controls.clear();
            controls+=" Move with the arrows in tile levels and follow the goal shown at the start.";
        }
        else if (!info["has3DLevels"].toBool(true)) controls.clear();
        controls="Use Up and Down to choose a menu item and Center to select or continue. "+controls;
    }
    if (int lanes=info["rhythmLanes"].toInt()) {
        if(!flow)controls.clear();
        else controls=controls.trimmed()+" ";
        controls+="In rhythm stages, match Left, Down, Up and Right on the gold line.";
        if(lanes==7)controls+=" Seven lanes add 9, the letter O and zero, in that order.";
        controls+=" Hold through long bars, roll pairs quickly and press Center after each stage.";
    }
    if (info["adventure"].toBool() && !info["king"].toBool()) {
        const QString adventure="In adventure rooms, Left and Right walk, Enter interacts or advances dialogue, and arrows select. I opens inventory, M looks around, H gives a hint and Esc cancels. S saves and L loads.";
        controls=flow ? controls+" "+adventure : adventure;
    }
    if (info["king"].toBool())
        controls="Arrows walk and select. Enter interacts. I opens the bag, H gives a hint, M opens Look around. Use arrows to move the lens and Enter to examine. Esc opens the journal or cancels. S saves and L loads.";
    const auto inputs=info["inputs"].toObject();
    if(!inputs.isEmpty()) {
        controls+="\n\nGame controls take priority during play. Enter is Center on PicoCalc.";
        for(auto action=inputs.begin();action!=inputs.end();++action) {
            const auto mapping=action.value().toObject();
            for(auto p=mapping.begin();p!=mapping.end();++p) {
                if(p.key()=="desktop") continue;
                QString profile="Default";
                for(auto b:gameDisplays) if(QString::number(b.id)==p.key()) profile=b.name;
                QStringList names;
                for(auto key:p.value().toArray()) names<<key.toString();
                controls+="\n"+action.key()+" ("+profile+")  "+(names.isEmpty()?"Unassigned":names.join(" or "));
            }
        }
    }
    const auto readme = QString("%1\n%2\n\n"
        "1. Unzip the package on your computer.\n"
        "2. Back up any existing %1.py, %1.mpy and %1.dat in picoware/apps and picoware/apps/games "
        "off the card. Remove older modules from both folders so they cannot hide the new game.\n"
        "3. Copy both %3 and %4 to the same paths on your Picoware storage. Keep the two files together.\n"
        "4. Restart Picoware and open %1 under Applications > Games.\n\n"
        "%5 Press Back to exit.\n")
        .arg(name, GameTarget::read(info).label(), QString::fromLatin1(assets), QString::fromLatin1(inside), controls).toUtf8();

    QString credits;
    for (const auto &key : {"title","author","version"}) {
        const auto text = info.value(key).toString().trimmed();
        if (!text.isEmpty()) credits += QString::fromLatin1(key) + "   " + text + "\n";
    }
    if (!credits.isEmpty()) credits += "\n";
    auto schema=game.checkpointSchema;
    schema["appId"]=name;
    return writeZip(path,[&](archive *zip) {
        if(!game.checkpointSchema.isEmpty() &&
           !addFile(zip,"GameFlow.json",QJsonDocument(schema).toJson(QJsonDocument::Compact)))return false;
        return addFile(zip,assets,game.data) && addFile(zip,inside,game.module) &&
               addFile(zip,"README.txt",credits.toUtf8()+readme);
    });
}
}
