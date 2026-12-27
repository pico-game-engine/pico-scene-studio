#include "king.hpp"
#include "sprite_studio.hpp"
#include <QContextMenuEvent>
#include <QSpinBox>
#include <QTabBar>
#include "king_workspace.hpp"
#include "project.hpp"
#include "node_canvas.hpp"
#include "node_editor.hpp"
#include <QComboBox>
#include <QFile>
#include <QJsonDocument>
#include <QTemporaryDir>
#include <QTreeWidget>
#include <QApplication>
#include <QDialog>
#include <QListWidget>
#include <QLayout>
#include <QMenu>
#include <QLineEdit>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QStandardPaths>
#include <QTest>
#include <QTimer>

static void click(QWidget *parent,QString label) {
    for(auto button:parent->findChildren<QPushButton *>())
        if(button->text().remove('&')==label) {button->click(); return;}
    qFatal("Button missing: %s",qPrintable(label));
}

static QWidget *adventureForm(int at) {
    if(QApplication::activeModalWidget())qFatal("Adventure form blocked the editor");
    QWidget *target=nullptr;
    if(!QTest::qWaitFor([&]{
        for(auto *w:QApplication::topLevelWidgets())
            if(w->isVisible() && qobject_cast<QDialog*>(w) && w->objectName()!="SpriteAnimatorPage"){target=w;return true;}
        return false;
    },500))qFatal("Missing adventure tool at %d",at);
    return target;
}

static QWidget *spritePage(QString title={}) {
    if(QApplication::activeModalWidget())qFatal("A sprite tool blocked the editor");
    for(auto *w:QApplication::allWidgets())
        if(w->isVisible() && (title.isEmpty()?w->objectName()=="SpriteAnimatorPage":w->windowTitle()==title))
            return w;
    qFatal("Missing sprite tab %s",qPrintable(title));
}

static void checkSpriteAnimator() {
    author::Document model;
    author::primitive(model.mesh,"Box",1,{},0xff45);
    model.clip.poses.append(model.clip.poses.first());
    model.clip.poses.last()[0].move.setX(1);
    sprites::Sequence seq;
    auto problem=sprites::create(seq,{{"mode","poses"},{"size",32}}, {},&model);
    if(!problem.isEmpty() || seq.frames.size()!=2 || seq.frames[0]==seq.frames[1] ||
       !model.sheet.frames.isEmpty())qFatal("Pose render failed: %s",qPrintable(problem));
    sprites::Sequence trimmed;
    if(!sprites::create(trimmed,{{"mode","poses"},{"first",1},{"last",1},{"size",32}}, {},&model).isEmpty()
       || trimmed.frames.size()!=1 || trimmed.frames.first()!=seq.frames.last())qFatal("Pose trim failed");
    const auto original=seq.frames;
    for(int pass=0;pass<2;++pass) {
        bool accepted=false;
        sprites::edit(nullptr,seq,[&](const auto &draft){
            seq=draft;accepted=true;return QString();
        });
        QTest::qWait(35);
        {
            auto *d=spritePage();
            auto *grid=d->findChild<QWidget*>("AdventurePixels");
            auto *list=d->findChild<QListWidget*>("SpriteFrames");
            if(!grid || !list || list->count()!=2)qFatal("Missing sprite controls");
            d->resize(pass?1020:620,pass?724:520);
            QApplication::processEvents();
            auto key=[&](Qt::Key k,Qt::KeyboardModifiers m=Qt::NoModifier){
                QTest::keyClick(grid,k,m);
            };
            grid->setFocus();
            key(Qt::Key_D,Qt::ControlModifier);
            if(list->count()!=3 || list->currentRow()!=1)qFatal("Duplicate shortcut failed");
            key(Qt::Key_Left,Qt::AltModifier);
            if(list->currentRow()!=0)qFatal("Move earlier shortcut failed");
            key(Qt::Key_Delete);
            key(Qt::Key_Left);
            if(list->count()!=2 || list->currentRow()!=1)qFatal("Remove or wrap failed");
            for(auto *spin:d->findChildren<QSpinBox*>())if(spin->accessibleName()=="Frame duration") {
                key(Qt::Key_D);
                if(!spin->hasFocus())qFatal("Frame duration shortcut missed");
                QTest::keyClick(spin,Qt::Key_Delete);
                QTest::keyClick(spin,Qt::Key_3);
                QTest::keyClick(spin,Qt::Key_Return);
                if(list->count()!=2 || !grid->hasFocus())qFatal("Timing field lost input");
            }
            auto checkPopup=[](int line){
                QTimer::singleShot(15,[line]{
                    auto *menu=qobject_cast<QMenu*>(QApplication::activePopupWidget());
                    if(!menu)qFatal("Expected an animation menu at line %d",line);
                    menu->close();
                });
            };
            auto *tabs=d->findChild<QTabBar*>("CommandTabs");
            if(!tabs || tabs->count()!=4)qFatal("Missing sprite ribbon");
            if(pass) {
                key(Qt::Key_F10);key(Qt::Key_3);
                QApplication::processEvents();
                if(tabs->currentIndex()!=2)qFatal("F10 did not reach Frames");
                key(Qt::Key_Escape);
            }
            key(Qt::Key_P,Qt::ControlModifier|Qt::ShiftModifier);
            auto *find=qobject_cast<QLineEdit*>(QApplication::focusWidget());
            if(!find || find->accessibleName()!="Find sprite command")qFatal("Missing sprite command search");
            QTest::keyClicks(find,"Next frame");
            QTest::keyClick(find,Qt::Key_Return);
            QApplication::processEvents();
            grid->setFocus();
            if(list->currentRow()!=0)qFatal("Command search did not step");
            key(Qt::Key_Left);

            QTest::qWait(25);
            if(!grid->hasFocus() || QApplication::activeWindow()!=d || list->currentRow()!=1)
                qFatal("Search return focus=%d active=%d window=%s frame=%d",grid->hasFocus(),QApplication::activeWindow()==d,
                       QApplication::activeWindow()?qPrintable(QApplication::activeWindow()->windowTitle()):"none",list->currentRow());
            checkPopup(__LINE__);key(Qt::Key_Menu);
            QTest::qWait(25);
            list->setFocus();
            if(!list->hasFocus())qFatal("Frame list lost focus after Menu");
            checkPopup(__LINE__);QTest::keyClick(list,Qt::Key_F10,Qt::ShiftModifier);
            QTest::qWait(25);
            checkPopup(__LINE__);
            auto *view=list->viewport();
            auto pt=list->visualItemRect(list->item(0)).center();
            QContextMenuEvent context(QContextMenuEvent::Mouse,pt,view->mapToGlobal(pt));
            QApplication::sendEvent(view,&context);
            if(list->currentRow()!=0)qFatal("Wrong frame context");
            grid->setFocus();
            key(Qt::Key_N);
            key(Qt::Key_N,Qt::ControlModifier|Qt::ShiftModifier);
            key(Qt::Key_R,Qt::ControlModifier);
            if(QApplication::activeModalWidget())qFatal("Range editor is modal");
            click(d,"Set range");
            QTest::qWait(25);
            if(!grid->hasFocus())qFatal("Editor lost focus after range selection");
            QTest::mouseClick(grid,Qt::LeftButton,{},grid->rect().center());
            key(Qt::Key_R,Qt::ControlModifier|Qt::ShiftModifier);
            key(Qt::Key_Z,Qt::ControlModifier);
            key(Qt::Key_L);
            auto center=grid->rect().center();
            QTest::mousePress(grid,Qt::LeftButton,{},center);
            QTest::mouseMove(grid,center+QPoint(30,30));
            QTest::mouseRelease(grid,Qt::LeftButton,{},center+QPoint(30,30));
            key(Qt::Key_Z,Qt::ControlModifier);
            if(pass)key(Qt::Key_Y,Qt::ControlModifier);
            click(d,pass?"Apply":"Cancel");
        }
        QTest::qWait(10);
        if(accepted!=bool(pass) || seq.layers.size()!=(pass?2:0) || seq.frames.size()!=2 || seq.frames[1]!=original[1] ||
           (seq.frames[0]!=original[0])!=bool(pass) || seq.holds[1]!=(pass?3:1))
            qFatal("Sprite pass=%d accepted=%d layers=%d frame changes=%d,%d hold=%d",pass,accepted,
                int(seq.layers.size()),seq.frames[0]!=original[0],seq.frames[1]!=original[1],seq.holds[1]);
    }
}

static void checkSharedSprites(const QString &manifest,QJsonObject room) {
    for(int i=0;i<2;++i) {
        QJsonObject result;
        auto issue=sprites::adventure(manifest,room,{{"operation","editSprite"},{"kind","shared"},
            {"action","publish"},{"source",QJsonObject{{"name","Light"}}},
            {"edits",QJsonArray{QJsonObject{{"action","pencil"},{"color","gold"},{"x",i},{"y",0}}}}},result,{});
        if(!issue.isEmpty())qFatal("Publish: %s",qPrintable(issue));
    }
    const auto initial=room;
    const auto ids=room["spriteLibrary"].toObject().keys();
    king::Workspace work(room,manifest,[&](auto draft){room=draft;return QString();});
    work.show();
    for(int pass=0;pass<2;++pass) {
        work.sharedSprites();
        QTest::qWait(35);
        {
            auto *panel=spritePage("Shared sprites");
            auto *list=panel->findChild<QListWidget*>();
            if(!list || list->count()!=2)qFatal("Expected two shared sprites");
            list->setCurrentRow(pass?1:0);
            list->setFocus();
            if(pass)QTest::keyClick(list,Qt::Key_F10,Qt::ShiftModifier);
            else {
                const auto point=list->visualItemRect(list->item(1)).center();
                QContextMenuEvent right(QContextMenuEvent::Mouse,point,list->viewport()->mapToGlobal(point));
                QApplication::sendEvent(list->viewport(),&right);
            }
            auto *menu=qobject_cast<QMenu*>(QApplication::activePopupWidget());
            if(!menu || list->currentRow()!=1 || menu->actions().first()->text()!="Edit shared sprite…")
                qFatal("Wrong shared sprite shortcut");
            menu->setActiveAction(menu->actions().first());
            QTest::keyClick(menu,Qt::Key_Return);
            QTest::qWait(35);
            auto *editor=spritePage();
            auto *grid=editor->findChild<QWidget*>("AdventurePixels");
            if(!grid)qFatal("No shared sprite editor");
            QTest::mouseClick(grid,Qt::LeftButton,{},grid->rect().center());
            click(editor,pass?"Apply":"Cancel");
            click(panel,"Close");
        }
        QTest::qWait(10);
        const auto before=initial["spriteLibrary"].toObject(),after=room["spriteLibrary"].toObject();
        if(after[ids[0]]!=before[ids[0]] || (after[ids[1]]!=before[ids[1]])!=bool(pass))
            qFatal("Shared sprite edit changed the wrong source");
    }
}

static void checkBlankAdventure() {
    QTemporaryDir tmp;
    QString manifest;
    auto issue=createAdventure(tmp.filePath("Empty"),manifest);
    if(!issue.isEmpty())qFatal("%s",qPrintable(issue));
    for(bool fromRoom:{false,true}) {
        bool checked=false;
        QTimer::singleShot(100,[&]{
            auto *window=QApplication::activeModalWidget();
            if(!window || window->objectName()!="KingGame")qFatal("Missing adventure player");
            auto *screen=window->layout()->itemAt(0)->widget();
            auto empty=[screen]{
                const auto image=screen->grab().toImage().convertToFormat(QImage::Format_RGB32);
                if(image.isNull())qFatal("Missing adventure frame");
                for(int y=0;y<image.height();++y)
                    for(int x=0;x<image.width();++x)
                        if(image.pixel(x,y)!=qRgb(0,0,0))return false;
                return true;
            };
            if(!empty())qFatal("Blank adventure starts with artwork or controls");
            QTest::keyClick(window,Qt::Key_Right);
            QTest::keyClick(window,Qt::Key_Return);
            if(!empty())qFatal("Moving or interacting painted an empty room");
            QTest::keyClick(window,Qt::Key_Escape);
            if(empty())qFatal("Requested journal did not appear");
            QTest::keyClick(window,Qt::Key_Escape);
            if(!empty())qFatal("Closing the journal left a panel behind");
            checked=true;
            window->close();
        });
        king::playProject(nullptr,manifest,king::emptyRoom(0,"Start"),fromRoom);
        if(!checked)qFatal("Blank adventure did not open");
    }
}

static void checkProject() {
    QTemporaryDir tmp;
    QString manifest;
    auto issue=createKingExample(tmp.filePath("King"),manifest);
    if(!issue.isEmpty()) qFatal("%s",qPrintable(issue));
    QString path;
    projectOpeningScene(manifest,path);
    QFile file(path);
    if(!file.open(QIODevice::ReadOnly)) qFatal("Missing scene");
    Scene scene;
    Library library;
    auto &room=scene.adventure;
    room=QJsonDocument::fromJson(file.readAll()).object()["adventure"].toObject();
    checkSharedSprites(manifest,room);
    int edits=0;
    king::Workspace work(room,manifest,[&](auto draft){
        auto error=king::validateRoom(draft);
        if(error.isEmpty()) {room=draft;++edits;work.refresh();}
        return error;
    });
    work.resize(980,540);
    work.show();
    QApplication::processEvents();
    auto tree=work.findChild<QTreeWidget*>();
    auto section=work.findChild<QComboBox*>();
    section->setCurrentIndex(1);
    auto target=tree->topLevelItem(1);
    auto first=room["look"].toArray().at(0);
    auto original=room["look"].toArray().at(1).toArray().at(3).toString().replace('|','\n');
    for(int i=0;i<2;++i) {
        work.activateWindow();
        tree->setFocus();
        QTest::qWait(30);
        QTimer::singleShot(30,[&]{
            auto menu=qobject_cast<QMenu*>(QApplication::activePopupWidget());
            if(!menu) qFatal("Missing entry shortcut %d",i);
            QTest::keyClick(menu,Qt::Key_Down);
            QTest::keyClick(menu,Qt::Key_Return);
        });
        if(!i) QTest::mouseClick(tree->viewport(),Qt::RightButton,{},tree->visualItemRect(target).center());
        else QTest::keyClick(tree,Qt::Key_F10,Qt::ShiftModifier);
        {
            auto dialog=adventureForm(__LINE__);
            auto text=dialog?dialog->findChild<QPlainTextEdit*>():nullptr;
            if(!text || text->toPlainText()!=original) qFatal("Wrong adventure entry");
            text->setPlainText("Pip: Where did my hat go?");
            click(dialog,i?"Apply":"Cancel");
        }
        if(edits!=i || room["look"].toArray().at(0)!=first) qFatal("Unexpected adventure change");
    }
    if(room["look"].toArray().at(1).toArray().at(3)!="Pip: Where did my hat go?") qFatal("Missing change");
    work.resize(540,370);
    section->setCurrentIndex(0);
    QApplication::processEvents();
    if(tree->width()<160 || work.width()>540) qFatal("Adventure controls overflow");
    tree->setCurrentItem(tree->topLevelItem(0)->child(1));
    click(&work,"Edit selected…");
    {
        auto dialog=adventureForm(__LINE__);
        auto text=dialog?dialog->findChild<QPlainTextEdit*>():nullptr;
        if(!text || !text->toPlainText().contains("Drips.")) qFatal("Missing candle action");
        text->setPlainText("Pip: Delicious wax.");
        click(dialog,"Apply");
    }
    if(room["spots"].toArray().at(0).toObject()["rules"].toArray().at(1).toArray().at(3)!="Pip: Delicious wax.")
        qFatal("Wrong action edit");
    work.resize(980,600);
    QApplication::processEvents();
    auto map=work.findChild<QWidget*>("AdventureCanvas");
    auto pixel=[map](int x,int y){
        auto sz=QSize(320,240).scaled(map->size(),Qt::KeepAspectRatio);
        return QPoint((map->width()-sz.width())/2+x*sz.width()/320,
                      (map->height()-sz.height())/2+y*sz.height()/240);
    };
    const int count=edits;
    int x=room["spots"].toArray().at(0).toObject()["x"].toInt();
    for(int i=0;i<2;++i) {
        QTest::mousePress(map,Qt::LeftButton,{},pixel(x,217));
        QTest::mouseMove(map,pixel(x+9,217));
        if(!i) QTest::keyClick(map,Qt::Key_Escape);
        QTest::mouseRelease(map,Qt::LeftButton,{},pixel(x+9,217));
        if(edits!=count+i) qFatal("Each drag needs a single edit, Escape cancels");
    }
    if(room["spots"].toArray().at(0).toObject()["x"].toInt()<=x) qFatal("Drag lost");
    int n=tree->topLevelItemCount();
    for(int i=0;i<2;++i) {
        QTest::mouseClick(map,Qt::LeftButton,{},pixel(71,12));
        {
            auto d=adventureForm(__LINE__);
            if(!d || d->windowTitle()!="Add interaction") qFatal("No placement dialog");
            d->findChild<QLineEdit*>()->setText("Trapdoor");
            click(d,i?"Apply":"Cancel");
        }
        if(tree->topLevelItemCount()!=n+i) qFatal("Placement failed");
    }
    std::unique_ptr<NodeEditor> editor(NodeEditor::create(scene,library));
    editor->target(-1,{},manifest);
    editor->setAdventure(&work);
    editor->reload();
    editor->resize(1160,450);
    work.openNodes=[&]{editor->showSceneRules();editor->show();};
    work.showNodes();
    QApplication::processEvents();
    auto outline=editor->findChild<QTreeWidget*>("RuleExplorer");
    studio_nodes::Canvas *canvas=nullptr;
    for(auto *child:editor->findChildren<QWidget*>()) {
        auto candidate=dynamic_cast<studio_nodes::Canvas*>(child);
        if(candidate && candidate->chain)canvas=candidate;
    }
    if(!canvas || !outline || canvas->visibleNodes.size()!=2 || !work.findChildren<QWidget*>("AdventureNodes").isEmpty())
        qFatal("Expected one shared rule editor");
    QTest::mouseClick(canvas,Qt::LeftButton,{},canvas->fieldCenter(canvas->graph.size()-1));
    {
        auto d=adventureForm(__LINE__);
        auto field=d?d->findChild<QPlainTextEdit*>():nullptr;
        if(!field) qFatal("Missing dialogue node");
        field->setPlainText("Pip: Mind the gap.");
        click(d,"Apply");
    }
    if(room["spots"].toArray().last().toObject()["rules"].toArray().first().toArray().at(3)!="Pip: Mind the gap.")
        qFatal("Node edit did not reach the interaction");
    int beforeSearch=edits;
    auto search=editor->findChild<QLineEdit*>("RuleSearch");
    editor->activateWindow();
    QTest::qWait(35);
    search->setText("Trapdoor");
    search->setFocus();
    QApplication::processEvents();
    QTest::keyClick(search,Qt::Key_F3);
    int match=canvas->current();
    QTest::keyClick(search,Qt::Key_F3);
    if(match==canvas->current())qFatal("Search did not advance");
    QTest::keyClick(search,Qt::Key_F3,Qt::ShiftModifier);
    if(canvas->current()!=match || beforeSearch!=edits)qFatal("Search modified graph");
    search->clear();
    canvas->frame();
    const int dialogue=canvas->graph.size()-1;
    canvas->selected={dialogue-1};
    canvas->refresh();
    for(int attempt=0;attempt<2;++attempt) {
        editor->activateWindow();
        canvas->setFocus();
        QTest::qWait(35);
        QTimer::singleShot(35,[attempt]{
            auto *menu=qobject_cast<QMenu*>(QApplication::activePopupWidget());
            if(!menu || menu->actions().first()->text()!="Edit Dialogue…")
                qFatal("Wrong step menu %d %s",attempt,menu?qPrintable(menu->actions().first()->text()):"closed");
            QTest::keyClick(menu,Qt::Key_Down);
            QTest::keyClick(menu,Qt::Key_Return);
        });
        if(!attempt)QTest::mouseClick(canvas,Qt::RightButton,{},canvas->fieldCenter(dialogue));
        else QTest::keyClick(canvas,Qt::Key_F10,Qt::ShiftModifier);
        {
            auto *dialog=adventureForm(__LINE__);
            auto *text=dialog?dialog->findChild<QPlainTextEdit*>():nullptr;
            if(!text || text->toPlainText()!="Pip: Mind the gap.")qFatal("Wrong step selected");
            text->setPlainText("Pip: Still a gap.");
            click(dialog,attempt?"Apply":"Cancel");
        }
        if(edits!=beforeSearch+attempt)qFatal("Wrong edit after using the step menu");
    }
    if(room["spots"].toArray().last().toObject()["rules"].toArray().first().toArray().at(3)!="Pip: Still a gap.")
        qFatal("Shortcut edited the wrong action");
    editor->currentRoom=[&]{return relativeProjectScene(manifest,path);};
    editor->revealRoom=[&](QString room){return room==editor->currentRoom();};
    const int beforeNavigation=edits;
    for(int attempt=0;attempt<2;++attempt) {
        QTimer::singleShot(30,[attempt]{
            auto *dialog=QApplication::activeModalWidget();
            auto *query=dialog?dialog->findChild<QLineEdit*>("ProjectNodeQuery"):nullptr;
            if(!query)qFatal("Missing project search");
            query->setText("Trapdoor");
            auto *rows=dialog->findChild<QTreeWidget*>("ProjectNodeResults");
            if(rows->topLevelItemCount()!=2)qFatal("Draft missing in search");
            auto *second=rows->topLevelItem(1);
            if(!attempt) {
                const auto p=rows->visualItemRect(second).center();
                QContextMenuEvent ctx(QContextMenuEvent::Mouse,p,rows->viewport()->mapToGlobal(p));
                QApplication::sendEvent(rows->viewport(),&ctx);
            }
            else {
                dialog->activateWindow();
                rows->setCurrentItem(second);
                rows->setFocus();
                if(!QTest::qWaitFor([rows]{return rows->hasFocus();},1000))qFatal("Search results did not receive focus");
                QTest::keyClick(rows,Qt::Key_F10,Qt::ShiftModifier);
            }
            auto *menu=qobject_cast<QMenu*>(QApplication::activePopupWidget());
            if(!menu || menu->actions().last()->text()!="Edit Dialogue…")qFatal("Wrong result menu %d %s",attempt,menu?qPrintable(menu->actions().last()->text()):"missing");
            menu->setActiveAction(menu->actions().last());
            QTimer::singleShot(50,[attempt]{
                auto *dialog=adventureForm(__LINE__);
                auto *text=dialog?dialog->findChild<QPlainTextEdit*>():nullptr;
                if(!text || text->toPlainText()!="Pip: Still a gap.")qFatal("Wrong project search result %d, %s, %s",attempt,dialog?qPrintable(dialog->windowTitle()):"no dialog",text?qPrintable(text->toPlainText()):"no field");
                text->setPlainText("Pip: A long way down.");
                click(dialog,attempt?"Apply":"Cancel");
            });
            QTest::keyClick(menu,Qt::Key_Return);
        });
        editor->findProjectNodes->trigger();
        QTest::qWait(75);
        if(edits!=beforeNavigation+attempt)qFatal("Unexpected project search edit");
    }
    editor->selectLinked(dialogue,"upstream",false);
    if(canvas->selected.size()!=2)qFatal("Wrong linked selection");
    canvas->frame();
    editor->setNodeGrid(24);
    editor->snapNodes->setChecked(true);
    const auto offset=canvas->graph[dialogue].pos-canvas->graph[dialogue-1].pos;
    const auto from=canvas->fieldCenter(dialogue),to=from+QPoint(36,15);
    QTest::mousePress(canvas,Qt::LeftButton,{},from);
    QTest::mouseMove(canvas,to);
    QTest::mouseRelease(canvas,Qt::LeftButton,{},to);
    const auto anchor=canvas->graph[dialogue].pos;
    if(studio_nodes::gridPoint(anchor,24)!=anchor || anchor-canvas->graph[dialogue-1].pos!=offset ||
       edits!=beforeNavigation+2)qFatal("Group drag lost spacing or made an extra edit");
    editor->showFlow();
    if(editor->page()!=NodeEditor::Page::Flow)qFatal("Game Flow was not in the shared editor");
    work.showNodes();
    if(editor->page()!=NodeEditor::Page::Rules || !canvas->isVisible())qFatal("Interaction scope not restored");
    editor->hide();
    tree->setCurrentItem(tree->topLevelItem(n));
    for(int i=0;i<2;++i) {
        QTimer::singleShot(40,[i]{
            auto d=qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
            if(!d) qFatal("Missing removal review");
            d->button(i?QMessageBox::Yes:QMessageBox::Cancel)->click();
        });
        click(&work,"Remove…");
        if(tree->topLevelItemCount()!=n+1-i) qFatal("Wrong removal");
    }
    for(int i=0;i<2;++i) {
        work.editBackground();
        {
            auto d=adventureForm(__LINE__);
            auto combo=d?d->findChild<QComboBox*>():nullptr;
            if(!combo)qFatal("Missing background choices");
            combo->setCurrentIndex(combo->findData("assets/graphics/room1.png"));
            click(d,i?"Apply":"Cancel");
        }
        if(room.contains("background")!=bool(i))qFatal("Background changed before Apply");
    }
    if(room["background"]!="assets/graphics/room1.png")qFatal("Wrong background");
    section->setCurrentIndex(3);
    QTest::mouseClick(map,Qt::LeftButton,{},pixel(80,65));
    {
        auto d=adventureForm(__LINE__);
        auto combo=d?d->findChild<QComboBox*>():nullptr;
        if(!combo)qFatal("Missing sprite choices");
        combo->setCurrentIndex(combo->findData("assets/graphics/item1.png"));
        click(d,"Apply");
    }
    if(room["props"].toArray().size()!=1) qFatal("Missing sprite");
    for(int pass=0;pass<2;++pass) {
        QTimer::singleShot(20,[]{
            auto menu=qobject_cast<QMenu*>(QApplication::activePopupWidget());
            if(!menu)qFatal("Missing sprite menu");
            QTest::keyClick(menu,Qt::Key_Down);
            QTest::keyClick(menu,Qt::Key_Down);
            QTest::keyClick(menu,Qt::Key_Return);
        });
        QTimer::singleShot(70,[pass]{
            auto d=spritePage();
            auto pixels=d?d->findChild<QWidget*>("AdventurePixels"):nullptr;
            if(!pixels)qFatal("Missing sprite painter in %s",d?qPrintable(d->windowTitle()):"no window");
            for(auto action:d->findChildren<QAction*>())if(action->text()=="Duplicate frame")action->trigger();
            QTest::mouseClick(pixels,Qt::LeftButton,{},pixels->rect().center());
            click(d,pass?"Apply":"Cancel");
        });
        tree->setCurrentItem(nullptr);
        if(!pass) QTest::mouseClick(tree->viewport(),Qt::RightButton,{},tree->visualItemRect(tree->topLevelItem(0)).center());
        else {
            tree->setCurrentItem(tree->topLevelItem(0));
            QTest::keyClick(tree,Qt::Key_F10,Qt::ShiftModifier);
        }
        QTest::qWait(100);
        auto frames=room.value("clips").toObject()["props:0"].toObject()["frames"].toArray();
        if(frames.size()!=2*pass || (pass && frames.last().toString().isEmpty()))qFatal("Animation draft not isolated");
    }
    // A docked draft must not overwrite edits made while the canvas stayed active.
    tree->setCurrentItem(tree->topLevelItem(0));
    work.editSprite();
    QTest::qWait(25);
    auto *stale=spritePage();
    const auto savedRoom=room;
    room["props"]=QJsonArray{};
    const int priorEdits=edits;
    click(stale,"Apply");
    if(!stale->isVisible() || edits!=priorEdits || QApplication::activeModalWidget())
        qFatal("Stale target overwrote a placement or blocked the room");
    room=savedRoom;
    click(stale,"Cancel");
    auto verifyFeedback=[&] {
        work.tool(section->currentIndex()==2?"Character":"Object");
        QApplication::processEvents();
        auto *list=dynamic_cast<canvas_feedback::Source<QListWidget>*>(work.findChild<QListWidget*>());
        if(!list || !list->count())qFatal("Missing room artwork");
        int row=0;
        while(row<list->count() && (!(list->item(row)->flags()&Qt::ItemIsEnabled) ||
              list->item(row)->data(Qt::UserRole+1).value<QImage>().isNull()))++row;
        if(row>=list->count())qFatal("No available artwork");
        list->setCurrentRow(row);
        const int before=edits;
        const auto plain=map->grab().toImage();
        list->previewDrag(true);
        const auto preview=map->grab().toImage();
        int amber=0,mint=0;
        for(int y=0;y<plain.height();++y)for(int x=0;x<plain.width();++x) {
            if(plain.pixel(x,y)==canvas_feedback::selected.rgb())++amber;
            if(plain.pixel(x,y)!=preview.pixel(x,y) && preview.pixel(x,y)==canvas_feedback::target.rgb())++mint;
        }
        list->previewDrag(false);
        if(amber<10 || mint<10 || before!=edits || map->grab().toImage()!=plain)
            qFatal("Selection or cancelled drop feedback failed (%d amber, %d mint)",amber,mint);
        work.tool("Select");
        QApplication::processEvents();
    };
    auto dragTo=[&](QPoint from,QPoint to) {
        auto prior=edits;
        QTest::mousePress(map,Qt::LeftButton,{},from);
        QTest::mouseMove(map,to);
        QTest::mouseRelease(map,Qt::LeftButton,{},to);
        if(edits!=prior+1)qFatal("Wrong edit count after moving sprite");
    };
    dragTo(pixel(80,65),pixel(111,123));
    verifyFeedback();
    auto sprite=room["props"].toArray().first().toArray();
    if(sprite[0]!="assets/graphics/item1.png" || qAbs(sprite[1].toInt()-111)>1 || qAbs(sprite[2].toInt()-123)>1)
        qFatal("Sprite dropped in the wrong place");
    section->setCurrentIndex(2);
    auto actor=room["cast"].toArray().first().toArray();
    dragTo(pixel(actor[1].toInt(),actor[2].toInt()),pixel(150,207));
    verifyFeedback();
    auto after=room["cast"].toArray().first().toArray();
    if(after[0]!=actor[0] || qAbs(after[1].toInt()-150)>1 || qAbs(after[2].toInt()-207)>1)
        qFatal("Actor lost after drag");
    int beforeLink=edits;
    click(&work,"Interaction and nodes…");
    if(tree->currentItem()->text(0).contains("King Reginald")==false || edits!=beforeLink)
        qFatal("Opening a legacy interaction changed the room");
    editor->hide();
    section->setCurrentIndex(3);
    click(&work,"Interaction and nodes…");
    {
        auto d=adventureForm(__LINE__);
        auto field=d?d->findChild<QPlainTextEdit*>():nullptr;
        if(!field)qFatal("Missing sprite interaction");
        field->setPlainText("Pip: A tiny clue.");
        click(d,"Apply");
    }
    if(room["spots"].toArray().last().toObject()["owner"]!="props:0")qFatal("Missing owner");
    editor->hide();
    section->setCurrentIndex(3);
    dragTo(pixel(111,123),pixel(132,170));
    if(qAbs(room["spots"].toArray().last().toObject()["x"].toInt()-132)>1)qFatal("Linked hotspot lost");
    work.tool("Walk Area");
    dragTo(pixel(160,191),pixel(160,160));
    if(qAbs(room.value("walk").toArray().at(0).toInt()-160)>1)qFatal("Walk area lost");
    work.tool("Select");
    editor->setAdventure(nullptr);
    room={};
    editor->target(-1,{},manifest);
    editor->reload();
    if(canvas->chain || !canvas->graph.isEmpty())qFatal("Adventure leaked into a normal scene");
}

int main(int argc,char **argv) {
    QApplication app(argc,argv);
    QStandardPaths::setTestModeEnabled(true);
    checkSpriteAnimator();
    checkBlankAdventure();
    checkProject();
    int completed=0;
    QTimer::singleShot(150,[&]{
        auto window=QApplication::activeModalWidget();
        if(!window || window->windowTitle().contains("failed")) qFatal("Missing game");
        auto capture=[&](QString name) {
            QApplication::processEvents();
            if(argc>1 && !window->grab().save(QString(argv[1])+"/"+name+".png")) qFatal("Capture failed");
        };
        capture("king-title");
        QTest::keyClick(window,Qt::Key_Return);
        for(int i=0;i<8;i++) QTest::keyClick(window,Qt::Key_Return);
        capture("king-intro");
        QTest::keyClick(window,Qt::Key_Escape);
        QTest::keyClick(window,Qt::Key_M);
        for(int i=0;i<7;++i) QTest::keyClick(window,Qt::Key_Down);
        capture("king-look");
        QTest::keyClick(window,Qt::Key_Return);
        capture("king-observation");
        QTest::keyClick(window,Qt::Key_Escape);
        QTest::keyClick(window,Qt::Key_Escape);
        for(int i=0;i<12;i++) QTest::keyClick(window,Qt::Key_Right);
        QTest::keyClick(window,Qt::Key_Return);
        capture("king-room");
        QTest::keyClick(window,Qt::Key_Escape);
        auto press=[&](Qt::Key key,int count=1) {
            for(int i=0;i<count;++i) QTest::keyClick(window,key);
        };
        press(Qt::Key_Left,27);
        press(Qt::Key_Return);
        press(Qt::Key_Down);
        press(Qt::Key_Return,3);
        capture("king-pickup");
        press(Qt::Key_Right,38);
        press(Qt::Key_Return);
        press(Qt::Key_Down);
        press(Qt::Key_Return,3);
        press(Qt::Key_I);
        press(Qt::Key_Right);
        capture("king-inventory");
        press(Qt::Key_Escape);
        QTimer::singleShot(50,[&]{
            auto panel=QApplication::activeModalWidget();
            auto list=panel->findChild<QListWidget *>();
            if(!list || list->count()<100) qFatal("Missing dialogue");
            auto results=list->findItems(" / Look / Glass castle",Qt::MatchContains);
            if(results.size()!=1) qFatal("Missing Look dialogue");
            const int row=list->row(results.first());
            list->scrollToItem(list->item(row));
            auto original=list->item(row)->data(Qt::UserRole).toString();
            for(int i=0;i<2;++i) {
                QTimer::singleShot(10,[&]{
                    auto menu=qobject_cast<QMenu *>(QApplication::activePopupWidget());
                    if(!menu) qFatal("Missing context menu");
                    QTest::keyClick(menu,Qt::Key_Down);
                    QTest::keyClick(menu,Qt::Key_Return);
                });
                QTimer::singleShot(50,[&]{
                    auto edit=QApplication::activeModalWidget();
                    auto input=edit->findChild<QPlainTextEdit *>();
                    if(!input || input->toPlainText()!=original) qFatal("Wrong target");
                    input->setPlainText("Pip: Test the candles.");
                    click(edit,i ? "Apply" : "Cancel");
                });
                if(!i) {
                    const auto point=list->visualItemRect(list->item(row)).center();
                    QContextMenuEvent ctx(QContextMenuEvent::Mouse,point,list->viewport()->mapToGlobal(point));
                    QApplication::sendEvent(list->viewport(),&ctx);
                } else QTest::keyClick(list,Qt::Key_F10,Qt::ShiftModifier);
                if(list->item(row)->data(Qt::UserRole).toString()!=(i ? "Pip: Test the candles." : original))
                    qFatal("Wrong change");
            }
            click(panel,"Undo");
            if(list->item(row)->data(Qt::UserRole).toString()!=original) qFatal("Undo failed");
            ++completed;
            panel->close();
        });
        click(window,"Dialogue…");
        window->close();
    });
    king::open(nullptr);
    return completed==1 ? 0 : 1;
}
