#include "tile_game.hpp"
#include "draft_input.hpp"
#include "item_shortcuts.hpp"
#include "tile_project.hpp"
#include <QCheckBox>
#include <QFormLayout>
#include <QJsonDocument>
#include <QListWidget>
#include <QPlainTextEdit>

namespace project_assets {
namespace {
using Obj = QJsonObject;
using Arr = QJsonArray;

QComboBox *choice(QString name) {
    auto *box = new QComboBox;
    box->setObjectName(name);
    box->setAccessibleName(name);
    box->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    box->setMinimumContentsLength(12);
    return box;
}

QString levelName(const Obj &level) {
    const auto title = level["title"].toString();
    return title.isEmpty() ? level["room"].toString() : title;
}

using Read = std::function<Obj()>;
Read movementForm(ToolForm *d, QVBoxLayout *layout, const Obj &data, QString room, QString key, int index) {
    const auto groups = data["groups"].toObject();
    auto *form = new QFormLayout;
    form->setRowWrapPolicy(QFormLayout::WrapLongRows);
    layout->addLayout(form);
    auto *mode = choice("MovementOperation");
    mode->addItem("Create link", "create");
    mode->addItem("Insert linked preset", "insert");
    if (!groups.isEmpty()) {
        mode->addItem("Update group", "update");
        mode->addItem("Link more actions", "link");
        mode->addItem("Override one use", "override");
        mode->addItem("Reset to group", "reset");
        mode->addItem("Unlink one use", "unlink");
        mode->addItem("Remove empty group", "remove");
    }
    form->addRow("&Task", mode);
    auto *group = choice("MovementGroup");
    for (auto id : groups.keys()) {
        auto g = groups.value(id);
        group->addItem(g["name"].toString() + " · " + g["op"].toString() + " " + g["value"].toString(), id);
    }
    form->addRow("&Group", group);
    auto *name = new QLineEdit;
    name->setObjectName("MovementName");
    name->setPlaceholderText("e.g. Trail jump");
    form->addRow("&Name", name);
    auto *preset = choice("MovementPreset");
    for (QJsonValue p : data["presets"].toArray())
        preset->addItem(p["name"].toString() + " · " + p["key"].toString().section('/', 1, 1), p.toObject());
    form->addRow("&Preset", preset);
    auto *parameter = choice("MovementParameter");
    form->addRow("Para&meter", parameter);
    auto *use = choice("MovementUse");
    form->addRow("&Use", use);
    auto *value = new QLineEdit;
    value->setObjectName("MovementValue");
    value->setPlaceholderText("Use first selected value");
    form->addRow("&Value", value);
    auto *hint = new QLabel;
    hint->setWordWrap(true);
    layout->addWidget(hint);
    struct Row {
        Obj level;
        QComboBox *pick;
        QCheckBox *local;
    };
    QList<Row> rows;
    auto *grid = new QGridLayout;
    layout->addLayout(grid);
    int line = 0;
    for (QJsonValue l : data["levels"].toArray()) {
        const auto level = l.toObject();
        auto *pick = choice("MovementTarget" + QString::number(line));
        auto *local = new QCheckBox("Local");
        local->setObjectName("MovementLocal" + QString::number(line));
        const auto title = levelName(level);
        pick->setAccessibleName(title + " action");
        local->setAccessibleName(title + " local override");
        auto *label = new QLabel(title);
        label->setTextFormat(Qt::PlainText);
        label->setToolTip(level["room"].toString());
        label->setBuddy(pick);
        grid->addWidget(label, line, 0);
        grid->addWidget(pick, line, 1);
        grid->addWidget(local, line++, 2);
        rows.append({level, pick, local});
        QObject::connect(pick, &QComboBox::currentIndexChanged, d, [=](int n) { local->setEnabled(n > 0); });
    }
    grid->setColumnStretch(1, 1);
    auto *match = new QPushButton("Match selected action in other levels");
    match->setObjectName("MovementMatch");
    match->setToolTip("Start with one selection. Fill skipped levels only where the action and trigger have "
                      "a single match.");
    layout->addWidget(match);
    QObject::connect(match, &QPushButton::clicked, d, [=] {
        Obj source;
        for (auto row : rows)
            if (row.pick->currentIndex() > 0) {
                if (!source.isEmpty()) return hint->setText("Start with just one selected action.");
                source = row.pick->currentData().toJsonObject();
            }
        if (source.isEmpty()) return hint->setText("Choose one action to match first.");
        int count = 0;
        for (auto row : rows)
            if (row.pick->currentIndex() == 0) {
                QList<int> matches;
                for (int i = 1; i < row.pick->count(); ++i) {
                    const auto n = row.pick->itemData(i).toJsonObject();
                    if (n["op"] == source["op"] && n["trigger"] == source["trigger"]) matches.append(i);
                }
                if (matches.size() == 1) {
                    row.pick->setCurrentIndex(matches.first());
                    ++count;
                }
            }
        if (value->text().isEmpty() && mode->currentData() == "create")
            value->setText(source["value"].toString());
        hint->setText(
            QString("Matched %1 more levels. Check the selections and mark any local overrides.").arg(count));
    });
    QString initial;
    for (const auto &row : rows)
        if (row.level["room"] == room)
            for (QJsonValue n : row.level["nodes"].toArray())
                if (n["index"] == index) initial = n["nodeId"].toString();
    if (!key.isEmpty()) {
        mode->setCurrentIndex(1);
        preset->setCurrentIndex(-1);
        for (int i = 0; i < preset->count(); ++i)
            if (preset->itemData(i).toJsonObject().value("key") == key) preset->setCurrentIndex(i);
    } else if (!groups.isEmpty()) {
        if (index < 0)
            mode->setCurrentIndex(2);
        else if (!initial.isEmpty())
            for (auto id : groups.keys())
                for (QJsonValue u : groups.value(id)["uses"].toArray())
                    if (u["room"] == room && u["nodeId"] == initial) {
                        group->setCurrentIndex(group->findData(id));
                        mode->setCurrentIndex(2);
                    }
    }
    QObject::connect(use, &QComboBox::currentIndexChanged, d, [=] {
        if (mode->currentData() != "override" || use->currentIndex() < 0) return;
        const auto selected = use->currentData().toJsonObject();
        for (const auto &row : rows)
            if (row.level["room"] == selected["room"])
                for (QJsonValue n : row.level["nodes"].toArray())
                    if (n["nodeId"] == selected["nodeId"]) value->setText(n["value"].toString());
    });
    auto refresh = [=] {
        const auto op = mode->currentData().toString();
        const bool insert = op == "insert", create = op == "create", link = op == "link",
                   select = create || insert || link;
        const bool one = op == "override" || op == "reset" || op == "unlink";
        const auto g = groups.value(group->currentData().toString());
        match->setVisible(create || link);
        form->setRowVisible(group, !insert && !create);
        form->setRowVisible(name, insert || create);
        form->setRowVisible(preset, insert);
        form->setRowVisible(parameter, insert);
        form->setRowVisible(use, one);
        form->setRowVisible(value, create || insert || op == "update" || op == "override");
        value->setText(select ? "" : g["value"].toString());
        parameter->clear();
        for (QJsonValue n : preset->currentData().toJsonObject().value("nodes").toArray())
            parameter->addItem(n["label"].toString(), n["index"].toInt());
        use->clear();
        for (QJsonValue u : g["uses"].toArray()) {
            auto label = u["room"].toString();
            for (auto row : rows)
                if (row.level["room"] == u["room"])
                    for (QJsonValue n : row.level["nodes"].toArray())
                        if (n["nodeId"] == u["nodeId"]) label += " · " + n["label"].toString();
            use->addItem(label + (u.toObject().contains("override") ? " · local" : ""), u.toObject());
            if (!initial.isEmpty() && u["room"] == room && u["nodeId"] == initial)
                use->setCurrentIndex(use->count() - 1);
        }
        hint->setText(select ? "Select the same movement action in each level. Local keeps that level’s "
                               "value when the group changes."
                      : op == "unlink"   ? "Keep this use as an independent copy."
                      : op == "remove"   ? "Unlink all uses before removing the group."
                      : op == "override" ? "This use will keep its own value."
                      : op == "reset"    ? "This use will follow future updates."
                                         : "Preview lists every affected level and local override.");
        for (int i = 0; i < rows.size(); ++i) {
            auto row = rows[i];
            for (int j = 0; j < 3; ++j)
                grid->itemAtPosition(i, j)->widget()->setVisible(select);
            row.pick->clear();
            row.pick->addItem("Skip");
            row.local->setChecked(false);
            if (insert)
                row.pick->addItem("Insert here");
            else
                for (QJsonValue n : row.level["nodes"].toArray()) {
                    if (link && n["op"] != g["op"]) continue;
                    row.pick->addItem(n["label"].toString(), n.toObject());
                    if (create && row.level["room"] == room && n["index"] == index)
                        row.pick->setCurrentIndex(row.pick->count() - 1);
                }
        }
    };
    for (auto *box : {mode, group, preset})
        QObject::connect(box, &QComboBox::currentIndexChanged, d, refresh);
    refresh();
    return [=] {
        const auto op = mode->currentData().toString();
        Obj req{{"operation", op}};
        if (op == "create" || op == "insert")
            req["name"] = name->text().trimmed();
        else
            req["groupId"] = group->currentData().toString();
        if (op == "insert") {
            req["preset"] = preset->currentData().toJsonObject().value("key");
            req["parameter"] = parameter->currentData().toInt();
        }
        if (op == "override" || op == "reset" || op == "unlink") {
            auto u = use->currentData().toJsonObject();
            req["room"] = u.value("room");
            req["nodeId"] = u.value("nodeId");
        }
        if (op == "create" || op == "insert" || op == "link") {
            Arr targets;
            for (auto row : rows)
                if (row.pick->currentIndex() > 0) {
                    Obj u{{"room", row.level["room"]}, {"local", row.local->isChecked()}};
                    const auto n = row.pick->currentData().toJsonObject();
                    if (op != "insert") {
                        if (n.contains("nodeId"))
                            u["nodeId"] = n["nodeId"];
                        else
                            u["index"] = n["index"];
                    }
                    targets.append(u);
                }
            req["uses"] = targets;
        }
        if (!value->isHidden() && !value->text().trimmed().isEmpty()) req["value"] = value->text().trimmed();
        return req;
    };
}

Read actorForm(ToolForm *d, QVBoxLayout *layout, const Obj &data, QString room, QPlainTextEdit *review) {
    auto *form = new QFormLayout;
    form->setRowWrapPolicy(QFormLayout::WrapLongRows);
    layout->addLayout(form);
    auto *level = choice("BatchLevel"), *mode = choice("BatchOperation"), *actor = choice("BatchActor");
    for (QJsonValue l : data["levels"].toArray()) {
        level->addItem(levelName(l.toObject()) + " · " + l["room"].toString(), l.toObject());
        if (l["room"] == room) level->setCurrentIndex(level->count() - 1);
    }
    mode->addItem("Update", "update");
    mode->addItem("Add", "add");
    mode->addItem("Remove", "remove");
    form->addRow("&Level", level);
    form->addRow("&Task", mode);
    form->addRow("&Actor", actor);
    auto *name = new QLineEdit;
    name->setObjectName("BatchName");
    form->addRow("&Name", name);
    auto *behavior = choice("BatchBehavior");
    behavior->addItems(
        {"Keep behavior", "still", "horizontal", "vertical", "chase", "navigate", "ground", "route"});
    form->addRow("&Behavior", behavior);
    auto spin = [=](QString title, QString id, int min, int max) {
        auto *box = new QSpinBox;
        box->setObjectName(id);
        box->setRange(min - 1, max);
        box->setValue(min - 1);
        box->setSpecialValueText("Keep");
        form->addRow(title, box);
        return box;
    };
    auto *pace = spin("&Pace", "BatchPace", 1, 16), *damage = spin("&Damage", "BatchDamage", 0, 100);
    auto *x = spin("Cell &X", "BatchX", 0, TileGame::maxColumns-1), *y = spin("Cell &Y", "BatchY", 0, 63);
    auto *advanced = new QLineEdit;
    advanced->setPlaceholderText("Optional route, radius or pixels as JSON");
    advanced->setObjectName("BatchAdvanced");
    form->addRow("Ad&vanced", advanced);
    auto reload = [=] {
        const bool add = mode->currentIndex() == 1, remove = mode->currentIndex() == 2;
        form->setRowVisible(actor, !add);
        form->setRowVisible(name, add);
        for (QWidget *field : QList<QWidget *>{pace, damage, x, y, behavior, advanced})
            form->setRowVisible(field, !remove);
        actor->clear();
        for (QJsonValue a : level->currentData().toJsonObject().value("actors").toArray())
            actor->addItem(
                a["name"].toString() +
                    QString(" · pace %1 · damage %2").arg(a["pace"].toInt()).arg(a["damage"].toInt()),
                a["name"].toString());
    };
    for (auto *box : {level, mode})
        QObject::connect(box, &QComboBox::currentIndexChanged, d, reload);
    reload();
    auto *list = new QListWidget;
    list->setObjectName("BatchQueue");
    list->setAccessibleName("Queued actor changes");
    list->setMaximumHeight(120);
    auto *add = new QPushButton("Add change"), *remove = new QPushButton("Remove change");
    add->setObjectName("BatchAdd");
    remove->setObjectName("BatchRemove");
    auto *buttons = new QHBoxLayout;
    buttons->addWidget(add);
    buttons->addWidget(remove);
    layout->addLayout(buttons);
    layout->addWidget(list);
    QObject::connect(add, &QPushButton::clicked, d, [=] {
        const auto op = mode->currentData().toString();
        Obj patch{{"name", op == "add" ? name->text().trimmed() : actor->currentData().toString()}};
        if (op != "remove") {
            if (!advanced->text().trimmed().isEmpty()) {
                const auto fields = QJsonDocument::fromJson(advanced->text().toUtf8());
                if (!fields.isObject()) return review->setPlainText("Use a JSON object in Advanced.");
                for (auto k : fields.object().keys()) {
                    if (k != "route" && k != "radius" && k != "pixels")
                        return review->setPlainText("Advanced accepts route, radius and pixels.");
                    patch[k] = fields.object().value(k);
                }
            }
            if (behavior->currentIndex() > 0) patch["behavior"] = behavior->currentText();
            auto set = [&](QString k, QSpinBox *field) {
                if (field->value() != field->minimum()) patch[k] = field->value();
            };
            set("pace", pace);
            set("damage", damage);
            set("x", x);
            set("y", y);
        }
        const auto path = level->currentData().toJsonObject().value("room").toString();
        auto *item = new QListWidgetItem(op + " · " + path + " · " + patch["name"].toString(), list);
        item->setData(Qt::UserRole, Obj{{"room", path}, {"operation", op}, {"actor", patch}});
        list->setCurrentItem(item);
        review->setPlainText("Preview the queued changes before applying.");
    });
    auto drop = [=] { delete list->takeItem(list->currentRow()); };
    QObject::connect(remove, &QPushButton::clicked, d, drop);
    itemShortcuts(list, [=](auto add, auto *) { add("Remove change", drop); });
    return [=] {
        Arr batch;
        for (int i = 0; i < list->count(); ++i)
            batch.append(list->item(i)->data(Qt::UserRole).toJsonObject());
        return Obj{{"operation", "batch"}, {"batch", batch}};
    };
}
} // namespace

void tileProjectDialog(QWidget *parent, ClipCommand command, QString room, bool actors, QString key,
                       int index) {
    const QString id = actors ? "BatchActors"
                       : key.isEmpty() && index < 0
                           ? "SharedMovement"
                           : "SharedMovement/" + room + "/" + key + "/" + QString::number(index);
    if (ToolForm::resume(parent, id)) return;
    auto *d = new ToolForm(parent);
    d->setObjectName(id);
    d->setProperty("draftWidth", 440);
    d->setWindowTitle(actors ? "Batch edit actors" : "Share Scene Rules");
    auto *layout = new QVBoxLayout(d);
    Obj data;
    const auto issue = command({{"operation", "inspect"}}, data);
    if (!issue.isEmpty()) {
        auto *label = new QLabel(issue);
        label->setWordWrap(true);
        layout->addWidget(label);
        d->present();
        return;
    }
    auto *review = new QPlainTextEdit;
    review->setObjectName("ProjectReview");
    review->setReadOnly(true);
    review->setAccessibleName("Change review");
    review->setMinimumHeight(124);
    review->setPlaceholderText("Preview changes to check the affected levels.");
    auto fields =
        actors ? actorForm(d, layout, data, room, review) : movementForm(d, layout, data, room, key, index);
    auto read = [fields, snapshot = data.value("snapshot")] {
        auto request = fields();
        request["snapshot"] = snapshot;
        return request;
    };
    auto *preview = new QPushButton("Preview changes");
    preview->setObjectName("ProjectPreview");
    layout->addWidget(preview);
    layout->addWidget(review, 1);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Apply | QDialogButtonBox::Cancel);
    layout->addWidget(buttons);
    auto *apply = buttons->button(QDialogButtonBox::Apply);
    apply->setObjectName("ProjectApply");
    apply->setEnabled(false);
    buttons->button(QDialogButtonBox::Cancel)->setObjectName("ProjectCancel");
    QObject::connect(buttons, &QDialogButtonBox::rejected, d, &QDialog::reject);
    auto invalidate = [apply, review] {
        if (!apply->isEnabled()) return;
        apply->setEnabled(false);
        review->setPlainText("The draft changed. Preview it again.");
    };
    if (actors) {
        auto *queue = d->findChild<QListWidget *>("BatchQueue");
        QObject::connect(queue->model(), &QAbstractItemModel::rowsInserted, d, invalidate);
        QObject::connect(queue->model(), &QAbstractItemModel::rowsRemoved, d, invalidate);
    } else {
        for (auto *box : d->findChildren<QComboBox *>())
            QObject::connect(box, &QComboBox::currentIndexChanged, d, invalidate);
        for (auto *line : d->findChildren<QLineEdit *>())
            QObject::connect(line, &QLineEdit::textChanged, d, invalidate);
        for (auto *check : d->findChildren<QCheckBox *>())
            QObject::connect(check, &QCheckBox::toggled, d, invalidate);
    }
    auto &approved = d->keep<Obj>();
    QObject::connect(preview, &QPushButton::clicked, d, [=, &approved] {
        apply->setEnabled(false);
        auto req = read();
        req["preview"] = true;
        Obj reply;
        const auto problem = command(req, reply);
        if (!problem.isEmpty()) return review->setPlainText(problem);
        QStringList lines;
        for (QJsonValue c : reply.value("changes").toArray()) {
            auto title = c["room"].toString();
            for (QJsonValue l : data.value("levels").toArray())
                if (l["room"] == c["room"]) title = levelName(l.toObject());
            if (actors) {
                QStringList fields;
                const auto before = c["before"].toObject(), after = c["after"].toObject();
                for (auto k : after.keys())
                    if (before[k] != after[k] && k != "name")
                        fields << k + (after[k].isDouble() || after[k].isString()
                                           ? " " + before[k].toVariant().toString() + " → " +
                                                 after[k].toVariant().toString()
                                           : " changed");
                lines << title + " · " + c["operation"].toString() + " " + c["actor"].toString() + " · " +
                             fields.join(", ");
            } else if (c["operation"].isString())
                lines << c["operation"].toString() + " " + title + c["name"].toString();
            else
                lines << QString("%1 · #%2 · %3 → %4%5")
                             .arg(title)
                             .arg(c["index"].toInt() + 1)
                             .arg(c["before"].toString(), c["after"].toString(),
                                  c["local"].toBool() ? " · local" : "");
        }
        review->setPlainText(lines.join("\n"));
        approved = read();
        approved["digest"] = reply.value("digest");
        apply->setEnabled(true);
    });
    QObject::connect(apply, &QPushButton::clicked, d, [=, &approved] {
        auto req = approved;
        const auto token = req.take("digest");
        if (req != read()) return review->setPlainText("The draft changed. Preview it again.");
        req["digest"] = token;
        req["confirm"] = true;
        Obj reply;
        const auto problem = command(req, reply);
        if (!problem.isEmpty()) return review->setPlainText(problem);
        d->accept();
    });
    d->present();
}
} // namespace project_assets
