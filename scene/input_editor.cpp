#include "input_map.hpp"
#include "gameplay.hpp"
#include "item_shortcuts.hpp"
#include "studio_tools.hpp"
#include "tool_form.hpp"
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDir>
#include <QFile>
#include <QHeaderView>
#include <QJsonDocument>
#include <QJsonArray>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QTreeWidget>
#include <QVBoxLayout>

namespace game_input {
QStringList review(const QString &manifest,const QJsonObject &before,const QJsonObject &after) {
    QStringList result,removed;
    for(const auto &name:before.keys()) if(!after.contains(name)) removed<<name;
    if(removed.isEmpty()) return result;
    result<<"Removing project bindings for "+removed.join(", ")+". Existing rules and unsaved graphs keep their action names.";
    const auto root=QFileInfo(manifest).absoluteDir();
    for(const auto &room:projectScenes(manifest)) {
        QFile file(root.filePath(room));
        if(!file.open(QIODevice::ReadOnly) || file.size()>32*1024*1024) {
            result<<room+" · Could not check saved rules.";
            continue;
        }
        auto doc=QJsonDocument::fromJson(file.readAll()).object();
        if(doc.contains("tiles")) doc=doc["tiles"].toObject();
        QStringList used;
        for(auto row:doc["rules"].toArray()) {
            const auto trigger=row.toArray().at(0).toString();
            const auto name=trigger.section(':',1);
            if(removed.contains(name) && QStringList{"pressed","held","released"}.contains(trigger.section(':',0,0))
               && !used.contains(name)) used<<name;
        }
        if(!used.isEmpty()) result<<room+" · "+used.join(", ");
    }
    return result;
}

class InputEditor final : public ToolForm {
    QJsonObject original,draft;
    QList<QJsonObject> history;
    QString manifest;
    std::function<QString(QJsonObject)> save;
    QComboBox *board=new QComboBox;
    QTreeWidget *table=new QTreeWidget;
    QLineEdit *name=new QLineEdit;
    QPushButton *remove=new QPushButton("Remove Action"),*undo=new QPushButton("Undo");
    QPushButton *reset=new QPushButton("Use Device Defaults");
    QLabel *status=new QLabel;
    QDialogButtonBox *buttons=new QDialogButtonBox(QDialogButtonBox::Apply|QDialogButtonBox::Cancel);
    struct Row {
        QComboBox *assigned=new QComboBox,*picker=new QComboBox;
        QPushButton *add=new QPushButton("Add Key"),*remove=new QPushButton("Remove Key");
    } desktop,device;

    QString selected() const {
        return table->currentItem()?table->currentItem()->text(0):QString();
    }
    QString profile() const {return board->currentData().toString();}
    QStringList list(const QString &action,const QString &p) const {
        const auto mapping=draft[action].toObject();
        const auto items=mapping[p!="desktop" && !mapping.contains(p)?"device":p].toArray();
        QStringList result;
        for(auto k:items) result<<k.toString();
        return result;
    }
    void refreshKeys() {
        const auto action=selected();
        const bool active=!action.isEmpty();
        remove->setEnabled(active);
        for(auto row:{&desktop,&device}) {
            const auto names=list(action,row==&desktop?"desktop":profile());
            row->assigned->clear();
            row->assigned->addItems(names);
            if(!names.isEmpty()) row->assigned->setCurrentIndex(0);
            row->assigned->setEnabled(!names.isEmpty());
            row->remove->setEnabled(!names.isEmpty());
            row->add->setEnabled(active && names.size()<8);
            row->picker->setEnabled(active);
        }
        reset->setEnabled(active && profile()!="device" && draft.value(action).toObject().contains(profile()));
    }
    void refresh(QString target) {
        const QSignalBlocker block(table);
        table->clear();
        table->setHeaderLabels({"Action","Desktop",profile()=="device"?"Device defaults":"Board keys"});
        for(const auto &action:draft.keys()) {
            auto text=list(action,profile()).join("  /  ");
            if(text.isEmpty()) text="—";
            if(profile()!="device" && !draft.value(action).toObject().contains(profile())) text+="  (default)";
            auto *item=new QTreeWidgetItem(table,{action,list(action,"desktop").join("  /  "),text});
            for(int col=0;col<3;++col) item->setToolTip(col,item->text(col));
            if(action==target) table->setCurrentItem(item);
        }
        if(target.isEmpty() && !table->currentItem()) table->setCurrentItem(table->topLevelItem(0));
        if(table->currentItem()) table->scrollToItem(table->currentItem());
        refreshKeys();
        undo->setEnabled(!history.isEmpty());
        const auto issue=validate(draft);
        buttons->button(QDialogButtonBox::Apply)->setEnabled(draft!=original && issue.isEmpty());
        status->setText(issue.isEmpty()?"Use these names with Input pressed, held or released. Apply saves the project for the next Play.":issue);
    }
    void change(const QString &action,const QString &p,const QJsonValue &value) {
        auto mapping=draft.value(action).toObject();
        mapping[p]=value;
        history<<draft;
        draft[action]=mapping;
        refresh(action);
    }
    void addRow(QVBoxLayout *layout,Row &row,bool pc) {
        const QString label=pc?"Desktop":"Device";
        row.picker->setObjectName(label+"Picker");
        row.assigned->setObjectName(label+"Keys");
        row.add->setObjectName(label+"AddKey");
        row.remove->setObjectName(label+"RemoveKey");
        row.picker->setAccessibleName(label+" key to add");
        row.assigned->setAccessibleName(label+" assigned keys");
        row.picker->addItems(keys(pc).keys());
        row.picker->setCurrentText(pc?"Space":"Enter");
        row.assigned->setPlaceholderText("No keys");
        auto *line=new QHBoxLayout;
        auto *title=new QLabel(label);
        title->setMinimumWidth(66);
        line->addWidget(title);
        line->addWidget(row.picker,1);
        line->addWidget(row.add);
        line->addWidget(row.assigned,1);
        line->addWidget(row.remove);
        layout->addLayout(line);
        connect(row.add,&QPushButton::clicked,this,[this,&row,pc]{
            const auto action=selected(),p=pc?QString("desktop"):profile();
            auto names=list(action,p);
            const auto key=row.picker->currentText();
            if(names.contains(key)) {status->setText(key+" is already assigned to "+action+".");return;}
            names<<key;
            change(action,p,QJsonArray::fromStringList(names));
            row.assigned->setCurrentText(key);
        });
        connect(row.remove,&QPushButton::clicked,this,[this,&row,pc]{
            const auto action=selected(),p=pc?QString("desktop"):profile();
            auto names=list(action,p);
            names.removeAll(row.assigned->currentText());
            change(action,p,QJsonArray::fromStringList(names));
        });
    }
    void apply() {
        auto settings=projectInfo(manifest);
        if(settings.value("inputs").toObject()!=original) {
            status->setText("The saved controls changed. Cancel and reopen Input Manager.");
            return;
        }
        auto issue=mergeProjectSettings(settings,{{"inputs",draft}});
        if(!issue.isEmpty()) {status->setText(issue);return;}
        const auto changes=review(manifest,original,draft);
        if(!changes.isEmpty() && QMessageBox::question(this,"Remove action bindings",changes.join("\n")+"\nSave these changes?",
            QMessageBox::Yes|QMessageBox::No,QMessageBox::No)!=QMessageBox::Yes) return;
        issue=save(settings);
        if(!issue.isEmpty()) {status->setText(issue);return;}
        accept();
    }
public:
    InputEditor(QWidget *parent,QString path,std::function<QString(QJsonObject)> commit)
        : ToolForm(parent),original(projectInfo(path).value("inputs").toObject()),draft(original),
          manifest(path),save(std::move(commit)) {
        setObjectName("InputManager");
        setWindowTitle("Input Manager");
        setProperty("manifest",manifest);
        auto *layout=new QVBoxLayout(this);
        auto *profiles=new QHBoxLayout;
        profiles->addWidget(new QLabel("Mapping"));
        board->setObjectName("InputBoard");
        board->setAccessibleName("Device mapping");
        board->addItem("All devices","device");
        for(auto b:gameDisplays) if(b.id!=22) board->addItem(b.name,QString::number(b.id));
        profiles->addWidget(board,1); profiles->addWidget(reset);
        layout->addLayout(profiles);
        auto *hint=new QLabel("Desktop keys work in Studio Play. Each board inherits device keys until you edit that action. Enter is Center on PicoCalc.");
        hint->setWordWrap(true);
        layout->addWidget(hint);
        table->setObjectName("InputActions");
        table->setAccessibleName("Game actions");
        table->setRootIsDecorated(false);
        table->setAlternatingRowColors(true);
        table->setColumnCount(3);
        table->header()->setSectionResizeMode(QHeaderView::Stretch);
        table->setMinimumHeight(105);
        layout->addWidget(table,1);
        auto *actions=new QHBoxLayout;
        name->setObjectName("InputName");
        name->setPlaceholderText("New action, e.g. Jump");
        name->setAccessibleName("New action name");
        auto *add=new QPushButton("Add Action");
        actions->addWidget(name,1); actions->addWidget(add); actions->addWidget(remove);
        layout->addLayout(actions);
        addRow(layout,desktop,true);
        addRow(layout,device,false);
        status->setTextFormat(Qt::PlainText);
        status->setWordWrap(true);
        status->setObjectName("InputStatus");
        layout->addWidget(status);
        buttons->addButton(undo,QDialogButtonBox::ActionRole);
        layout->addWidget(buttons);
        connect(board,&QComboBox::currentIndexChanged,this,[this]{refresh(selected());});
        connect(table,&QTreeWidget::currentItemChanged,this,[this]{refreshKeys();});
        connect(reset,&QPushButton::clicked,this,[this]{change(selected(),profile(),QJsonValue::Undefined);});
        connect(name,&QLineEdit::returnPressed,add,&QPushButton::click);
        connect(add,&QPushButton::clicked,this,[this]{
            const auto action=name->text().trimmed();
            if(!validAction(action)) {status->setText("Use up to 20 letters, digits or underscores. Start with a letter or underscore.");return;}
            if(draft.contains(action)) {focusAction(action);status->setText("This action already exists.");return;}
            history<<draft;
            draft[action]=QJsonObject();
            name->clear();
            refresh(action);
            desktop.picker->setFocus();
        });
        connect(remove,&QPushButton::clicked,this,[this]{
            const auto action=selected();
            if(!draft.contains(action)) return;
            history<<draft;
            draft.remove(action);
            refresh({});
        });
        itemShortcuts(table,[this](auto command,auto *){
            command("Edit Desktop Keys",[this]{desktop.picker->setFocus();});
            command("Edit Device Keys",[this]{device.picker->setFocus();});
            command("Remove Action",[this]{remove->click();});
        });
        connect(undo,&QPushButton::clicked,this,[this]{
            const auto action=selected();
            draft=history.takeLast();
            refresh(draft.contains(action)?action:QString());
        });
        auto *shortcut=new QShortcut(QKeySequence::Undo,this);
        shortcut->setContext(Qt::WidgetWithChildrenShortcut);
        connect(shortcut,&QShortcut::activated,undo,&QPushButton::click);
        connect(buttons->button(QDialogButtonBox::Apply),&QPushButton::clicked,this,&InputEditor::apply);
        connect(buttons,&QDialogButtonBox::rejected,this,&QDialog::reject);
        for(auto *button:findChildren<QPushButton*>()) button->setAutoDefault(false);
        refresh({});
    }
    void focusAction(const QString &action) {
        if(action.isEmpty()) return;
        refresh(action);
        if(draft.contains(action)) table->setFocus();
        else {
            name->setText(action);
            name->setFocus();
            status->setText("Choose Add Action to define keys for "+action+".");
        }
    }
};

void edit(QWidget *parent,const QString &manifest,const QString &action,std::function<QString(QJsonObject)> save) {
    for(auto *form:parent->findChildren<QDialog*>("InputManager")) {
        if(form->isVisibleTo(form->parentWidget()) && form->property("manifest")==manifest) {
            auto *editor=static_cast<InputEditor*>(form);
            if(auto *shelf=parent->findChild<QTabWidget*>("StudioTools"))
                static_cast<ToolShelf*>(shelf)->showForm(editor);
            editor->focusAction(action);
            return;
        }
    }
    auto *editor=new InputEditor(parent,manifest,std::move(save));
    editor->present();
    editor->focusAction(action);
}
}
