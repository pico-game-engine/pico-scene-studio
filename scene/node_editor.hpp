#pragma once
#include "flow_editor.hpp"
#include "document.hpp"
#include <QJsonArray>
#include <QWidget>
#include <functional>

namespace studio_nodes { struct Preset; }
struct Scene;
struct PlayState;
struct ObjectEvent;

// The panel owns its working graph. Only validated edits enter scene history.
class NodeEditor : public QWidget {
  public:
    static NodeEditor *create(const Scene &scene,const Library &library);
    virtual void target(int index, const QString &name, const QString &manifest, bool reveal=false) = 0;
    virtual void showLibrary() = 0;
    FlowEditor *flowEditor = nullptr;
    virtual void showFlow() = 0;
    virtual bool pickTarget(int index) = 0;
    virtual void trace(int row,const PlayState *state=nullptr,int breakpoint=0) = 0;
    std::function<void(int)> setBreakpoint;
    virtual void showSettings() = 0;
    virtual void showSceneRules() = 0;
    virtual void refreshObjects() = 0;
    virtual void reload() = 0;
    virtual void sync() = 0;
    virtual QJsonObject draftData() const=0;
    virtual void restoreDraft(const QJsonObject &data)=0;
    virtual void locateNode(int index)=0;
    virtual bool pending() const = 0;
    virtual bool apply() = 0;
    virtual void setLiveUpdates(bool enabled) = 0;
    virtual QString blockingIssue() const = 0;
    std::function<void(const QJsonArray &, const QJsonArray &)> publishRules;
    std::function<bool(const ItemIndicator &)> commitHud;
    std::function<void(const QJsonArray &, const QJsonArray &,const std::optional<ArenaRules> &)> commit;
    std::function<void()> pendingChanged,graphChanged,ribbonChanged;
    QList<QAction *> sceneCommands;
    virtual bool sceneRulesVisible() const=0;
    static QIcon presetPreview(const studio_nodes::Preset &preset);
    virtual void insertPreset(const studio_nodes::Preset &preset)=0;
    std::function<void(int,const ObjectEvent &,bool,bool)> commitObject;
    std::function<void()> frameTarget;
    std::function<void(int)> selectObject;
};
