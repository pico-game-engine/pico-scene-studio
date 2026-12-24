#pragma once
#include <QCryptographicHash>
#include <QDir>
#include <QSettings>
#include <QStandardPaths>
#include <QUuid>

// Personal libraries never accept a caller-supplied path. Match an entry in
// the same collection shown by the editor before changing anything.
namespace saved_items {
inline QString key(const QString &name) {
    return QCryptographicHash::hash(name.toUtf8(),QCryptographicHash::Sha256).toHex();
}
inline QDir recoveryDir(const QString &manifest) {
    return QDir(QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation)+"/midi-recovery/"+key(manifest));
}
inline QStringList names(const QString &kind,const QString &manifest={}) {
    QSettings prefs("PicoGameEngine","SceneStudio");
    if(kind=="track"){prefs.beginGroup("gameplay/tracks");return prefs.childKeys();}
    if(kind=="preset")return prefs.value("assetWorkspace/generatorPresets").toMap().keys();
    if(kind=="layout")return prefs.value("workspaces/names").toStringList();
    if(kind=="profile")return prefs.value("packages/names").toStringList();
    if(kind=="take")return recoveryDir(manifest).entryList({"*.mid"},QDir::Files|QDir::NoSymLinks,QDir::Time);
    return {};
}
inline QString forget(const QString &kind,const QString &name,bool preview=false,const QString &manifest={}) {
    auto entries=names(kind,manifest);
    if(name.isEmpty() || !entries.contains(name))return "Choose an existing saved item.";
    if(preview)return {};
    if(kind=="take") {
        auto dir=recoveryDir(manifest);
        if(QFileInfo(dir.path()).isSymLink() || QFileInfo(dir.filePath("removed")).isSymLink() ||
           !dir.mkpath("removed") || !dir.rename(name,"removed/"+QUuid::createUuid().toString(QUuid::Id128)+"-"+name))
            return "Could not move the saved take to recovery.";
        return {};
    }
    QSettings prefs("PicoGameEngine","SceneStudio");
    if(kind=="track") {
        prefs.beginGroup("gameplay/tracks");
        // QSettings removes a whole subtree. A clip called effects may
        // share its key with the group of per-clip type flags.
        QVariantMap flags;
        if(name.compare("effects",Qt::CaseInsensitive)==0)
            for(const auto &key:prefs.allKeys())if(key.startsWith("effects/"))flags[key]=prefs.value(key);
        prefs.remove(name);
        for(auto it=flags.cbegin();it!=flags.cend();++it)prefs.setValue(it.key(),it.value());
        prefs.remove("effects/"+name);
    } else if(kind=="preset") {
        auto saved=prefs.value("assetWorkspace/generatorPresets").toMap();
        saved.remove(name);prefs.setValue("assetWorkspace/generatorPresets",saved);
    } else {
        prefs.beginGroup(kind=="profile"?"packages":"workspaces");
        entries.removeAll(name);
        prefs.setValue("names",entries);prefs.remove(key(name));
        if(kind=="profile" && prefs.value("active")==name)prefs.remove("active");
    }
    prefs.sync();
    return prefs.status()==QSettings::NoError ? QString() : QString("Could not save library changes.");
}
}
