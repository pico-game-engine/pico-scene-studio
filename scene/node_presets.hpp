#pragma once
#include "events.hpp"
#include "canvas_feedback.hpp"
#include "gameplay.hpp"
#include <QJsonArray>
#include <QJsonObject>
#include <QJsonValue>
#include <QTreeWidget>
#include <functional>

class QLabel;
class QLineEdit;
class QToolButton;
class QHBoxLayout;

namespace studio_nodes {

struct Preset {
    QString name, category, description;
    QJsonValue data;
    bool available=true;
    bool destination=false;
    int block=-1;
    QString op;
    QString legacyGroupId;
    QString triggerKind;
    bool clip() const { return category=="Music clips" || category=="Sound FX clips"; }
    bool object() const { return data.isObject(); }
    bool saved() const { return category=="My Presets"; }
    QString key() const {
        if(!legacyGroupId.isEmpty())return "scene/project-id/"+legacyGroupId;
        if(!triggerKind.isEmpty())return "block/watch/"+triggerKind;
        if(block>=0)return "block/"+category+"/"+op;
        if(clip()) return "clip/"+category+"/"+data.toArray().last().toArray()[2].toString();
        return QString(object() ? "object/" : "scene/")+(saved() ? "saved/" : category=="Project groups" ? "project/" : "builtin/")+name;
    }
};

QList<Preset> objectPresets();
QList<Preset> blocks(GameKind kind);
// Local user groups are opt-in. Project tools never read another workspace's preferences.
QList<Preset> sceneLibrary(GameKind kind,const QString &manifest,const QJsonObject &local={});
QList<Preset> behaviorLibrary(const QString &manifest,const QJsonObject &local={});
bool readBehavior(const QJsonObject &data,ObjectEvent &event);
QList<Preset> scenePresets(GameKind kind);
QList<Preset> clipPresets(GameKind kind,const QString &manifest);
bool builtinName(const QString &name,bool object);
QString configureEnemy(QJsonArray &rows,QJsonObject &inputs);
bool chooseEvent(QWidget *parent,const Preset &preset,const QString &manifest,std::function<bool(const ObjectEvent &,const QJsonObject &)> commit);

class GroupLibrary final : public canvas_feedback::Source<QTreeWidget> {
  public:
    Qt::DropActions supportedDropActions() const override { return Qt::CopyAction; }
};

// Both views use the same preferences, with separate identities for props and rules.
// The game receives only ordinary events and rule rows.
class PresetBrowser final : public QWidget {
  public:
    PresetBrowser();
    void setEntries(QList<Preset> entries);
    void resetFilter();
    void used(const Preset &preset);
    void forget(const Preset &preset);
    const Preset *entry(const QTreeWidgetItem *item) const;
    const Preset *current() const { return entry(list->currentItem()); }
    GroupLibrary *list=new GroupLibrary;
    QLineEdit *search;
    QHBoxLayout *buttons;
    std::function<void(const Preset *)> selectionChanged;

  private:
    QSet<QString> expanded;
    QList<Preset> entries;
    QStringList favorites,recent;
    QToolButton *star;
    QLabel *empty;
    void refresh();
    void updateSelection();
    void savePreferences();
    void loadPreferences();
};
}
