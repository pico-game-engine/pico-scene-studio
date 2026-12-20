#include "project_assets.hpp"
#include "studio_tools.hpp"
#include "tool_form.hpp"
#include <QComboBox>
#include <QDesktopServices>
#include <QFileDialog>
#include <QHeaderView>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QTreeWidget>
#include <QUrl>
#include <QVBoxLayout>

namespace project_assets {
namespace {
class Browser final : public ToolForm {
    QString manifest;
    QDir root;
    std::function<void(const Entry &,const QJsonValue &)> use;
    QList<Entry> entries;
    QLineEdit *search=new QLineEdit;
    QComboBox *filter=new QComboBox;
    QTreeWidget *tree=new QTreeWidget;
    QLabel *summary=new QLabel,*detail=new QLabel;
    QPushButton *load=new QPushButton("Open"),*rename=new QPushButton("Rename file…");
    const Entry *selected() const {
        auto *item=tree->currentItem();
        return item ? &entries.at(item->data(0,Qt::UserRole).toInt()) : nullptr;
    }
    void describe() {
        auto *item=selected();
        rename->setEnabled(item && !item->id.isEmpty());
        load->setEnabled(item);
        if (!item) {detail->setText("Select a file to see its saved dependencies.");return;}
        const bool audio=item->kind=="music" || item->kind=="sound";
        const bool model=item->kind=="model" || item->kind=="sprite";
        load->setText(audio ? "Audio Studio" : model ? "Asset Library" : (item->kind=="group" || item->kind=="behavior") ? "Node Library" : "Show folder");
        QString text=item->path;
        if (!item->id.isEmpty()) {
            text+="\nID  "+item->id.left(12);
            text+=item->uses.isEmpty() ? "   ·   Unused in saved scenes" : "\nUsed in  "+item->uses.join(", ");
        } else text+="\nSource file · Kept in the project archive";
        if (item->duplicate) text+="\nDuplicate content";
        detail->setText(text);
        detail->setToolTip(item->id);
    }
    void populate(QString preferred={}) {
        tree->clear();
        int duplicates=0,unused=0;
        for (int i=0;i<entries.size();++i) {
            const auto &entry=entries[i];
            const bool orphan=!entry.id.isEmpty() && entry.uses.isEmpty();
            duplicates+=entry.duplicate;
            unused+=orphan;
            if ((filter->currentIndex()==1 && !orphan) || (filter->currentIndex()==2 && !entry.duplicate)) continue;
            const auto text=entry.path+" "+entry.kind+" "+entry.name+" "+entry.id+" "+entry.uses.join(" ");
            if (!text.contains(search->text().trimmed(),Qt::CaseInsensitive)) continue;
            auto label=entry.kind;
            if (label=="sound") label="Sound FX";
            if (label=="ui") label="UI";
            label[0]=label[0].toUpper();
            auto *row=new QTreeWidgetItem(tree,{entry.name,label,entry.id.isEmpty() ? "–" : QString::number(entry.uses.size())});
            row->setData(0,Qt::UserRole,i);
            row->setToolTip(0,entry.path);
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
    void addSource() {
        const auto path=QFileDialog::getOpenFileName(this,"Add source file",{},
            "Source files (*.png *.jpg *.jpeg *.bmp *.svg *.ttf *.otf *.wav *.ogg *.mid *.midi *.mp3 *.blend *.obj *.gltf *.glb *.picoprefab)");
        if (path.isEmpty()) return;
        const QFileInfo file(path);
        const auto suffix=file.suffix().toLower();
        QString folder;
        if (QStringList{"ttf","otf"}.contains(suffix)) folder="assets/fonts";
        else if (QStringList{"ogg","mp3","mid","midi"}.contains(suffix)) folder="assets/audio/music";
        else if (suffix=="wav") folder="assets/audio/sfx";
        else if (suffix=="picoprefab") folder="prefabs";
        else if (QStringList{"blend","obj","gltf","glb"}.contains(suffix)) folder="assets/models";
        else if (QStringList{"png","jpg","jpeg","bmp","svg"}.contains(suffix)) folder="assets/textures";
        else {detail->setText("Unsupported source file.");return;}
        const auto dir=directory(manifest,folder);
        if (dir.isEmpty() || file.fileName().startsWith('.') || !QFile::copy(path,QDir(dir).filePath(file.fileName()))) {
            detail->setText("Could not copy the source. Check the folder and choose a unique file name.");return;
        }
        search->clear();
        filter->setCurrentIndex(0);
        refresh(folder+"/"+file.fileName());
    }
    void renameFile() {
        auto *item=selected();
        if (!item || item->id.isEmpty()) return;
        const QFileInfo original(root.filePath(item->path));
        bool ok=false;
        const auto name=QInputDialog::getText(this,"Rename file","File name without extension",QLineEdit::Normal,
                                              original.completeBaseName(),&ok).trimmed();
        if (!ok || name==original.completeBaseName()) return;
        if (name.isEmpty() || name.startsWith('.') || name.contains('/') || name.contains('\\') || name.contains(':')) {
            detail->setText("Enter a file name without a path.");return;
        }
        const auto target=original.dir().filePath(name+".picoasset");
        if (!QFile::rename(original.filePath(),target)) {detail->setText("Cannot rename this file. Check the name and folder permissions.");return;}
        refresh(root.relativeFilePath(target));
    }
    void openEntry() {
        const auto *selectedEntry=selected();
        if (!selectedEntry) return;
        const auto item=*selectedEntry;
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
    Browser(QWidget *host,QString path,decltype(use) callback)
        : ToolForm(host),manifest(path),root(QFileInfo(path).absoluteDir()),use(std::move(callback)) {
        setWindowTitle("Project Assets");
        auto *body=new QVBoxLayout(this);
        auto *bar=new QHBoxLayout;
        search->setObjectName("ProjectAssetSearch");
        search->setPlaceholderText("Find asset, scene or ID…");
        search->setClearButtonEnabled(true);
        filter->setObjectName("ProjectAssetFilter");
        filter->addItems({"All files","Unused","Duplicates"});
        auto *reload=new QPushButton("Refresh");
        auto *source=new QPushButton("Add source…");
        source->setToolTip("Keep a source file in the editable project. The device build uses Studio assets.");
        bar->addWidget(search,1);bar->addWidget(filter);bar->addWidget(source);bar->addWidget(reload);
        connect(source,&QPushButton::clicked,this,[this]{addSource();});
        body->addLayout(bar);
        body->addWidget(summary);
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
        buttons->addWidget(load);buttons->addWidget(rename);buttons->addWidget(folder);
        body->addLayout(buttons);
        connect(search,&QLineEdit::textChanged,this,[this]{populate();});
        connect(filter,&QComboBox::currentIndexChanged,this,[this]{populate();});
        connect(tree,&QTreeWidget::currentItemChanged,this,[this]{describe();});
        connect(tree,&QTreeWidget::itemActivated,this,[this]{openEntry();});
        connect(load,&QPushButton::clicked,this,[this]{openEntry();});
        connect(rename,&QPushButton::clicked,this,[this]{renameFile();});
        connect(folder,&QPushButton::clicked,this,[this]{QDesktopServices::openUrl(QUrl::fromLocalFile(root.absolutePath()));});
        connect(reload,&QPushButton::clicked,this,[this]{refresh();});
        refresh();
    }
};
}

void browse(QWidget *parent,const QString &manifest,std::function<void(const Entry &,const QJsonValue &)> use) {
    auto *browser=new Browser(parent,manifest,std::move(use));
    browser->present();
}
}
