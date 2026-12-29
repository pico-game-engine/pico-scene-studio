#include "project_assets.hpp"
#include "studio_tools.hpp"
#include "game_flow.hpp"
#include "shared_audio.hpp"
#include "king.hpp"
#include "node_graph.hpp"
#include <QCryptographicHash>
#include <QJsonDocument>
#include <QTemporaryDir>
#include <archive.h>
#include <archive_entry.h>

namespace project_assets {
// Run the normal loaders against the isolated tree before making it visible.
// Check unused rooms too. Play only traverses the reachable part of Game Flow.
QString validateCopy(const QString &manifest,Library library) {
    QString opening;
    auto issue=projectOpeningScene(manifest,opening);
    if(!issue.isEmpty())return issue;
    const auto root=QFileInfo(manifest).absoluteDir();
    const auto owner=projectId(manifest);
    const auto scenes=projectScenes(manifest);
    QFile file(manifest);
    if(!file.open(QIODevice::ReadOnly))return file.errorString();
    const auto header=QJsonDocument::fromJson(file.readAll()).object();
    if(header.contains("assetProject") && owner.isEmpty())return "Invalid project identity.";
    if(header.contains("flow") && !header["flow"].isObject())return "Invalid Game Flow.";
    auto graph=flow::savedGraph(header);
    if(!owner.isEmpty() && !graph.isEmpty()) {
        issue=Store(root).decodeFlow(graph);
        if(!issue.isEmpty())return issue;
    }
    for(const auto &item:graph) {
        const auto node=item.toObject();
        if(node["kind"]=="level" && !scenes.contains(node["scene"].toString()))
            return "Missing Game Flow level "+node["scene"].toString();
    }
    // An editable draft can be unfinished. Check source dependencies without
    // requiring the level to pass all the checks for publishing a game.
    bool clips=header.contains("sharedClips");
    QMap<QString,Scene> sets;
    for(const auto &name:scenes) {
        const auto path=root.filePath(name);
        QFile room(path);
        if(!room.open(QIODevice::ReadOnly) || room.size()>32*1024*1024)return "Cannot read "+name;
        const auto doc=QJsonDocument::fromJson(room.readAll()).object();
        if(doc["version"]==11 && (owner.isEmpty() || doc["assetProject"]!=owner))
            return "Wrong project identity in "+name;
        if(doc.contains("clipLinks")) {
            if(!doc["clipLinks"].isObject())return "Invalid clip links in "+name;
            clips=true;
        }
        Scene scene;
        issue=readSceneFile(path,library,scene);
        if(!issue.isEmpty())return name+" · "+issue;
        if(!scene.adventure.isEmpty()) {
            king::background(manifest,scene.adventure,issue);
            if(issue.isEmpty())issue=king::checkClips(manifest,scene.adventure);
        } else {
            if(logic::decode(scene.nodeLayout).size()!=scene.nodeLayout.size())
                return name+" · Invalid saved node layout.";
            for(const auto &obj:scene.objects)
                if(!obj.event.destination.isEmpty() && !scenes.contains(obj.event.destination))
                    return name+" · Missing destination "+obj.event.destination;
            issue=loadCutsceneSets(manifest,name,scene.rules,library,sets);
        }
        if(!issue.isEmpty())return name+" · "+issue;
    }
    if(clips && !owner.isEmpty()) {
        QJsonObject report;
        ClipUndo undo;
        issue=sharedAudio(manifest,{},report,undo);
        if(!issue.isEmpty())return issue;
        const auto problems=report["issues"].toArray();
        if(!problems.isEmpty())return problems.first().toObject()["issue"].toString();
        for(const auto &clip:report["clips"].toArray())
            if(clip.toObject().contains("issue"))return clip.toObject()["issue"].toString();
    }
    return {};
}

static bool sourceName(const QString &name) {
    if(name.isEmpty() || name.size()>1024 || name.contains('\\') || name.contains(':') ||
       QDir::isAbsolutePath(name) || QDir::cleanPath(name)!=name)return false;
    for(const auto &part:name.split('/'))
        if(part.isEmpty() || part.startsWith('.') || part.endsWith('.') || part.endsWith(' '))return false;
    return name=="studio-checksums.json" ||
           (name.endsWith(".picoproject") && !name.contains('/')) ||
           name.endsWith(".picoscene",Qt::CaseInsensitive) ||
           name.startsWith("assets/") || name.startsWith("prefabs/") || name.startsWith("graphs/");
}

QString restoreArchive(const QString &path,const QString &destination,Library library,
                       const QString &digest,bool confirm,QJsonObject &report) {
    const QFileInfo target(destination);
    if(destination.isEmpty() || target.isSymLink() || target.exists() || !target.absoluteDir().exists())
        return "Choose a new folder under an existing directory.";
    // Studio discovers rooms recursively. A nested restore would add levels
    // to the existing game on the next project scan.
    auto parent=target.absoluteDir();
    do {
        if(!parent.entryList({"*.picoproject"},QDir::Files).isEmpty())
            return "Choose a new folder outside existing projects.";
    } while(parent.cdUp());
    QFile input(path);
    if(!path.endsWith(".zip",Qt::CaseInsensitive) || !QFileInfo(path).isFile() ||
       !input.open(QIODevice::ReadOnly))return "Choose an editable project ZIP.";
    std::unique_ptr<archive,decltype(&archive_read_free)> zip(archive_read_new(),archive_read_free);
    // Require a central directory. The streaming reader can accept a cut-off ZIP.
    if(!zip || archive_read_support_format_zip_seekable(zip.get())!=ARCHIVE_OK ||
       archive_read_open_fd(zip.get(),input.handle(),65536)!=ARCHIVE_OK)return "Damaged or incomplete ZIP.";
    QTemporaryDir stage(target.absoluteDir().filePath(".studio-restore-XXXXXX"));
    if(!stage.isValid())return "Cannot stage the project copy.";
    QDir root(stage.path());
    QJsonObject actual;
    QSet<QString> seen;
    QString manifest;
    QByteArray index;
    qint64 remaining=1024LL*1024*1024;
    archive_entry *entry=nullptr;
    int status;
    while((status=archive_read_next_header(zip.get(),&entry))==ARCHIVE_OK) {
        const auto name=QString::fromUtf8(archive_entry_pathname_utf8(entry));
        const auto key=name.normalized(QString::NormalizationForm_C).toCaseFolded();
        const auto size=archive_entry_size(entry);
        if(!sourceName(name) || seen.contains(key) || archive_entry_filetype(entry)!=AE_IFREG ||
           archive_entry_symlink(entry) || archive_entry_hardlink(entry) || archive_entry_is_encrypted(entry))
            return "Unexpected or duplicate archive entry "+name;
        if(size<0 || size>remaining || seen.size()>=20000 ||
           (name=="studio-checksums.json" && size>8*1024*1024))return "Project exceeds archive limits.";
        remaining-=size;
        seen.insert(key);
        if(name.endsWith(".picoproject")) {
            if(!manifest.isEmpty())return "Choose a ZIP containing one project.";
            manifest=name;
        }
        QFile out(root.filePath(name));
        if(!root.mkpath(QFileInfo(name).path()) || !out.open(QIODevice::WriteOnly|QIODevice::NewOnly))
            return "Cannot stage "+name;
        QCryptographicHash hash(QCryptographicHash::Sha256);
        char block[65536];
        la_ssize_t n;
        while((n=archive_read_data(zip.get(),block,sizeof block))>0) {
            if(n>size-out.pos() || out.write(block,n)!=n)return "Cannot restore "+name;
            hash.addData(QByteArrayView(block,n));
            if(name=="studio-checksums.json")index.append(block,n);
        }
        if(n<0 || out.pos()!=size || !out.flush())return "Damaged archive entry "+name;
        if(name!="studio-checksums.json")actual[name]=QString::fromLatin1(hash.result().toHex());
    }
    if(status!=ARCHIVE_EOF || archive_read_close(zip.get())!=ARCHIVE_OK || manifest.isEmpty())
        return "Missing project or incomplete ZIP.";
    const bool indexed=seen.contains("studio-checksums.json");
    if(indexed && QJsonDocument::fromJson(index).object()!=actual)
        return "Archive files are missing or changed. Check the original ZIP.";
    if(indexed && !root.remove("studio-checksums.json"))return "Cannot finish checking the archive.";
    const auto staged=root.filePath(manifest);
    auto issue=validateCopy(staged,library);
    if(!issue.isEmpty())return issue;
    if(!projectId(staged).isEmpty()) {
        issue=prepare(root);
        if(!issue.isEmpty())return issue;
    }
    const QJsonArray review{QFileInfo(path).absoluteFilePath(),target.absoluteFilePath(),indexed,actual};
    const auto token=QString::fromLatin1(QCryptographicHash::hash(
        QJsonDocument(review).toJson(QJsonDocument::Compact),QCryptographicHash::Sha256).toHex());
    report={{"project",QDir(destination).absoluteFilePath(manifest)},{"digest",token},{"written",confirm},
            {"indexed",indexed},{"files",actual.size()},{"rooms",QJsonArray::fromStringList(projectScenes(staged))}};
    if(!confirm)return {};
    if(token!=digest)return "The archive or destination changed. Preview again.";
    if(!target.absoluteDir().rename(stage.path(),target.absoluteFilePath()))return "Cannot publish the project copy.";
    stage.setAutoRemove(false);
    return {};
}
}
