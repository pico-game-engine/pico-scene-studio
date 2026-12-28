#include "sprite_drafts.hpp"
#include "sprite_panel.hpp"
#include "item_shortcuts.hpp"
#include <QAction>
#include <QDialog>
#include <QDateTime>
#include <QDialogButtonBox>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QKeySequenceEdit>
#include <QLabel>
#include <QListWidget>
#include <QMessageBox>
#include <QPushButton>
#include <QSaveFile>
#include <QSettings>
#include <QStandardPaths>
#include <QVBoxLayout>
#include <QUuid>

namespace sprites {
namespace {
QDir drafts() {
    return QDir(QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation)+"/sprite-drafts");
}
QStringList codes(const QList<QKeySequence> &keys) {
    QStringList list;
    for(auto key:keys)list<<key.toString();
    return list;
}
QString keyPath(QAction *a) {
    // One binding for finishing the draft in both standalone and embedded editors.
    const auto name=a->text()=="Save sprite…"?QString("Apply"):a->text();
    return "sprite/keys/"+name.toUtf8().toHex();
}
void assign(QAction *a,const QList<QKeySequence> &keys) {
    if(!a->property("spriteHint").isValid())a->setProperty("spriteHint",a->toolTip().section(" · ",0,0));
    a->setShortcuts(keys);
    a->setToolTip(a->property("spriteHint").toString()+(keys.isEmpty()?QString():" · "+codes(keys).join(" or ")));
}
}
bool saveDraftFile(const QString &id,const Sequence &seq,int frame) {
    return saveArtDraft(id,seq.document(),seq.tile?"tile":seq.prop?"prop":
                        seq.frames.first().size()==QSize(320,240)?"background":"character",frame);
}
bool saveArtDraft(const QString &id,const Obj &document,QString kind,int frame) {
    if(QUuid(id).isNull())return false;
    auto root=drafts();
    if(!root.mkpath("."))return false;
    QSaveFile file(root.filePath(id+".json"));
    Obj record{{"document",document},{"frame",frame},{"kind",kind}};
    const auto bytes=QJsonDocument(record).toJson(QJsonDocument::Compact);
    return file.open(QIODevice::WriteOnly) && file.write(bytes)==bytes.size() && file.commit();
}
void discardDraft(const QString &id) {
    if(!QUuid(id).isNull())QFile::remove(drafts().filePath(id+".json"));
}
QString draftCommand(const Obj &args,Obj &result) {
    const auto root=drafts();
    const auto id=args["id"].toString();
    const bool remove=args["remove"].toBool(),preview=args["preview"].toBool();
    Array entries;
    if((remove || args.contains("id")) && id.isEmpty())return "Choose a recovery ID.";
    for(auto info:root.entryInfoList({"*.json"},QDir::Files|QDir::NoSymLinks,QDir::Time)) {
        const auto key=info.completeBaseName();
        if(QUuid(key).isNull() || (!id.isEmpty() && id!=key))continue;
        QFile file(info.filePath());
        if(!file.open(QIODevice::ReadOnly))continue;
        auto record=QJsonDocument::fromJson(file.readAll()).object();
        auto doc=record["document"].toObject();
        Obj row{{"id",key},{"kind",record["kind"]},{"name",doc["name"]},{"frame",record["frame"]},
                {"date",info.lastModified().toString(Qt::ISODate)},{"count",doc["holds"].toArray().size()}};
        if(record["kind"]=="font")row["count"]=doc["glyphs"].toObject().size();
        if(id.isEmpty()){entries.append(row);continue;}
        result=row;
        if(!remove)result["document"]=doc;
        else if(!preview) {
            if(!args["confirm"].toBool())return "Confirm removal of this recovery file.";
            if(!file.remove())return "Cannot remove the draft.";
            result["removed"]=true;
        }
        return {};
    }
    if(!id.isEmpty())return "No such recovery file.";
    result["drafts"]=entries;
    return {};
}
void chooseDraft(QWidget *parent,std::function<void(const Obj &)> use) {
    if(SpritePage::resume(parent,"recover"))return;
    auto &d=*new SpritePage(parent);d.setWindowTitle("Recover sprite draft");
    auto &layout=*new QVBoxLayout(&d);
    auto &intro=d.control<QLabel>("Open a copy. Delete removes only the recovery file.");
    auto &list=d.control<QListWidget>();
    auto &buttons=d.control<QDialogButtonBox>(QDialogButtonBox::Open|QDialogButtonBox::Cancel);
    auto *remove=buttons.addButton("Delete draft…",QDialogButtonBox::ActionRole);
    auto *open=buttons.button(QDialogButtonBox::Open);
    layout.addWidget(&intro);layout.addWidget(&list);layout.addWidget(&buttons);
    Obj data;draftCommand({},data);
    for(auto raw:data["drafts"].toArray()) {
        auto row=raw.toObject();
        auto format=row["kind"]=="font" ? QString("%1   ·   %2 custom glyphs   ·   %3\n%4"):
                                         QString("%1   ·   %2 frames   ·   %3\n%4");
        auto item=new QListWidgetItem(format.arg(row["name"].toString())
                .arg(row["count"].toInt()).arg(row["kind"].toString(),row["date"].toString()),&list);
        item->setData(Qt::UserRole,row["id"].toString());
    }
    auto update=[&intro,&list,open,remove]{
        open->setEnabled(list.currentItem());remove->setEnabled(list.currentItem());
        if(list.count()==0)intro.setText("No interrupted sprite drafts.");
    };
    QObject::connect(&list,&QListWidget::currentRowChanged,&d,update);
    QObject::connect(&list,&QListWidget::itemActivated,&d,&QDialog::accept);
    QObject::connect(&buttons,&QDialogButtonBox::accepted,&d,&QDialog::accept);
    QObject::connect(&buttons,&QDialogButtonBox::rejected,&d,&QDialog::reject);
    QObject::connect(remove,&QPushButton::clicked,&d,[&d,&list,&intro,update]{
        if(!list.currentItem() || QMessageBox::question(&d,"Delete draft",list.currentItem()->text()+"\nDelete this recovery file?",
           QMessageBox::Yes|QMessageBox::Cancel,QMessageBox::Cancel)!=QMessageBox::Yes)return;
        Obj ignored;
        auto issue=draftCommand({{"id",list.currentItem()->data(Qt::UserRole).toString()},{"remove",true},{"confirm",true}},ignored);
        if(!issue.isEmpty()){intro.setText(issue);return;}
        delete list.takeItem(list.currentRow());update();
    });
    itemShortcuts(&list,[&d,remove](auto menu,auto *){
        menu("Recover draft",[&d]{d.accept();});
        menu("Delete draft…",[remove]{remove->click();});
    });
    list.setCurrentRow(0);update();d.resize(430,330);
    QObject::connect(&d,&QDialog::accepted,parent,[&list,use]{
        if(!list.currentItem())return;
        Obj result;
        auto error=draftCommand({{"id",list.currentItem()->data(Qt::UserRole).toString()}},result);
        if(error.isEmpty())use(result);
    });
    d.openTab("recover");
}
void loadKeys(const QList<QPointer<QAction>> &actions) {
    QSettings prefs("PicoGameEngine","SceneStudio");
    for(auto a:actions)if(a) {
        if(!a->property("spriteDefaults").isValid())a->setProperty("spriteDefaults",codes(a->shortcuts()));
        QList<QKeySequence> keys;
        for(auto raw:prefs.value(keyPath(a),a->property("spriteDefaults")).toStringList())keys.append(QKeySequence::fromString(raw));
        assign(a,keys);
    }
}
QString configureKeys(const QList<QPointer<QAction>> &actions,const Obj &args,Obj &result) {
    auto name=args["command"].toString();
    Array list;
    if(!args.contains("command")) {
        if(args.contains("keys") || args.contains("reset"))return "Choose a command.";
        for(auto a:actions)if(a && a->isVisible())list.append(Obj{{"command",a->text()},
            {"keys",Array::fromStringList(codes(a->shortcuts()))},{"defaults",Array::fromStringList(a->property("spriteDefaults").toStringList())}});
        result["commands"]=list;return {};
    }
    QAction *action=nullptr;
    for(auto a:actions)if(a && a->text()==name)action=a;
    if(!action)return "Choose an existing sprite command.";
    const bool reset=args["reset"].toBool();
    auto entries=reset?Array::fromStringList(action->property("spriteDefaults").toStringList()):args["keys"].toArray();
    if((!reset && !args["keys"].isArray()) || (reset && args.contains("keys")) || entries.size()>2)
        return "Choose up to two keys or reset.";
    QList<QKeySequence> keys;
    for(auto raw:entries) {
        auto key=QKeySequence::fromString(raw.toString());
        if(key.count()!=1 || key[0].key()==Qt::Key_unknown || keys.contains(key) ||
            QStringList{"F10","Menu","Shift+F10","Ctrl+Shift+P","Esc","Return","Enter","Tab","Backtab"}.contains(key.toString()))
            return "Choose a valid, unreserved single shortcut.";
        for(auto other:actions)if(other && other!=action && other->shortcuts().contains(key))
            return key.toString()+" is already assigned to "+other->text()+".";
        keys.append(key);
    }
    if(!args["preview"].toBool()) {
        if(!args["confirm"].toBool())return "Confirm a sprite shortcut change.";
        QSettings prefs("PicoGameEngine","SceneStudio");
        if(reset)prefs.remove(keyPath(action));else prefs.setValue(keyPath(action),codes(keys));
        prefs.sync();
        if(prefs.status()!=QSettings::NoError)return "Cannot save sprite shortcuts.";
        assign(action,keys);
    }
    result={{"command",name},{"keys",Array::fromStringList(codes(keys))}};
    return {};
}
void customizeKeys(QWidget *parent,const QList<QPointer<QAction>> &actions) {
    if(SpritePage::resume(parent,"keys"))return;
    auto &d=*new SpritePage(parent);d.setWindowTitle("Shortcuts");
    auto &layout=*new QVBoxLayout(&d);
    auto &intro=d.control<QLabel>("Canvas and frame shortcuts · Ctrl+Shift+P searches commands. F10 shows ribbon hints. Right-drag erases, Shift-click samples and middle-drag pans.");
    intro.setWordWrap(true);
    auto &list=d.control<QListWidget>();list.setAccessibleName("Sprite commands");
    auto &primary=d.control<QKeySequenceEdit>(),&alternate=d.control<QKeySequenceEdit>();
    primary.setAccessibleName("Primary shortcut");alternate.setAccessibleName("Alternate shortcut");
    for(auto *field:{&primary,&alternate}){field->setMaximumSequenceLength(1);field->setClearButtonEnabled(true);}
    auto &keys=*new QHBoxLayout;keys.addWidget(&primary);keys.addWidget(&alternate);
    auto &buttons=d.control<QDialogButtonBox>(QDialogButtonBox::Apply|QDialogButtonBox::Close);
    auto *reset=buttons.addButton("Reset selected",QDialogButtonBox::ResetRole);
    auto &hint=d.control<QLabel>("Select a command, press a key combination, then Apply.");hint.setWordWrap(true);
    layout.addWidget(&intro);layout.addWidget(&list);layout.addLayout(&keys);layout.addWidget(&hint);layout.addWidget(&buttons);
    for(auto a:actions)if(a && a->isVisible()) {
        auto item=new QListWidgetItem(a->text()+"     "+codes(a->shortcuts()).join(" or "),&list);
        item->setData(Qt::UserRole,actions.indexOf(a));
    }
    auto selected=[actions,&list]{return actions[list.currentItem()->data(Qt::UserRole).toInt()];};
    QObject::connect(&list,&QListWidget::currentRowChanged,&d,[selected,&list,&primary,&alternate]{
        if(!list.currentItem())return;
        auto keys=selected()->shortcuts();
        primary.setKeySequence(keys.value(0));alternate.setKeySequence(keys.value(1));
    });
    auto change=[actions,selected,&list,&primary,&alternate,&hint](bool restore){
        if(!list.currentItem())return;
        auto a=selected();
        Obj spec{{"command",a->text()},{"confirm",true}},result;
        Array values;
        for(auto *field:{&primary,&alternate})if(!field->keySequence().isEmpty())values.append(field->keySequence().toString());
        if(restore)spec["reset"]=true;else spec["keys"]=values;
        auto error=configureKeys(actions,spec,result);
        if(!error.isEmpty()){hint.setText(error);return;}
        list.currentItem()->setText(a->text()+"     "+codes(a->shortcuts()).join(" or "));
        primary.setKeySequence(a->shortcuts().value(0));alternate.setKeySequence(a->shortcuts().value(1));
        hint.setText("Saved "+a->text()+".");
    };
    QObject::connect(buttons.button(QDialogButtonBox::Apply),&QPushButton::clicked,&d,[change]{change(false);});
    QObject::connect(reset,&QPushButton::clicked,&d,[change]{change(true);});
    QObject::connect(&buttons,&QDialogButtonBox::rejected,&d,&QDialog::reject);
    list.setCurrentRow(0);d.resize(480,430);d.openTab("keys");
}
}
