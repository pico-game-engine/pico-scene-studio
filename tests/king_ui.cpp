#include "king.hpp"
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

int main(int argc,char **argv) {
    QApplication app(argc,argv);
    QStandardPaths::setTestModeEnabled(true);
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
