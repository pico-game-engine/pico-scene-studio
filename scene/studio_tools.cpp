#include "project_assets.hpp"
#include "tool_form.hpp"
#include "game_flow.hpp"
#include "actors.hpp"
#include "studio_tools.hpp"
#include "input_map.hpp"
#include <QCheckBox>
#include <QDateTime>
#include <QCryptographicHash>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDirIterator>
#include <QFormLayout>
#include <QComboBox>
#include <QJsonDocument>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QSaveFile>
#include <QSettings>
#include "world_editor.hpp"
#include <QStandardPaths>
#include <QUuid>
#include <QVBoxLayout>

namespace {
QDir recoveryDir() {
    return QDir(QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation) + "/recovery");
}
QStringList recentFiles() {
    auto files = QSettings("PicoGameEngine","SceneStudio").value("files/recent").toStringList();
    files.removeIf([](const QString &path) { return !QFileInfo(path).isFile(); });
    return files;
}
QJsonObject readJson(const QString &path, qint64 limit) {
    if (path.isEmpty()) return {};
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly) || f.size()>limit) return {};
    return QJsonDocument::fromJson(f.readAll()).object();
}
}

bool SceneRecovery::snapshot(const QString &file, const QString &project, const QByteArray &scene,const QJsonObject &draft) {
    const auto extra=draft.isEmpty()?QByteArray():QJsonDocument(draft).toJson(QJsonDocument::Compact);
    if(extra.size()>16*1024*1024) return false;
    if (scene.isEmpty() || scene.size()>32*1024*1024) return false;
    if (!lock) {
        auto dir = recoveryDir();
        const auto local=project_assets::directory(project,".studio/recovery");
        if (!local.isEmpty() && QFileInfo(local).isWritable()) {
            dir=QDir(local);
            QSettings settings("PicoGameEngine","SceneStudio");
            auto paths=settings.value("files/recoveryFolders").toStringList();
            if (!paths.contains(local)) {
                paths<<local;
                settings.setValue("files/recoveryFolders",paths);
                settings.sync();
            }
        }
        if (!dir.mkpath(".")) return false;
        path = dir.filePath(QUuid::createUuid().toString(QUuid::WithoutBraces)+".snapshot");
        auto guard = std::make_unique<QLockFile>(path+".lock");
        guard->setStaleLockTime(0);
        if (!guard->tryLock()) return false;
        lock = std::move(guard);
    }
    const auto header = QJsonDocument(QJsonObject{{"file",file},{"project",project},{"draftBytes",extra.size()}}).toJson(QJsonDocument::Compact)+'\n';
    QSaveFile out(path);
    return out.open(QIODevice::WriteOnly) && out.write(header)==header.size() &&
           out.write(extra)==extra.size() && out.write(scene)==scene.size() && out.commit();
}

void SceneRecovery::clear() {
    if (lock) QFile::remove(path);
    lock.reset();
    path.clear();
}

static bool insideWorkspace(const QString &root,const QString &path) {
    if(root.isEmpty()) return true;
    QFileInfo info(path);
    if(!info.isAbsolute() || info.isSymLink() || info.fileName().isEmpty() ||
       info.fileName()==".." || info.fileName()=="." || path.contains(QChar(0))) return false;
    const auto parent=info.absoluteDir().canonicalPath();
    if(parent.isEmpty()) return false;
    const auto relative=QDir(root).relativeFilePath(QDir(parent).filePath(info.fileName()));
    return !QDir::isAbsolutePath(relative) && relative!=".." && !relative.startsWith("../");
}

QStringList SceneRecovery::available(const QString &workspace,const QString &project) {
    QStringList result;
    QSettings settings("PicoGameEngine","SceneStudio");
    auto folders=settings.value("files/recoveryFolders").toStringList();
    folders.prepend(recoveryDir().absolutePath());
    if(!workspace.isEmpty()) {
        folders.prepend(QDir(workspace).filePath(".studio/recovery"));
        if(!project.isEmpty() && insideWorkspace(workspace,project))
            folders.prepend(QFileInfo(project).absoluteDir().filePath(".studio/recovery"));
    }
    folders.removeDuplicates();
    for (const auto &folder:folders) {
        const QDir dir(folder);
        if (!dir.exists() || QFileInfo(folder).isSymLink()) continue;
        if(!insideWorkspace(workspace,dir.filePath("session.snapshot"))) continue;
        for (const auto &f:dir.entryInfoList({"*.snapshot"},QDir::Files|QDir::NoSymLinks,QDir::Time)) {
            if(QFileInfo(f.filePath()+".lock").isSymLink()) continue;
            QLockFile guard(f.filePath()+".lock");
            guard.setStaleLockTime(0);
            if (guard.tryLock()) result << f.filePath();
        }
    }
    return result;
}

bool SceneRecovery::claim(const QString &record, QString &file, QString &project, Library &library,
                          Scene &scene, QString &error,QJsonObject *draft,const QString &workspace,QString *digest) {
    if(!insideWorkspace(workspace,record) || QFileInfo(record+".lock").isSymLink()) {
        error="Invalid recovery path.";
        return false;
    }
    auto guard = std::make_unique<QLockFile>(record+".lock");
    guard->setStaleLockTime(0);
    QFile f(record);
    if (!guard->tryLock() || !f.open(QIODevice::ReadOnly)) {
        error = "This recovery copy is no longer available.";
        return false;
    }
    const auto line=f.readLine(65536);
    const auto header=QJsonDocument::fromJson(line).object();
    if(!workspace.isEmpty()) {
        for(auto key:{"file","project"}) {
            const auto value=header[key];
            if(!value.isString() || (!value.toString().isEmpty() && !insideWorkspace(workspace,value.toString()))) {
                error="Recovery refers to a file outside the workspace.";
                return false;
            }
        }
    }
    const int size=header.contains("draftBytes") ? header["draftBytes"].toInt(-1) : 0;
    if (!header.contains("file") || size<0 || size>16*1024*1024 || f.size()-f.pos()-size>32*1024*1024) {
        error = "Invalid recovery copy.";
        return false;
    }
    const auto raw=f.read(size);
    const auto edits=QJsonDocument::fromJson(raw).object();
    if (size && edits.isEmpty()) {error="The recovery draft is damaged.";return false;}
    const auto bytes=f.readAll();
    if (!deserialize(bytes,library,scene,error)) return false;
    if(digest) {
        QCryptographicHash hash(QCryptographicHash::Sha256);
        hash.addData(line);hash.addData(raw);hash.addData(bytes);
        *digest=QString::fromLatin1(hash.result().toHex());
    }
    if (draft) *draft=edits;
    file = header["file"].toString();
    project = header["project"].toString();
    if (!QFileInfo(project).isFile() || relativeProjectScene(project,file).isEmpty()) project.clear();
    path = record;
    lock = std::move(guard);
    return true;
}

void rememberDocument(const QString &path) {
    if (path.isEmpty()) return;
    auto files = recentFiles();
    const auto absolute = QFileInfo(path).absoluteFilePath();
    files.removeAll(absolute);
    files.prepend(absolute);
    QSettings("PicoGameEngine","SceneStudio").setValue("files/recent",files.mid(0,10));
}

StartChoice welcomeScreen(QWidget *parent, const QStringList &recoveries) {
    QDialog d(parent);
    d.setWindowTitle("Welcome to Pico Scene Studio");
    auto *layout = new QVBoxLayout(&d);
    layout->setContentsMargins(22,18,22,18);
    layout->setSpacing(12);
    auto *top = new QHBoxLayout;
    auto *logo = new QLabel;
    logo->setPixmap(QPixmap(":/packaging/studio.png").scaledToWidth(60,Qt::SmoothTransformation));
    top->addWidget(logo);
    top->addWidget(new QLabel("<h2>Pico Scene Studio</h2>Design, play and package a Picoware game."),1);
    layout->addLayout(top);
    StartChoice choice;
    auto finish = [&](StartAction action, const QString &path = {}) { choice = {action,path}; d.accept(); };
    auto *actions = new QHBoxLayout;
    auto button = [&](QString label, StartAction action) {
        auto *b = new QPushButton(label);
        actions->addWidget(b);
        QObject::connect(b,&QPushButton::clicked,&d,[&,action]{finish(action);});
        return b;
    };
    button("New Game…",StartAction::NewGame)->setDefault(true);
    button("Open…",StartAction::Open);
    button("First steps",StartAction::Guide);
    layout->addLayout(actions);
    layout->addWidget(new QLabel("Try 2D Collection Game or 3D Exploration Game under New Game."));
    auto addList = [&](QString label,const QStringList &files,bool recover) {
        if (files.isEmpty()) return;
        layout->addWidget(new QLabel("<b>"+label+"</b>"));
        auto *list = new QListWidget;
        list->setAccessibleName(label);
        list->setMaximumHeight(130);
        list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        list->setTextElideMode(Qt::ElideRight);
        for (const auto &path : files) {
            QString title = QFileInfo(path).fileName()+"   ·   "+QDir::toNativeSeparators(QFileInfo(path).absolutePath());
            if (recover) {
                QFile f(path);
                if (!f.open(QIODevice::ReadOnly)) continue;
                title = QJsonDocument::fromJson(f.readLine(65536)).object()["file"].toString();
                if (title.isEmpty()) title = "Untitled";
                title = QFileInfo(path).lastModified().toString("yyyy-MM-dd hh:mm")+"   "+title;
            }
            auto *item = new QListWidgetItem(title,list);
            item->setToolTip(recover ? title : QDir::toNativeSeparators(path));
            item->setData(Qt::UserRole,path);
        }
        layout->addWidget(list);
        auto *go = new QPushButton(recover ? "Recover scene" : "Open selected");
        layout->addWidget(go);
        list->setCurrentRow(0);
        auto run = [&,list,recover] {
            if (auto *item = list->currentItem())
                finish(recover ? StartAction::Recover : StartAction::Recent,item->data(Qt::UserRole).toString());
        };
        QObject::connect(go,&QPushButton::clicked,&d,run);
        QObject::connect(list,&QListWidget::itemActivated,&d,run);
    };
    addList("Unsaved scenes",recoveries,true);
    addList("Recent projects and scenes",recentFiles(),false);
    auto *bottom = new QHBoxLayout;
    QSettings settings("PicoGameEngine","SceneStudio");
    auto *startup = new QCheckBox("Show on startup");
    startup->setChecked(settings.value("files/welcome",true).toBool());
    bottom->addWidget(startup,1);
    auto *close = new QPushButton("Continue to editor");
    bottom->addWidget(close);
    layout->addLayout(bottom);
    QObject::connect(close,&QPushButton::clicked,&d,&QDialog::reject);
    d.setMinimumWidth(505);
    d.exec();
    settings.setValue("files/welcome",startup->isChecked());
    return choice;
}

QStringList projectScenes(const QString &manifest) {
    QStringList result;
    QDirIterator it(QFileInfo(manifest).absolutePath(),{"*.picoscene"},QDir::Files|QDir::NoSymLinks,
                    QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const auto relative = relativeProjectScene(manifest,it.next());
        if (!relative.isEmpty()) result << relative;
    }
    result.sort(Qt::CaseInsensitive);
    return result;
}

void browseScenes(QWidget *parent, const QString &manifest, const QString &current, std::function<void(SceneChoice)> open) {
    auto &d=*new ToolForm(parent);
    d.setObjectName("projectBrowser");
    d.setWindowTitle("Project Browser");
    auto *layout = new QVBoxLayout(&d);
    const auto root = QFileInfo(manifest).absoluteDir();
    QString opening;
    projectOpeningScene(manifest,opening);
    auto *label = new QLabel(QFileInfo(manifest).fileName());
    label->setToolTip(QDir::toNativeSeparators(root.path()));
    label->setTextFormat(Qt::PlainText);
    label->setWordWrap(true);
    layout->addWidget(label);
    auto *list = new QListWidget;
    layout->addWidget(list);
    for (const auto &relative : projectScenes(manifest)) {
        const auto path = root.filePath(relative);
        auto *item = new QListWidgetItem(relative + (QFileInfo(path)==QFileInfo(opening) ? "   ·   Opening scene" : ""), list);
        item->setData(Qt::UserRole,path);
        if (QFileInfo(path)==QFileInfo(current)) list->setCurrentItem(item);
    }
    if (!list->currentItem()) list->setCurrentRow(0);
    layout->addWidget(new QLabel("Use File → Save as… inside this folder to add a scene."));
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Open|QDialogButtonBox::Cancel);
    auto *set = buttons->addButton("Set as opening scene",QDialogButtonBox::ActionRole);
    auto *remove=buttons->addButton("Remove Level…",QDialogButtonBox::ActionRole);
    remove->setToolTip("Move an unused level to recovery. Open a different level first.");
    QObject::connect(remove,&QPushButton::clicked,&d,[list,&d,open]{
        if(auto *item=list->currentItem()) {
            SceneChoice choice{item->data(Qt::UserRole).toString(),false,true};
            d.accept();open(choice);
        }
    });
    layout->addWidget(buttons);
    auto select = [list,&d,open](bool change) {
        if (auto *item = list->currentItem()) {
            SceneChoice choice{item->data(Qt::UserRole).toString(),change};
            d.accept();
            open(choice);
        }
    };
    QObject::connect(set,&QPushButton::clicked,&d,[select]{select(true);});
    QObject::connect(list,&QListWidget::itemActivated,&d,[select]{select(false);});
    QObject::connect(buttons,&QDialogButtonBox::accepted,&d,[select]{select(false);});
    QObject::connect(buttons,&QDialogButtonBox::rejected,&d,&QDialog::reject);
    d.resize(530,330);
    d.present();
}

QJsonObject projectInfo(const QString &manifest) {
    if (manifest.isEmpty()) return {};
    return game_input::readSettings(readJson(manifest,flow::manifestLimit).value("game").toObject());
}
QString mergeProjectSettings(QJsonObject &info,const QJsonObject &patch) {
    if(patch.isEmpty()) return "Provide at least one project setting.";
    auto next=info;
    for(auto it=patch.begin();it!=patch.end();++it) {
        const auto key=it.key();
        const auto value=it.value();
        if(key=="title" || key=="author" || key=="version") {
            if(!value.isString() || value.toString().size()>100 || value.toString().contains(QChar(0)))
                return "Use up to 100 characters for "+key+".";
            next[key]=value.toString().trimmed();
            continue;
        }
        if(key=="board" || key=="previewBoard") {
            bool valid=key=="board" && value=="auto";
            for(const auto &board:gameDisplays)
                if(value.toInt(-1)==board.id && (key=="previewBoard" || board.id!=22)) valid=true;
            if(!valid) return "Invalid "+key+". See project.boards.";
        } else if(key=="inputs") {
            const auto issue=game_input::validate(value);
            if(!issue.isEmpty()) return issue;
        } else if(key=="preview332") {
            if(!value.isBool()) return "RGB332 preview requires a boolean.";
        } else if(key=="grayLevels") {
            if(!QList<int>{0,2,4,16}.contains(value.toInt(-1))) return "Choose 0, 2, 4 or 16 gray levels.";
        } else return "Unknown project setting "+key+".";
        next[key]=value;
    }
    if(next["board"]!="auto") {
        if(patch.contains("previewBoard")) return "Preview board requires automatic board selection.";
        next.remove("previewBoard");
    }
    info=next;
    return {};
}

void editProjectInfo(QWidget *parent, QJsonObject info, std::function<void(QJsonObject)> apply,QAction *inputs) {
    auto &d=*new ToolForm(parent);
    d.setWindowTitle("Project Settings");
    auto *form = new QFormLayout(&d);
    auto field = [&](const QString &label, const QString &key) {
        auto *edit = new QLineEdit(info.value(key).toString());
        edit->setMaxLength(100);
        form->addRow(label,edit);
        return edit;
    };
    auto *name = field("Game title","title");
    auto *author = field("Author","author");
    auto *version = field("Game version","version");
    auto *manage=new QPushButton(inputs->text());
    manage->setToolTip("Edit game keys in a separate tool. Apply changes there to save them.");
    form->addRow("Game controls",manage);
    QObject::connect(manage,&QPushButton::clicked,inputs,&QAction::trigger);
    const auto target=GameTarget::read(info);
    auto *board=new QComboBox;
    auto *preview=new QComboBox;
    board->setObjectName("TargetBoard");
    preview->setObjectName("PreviewBoard");
    board->addItem("Automatic · use device screen",-1);
    for (auto screen:gameDisplays) {
        if (screen.id!=22) board->addItem(screen.label(),screen.id);
        preview->addItem(screen.label(),screen.id);
    }
    board->setCurrentIndex(board->findData(target.automatic ? -1 : target.display.id));
    preview->setCurrentIndex(preview->findData(target.display.id));
    form->addRow("Target board",board);
    form->addRow("Preview board",preview);
    auto *colors=new QComboBox;
    colors->setObjectName("OutputColors");
    colors->addItem("Device default",0);
    colors->addItem("Black and white",2);
    colors->addItem("Grayscale · 4 shades",4);
    colors->addItem("Grayscale · 16 shades",16);
    colors->setCurrentIndex(colors->findData(target.colors));
    form->addRow("Output colors",colors);
    auto *palette=new QCheckBox("Preview PicoCalc RGB332 in Play");
    palette->setChecked(target.display.preview332);
    form->addRow(palette);
    board->setMinimumWidth(310);
    auto *details=new QLabel;
    details->setObjectName("GameScreen");
    form->addRow("Game screen",details);
    auto *hint=new QLabel;
    hint->setWordWrap(true);
    form->addRow(hint);
    auto refresh=[=] {
        const bool automatic=board->currentData().toInt()<0;
        form->setRowVisible(preview,automatic);
        const int id=(automatic ? preview : board)->currentData().toInt();
        const auto screen=gameDisplays[preview->findData(id)];
        colors->setEnabled(automatic || !screen.monochrome());
        const int levels=screen.monochrome() ? 2 : colors->currentData().toInt();
        palette->setEnabled(!levels);
        const auto color=levels==0 ? QString("Color") : levels==2 ? QString("Black and white") :
                         QString("%1 grays").arg(levels);
        details->setText(screen.dimensions()+" px · "+(screen.round ? "Round" : "Rectangular")+" · "+color);
        hint->setText(automatic ? "Play uses the preview board. One exported game adapts to the screen at launch."
                               : "Play and exported games use this screen size. Choose Automatic to support other screen sizes.");
    };
    QObject::connect(board,&QComboBox::currentIndexChanged,&d,refresh);
    QObject::connect(preview,&QComboBox::currentIndexChanged,&d,refresh);
    QObject::connect(colors,&QComboBox::currentIndexChanged,&d,refresh);
    refresh();
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Save|QDialogButtonBox::Cancel);
    QObject::connect(buttons,&QDialogButtonBox::accepted,&d,&QDialog::accept);
    QObject::connect(buttons,&QDialogButtonBox::rejected,&d,&QDialog::reject);
    form->addRow(buttons);
    QObject::connect(&d,&QDialog::accepted,&d,[=]() mutable {
        QJsonObject patch{{"preview332",palette->isChecked()},{"grayLevels",colors->currentData().toInt()},{"title",name->text()},
                          {"version",version->text()},{"author",author->text()}};
        if(board->currentData().toInt()<0) {
            patch["board"]="auto";
            patch["previewBoard"]=preview->currentData().toInt();
        } else patch["board"]=board->currentData().toInt();
        if(mergeProjectSettings(info,patch).isEmpty()) apply(info);
    });
    d.present();

}

// The SD player retains mesh colliders and one sampled frame per asset.
// During a draw, distinct visible directions may coexist. Each direction
// shares one frame across copies, and only the current pose is sampled.
static qint64 roomBuffers(const Scene &room, const Library &library) {
    qint64 bytes = 0;
    QSet<QByteArray> grids;
    QHash<QString, int> instances;
    for (const auto &obj : room.objects) {
        if (obj.terrain) {
            const auto key=obj.terrainGridKey();
            if (!grids.contains(key)) {
                grids.insert(key);
                bytes+=obj.terrain->heights.size()*2 + obj.terrain->cells*obj.terrain->cells*2*40;
            }
            continue;
        }
        if (room.arena && obj.asset == "humanoid") continue;
        const auto asset = library.constFind(obj.asset);
        if (asset == library.cend() || (!asset->picoCalcMesh() && !asset->cityRoad(obj) && asset->billboard.isEmpty()))
            return -1; // Let the builder report the unsupported object.
        if (asset->billboard.isEmpty()) bytes += asset->faces.size() * 38;
        else if (++instances[obj.asset] <= asset->directions)
            bytes += asset->resolution * asset->resolution * 9 / 8;
    }
    return bytes;
}

QString largeRoomWarning(const PlayWorld &world, const Library &library) {
    for (auto room = world.rooms.cbegin(); room != world.rooms.cend(); ++room) {
        const bool streaming=std::any_of(room->rules.cbegin(),room->rules.cend(),[](const auto &v){return usesAction(v.toArray(),"stream");});
        qint64 peak=0;
        if(!room->tiles) resourceBudget(*room,library,&peak);
        const auto bytes=streaming ? peak : roomBuffers(room.value(), library);
        if(peak>=176*1024 && (streaming || bytes<176*1024))
            return QString("%1 may need %2 KiB at startup including nodes, active assets and loading workspace. "
                           "Reduce active scenery, mesh detail or rule count and verify with Device budget.")
                   .arg(room.key()).arg((peak+1023)/1024);
        if (bytes >= 176 * 1024)
            return QString("%1 may need %2 KiB for SD buffers and terrain meshes. The reference "
                "PicoCalc had about 176 KiB free before loading a room. Reduce billboard resolution "
                "or mesh detail, or split the room.")
                .arg(room.key()).arg((bytes + 1023) / 1024);
    }
    return {};
}

QStringList sceneStats(const Scene &scene, const Library &library, double renderMs) {
    if (scene.tiles) return {QString("%1 × %2 tiles, %3 gems").arg(scene.tiles->rows.first().size())
        .arg(scene.tiles->rows.size()).arg(scene.tiles->gemCount())};
    qint64 faces=0, frames=0, chunks=0, heights=0;
    QSet<QString> seen;
    for (const auto &object : scene.objects) {
        auto asset = library.constFind(object.asset);
        if (asset == library.cend()) continue;
        if (object.terrain) {
            chunks+=object.terrain->chunks.size();
            heights+=object.terrain->heights.size()*2;
        } else faces += asset->faces.size();
        if (!seen.contains(object.asset)) frames += asset->billboard.size();
        seen.insert(object.asset);
    }
    QStringList lines{QString("%1 objects · %2 triangles · %3 assets").arg(scene.objects.size()).arg(faces+chunks*128).arg(seen.size()),
        QString("Raw collider and billboard data estimate   %1 KiB").arg((faces*38+frames+1023)/1024)};
    if (chunks)
        lines << QString("Terrain · %1 chunks · %2 triangles · %3 bytes of heights before sharing")
                     .arg(chunks).arg(chunks*128).arg(heights);
    const auto buffers = roomBuffers(scene, library);
    if (buffers >= 0)
        lines << QString("%1   %2 KiB estimated").arg(chunks ? "SD colliders, frames and terrain" : "SD colliders and sampled frames")
                     .arg((buffers + 1023) / 1024);
    ActorRoom runtime;
    if (runtime.start(scene,library) && runtime.radius) {
        runtime.stream(scene.spawn);
        lines << QString("Streaming · radius %1 · %2 of %3 props active at start")
            .arg(runtime.radius).arg(runtime.level.objects.size()).arg(scene.objects.size());
        lines << "The full-room estimate includes distant props. Use Device budget in Play to check free heap.";
    }
    if (runtime.fps) lines << QString("Device budget · %1 FPS · %2 KiB minimum free heap")
                             .arg(runtime.fps).arg(runtime.minKB);
    if (renderMs>0) lines << QString("Last desktop 3D render   %1 ms").arg(renderMs,0,'f',2);
    return lines;
}
