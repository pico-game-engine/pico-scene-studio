#pragma once
#include "document.hpp"
#include <QSettings>

namespace author { void restoreExportName(Asset &asset); }

namespace asset_names {
inline bool valid(const QString &name) {
    if(name.trimmed().isEmpty() || name.size()>255 || !name.isValidUtf16())return false;
    for(auto c:name)
        if(c.category()==QChar::Other_Control || c==QChar::LineSeparator || c==QChar::ParagraphSeparator)return false;
    return true;
}
inline QString suffixed(QString base,const QString &suffix) {
    base.truncate(255-suffix.size());
    if(!base.isEmpty() && base.back().isHighSurrogate())base.chop(1);
    return base.trimmed()+suffix;
}

// Keep local preferences out of serialized assets and per-object settings reads.
inline QHash<QString,QString> &aliases() {
    static QHash<QString,QString> labels;
    return labels;
}
inline void load(QSettings &settings) {
    settings.beginGroup("library/names");
    aliases().clear();
    for(const auto &key:settings.childKeys()) {
        auto name=settings.value(key).toString();
        if(valid(name))aliases().insert(key,name);
    }
    settings.endGroup();
}
inline QString label(const QString &key,const Asset &asset) {
    return aliases().value(key,asset.name);
}
inline QString label(const Library &library,const QString &key) {
    const auto it=library.constFind(key);
    return it==library.cend()?key:label(key,*it);
}
inline QString object(const Library &library,const Object &obj) {
    return obj.instanceName.isEmpty()?label(library,obj.asset):obj.instanceName;
}
inline QHash<QString,QString> choices(const Library &library,const QSet<QString> &removed={}) {
    QHash<QString,QString> result;
    QHash<QString,int> counts;
    for(auto it=library.cbegin();it!=library.cend();++it) {
        if(removed.contains(it.key()))continue;
        auto name=label(it.key(),*it);
        ++counts[name.toCaseFolded()];
        result.insert(it.key(),name);
    }
    for(auto it=result.begin();it!=result.end();++it)
        if(counts.value(it->toCaseFolded())>1)it.value()+=" · "+it.key();
    return result;
}
inline QString organize(const Library &library,const QSet<QString> &removed,const QString &key,
                        const QString &name,bool duplicate,bool preview) {
    if(!valid(name))return "Enter a single-line name between 1 and 255 characters.";
    if(!duplicate && bundledAsset(key))return "Duplicate a built-in asset to give it a new name.";
    for(auto it=library.cbegin();it!=library.cend();++it)
        if((duplicate || it.key()!=key) && !removed.contains(it.key()) &&
           label(it.key(),*it).compare(name,Qt::CaseInsensitive)==0)return "That name is already in the library.";
    if(duplicate || preview)return {};
    QSettings settings("PicoGameEngine","SceneStudio");
    const auto path="library/names/"+key;
    if(name==library.constFind(key)->name)settings.remove(path);
    else settings.setValue(path,name);
    settings.sync();
    if(settings.status()!=QSettings::NoError)return "Could not save library preferences.";
    load(settings);
    return {};
}
}
