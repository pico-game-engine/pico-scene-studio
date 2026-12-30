#include "project_assets.hpp"
#include "tool_form.hpp"
#include "interaction_fields.hpp"
#include "object_nodes.hpp"
#include "prefabs.hpp"
#include "prop_references.hpp"
#include "studio_icons.hpp"
#include "event_dialog.hpp"
#include "node_canvas.hpp"
#include "draft_input.hpp"
#include <QMessageBox>
#include <QToolButton>
#include <QJsonDocument>
#include <QSettings>
#include <QScrollArea>
#include <QCheckBox>
#include <QComboBox>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPushButton>
#include <QResizeEvent>
#include <QUuid>
#include <QVBoxLayout>

using namespace studio_nodes;

static QString propLabel(const Scene &scene, const Library &library, int i)
{
    if (i < 0 || i >= scene.objects.size())
        return "Missing prop";
    const auto &o = scene.objects.at(i);
    return QString("%1 #%2").arg(asset_names::object(library,o)).arg(i + 1);
}

struct ObjectNodes::Projection
{
    QJsonArray rows, layout;
    Graph graph;
    QHash<QUuid, QList<int>> actions;
    QSet<QUuid> physical;
    QHash<int, int> roots;
    std::optional<QString> warning;
    explicit Projection(const Scene &s) : rows(s.rules), layout(s.nodeLayout),
                                          graph(sceneGraph(layout, rows, GameKind::Room)), physical(physicalRuleTargets(rows))
    {
        for (int i = 0; i < graph.size(); ++i)
            if (graph[i].type >= Action)
            {
                const int root = subgraphs::root(graph, i);
                if (root < 0)
                    continue;
                roots.insert(i, root);
                const auto &n = graph[root];
                for (auto id : prop_refs::targets(n.op, n.value))
                    actions[id].append(i);
            }
    }
};

QString itemWarning(const Scene &scene, const QJsonArray &rules, bool standalone, const Library &library)
{
    const auto issue = scene.checkTargets(rules);
    if (!issue.isEmpty())
        return issue;
    QSet<QString> sources;
    for (const auto &obj : scene.objects)
        if (!obj.event.trigger.isEmpty())
            sources.insert(obj.event.give);
    for (const auto &row : rules)
    {
        const auto r = row.toArray();
        for (int i = 3; i < r.size(); i += 2)
        {
            const auto arg = r.at(i + 1).toString();
            if (r.at(i) == "give")
                sources.insert(arg);
            if (r.at(i) == "grant" || r.at(i) == "trade")
                sources.insert(arg.section('|', -1).section('=', 0, 0));
            if (r.at(i) == "loot")
                for (const auto &name : arg.split('|'))
                    sources.insert(name);
        }
    }
    for (int i = 0; i < scene.objects.size(); ++i)
    {
        const auto &ev = scene.objects[i].event;
        if (standalone && !ev.destination.isEmpty())
            return QString("Standalone scene · clear Go to scene on %1 #%2").arg(asset_names::object(library,scene.objects[i])).arg(i + 1);
        if (!ev.trigger.isEmpty() && !ev.required.isEmpty() && !sources.contains(ev.required))
            return QString("No local source for “%1” · needed by %2 #%3").arg(ev.required, asset_names::object(library,scene.objects[i])).arg(i + 1);
    }
    for (int i = 0; i < rules.size(); ++i)
    {
        const auto r = rules.at(i).toArray();
        auto tests = r[1] == "chain" ? r[2].toArray() : QJsonArray{QJsonValue(QJsonArray{"AND", r[1], r[2]})};
        for (auto v : tests)
        {
            const auto t = v.toArray();
            if (t[1] == "has" && !t[0].toString().endsWith("NOT") && !sources.contains(t[2].toString()))
                return QString("No local source for “%1” · needed by rule %2").arg(t[2].toString()).arg(i + 1);
        }
    }
    return {};
}

namespace
{
    constexpr auto objectGroups = "gameplay/objectGroups";
    QJsonObject savedEvents()
    {
        QSettings settings("PicoGameEngine", "SceneStudio");
        return QJsonDocument::fromJson(settings.value(objectGroups).toByteArray()).object();
    }

    class DestinationBox final : public QComboBox
    {
    public:
        const QString &manifest;
        explicit DestinationBox(const QString &project) : manifest(project) {}
        void showPopup() override
        {
            sceneChoices(*this, manifest, currentData().toString());
            QComboBox::showPopup();
        }
    };
}

ObjectNodes::ObjectNodes(const Scene &source, const Library &assets) : scene(source), library(assets)
{
    auto *outer = new QVBoxLayout(this);
    outer->setContentsMargins(5, 2, 5, 4);
    outer->setSpacing(4);
    commands = new QHBoxLayout;
    outer->addLayout(commands);
    auto *preset = new QPushButton("Start from…");
    preset->setToolTip("Choose a behavior for this object");
    connect(preset, &QPushButton::clicked, this, &ObjectNodes::choosePreset);
    auto *templates = new QHBoxLayout;
    commands->addLayout(templates);
    templates->addWidget(preset);
    savePreset = new QPushButton("Save Group");
    templates->addWidget(savePreset);
    connect(savePreset, &QPushButton::clicked, this, &ObjectNodes::saveGroup);
    auto *reuse = new QHBoxLayout;
    commands->addLayout(reuse);
    copy = new QPushButton("Copy logic");
    paste = new QPushButton("Paste logic");
    reuse->addWidget(copy);
    reuse->addWidget(paste);
    auto *frame = new QPushButton("Frame All");
    reuse->addWidget(frame);
    commands->addStretch();
    auto *branches = new QHBoxLayout;
    outer->addLayout(branches);
    for (const QString op : {"object", "success", "denied", "contact"})
    {
        auto *b = new QToolButton;
        b->setObjectName("Outcome_" + op);
        outcomes[op] = b;
        b->setText(op == "object" ? "Attempt" : op == "success" ? "Success"
                                            : op == "denied"    ? "Denied"
                                                                : "Contact");
        b->setAccessibleName(b->text() + " actions");
        b->setToolTip(studio_hints::operation(op) + " Add a sound, music or another action.");
        b->setPopupMode(QToolButton::InstantPopup);
        auto *popup = new QMenu(b);
        b->setMenu(popup);
        connect(popup, &QMenu::aboutToShow, this, [this, popup, op]
                {popup->clear();outcomeMenu(popup,op); });
        branches->addWidget(b);
    }
    branches->addStretch();
    addTrigger = new QPushButton("Add Trigger");
    addTrigger->setObjectName("AddObjectTrigger");
    addTrigger->setToolTip("Add an independent trigger. Select its header to remove it or right-click to edit.");
    connect(addTrigger, &QPushButton::clicked, this, [this]
            {
        if(configureTrigger && index>=0 && index<scene.objects.size() && scene.objects[index].editor==target.lock())
            configureTrigger(scene.objects[index].id,-1,{}); });
    body = new QHBoxLayout;
    outer->addLayout(body, 1);
    canvas = new Canvas;
    body->addWidget(canvas, 1);
    setFocusProxy(canvas);
    menu = new QMenu(this);
    canvas->start->setText("Add event");
    canvas->setToolTip("Click a field to edit it. Use + to add another action. Right-click for object commands. Double-click a header to zoom in.");
    canvas->eventTools = Canvas::EventTools{
        [this](int i, QPoint where)
        { chooseNode(i, where); },
        [this](int i, QString text)
        { editValue(i, text); },
        [this]
        { removeSelected(); },
        [this](int i)
        { return linked.contains(i) || ports.contains(i); },
        [this](int i, audio_studio::Clip clip)
        {
            if (index < 0 || !addOutcome || scene.arena)
                return;
            const auto token = target;
            QString outcome = ports.value(i);
            if (outcome.isEmpty() || !outcomes.contains(outcome) || !outcomes.value(outcome)->isEnabled())
            {
                QMenu choices(this);
                for (auto it = outcomes.begin(); it != outcomes.end(); ++it)
                    if (it.value()->isEnabled())
                        choices.addAction(it.value()->text())->setData(it.key());
                auto *choice = choices.exec(QCursor::pos());
                if (!choice || !token.lock() || token.lock() != target.lock())
                    return;
                outcome = choice->data().toString();
            }
            addOutcome(scene.objects[index].id, outcome, clip.effect ? "sound" : "music", clip.value);
        },
        [this](int i)
        {
            if (index < 0 || !addOutcome || scene.arena)
                return false;
            if (i >= 0)
                return ports.contains(i) && outcomes.contains(ports[i]) && outcomes.value(ports[i])->isEnabled();
            for (auto *action : outcomes)
                if (action->isEnabled())
                    return true;
            return false;
        }};
    connect(canvas->start, &QPushButton::clicked, this, [this]
            {
        ObjectEvent next;
        next.trigger="interact";
        next.message=defaultValue("message");
        replace(next); });
    connect(frame, &QPushButton::clicked, canvas, &Canvas::frame);
    properties = new QScrollArea;
    properties->setWidgetResizable(true);
    properties->setFrameShape(QFrame::NoFrame);
    auto *page = new QWidget;
    form = new QFormLayout(page);
    form->setContentsMargins(4, 2, 4, 2);
    form->setVerticalSpacing(3);
    form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    properties->setWidget(page);
    body->addWidget(properties);
    when = new QComboBox;
    when->setObjectName("ObjectTriggerSelector");
    when->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    when->setToolTip("Touch and Interact set the built-in event. Add a named trigger to keep that event and run another branch.");
    when->addItems({"No event", "Touch object", "Interact"});
    form->addRow("Trigger", when);
    auto *triggerTools = new QHBoxLayout;
    triggerTools->addWidget(addTrigger);
    extend = new QPushButton("Add Action…");
    extend->setObjectName("ExtendObjectTrigger");
    extend->setToolTip("Add another action to the selected trigger in Scene rules.");
    connect(extend, &QPushButton::clicked, this, [this]
            {
        const int i=canvas->current();
        if(extendTrigger && linked.contains(i))extendTrigger(linked[i],canvas->graph[i].id); });
    triggerTools->addWidget(extend);
    form->addRow(triggerTools);
    prompt = new QLineEdit;
    form->addRow("Prompt", prompt);
    need = new QComboBox;
    give = new QComboBox;
    for (auto *box : {need, give})
    {
        box->setEditable(true);
        box->setInsertPolicy(QComboBox::NoInsert);
        box->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        box->setMinimumContentsLength(5);
    }
    need->lineEdit()->setPlaceholderText("Always");
    form->addRow("Has item", need);
    otherwise = new QLineEdit;
    form->addRow("Otherwise", otherwise);
    form->addRow("Give item", give);
    message = new QLineEdit;
    form->addRow("Message", message);
    dest = new DestinationBox(manifest);
    dest->setMinimumContentsLength(6);
    dest->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    form->addRow("Go to scene", dest);
    auto *flags = new QHBoxLayout;
    auto *moreFlags = new QHBoxLayout;
    once = new QCheckBox("Run once");
    remove = new QCheckBox("Remove object");
    sound = new QCheckBox("Play chime");
    finish = new QCheckBox("Finish game");
    flags->addWidget(once);
    flags->addWidget(remove);
    moreFlags->addWidget(sound);
    moreFlags->addWidget(finish);
    form->addRow(flags);
    form->addRow(moreFlags);
    footer = new QHBoxLayout;
    outer->addLayout(footer);
    summary = new QLabel;
    summary->setTextFormat(Qt::PlainText);
    summary->setMinimumHeight(summary->fontMetrics().height() + 2);
    summary->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    footer->addWidget(summary, 1);
    related = new QPushButton;
    related->setIcon(studio_icons::glyph(studio_icons::Mark::Link));
    auto *links = new QHBoxLayout;
    footer->addLayout(links);
    removeNode = new QPushButton("Remove Node");
    removeNode->setObjectName("RemoveObjectNode");
    links->addWidget(removeNode);
    connect(removeNode, &QPushButton::clicked, this, &ObjectNodes::removeSelected);
    links->addWidget(related);
    connect(related, &QPushButton::clicked, this, [this]
            {
        if (linkedIndex>=0 && selectObject) selectObject(linkedIndex); });
    auto *check = new QPushButton("Check rules");
    links->addWidget(check);
    canvas->addPieCommands = [this, check, preset](QMenu &menu, auto &actions, QPoint global, int i)
    {
        if (linked.contains(i))
        {
            const int rule = linked[i];
            auto label = designerLabel(canvas->graph[i]);
            if (editCode)
                actions[PieCommand::EditCode] = menu.addAction("Edit Code", this,
                                                               [this, rule, id = canvas->graph[i].id]
                                                               { editCode(rule, id); });
            actions[PieCommand::NodeDesigner] = menu.addAction(label.isEmpty() ? QString("Open Scene rules") : label, this,
                                                               [this, rule, label, i, id = canvas->graph[i].id]
                                                               {
                                                                   if (i >= canvas->graph.size() || canvas->graph[i].id != id)
                                                                       return;
                                                                   if (canvas->graph[i].op == "watch" && configureTrigger)
                                                                       configureTrigger(scene.objects[index].id, rule, {});
                                                                   else if (openRule)
                                                                       openRule(rule, !label.isEmpty());
                                                               });
        }
        if (i >= 0 && index >= 0 && index < scene.objects.size() && inspectObjects)
        {
            // Projected nodes display names in place of serialized IDs.
            auto ids = projection && linked.contains(i) ? inspectTargets(projection->graph, linked.value(i)) : QList<QUuid>{};
            const auto owner = scene.objects[index].id;
            if (!ids.contains(owner))
                ids.prepend(owner);
            if (canvas->graph[i].op == "open" && !event.openTarget.isNull())
                ids.append(event.openTarget);
            actions[PieCommand::Properties] = menu.addAction("Properties", this, [this, ids]
                                                             { inspectObjects(ids); });
        }
        if (i >= 0)
        {
            auto *action = actions[PieCommand::Delete];
            action->setEnabled(removeNode->isEnabled());
            if (removeNode->isEnabled())
                action->setText(removeNode->text());
        }
        using C = PieCommand;
        auto button = [&](C cmd, QPushButton *source)
        {
            auto *action = menu.addAction(source->text(), source, &QPushButton::click);
            action->setEnabled(source->isEnabled());
            actions[cmd] = action;
        };
        if (!scene.arena)
            button(C::Trigger, addTrigger);
        button(C::Presets, preset);
        button(C::CopyLogic, copy);
        button(C::PasteLogic, paste);
        button(C::SaveGroup, savePreset);
        button(C::CheckRules, check);
        actions[C::FrameObject] = menu.addAction("Frame Object", this, [this]
                                                 {if (frameObject) frameObject(); });
        if (linked.contains(i) && canvas->graph[i].type == Trigger)
            button(C::AddAction, extend);
        else if (event.trigger.isEmpty())
        {
            actions[C::AddAction] = menu.addAction("Add event", canvas->start, &QPushButton::click);
        }
        else
        {
            actions[C::AddAction] = menu.addAction("Add Action", this, [this, global]
                                                   { chooseNode(-1, global); });
        }
    };
    canvas->report = [this](QString text)
    { summary->setText(text); };
    canvas->changed = [this]
    { updateState(); };
    connect(check, &QPushButton::clicked, this, [this]
            {
        summary->setText(checkRules());
        summary->setToolTip(summary->text()); });
    connect(copy, &QPushButton::clicked, this, [this]
            {
        copied=event;
        copiedId=scene.objects[index].id;
        copiedRules=ownedRules(scene,{copiedId},false,&copiedLayout);
        copiedProject=manifest;
        updateState();
        summary->setText("Copied. Select another object and click Paste logic."); });
    connect(paste, &QPushButton::clicked, this, [this]
            { install(copied, {{"source", copiedId.toString()}, {"rules", copiedRules}, {"layout", copiedLayout}}); });
    connect(when, &QComboBox::activated, this, [this]
            {
        const auto key=when->currentData().toString();
        if(!key.startsWith("watch:")) {save();return;}
        when->setCurrentIndex(event.trigger=="touch"?1:event.trigger=="interact"?2:0);
        if(!addTrigger->isEnabled()) {summary->setText(addTrigger->toolTip());return;}
        if(configureTrigger && index>=0 && index<scene.objects.size() && target.lock()==scene.objects[index].editor)
            configureTrigger(scene.objects[index].id,-1,key.mid(6)); });
    for (auto *box : {need, give, dest})
        connect(box, &QComboBox::activated, this, [this, box]
                { save(nullptr, box == give); });
    for (auto *box : {once, remove, sound, finish})
        connect(box, &QCheckBox::clicked, this, [this]
                { save(); });
    for (auto *input : {prompt, message, otherwise, need->lineEdit(), give->lineEdit()})
    {
        connect(input, &QLineEdit::textEdited, this, [this, input]
                { save(input, input == give->lineEdit()); });
        connect(input, &QLineEdit::editingFinished, this, [this]
                { typing = nullptr; });
    }
}

void ObjectNodes::resizeEvent(QResizeEvent *e)
{
    const bool narrow = e->size().width() < 665;
    body->setDirection(narrow ? QBoxLayout::TopToBottom : QBoxLayout::LeftToRight);
    commands->setDirection(e->size().width() < 540 ? QBoxLayout::TopToBottom : QBoxLayout::LeftToRight);
    footer->setDirection(narrow ? QBoxLayout::TopToBottom : QBoxLayout::LeftToRight);
    properties->setMinimumWidth(narrow ? 0 : 295);
    properties->setMinimumHeight(narrow ? 124 : 0);
    properties->setMaximumSize(narrow ? QWIDGETSIZE_MAX : 295, narrow ? 228 : QWIDGETSIZE_MAX);
    QWidget::resizeEvent(e);
}

void ObjectNodes::finishEdit() { canvas->finishEdit(); }

bool ObjectNodes::setTarget(int i, const QString &project)
{
    const bool switched = i != index || project != manifest || i < 0 || scene.objects.at(i).editor != target.lock();
    if (switched)
    {
        pickingOpen = false;
        canvas->finishEdit(true);
        menu->hide();
        canvas->graph.clear();
        canvas->selected.clear();
    }
    index = i;
    const auto kind = scene.arena ? GameKind::Arena : GameKind::Room;
    if (canvas->catalog.kind != kind)
    {
        canvas->catalog = Catalog(kind);
        projection.reset();
    }
    if (i < 0)
    {
        manifest = project;
        target.reset();
        typing = nullptr;
        return false;
    }
    const auto &obj = scene.objects[i];
    if (!switched && event.json() == obj.event.json())
    {
        if (isVisible())
            refreshGraph();
        return false;
    }
    target = obj.editor;
    event = obj.event;
    manifest = project;
    if (isVisible())
        populate();
    return switched;
}

void ObjectNodes::showEvent(QShowEvent *e)
{
    QWidget::showEvent(e);
    if (index >= 0)
        populate();
}

// Item names are the actual runtime links. Do not equate similar names or
// assume that a missing producer is an error (inventory travels across rooms).
void ObjectNodes::updateLinks()
{
    if (projection)
        projection->warning.reset();
    if (auto *old = related->menu())
    {
        related->setMenu(nullptr);
        old->deleteLater();
    }
    linkedIndex = -1;
    auto *menu = new QMenu(related);
    for (int i = 0; i < scene.objects.size(); ++i)
    {
        const auto &obj = scene.objects[i];
        if (i == index || !obj.selectable() || obj.event.trigger.isEmpty())
            continue;
        const bool source = !event.required.isEmpty() && obj.event.give == event.required;
        const bool consumer = !event.give.isEmpty() && obj.event.required == event.give;
        if (!source && !consumer)
            continue;
        QString label = source ? "Given by " : "Used by ";
        label += propLabel(scene, library, i);
        menu->addAction(label, this, [this, i]
                        {if (selectObject) selectObject(i); });
        linkedIndex = i;
    }
    QStringList references;
    for (auto *action : menu->actions())
        references << action->text();
    give->setToolTip(references.isEmpty() ? "Give an item to the player." : "Review existing links before renaming. Options → Update item references on rename controls automatic updates.\n" + references.join("\n"));
    const int count = menu->actions().size();
    related->setVisible(count > 0);
    if (count > 1)
    {
        linkedIndex = -1;
        related->setText(QString("Related objects (%1)").arg(count));
        related->setMenu(menu);
    }
    else
    {
        if (count)
            related->setText(menu->actions().first()->text());
        delete menu;
    }
}

void ObjectNodes::populate()
{
    loading = true;
    typing = nullptr;
    triggerCombo(when, !scene.arena, "Add · ");
    when->setCurrentIndex(event.trigger == "touch" ? 1 : event.trigger == "interact" ? 2
                                                                                     : 0);
    prompt->setMaxLength(interaction_fields::capacity("prompt", event.prompt));
    message->setMaxLength(interaction_fields::capacity("message", event.message));
    otherwise->setMaxLength(interaction_fields::capacity("otherwise", event.otherwise));
    prompt->setText(event.prompt);
    itemChoices(*need, scene, event.required);
    itemChoices(*give, scene, event.give);
    message->setText(event.message);
    otherwise->setText(event.otherwise);
    once->setChecked(event.once);
    remove->setChecked(event.remove);
    finish->setChecked(event.finish);
    sound->setChecked(event.sound);
    // Only enumerate the project when the user asks for a destination.
    dest->clear();
    dest->addItem("Stay here", QString());
    if (!event.destination.isEmpty())
    {
        dest->addItem(event.destination, event.destination);
        dest->setCurrentIndex(1);
    }
    for (auto *input : {prompt, message, otherwise})
        input->setCursorPosition(0);
    loading = false;
    updateLinks();
    refreshGraph();
}

void ObjectNodes::updateState()
{
    bool removable = false, local = false, remote = false, clear = false, port = false;
    for (int i : canvas->selected)
    {
        const auto &n = canvas->graph.at(i);
        if (ports.contains(i))
            port = true;
        else if (linked.contains(i))
        {
            remote = true;
            removable = true;
        }
        else
        {
            local = true;
            clear |= n.type == Trigger;
            removable |= n.op != "always" && n.op != "empty";
        }
    }
    bool branch = false;
    for (int i : canvas->selected)
        branch |= linked.contains(i) && canvas->graph[i].type == Trigger;
    removeNode->setText(branch ? "Remove Trigger" : clear ? "Clear Event"
                                                : remote  ? "Remove Linked Action"
                                                          : "Remove Node");
    removeNode->setEnabled(removable && !port && !(local && remote));
    removeNode->setToolTip(branch ? "Review and remove this trigger and its connected actions. Undo restores them." : port          ? "Outcome connectors stay in the graph. Select an action instead."
                                                                                                                  : local && remote ? "Select local or linked actions separately."
                                                                                                                  : clear           ? "Clear the interaction on this prop."
                                                                                                                  : removable       ? "Remove the selection from this interaction. Undo restores the change."
                                                                                                                                    : "Select a condition or action to remove.");
    const bool active = !event.trigger.isEmpty();
    for (auto it = outcomes.begin(); it != outcomes.end(); ++it)
    {
        it.value()->setVisible(!scene.arena);
        it.value()->setEnabled(index >= 0 && (active || it.key() == "contact"));
    }
    const bool contact = projection && index >= 0 && index < scene.objects.size() && projection->physical.contains(scene.objects[index].id);
    addTrigger->setVisible(!scene.arena);
    extend->setVisible(branch && canvas->selected.size() == 1);
    extend->setEnabled(!pendingRules || !pendingRules());
    const bool ready = scene.canOpen(-1, index) && (!pendingRules || !pendingRules());
    addTrigger->setEnabled(ready);
    addTrigger->setToolTip(ready ? "Add an independent trigger. Right-click or use Shift+F10 to edit it." : !scene.canOpen(-1, index) ? "Select one free prop in a 3D room."
                                                                                                                                      : "Apply or revert Scene rules and finish pending edits first.");
    extend->setToolTip(ready ? "Add another action to this branch." : addTrigger->toolTip());
    copy->setEnabled((active || contact) && (!pendingRules || !pendingRules()));
    savePreset->setEnabled(copy->isEnabled() && event.destination.isEmpty() && event.openTarget.isNull());
    savePreset->setToolTip("Save reusable logic without a scene destination or target prop");
    const bool targetOk = copied.openTarget.isNull() || scene.canOpen(index, scene.objectIndex(copied.openTarget));
    paste->setEnabled(targetOk && (!copied.trigger.isEmpty() || hasPhysicalRule(copiedRules, copiedId)) && (copied.destination.isEmpty() || copiedProject == manifest));
    paste->setToolTip(paste->isEnabled() ? "Replace this object's event, interaction, contact and matching collision rules with an independent copy" : "Copy logic first. The target must be another prop in this room.");
    form->setRowVisible(prompt, event.trigger == "interact");
    form->setRowVisible(otherwise, active && !event.required.isEmpty());
    dest->setEnabled(active && !manifest.isEmpty() && !event.finish && event.openTarget.isNull());
    for (auto *box : {need, give})
        box->setEnabled(active);
    for (auto *box : {once, remove, sound, finish})
        box->setEnabled(active);
    finish->setEnabled(active && event.openTarget.isNull());
    message->setEnabled(active);
    if (projection && !projection->warning)
        projection->warning = itemWarning(scene, scene.rules, manifest.isEmpty(), library);
    QString hint = projection ? *projection->warning : itemWarning(scene, scene.rules, manifest.isEmpty(), library);
    if (!event.destination.isEmpty() && manifest.isEmpty())
        hint = "Standalone scene · choose Stay here to remove the project link.";
    if (hint.isEmpty())
    {
        if (!active)
            hint = contact ? "Independent triggers run without a Touch or Interact event." : "Choose a preset or add an event.";
        else
        {
            QStringList effects;
            if (event.once)
                effects << "Run once";
            if (event.remove)
                effects << "Remove object";
            if (event.sound)
                effects << "Play chime";
            hint = effects.isEmpty() ? "Object edits apply immediately." : effects.join("  ·  ");
        }
    }
    summary->setText(hint);
    summary->setToolTip(hint);
}

bool ObjectNodes::install(ObjectEvent next, const QJsonObject &data)
{
    if (index < 0 || index >= scene.objects.size() || scene.objects[index].editor != target.lock() || !pasteBehavior)
        return false;
    auto install = [&](QJsonObject *plan)
    {
        return pasteBehavior(index, next, QUuid(data["source"].toString()), data["rules"].toArray(), data["layout"].toArray(), plan);
    };
    QJsonObject plan;
    auto issue = install(&plan);
    if (issue.isEmpty() && hasBehavior(scene, scene.objects[index]))
    {
        auto original = target;
        QMessageBox confirm(QMessageBox::Question, "Replace behavior",
                            "Replace this prop’s event and its linked rules? " + behaviorSummary(plan),
                            QMessageBox::Ok | QMessageBox::Cancel, this);
        confirm.setDefaultButton(QMessageBox::Cancel);
        confirm.setDetailedText(next.trigger + " " + next.prompt + " " + next.message + "\n" + behaviorDetails(scene, library, plan));
        if (confirm.exec() != QMessageBox::Ok || !original.lock() || original.lock() != target.lock())
            return false;
    }
    if (issue.isEmpty())
        issue = install(nullptr);
    if (!issue.isEmpty())
    {
        summary->setText(issue);
        summary->setToolTip(issue);
        return false;
    }
    return true;
}

void ObjectNodes::replace(ObjectEvent next, bool rename)
{
    next.id = event.id;
    event = next;
    populate();
    save(nullptr, rename);
}

void ObjectNodes::save(QLineEdit *field, bool rename)
{
    if (loading || index < 0 || index >= scene.objects.size() || scene.objects[index].editor != target.lock())
        return;
    const auto old = scene.objects.at(index).event;
    if (!when->currentIndex())
        event = {};
    else
    {
        event.trigger = when->currentIndex() == 1 ? "touch" : "interact";
        if (event.id.isEmpty())
            event.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
        event.prompt = prompt->text().trimmed();
        event.required = need->currentText().trimmed();
        event.give = give->currentText().trimmed();
        event.message = message->text().trimmed();
        event.otherwise = otherwise->text().trimmed();
        event.once = once->isChecked();
        event.remove = remove->isChecked();
        event.finish = finish->isChecked();
        event.sound = sound->isChecked();
        event.destination = event.finish ? QString() : dest->currentData().toString();
    }
    const bool continuing = field && field == typing;
    if (commit && event.json() != old.json())
    {
        if (event.trigger.isEmpty())
        {
            if (pendingRules && pendingRules())
            {
                event = old;
                populate();
                summary->setText("Apply scene rules before clearing the event.");
                return;
            }
            auto draft = scene;
            draft.objects[index].event = event;
            const auto issue = draft.checkTargets();
            if (!issue.isEmpty())
            {
                event = old;
                populate();
                summary->setText(issue);
                summary->setToolTip(issue);
                return;
            }
        }
        commit(index, event, continuing, rename);
        typing = field;
    }
    if (!when->currentIndex())
        populate();
    else
    {
        if (event.give != old.give || event.required != old.required || event.destination != old.destination)
            updateLinks();
        if (field == prompt && !canvas->graph.isEmpty() && canvas->graph.first().op == "prompt")
        {
            canvas->graph.first().value = event.prompt;
            canvas->update();
        }
        else
            refreshGraph();
    }
}

void ObjectNodes::refreshRules()
{
    if (isVisible() && index >= 0 && index < scene.objects.size())
        refreshGraph(true);
}

void ObjectNodes::refreshGraph(bool reset)
{
    if (!projection || projection->rows != scene.rules || projection->layout != scene.nodeLayout)
    {
        projection = std::make_shared<Projection>(scene);
        reset = true;
    }
    Graph next;
    linked.clear();
    ports.clear();
    const bool interaction = !event.trigger.isEmpty();
    if (interaction)
    {
        next.append(Node{Trigger, event.trigger == "touch" ? "touch" : "prompt", event.prompt, {0, 0}});
        next.append(Node{Condition, event.required.isEmpty() ? "always" : "has", event.required, {222, 0}, 0});
        auto add = [&](QString op, QString value)
        {
            next.append(Node{Action, op, value, {444., double(next.size() - 2) * 112}, 1});
        };
        if (!event.give.isEmpty())
            add("give", event.give);
        if (event.finish)
            add("finish", event.message);
        else if (!event.message.isEmpty())
            add("message", event.message);
        if (!event.destination.isEmpty())
            add("go", event.destination);
        if (!event.openTarget.isNull())
        {
            const int i = scene.objectIndex(event.openTarget);
            add("open", i < 0 ? "Missing target" : propLabel(scene, library, i) + QString(" · %1 s").arg(event.openSeconds));
        }
        if (scene.arena)
        {
            if (next.size() == 2)
                add("empty", {});
            const double middle = (next.size() - 3) * 56.;
            next[0].pos.setY(middle);
            next[1].pos.setY(middle);
        }
    }
    if (!scene.arena && index >= 0 && index < scene.objects.size())
    {
        auto builtins = interaction ? next.mid(2) : Graph{};
        if (interaction)
            next.resize(2);
        const auto &graph = projection->graph;
        if (interaction)
            next[1].pos.setX(196);
        double y = 0;
        QStringList branches{"success", "denied", "object", "contact"};
        QHash<QString, QList<int>> actions;
        QHash<QString, int> triggers;
        const auto id = scene.objects[index].id;
        for (auto i : projection->actions.value(id))
        {
            const int root = projection->roots.value(i);
            const auto &trigger = graph[root];
            if (trigger.op == "collision" || trigger.op == "watch")
            {
                const auto key = QString::number(root);
                if (!triggers.contains(key))
                {
                    branches << key;
                    triggers.insert(key, root);
                }
                actions[key] << i;
            }
            else
                actions[trigger.op] << i;
        }
        for (const auto &op : branches)
        {
            const bool collision = triggers.contains(op);
            if (!interaction && op != "contact" && !collision)
                continue;
            const auto rows = actions.value(op);
            if (rows.isEmpty() && (op == "object" || op == "contact"))
                continue;
            const int port = next.size();
            if (collision)
            {
                linked[port] = triggers.value(op);
                const auto &source = graph[linked[port]];
                auto header = source;
                header.pos = {double(interaction ? 392 : 0), y};
                header.input = -1;
                header.group = 0;
                QStringList labels;
                for (auto prop : prop_refs::targets(source.op, source.value))
                    labels << propLabel(scene, library, scene.objectIndex(prop));
                header.value = labels.join(" / ");
                if (source.op == "watch")
                {
                    auto spec = prop_trigger::Spec::read(source.value);
                    header.value = spec.label();
                    if (labels.size() > 1)
                        header.value += " · " + labels.join(" / ");
                    header.note = header.value;
                }
                next.append(header);
            }
            else
            {
                ports[port] = op;
                next.append(Node{op == "contact" ? Trigger : Condition, outcomes[op]->text() + " +", {}, QPointF(interaction ? 392 : 0, y), op == "object" ? 0 : op == "contact" ? -1
                                                                                                                                                                                 : 1});
            }
            auto child = [&](Node n)
            {
                const int slot = next.size() - port - 1;
                n.pos = {next[port].pos.x() + 196. * (slot % 3 + 1), y + 122. * (slot / 3)};
                n.input = port;
                n.group = 0;
                next << n;
            };
            if (op == "success")
                for (const auto &n : builtins)
                    child(n);
            if (op == "denied" && !event.otherwise.isEmpty())
                child(Node{Else, "Otherwise", event.otherwise});
            for (auto i : rows)
            {
                linked[next.size()] = i;
                auto n = graph[i];
                if (objectAction(n.op))
                {
                    const int targetIndex = scene.objectIndex(QUuid(n.value.section('|', 0, 0)));
                    const auto tail = n.value.section('|', 1);
                    n.value = propLabel(scene, library, targetIndex) + " " + (QUuid(tail).isNull() ? tail : propLabel(scene, library, scene.objectIndex(QUuid(tail))));
                }
                if (musicClip(n.op) || effectClip(n.op))
                    n.value = n.value.section('|', 0, 0);
                QStringList conditions;
                for (int j = n.input; j >= 0 && graph[j].type == Condition; j = graph[j].input)
                {
                    const auto &t = graph[j];
                    if (t.op != "always" || t.join.endsWith("NOT"))
                        conditions.prepend(t.join + " " + caption(t.op) + " " + t.value);
                }
                if (!conditions.isEmpty())
                {
                    auto text = conditions.join(" ");
                    if (text.startsWith("AND "))
                        text.remove(0, 4);
                    n.note = (n.type == Else ? "Else · " : "If ") + text + (n.note.isEmpty() ? QString() : " · " + n.note);
                }
                child(n);
            }
            y += 122 * qMax(1, int((next.size() - port + 1) / 3));
            if (op == "success" || op == "denied")
                next[port].note = op == "success" ? (event.once ? "Run once" : QString()) : event.required.isEmpty() ? "Set Has item to use"
                                                                                                                     : "Missing " + event.required;
        }
    }
    reset = reset || next.size() != canvas->graph.size();
    if (!reset)
        for (int i = 0; i < next.size(); ++i)
            if (next[i].input != canvas->graph[i].input)
            {
                reset = true;
                break;
            }
    if (reset)
        canvas->selected.clear();
    else
        for (int i = 0; i < next.size(); ++i)
            next[i].pos = canvas->graph[i].pos;
    canvas->graph = next;
    canvas->refresh();
    if (reset)
        canvas->frame();
}

void ObjectNodes::editValue(int i, const QString &text)
{
    auto next = event;
    const auto op = canvas->graph[i].op;
    if (linked.contains(i) || ports.contains(i))
        return;
    if (op == "Otherwise")
        next.otherwise = text;
    else if (op == "prompt")
        next.prompt = text;
    else if (op == "has")
        next.required = text;
    else if (op == "give")
        next.give = text;
    else if (op == "message" || op == "finish")
        next.message = text;
    else
        return;
    replace(next, op == "give");
}

bool ObjectNodes::pickOpenTarget(int i)
{
    if (!pickingOpen)
        return false;
    if (i == -1 || !isVisible())
    {
        pickingOpen = false;
        updateState();
        return i == -1;
    }
    if (!scene.canOpen(index, i))
    {
        summary->setText("Choose another free prop. Esc cancels.");
        return true;
    }
    pickingOpen = false;
    auto next = event;
    next.openTarget = scene.objects[i].id;
    replace(next);
    return true;
}

void ObjectNodes::trace(const QSet<int> &path)
{
    if (!isVisible())
        return;
    QSet<int> active;
    for (auto it = linked.begin(); it != linked.end(); ++it)
        if (path.contains(it.value()))
            for (int i = it.key(); i >= 0; i = canvas->graph[i].input)
                active.insert(i);
    if (active != canvas->executing)
    {
        canvas->executing = active;
        canvas->update();
    }
}

void ObjectNodes::outcomeMenu(QMenu *popup, QString outcome)
{
    if (index < 0 || index >= scene.objects.size())
        return;
    const auto id = scene.objects[index].id;
    const auto token = target;
    auto option = [=](QString title, QString op)
    {
        popup->addAction(title, this, [=]
                         {
            if(token.lock() && token.lock()==target.lock() && addOutcome)addOutcome(id,outcome,op,{}); });
    };
    popup->addSection(outcomes[outcome]->text());
    for (const auto &op : canvas->catalog.quickActions(outcome))
        option(caption(op), op);
    option("Add action…", {});
    for (auto it = linked.begin(); it != linked.end(); ++it)
    {
        const auto n = canvas->graph[it.key()];
        int root = n.input;
        while (root >= 0 && !ports.contains(root))
            root = canvas->graph[root].input;
        if (ports.value(root) != outcome)
            continue;
        const auto label = designerLabel(n);
        popup->addAction((label.isEmpty() ? caption(n.op) : label) + " · " + n.value.left(28), this,
                         [this, i = it.value(), label]
                         {if(openRule)openRule(i,!label.isEmpty()); });
    }
}

// Operation replacement and Delete clear exactly the same event fields.
static void clearField(ObjectEvent &event, const QString &op)
{
    if (op == "Otherwise")
        event.otherwise.clear();
    else if (op == "give")
        event.give.clear();
    else if (op == "message")
        event.message.clear();
    else if (op == "go")
        event.destination.clear();
    else if (op == "open")
        event.openTarget = {};
    else if (op == "finish")
    {
        event.finish = false;
        event.message.clear();
    }
    else if (op == "has")
        event.required.clear();
}

void ObjectNodes::chooseNode(int i, QPoint where)
{
    menu->clear();
    if (ports.contains(i))
    {
        outcomeMenu(menu, ports[i]);
        menu->popup(where);
        return;
    }
    if (linked.contains(i))
    {
        const int rule = linked[i];
        if (canvas->graph[i].op == "watch" && configureTrigger)
            configureTrigger(scene.objects[index].id, rule, {});
        else if (openRule)
            openRule(rule, !designerLabel(canvas->graph[i]).isEmpty());
        return;
    }
    const auto op = i < 0 ? QString() : canvas->graph[i].op;
    if (i < 0 && !scene.arena && !event.trigger.isEmpty())
    {
        outcomeMenu(menu, "success");
        outcomeMenu(menu->addMenu("Denied"), "denied");
        menu->addSeparator();
    }
    auto option = [&](const QString &label, ObjectEvent next)
    {
        menu->addAction(label, this, [this, next]
                        { replace(next); });
    };
    if (i == 0)
    {
        for (auto trigger : {"touch", "interact"})
        {
            auto next = event;
            next.trigger = trigger;
            option(caption(trigger), next);
        }
        menu->addSeparator();
        option("No event", {});
        if (!scene.arena)
        {
            auto *sub = menu->addMenu("Add Trigger");
            sub->setEnabled(addTrigger->isEnabled());
            triggerMenu(sub, [this, token = target](QString key)
                        {
                if(configureTrigger && token.lock() && token.lock()==target.lock() && index>=0 && index<scene.objects.size())
                    configureTrigger(scene.objects[index].id,-1,key); });
        }
    }
    else if (i == 1)
    {
        auto next = event;
        if (editGate && !scene.arena)
            menu->addAction("Edit event conditions…", this, [this]
                            { editGate(index); });
        next.required.clear();
        option("Always", next);
        QComboBox items;
        itemChoices(items, scene, event.required);
        for (int k = 1; k < items.count(); ++k)
        {
            next.required = items.itemText(k);
            option("Has item · " + next.required, next);
        }
        next.required = "Key";
        option("Has item", next);
    }
    else
    {
        auto base = event;
        clearField(base, op);
        if (op == "Otherwise")
        {
            option("Remove action", base);
            menu->popup(where);
            return;
        }
        if (!scene.arena && base.openTarget.isNull() && event.destination.isEmpty() && !event.finish)
        {
            menu->addAction("Pick open target in view", this, [this]
                            {
                pickingOpen=true;
                canvas->setFocus();
                summary->setText("Click another prop in the 3D view. Esc cancels."); });
            menu->addAction("Open target…", this, [this]
                            {
                if(index<0 || index>=scene.objects.size()) return;
                editOpenTarget(this,event,scene,library,index,[this,id=scene.objects.at(index).id](QUuid target,int duration){
                    if(index<0 || index>=scene.objects.size() || scene.objects.at(index).id!=id ||
                       (!target.isNull() && !scene.canOpen(index,scene.objectIndex(target)))) {
                        summary->setText("Props changed. Reopen Open target.");return;
                    }
                    auto next=event;
                    next.openTarget=target;next.openSeconds=duration;
                    replace(next);
                }); });
        }
        if (op == "go" || (!manifest.isEmpty() && !base.finish && base.destination.isEmpty() && base.openTarget.isNull()))
        {
            auto *scenes = op == "go" ? menu : menu->addMenu("Go to scene");
            QComboBox choices;
            sceneChoices(choices, manifest, base.destination);
            for (int k = op == "go" ? 0 : 1; k < choices.count(); ++k)
            {
                auto next = base;
                next.destination = choices.itemData(k).toString();
                scenes->addAction(choices.itemText(k), this, [this, next]
                                  { replace(next); });
            }
        }
        // The small event record has three editable action fields. All other
        // actions belong to an outcome and use the catalog picker above.
        for (const auto &action : canvas->catalog.operations(Action))
        {
            if (action == op)
                continue;
            auto next = base;
            if (action == "give" && base.give.isEmpty())
                next.give = defaultValue(action);
            else if (action == "message" && !base.finish && base.message.isEmpty())
                next.message = defaultValue(action);
            else if (action == "finish" && !base.finish && base.destination.isEmpty() && base.openTarget.isNull())
            {
                next.finish = true;
                if (next.message.isEmpty())
                    next.message = event.message.isEmpty() ? defaultValue(action) : event.message;
            }
            else
                continue;
            option(caption(action), next);
        }
        if (i >= 2 && op != "empty")
        {
            menu->addSeparator();
            option("Remove action", base);
        }
        else
        {
            auto next = event;
            next.sound = !event.sound;
            option(event.sound ? "Disable chime" : "Play chime", next);
            next = event;
            next.remove = !event.remove;
            option(event.remove ? "Keep object" : "Remove object", next);
        }
    }
    menu->popup(where);
}

void ObjectNodes::removeSelected()
{
    if (canvas->selected.isEmpty())
        return;
    updateState();
    if (!removeNode->isEnabled())
    {
        summary->setText(removeNode->toolTip());
        return;
    }
    QSet<int> requested;
    for (int i : canvas->selected)
        if (linked.contains(i))
            requested.insert(linked.value(i));
    if (!requested.isEmpty())
    {
        const auto before = scene.nodeLayout, prior = scene.rules;
        auto issue = removeLinked ? removeLinked(requested) : QString("Open Scene rules.");
        if (!issue.isEmpty())
            summary->setText(issue);
        else if (before != scene.nodeLayout || prior != scene.rules)
        {
            refreshGraph(true);
            updateState();
        }
        return;
    }
    auto next = event;
    for (int i : canvas->selected)
    {
        const auto &node = canvas->graph[i];
        if (node.type == Trigger)
        {
            next = {};
            break;
        }
        clearField(next, node.op);
    }
    replace(next);
}

QList<Preset> ObjectNodes::libraryEntries() const
{
    return behaviorLibrary(manifest, savedEvents());
}

bool ObjectNodes::removePreset(QWidget *parent, const QString &name)
{
    if (QMessageBox::question(parent, "Remove preset", "Remove “" + name + "” from this computer? Existing copies will stay in their scenes.") != QMessageBox::Yes)
        return false;
    auto groups = savedEvents();
    groups.remove(name);
    QSettings settings("PicoGameEngine", "SceneStudio");
    settings.setValue(objectGroups, QJsonDocument(groups).toJson(QJsonDocument::Compact));
    settings.sync();
    if (settings.status() == QSettings::NoError)
        return true;
    QMessageBox::warning(parent, "Remove preset", "Could not remove preset.");
    return false;
}

void ObjectNodes::useOnProp(const Preset &preset, std::function<void()> done)
{
    QList<QUuid> ids;
    QStringList choices;
    QList<int> targets;
    const auto contacts = physicalRuleTargets(scene.rules);
    for (int i = 0; i < scene.objects.size(); ++i)
    {
        const auto &obj = scene.objects.at(i);
        if (!obj.selectable() || obj.placement || obj.terrain || (scene.arena && obj.asset == "humanoid"))
            continue;
        QString label = propLabel(scene, library, i);
        if (!obj.event.trigger.isEmpty() || contacts.contains(obj.id))
            label += "  (replace behavior)";
        choices << label;
        targets << i;
        ids << obj.id;
    }
    if (choices.isEmpty())
    {
        summary->setText("Add or unlock a free prop first.");
        return;
    }
    draft_input::choice(this, preset.name, preset.description + "\n\nUse on prop", choices, qMax(0, targets.indexOf(index)),
                        [this, preset, ids, done](QString, int row) -> QString
                        {
                            if (row < 0 || row >= ids.size())
                                return "Choose a prop.";
                            const auto chosen = scene.objectIndex(ids[row]);
                            if (chosen < 0)
                                return "This prop is no longer available.";
                            const auto &obj = scene.objects.at(chosen);
                            if (!obj.selectable() || obj.placement || obj.terrain || (scene.arena && obj.asset == "humanoid"))
                                return "This prop is no longer available.";
                            if (selectObject)
                                selectObject(chosen);
                            if (index != chosen || !applyPreset(preset, done))
                                return "No changes applied. Check the selected prop.";
                            return {};
                        });
}

bool ObjectNodes::applyPreset(const Preset &preset, std::function<void()> done)
{
    if (index < 0 || index >= scene.objects.size())
        return false;
    return chooseEvent(this, preset, manifest, [this, token = target, original = event.json(), rules = scene.rules, done](const ObjectEvent &next, const QJsonObject &data)
                       {
        if(!token.lock() || token.lock()!=target.lock() || original!=event.json() || rules!=scene.rules)return false;
        if(!install(next,data))return false;
        if(done)done();
        return true; });
}

void ObjectNodes::choosePreset()
{
    if (index < 0 || index >= scene.objects.size())
        return;
    auto &dialog = *new ToolForm(this);
    dialog.setWindowTitle("Object presets");
    auto *layout = new QVBoxLayout(&dialog);
    auto *browser = new PresetBrowser;
    browser->search->setPlaceholderText("Search behaviors");
    layout->addWidget(browser);
    auto *description = new QLabel;
    description->setWordWrap(true);
    description->setMinimumHeight(44);
    description->setTextFormat(Qt::PlainText);
    layout->addWidget(description);
    auto *use = new QPushButton("Use preset");
    auto *removeSaved = new QPushButton("Remove");
    auto *cancel = new QPushButton("Cancel");
    for (auto *b : {use, removeSaved, cancel})
    {
        b->setAutoDefault(false);
        browser->buttons->addWidget(b);
    }
    browser->selectionChanged = [=](const Preset *p)
    {
        description->setText(p ? p->description : "Choose a category or search for a behavior.");
        use->setEnabled(p && p->available);
        removeSaved->setVisible(p && p->saved());
    };
    browser->setEntries(libraryEntries());
    auto apply = [this, &dialog, browser, target = scene.objects.at(index).id]
    {
        if (index < 0 || index >= scene.objects.size() || scene.objects.at(index).id != target)
        {
            summary->setText("Select the original prop before using this preset.");
            return;
        }
        const auto *selected = browser->current();
        if (!selected || !selected->available)
            return;
        const auto copy = *selected;
        applyPreset(copy, [guard = QPointer<QDialog>(&dialog), browser, copy]
                    {
            if(guard){browser->used(copy);guard->accept();} });
    };
    connect(use, &QPushButton::clicked, &dialog, apply);
    connect(browser->list, &QTreeWidget::itemActivated, &dialog, apply);
    connect(cancel, &QPushButton::clicked, &dialog, &QDialog::reject);
    connect(removeSaved, &QPushButton::clicked, &dialog, [this, &dialog, browser]
            {
        const auto *selected=browser->current();
        if (!selected || !selected->saved()) return;
        if (!removePreset(&dialog,selected->name)) return;
        browser->forget(*selected);
        browser->setEntries(libraryEntries()); });
    browser->search->setFocus();
    dialog.resize(410, 510);
    dialog.present();
}

void ObjectNodes::saveGroup()
{
    if (index < 0 || !hasBehavior(scene, scene.objects[index]) || !event.destination.isEmpty() || !event.openTarget.isNull())
        return;
    if (pendingRules && pendingRules())
    {
        summary->setText("Apply scene rules before saving a group.");
        return;
    }
    draft_input::text(this, "Save Group", "Name for this object behavior", {},
                      [this, token = target, original = event.json(), rules = scene.rules](QString name) -> QString
                      {
                          if (!token.lock() || token.lock() != target.lock() || index < 0 || index >= scene.objects.size() ||
                              event.json() != original || scene.rules != rules || (pendingRules && pendingRules()))
                              return "The selected behavior changed. Reopen Save Group.";
                          if (name.size() > 48 || builtinName(name, true) || savedEvents().keys().contains(name, Qt::CaseInsensitive))
                          {
                              return "Choose a unique name of up to 48 characters.";
                          }
                          auto groups = savedEvents();
                          QJsonObject data;
                          auto error = saveBehaviorComponent(manifest, name, scene, scene.objects[index], event, data, false);
                          if (!error.isEmpty())
                              return error;
                          groups.insert(name, data);
                          QSettings settings("PicoGameEngine", "SceneStudio");
                          settings.setValue(objectGroups, QJsonDocument(groups).toJson(QJsonDocument::Compact));
                          settings.sync();
                          if (settings.status() != QSettings::NoError)
                              return "Could not save group.";
                          summary->setText("Saved in Start from…");
                          return {};
                      });
}
