#pragma once
#include <QJsonObject>
#include <QMap>
#include <QVariantMap>
#include <functional>

class QAction;
class QMenu;
class QWidget;
class SceneRibbon;
namespace audio_studio { class Workspace; }

// The preferences dialog and studio.settings use the same validated patch.
struct EditorSettings {
    const QMap<QString,QAction*> &flags;
    const QMap<QString,QMenu*> &menus;
    SceneRibbon *ribbon;
    audio_studio::Workspace *audio;

    std::function<void(QWidget*)> editShortcuts;

    // Local picks are supplied by the dialog only, never by an MCP patch.
    static QString store(const QVariantMap &writes);
    QJsonObject inspect() const;
    QJsonObject update(const QJsonObject &patch,bool preview,bool confirm, const QVariantMap &local={}) const;
    void show(QWidget *parent) const;
};
