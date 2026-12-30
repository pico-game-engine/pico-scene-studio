// Included in asset_workspace.cpp to share its panel controls and edit history.
namespace {
#include "generator_controls.inc"
#include "generator_graph_panel.inc"
class RecipeList final : public QListWidget {
  public:
    std::function<void(int)> edit, place, remove, drag;
    std::function<void(QMenu &,int)> extras;
    RecipeList() {
        setSelectionMode(SingleSelection);
        setHorizontalScrollMode(ScrollPerPixel);
        setVerticalScrollMode(ScrollPerPixel);
        setStyleSheet("QListWidget::item {border:2px solid transparent; padding:2px;}"
                      "QListWidget::item:selected {border-color:palette(highlight); background:palette(base); color:palette(text);}");
        connect(this, &QListWidget::itemClicked, this, [this](auto *item) { edit(row(item)); });
    }

  protected:
    void startDrag(Qt::DropActions) override {
        if (drag && currentRow() >= 0) drag(currentRow());
    }
    void contextMenuEvent(QContextMenuEvent *e) override {
        auto *item = e->reason() == QContextMenuEvent::Keyboard ? currentItem() : itemAt(e->pos());
        if (item) showMenu(item);
    }
    void keyPressEvent(QKeyEvent *e) override {
        if (!currentItem()) return QListWidget::keyPressEvent(e);
        if (e->key() == Qt::Key_Menu || (e->key() == Qt::Key_F10 && e->modifiers() == Qt::ShiftModifier))
            showMenu(currentItem());
        else if (e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter || e->key() == Qt::Key_Space)
            edit(currentRow());
        else if (e->key() == Qt::Key_Delete && remove && currentRow() > 0) remove(currentRow());
        else QListWidget::keyPressEvent(e);
    }
    void showMenu(QListWidgetItem *item) {
        QMenu menu(this);
        QPersistentModelIndex target = indexFromItem(item);
        auto *open = menu.addAction("Edit " + item->text().section('\n', 0, 0));
        auto *add = place ? menu.addAction("Place in Scene") : nullptr;
        auto *drop = remove && target.row() > 0 ? menu.addAction("Remove Variation") : nullptr;
        if (extras) extras(menu,target.row());
        auto *selected = menu.exec(viewport()->mapToGlobal(visualItemRect(item).center()));
        if (!selected || !target.isValid()) return;
        if (selected == open) edit(target.row());
        if (selected == add) place(target.row());
        if (selected == drop) remove(target.row());
    }
};
QIcon generatorIcon(const Document &doc) {
    return QIcon(QPixmap::fromImage(AssetList::render(doc.compile("Preview", false))));
}
}

void Workspace::placeRecipe(const QJsonObject &recipe, bool drag) {
    if (!placeGenerated || !generatorFor(recipe) || state.doc.generator.isEmpty()) {
        message("Choose a 3D scene before placing a generated asset.");
        return;
    }
    try {
        auto doc = generate(recipe);
        const auto text = name->text() == state.suggestedName
            ? recipe["kind"].toString() + " " + QString::number(recipe["seed"].toInt()) : name->text();
        auto focus = QPointer<QWidget>(QApplication::focusWidget());
        if (!placeGenerated(doc.compile(text, false), drag)) {
            if (focus) focus->setFocus();
            message(drag ? "Placement cancelled. Your draft is unchanged." : "Check the scene, object limit and asset name.");
            return;
        }
        if (session) {
            if (recipe != state.doc.generator) regenerate(recipe);
            *session = {state, name->text()};
        }
        loop.quit();
    } catch (const QString &issue) {
        message(issue);
    }
}

void Workspace::generatorUi() {
    using studio_icons::glyph;
    using studio_icons::Mark;
    const GeneratorControls numbers{revision,continuingGeneratorDrag};
    auto *browser = panel(left);
    title(browser, QString("Generators · %1").arg(generators().size()));
    auto *categories = row(browser);
    auto *category = combo(categories, {"All categories","Favorites","My generators"}, "Generator category");
    category->setObjectName("GeneratorCategory");
    for (const auto &g : generators()) {
        auto group = g.category=="Buildings"?QString("Architecture"):g.category;
        if(category->findText(group)<0)category->addItem(group);
    }
    auto *star = new QToolButton;
    star->setIcon(glyph(Mark::Star));
    star->setCheckable(true);
    star->setAccessibleName("Favorite generator");
    star->setToolTip("Add or remove the current generator from Favorites");
    categories->addWidget(star);
    auto *filter = new QLineEdit;
    filter->setObjectName("GeneratorSearch");
    filter->setPlaceholderText("Find a generator…");
    filter->setToolTip("Search by name, category or material · Ctrl+F · Enter opens the first match");
    filter->setAccessibleName("Search generators");
    filter->setClearButtonEnabled(true);
    browser->addWidget(filter);
    auto *catalog = new RecipeList;
    catalog->setObjectName("GeneratorKind");
    catalog->setAccessibleName("Generators");
    catalog->setIconSize({58, 58});
    catalog->setMinimumHeight(150);
    catalog->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    browser->addWidget(catalog, 1);
    auto *noMatch = label(browser, "No matches. Clear the search or change category.");
    noMatch->hide();
    auto filterCatalog = [=] {
        auto favorites = generatorFavorites();
        int visible=0;
        for(int i=0;i<catalog->count();++i) {
            auto *item=catalog->item(i);
            bool mine=i>=generators().size();
            const auto group=item->data(Qt::UserRole+1).toString();
            bool accepted = !category->currentIndex() ||
                (category->currentIndex()==1 && !mine && favorites.contains(generators()[i].name)) ||
                (category->currentIndex()==2 && mine) || category->currentText()==group;
            auto text=item->text()+" "+item->toolTip();
            for(auto word:filter->text().split(' ',Qt::SkipEmptyParts))
                if(!text.contains(word,Qt::CaseInsensitive))accepted=false;
            item->setHidden(!accepted);
            if(accepted)++visible;
        }
        noMatch->setVisible(!visible);
        star->setChecked(favorites.contains(state.doc.generator.value("kind").toString()));
    };
    auto reloadLibrary = [=] {
        while(catalog->count()>generators().size())delete catalog->takeItem(catalog->count()-1);
        auto saved=generatorPresets();
        for(auto it=saved.cbegin();it!=saved.cend();++it) {
            auto recipe=QJsonObject::fromVariantMap(it.value().toMap());
            if(!generatorFor(recipe))continue;
            auto *item=new QListWidgetItem(generatorIcon(generate(recipe)),it.key()+"\n"+recipe["kind"].toString(),catalog);
            item->setToolTip("Saved generator · "+it.key());
            item->setData(Qt::UserRole,recipe);
            item->setData(Qt::UserRole+1,"My generators");
            item->setData(Qt::UserRole+2,it.key());
        }
        filterCatalog();
    };
    auto chooseRecipe=[=](int index) {
        if(index>=generators().size())return catalog->item(index)->data(Qt::UserRole).toJsonObject();
        const auto &g=generators().at(index);
        auto current=state.doc.generator;
        if (current.value("kind")==g.name)return current;
        if(state.recipes.contains(g.name))return state.recipes.value(g.name);
        if(current.isEmpty())return g.defaults();
        auto next=g.defaults(current["seed"].toInt());
        return current["style"].toInt()?styledRecipe(next,current["style"].toInt(),current["colors"].toArray()):next;
    };
    catalog->edit=[=](int i){regenerate(chooseRecipe(i));};
    auto favorite = [=](QString kind,bool value) {
        auto issue=favoriteGenerator(kind,value,false);
        if(!issue.isEmpty())message(issue);
        filterCatalog();
    };
    connect(star,&QToolButton::clicked,this,[=](bool on){favorite(state.doc.generator.value("kind").toString(),on);});
    auto forget = [=](QString key) {
        if(!confirm(this,"Remove the saved generator preset "+key+"?"))return;
        auto issue=saved_items::forget("preset",key);
        if(!issue.isEmpty())message(issue);
        reloadLibrary();
    };
    catalog->extras=[=](QMenu &menu,int i) {
        if(i<generators().size()) {
            auto name=generators()[i].name;
            bool on=generatorFavorites().contains(name);
            menu.addAction(on?"Remove from Favorites":"Add to Favorites",[=]{favorite(name,!on);});
        } else {
            auto key=catalog->item(i)->data(Qt::UserRole+2).toString();
            auto saved=chooseRecipe(i);
            if(!state.doc.generator.isEmpty())menu.addAction("Use Style on Current Model",[this,saved] {
                regenerate(styledRecipe(state.doc.generator,saved["style"].toInt(),saved["colors"].toArray()));
            });
            menu.addAction("Remove Preset…",[=]{forget(key);});
        }
    };
    connect(category,&QComboBox::currentIndexChanged,this,filterCatalog);
    connect(filter,&QLineEdit::textChanged,this,filterCatalog);
    connect(filter,&QLineEdit::returnPressed,this,[catalog,filter] {
        int first=-1;
        for(int i=0;i<catalog->count();++i) {
            auto *item=catalog->item(i);
            if(item->isHidden())continue;
            if(first<0)first=i;
            if(!item->text().section('\n',0,0).compare(filter->text().trimmed(),Qt::CaseInsensitive)){
                first=i;
                break;
            }
        }
        if(first>=0){catalog->edit(first);catalog->setFocus();}
    });
    auto *batchMode = combo(browser, {"All settings", "Shape only", "Materials only", "Similar"}, "Variation mode");
    auto *batchAdvanced=advancedNumbers(browser,"Batch");
    auto batchNumber=[&](const Parameter &p,const QString &id) {
        auto *line=row(browser);
        label(line,p.label)->setFixedWidth(66);
        return numbers.add(line,batchAdvanced,p,id);
    };
    auto *count=batchNumber(variationCount,"VariationCount");
    auto *batchSeed=batchNumber(variationSeed,"BatchSeed");
    batchSeed->setToolTip("The next batch uses this seed, then advances it by one.");
    auto *presets = new QMenu(this);
    presets->setObjectName("GeneratorPresets");
    auto *presetButton = new QPushButton("Presets");
    presetButton->setMenu(presets);
    browser->addWidget(presetButton);
    connect(presets, &QMenu::aboutToShow, this, [this, presets, reloadLibrary, forget] {
        presets->clear();
        const auto saved = generatorPresets();
        if(!state.doc.generator.isEmpty())presets->addAction("Save Preset…", this, [this,reloadLibrary]() {
            draft_input::text(this,"Save Preset","Preset name",{},[this,reloadLibrary,generator=state.doc.generator](QString text)->QString{
                if(state.doc.generator!=generator)return "Generator changed. Reopen Save Preset.";
                bool replace=generatorPresets().contains(text);
                if(replace && !confirm(this,"Replace this preset?")) return "Choose another name.";
                auto issue=saveGeneratorPreset(text,generator,replace,false);
                if(issue.isEmpty())reloadLibrary();
                return issue;
            });
        });
        if(!saved.isEmpty()) {
            auto *remove=presets->addMenu("Remove Preset…");
            for(const auto &key:saved.keys())remove->addAction(QString(key).replace("&","&&"),this,[=]{forget(key);});
        }
        if(!saved.isEmpty() && !state.doc.generator.isEmpty()) {
            auto *styles=presets->addMenu("Use Style");
            for(auto it=saved.cbegin();it!=saved.cend();++it) {
                auto source=QJsonObject::fromVariantMap(it.value().toMap());
                if(!generatorFor(source))continue;
                styles->addAction(QString(it.key()).replace("&","&&"),this,[this,source] {
                    regenerate(styledRecipe(state.doc.generator,source["style"].toInt(),source["colors"].toArray()));
                });
            }
        }
        if(!state.doc.generator.isEmpty())presets->addAction("Reset to Defaults", this, [this] {
            if (auto *g = generatorFor(state.doc.generator)) regenerate(g->defaults());
        });
        presets->addSeparator();
        for (auto it = saved.cbegin(); it != saved.cend(); ++it) {
            auto recipe = QJsonObject::fromVariantMap(it.value().toMap());
            if (auto *g = generatorFor(recipe))
                presets->addAction(g->name + " · " + QString(it.key()).replace("&", "&&"),
                                   this, [this, recipe] { regenerate(recipe); });
        }
    });

    auto *properties = panel(right);
    auto *empty = panel(right);
    label(empty, "Choose a generator or a saved preset in Generators to start a model.");
    empty->addStretch();
    auto *heading = label(properties, {});
    heading->setObjectName("PanelHeading");
    auto *targetRow=row(properties);
    label(targetRow,"Target");
    auto *profile = combo(targetRow,detailProfiles(),"PicoCalc detail profile");
    profile->setCurrentText(detailProfile);
    profile->setToolTip("Per-model triangle target. Use Reduce Detail to fit the current recipe.");
    connect(profile,&QComboBox::currentTextChanged,this,[this](QString value){
        detailProfile=value;
        updateUi();
    });
    auto *styleRow=row(properties);
    label(styleRow,"Style");
    auto *style = combo(styleRow,generatorStyles(),"Visual style");
    style->setObjectName("GeneratorStyle");
    style->setToolTip("Visual style for this recipe and new generator drafts");
    auto *swatches = row(properties);
    QVector<QToolButton *> chips;
    QStringList roles{"Timber","Masonry","Accent","Foliage","Metal","Light"};
    auto *paletteRow=new QWidget;
    auto *paletteLine=new QHBoxLayout(paletteRow);
    paletteLine->setContentsMargins(0,0,0,0);
    auto *colorRole=combo(paletteLine,roles,"Material role");
    auto *palette=new QLineEdit;
    palette->setAccessibleName("Custom color");
    palette->setToolTip("Enter a color as #RRGGBB and press Enter");
    palette->setMaximumWidth(89);
    paletteLine->addWidget(palette);
    auto *applyColor=new QToolButton;
    applyColor->setIcon(glyph(Mark::Check));
    applyColor->setToolTip("Apply this color");
    applyColor->setAccessibleName(applyColor->toolTip());
    paletteLine->addWidget(applyColor);
    properties->addWidget(paletteRow);
    auto currentColors=[this] {
        auto r=state.doc.generator;
        auto colors=r["colors"].toArray();
        return colors.isEmpty()?styleColors(r["style"].toInt()):colors;
    };
    for(int i=0;i<roles.size();++i) {
        auto *chip=new QToolButton;
        chip->setAccessibleName("Edit "+roles[i]+" color");
        chip->setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Fixed);
        chip->setFixedHeight(17);
        swatches->addWidget(chip);
        chips<<chip;
        connect(chip,&QToolButton::clicked,this,[=] {
            colorRole->setCurrentIndex(i);
            palette->setText(currentColors().at(i).toString());
            paletteRow->show();
            palette->setFocus();
            palette->selectAll();
        });
    }
    connect(colorRole,&QComboBox::activated,this,[=](int i){palette->setText(currentColors().at(i).toString());});
    connect(style,&QComboBox::activated,this,[=](int i) {
        auto r=state.doc.generator;
        auto custom=i==generatorStyles().size()-1 ? (r["style"]==i?r["colors"].toArray():styleColors(r["style"].toInt())):QJsonArray{};
        regenerate(styledRecipe(r,i,custom));
    });
    auto useColor=[=] {
        auto colors=currentColors();
        colors[colorRole->currentIndex()]=palette->text().trimmed();
        try {regenerate(styledRecipe(state.doc.generator,generatorStyles().size()-1,colors));}
        catch(const QString &issue){message(issue);}
    };
    connect(palette,&QLineEdit::returnPressed,this,useColor);
    connect(applyColor,&QToolButton::clicked,this,useColor);
    auto *options=row(properties);
    auto *advanced=advancedNumbers(options,"Generator");
    auto *ranges = check(options, "Set variation ranges");
    ranges->setToolTip("Show optional limits for random values. Manual edits still use the full range.");
    auto *forms = new QStackedWidget;
    using Readers=QVector<std::function<void(const QJsonObject &)>>;
    Readers common;
    properties->addWidget(forms);
    auto update = [this](const QString &field, QJsonValue value) {
        if (syncing || state.doc.generator.isEmpty()) return;
        auto r = editableRecipe(state.doc.generator);
        if(field.contains('.'))setField(r,field,value.toDouble());
        else r.insert(field, value);
        regenerate(r);
    };
    auto fieldControl = [=](QVBoxLayout *fields, const Parameter &p, QWidget *page,Readers &refresh) {
        auto *line = row(fields);
        auto *caption = label(line, p.label);
        caption->setToolTip(p.label);
        caption->setFixedWidth(74);
        caption->setWordWrap(caption->fontMetrics().horizontalAdvance(p.label)>74);
        if (p.choices.isEmpty()) {
            auto *box = numbers.add(line,advanced,p,p.key=="seed" ? "GeneratorSeed" : p.key);
            connect(box, &QDoubleSpinBox::valueChanged, this, [update, p](double v) { update(p.key, v); });
            refresh << [=](const QJsonObject &r) {
                if (!page || forms->currentWidget() == page) box->setValue(fieldValue(r,p.key));
            };
        } else {
            line->addStretch();
            auto *box = combo(line, p.choices, p.label);
            box->setObjectName(p.key);
            box->setMinimumWidth(111);
            box->setMaximumWidth(124);
            connect(box, &QComboBox::activated, this, [update, p](int v) { update(p.key, v); });
            refresh << [=](const QJsonObject &r) {
                if (forms->currentWidget() == page) box->setCurrentIndex(int(fieldValue(r,p.key)));
            };
        }
        auto *lock = new QToolButton;
        lock->setObjectName("Lock_" + p.key);
        lock->setCheckable(true);
        lock->setIcon(glyph(Mark::Lock));
        lock->setAccessibleName("Lock " + p.label);
        lock->setToolTip("Lock " + p.label + " during randomization and batch generation");
        line->addWidget(lock);
        connect(lock, &QToolButton::clicked, this, [=](bool on) {
            auto locks = state.doc.generator["locks"].toArray();
            if (on) locks.append(p.key);
            else {
                for (int i = locks.size()-1; i >= 0; --i)
                    if (locks[i] == p.key) locks.removeAt(i);
            }
            update("locks", locks);
        });
        refresh << [=](const QJsonObject &r) { lock->setChecked(r["locks"].toArray().contains(p.key)); };
        if (!page || !p.choices.isEmpty()) return;
        auto *limits = new QWidget;
        auto *boundsLayout = new QVBoxLayout(limits);
        boundsLayout->setContentsMargins(8,0,0,3);
        boundsLayout->setSpacing(2);
        auto *enabled = check(boundsLayout, "Limit "+p.label);
        enabled->setObjectName("Limit_"+p.key);
        auto *values=new QWidget;
        auto *boundsRows=new QVBoxLayout(values);
        boundsRows->setContentsMargins(0,0,0,0);
        boundsLayout->addWidget(values);
        auto limit=[&](QString name,double initial) {
            auto *line=row(boundsRows);
            label(line,name)->setFixedWidth(66);
            Parameter field=p;
            field.label=p.label+" "+name.toLower();
            field.initial=initial;
            return numbers.add(line,advanced,field,p.key+name);
        };
        auto *lo=limit("Minimum",p.minimum);
        auto *hi=limit("Maximum",p.maximum);
        fields->addWidget(limits);
        limits->setVisible(ranges->isChecked());
        connect(ranges, &QCheckBox::toggled, limits, &QWidget::setVisible);
        auto bound = [=] {
            if (syncing) return;
            auto limits = state.doc.generator["ranges"].toObject();
            if (enabled->isChecked()) limits[p.key] = QJsonArray{lo->value(), hi->value()};
            else limits.remove(p.key);
            update("ranges", limits);
        };
        connect(enabled, &QCheckBox::clicked, this, bound);
        for (auto *spin : {lo, hi}) connect(spin, &QDoubleSpinBox::valueChanged, this, bound);
        refresh << [=](const QJsonObject &r) {
            if (forms->currentWidget() != page) return;
            auto bounds = r["ranges"].toObject()[p.key].toArray();
            enabled->setChecked(!bounds.isEmpty());
            values->setEnabled(!bounds.isEmpty());
            lo->setMaximum(p.maximum);
            hi->setMinimum(p.minimum);
            lo->setValue(bounds.at(0).toDouble(p.minimum));
            hi->setValue(bounds.at(1).toDouble(p.maximum));
            lo->setMaximum(hi->value());
            hi->setMinimum(lo->value());
        };
    };
    for (int i=0;i<generators().size();++i)forms->addWidget(new QWidget);
    fieldControl(properties,recipeSeed,nullptr,common);
    auto *uv = check(properties, "Generate UVs", true);
    connect(uv, &QCheckBox::clicked, this, [update](bool on) { update("uv", on); });
    auto *estimate = label(properties, {});
    estimate->setWordWrap(true);
    estimate->setToolTip("Mesh and UV bytes before compression. Runtime memory varies by target.");
    properties->addStretch();

    auto *dock = new QDockWidget("Variations", this);
    dock->setObjectName("GeneratorGallery");
    auto *gallery = new RecipeList;
    gallery->setObjectName("VariationList");
    gallery->setAccessibleName("Generated variations");
    gallery->setViewMode(QListView::IconMode);
    gallery->setMovement(QListView::Static);
    gallery->setWrapping(false);
    gallery->setResizeMode(QListView::Adjust);
    gallery->setIconSize({72, 64});
    gallery->setGridSize({116, 96});
    gallery->setMinimumHeight(116);
    gallery->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    gallery->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Ignored);
    gallery->setDragDropMode(QAbstractItemView::DragOnly);
    dock->setWidget(gallery);
    dock->setAllowedAreas(Qt::BottomDockWidgetArea | Qt::TopDockWidgetArea);
    dock_groups::install(this,dock);
    addDockWidget(Qt::BottomDockWidgetArea, dock);
    dock->hide();
    auto result = [gallery](int index) {
        auto *card = gallery->item(index);
        return card ? card->data(Qt::UserRole).toJsonObject() : QJsonObject{};
    };
    gallery->edit = [=](int index) { regenerate(result(index)); };

    gallery->drag = [=](int index) { placeRecipe(result(index), true); };
    gallery->remove = [=](int index) {
        auto &batch = state.batches[state.doc.generator.value("kind").toString()];
        if (index <= 0 || index > batch.size()) return;
        State before = state;
        batch.removeAt(index-1);
        record(std::move(before), true);
    };

    auto *nodes=new AssemblyPanel(this,numbers,[this](QJsonObject recipe){
        if(state.doc.generator.value("kind")=="Custom")regenerate(recipe);
    },[this](QString text){message(text);});
    dock_groups::install(this,nodes);
    addDockWidget(Qt::BottomDockWidgetArea,nodes);
    nodes->hide();
    auto openGraph=[=] {
        if(state.doc.generator.value("kind")!="Custom") {
            try {regenerate(graphEdit(state.doc.generator,{{"op","create"}}));}
            catch(const QString &issue){message(issue);return;}
        }
        dock->hide();
        nodes->load(state.doc.generator);
        nodes->show();
        nodes->raise();
        if (!dock_groups::groupOf(nodes)) resizeDocks({nodes},{qBound(152,height()/3,320)},Qt::Vertical);
    };
    auto spriteMenu=[this](QMenu &menu,QJsonObject recipe) {
        menu.addAction("Open in Sprite Animator…",[this,recipe] {
            auto draft=generate(recipe);
            sprites::start(this,library,{}, {},&draft);
        });
    };
    gallery->extras=[=](QMenu &menu,int i){spriteMenu(menu,result(i));};
    auto appendMenu=catalog->extras;
    catalog->extras=[=](QMenu &menu,int i) {
        auto recipe=chooseRecipe(i);
        menu.addAction(recipe["kind"]=="Custom"?"Edit Generator Nodes":"Build with Nodes",[=] {
            regenerate(recipe);
            openGraph();
        });
        spriteMenu(menu,recipe);
        appendMenu(menu,i);
    };
    connect(dock,&QDockWidget::visibilityChanged,this,[=](bool visible){
        if(visible && !nodes->isHidden())nodes->hide();
    });
    auto *old = findChild<QToolBar *>("AssetTools");
    auto *bar = addToolBar("Generator tools");
    bar->setObjectName("GeneratorTools");
    bar->setMovable(false);
    auto *ribbon = new SceneRibbon(this, {"Generate", "View", "Output"}, "generator/");
    generatorRibbon = ribbon;
    ribbon->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    bar->addWidget(ribbon);
    bar->hide();
    ribbon->problems->hide();
    QList<QPointer<QAction>> commands;
    auto add = [&](SceneRibbon::Group *group, QAction *a, QString text, QIcon image = {}, bool large = false) {
        a->setProperty("commandName", text);
        commands.append(a);
        group->action(a, text, image, large);
    };
    QList<QAction *> needsModel;
    auto command = [&](SceneRibbon::Group *group, QString text, Mark image, const QString &hint, auto fn) {
        auto *a = new QAction(text, ribbon);
        a->setToolTip(hint);
        needsModel << a;
        connect(a, &QAction::triggered, this, fn);
        add(group, a, text, glyph(image), true);
        return a;
    };
    auto *browse = ribbon->group(0, "Create");
    add(browse, toolsPanel->toggleAction(), "Generators", glyph(Mark::List));
    auto *vary = ribbon->group(0, "Randomize");
    auto randomize = [this](const QString &mode) {
        auto choices = variations(state.doc.generator, mode, 1, QRandomGenerator::global()->bounded(1000000));
        if (choices.isEmpty()) message("No alternatives. Unlock settings or widen the variation ranges.");
        else regenerate(choices.first());
    };
    command(vary, "Randomize", Mark::Dice, "Vary all unlocked settings", [=] { randomize("all"); });
    command(vary, "Shape", Mark::Scatter, "Vary dimensions and structure", [=] { randomize("shape"); });
    command(vary, "Materials", Mark::Gem, "Change the finish and keep the geometry", [=] { randomize("materials"); });
    command(vary, "Similar", Mark::Group, "Make small changes to dimensions and detail", [=] { randomize("similar"); });
    auto *batch = ribbon->group(0, "Variations");
    command(batch, "Generate Batch", Mark::Arrange, "Generate a gallery using the mode, count and batch seed", [=] {
        auto list = variations(state.doc.generator, variationModes().at(batchMode->currentIndex()),
                               int(count->value()), int(batchSeed->value()));
        if (list.isEmpty()) {
            message("No alternatives. Unlock settings or widen the variation ranges.");
            return;
        }
        State before = state;
        state.batches[state.doc.generator.value("kind").toString()] = list;
        batchSeed->setValue((int(batchSeed->value())+1)%1000000);
        record(std::move(before), true);
        dock->show();
        gallery->setCurrentRow(0);
        gallery->setFocus();
        message(QString("%1 variations · Select to edit, or drag one into the scene.").arg(list.size()));
    })->setObjectName("GenerateBatch");
    auto *remove = command(batch, "Remove Variation", Mark::Close, "Remove the selected preview from this batch · Delete",
                           [=] { gallery->remove(gallery->currentRow()); });
    remove->setEnabled(false);
    connect(gallery, &QListWidget::currentRowChanged, this, [remove](int i) { remove->setEnabled(i > 0); });
    auto *construct = ribbon->group(0,"Construct");
    auto *buildGraph = command(construct,"Build with Nodes",Mark::Link,
        "Start a custom graph with this recipe in the Node Editor",openGraph);
    buildGraph->setObjectName("BuildGeneratorGraph");
    auto *toggleNodes=nodes->toggleViewAction();
    add(construct,toggleNodes,"Node Editor",glyph(Mark::Group),true);
    connect(toggleNodes,&QAction::triggered,this,[=](bool on){if(on) openGraph();});
    auto *edit = ribbon->group(0, "Edit");
    add(edit, undo, "Undo", undo->icon());
    add(edit, redo, "Redo", redo->icon());
    command(edit, "Clear Model", Mark::Close, "Clear this draft and stay in Generators. Undo restores the model.",
            [this] { clearGenerated(); })->setObjectName("ClearGenerated");
    command(edit, "Bake to Mesh", Mark::Build, "Finish generating and edit the mesh. Undo restores the recipe.",
            [this] { change([this] { state.pick.all(state.doc.mesh); }); })->setObjectName("BakeGenerator");
    auto *use = ribbon->group(0, "Use asset");
    auto *accept=command(use,"Use Model",Mark::Check,"Return this generator draft to the sprite or tile editor",[this] {
        if(useRecipe && !state.doc.generator.isEmpty()) {
            useRecipe(state.doc.generator);
            loop.quit();
        }
    });
    auto *place = command(use, "Place in Scene", Mark::Add, "Place the current draft at the scene target",
                          [this] { placeRecipe(state.doc.generator, false); });
    place->setObjectName("PlaceGenerated");
    add(use, libraryAction, "Save to Library", viewportIcon(ViewportIcon::Library), true);
    auto *panels = ribbon->group(1, "Panels");
    add(panels, inspector->toggleAction(), "Parameters", glyph(Mark::Inspector));
    auto *toggleGallery = dock->toggleViewAction();
    add(panels, toggleGallery, "Gallery", glyph(Mark::Group));
    auto *work = ribbon->group(1, "Asset Editor");
    command(work, "Texture", Mark::Map, "Open the texture tools", [this] { tabs->setCurrentIndex(TextureMode); });
    command(work, "Animation", Mark::Live, "Open animation tools", [this] { tabs->setCurrentIndex(AnimationMode); });
    command(work, "Billboard", Mark::Eye, "Open billboard tools", [this] { tabs->setCurrentIndex(BillboardMode); });
    add(work, showGuide, "Guide", showGuide->icon());
    auto *render=ribbon->group(2,"Render");
    command(render,"Sprite Sheet",Mark::Live,"Create editable 2D frames from the model · Ctrl+Shift+A",[this]{
        sprites::start(this,library,{}, {},&state.doc,state.pose);
    });
    auto board=[this](bool walking){
        if(state.doc.sheet.count() && !confirm(this,"Replace the existing billboard with this bake?"))return;
        auto before=state;
        try {
            generatedBoard(state.doc,walking);
            state.baked=true;
            state.staleBake=false;
            state.frame=state.direction=0;
            syncSheetControls();
            tabs->setCurrentIndex(BillboardMode);
            record(before,true);
        } catch(const QString &error) {message(error);}
    };
    command(render,"Bake Billboard",Mark::Eye,"Bake eight views at 16 px",[board]{board(false);});
    auto *walk=command(render,"Walking Billboard",Mark::Loop,"Two strides in eight directions for humanoid characters",[board]{board(true);});
    auto *optimize=ribbon->group(2,"PicoCalc");
    command(optimize,"Reduce Detail",Mark::Gauge,"Fit the selected detail profile in Parameters. Undo restores the original.",[this] {
        auto recipe=fitDetail(state.doc.generator,detailProfile);
        regenerate(recipe);
        const auto cost=budget(state.doc,detailProfile);
        message(cost["overTarget"].toBool()?
                "Still over target. Review locks and ranges or bake a billboard.":"Within the "+detailProfile+" target.");
    });
    auto *share=ribbon->group(2,"Recipe");
    command(share,"Copy Recipe",Mark::Link,"Copy portable JSON including graph nodes and palette",[this]{
        QApplication::clipboard()->setText(QString::fromUtf8(QJsonDocument(state.doc.generator).toJson()));
        message("Recipe copied. Use Paste Recipe in another project.");
    });
    const auto modelCommands = needsModel;
    command(share,"Paste Recipe",Mark::Paste,"Load a copied generator recipe as an undoable draft",[this]{
        regenerate(QJsonDocument::fromJson(QApplication::clipboard()->text().toUtf8()).object());
    });
    command(share,"Recover Recipe",Mark::Return,"Open the last changed recipe from this Studio profile",[this]{
        auto recipe=lastRecipe();
        if(recipe.isEmpty())message("No generator recovery available.");
        else regenerate(recipe);
    });
    ribbon->finish(commands);
    searchGenerator = commandSearch(ribbon, browser, commands, "Generator");

    syncGenerator = [=, active=false, galleryShown=true, graphShown=false, displayed=QVector<QJsonObject>{},
                     readers=QMap<int,Readers>{}, exposedKeys=QStringList{}](bool generating) mutable {
        old->setVisible(!generating);
        bar->setVisible(generating);
        bool custom=generating && state.doc.generator.value("kind")=="Custom";
        if(active && !generating)graphShown=!nodes->isHidden();
        if(!custom && !nodes->isHidden()) {
            nodes->hide();
            if(generating)dock->show();
        }
        buildGraph->setVisible(!custom);
        toggleNodes->setVisible(custom);
        if (generating != active) {
            if (active && toggleGallery->isEnabled()) galleryShown = !dock->isHidden();
            active = generating;
            dock->setVisible(active && !state.blankGenerator && galleryShown && !(custom && graphShown));
            if(custom && graphShown)nodes->show();
            if (active) ribbon->updateLayout();
        }
        if (!active) {
            dock->hide();
            toggleGallery->setEnabled(false);
            return;
        }
        const auto &r = state.doc.generator;
        if(!catalog->count()) {
            static QHash<QString,QIcon> thumbnails;
            for(const auto &g:generators()) {
                auto group=g.category=="Buildings"?QString("Architecture"):g.category;
                if(!thumbnails.contains(g.name))thumbnails.insert(g.name,generatorIcon(generate(g.defaults())));
                auto *item=new QListWidgetItem(thumbnails.value(g.name),g.name+"\n"+group,catalog);
                item->setToolTip(g.name+" · "+g.tags);
                item->setData(Qt::UserRole+1,group);
            }
            reloadLibrary();
        }
        const bool ready = !r.isEmpty();
        if (ready != toggleGallery->isEnabled()) {
            if (!ready && gallery->count()) galleryShown = !dock->isHidden();
            toggleGallery->setEnabled(ready);
            dock->setVisible(ready && galleryShown && nodes->isHidden());
        }
        for (auto *action : modelCommands) action->setEnabled(ready);
        remove->setEnabled(ready && gallery->currentRow() > 0);
        star->setEnabled(ready);
        accept->setEnabled(ready && bool(useRecipe));
        accept->setVisible(bool(useRecipe));
        libraryAction->setVisible(!useRecipe);
        if(useRecipe) {
            back->setText("Cancel");
            back->setAccessibleName("Cancel");
            back->setToolTip("Cancel and return to the original draft");
        }
        place->setVisible(!useRecipe);
        place->setEnabled(ready && bool(placeGenerated));
        if (!ready) {
            catalog->clearSelection();
            catalog->setCurrentRow(-1);
            star->setChecked(false);
            star->setToolTip("Choose a generator first");
            displayed.clear();
            gallery->clear();
            dock->setWindowTitle("Variations · Choose a generator first");
            return;
        }
        auto settings = editableRecipe(r);
        int index = int(generatorFor(r) - generators().constData());
        if(custom)nodes->load(settings);
        int row=index;
        if (category->currentIndex()==2 || catalog->currentRow()>=generators().size()) {
            for(int i=generators().size();i<catalog->count();++i)
                if(!catalog->item(i)->isHidden() && catalog->item(i)->data(Qt::UserRole).toJsonObject()==r){row=i;break;}
        }
        if(!catalog->item(row)->isHidden())catalog->setCurrentRow(row);
        else catalog->setCurrentRow(-1);
        star->setChecked(generatorFavorites().contains(generators()[index].name));
        star->setToolTip("Toggle "+generators()[index].name+" in Favorites");
        auto exposed=exposedFields(settings);
        QStringList keys;
        for(const auto &p:exposed)keys<<p.key;
        if(custom && keys!=exposedKeys) {
            exposedKeys=keys;
            auto *prior=forms->widget(index);
            forms->removeWidget(prior);
            prior->deleteLater();
            forms->insertWidget(index,new QWidget);
            readers.remove(index);
        }
        if(!readers.contains(index)) {
            auto *page=forms->widget(index);
            auto *fields=new QVBoxLayout(page);
            fields->setContentsMargins(0,0,0,0);
            fields->setSpacing(4);
            for(const auto &p:generators()[index].fields+exposed)fieldControl(fields,p,page,readers[index]);
            fields->addStretch();
        }
        forms->setCurrentIndex(index);
        heading->setText(r["kind"].toString() + " parameters");
        int selectedStyle=r["style"].toInt();
        style->setCurrentIndex(selectedStyle);
        auto colors=currentColors();
        paletteRow->setVisible(!r["colors"].toArray().isEmpty());
        for(int i=0;i<chips.size();++i) {
            auto color=colors.at(i).toString();
            chips[i]->setStyleSheet("QToolButton {background:"+color+";border:1px solid transparent;}"
                                    "QToolButton:hover,QToolButton:focus {border:1px solid palette(highlight);}");
            chips[i]->setToolTip(chips[i]->accessibleName()+" · "+color);
        }
        palette->setText(colors.at(colorRole->currentIndex()).toString());
        for(const auto &field:common)field(settings);
        for(const auto &field:readers[index])field(settings);
        uv->setChecked(r["uv"].toBool());
        int faces = state.doc.mesh.size();
        auto cost=budget(state.doc,detailProfile);
        estimate->setText(QString("%1 / %2 triangles · %3 B mesh · %4 B UV · %5 B texture · %6 stream chunks before splitting%7")
            .arg(faces).arg(cost["target"].toInt()).arg(cost["geometryBytes"].toInt()).arg(cost["uvBytes"].toInt())
            .arg(cost["textureBytes"].toInt()).arg(cost["streamChunks"].toInt()).arg(cost["overTarget"].toBool()?" · Over target":""));
        dock->setWindowTitle(placeGenerated ? "Variations · Select to edit or drag a thumbnail into the scene"
                                            : "Variations · Select to edit");
        walk->setEnabled(canWalk(r));
        if (placeGenerated && !gallery->place)
            gallery->place = [=](int i) { placeRecipe(result(i), false); };
        gallery->setDragEnabled(bool(placeGenerated));
        auto list = state.batches.value(r["kind"].toString());
        if (displayed != list || !gallery->count()) {
            displayed = list;
            gallery->clear();
            new QListWidgetItem("Current", gallery);
            for (int i = 0; i < list.size(); ++i) {
                auto doc = generate(list.at(i));
                auto *card = new QListWidgetItem(generatorIcon(doc), QString("#%1 · %2 tris").arg(i+1).arg(doc.mesh.size()), gallery);
                card->setData(Qt::UserRole, list.at(i));
                card->setToolTip(QString("%1 · Seed %2 · %3 triangles").arg(r["kind"].toString())
                                 .arg(list.at(i)["seed"].toInt()).arg(doc.mesh.size()));
            }
        }
        if (result(0) != r) {
            gallery->item(0)->setIcon(generatorIcon(state.doc));
            gallery->item(0)->setData(Qt::UserRole, r);
        }
        gallery->setCurrentRow(list.indexOf(r) + 1);
    };
}

std::function<void()> Workspace::commandSearch(SceneRibbon *ribbon, QVBoxLayout *browser,
        const QList<QPointer<QAction>> &commands, QString workspace) {
    ribbon->search->setToolTip("Search " + workspace + " commands · Ctrl+Shift+P");
    auto *search = new QLineEdit;
    search->setObjectName(workspace + "CommandSearch");
    search->setPlaceholderText("Find " + workspace + " command…");
    search->setAccessibleName("Find " + workspace + " command");
    browser->insertWidget(0, search);
    search->hide();
    QMap<QString, QAction *> byName;
    for (auto a : commands) byName[a->property("commandName").toString()] = a;
    auto *match = new QCompleter(byName.keys(), search);
    match->setCaseSensitivity(Qt::CaseInsensitive);
    match->setFilterMode(Qt::MatchContains);
    search->setCompleter(match);
    auto openSearch = [=] {
        toolsPanel->open();
        search->show();
        search->clear();
        search->setFocus();
        match->complete();
    };
    connect(ribbon->search, &QToolButton::clicked, this, openSearch);
    auto runMatch = [=](const QString &text) {
        if (search->isHidden()) return;
        auto *a = byName.value(text);
        if (!a) return;
        search->hide();
        canvas->setFocus();
        if (a->isEnabled()) a->trigger();
        else message(a->text() + " is unavailable for this selection.");
    };
    connect(search, &QLineEdit::returnPressed, this, [=] {
        auto selected = match->popup()->currentIndex();
        runMatch(selected.isValid() ? selected.data().toString() : match->currentCompletion());
    });
    connect(search, &QLineEdit::editingFinished, this, [=] {
        QTimer::singleShot(0, search, [=] { if (!search->hasFocus()) search->hide(); });
    });
    connect(match, qOverload<const QString &>(&QCompleter::activated), this, runMatch);

    return openSearch;
}
