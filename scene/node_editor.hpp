#pragma once
#include "flow_editor.hpp"
#include "audio_studio.hpp"
#include "document.hpp"
#include <QJsonArray>
#include <QWidget>
#include <functional>

namespace studio_nodes { struct Preset; class CutscenePane; }
struct Scene;
struct PlayState;
struct ObjectEvent;

// The panel owns its working graph. Only validated edits enter scene history.
namespace king {class Workspace;}
namespace logic {struct Graph;}
namespace studio_nodes {
QJsonArray searchRules(const Scene &scene,const logic::Graph &graph,const QString &query);
QJsonArray searchAdventure(const Scene &scene,const QJsonArray &rows,const QString &query);
}
class QMenu;
class NodeEditor : public QWidget {
  public:
    static NodeEditor *create(const Scene &scene,const Library &library);
    QAction *findProjectNodes=nullptr,*snapNodes=nullptr,*gridSpacing=nullptr;
    int nodeGrid=20;
    std::function<void()> revealPanel;
    std::function<QString()> currentRoom;
    std::function<bool(const QString &)> revealRoom;
    virtual QJsonObject projectNodes(const QString &query) const=0;
    virtual QJsonObject selectLinked(int index,const QString &direction,bool preview)=0;
    virtual void setNodeGrid(int step)=0;
    virtual void setAdventure(king::Workspace *room)=0;
    virtual void target(int index, const QString &name, const QString &manifest, bool reveal=false) = 0;
    virtual int ruleForProp(const QUuid &id) const = 0;
    virtual bool applyObjectPreset(const studio_nodes::Preset &preset)=0;
    virtual void showLibrary() = 0;
    virtual void refreshLibrary() = 0;
    std::function<void(QString,int)> shareMovement;
    std::function<void()> projectGroupSaved;
    std::function<QString(const QJsonArray &)> checkLinkedAudio;
    FlowEditor *flowEditor = nullptr;
    virtual void showFlow() = 0;
    virtual bool pickTarget(int index) = 0;
    virtual void trace(int row,const PlayState *state=nullptr,int breakpoint=0) = 0;
    std::function<void(int)> setBreakpoint;
    virtual void showSettings() = 0;
    enum class Page { Rules, Object, Flow, Settings };
    virtual Page page() const=0;
    virtual bool libraryActive() const=0;
    virtual void showSceneRules() = 0;
    virtual void addObjectTrigger(QUuid owner,QString kind={})=0;
    virtual void removeObjectTrigger(int index)=0;
    virtual void refreshObjects() = 0;
    virtual void reload() = 0;
    virtual void sync() = 0;
    virtual QJsonObject draftData() const=0;
    virtual void restoreDraft(const QJsonObject &data)=0;
    virtual void openNodeEditor(int index,bool code=false)=0;
    virtual bool codePending() const=0;
    studio_nodes::CutscenePane *cuts=nullptr;
    virtual void editFlight(int index=-1)=0;
    virtual void editCutscene()=0;
    virtual void locateNode(int index,QUuid prop={})=0;
    virtual bool pending() const = 0;
    virtual bool apply() = 0;
    virtual QString resolveGraphDraft(bool discard,bool preview,QJsonArray &rules)=0;
    virtual void setLiveUpdates(bool enabled) = 0;
    virtual QString blockingIssue() const = 0;
    std::function<void(const QJsonArray &, const QJsonArray &)> publishRules;
    std::function<bool(const ItemIndicator &)> commitHud;
    std::function<void(const QJsonArray &, const QJsonArray &,const std::optional<ArenaRules> &)> commit;
    std::function<void()> pendingChanged,graphChanged,ribbonChanged;
    QList<QAction *> sceneCommands;
    QAction *snapLayers=nullptr,*minimap=nullptr,*expandGraph=nullptr;
    QMenu *addNodeMenu=nullptr,*subgraphsMenu=nullptr;
    virtual void chooseLayerType(bool panel)=0;
    virtual bool sceneRulesVisible() const=0;
    static QIcon presetPreview(const studio_nodes::Preset &preset);
    std::function<void()> refreshInputs;
    std::function<void(const QString &)> editInput;
    std::function<void(audio_studio::Clip,audio_studio::ApplyTrack)> editAudio;
    virtual bool designerPending() const=0;
    virtual QWidget *interfaceDesigner()=0;
    virtual void prepareDesigner(bool reset=false)=0;
    std::function<void()> openDesigner,returnToGraph;
    virtual void insertAudio(const QString &track,bool effect)=0;
    virtual void insertPreset(const studio_nodes::Preset &preset)=0;
    std::function<QString(int,ObjectEvent,QUuid,QJsonArray,QJsonArray,QJsonObject*)> pasteBehavior;
    std::function<void(int,const ObjectEvent &,bool,bool)> commitObject;
    std::function<void()> frameTarget;
    std::function<void(int)> selectObject;
    std::function<void(QList<QUuid>)> inspectObjects;
};
