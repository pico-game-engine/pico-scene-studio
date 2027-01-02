#include "new_game.hpp"
#include "rhythm.hpp"
#include "tool_form.hpp"
#include "studio_icons.hpp"
#include <QDir>
#include <QComboBox>
#include <QFileDialog>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <optional>

namespace {
struct Entry {
    const char *id;
    std::optional<Starter> sample;
    const char *label, *preview, *description;
    const char *initialName=nullptr;
};

const QList<Entry> presets = {
    {"room", {}, "3D Scene", "", "One empty 3D scene. Add your own models, terrain and rules.", "My 3D Game"},
    {"tiles", {}, "2D Tile Map", "", "One empty tile map. Paint tiles and draw the player at the start marker.", "My Tile Game"},
    {"adventure", {}, "2D Point and Click Adventure", "", "One blank room for PicoCalc (320 × 320). Add your own backdrop, player and interactions.", "My Adventure"},
    {"rhythm", {}, "Rhythm Game", "", "Seven empty lanes. Draw a beatmap and add music with Audio Studio.", "My Rhythm Game"}
};

const QList<Entry> examples = {
    {"room", Starter::Room, "One Room", "room",
     "Try first-person movement in a furnished room. Move the table and crate to change the path through it."},
    {"keydoor", Starter::KeyDoor, "Key and Door", "key",
     "Collect the brass key and unlock a second room. Travel back to see how the inventory remembers your pickup."},
    {"tiles", Starter::Tiles, "Gem Trail", "tiles",
     "Collect four gems on a small tile map. Paint new paths and edit the two frames of each sprite."},
    {"neonHarbor", {}, "Neon Harbor", ":/help/images/neon-harbor.png",
     "Fly with the arrows and collect seven signal rings. A PicoCalc graphics demo built from 255 different tiles."},
    {"midnightRun", {}, "Neon Harbor - Midnight Run", ":/help/images/midnight-run.png",
     "Carry a stolen signal through six districts and three security bosses. Play Game opens the campaign. Run with the arrows, jump with J and pulse with I.", "MidnightRun"},
    {"honeybound", {}, "Honeybound", "honeybound",
     "Run with Left and Right. Jump with Enter or J to defeat enemies. Roar with I or P to stun them. Cross five trails and stomp the Bee Queen’s wings in the sixth level."},
    {"beatFoundry", {}, "Beat Foundry", "tiles", "Restart five machines to the music. Match the arrows, 9, letter O and zero on the gold line. Play Game runs the campaign.", "Beat Foundry"},
    {"exploration", Starter::Exploration, "Beacon Run", "beacon",
     "Open the locked door and reach the animated exit beacon. Edit the key, door and finish rules in two rooms."},
    {"maze", Starter::Maze, "Maze Runner", "maze",
     "Find seven stars in a winding 17 × 13 maze. Paint shortcuts through the walls or hide stars in dead ends."},
    {"escape", Starter::Escape, "The Locked Cell", "escape",
     "Read the note, search the crates and unlock the cell. Change the clues or move the hidden key."},
    {"dungeon", Starter::Dungeon, "Vault of Echoes", "dungeon",
     "Explore three rooms. Find the key in the crypt, return to the hall and claim the relic in the vault."},
    {"quest", Starter::Quest, "Forest Courier", "quest",
     "Talk to the courier, search the grove for a parcel and bring it back. Edit the request and delivery messages."},
    {"mystery", Starter::Mystery, "The Missing Exhibit", "mystery",
     "Investigate an empty stand, follow the evidence into the store and tell the keeper what happened."},
    {"arena", Starter::Arena, "Pulse Circuit", "arena",
     "Face five rivals across three lanes. Turn with Left/Right and fire with Space or a click. A gold X shows a hit and a red X marks a rival out."},
    {"candlelight", {}, "Candlelight", ":/help/images/candlelight.png",
     "Make a birthday wish for Lumen. Edit talking sprites, branching replies, a wick and wax puzzle, and the star in the dialogue font."},
    {"moonvault", {}, "Moon Vault", "moonvault",
     "Borrow a key from Lumen, unlock a 3D dungeon and solve the tile maze. Edit the checkpoints and return route in Game Flow."},
    {"king", {}, "A Slightly Dead King", ":/examples/King/assets/graphics/room0.png",
     "Explore an absurd point-and-click adventure. Edit rooms, sprites, puzzles and dialogue in your own copy."},
    {"kingRebuilt", {}, "King Rebuilt", ":/examples/KingRebuilt/assets/graphics/room7-2e033c56ba36937f.png",
     "A Slightly Dead King made from a blank adventure. Open the Throne Room list to edit expressions, hints and three endings.", "King Rebuilt"},
    {"picoTennis", {}, "PicoTennis", ":/help/images/picotennis-lawn.png",
     "Play and edit a tennis game. The copy keeps the example’s project settings."},
    {"village", {}, "Medieval Village", ":/help/images/village.png",
     "Read the notice and show your pass to the guard. Open the generator models in Project Assets and compare them with the baked billboards."}
};

const QList<Entry> &entries(ProjectCatalog catalog) {
    return catalog==ProjectCatalog::Presets ? presets : examples;
}

class Destination : public ToolForm {
    QFormLayout *fields = new QFormLayout(this);
    QLabel *description = new QLabel;
    QBoxLayout *buttons=new QBoxLayout(QBoxLayout::TopToBottom);
    QPushButton *submit;
    QPushButton *quick = new QPushButton("Create and Play");
    ProjectCatalog catalog;
    int preferredBoard=0;
    void refresh() {
        auto issue=problem();
        result->setText(issue.isEmpty() ? "New folder\n"+folder() : issue);
        submit->setEnabled(issue.isEmpty());
        quick->setEnabled(issue.isEmpty());
    }
    void select(int row) {
        if(row<0)return;
        const auto &entry=entries(catalog)[row];
        description->setText(entry.description);
        if (!name->isModified()) name->setText(entry.initialName ? entry.initialName : entry.label);
        const bool packaged=catalog==ProjectCatalog::Examples && !entry.sample && QString(entry.id)!="beatFoundry";
        for(QWidget *field:QList<QWidget*>{board,author,version})fields->setRowVisible(field,!packaged);
        if(board->isEnabled())preferredBoard=board->currentIndex();
        const bool adventure=QString(entry.id)=="adventure";
        board->setEnabled(!adventure);
        board->setCurrentIndex(adventure ? board->findData(3) : preferredBoard);
        refresh();
    }
    QListWidget *list=new QListWidget;
    QLineEdit *name = new QLineEdit;
    QLineEdit *location = new QLineEdit(QDir::homePath());
    QLabel *result = new QLabel;
    QComboBox *board = new QComboBox;
    QLineEdit *author = new QLineEdit;
    QLineEdit *version = new QLineEdit;

    QJsonObject metadata() const {
        QJsonObject game{{"title",name->text().trimmed()},{"author",author->text().trimmed()},
                         {"version",version->text().trimmed()}};
        game["board"]=board->currentData().toInt()<0 ? QJsonValue("auto") : QJsonValue(board->currentData().toInt());
        return game;
    }

  public:
    // A horizontal row can make the form wider than its scroll area.
    // Measure the viewport even when the form itself cannot shrink.
    void fitButtons() {
        const auto margins=fields->contentsMargins();
        int width=margins.left()+margins.right()+buttons->spacing()*(buttons->count()-1);
        for(int i=0;i<buttons->count();++i)width+=buttons->itemAt(i)->sizeHint().width();
        buttons->setDirection(parentWidget()->width()<width ? QBoxLayout::TopToBottom : QBoxLayout::LeftToRight);
    }
    void showEvent(QShowEvent *event) override {
        ToolForm::showEvent(event);
        parentWidget()->installEventFilter(this);
        fitButtons();
    }
    bool eventFilter(QObject *watched,QEvent *event) override {
        if(watched==parentWidget() && event->type()==QEvent::Resize)fitButtons();
        return ToolForm::eventFilter(watched,event);
    }
    bool matches(ProjectCatalog other) const { return catalog==other; }
    void focusEntry(const QString &initial) {
        for(int i=0;i<list->count();++i)
            if(list->item(i)->data(Qt::UserRole)==initial)list->setCurrentRow(i);
        list->setFocus();
    }
    Destination(QWidget *parent,ProjectCatalog source,std::function<QString(const NewGame &)> create)
        : ToolForm(parent), catalog(source) {
        const bool samples=catalog==ProjectCatalog::Examples;
        setWindowTitle(samples ? "Examples" : "New Game");
        setObjectName(samples ? "ExampleProjects" : "NewGame");
        auto *form=fields;
        form->setRowWrapPolicy(QFormLayout::WrapLongRows);
        form->addRow(new QLabel(samples ? "<b>Copy an example game</b>" : "<b>Start an empty game</b>"));
        list->setAccessibleName(samples ? "Game examples" : "Game presets");
        list->setIconSize(samples ? QSize(64,46) : QSize(24,24));
        list->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
        for(const auto &entry:entries(catalog)) {
            using studio_icons::Mark;
            const QString id=entry.id,preview=entry.preview;
            auto icon=samples ? QIcon(preview.startsWith(':') ? preview : ":/scene/previews/"+preview+".png")
                              : studio_icons::glyph(id=="room"?Mark::Build:id=="tiles"?Mark::Map:Mark::Eye);
            if(id=="beatFoundry" || id=="rhythm")icon=studio_icons::commandIcon("Music");
            auto *item=new QListWidgetItem(icon,entry.label,list);
            item->setData(Qt::UserRole,id);
            item->setToolTip(entry.description);
        }
        list->setMinimumWidth(list->sizeHintForColumn(0)+28);
        list->setFixedHeight(list->sizeHintForRow(0)*4+12);
        form->setFormAlignment(Qt::AlignTop);
        form->addRow(list);
        description->setWordWrap(true);
        form->addRow(description);
        name->setObjectName("ProjectName");
        location->setObjectName("ProjectLocation");
        author->setObjectName("ProjectAuthor");
        version->setObjectName("ProjectVersion");
        form->addRow("Project &name", name);
        auto *path = new QHBoxLayout;
        auto *browse = new QPushButton("Browse…");
        path->addWidget(location);
        path->addWidget(browse);
        auto *label = new QLabel("&Parent folder");
        label->setBuddy(location);
        form->addRow(label, path);
        result->setTextFormat(Qt::PlainText);
        result->setWordWrap(true);
        form->addRow(result);
        board->setObjectName("TargetBoard");
        board->addItem("Automatic · use device screen",-1);
        for(auto display:gameDisplays) if(display.id!=22) board->addItem(display.label(),display.id);
        form->addRow("Target board",board);
        for(auto *field:{author,version}) {
            field->setPlaceholderText("Optional");
            field->setMaxLength(100);
        }
        form->addRow("Author",author);
        form->addRow("Game version",version);
        auto *hint=new QLabel("Project Settings lets you change the game title, preview board and output colors later.");
        hint->setWordWrap(true);
        form->addRow(hint);
        connect(browse, &QPushButton::clicked, this, [this] {
            auto dir = QFileDialog::getExistingDirectory(this, "Choose parent folder", location->text());
            if (!dir.isEmpty()) location->setText(dir);
        });
        submit=new QPushButton(samples ? "Create Copy" : "Create Project");
        auto *cancel=new QPushButton("Cancel");
        for(auto *button:{submit,quick,cancel}) {
            button->setIcon(studio_icons::commandIcon(button->text()));
            button->setAutoDefault(false);
            buttons->addWidget(button);
        }
        form->addRow(buttons);
        auto commit=[this,create](bool play){
            refresh();
            if(!submit->isEnabled() || list->currentRow()<0)return;
            auto issue=create({catalog,list->currentItem()->data(Qt::UserRole).toString(),folder(),metadata(),play});
            if(!issue.isEmpty())result->setText(issue);
        };
        connect(submit,&QPushButton::clicked,this,[commit]{commit(false);});
        connect(quick,&QPushButton::clicked,this,[commit]{commit(true);});
        connect(cancel,&QPushButton::clicked,this,&QDialog::reject);
        for (auto *edit : {name, location}) connect(edit,&QLineEdit::textChanged,this,&Destination::refresh);
        connect(list,&QListWidget::currentRowChanged,this,&Destination::select);
        connect(list,&QListWidget::itemActivated,this,[this]{name->setFocus();name->selectAll();});
        list->setCurrentRow(0);
    }
  private:
    QString folder() const { return QDir(location->text()).absoluteFilePath(name->text().trimmed()); }
    QString problem() const {
        const auto text = name->text().trimmed();
        if (text.isEmpty() || text == "." || text == ".." || text.contains('/') || text.contains('\\'))
            return "Enter a project name without path separators.";
        if (!QDir::isAbsolutePath(location->text()) || !QDir(location->text()).exists())
            return "Choose an existing parent folder.";
        if (QFileInfo::exists(folder())) return "That name is already in use. Choose another name or folder.";
        return {};
    }
};
}

bool NewGame::packagedExample() const {
    if(catalog==ProjectCatalog::Examples)
        for(const auto &entry:examples)if(entry.id==id)return !entry.sample;
    return false;
}

bool isGamePreset(const QString &id) {
    for(const auto &entry:presets)if(entry.id==id)return true;
    return false;
}

QString createGame(const NewGame &game,const Library &library,QString &manifest) {
    if(game.catalog==ProjectCatalog::Examples) {
        for(const auto &entry:examples)if(entry.id==game.id) {
            if(game.id=="beatFoundry")return createProject(game.folder,rhythm::foundry(),library,manifest,game.metadata);
            if(entry.sample)return createProject(game.folder,starterWorld(*entry.sample),library,manifest,game.metadata);
            return copyGameExample(game,manifest);
        }
        return "Unknown game example.";
    }
    if(!isGamePreset(game.id))return "Unknown game preset.";
    if(game.id=="adventure")return createAdventure(game.folder,manifest,game.metadata);
    PlayWorld world;
    world.entry="scenes/main.picoscene";
    auto &scene=world.rooms[world.entry];
    auto metadata=game.metadata;
    metadata["blankAdventure"]=true;
    if(game.id=="tiles" || game.id=="rhythm")scene.tiles=TileGame::blank(metadata.value("title").toString(QDir(game.folder).dirName()));
    if(game.id=="rhythm")scene.tiles->beatmap={{"lanes",7},{"notes",QJsonArray{}}};
    return createProject(game.folder,world,library,manifest,metadata);
}

void chooseNewGame(QWidget *parent,ProjectCatalog catalog,const QString &initial,
                   std::function<QString(const NewGame &)> create) {
    auto *tabs=static_cast<ToolShelf*>(parent->findChild<QTabWidget*>("StudioTools"));
    if(tabs)for(int i=0;i<tabs->count();++i) {
        auto *tool=dynamic_cast<Destination*>(tabs->form(i));
        if(!tool || !tool->matches(catalog))continue;
        tabs->showForm(tool);
        tool->focusEntry(initial);
        return;
    }
    auto *tool=new Destination(parent,catalog,std::move(create));
    tool->present();
    tool->focusEntry(initial);
}
