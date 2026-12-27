#include "king.hpp"
#include "king_workspace.hpp"
#include "project.hpp"
#include <QComboBox>
#include <QFile>
#include <QJsonDocument>
#include <QTemporaryDir>
#include <QTreeWidget>
#include <QApplication>
#include <QDialog>
#include <QListWidget>
#include <QMenu>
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

static void checkProject() {
    QTemporaryDir tmp;
    QString manifest;
    auto issue=createKingExample(tmp.filePath("King"),manifest);
    if(!issue.isEmpty()) qFatal("%s",qPrintable(issue));
    QString path;
    projectOpeningScene(manifest,path);
    QFile file(path);
    if(!file.open(QIODevice::ReadOnly)) qFatal("Missing scene");
    auto room=QJsonDocument::fromJson(file.readAll()).object()["adventure"].toObject();
    int edits=0;
    king::Workspace work(room,manifest,[&](auto draft){
        auto error=king::validateRoom(draft);
        if(error.isEmpty()) {room=draft;++edits;}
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
        QTimer::singleShot(10,[&]{
            auto menu=qobject_cast<QMenu*>(QApplication::activePopupWidget());
            if(!menu) qFatal("Missing entry shortcut");
            QTest::keyClick(menu,Qt::Key_Down);
            QTest::keyClick(menu,Qt::Key_Return);
        });
        QTimer::singleShot(50,[&]{
            auto dialog=QApplication::activeModalWidget();
            auto text=dialog?dialog->findChild<QPlainTextEdit*>():nullptr;
            if(!text || text->toPlainText()!=original) qFatal("Wrong adventure entry");
            text->setPlainText("Pip: Where did my hat go?");
            click(dialog,i?"Apply":"Cancel");
        });
        if(!i) QTest::mouseClick(tree->viewport(),Qt::RightButton,{},tree->visualItemRect(target).center());
        else QTest::keyClick(tree,Qt::Key_F10,Qt::ShiftModifier);
        if(edits!=i || room["look"].toArray().at(0)!=first) qFatal("Unexpected adventure change");
    }
    if(room["look"].toArray().at(1).toArray().at(3)!="Pip: Where did my hat go?") qFatal("Missing change");
    work.resize(540,370);
    section->setCurrentIndex(0);
    QApplication::processEvents();
    if(tree->width()<160 || work.width()>540) qFatal("Adventure controls overflow");
    QTimer::singleShot(50,[&]{
        auto dialog=QApplication::activeModalWidget();
        auto text=dialog?dialog->findChild<QPlainTextEdit*>():nullptr;
        if(!text || !text->toPlainText().contains("Drips.")) qFatal("Missing candle action");
        text->setPlainText("Pip: Delicious wax.");
        click(dialog,"Apply");
    });
    tree->setCurrentItem(tree->topLevelItem(0)->child(1));
    click(&work,"Edit selected…");
    if(room["spots"].toArray().at(0).toObject()["rules"].toArray().at(1).toArray().at(3)!="Pip: Delicious wax.")
        qFatal("Wrong action edit");
}

int main(int argc,char **argv) {
    QApplication app(argc,argv);
    QStandardPaths::setTestModeEnabled(true);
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
