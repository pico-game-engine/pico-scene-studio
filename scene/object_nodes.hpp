#pragma once
#include "document.hpp"
#include <QWidget>
#include <functional>

class QBoxLayout;
class QCheckBox;
class QComboBox;
class QLineEdit;
class QPushButton;
class QLabel;
class QMenu;
class QToolButton;
class QScrollArea;
namespace studio_nodes { class Canvas; struct Preset; }

QString itemWarning(const Scene &scene,const QJsonArray &rules,bool standalone,const Library &library={});

// One prop owns one event. The graph and the inspector edit that same record.
class ObjectNodes final : public QWidget {
  public:
    explicit ObjectNodes(const Scene &scene,const Library &library);
    void updateLinks();
    void refreshRules();
    void trace(const QSet<int> &path);
    std::function<void(QUuid,QString,QString,QString)> addOutcome;
    std::function<void(int,bool)> openRule;
    std::function<void(QUuid,int,QString)> configureTrigger;
    std::function<void(int,QUuid)> extendTrigger;
    std::function<void(int,QUuid)> editCode;
    std::function<QString(const QSet<int>&)> removeLinked;
    std::function<bool()> pendingRules;
    QList<studio_nodes::Preset> libraryEntries() const;
    bool applyPreset(const studio_nodes::Preset &preset,std::function<void()> done={});
    void useOnProp(const studio_nodes::Preset &preset,std::function<void()> done);
    static bool removePreset(QWidget *parent,const QString &name);
    bool setTarget(int index, const QString &manifest);
    void finishEdit();
    std::function<QString(int,ObjectEvent,QUuid,QJsonArray,QJsonArray,QJsonObject*)> pasteBehavior;
    std::function<void(int,const ObjectEvent &,bool,bool)> commit;
    std::function<void(int)> selectObject;
    std::function<void(QList<QUuid>)> inspectObjects;
    std::function<QString()> checkRules;
    std::function<void()> frameObject;
    std::function<void(int)> editGate;
    bool pickOpenTarget(int i);

  private:
    const Scene &scene;
    const Library &library;
    int index=-1;
    std::weak_ptr<Object::EditorState> target;
    QString manifest;
    ObjectEvent event, copied;
    QString copiedProject;
    QUuid copiedId;
    QJsonArray copiedRules,copiedLayout;
    bool install(ObjectEvent next,const QJsonObject &data);
    bool loading=false, pickingOpen=false;
    QLineEdit *typing=nullptr;
    QComboBox *when, *need, *give, *dest;
    QLineEdit *prompt, *message, *otherwise;
    QCheckBox *once, *remove, *finish, *sound;
    QPushButton *copy, *paste, *related, *savePreset, *removeNode;
    QMap<int,QString> ports;
    QMap<int,int> linked;
    QMap<QString,QToolButton*> outcomes;
    void outcomeMenu(QMenu *menu,QString outcome);
    int linkedIndex=-1;
    QLabel *summary;
    QBoxLayout *body, *commands, *footer;
    QScrollArea *properties;
    class QFormLayout *form;
    studio_nodes::Canvas *canvas;
    QMenu *menu;
    void resizeEvent(QResizeEvent *) override;
    void showEvent(QShowEvent *) override;
    void populate();
    void updateState();
    void refreshGraph(bool reset=false);
    struct Projection;
    std::shared_ptr<Projection> projection;

    QPushButton *addTrigger,*extend;

    void chooseNode(int node,QPoint where);
    void editValue(int node,const QString &text);
    void removeSelected();
    void save(QLineEdit *field=nullptr,bool rename=false);
    void replace(ObjectEvent next,bool rename=false);
    void choosePreset();
    void saveGroup();
};
