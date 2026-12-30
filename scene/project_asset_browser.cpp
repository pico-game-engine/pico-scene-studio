#include "tracker.hpp"
#include "sprite_studio.hpp"
#include "clip_drag.hpp"
#include "item_shortcuts.hpp"
#include "project_assets.hpp"
#include "studio_tools.hpp"
#include "tool_form.hpp"
#include <QComboBox>
#include <QDesktopServices>
#include <QDrag>
#include <QFileDialog>
#include <QHeaderView>
#include "draft_input.hpp"
#include <QLabel>
#include <QMessageBox>
#include <QPointer>
#include <QToolButton>
#include <QLineEdit>
#include <QPushButton>
#include <QTreeWidget>
#include <QUrl>
#include <QVBoxLayout>

namespace project_assets {
namespace {
class AssetTree final : public QTreeWidget {
public:
    std::function<audio_studio::ClipDrag *(int)> dragClip;
    void startDrag(Qt::DropActions) override {
        const auto items=selectedItems();
        if(!dragClip || items.size()!=1)return;
        auto *data=dragClip(items.first()->data(0,Qt::UserRole).toInt());
        if(!data)return;
        QDrag drag(this);
        drag.setMimeData(data);
        // Include floating docks, scoped to this Studio window.
        QWidget *root=this;
        while(root->parentWidget())root=root->parentWidget();
        QList<QPointer<QWidget>> receivers;
        for(auto *widget:root->findChildren<QWidget*>()) {
            if(!widget->acceptDrops() || !widget->isVisible())continue;
            if(auto *target=dynamic_cast<audio_studio::ClipTarget*>(widget)) {
                target->previewClip(&data->clip);
                receivers.append(widget);
            }
        }
        drag.exec(Qt::CopyAction);
        for(auto widget:receivers)if(auto *target=dynamic_cast<audio_studio::ClipTarget*>(widget.data()))
            target->previewClip(nullptr);
    }
};
class Browser final : public ToolForm {
    QString manifest;
    QDir root;
    std::function<void(const Entry &,const QJsonValue &)> use;
    QList<Entry> entries;
    QLineEdit *search=new QLineEdit;
    AssetCommand command;
    QComboBox *filter=new QComboBox;
    AssetTree *tree=new AssetTree;
    QLabel *summary=new QLabel,*detail=new QLabel;
    QPushButton *remove=new QPushButton("Remove…");
    QPushButton *load=new QPushButton("Open"),*rename=new QPushButton("Rename file…");
    const Entry *selected() const {
        auto *item=tree->currentItem();
        return item ? &entries.at(item->data(0,Qt::UserRole).toInt()) : nullptr;
    }
    void describe() {
        auto *item=selected();
        const bool source=item && (item->kind=="source" || item->kind=="prefab") && !item->path.startsWith("assets/audio/sources/");
        remove->setEnabled(item && item->issue.isEmpty() && (source || (!item->id.isEmpty() && item->uses.isEmpty() && item->parents.isEmpty())));
        remove->setToolTip(remove->isEnabled()?"Move the selected source or unused asset to project recovery.":"Choose a source or an unused asset. Replace references before removal.");
        rename->setEnabled(item && item->issue.isEmpty() && !item->id.isEmpty());
        load->setEnabled(item && item->issue.isEmpty());
        if (!item) {detail->setText("Select a file to see its saved dependencies.");return;}
        const bool midi=studio_tracker::isSequence(item->path);
        const bool audio=item->kind=="music" || item->kind=="sound";
        const bool model=item->kind=="model" || item->kind=="sprite";
        load->setText(midi ? (studio_tracker::isModule(item->path)?"Open tracker…":"Open MIDI…") : audio ? "Audio Studio" : model ? "Asset Library" : (item->kind=="group" || item->kind=="behavior") ? "Node Library" : "Show folder");
        QString text=item->path;
        if (!item->id.isEmpty()) {
            text+="\nID  "+item->id.left(12);
            text+=item->uses.isEmpty() ? "   ·   Unused in saved scenes" : "\nUsed in  "+item->uses.join(", ");
        } else text+="\nSource file · Kept in the project archive";
        if(!item->parents.isEmpty())text+="\nReferenced by  "+item->parents.join(", ");
        if(!item->issue.isEmpty())text+="\n"+item->issue;
        if (item->duplicate) text+="\nDuplicate content";
        detail->setText(text);
        detail->setToolTip(item->id);
    }
    void populate(QString preferred={}) {
        tree->clear();
        int duplicates=0,unused=0;
        for (int i=0;i<entries.size();++i) {
            const auto &entry=entries[i];
            const bool orphan=!entry.id.isEmpty() && entry.issue.isEmpty() && entry.uses.isEmpty() && entry.parents.isEmpty();
            duplicates+=entry.duplicate;
            unused+=orphan;
            if ((filter->currentIndex()==1 && !orphan) || (filter->currentIndex()==2 && !entry.duplicate) || (filter->currentIndex()==3 && entry.issue.isEmpty())) continue;
            const auto text=entry.path+" "+entry.kind+" "+entry.name+" "+entry.id+" "+entry.uses.join(" ")+" "+entry.parents.join(" ");
            if (!text.contains(search->text().trimmed(),Qt::CaseInsensitive)) continue;
            auto label=entry.kind;
            if (label=="sound") label="Sound FX";
            if (label=="ui") label="UI";
            label[0]=label[0].toUpper();
            auto *row=new QTreeWidgetItem(tree,{entry.name,label,entry.id.isEmpty() ? "–" : QString::number(entry.uses.size())});
            row->setData(0,Qt::UserRole,i);
            if(entry.id.isEmpty() || (entry.kind!="music" && entry.kind!="sound")) {
                row->setFlags(row->flags() & ~Qt::ItemIsDragEnabled);
                row->setToolTip(0,entry.path);
            } else row->setToolTip(0,entry.path+"\nDrag to Scene rules to add a copy of the clip.");
            row->setTextAlignment(2,Qt::AlignCenter);
            if (entry.path==preferred) tree->setCurrentItem(row);
        }
        summary->setText(QString("%1 of %2 files   ·   %3 unused   ·   %4 duplicates")
                         .arg(tree->topLevelItemCount()).arg(entries.size()).arg(unused).arg(duplicates));
        if (!tree->currentItem()) tree->setCurrentItem(tree->topLevelItem(0));
        describe();
    }
    void refresh(QString preferred={}) {
        Store store(root);
        const auto error=store.inspect(projectScenes(manifest),entries);
        if (!error.isEmpty()) entries.clear();
        populate(preferred);
        if (!error.isEmpty()) detail->setText(error);
    }
    QString execute(QJsonObject request,bool review=true) {
        QJsonObject result;
        if(review) {
            request["preview"]=true;
            auto issue=command(request,result);
            if(!issue.isEmpty()){detail->setText(issue);return issue;}
            auto files=result["files"].toVariant().toStringList();
            QString text=request["operation"]=="removeSource" ?
                "Move "+request["source"].toString()+" to .studio/recovery? Check external projects before continuing." :
                request["operation"]=="delete" ? "Move the unused file to .studio/recovery?" :
                request["operation"]=="restore" ? "Restore the original asset from this file?" :
                QString("Replace references in %1 saved files? Affected scenes reload and their Undo history resets. Originals go to .studio/recovery.").arg(files.size());
            if(request["operation"]=="renameModel")
                text=QString("Rename to “%1” in %2 saved files? Affected scenes reload and their Undo history resets. Originals go to .studio/recovery.").arg(request["name"].toString()).arg(files.size());
            if(result.contains("digest"))request["digest"]=result["digest"];
            if(request["operation"]=="cleanup") {
                if(files.isEmpty()) {detail->setText("No unused assets eligible for recovery.");return {};}
                text=QString("Move %1 unused assets and dependencies (%2 bytes) to .studio/recovery? Review the file list under Details. Loose sources and reusable presets stay in the project.")
                    .arg(files.size()).arg(result["bytes"].toInteger());
            }
            QMessageBox box(QMessageBox::Question,"Project Assets",text,QMessageBox::Ok|QMessageBox::Cancel,this);
            box.setDefaultButton(QMessageBox::Cancel);
            box.setDetailedText(files.join('\n'));
            if(box.exec()!=QMessageBox::Ok)return {};
        }
        request["preview"]=false;
        request["confirm"]=true;
        QPointer<Browser> self(this);
        setProperty("reloadingScene",true);
        auto issue=command(request,result);
        if(!self)return issue;
        setProperty("reloadingScene",false);
        if(!issue.isEmpty()){detail->setText(issue);return issue;}
        search->clear();
        filter->setCurrentIndex(0);
        refresh(result["path"].toString());
        if(result.contains("backup"))detail->setText("Original files saved in "+result["backup"].toString());
        return {};
    }
    void manageSelected(QString op) {
        if(!selected())return;
        auto entry=*selected();
        QJsonObject request{{"id",entry.id},{"operation",op}};
        if(op=="removeSource")request["source"]=entry.path;
        if(op=="restore") {
            auto path=QFileDialog::getOpenFileName(this,"Restore asset",{},"Studio asset (*.picoasset)");
            if(path.isEmpty())return;
            request["path"]=path;
        }
        if(op=="replace") {
            QStringList options,ids;
            for(const auto &candidate:entries) {
                if(candidate.id==entry.id || candidate.id.isEmpty() || !candidate.issue.isEmpty() ||
                   (entry.kind!="missing" && entry.kind!=candidate.kind))continue;
                options<<candidate.name+" · "+candidate.kind+" · "+candidate.path;
                ids<<candidate.id;
            }
            if(options.isEmpty()){detail->setText("Import another compatible .picoasset with Add source… first.");return;}
            draft_input::choice(this,"Replace References",entry.name+" →",options,0,
                [this,request,ids,id=entry.id](QString,int row) mutable ->QString{
                    if(!selected() || selected()->id!=id)return "Reselect the original asset.";
                    request["replacement"]=ids[row];
                    execute(request);
                    return {};
                });
            return;
        }
        execute(request);
    }
    void actionsForSelection(std::function<void(QString,std::function<void()>)> add) {
        auto *e=selected();
        if(!e)return;
        if(e->id.isEmpty()) {
            if((e->kind=="source" || e->kind=="prefab") && !e->path.startsWith("assets/audio/sources/"))
                add("Move Source to Recovery…",[this]{manageSelected("removeSource");});
            return;
        }
        if(e->namedModel && e->issue.isEmpty())add("Rename in Project…",[this,entry=*e]{
            draft_input::text(this,"Rename in Project","Name in all saved levels",entry.name,
                [this,entry](QString name)->QString{
                    if(!selected() || selected()->id!=entry.id || selected()->path!=entry.path)
                        return "Reselect the original asset or cancel.";
                    name=name.trimmed();
                    if(name==entry.name)return {};
                    return execute({{"operation","renameModel"},{"id",entry.id},{"name",name}});
                });
        });
        if(!e->issue.isEmpty())add("Restore Original…",[this]{manageSelected("restore");});
        if(!e->uses.isEmpty() || !e->parents.isEmpty())add("Replace References…",[this]{manageSelected("replace");});
        else if(e->issue.isEmpty())add("Delete Unused…",[this]{manageSelected("delete");});
    }
    void addSource() {
        const auto path=QFileDialog::getOpenFileName(this,"Add source file",{},
            "Source files (*.png *.gif *.apng *.picosprite *.jpg *.jpeg *.bmp *.svg *.ttf *.otf *.wav *.ogg *.mid *.midi *.xm *.mod *.s3m *.it *.mptm *.mtm *.669 *.stm *.far *.okt *.med *.mp3 *.blend *.obj *.gltf *.glb *.picoprefab *.picoasset)");
        if (path.isEmpty()) return;
        execute({{"operation","import"},{"path",path}},false);
    }
    void renameFile() {
        auto *item=selected();
        if (!item || item->id.isEmpty()) return;
        const auto id=item->id;
        const QFileInfo original(root.filePath(item->path));
        draft_input::text(this,"Rename file","File name without extension",original.completeBaseName(),
            [this,id,original](QString name)->QString{
                if(!selected() || selected()->id!=id || root.filePath(selected()->path)!=original.filePath())
                    return "File or selection changed. Reopen Rename file.";
                if(name!=original.completeBaseName())execute({{"operation","rename"},{"id",id},{"name",name}},false);
                return {};
            });
    }
    void openEntry() {
        const auto *selectedEntry=selected();
        if (!selectedEntry || !selectedEntry->issue.isEmpty()) return;
        const auto item=*selectedEntry;
        if(studio_tracker::isSequence(item.path)) {
            use(item,"music");
            return;
        }
        if (!QStringList{"music","sound","model","sprite","group","behavior"}.contains(item.kind)) {
            QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(root.filePath(item.path)).absolutePath()));
            return;
        }
        QJsonValue data;
        auto error=Store(root).read(item.id,data);
        if (!error.isEmpty()) {detail->setText(error);return;}
        if (item.kind=="sprite" && !data.isObject()) {
            detail->setText(item.path+"\nTile artwork · Edit in Game and sprites…");return;
        }
        use(item,data);
    }
public:
    void focusPath(const QString &path){populate(path);}
    Browser(QWidget *host,QString path,decltype(use) callback,AssetCommand run)
        : ToolForm(host),manifest(path),root(QFileInfo(path).absoluteDir()),use(std::move(callback)),command(std::move(run)) {
        setWindowTitle("Project Assets");
        auto *body=new QVBoxLayout(this);
        auto *bar=new QHBoxLayout;
        search->setObjectName("ProjectAssetSearch");
        search->setPlaceholderText("Find asset, scene or ID…");
        search->setClearButtonEnabled(true);
        filter->setObjectName("ProjectAssetFilter");
        filter->addItems({"All files","Unused","Duplicates","Missing or damaged"});
        auto *reload=new QPushButton("Refresh");
        auto *source=new QPushButton("Add source…");
        source->setToolTip("Keep a source file in the editable project. The device build uses Studio assets.");
        bar->addWidget(search,1);bar->addWidget(filter);bar->addWidget(source);bar->addWidget(remove);bar->addWidget(reload);
        remove->setObjectName("RemoveProjectAsset");
        connect(remove,&QPushButton::clicked,this,[this]{
            if(selected())manageSelected(selected()->id.isEmpty()?"removeSource":"delete");
        });
        auto *del=new QShortcut(QKeySequence::Delete,tree);
        del->setContext(Qt::WidgetShortcut);
        connect(del,&QShortcut::activated,remove,&QPushButton::click);
        connect(source,&QPushButton::clicked,this,[this]{addSource();});
        body->addLayout(bar);
        auto *cleanup=new QPushButton("Review Unused Assets…");
        connect(cleanup,&QPushButton::clicked,this,[this]{execute({{"operation","cleanup"}});});
        auto *review=new QHBoxLayout;
        review->addWidget(summary,1);
        review->addWidget(cleanup);
        body->addLayout(review);
        tree->setObjectName("ProjectAssetList");
        tree->setRootIsDecorated(false);
        tree->setHeaderLabels({"Asset","Type","Uses"});
        tree->header()->setStretchLastSection(false);
        tree->header()->setSectionResizeMode(0,QHeaderView::Stretch);
        for (int i:{1,2}) tree->header()->setSectionResizeMode(i,QHeaderView::ResizeToContents);
        tree->setMinimumSize(310,135);
        body->addWidget(tree,1);
        detail->setTextFormat(Qt::PlainText);
        detail->setWordWrap(true);
        detail->setTextInteractionFlags(Qt::TextSelectableByMouse);
        detail->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
        detail->setObjectName("ProjectAssetDetails");
        body->addWidget(detail);
        auto *buttons=new QHBoxLayout;
        auto *folder=new QPushButton("Project folder");
        auto *manage=new QToolButton;
        auto *menu=new QMenu(manage);
        manage->setMenu(menu);manage->setText("Manage");
        manage->setToolTip("Rename a model in the project, replace saved references, restore missing files or remove unused assets.");
        manage->setPopupMode(QToolButton::InstantPopup);
        connect(menu,&QMenu::aboutToShow,this,[this,menu]{
            menu->clear();
            actionsForSelection([this,menu](QString label,std::function<void()> run){menu->addAction(label,this,run);});
            if(menu->isEmpty())menu->addAction("Select a Studio asset")->setEnabled(false);
        });
        buttons->addWidget(manage);
        buttons->addWidget(load);buttons->addWidget(rename);buttons->addWidget(folder);
        body->addLayout(buttons);
        connect(search,&QLineEdit::textChanged,this,[this]{populate();});
        connect(filter,&QComboBox::currentIndexChanged,this,[this]{populate();});
        connect(tree,&QTreeWidget::currentItemChanged,this,[this]{describe();});
        tree->setDragEnabled(true);
        tree->setDefaultDropAction(Qt::CopyAction);
        tree->dragClip=[this](int i)->audio_studio::ClipDrag*{
            if(i<0 || i>=entries.size()) return nullptr;
            const auto &entry=entries[i];
            QJsonValue data;
            if(entry.id.isEmpty() || (entry.kind!="music" && entry.kind!="sound") ||
               !Store(root).read(entry.id,data).isEmpty() || !data.isString()) return nullptr;
            return new audio_studio::ClipDrag({data.toString(),entry.kind=="sound"});
        };
        itemShortcuts(tree,[this](auto add,auto*){
            if(selected() && studio_tracker::isSequence(selected()->path)) {
                const QString prefix=studio_tracker::isModule(selected()->path)?"Open tracker":"Open MIDI";
                add(prefix+" as Music",[this]{openEntry();});
                add(prefix+" as Sound FX",[this,entry=*selected()]{use(entry,"sound");});
            } else if(load->isEnabled()) add(load->text(),[this]{openEntry();});
            if(load->isEnabled() && selected()->kind=="model")
                add("Create 2D animation…",[this,id=selected()->id]{sprites::openProjectModel(this,root,id);});
            if(load->isEnabled() && selected()->kind=="source" && QStringList{"png","gif","apng","picosprite"}.contains(QFileInfo(selected()->path).suffix().toLower()))
                add("Open in Sprite Animator…",[this,path=root.filePath(selected()->path)]{sprites::openSheet(this,path);});
            if(rename->isEnabled()) add(rename->text(),[this]{renameFile();});
            if(selected() && (selected()->kind=="music" || selected()->kind=="sound"))
                add("Shared clips and uses…",[this,entry=*selected()] {
                    QJsonObject result;
                    QPointer<Browser> owner(this);
                    auto open=command;
                    auto issue=open({{"operation","sharedClips"},{"id",entry.id},{"kind",entry.kind}},result);
                    if(!owner)return;
                    if(!issue.isEmpty())QMessageBox::warning(this,"Shared clips",issue);
                    else refresh();
                });
            actionsForSelection(add);
        });
        connect(tree,&QTreeWidget::itemActivated,this,[this]{openEntry();});
        connect(load,&QPushButton::clicked,this,[this]{openEntry();});
        connect(rename,&QPushButton::clicked,this,[this]{renameFile();});
        connect(folder,&QPushButton::clicked,this,[this]{QDesktopServices::openUrl(QUrl::fromLocalFile(root.absolutePath()));});
        connect(reload,&QPushButton::clicked,this,[this]{refresh();});
        refresh();
    }
};
}

void browse(QWidget *parent,const QString &manifest,std::function<void(const Entry &,const QJsonValue &)> use,AssetCommand command,QString preferred) {
    auto *browser=new Browser(parent,manifest,std::move(use),std::move(command));
    if(!preferred.isEmpty())browser->focusPath(preferred);
    browser->present();
}
}
