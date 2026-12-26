#include "editor_settings.hpp"
#include "appearance.hpp"
#include "editor_themes.hpp"
#include "audio_preferences.hpp"
#include "audio_studio.hpp"
#include "ribbon.hpp"
#include "tracker.hpp"
#include <QApplication>
#include <QJsonArray>
#include <QMenu>

namespace {
using Object=QJsonObject;
using Array=QJsonArray;
const QStringList ribbonModes{"Expanded","Compact","Collapsed"};
const QMap<QString,QString> paths{
    {"welcome","files/welcome"},{"expandPlay","play/expand"},{"previewEdits","audio/previewEdits"},
    {"musicChip",audio_preferences::chipKey(false)},{"fxChip",audio_preferences::chipKey(true)},
    {"midiGrid","midi/grid"},{"midiVelocity","midi/velocity"},{"midiVoice","midi/voice"},{"monitorKeys","midi/monitorKeys"}
};
bool isChoice(const QString &key,QAction *a) {
    return a->isCheckable() && a->actionGroup() && (key=="renderer" || a->data().isValid());
}
}

QJsonObject EditorSettings::inspect() const {
    Object defaults{{"theme",editorThemes().first()},{"ribbonMode",ribbonModes.first()},
                    {"expandPlay",true},{"welcome",false},{"previewEdits",true},{"monitorKeys",true},
                    {"musicChip","studio"},{"fxChip","studio"},{"midiGrid","1/16"},{"midiVelocity",100},{"midiVoice","high"}};
    const auto chips=Array::fromStringList(studio_chip::chips());
    Object choices{{"theme",Array::fromStringList(editorThemes())},{"ribbonMode",Array::fromStringList(ribbonModes)},
                   {"musicChip",chips},{"fxChip",chips},{"midiGrid",Array::fromStringList(audio_preferences::grids)},
                   {"midiVoice",Array::fromStringList(audio_preferences::voices)}};
    Object values{{"theme",editorTheme()},{"ribbonMode",ribbonModes.at(ribbon->state().value("mode").toInt())}};
    QSettings prefs("PicoGameEngine","SceneStudio");
    for(auto it=paths.begin();it!=paths.end();++it) {
        auto key=it.key();
        const auto fallback=defaults[key].toVariant();
        auto value=prefs.value(it.value(),fallback);
        if(choices.contains(key) && !choices[key].toArray().contains(value.toString()))value=fallback;
        if(fallback.typeId()==QMetaType::Bool)values[key]=value.toBool();
        else if(key=="midiVelocity")values[key]=qBound(1,value.toInt(),127);
        else values[key]=value.toString();
    }
    for(auto it=flags.begin();it!=flags.end();++it) {
        values[it.key()]=it.value()->isChecked();
        defaults[it.key()]=it.key()!="liveNodes" && it.key()!="snapLayers";
    }
    for(auto it=menus.begin();it!=menus.end();++it) {
        Array labels;
        for(auto *action:it.value()->actions()) if(isChoice(it.key(),action)) {
            labels.append(action->text());
            if(action->isChecked())values[it.key()]=action->text();
        }
        choices[it.key()]=labels;
        defaults[it.key()]=labels.first();
    }
    auto mode=QApplication::arguments().value(1);
    if(!QStringList{"--mcp","--mcp-ui","--mcp-device"}.contains(mode))mode="off";
    return {{"settings",values},{"defaults",defaults},{"choices",choices},
            {"ranges",Object{{"midiVelocity",Array{1,127}}}},
            {"capabilities",Object{{"tracker",studio_tracker::available()},{"mcpMode",mode}}}};
}

// QSettings caches writes across instances. Restore the affected keys on failure
// so later reads and retries see the last committed preferences.
QString EditorSettings::store(const QVariantMap &writes) {
    if(writes.isEmpty())return {};
    const QString failure="Could not save settings. Check write access and disk space, then retry.";
    QSettings prefs("PicoGameEngine","SceneStudio");
    prefs.sync();
    if(prefs.status()!=QSettings::NoError || !prefs.isWritable())return failure;
    auto write=[&](const QVariantMap &values) {
        for(auto it=values.begin();it!=values.end();++it) {
            if(it.value().isValid())prefs.setValue(it.key(),it.value());
            else prefs.remove(it.key());
        }
        prefs.sync();
    };
    QVariantMap previous;
    for(auto it=writes.begin();it!=writes.end();++it)previous.insert(it.key(),prefs.value(it.key()));
    write(writes);
    if(prefs.status()==QSettings::NoError)return {};
    write(previous);
    return failure;
}

QJsonObject EditorSettings::update(const QJsonObject &patch,bool preview,bool confirm,const QVariantMap &local) const {
    auto state=inspect();
    auto values=state["settings"].toObject();
    const auto choices=state["choices"].toObject(),ranges=state["ranges"].toObject();
    auto error=[](QString message){return Object{{"error",message}};};
    for(auto it=patch.begin();it!=patch.end();++it) {
        auto key=it.key();
        const auto value=it.value();
        if(choices.contains(key)) {
            if(!choices[key].toArray().contains(value))return error("Unknown choice for "+key);
        } else if(ranges.contains(key)) {
            const auto limits=ranges[key].toArray();
            if(value.toInt(-1)<limits.first().toInt() || value.toInt(-1)>limits.last().toInt())
                return error("Choose a whole number from 1 to 127 for "+key);
        } else if(!values.contains(key) || !value.isBool())return error("Invalid preference "+key);
        values[key]=value;
    }
    state["settings"]=values;
    if(preview || (patch.isEmpty() && local.isEmpty()))return state;
    if(!confirm)return error("Persistent editor preferences require confirm=true.");

    // Commit once before changing any live widget. Reuse the backing keys
    // registered by each menu, including its non-localized choice values.
    QVariantMap writes=local;
    for(auto it=paths.begin();it!=paths.end();++it)
        if(patch.contains(it.key()))writes[it.value()]=patch[it.key()].toVariant();
    if(patch.contains("theme"))writes["appearance/theme"]=patch["theme"].toString();
    if(patch.contains("ribbonMode")) {
        auto layout=ribbon->state();
        layout.remove("pins");
        layout["mode"]=int(ribbonModes.indexOf(patch["ribbonMode"].toString()));
        writes["ribbon/state"]=layout;
    }
    QList<QAction*> choicesToApply;
    for(auto it=menus.begin();it!=menus.end();++it) if(patch.contains(it.key()))
        for(auto *a:it.value()->actions()) if(isChoice(it.key(),a) && a->text()==patch[it.key()].toString()) {
            writes[a->property("preferencePath").toString()]=a->property("preferenceValue");
            if(!a->isChecked())choicesToApply<<a;
        }
    for(auto it=flags.begin();it!=flags.end();++it)
        if(patch.contains(it.key()))writes[it.value()->property("preferencePath").toString()]=patch[it.key()].toBool();
    if(writes.contains(QString()))return error("Unregistered editor preference.");
    const auto issue=store(writes);
    if(!issue.isEmpty())return error(issue);

    if(writes.contains("ribbon/state"))ribbon->setMode(SceneRibbon::Mode(writes["ribbon/state"].toMap()["mode"].toInt()));
    if(patch.contains("theme"))editor_themes::preview(patch["theme"].toString());
    if(patch.contains("previewEdits") || patch.contains("musicChip") || patch.contains("fxChip"))
        audio->refreshPreferences(patch.contains("musicChip"),patch.contains("fxChip"));
    for(auto *action:choicesToApply)action->trigger();
    for(auto it=flags.begin();it!=flags.end();++it)
        if(patch.contains(it.key()))it.value()->setChecked(patch[it.key()].toBool());
    return inspect();
}
