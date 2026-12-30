#include "asset_names.hpp"
#pragma once
#include "studio_icons.hpp"
#include "editor_view.hpp"
#include "asset_categories.hpp"
#include "asset_icons.hpp"
#include "command_strip.hpp"
#include "draft_input.hpp"
#include <QMessageBox>
#include "selection_view.hpp"
#include <QListWidget>
#include <QPointer>
#include <QMimeData>
#include <QComboBox>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QVBoxLayout>
#include <QLabel>
#include <QToolButton>
#include <QPushButton>
#include <QSettings>
#include <algorithm>
#include <functional>

// The library shares the layout renderer, so UVs, face colors and proportions
// match the scene. The preview camera is fitted in its own coordinate system.
class AssetList final : public QListWidget {
  public:
    enum Filter { All, Favorites, Models, Textured, Billboards, BuiltIn, Custom, Terrains };

    AssetList() {
        setIconSize({48, 48});
        setMinimumHeight(66);
        setUniformItemSizes(true);
        setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
        setDragDropMode(QAbstractItemView::DragOnly);
        setDefaultDropAction(Qt::CopyAction);
        setObjectName("assetList");
        setAccessibleName("Library assets");
    }
    void readPreferences() {
        categories.reload();
        const auto saved = QSettings("PicoGameEngine", "SceneStudio").value("library/favorites").toStringList();
        favorites = QSet<QString>(saved.begin(), saved.end());
    }

    QString currentKey() const { return currentItem() ? currentItem()->data(Qt::UserRole).toString() : QString(); }
    bool isFavorite(const QString &key) const {return favorites.contains(key);}
    bool favorite() const { return isFavorite(currentKey()); }
    void toggleFavorite() {
        if (currentItem()) setFavorite(currentKey(),!favorite());
    }
    void setFavorite(const QString &key,bool on) {
        if(on) favorites.insert(key);
        else favorites.remove(key);
        QSettings("PicoGameEngine", "SceneStudio").setValue("library/favorites", QStringList(favorites.values()));
    }

    bool showTerrain=true;
    AssetCategories categories;
    QSet<QString> removed;
    void reload(const Library &library) {
        readPreferences();
        clear();
        QSettings settings("PicoGameEngine", "SceneStudio");
        settings.beginGroup("library/removed");
        const auto keys = settings.childKeys();
        removed = QSet<QString>(keys.begin(), keys.end());
        settings.endGroup();
        asset_names::load(settings);
        const auto titles=asset_names::choices(library,removed);
        for (auto it = library.cbegin(); it != library.cend(); ++it) {
            if (it.key()=="terrain" || (!showTerrain && it->terrain) || removed.contains(it.key())) continue;
            auto name = asset_names::label(it.key(),*it);
            addItem(new Entry(it.key(), it.value(), name,titles.value(it.key())));
        }
        sortItems();
    }
    Library available(const Library &library) const {
        Library result = library;
        for (const auto &key : removed) result.remove(key);
        return result;
    }
    QString currentName() const {
        return currentItem() ? static_cast<Entry *>(currentItem())->name() : QString();
    }

    int filter(int type, const std::optional<QString> &category, const QString &query, const QString &key, bool preferExact = false) {
        const auto terms = query.simplified().split(' ', Qt::SkipEmptyParts);
        int matches = 0;
        Entry *selected = nullptr, *exact = nullptr;
        for (int i = 0; i < count(); ++i) {
            auto *entry = static_cast<Entry *>(item(i));
            const QString id = entry->data(Qt::UserRole).toString();
            const auto group = categories.get(id);
            const bool show = (!category || group == *category) &&
                              (type == Favorites ? favorites.contains(id) : entry->matches(type)) &&
                              std::all_of(terms.begin(), terms.end(), [&](const QString &term) {
                                  return entry->search.contains(term, Qt::CaseInsensitive) ||
                                         group.contains(term, Qt::CaseInsensitive);
                              });
            entry->setHidden(!show);
            if (show) {
                ++matches;
                if (!selected || id == key) selected = entry;
                if (preferExact && (!exact || id == key) &&
                    entry->name().compare(query.trimmed(), Qt::CaseInsensitive) == 0)
                    exact = entry;
            }
        }
        if (exact) selected = exact;
        setCurrentItem(selected, QItemSelectionModel::ClearAndSelect);
        if (selected) scrollToItem(selected);
        return matches;
    }

  private:
    void resizeEvent(QResizeEvent *event) override {
        QListWidget::resizeEvent(event);
        // The command rows can expand after the first show or a dock resize.
        if (currentItem() && viewport()->rect().intersects(visualItemRect(currentItem())))
            scrollToItem(currentItem());
    }
    QSet<QString> favorites;

  public:
    std::function<void(QString)> previewDrag;

  protected:
    void startDrag(Qt::DropActions actions) override {
        const auto items=selectedItems();
        if(items.isEmpty())return;
        QPointer<AssetList> source(this);
        if(previewDrag)previewDrag(items.first()->data(Qt::UserRole).toString());
        QListWidget::startDrag(actions);
        // Qt returns here on drop, Escape and release outside the editor.
        if(source && previewDrag)previewDrag({});
    }

    QMimeData *mimeData(const QList<QListWidgetItem *> &items) const override {
        auto *data = new QMimeData;
        if (!items.isEmpty()) {
            data->setData(sceneAssetMime, items.first()->data(Qt::UserRole).toString().toUtf8());
            data->setImageData(items.first()->icon().pixmap(64,64).toImage());
        }
        return data;
    }

  public:
    static QImage render(const Asset &asset) {
        if (!asset.billboard.isEmpty()) {
            const auto frames = asset.frames();
            QImage thumb(frames.side, frames.side, QImage::Format_ARGB32);
            const auto *mask = frames.payload + frames.side * frames.side;
            for (unsigned i = 0; i < frames.side * frames.side; ++i) {
                const auto c = frames.payload[i];
                thumb.setPixel(i % frames.side, i / frames.side,
                               qRgba((c >> 5) * 255 / 7, ((c >> 2) & 7) * 255 / 7, (c & 3) * 85,
                                     (mask[i / 8] & (128 >> (i % 8))) ? 255 : 0));
            }
            return thumb.scaled(96, 96, Qt::KeepAspectRatio, Qt::FastTransformation);
        }
        if (asset.faces.isEmpty()) return {};
        const auto rotation = QQuaternion::fromEulerAngles(-24, 34, 0);
        const auto inverse = rotation.conjugated();
        QVector3D low, high;
        bool first = true;
        for (const auto &face : asset.faces) {
            for (int i = 0; i < 9; i += 3) {
                auto p = inverse.rotatedVector({face.v[i], face.v[i + 1], face.v[i + 2]});
                if (first) low = high = p;
                first = false;
                for (int j = 0; j < 3; ++j) {
                    low[j] = qMin(low[j], p[j]);
                    high[j] = qMax(high[j], p[j]);
                }
            }
        }
        auto center = (low + high) * .5f;
        const float span = qMax(.0001f, 1.12f * qMax(high.x() - low.x(), high.y() - low.y()));
        center.setZ(high.z() + span);
        EditorView view;
        view.beginLayout({rotation.rotatedVector(center),
                          rotation.rotatedVector({1, 0, 0}),
                          rotation.rotatedVector({0, 1, 0}),
                          rotation.rotatedVector({0, 0, -1}),
                          {96, 96},
                          span,
                          true,
                          span * .001f},
                         ViewportShading::Textured);
        view.layoutMesh(0, Object{}, asset, false);
        return view.image();
    }
  private:

    class Entry final : public QListWidgetItem {
      public:
        Entry(const QString &key, const Asset &asset, const QString &name,const QString &title)
            : asset(asset), displayName(name), bundled(bundledAsset(key)) {
            const bool board = !asset.billboard.isEmpty();
            QString type = asset.terrain ? "Terrain" : board ? "Billboard" : asset.texture.isEmpty() ? "Model" : "Textured model";
            QString source = bundled ? "Built-in" : "Custom";
            QString detail =
                board ? QString("%1 px · %2 views · %3 poses")
                            .arg(asset.resolution)
                            .arg(asset.directions)
                            .arg(asset.poses)
                      : QString("%1 triangles · %2")
                            .arg(asset.faces.size())
                            .arg(asset.texture.isEmpty() ? "Face colors"
                                                         : QString("%1×%2 RGB565").arg(asset.textureWidth()).arg(asset.textureHeight()));
            search = key + " " + displayName + " " + asset.name + " " + type + " " + source + " " + detail;
            setData(Qt::UserRole, key);
            setText(title + "\n" +
                    (board ? type + " · " + QString::number(asset.resolution) + " px"
                           : QString("%1 · %2 triangles")
                                 .arg(asset.terrain ? "Terrain" : asset.texture.isEmpty() ? "Model" : "Textured")
                                 .arg(asset.faces.size())));
            QString tip = displayName + "\n" + source + " · " + type + "\n" + detail;
            if (displayName != asset.name) tip += "\nOriginal name · " + asset.name;
            if (board) tip += QString("\n%1 fps · %2 units high").arg(asset.fps).arg(asset.worldHeight);
            // The shared hover renderer escapes names and formats line breaks.
            setToolTip(tip);
        }
        const QString &name() const { return displayName; }
        QString search;
        bool matches(int category) const {
            switch (category) {
            case Models:
                return !asset.terrain && asset.billboard.isEmpty();
            case Terrains:
                return bool(asset.terrain);
            case Textured:
                return !asset.texture.isEmpty();
            case Billboards:
                return !asset.billboard.isEmpty();
            case BuiltIn:
                return bundled;
            case Custom:
                return !bundled;
            default:
                return true;
            }
        }
        QVariant data(int role) const override {
            if (role != Qt::DecorationRole) return QListWidgetItem::data(role);
            if (preview.isNull()) preview = QIcon(QPixmap::fromImage(render(asset)));
            return preview;
        }

      private:
        Asset asset; // Qt containers share the underlying mesh and pixel buffers.
        QString displayName;
        bool bundled;
        mutable QIcon preview;
    };
};

// Leave space for the result list and placement button when labels no longer fit.
class LibraryCommands final : public QWidget {
    QBoxLayout *rows;
    QHBoxLayout *authoring, *external;
  public:
    LibraryCommands(QPushButton *create, QPushButton *edit, QPushButton *blender, QPushButton *importAssets) {
        rows = new QBoxLayout(QBoxLayout::LeftToRight, this);
        rows->setContentsMargins(0, 0, 0, 0);
        rows->setSpacing(4);
        authoring = new QHBoxLayout;
        external = new QHBoxLayout;
        rows->addLayout(authoring, 1);
        rows->addLayout(external, 1);
        authoring->addWidget(create, 1);
        authoring->addWidget(edit, 1);
        external->addWidget(blender, 1);
        external->addWidget(importAssets, 1);
    }
    void resizeEvent(QResizeEvent *) override {
        int full = 0;
        for (auto *row : {authoring, external})
            for (int i = 0; i < row->count(); ++i)
                full = qMax(full, row->itemAt(i)->sizeHint().width() * 2 + row->spacing());
        rows->setDirection(width() < full ? QBoxLayout::LeftToRight : QBoxLayout::TopToBottom);
    }
};

class AssetCatalog final : public QWidget {
  public:
    AssetList *assets;
    using MenuItems = std::function<void(QMenu &, const QString &)>;
    void enableMenu(Library &target, MenuItems primary, MenuItems background = {});
    explicit AssetCatalog(bool showTerrain=true, const QStringList &warnings={}) {
        auto *catalog = new QVBoxLayout(this);
        catalog->setContentsMargins(0, 0, 0, 0);
        catalog->setSpacing(4);
        if (!warnings.isEmpty()) {
            auto *issues = new QPlainTextEdit;
            issues->setObjectName("LibraryWarnings");
            issues->setAccessibleName("Library warnings");
            issues->setReadOnly(true);
            issues->setTabChangesFocus(true);
            issues->setPlainText("Skipped at startup\n" + warnings.join('\n'));
            issues->setFixedHeight(3 * issues->fontMetrics().lineSpacing() + 14);
            catalog->addWidget(issues);
        }
        assetFilter = new QLineEdit;
        assetFilter->setPlaceholderText("Search assets");
        assetFilter->setAccessibleName("Search assets");
        assetFilter->setClearButtonEnabled(true);
        assetFilter->setText(QSettings("PicoGameEngine","SceneStudio").value("library/lastSearch").toString());
        connect(assetFilter,&QLineEdit::textEdited,this,[](const QString &text) {
            QSettings("PicoGameEngine","SceneStudio").setValue("library/lastSearch",text);
        });
        auto *search = new QHBoxLayout;
        search->addWidget(assetFilter, 1);
        assetCount = new QLabel;
        assetCount->setAccessibleName("Matching assets");
        search->addWidget(assetCount);
        catalog->addLayout(search);
        auto *filters = new QHBoxLayout;
        assetType = new QComboBox;
        assetType->setAccessibleName("Asset type");
        assetType->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        assetType->setMinimumContentsLength(6);
        assetType->addItems(
            {"All assets", "Favorites", "Models", "Textured models", "Billboards", "Built-in", "Custom"});
        if (showTerrain) assetType->addItem("Terrain");
        assetType->setToolTip("Custom includes imported assets and saved models, billboards and terrain.");
        filters->addWidget(assetType, 1);
        favorite = new QToolButton;
        favorite->setCheckable(true);
        favorite->setText("★");
        favorite->setIcon(studio_icons::glyph(studio_icons::Mark::Star));
        favorite->setAccessibleName("Favorite");
        filters->addWidget(favorite);
        catalog->addLayout(filters);
        auto *groups = new QHBoxLayout;
        category = new QComboBox;
        category->setObjectName("assetCategory");
        category->setAccessibleName("Asset category");
        category->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        category->setMinimumContentsLength(5);
        groups->addWidget(category, 1);
        category->setMinimumWidth(fontMetrics().horizontalAdvance("Uncategorized") + 32);
        connect(category, &QComboBox::currentTextChanged, category, &QWidget::setToolTip);
        assign = new CompactCommand(author::icon(author::Icon::Tag), "Set category…");
        assign->setStyleSheet("padding: 4px 3px;");
        assign->setObjectName("setCategory");
        assign->setAutoDefault(false);
        groups->addWidget(assign);
        catalog->addLayout(groups);
        assets = new AssetList;
        assets->showTerrain=showTerrain;
        catalog->addWidget(assets, 1);
        emptyAssetSearch = new QWidget;
        auto *emptyLayout = new QVBoxLayout(emptyAssetSearch);
        emptyLayout->setContentsMargins(0, 0, 0, 0);
        emptyLayout->setSpacing(2);
        emptyLayout->addStretch();
        auto *emptyMessage = new QLabel("No assets match your search");
        emptyMessage->setWordWrap(true);
        emptyMessage->setAlignment(Qt::AlignCenter);
        emptyLayout->addWidget(emptyMessage);
        auto *clearSearch = new QPushButton("Clear search");
        clearSearch->setAutoDefault(false);
        emptyLayout->addWidget(clearSearch, 0, Qt::AlignHCenter);
        emptyLayout->addStretch();
        catalog->addWidget(emptyAssetSearch, 1);
        connect(clearSearch, &QPushButton::clicked, this, [this] {
            assetType->setCurrentIndex(AssetList::All);
            category->setCurrentIndex(0);
            assetFilter->clear();
            QSettings("PicoGameEngine","SceneStudio").remove("library/lastSearch");
            assetFilter->setFocus();
        });

        auto filter = [this] { filterAssets(assets->currentKey()); };
        connect(assetFilter, &QLineEdit::textChanged, this, [this] { filterAssets(assets->currentKey(), true); });
        connect(assetType, &QComboBox::currentIndexChanged, this, filter);
        connect(category, &QComboBox::currentIndexChanged, this, filter);
        connect(assign, &QPushButton::clicked, this, [this] {
            auto key = assets->currentKey();
            if (key.isEmpty()) return;
            QStringList choices;
            for (int i = 1; i < category->count(); ++i) choices << category->itemText(i);
            const auto old=assets->categories.get(key);
            draft_input::choice(this,"Set category","Choose a category or type a new name",choices,
                qMax(0,choices.indexOf(old)),[this,choices,key,old](QString value,int)->QString{
                    if(assets->currentKey()!=key || assets->categories.get(key)!=old)
                        return "Asset changed. Select the asset again.";
                    value=value.simplified();
                    if(value.compare("Uncategorized",Qt::CaseInsensitive)==0)value.clear();
                    if(value.compare("All categories",Qt::CaseInsensitive)==0)return "Choose a name other than All categories.";
                    for(const auto &choice:choices)if(choice.compare(value,Qt::CaseInsensitive)==0)value=choice;
                    assets->categories.assign(key,value);
                    rebuildCategories(category->currentIndex()>0?(value.isEmpty()?"Uncategorized":value):QString());
                    filterAssets(key);
                    return {};
                },true);
        });
        connect(favorite, &QToolButton::clicked, this, [this, filter] {
            assets->toggleFavorite();
            filter();
        });
        connect(assets, &QListWidget::currentItemChanged, this, &AssetCatalog::updateFavorite);
        connect(assetFilter, &QLineEdit::returnPressed, this, [this] {
            if (assets->currentItem()) assets->setFocus();
        });
    }
    bool showingFavorites() const {return assetType->currentIndex()==AssetList::Favorites;}
    std::function<void()> filterChanged, labelChanged;
    void favoriteAssets() {
        category->setCurrentIndex(0);
        assetFilter->clear();
        assetType->setCurrentIndex(AssetList::Favorites);
        focusSearch();
    }
    void findAsset(const QString &key) {
        assetType->setCurrentIndex(AssetList::All);
        category->setCurrentIndex(0);
        assetFilter->setText(key);
        filterAssets(key);
        focusSearch();
    }
    void focusSearch() {
        assetFilter->setFocus();
        assetFilter->selectAll();
    }
    void syncPreferences() {
        assets->readPreferences();
        rebuildCategories(category->currentText());
        filterAssets(assets->currentKey());
    }
    void refresh(const Library &library, const QString &key = {}) {
        const QString selected = key.isEmpty() ? assets->currentKey() : key;
        if (!key.isEmpty()) {
            QSignalBlocker search(assetFilter), type(assetType);
            assetFilter->clear();
            assetType->setCurrentIndex(AssetList::All);
        }
        assets->reload(library);
        rebuildCategories(key.isEmpty() ? category->currentText() : QString());
        filterAssets(selected);
    }

  private:
    Library *target = nullptr;
    MenuItems primary, background;
    bool eventFilter(QObject *, QEvent *) override;
    void showMenu(QPoint position, bool keyboard);
    void manage(bool duplicate);
    void confirmDelete();
    QLineEdit *assetFilter;
    QComboBox *assetType, *category;
    QPushButton *assign;
    void resizeEvent(QResizeEvent *) override {
        const int full = category->minimumWidth() + layout()->spacing() + assign->sizeHint().width();
        assign->setMaximumWidth(width() < full ? favorite->sizeHint().width() : QWIDGETSIZE_MAX);
    }
    void rebuildCategories(const QString &selected) {
        QSignalBlocker block(category);
        QSet<QString> names;
        for (int i = 0; i < assets->count(); ++i) {
            auto group = assets->categories.get(assets->item(i)->data(Qt::UserRole).toString());
            if (!group.isEmpty()) names.insert(group);
        }
        QStringList sorted = names.values();
        sorted.sort(Qt::CaseInsensitive);
        category->clear();
        category->addItems({"All categories", "Uncategorized"});
        category->addItems(sorted);
        category->setCurrentIndex(qMax(0, category->findText(selected)));
        category->setToolTip(category->currentText());
    }
    QLabel *assetCount;
    QToolButton *favorite;
    QWidget *emptyAssetSearch;
    void filterAssets(const QString &key, bool preferExact = false) {
        if(filterChanged)filterChanged();
        std::optional<QString> group;
        if (category->currentIndex() > 0) group = category->currentIndex() == 1 ? QString() : category->currentText();
        int count = assets->filter(assetType->currentIndex(), group, assetFilter->text(), key, preferExact);
        assetCount->setText(QString("%1 / %2").arg(count).arg(assets->count()));
        assets->setVisible(count > 0);
        emptyAssetSearch->setVisible(count == 0);
        updateFavorite();
    }
    void updateFavorite() {
        assign->setEnabled(assets->currentItem() != nullptr);
        const auto group = assets->categories.get(assets->currentKey());
        assign->setToolTip("Group this asset in the library. Current category · " + (group.isEmpty() ? QString("Uncategorized") : group));
        favorite->setEnabled(assets->currentItem() != nullptr);
        favorite->setChecked(assets->favorite());
        favorite->setToolTip(assets->favorite() ? "Remove from Favorites" : "Add to Favorites");
    }
};
