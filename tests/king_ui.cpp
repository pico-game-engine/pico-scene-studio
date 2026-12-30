#include "king.hpp"
#include "offscreen.hpp"
#include <QSettings>
#include "adventure_debug.hpp"
#include "cutscene_editor.hpp"
#include "cutscene_playback.hpp"
#include "sprite_studio.hpp"
#include <QContextMenuEvent>
#include <QClipboard>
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
#include <QLabel>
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
    // All 128 cells share blank pixels until a paint operation detaches one.
    sprites::Sequence sheet,restored;
    if(!sprites::create(sheet,{{"width",128},{"height",128},{"count",16}},{}).isEmpty())qFatal("Sheet setup");
    int frame=15;
    for(int layer=1;layer<8;++layer)
        if(!sheet.modify(frame,{{"action","addLayer"}}).isEmpty())qFatal("Layer setup");
    if(!restored.restore(sheet.document()).isEmpty())qFatal("Sheet restore");
    if(restored.cell(15).cacheKey()!=restored.cell(0).cacheKey())qFatal("Duplicate cells decoded again");
    const auto previous=restored.frames[frame].cacheKey();
    if(!restored.modify(frame,{{"action","selectLayer"},{"layer",0}}).isEmpty() ||
       !restored.modify(frame,{{"action","renameLayer"},{"name","Base 2"}}).isEmpty() ||
       restored.frames[frame].cacheKey()!=previous)qFatal("Layer metadata recomposited the sheet");
    if(!restored.modify(frame,{{"pixels",QJsonArray{QJsonArray{127,127,"#ff0000"}}}}).isEmpty() ||
       restored.frames[15].pixelColor(127,127)!=QColor(Qt::red) ||
       restored.frames[0].pixelColor(127,127).alpha()!=0 ||
       restored.layers[7].cells[15].pixelColor(127,127).alpha()!=0)qFatal("Painting bled into another cell");
    const auto saved=restored.document();
    if(restored.modify(frame,{{"action","selectLayer"},{"layer",8}}).isEmpty() ||
       restored.modify(frame,{{"through",16},{"hold",4}}).isEmpty() ||
       restored.document()!=saved)qFatal("Invalid layer or frame changed the sprite");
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
            auto copied=[&]{
                key(Qt::Key_C,Qt::ControlModifier);
                return QApplication::clipboard()->image().convertToFormat(QImage::Format_ARGB32);
            };
            auto image=copied();
            if(image!=original[0])qFatal("Copy frame missed first pose");
            key(Qt::Key_Right);
            key(Qt::Key_V,Qt::ControlModifier);
            if(copied()!=image)qFatal("Paste frame missed second pose");
            key(Qt::Key_Z,Qt::ControlModifier);
            if(copied()!=original[1])qFatal("Paste did not undo");
            key(Qt::Key_Left);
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
            d->activateWindow();
            list->setFocus();
            if(!QTest::qWaitFor([list]{return !QApplication::activePopupWidget() && list->hasFocus();},1000))
                qFatal("Frame list lost focus after Menu");
            checkPopup(__LINE__);QTest::keyClick(list,Qt::Key_F10,Qt::ShiftModifier);
            QTest::qWait(25);
            checkPopup(__LINE__);
            auto *view=list->viewport();
            auto pt=list->visualItemRect(list->item(0)).center();
            QContextMenuEvent context(QContextMenuEvent::Mouse,pt,view->mapToGlobal(pt));
            QApplication::sendEvent(view,&context);
            if(list->currentRow()!=0)qFatal("Wrong frame context");
            d->activateWindow();
            grid->setFocus();
            if(!QTest::qWaitFor([grid]{return grid->hasFocus() && !QApplication::activePopupWidget();},1000))
                qFatal("Pixel grid did not receive focus after frame menu");
            key(Qt::Key_N);
            key(Qt::Key_N,Qt::ControlModifier|Qt::ShiftModifier);
            key(Qt::Key_R,Qt::ControlModifier);
            if(QApplication::activeModalWidget())qFatal("Range editor is modal");
            click(d,"Set range");
            if(!QTest::qWaitFor([grid]{return grid->hasFocus();},1000))qFatal("Editor lost focus after range selection");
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

static void checkStory(const QString &manifest) {
    auto room=king::emptyRoom(0,"Start");
    king::Workspace work(room,manifest,[&](auto draft){
        auto error=king::validateRoom(draft);
        if(error.isEmpty()){room=draft;work.refresh();}
        return error;
    });
    work.resize(760,480);
    work.show();
    for(auto *box:work.findChildren<QComboBox*>())
        if(box->accessibleName()=="Room contents")box->setCurrentText("Opening, endings and hints");
    auto tree=work.findChild<QTreeWidget*>();
    if(!tree || !tree->currentItem() || tree->currentItem()->text(0)!="Set up story")qFatal("Story setup missing");
    for(int attempt=0;attempt<3;++attempt) {
        QTest::keyClick(tree,Qt::Key_Return);
        auto *form=adventureForm(__LINE__);
        if(form->objectName()!="AdventureStory")qFatal("Wrong tool");
        auto pages=form->findChildren<QPlainTextEdit*>();
        if(pages.size()!=4)qFatal("Missing routes");
        for(auto *page:pages)page->setPlainText(page->accessibleName()+" text");
        form->hide();
        work.tool("Select");
        form->show();
        if(attempt==1)room["name"]="Different";
        click(form,attempt?"Apply":"Cancel");
        if(attempt==1) {
            if(!form->isVisible())qFatal("Accepted stale target");
            click(form,"Cancel");
        }
        if(room.contains("story")!=(attempt==2))qFatal("Wrong story draft lifecycle");
    }
    if(room["intro"]!="Opening text" || king::hasSpell(room) || king::illustrated(manifest,room))
        qFatal("Simple story changed its artwork");
    click(&work,"Add hint…");
    auto *hint=adventureForm(__LINE__);
    auto fields=hint->findChildren<QLineEdit*>();
    if(fields.size()!=3)qFatal("Missing hint controls");
    fields[1]->setText("Try the door.");
    fields[2]->setText("Turn the key.");
    click(hint,"Apply");
    if(room["hints"].toArray().size()!=1 || !tree->currentItem()->text(0).contains("Try the door"))
        qFatal("New hint target");
    QTimer::singleShot(0,[]{
        auto *question=qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
        if(!question)qFatal("Missing hint removal confirmation");
        question->button(QMessageBox::Yes)->click();
    });
    QTest::keyClick(tree,Qt::Key_Delete);
    if(!room["hints"].toArray().isEmpty() || !room.contains("intro"))qFatal("Remove only the selected hint");
}

static void checkBlankAdventure() {
    QTemporaryDir tmp;
    QString manifest;
    auto issue=createAdventure(tmp.filePath("Empty"),manifest);
    if(!issue.isEmpty())qFatal("%s",qPrintable(issue));
    checkStory(manifest);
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
            QTest::keyClick(window,Qt::Key_I);
            QTest::keyClick(window,Qt::Key_F,Qt::ControlModifier);
            auto search=window->findChild<QLineEdit*>();
            auto results=window->findChild<QListWidget*>();
            if(!search || !search->isVisible() || screen->isVisible())qFatal("History did not pause Play");
            search->setText("Inventory");
            if(!results->item(0)->text().contains("Inventory"))qFatal("Missing transcript line");
            search->setText("never spoken");
            if(!results->item(0)->text().contains("No matching"))qFatal("History search ignored");
            QTest::keyClick(search,Qt::Key_Escape);
            if(!screen->isVisible() || empty())qFatal("Lost speech on return from history");
            checked=true;
            window->close();
        });
        king::playProject(nullptr,manifest,king::emptyRoom(0,"Start"),fromRoom);
        if(!checked)qFatal("Blank adventure did not open");
    }
}

static void checkArt(const QString &manifest,QJsonObject room) {
    king::Workspace work(room,manifest,[&](auto draft){room=draft;return QString();});
    work.show();
    const auto source=room;
    for(bool commit:{false,true}) {
        work.paintBackground();
        QTest::qWait(30);
        auto *page=spritePage();
        auto *grid=page->findChild<QWidget*>("AdventurePixels");
        QTest::mouseClick(grid,Qt::LeftButton,{},grid->rect().center());
        click(page,commit?"Apply":"Cancel");
        if(room.contains("backdrop")!=commit)qFatal("Background draft committed incorrectly");
        work.designFont();
        QTest::qWait(40);
        auto *font=spritePage("Bitmap Font Designer");
        auto *letters=font->findChild<QListWidget*>();
        letters->setCurrentRow('~'-32);
        letters->itemActivated(letters->currentItem());
        auto *pixels=font->findChild<QWidget*>("GlyphGrid");
        QTest::mouseClick(pixels,Qt::RightButton,{},pixels->rect().center());
        QTest::mouseClick(pixels,Qt::LeftButton,{},pixels->rect().center());
        if(!font->property("roomDraft").toBool())qFatal("Font stroke did not mark draft");
        QTest::keyClick(pixels,Qt::Key_Z,Qt::ControlModifier);
        QTest::keyClick(pixels,Qt::Key_Y,Qt::ControlModifier);
        font->hide();QTest::qWait(360);font->show();QTest::qWait(20);
        QJsonObject recovery;
        sprites::draftCommand({},recovery);
        bool found=false;
        for(auto raw:recovery["drafts"].toArray()) {
            auto row=raw.toObject();
            if(row["kind"]!="font" || row["frame"]!='~'-32)continue;
            QJsonObject saved;
            sprites::draftCommand({{"id",row["id"]}},saved);
            found|=saved["document"].toObject()["glyphs"].toObject().contains("~");
        }
        if(!found)qFatal("Missing glyph recovery copy");
        if(letters->currentRow()!='~'-32 || !font->property("roomDraft").toBool())qFatal("Lost glyph draft");
        room["id"]=7;
        click(font,"Apply");
        if(!font->isVisible() || room.contains("lettering"))qFatal("Font overwrote another room");
        room["id"]=source["id"];
        click(font,commit?"Apply":"Cancel");
        if(room.contains("lettering")!=commit || (!commit && room!=source))qFatal("Font draft committed incorrectly");
        if(commit && !room["lettering"].toObject()["glyphs"].toObject().contains("~"))qFatal("Missing custom symbol");
    }
}
static void checkSingleFrameClips() {
    // Load real JSON so the fixture itself cannot flatten the single frame.
    const auto legacy=QJsonDocument::fromJson(R"({"duration":2000,"frames":[[250,"message","Welcome"]]})").object();
    cutscene::Timeline timeline, reopened;
    if(!timeline.load(legacy).isEmpty() || timeline.clips.size()!=1 || timeline.clips.first().start!=250 ||
       timeline.frames(0).size()!=1 || timeline.frames(0).first().toArray()!=QJsonArray{0,"message","Welcome"})
        qFatal("Legacy cue did not produce one local frame");
    int clip=-1,key=-1;
    if(!timeline.insertKey(Scene{},0,2000,"camera",clip,key).isEmpty() || clip!=1 || key!=0 ||
       timeline.frames(clip).size()!=1 || timeline.frames(clip).first().toArray().at(1)!="camera")
        qFatal("First camera key did not produce one motion frame");
    if(!reopened.load(timeline.save("Greeting",2000)).isEmpty() ||
       reopened.frames(0)!=timeline.frames(0) || reopened.frames(clip)!=timeline.frames(clip))
        qFatal("Single-frame clips changed on reload");
}

static void checkCinema(const QString &manifest,const QJsonObject &room) {
    QJsonArray frames;
    for(int t=31;t>=0;--t)
        frames.append(QJsonArray{t*1900,"camera",t,-t,1.5,t*10,1});
    frames.append(QJsonArray{1900,"message","First"});
    frames.append(QJsonArray{1900,"message","Second"});
    QJsonObject sequence{{"name","Long"},{"duration",60000},{"frames",frames}};
    const cutscene::Plan reference(sequence);
    cutscene::Playback playback;
    const auto &active=playback.load(sequence);
    if(active.cues!=reference.cues)qFatal("Simultaneous cue order changed");
    for(int at:{0,60000,12345,1900,1899,0,58900}) {
        QStringList unused;
        const auto expected=KeyPose::sample(reference.tracks["camera"],at,at,unused);
        const auto actual=cutscene::Playback::sample(active.tracks["camera"],at);
        if(actual.point!=expected.point || actual.yaw!=expected.yaw || actual.height!=expected.height)
            qFatal("Camera changed on seek");
    }
    sequence["frames"]=QJsonArray{QJsonArray{0,"player",1,2,0,0,1}};
    playback.load(sequence);
    if(!playback.cues.isEmpty() || playback.tracks.contains("camera") || !playback.tracks.contains("player"))
        qFatal("Replacement kept previous tracks");
    studio_nodes::CutscenePane pane(nullptr);
    pane.resize(1120,380);
    bool stale=false;
    QJsonObject saved;
    auto apply=[&](const QJsonObject &next)->QString {
        if(stale)return "Room changed";
        saved=next;
        return {};
    };
    pane.editAdventure(manifest,room,apply);
    pane.show();
    QTest::qWait(50);
    auto pos=pane.findChild<QSpinBox*>("AdventurePlayhead");
    auto strip=pane.findChild<QWidget*>("ClipTimeline");
    auto monitor=pane.findChild<QLabel*>("AdventureShot");
    if(!pos || !monitor || !strip)qFatal("Missing cutscene controls");
    pos->setValue(1080);
    if(monitor->pixmap().isNull() || pane.pending())qFatal("Scrub did not preview cleanly");
    strip->setFocus();
    QTest::keyClick(strip,Qt::Key_Right);
    if(pos->value()!=1200)qFatal("Frame stepping");
    click(&pane,"Play");
    if(!pane.state()["playing"].toBool())qFatal("Preview did not play");
    pane.hide();
    if(pane.state()["playing"].toBool())qFatal("Hidden playback");
    pane.show();
    pane.editAdventure(manifest,room,apply,4,1);
    if(pane.state()["sequence"].toObject()["id"]!="pocket")qFatal("Wrong reward shortcut");
    click(&pane,"Remove cutscene");
    if(pane.pending())qFatal("Deleted a shared reward");
    click(&pane,"Add cutscene");
    strip->setFocus();
    QTest::keyClick(strip,Qt::Key_Insert);
    auto count=[&]{return pane.state()["sequence"].toObject()["cues"].toArray().size();};
    if(count()!=1 || !pane.pending())qFatal("Insert cue");
    click(&pane,"Undo");
    if(count()!=0)qFatal("Draft undo");
    click(&pane,"Redo");
    pane.hide();pane.show();
    if(count()!=1 || !pane.pending())qFatal("Lost draft");
    stale=true;
    click(&pane,"Apply");
    if(!pane.pending() || !saved.isEmpty())qFatal("Applied to stale room");
    click(&pane,"Cancel");
    QTest::qWait(30);
    if(pane.active() || !saved.isEmpty())qFatal("Cancel");
    stale=false;
    pane.editAdventure(manifest,room,apply,0,1);
    click(&pane,"Remove cue");
    click(&pane,"Apply");
    auto before=room["cinematics"].toArray(),after=saved["cinematics"].toArray();
    if(pane.active() || after.size()!=2 || before[0]!=after[0] ||
       before[1].toObject()["cues"].toArray().size()!=after[1].toObject()["cues"].toArray().size()+1 ||
       room["spots"]!=saved["spots"])qFatal("Applied to wrong cutscene");
}

static void checkDialogue(const QString &manifest,QJsonObject room) {
    auto original=room;
    int edits=0;
    king::Workspace work(room,manifest,[&](QJsonObject draft) {
        auto issue=king::validateRoom(draft);
        if(issue.isEmpty()){++edits;room=draft;work.refresh();}
        return issue;
    });
    work.resize(780,480);
    work.show();
    for(int attempt=0;attempt<3;++attempt) {
        work.editDialogue(0,0);
        auto form=adventureForm(__LINE__);
        auto words=form->findChild<QPlainTextEdit*>();
        auto speaker=form->findChild<QComboBox*>("DialogueSpeaker");
        auto preview=form->findChild<QLabel*>("DialoguePreview");
        if(!words || !speaker || !preview || speaker->count()<3)qFatal("Missing dialogue controls");
        speaker->setCurrentIndex(1);
        words->setPlainText("The crown is on holiday.");
        words->setFocus();
        QTest::keyClick(words,Qt::Key_Tab);
        if(words->toPlainText().contains('\t'))qFatal("Tab inserted an unsupported glyph");
        click(form,"Add");
        words->setPlainText("Paid leave?");
        speaker->setCurrentIndex(2);
        form->hide();
        work.tool("Motion");
        form->show();
        if(!QTest::qWaitFor([&]{return !preview->pixmap().isNull();},2000)
          || words->toPlainText()!="Paid leave?" || room!=original)qFatal("Lost dialogue draft or preview");
        click(form,"Remove");
        if(words->toPlainText()!="The crown is on holiday.")qFatal("Page removal lost the preceding line");
        if(attempt==1) {
            room["name"]="Different";
            click(form,"Apply");
            if(edits || !form->isVisible())qFatal("Applied dialogue to a changed room");
            room=original;
        }
        click(form,attempt==2?"Apply":"Cancel");
        if(edits!=int(attempt==2))qFatal("Wrong dialogue edit count");
        QTest::qWait(20);
    }
    const auto row=room["spots"].toArray().at(0).toObject()["rules"].toArray().at(0).toArray();
    auto second=original["spots"].toArray().at(0).toObject()["rules"].toArray().at(0).toArray().at(3).toString().section('|',1);
    if(row.at(3)!="The crown is on holiday.|"+second || row.at(4).toObject()["pages"].toArray().at(0).toObject()["speaker"]!=0)
        qFatal("Dialogue identity was lost");
    work.editDialogue(0,0,true);
    auto form=adventureForm(__LINE__);
    auto tabs=form->findChild<QTabWidget*>("DialogueTabs");
    auto label=tabs->widget(1)->findChildren<QLineEdit*>().first();
    label->setText("Ask nicely");
    tabs->setCurrentIndex(0);
    form->findChild<QPlainTextEdit*>()->setPlainText("No.");
    click(form,"Apply");
    auto reply=room["spots"].toArray().at(0).toObject()["rules"].toArray().last().toArray();
    if(edits!=2 || reply.at(4).toObject()["parent"]!=row.at(4).toObject()["id"])qFatal("Reply was not linked");
}

static void checkMotion(const QString &manifest,QJsonObject room) {
    auto original=room;
    {
        king::Workspace first(room,manifest,[](auto){qFatal("Recovery committed early");return QString();});
        first.show();
        first.tool("Motion");
        first.findChild<QSpinBox*>("MotionSpeed")->setValue(17);
    }
    int edits=0;
    king::Workspace work(room,manifest,[&](QJsonObject draft) {
        auto error=king::validateRoom(draft);
        if(error.isEmpty()){room=draft;++edits;work.refresh();}
        return error;
    });
    work.resize(760,465);
    work.show();
    work.activateWindow();
    auto tree=work.findChild<QTreeWidget*>();
    auto section=work.findChild<QComboBox*>();
    auto map=work.findChild<QWidget*>("AdventureCanvas");
    work.tool("Motion");
    if(work.findChild<QSpinBox*>("MotionSpeed")->value()!=17)qFatal("Motion draft recovery failed");
    click(work.findChild<QWidget*>("CharacterMotion"),"Cancel");
    section->setCurrentIndex(2);
    QApplication::processEvents();
    for(bool keyboard:{false,true}) {
        tree->setCurrentItem(tree->topLevelItem(keyboard?0:1));
        tree->setFocus();
        QTimer::singleShot(40,[]{
            auto menu=qobject_cast<QMenu*>(QApplication::activePopupWidget());
            if(!menu)qFatal("Missing character context menu");
            for(auto action:menu->actions())if(action->text().startsWith("Character motion")) {
                menu->setActiveAction(action);
                QTest::keyClick(menu,Qt::Key_Return);
                return;
            }
            qFatal("Character menu missing Motion");
        });
        if(keyboard)QTest::keyClick(tree,Qt::Key_F10,Qt::ShiftModifier);
        else QTest::mouseClick(tree->viewport(),Qt::RightButton,{},tree->visualItemRect(tree->topLevelItem(0)).center());
        auto actor=work.findChild<QComboBox*>("MotionCharacter");
        if(!actor || actor->currentData().toInt()!=7 || QApplication::activeModalWidget())qFatal("Wrong motion target");
        if(!keyboard)work.tool("Select");
    }
    auto panel=work.findChild<QWidget*>("CharacterMotion");
    auto mode=panel->findChild<QComboBox*>("MotionMode");
    auto speed=panel->findChild<QSpinBox*>("MotionSpeed");
    speed->setValue(12);
    work.hide();work.show();
    work.tool("Walk Area");work.tool("Motion");
    if(speed->value()!=12 || edits)qFatal("Lost pending speed");
    room["id"]=3;
    click(panel,"Apply");
    if(edits || !panel->isVisible())qFatal("Stale actor edit applied");
    room=original;
    click(panel,"Cancel");
    work.tool("Motion");
    if(speed->value()!=5 || room!=original)qFatal("Cancel retained speed");
    mode->setCurrentIndex(1);
    click(panel,"Add path");
    QApplication::processEvents();
    auto pixel=[map](int x,int y){
        auto sz=QSize(320,240).scaled(map->size(),Qt::KeepAspectRatio);
        return QPoint((map->width()-sz.width())/2+qRound(x*sz.width()/320.),
                      (map->height()-sz.height())/2+qRound(y*sz.height()/240.));
    };
    QTest::mouseClick(map,Qt::LeftButton,{},pixel(70,208));
    QTest::mousePress(map,Qt::LeftButton,{},pixel(70,208));
    QTest::mouseMove(map,pixel(100,212));
    QTest::keyClick(map,Qt::Key_Escape);
    QTest::mouseRelease(map,Qt::LeftButton,{},pixel(100,212));
    QTest::mouseClick(map,Qt::LeftButton,{},pixel(85,205));
    click(panel,"Duplicate");
    click(panel,"Remove path");
    click(panel,"Remove point");
    QTest::mousePress(map,Qt::LeftButton,{},pixel(70,208));
    QTest::mouseMove(map,pixel(36,214));
    QTest::mouseRelease(map,Qt::LeftButton,{},pixel(36,214));
    QTest::keyClick(map,Qt::Key_Insert);
    QTest::keyClick(map,Qt::Key_Right);
    QTest::keyClick(map,Qt::Key_Delete);
    mode->setCurrentIndex(2);
    click(panel,"Add area");
    QTest::keyClick(map,Qt::Key_Up,Qt::ShiftModifier);
    click(panel,"Remove area");
    QTest::mousePress(map,Qt::LeftButton,{},pixel(90,166));
    QTest::mouseMove(map,pixel(121,205));
    QTest::mouseRelease(map,Qt::LeftButton,{},pixel(121,205));
    click(panel,"Apply");
    auto m=room.value("motion").toObject();
    auto pts=m["routes"].toObject()["1"].toObject()["points"].toArray();
    if(edits!=1 || pts.size()!=1 || qAbs(pts.first().toArray().at(0).toInt()-36)>1 ||
       m["areas"].toArray().size()!=1 || panel->isVisible())qFatal("Path gesture or Apply lost data");
    auto node=king::graph(room,work.rooms())["nodes"].toArray().first().toObject();
    work.nodeDialog(node,true,"motion");
    auto form=adventureForm(__LINE__);
    for(auto box:form->findChildren<QComboBox*>()) {
        if(box->findText("walk")>=0)box->setCurrentText("walk");
        if(box->findData("before")>=0)box->setCurrentIndex(box->findData("before"));
    }
    click(form,"Apply");
    if(edits!=2 || !room["spots"].toArray().at(0).toObject()["rules"].toArray().at(0).toArray().at(2).toString().contains("~0:walk:1:before:"))
        qFatal("Motion node did not retain the selected path or timing");
    work.tool("Motion");
    mode->setCurrentIndex(1);
    click(panel,"Remove path");
    click(panel,"Apply");
    if(edits!=2 || !panel->isVisible())qFatal("Removed a referenced path");
    click(panel,"Cancel");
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
    checkCinema(manifest,room);
    checkDialogue(manifest,room);
    checkMotion(manifest,room);
    checkSharedSprites(manifest,room);
    checkArt(manifest,room);
    int edits=0;
    king::Workspace work(room,manifest,[&](auto draft){
        auto error=king::validateRoom(draft);
        if(error.isEmpty()) {room=draft;++edits;work.refresh();}
        return error;
    });
    work.resize(980,540);
    work.show();
    QApplication::processEvents();
    {
        std::unique_ptr<king::Debugger> debug(king::Debugger::create(manifest,room,work.stage));
        debug->show();
        auto *bp=debug->findChild<QComboBox*>("DebugBreakNode");
        if(!bp || !bp->itemText(4).contains("wax"))qFatal("Missing wax breakpoint");
        bp->setCurrentIndex(4);
        click(debug.get(),"Start");
        if(!debug->active() || !debug->screen()->isVisible())qFatal("No inline debug view");
        QTest::keyClick(debug->screen(),Qt::Key_Return);
        auto paused=debug->command({});
        if(!paused["paused"].toBool() || paused["events"].toArray().last().toObject()["index"]!=3)
            qFatal("Failed to pause at the selected condition");
        debug->hide();
        if(debug->screen()->isVisible())qFatal("Hidden inspector kept the player on the canvas");
        debug->show();
        if(!debug->screen()->isVisible() || debug->command({})["events"]!=paused["events"])
            qFatal("Reopening lost the paused session");
        click(debug.get(),"Resume");
        click(debug.get(),"Stop");
        if(debug->active() || edits)qFatal("Debugger changed the project");
    }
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
    auto wax=room["spots"].toArray().at(0).toObject()["rules"].toArray().at(1).toArray();
    if(wax.at(3)!="Pip: Delicious wax.|King: If you steal the light, put it back before dark." ||
       wax.at(4).toObject()["cinematic"]!="pocket")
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
    auto *query=editor->findChild<QLineEdit*>("ProjectNodeQuery");
    auto *rows=editor->findChild<QTreeWidget*>("ProjectNodeResults");
    editor->activateWindow();
    editor->findProjectNodes->trigger();
    if(!query || !rows || !query->isVisible() || !canvas->isVisible() || QApplication::activeModalWidget())
        qFatal("Project search must share the graph dock");
    query->setText("Trapdoor");
    if(rows->topLevelItemCount()!=2 || editor->projectNodes("Trapdoor")["results"].toArray().size()!=2)
        qFatal("Draft missing in search");
    QTest::qWait(35);
    QTest::keyClick(query,Qt::Key_F3,Qt::ShiftModifier);
    if(rows->currentItem()!=rows->topLevelItem(1))qFatal("Previous result did not wrap");
    QTest::keyClick(query,Qt::Key_Escape);
    if(!search->isVisible() || rows->isVisible())qFatal("Escape did not return to local search");
    editor->hide();
    editor->show();
    editor->activateWindow();
    editor->findProjectNodes->trigger();
    if(query->text()!="Trapdoor" || rows->currentItem()!=rows->topLevelItem(1))qFatal("Lost project search");
    QTest::keyClick(query,Qt::Key_Return);
    if(canvas->current()!=dialogue || edits!=beforeNavigation)qFatal("Enter did not reveal the match");
    for(int attempt=0;attempt<2;++attempt) {
        editor->activateWindow();
        editor->findProjectNodes->trigger();
        rows->setCurrentItem(rows->topLevelItem(0));
        auto *second=rows->topLevelItem(1);
        if(!attempt) {
            const auto p=rows->visualItemRect(second).center();
            QContextMenuEvent ctx(QContextMenuEvent::Mouse,p,rows->viewport()->mapToGlobal(p));
            QApplication::sendEvent(rows->viewport(),&ctx);
        } else {
            rows->setCurrentItem(second);
            rows->setFocus();
            if(!QTest::qWaitFor([rows]{return rows->hasFocus();},1000))qFatal("Search results did not receive focus");
            QTest::keyClick(rows,Qt::Key_F10,Qt::ShiftModifier);
        }
        auto *menu=qobject_cast<QMenu*>(QApplication::activePopupWidget());
        if(!menu || menu->actions().last()->text()!="Edit Dialogue…")qFatal("Wrong result menu");
        menu->setActiveAction(menu->actions().last());
        QTest::keyClick(menu,Qt::Key_Return);
        auto *dialog=adventureForm(__LINE__);
        auto *text=dialog?dialog->findChild<QPlainTextEdit*>():nullptr;
        if(!text || text->toPlainText()!="Pip: Still a gap.")qFatal("Wrong project search result");
        text->setPlainText("Pip: A long way down.");
        click(dialog,attempt?"Apply":"Cancel");
        QTest::qWait(45);
        if(edits!=beforeNavigation+attempt)qFatal("Unexpected project search edit");
    }
    editor->selectLinked(dialogue-1,"only",false);
    query->returnPressed();
    if(!editor->findChild<QLabel*>("ProjectNodeSummary")->text().contains("changed") ||
       canvas->current()!=dialogue-1 || QApplication::activeModalWidget())qFatal("Stale search result opened");
    editor->findProjectNodes->trigger();
    query->setText("A long way down");
    if(rows->topLevelItemCount()!=1)qFatal("Search did not refresh after Apply");
    QTest::keyClick(query,Qt::Key_F,Qt::ControlModifier);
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
    work.editSprite(false,1);
    QTest::qWait(30);
    auto *frame=spritePage();
    if(frame->findChild<QListWidget*>("SpriteFrames")->currentRow()!=1)qFatal("Wrong animation frame opened");
    for(auto *action:frame->findChildren<QAction*>())if(action->text()=="Name clip…")action->trigger();
    for(auto *field:frame->findChildren<QComboBox*>())if(field->accessibleName()=="clip") {
        field->setEditText("Spark");
        QTest::keyClick(field->lineEdit(),Qt::Key_Return);
    }
    QApplication::processEvents();
    for(auto *action:frame->findChildren<QAction*>())if(action->text()=="Set pivot…")action->trigger();
    auto *grid=frame->findChild<QWidget*>("AdventurePixels");
    QTest::mouseClick(grid,Qt::LeftButton,{},grid->rect().center());
    click(frame,"Apply");
    auto marks=room["clips"].toObject()["props:0"].toObject()["artwork"].toObject()["marks"].toArray();
    if(marks.size()!=2 || marks[1].toObject()["clip"]!="Spark" || !marks[1].toObject().contains("pivot") || !marks[0].toObject().isEmpty())
        qFatal("Pivot missed its frame");
    if(auto error=king::checkClips(manifest,room); !error.isEmpty())qFatal("After pivot: %s",qPrintable(error));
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
    QTemporaryDir home;
    if(!home.isValid())qFatal("Missing temporary home for draft recovery");
    qputenv("HOME",home.path().toUtf8());
    prepareWidgetTests();
    QApplication app(argc,argv);
    setTestFont(app);
    QCoreApplication::setOrganizationName("PicoGameEngine");
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,home.path());
    QStandardPaths::setTestModeEnabled(true);
    checkSingleFrameClips();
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
        click(window,"Dialogue…");
        auto *panel=window->findChild<QWidget*>("KingDialogue");
        if(!panel || !panel->isVisible() || QApplication::activeModalWidget()!=window)qFatal("Expected inline dialogue page");
        auto list=panel->findChild<QListWidget *>();
        if(!list || list->count()<100) qFatal("Missing dialogue");
        auto results=list->findItems(" / Look / Glass castle",Qt::MatchContains);
        if(results.size()!=1) qFatal("Missing Look dialogue");
        const int row=list->row(results.first());
        auto original=list->item(row)->data(Qt::UserRole).toString();
        auto *input=panel->findChild<QPlainTextEdit *>();
        for(int i=0;i<2;++i) {
            QApplication::processEvents();
            list->scrollToItem(list->item(row));
            window->activateWindow();
            list->setFocus();
            if(!QTest::qWaitFor([list]{return list->hasFocus();},1000))qFatal("Missing dialogue focus");
            list->scrollToItem(list->item(row),QAbstractItemView::PositionAtCenter);
            QTest::qWait(35);
            if(!i) {
                const auto point=list->visualItemRect(list->item(row)).center();
                QContextMenuEvent ctx(QContextMenuEvent::Mouse,point,list->viewport()->mapToGlobal(point));
                QApplication::sendEvent(list->viewport(),&ctx);
            } else QTest::keyClick(list,Qt::Key_F10,Qt::ShiftModifier);
            auto menu=qobject_cast<QMenu *>(QApplication::activePopupWidget());
            if(!menu)qFatal("Missing context menu attempt %d, row %d, y %d",i,list->currentRow(),list->visualItemRect(list->item(row)).center().y());
            menu->setActiveAction(menu->actions().first());
            QTest::keyClick(menu,Qt::Key_Return);
            if(!input || !input->isVisible() || input->toPlainText()!=original || QApplication::activeModalWidget()!=window)
                qFatal("Wrong target");
            input->setPlainText("Pip: Test the candles.");
            click(panel,"Back to game");
            if(panel->isVisible())qFatal("Dialogue stayed open");
            click(window,"Dialogue…");
            if(input->toPlainText()!="Pip: Test the candles.")qFatal("Lost draft");
            click(panel,i?"Apply":"Cancel");
            if(list->item(row)->data(Qt::UserRole).toString()!=(i ? "Pip: Test the candles." : original))
                qFatal("Wrong change");
        }
        click(panel,"Undo");
        if(list->item(row)->data(Qt::UserRole).toString()!=original)qFatal("Undo failed");
        list->itemActivated(list->item(row));
        input->setPlainText("Pip: Pending rewrite.");
        list->itemActivated(list->item(1));
        input->setPlainText("Pip: Other draft.");
        list->itemActivated(list->item(row));
        if(input->toPlainText()!="Pip: Pending rewrite.")qFatal("Draft identity lost");
        click(panel,"Cancel");
        list->itemActivated(list->item(1));
        if(input->toPlainText()!="Pip: Other draft.")qFatal("Wrong draft cancelled");
        click(panel,"Cancel");
        ++completed;
        click(panel,"Back to game");
        window->close();
    });
    king::open(nullptr);
    return completed==1 ? 0 : 1;
}
