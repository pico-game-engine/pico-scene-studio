#include "rhythm.hpp"
#include "project_assets.hpp"
#include "tool_form.hpp"
#include "game_flow.hpp"
#include "game_package.hpp"
#include "actors.hpp"
#include "studio_tools.hpp"
#include "input_map.hpp"
#include <QCheckBox>
#include <QDateTime>
#include <QCryptographicHash>
#include <QDialog>
#include <QStackedWidget>
#include <QFileDialog>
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
#include <algorithm>

// Keep the dialog, its controls and all signal connections alive together.
// Only split a top-level form. Workspaces with their own nested bars manage them.
void ToolShelf::pinDraftButtons(QDialog *tool)
{
    auto *layout = tool->layout();
    if (!layout) return;
    const auto boxes = tool->findChildren<QDialogButtonBox *>(QString(), Qt::FindDirectChildrenOnly);
    for (auto *box : boxes)
    {
        if (layout->indexOf(box) < 0 || !box->button(QDialogButtonBox::Cancel)) continue;
        const auto buttons = box->buttons();
        if (std::none_of(buttons.begin(), buttons.end(), [box](auto *b) {
            return box->buttonRole(b) == QDialogButtonBox::ApplyRole;
        })) continue;

        layout->removeWidget(box);
        auto *fields = new QWidget;
        fields->setLayout(layout);
        auto *scroll = new QScrollArea;
        scroll->setObjectName("DraftFields");
        scroll->setFrameShape(QFrame::NoFrame);
        scroll->setWidgetResizable(true);
        scroll->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Ignored);
        scroll->setWidget(fields);
        // Keep the shelf's initial width estimate based on the actual fields.
        tool->setProperty("draftWidth", fields->minimumSizeHint().width());
        auto *outer = new QVBoxLayout(tool);
        outer->setContentsMargins(0, 0, 0, 0);
        outer->setSpacing(0);
        outer->addWidget(scroll, 1);
        auto *footer = new QHBoxLayout;
        footer->setContentsMargins(5, 3, 5, 4);
        footer->addWidget(box);
        outer->addLayout(footer);
        return;
    }
}

namespace
{
    QDir recoveryDir()
    {
        return QDir(QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation) + "/recovery");
    }
    QStringList recentFiles()
    {
        auto files = QSettings("PicoGameEngine", "SceneStudio").value("files/recent").toStringList();
        files.removeIf([](const QString &path)
                       { return !QFileInfo(path).isFile(); });
        return files;
    }
    QJsonObject readJson(const QString &path, qint64 limit)
    {
        if (path.isEmpty())
            return {};
        QFile f(path);
        if (!f.open(QIODevice::ReadOnly) || f.size() > limit)
            return {};
        return QJsonDocument::fromJson(f.readAll()).object();
    }
}

bool SceneRecovery::snapshot(const QString &file, const QString &project, const QByteArray &scene, const QJsonObject &draft)
{
    const auto extra = draft.isEmpty() ? QByteArray() : QJsonDocument(draft).toJson(QJsonDocument::Compact);
    if (extra.size() > 16 * 1024 * 1024)
        return false;
    if (scene.isEmpty() || scene.size() > 32 * 1024 * 1024)
        return false;
    if (!lock)
    {
        owner = project_assets::projectId(project);
        auto dir = recoveryDir();
        const auto local = project_assets::directory(project, ".studio/recovery");
        if (!local.isEmpty() && QFileInfo(local).isWritable())
        {
            dir = QDir(local);
            QSettings settings("PicoGameEngine", "SceneStudio");
            auto paths = settings.value("files/recoveryFolders").toStringList();
            if (!paths.contains(local))
            {
                paths << local;
                settings.setValue("files/recoveryFolders", paths);
                settings.sync();
            }
        }
        if (!dir.mkpath("."))
            return false;
        path = dir.filePath(QUuid::createUuid().toString(QUuid::WithoutBraces) + ".snapshot");
        auto guard = std::make_unique<QLockFile>(path + ".lock");
        guard->setStaleLockTime(0);
        if (!guard->tryLock())
            return false;
        lock = std::move(guard);
    }
    const auto header = QJsonDocument(QJsonObject{{"file", file}, {"project", project}, {"assetProject", owner}, {"draftBytes", extra.size()}}).toJson(QJsonDocument::Compact) + '\n';
    QSaveFile out(path);
    return out.open(QIODevice::WriteOnly) && out.write(header) == header.size() &&
           out.write(extra) == extra.size() && out.write(scene) == scene.size() && out.commit();
}

void SceneRecovery::clear()
{
    if (lock)
        QFile::remove(path);
    lock.reset();
    path.clear();
    owner.clear();
}

static bool insideWorkspace(const QString &root, const QString &path)
{
    if (root.isEmpty())
        return true;
    QFileInfo info(path);
    if (!info.isAbsolute() || info.isSymLink() || info.fileName().isEmpty() ||
        info.fileName() == ".." || info.fileName() == "." || path.contains(QChar(0)))
        return false;
    const auto parent = info.absoluteDir().canonicalPath();
    if (parent.isEmpty())
        return false;
    const auto relative = QDir(root).relativeFilePath(QDir(parent).filePath(info.fileName()));
    return !QDir::isAbsolutePath(relative) && relative != ".." && !relative.startsWith("../");
}

QStringList SceneRecovery::available(const QString &workspace, const QString &project)
{
    QStringList result;
    QSettings settings("PicoGameEngine", "SceneStudio");
    auto folders = settings.value("files/recoveryFolders").toStringList();
    folders.prepend(recoveryDir().absolutePath());
    if (!workspace.isEmpty())
    {
        folders.prepend(QDir(workspace).filePath(".studio/recovery"));
        if (!project.isEmpty() && insideWorkspace(workspace, project))
            folders.prepend(QFileInfo(project).absoluteDir().filePath(".studio/recovery"));
    }
    folders.removeDuplicates();
    for (const auto &folder : folders)
    {
        const QDir dir(folder);
        if (!dir.exists() || QFileInfo(folder).isSymLink())
            continue;
        if (!insideWorkspace(workspace, dir.filePath("session.snapshot")))
            continue;
        for (const auto &f : dir.entryInfoList({"*.snapshot"}, QDir::Files | QDir::NoSymLinks, QDir::Time))
        {
            if (QFileInfo(f.filePath() + ".lock").isSymLink())
                continue;
            QLockFile guard(f.filePath() + ".lock");
            guard.setStaleLockTime(0);
            if (guard.tryLock())
                result << f.filePath();
        }
    }
    return result;
}

bool SceneRecovery::claim(const QString &record, QString &file, QString &project, Library &library,
                          Scene &scene, QString &error, QJsonObject *draft, const QString &workspace, QString *digest)
{
    if (!insideWorkspace(workspace, record) || QFileInfo(record + ".lock").isSymLink())
    {
        error = "Invalid recovery path.";
        return false;
    }
    auto guard = std::make_unique<QLockFile>(record + ".lock");
    guard->setStaleLockTime(0);
    QFile f(record);
    if (!guard->tryLock() || !f.open(QIODevice::ReadOnly))
    {
        error = "This recovery copy is no longer available.";
        return false;
    }
    const auto line = f.readLine(65536);
    const auto header = QJsonDocument::fromJson(line).object();
    if (!workspace.isEmpty())
    {
        for (auto key : {"file", "project"})
        {
            const auto value = header[key];
            if (!value.isString() || (!value.toString().isEmpty() && !insideWorkspace(workspace, value.toString())))
            {
                error = "Recovery refers to a file outside the workspace.";
                return false;
            }
        }
    }
    const int size = header.contains("draftBytes") ? header["draftBytes"].toInt(-1) : 0;
    if (!header.contains("file") || size < 0 || size > 16 * 1024 * 1024 || f.size() - f.pos() - size > 32 * 1024 * 1024)
    {
        error = "Invalid recovery copy.";
        return false;
    }
    const auto raw = f.read(size);
    const auto edits = QJsonDocument::fromJson(raw).object();
    if (size && edits.isEmpty())
    {
        error = "The recovery draft is damaged.";
        return false;
    }
    const auto bytes = f.readAll();
    if (!deserialize(bytes, library, scene, error))
        return false;
    if (digest)
    {
        QCryptographicHash hash(QCryptographicHash::Sha256);
        hash.addData(line);
        hash.addData(raw);
        hash.addData(bytes);
        // Bind the comparison to the files shown at preview time as well.
        for (auto key : {"file", "project"})
        {
            const auto source = header[key].toString();
            QFile disk(source);
            QCryptographicHash saved(QCryptographicHash::Sha256);
            if (!source.isEmpty() && QFileInfo(source).isFile() && disk.open(QIODevice::ReadOnly) &&
                disk.size() <= 32 * 1024 * 1024 && saved.addData(&disk))
                hash.addData(saved.result());
            else
                hash.addData(QByteArray(32, '\0'));
        }
        *digest = QString::fromLatin1(hash.result().toHex());
    }
    if (draft)
        *draft = edits;
    file = header["file"].toString();
    project = header["project"].toString();
    if (!QFileInfo(project).isFile() || relativeProjectScene(project, file).isEmpty())
        project.clear();
    owner = header["assetProject"].toString();
    path = record;
    lock = std::move(guard);
    return true;
}

void rememberDocument(const QString &path)
{
    if (path.isEmpty())
        return;
    auto files = recentFiles();
    const auto absolute = QFileInfo(path).absoluteFilePath();
    files.removeAll(absolute);
    files.prepend(absolute);
    QSettings("PicoGameEngine", "SceneStudio").setValue("files/recent", files.mid(0, 10));
}

void welcomeScreen(QWidget *parent, const QStringList &recoveries, CopyReview review, std::function<void(StartChoice)> choose)
{
    if (ToolForm::resume(parent, "Welcome"))
        return;
    auto &d = *new ToolForm(parent);
    d.setObjectName("Welcome");
    d.setProperty("workspaceTool", true);
    d.setWindowTitle("Welcome to Pico Scene Studio");
    auto finish = [choose, &d](StartAction action, QString path = {})
    { d.accept();choose({action,path}); };
    auto *stack = new QStackedWidget;
    auto *shell = new QVBoxLayout(&d);
    shell->setContentsMargins(0, 0, 0, 0);
    shell->addWidget(stack);
    auto *home = new QWidget;
    auto *page = new QWidget;
    stack->addWidget(home);
    stack->addWidget(page);
    auto *form = new QVBoxLayout(page);
    auto *heading = new QLabel;
    form->addWidget(heading);
    auto *zipLabel = new QLabel("Project ZIP");
    form->addWidget(zipLabel);
    auto *zip = new QLineEdit;
    zipLabel->setBuddy(zip);
    zip->setAccessibleName("Project ZIP");
    zip->setPlaceholderText("Path to an editable project ZIP");
    auto *browse = new QPushButton("Browse…");
    auto *source = new QHBoxLayout;
    source->addWidget(zip, 1);
    source->addWidget(browse);
    form->addLayout(source);
    auto *folderLabel = new QLabel("New project folder");
    form->addWidget(folderLabel);
    auto *folder = new QLineEdit;
    folderLabel->setBuddy(folder);
    folder->setAccessibleName("New project folder");
    folder->setPlaceholderText("New project folder");
    form->addWidget(folder);
    auto *check = new QPushButton("Preview archive");
    form->addWidget(check);
    auto *summary = new QLabel;
    summary->setTextFormat(Qt::PlainText);
    summary->setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::TextSelectableByKeyboard);
    summary->setWordWrap(true);
    summary->setAlignment(Qt::AlignTop | Qt::AlignLeft);
    summary->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    form->addWidget(summary, 1);
    auto *apply = new QPushButton;
    auto *cancel = new QPushButton("Cancel");
    auto *buttons = new QHBoxLayout;
    buttons->addWidget(cancel);
    buttons->addWidget(apply);
    form->addLayout(buttons);
    struct Preview
    {
        QString record;
        QJsonObject ticket;
        QPointer<QWidget> origin;
    };
    auto &preview = d.keep<Preview>();
    auto reset = [=, &preview]
    {
        preview.ticket = {};
        apply->setEnabled(false);
        summary->clear();
    };
    QObject::connect(zip, &QLineEdit::textChanged, &d, [=](const QString &text)
                     {
        reset();
        const QFileInfo f(text);
        auto parent=f.absoluteDir();
        if(!parent.entryList({"*.picoproject"},QDir::Files).isEmpty())parent.cdUp();
        folder->setText(text.isEmpty()?QString():parent.filePath(f.completeBaseName()+"-restored")); });
    QObject::connect(folder, &QLineEdit::textChanged, &d, reset);
    QObject::connect(browse, &QPushButton::clicked, &d, [=, &d]
                     {
        auto *picker=new QFileDialog(&d,"Choose an editable project ZIP",{},"Editable project (*.zip)");
        picker->setAttribute(Qt::WA_DeleteOnClose);
        picker->setFileMode(QFileDialog::ExistingFile);
        QObject::connect(picker,&QFileDialog::fileSelected,zip,&QLineEdit::setText);
        picker->show(); });
    auto run = [=, &preview, &d](bool confirm)
    {
        const bool archive = preview.record.isEmpty();
        if (archive && (zip->text().isEmpty() || folder->text().isEmpty()))
        {
            summary->setText("Choose an editable ZIP and a new folder.");
            return;
        }
        QJsonObject result;
        const auto issue = review(archive ? zip->text() : preview.record, archive ? folder->text() : QString(),
                                  confirm ? preview.ticket : QJsonObject{}, result);
        reset();
        if (!issue.isEmpty())
        {
            summary->setText(issue);
            return;
        }
        if (confirm)
        {
            if (archive)
                finish(StartAction::Recent, result["project"].toString());
            else
                d.accept();
            return;
        }
        preview.ticket = {{"revision", result["revision"]}, {"digest", result["digest"]}};
        QStringList lines;
        if (archive)
        {
            const auto rooms = result["rooms"].toArray().size();
            lines << QFileInfo(result["project"].toString()).fileName()
                  << QString("%1 files · %2").arg(result["files"].toInt()).arg(rooms == 1 ? "1 room" : QString::number(rooms) + " rooms")
                  << (result["indexed"].toBool() ? "All checksums match." : "Older ZIP without a checksum list. Room and file checks passed.");
        }
        else
        {
            const auto doc = result["document"].toObject();
            auto changes = result["changes"].toVariant().toStringList();
            const QMap<QString, QString> labels{{"nodeLayout", "node layout"}, {"audioSources", "audio sources"}, {"spawn", "player start"}, {"objects", "objects"}, {"cast", "characters"}, {"art", "artwork"}};
            const auto details = result["details"].toObject();
            for (auto &key : changes)
            {
                const auto value = details[key].toString();
                key = labels.value(key, key);
                if (!value.isEmpty())
                    key += "  " + value;
            }
            const auto drafts = result["drafts"].toObject().keys();
            lines << (result["scene"].toString().isEmpty() ? "Untitled" : QFileInfo(result["scene"].toString()).fileName());
            if (doc.contains("tiles"))
                lines << "Tile game · " + doc["tiles"].toObject()["title"].toString();
            else if (doc.contains("adventure"))
                lines << "Adventure · " + doc["adventure"].toObject()["name"].toString();
            else
            {
                const auto count = doc["objects"].toArray().size();
                lines << (count == 1 ? "3D scene · 1 object" : QString("3D scene · %1 objects").arg(count));
            }
            if (!result["savedSceneAvailable"].toBool())
                lines << "No readable saved scene to compare.";
            else
                lines << (changes.isEmpty() ? "Matches the saved scene." : "Changes from the saved scene\n" + changes.join("\n"));
            if (!drafts.isEmpty())
                lines << "Pending drafts · " + drafts.join(", ");
            lines << "Recovery opens an unsaved copy. Save it under a new name.";
        }
        summary->setText(lines.join("\n\n"));
        apply->setEnabled(true);
        apply->setFocus();
    };
    auto begin = [=, &preview](const QString &record, QWidget *origin)
    {
        reset();
        preview.record = record;
        preview.origin = origin;
        const bool archive = record.isEmpty();
        heading->setText(archive ? "<b>Restore a project archive</b>" : "<b>Preview recovery</b>");
        zipLabel->setVisible(archive);
        folderLabel->setVisible(archive);
        zip->setVisible(archive);
        browse->setVisible(archive);
        folder->setVisible(archive);
        check->setVisible(archive);
        apply->setText(archive ? "Restore and open" : "Recover scene");
        stack->setCurrentWidget(page);
        if (archive)
            zip->setFocus();
        else
            run(false);
    };
    QObject::connect(check, &QPushButton::clicked, &d, [run]
                     { run(false); });
    QObject::connect(apply, &QPushButton::clicked, &d, [run]
                     { run(true); });
    QObject::connect(cancel, &QPushButton::clicked, &d, [=, &preview]
                     {
        reset();
        stack->setCurrentWidget(home);
        if(preview.origin)preview.origin->setFocus(); });
    auto *layout = new QVBoxLayout(home);

    layout->setContentsMargins(22, 18, 22, 18);
    layout->setSpacing(12);
    auto *top = new QHBoxLayout;
    auto *logo = new QLabel;
    logo->setPixmap(QPixmap(":/packaging/studio.png").scaledToWidth(60, Qt::SmoothTransformation));
    top->addWidget(logo);
    top->addWidget(new QLabel("<h2>Pico Scene Studio</h2>Design, play and package a Picoware game."), 1);
    layout->addLayout(top);
    auto *actions = new QHBoxLayout;
    auto button = [&](QString label, StartAction action)
    {
        auto *b = new QPushButton(label);
        actions->addWidget(b);
        QObject::connect(b, &QPushButton::clicked, &d, [finish, action]
                         { finish(action); });
        return b;
    };
    auto *create = button("New Game…", StartAction::NewGame);
    button("Examples…", StartAction::Examples);
    button("Open…", StartAction::Open);
    button("First steps", StartAction::Guide);
    layout->addLayout(actions);
    layout->addWidget(new QLabel("New Game starts empty. Examples opens an editable copy of a sample game."));
    auto *restore = new QPushButton("Restore project ZIP…");
    layout->addWidget(restore);
    QObject::connect(restore, &QPushButton::clicked, &d, [begin, restore]
                     { begin({}, restore); });
    auto addList = [&](QString label, const QStringList &files, bool recover)
    {
        if (files.isEmpty())
            return;
        layout->addWidget(new QLabel("<b>" + label + "</b>"));
        auto *list = new QListWidget;
        list->setAccessibleName(label);
        list->setMaximumHeight(130);
        list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        list->setTextElideMode(Qt::ElideRight);
        for (const auto &path : files)
        {
            QString title = QFileInfo(path).fileName() + "   ·   " + QDir::toNativeSeparators(QFileInfo(path).absolutePath());
            if (recover)
            {
                QFile f(path);
                if (!f.open(QIODevice::ReadOnly))
                    continue;
                title = QJsonDocument::fromJson(f.readLine(65536)).object()["file"].toString();
                if (title.isEmpty())
                    title = "Untitled";
                title = QFileInfo(path).lastModified().toString("yyyy-MM-dd hh:mm") + "   " + title;
            }
            auto *item = new QListWidgetItem(title, list);
            item->setToolTip(recover ? title : QDir::toNativeSeparators(path));
            item->setData(Qt::UserRole, path);
        }
        layout->addWidget(list);
        auto *go = new QPushButton(recover ? "Preview recovery" : "Open selected");
        layout->addWidget(go);
        list->setCurrentRow(0);
        auto run = [finish, list, recover, begin]
        {
            if (auto *item = list->currentItem())
            {
                const auto path = item->data(Qt::UserRole).toString();
                if (recover)
                    begin(path, list);
                else
                    finish(StartAction::Recent, path);
            }
        };
        QObject::connect(go, &QPushButton::clicked, &d, run);
        QObject::connect(list, &QListWidget::itemActivated, &d, run);
    };
    addList("Unsaved scenes", recoveries, true);
    addList("Recent projects and scenes", recentFiles(), false);
    auto *bottom = new QHBoxLayout;
    QSettings settings("PicoGameEngine", "SceneStudio");
    auto *startup = new QCheckBox("Show on startup");
    startup->setChecked(settings.value("files/welcome", false).toBool());
    bottom->addWidget(startup, 1);
    auto *close = new QPushButton("Continue to editor");
    bottom->addWidget(close);
    layout->addLayout(bottom);
    QObject::connect(close, &QPushButton::clicked, &d, &QDialog::reject);
    QObject::connect(startup, &QCheckBox::toggled, &d, [](bool show)
                     { QSettings("PicoGameEngine", "SceneStudio").setValue("files/welcome", show); });
    d.present();
    create->setFocus();
}

QStringList projectScenes(const QString &manifest)
{
    QStringList result;
    QDirIterator it(QFileInfo(manifest).absolutePath(), {"*.picoscene"}, QDir::Files | QDir::NoSymLinks,
                    QDirIterator::Subdirectories);
    while (it.hasNext())
    {
        const auto relative = relativeProjectScene(manifest, it.next());
        // Recovery backups are not project scenes.
        if (!relative.isEmpty() && !relative.startsWith(".studio/"))
            result << relative;
    }
    result.sort(Qt::CaseInsensitive);
    return result;
}

QJsonObject projectInfo(const QString &manifest)
{
    if (manifest.isEmpty())
        return {};
    const auto header=readJson(manifest, flow::manifestLimit);
    auto info = game_input::readSettings(header.value("game").toObject());
    info["appId"]=GamePackage::projectApp(manifest,info,!header.contains("flow") &&
        (info["king"].toBool() || info["adventure"].toBool()));
    // Converted scenes and older non-adventure examples predate this setting.
    if (!info.contains("blankAdventure") && !info.value("king").toBool() && !info.value("adventure").toBool())
        info["blankAdventure"] = true;
    return info;
}
QString mergeProjectSettings(QJsonObject &info, const QJsonObject &patch)
{
    if (patch.isEmpty())
        return "Provide at least one project setting.";
    auto next = info;
    for (auto it = patch.begin(); it != patch.end(); ++it)
    {
        const auto key = it.key();
        const auto value = it.value();
        if (key == "title" || key == "author" || key == "version")
        {
            if (!value.isString() || value.toString().size() > 100 || value.toString().contains(QChar(0)))
                return "Use up to 100 characters for " + key + ".";
            next[key] = value.toString().trimmed();
            continue;
        }
        if (key == "appId") {
            if(!GamePackage::validAppId(value.toString()))
                return "Start the app ID with Game_ and use 1–192 letters A–Z, digits or underscores after it.";
        }
        else if (key == "board" || key == "previewBoard")
        {
            bool valid = key == "board" && value == "auto";
            for (const auto &board : gameDisplays)
                if (value.toInt(-1) == board.id && (key == "previewBoard" || board.id != 22))
                    valid = true;
            if (!valid)
                return "Invalid " + key + ". See project.boards.";
        }
        else if (key == "inputs")
        {
            const auto issue = game_input::validate(value);
            if (!issue.isEmpty())
                return issue;
        }
        else if (key == "preview332")
        {
            if (!value.isBool())
                return "RGB332 preview requires a boolean.";
        }
        else if (key == "grayLevels")
        {
            if (!QList<int>{0, 2, 4, 16}.contains(value.toInt(-1)))
                return "Choose 0, 2, 4 or 16 gray levels.";
        }
        else
            return "Unknown project setting " + key + ".";
        next[key] = value;
    }
    if (next["board"] != "auto")
    {
        if (patch.contains("previewBoard"))
            return "Preview board requires automatic board selection.";
        next.remove("previewBoard");
    }
    info = next;
    return {};
}

void editProjectInfo(QWidget *parent, QJsonObject info, std::function<void(QJsonObject)> apply, QAction *inputs)
{
    auto &d = *new ToolForm(parent);
    d.setWindowTitle("Project Settings");
    auto *form = new QFormLayout(&d);
    auto field = [&](const QString &label, const QString &key)
    {
        auto *edit = new QLineEdit(info.value(key).toString());
        edit->setMaxLength(key=="appId"?197:100);
        form->addRow(label, edit);
        return edit;
    };
    auto *name = field("Game title", "title");
    auto *appId = field("App ID", "appId");
    appId->setObjectName("ProjectAppId");
    appId->setAccessibleName("App ID");
    appId->setToolTip("Games entry and SD filename prefix. Changing it selects a different save.");
    auto *identity=new QLabel;
    identity->setWordWrap(true);
    form->addRow(identity);
    auto *author = field("Author", "author");
    auto *version = field("Game version", "version");
    auto *manage = new QPushButton(inputs->text());
    manage->setToolTip("Edit game keys in a separate tool. Apply changes there to save them.");
    form->addRow("Game controls", manage);
    QObject::connect(manage, &QPushButton::clicked, inputs, &QAction::trigger);
    const auto target = GameTarget::read(info);
    auto *board = new QComboBox;
    auto *preview = new QComboBox;
    board->setObjectName("TargetBoard");
    preview->setObjectName("PreviewBoard");
    board->addItem("Automatic · use device screen", -1);
    for (auto screen : gameDisplays)
    {
        if (screen.id != 22)
            board->addItem(screen.label(), screen.id);
        preview->addItem(screen.label(), screen.id);
    }
    board->setCurrentIndex(board->findData(target.automatic ? -1 : target.display.id));
    preview->setCurrentIndex(preview->findData(target.display.id));
    form->addRow("Target board", board);
    form->addRow("Preview board", preview);
    auto *colors = new QComboBox;
    colors->setObjectName("OutputColors");
    colors->addItem("Device default", 0);
    colors->addItem("Black and white", 2);
    colors->addItem("Grayscale · 4 shades", 4);
    colors->addItem("Grayscale · 16 shades", 16);
    colors->setCurrentIndex(colors->findData(target.colors));
    form->addRow("Output colors", colors);
    auto *palette = new QCheckBox("Preview PicoCalc RGB332 in Play");
    palette->setChecked(target.display.preview332);
    form->addRow(palette);
    board->setMinimumWidth(310);
    auto *details = new QLabel;
    details->setObjectName("GameScreen");
    form->addRow("Game screen", details);
    auto *hint = new QLabel;
    hint->setWordWrap(true);
    form->addRow(hint);
    auto refresh = [=]
    {
        const bool automatic = board->currentData().toInt() < 0;
        form->setRowVisible(preview, automatic);
        const int id = (automatic ? preview : board)->currentData().toInt();
        const auto screen = gameDisplays[preview->findData(id)];
        colors->setEnabled(automatic || !screen.monochrome());
        const int levels = screen.monochrome() ? 2 : colors->currentData().toInt();
        palette->setEnabled(!levels);
        const auto color = levels == 0 ? QString("Color") : levels == 2 ? QString("Black and white")
                                                                        : QString("%1 grays").arg(levels);
        details->setText(screen.dimensions() + " px · " + (screen.round ? "Round" : "Rectangular") + " · " + color);
        hint->setText(automatic ? "Play uses the preview board. One exported game adapts to the screen at launch."
                                : "Play and exported games use this screen size. Choose Automatic to support other screen sizes.");
    };
    QObject::connect(board, &QComboBox::currentIndexChanged, &d, refresh);
    QObject::connect(preview, &QComboBox::currentIndexChanged, &d, refresh);
    QObject::connect(colors, &QComboBox::currentIndexChanged, &d, refresh);
    refresh();
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel);
    auto validateId=[=] {
        auto draft=info;
        const auto issue=mergeProjectSettings(draft,{{"appId",appId->text()}});
        buttons->button(QDialogButtonBox::Save)->setEnabled(issue.isEmpty());
        identity->setText(!issue.isEmpty()?issue:info["appId"]==appId->text()?
            "ZIP names do not change the Games entry.":"Changing the ID selects a different game and save on the SD card.");
    };
    QObject::connect(appId,&QLineEdit::textChanged,&d,validateId);
    validateId();
    QObject::connect(buttons, &QDialogButtonBox::accepted, &d, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &d, &QDialog::reject);
    form->addRow(buttons);
    QObject::connect(&d, &QDialog::accepted, &d, [=]() mutable
                     {
        QJsonObject patch{{"appId",appId->text()},{"preview332",palette->isChecked()},{"grayLevels",colors->currentData().toInt()},{"title",name->text()},
                          {"version",version->text()},{"author",author->text()}};
        if(board->currentData().toInt()<0) {
            patch["board"]="auto";
            patch["previewBoard"]=preview->currentData().toInt();
        } else patch["board"]=board->currentData().toInt();
        if(mergeProjectSettings(info,patch).isEmpty()) apply(info); });
    d.present();
}

// The SD player retains mesh colliders and one sampled frame per asset.
// During a draw, distinct visible directions may coexist. Each direction
// shares one frame across copies, and only the current pose is sampled.
static qint64 roomBuffers(const Scene &room, const Library &library)
{
    qint64 bytes = 0;
    QSet<QByteArray> grids;
    QHash<QString, int> instances;
    for (const auto &obj : room.objects)
    {
        if (obj.terrain)
        {
            const auto key = obj.terrainGridKey();
            if (!grids.contains(key))
            {
                grids.insert(key);
                bytes += obj.terrain->heights.size() * 2 + obj.terrain->cells * obj.terrain->cells * 2 * 40;
            }
            continue;
        }
        if (room.arena && obj.asset == "humanoid")
            continue;
        const auto asset = library.constFind(obj.asset);
        if (asset == library.cend() || (!asset->picoCalcMesh() && !asset->cityRoad(obj) && asset->billboard.isEmpty()))
            return -1; // Let the builder report the unsupported object.
        if (asset->billboard.isEmpty())
            bytes += asset->faces.size() * 38;
        else if (++instances[obj.asset] <= asset->directions)
            bytes += asset->resolution * asset->resolution * 9 / 8;
    }
    return bytes;
}

QString largeRoomWarning(const PlayWorld &world, const Library &library)
{
    for (auto room = world.rooms.cbegin(); room != world.rooms.cend(); ++room)
    {
        const bool streaming = std::any_of(room->rules.cbegin(), room->rules.cend(), [](const auto &v)
                                           { return usesAction(v.toArray(), "stream"); });
        qint64 peak = 0;
        if (!room->tiles)
            resourceBudget(*room, library, &peak);
        const auto bytes = streaming ? peak : roomBuffers(room.value(), library);
        if (peak >= 176 * 1024 && (streaming || bytes < 176 * 1024))
            return QString("%1 may need %2 KiB at startup including nodes, active assets and loading workspace. "
                           "Reduce active scenery, mesh detail or rule count and verify with Device budget.")
                .arg(room.key())
                .arg((peak + 1023) / 1024);
        if (bytes >= 176 * 1024)
            return QString("%1 may need %2 KiB for SD buffers and terrain meshes. The reference "
                           "PicoCalc had about 176 KiB free before loading a room. Reduce billboard resolution "
                           "or mesh detail, or split the room.")
                .arg(room.key())
                .arg((bytes + 1023) / 1024);
    }
    return {};
}

QStringList sceneStats(const Scene &scene, const Library &library, double renderMs)
{
    if (scene.tiles && !scene.tiles->beatmap.isEmpty())
        return {rhythm::summary(*scene.tiles)};
    if (scene.tiles)
        return {QString("%1 × %2 tiles, %3 gems").arg(scene.tiles->rows.first().size()).arg(scene.tiles->rows.size()).arg(scene.tiles->gemCount())};
    qint64 faces = 0, frames = 0, chunks = 0, heights = 0;
    QSet<QString> seen;
    for (const auto &object : scene.objects)
    {
        auto asset = library.constFind(object.asset);
        if (asset == library.cend())
            continue;
        if (object.terrain)
        {
            chunks += object.terrain->chunks.size();
            heights += object.terrain->heights.size() * 2;
        }
        else
            faces += asset->faces.size();
        if (!seen.contains(object.asset))
            frames += asset->billboard.size();
        seen.insert(object.asset);
    }
    QStringList lines{QString("%1 objects · %2 triangles · %3 assets").arg(scene.objects.size()).arg(faces + chunks * 128).arg(seen.size()),
                      QString("Raw collider and billboard data estimate   %1 KiB").arg((faces * 38 + frames + 1023) / 1024)};
    if (chunks)
        lines << QString("Terrain · %1 chunks · %2 triangles · %3 bytes of heights before sharing")
                     .arg(chunks)
                     .arg(chunks * 128)
                     .arg(heights);
    const auto buffers = roomBuffers(scene, library);
    if (buffers >= 0)
        lines << QString("%1   %2 KiB estimated").arg(chunks ? "SD colliders, frames and terrain" : "SD colliders and sampled frames").arg((buffers + 1023) / 1024);
    ActorRoom runtime;
    if (runtime.start(scene, library) && runtime.radius)
    {
        runtime.stream(scene.spawn);
        lines << QString("Streaming · radius %1 · %2 of %3 props active at start")
                     .arg(runtime.radius)
                     .arg(runtime.level.objects.size())
                     .arg(scene.objects.size());
        lines << "The full-room estimate includes distant props. Use Device budget in Play to check free heap.";
    }
    if (runtime.fps)
        lines << QString("Device budget · %1 FPS · %2 KiB minimum free heap")
                     .arg(runtime.fps)
                     .arg(runtime.minKB);
    if (renderMs > 0)
        lines << QString("Last desktop 3D render   %1 ms").arg(renderMs, 0, 'f', 2);
    return lines;
}
