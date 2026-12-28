#pragma once
class QMenu;
class QStackedWidget;
#include <QWidget>
#include "document.hpp"
#include <QJsonObject>
#include <QJsonArray>
#include <functional>
class QListWidget;
class QToolBar;
class QComboBox;

class QPushButton;

class QTreeWidget;
class QTreeWidgetItem;
class QTextBrowser;
namespace king {
class Debugger;
class Map;
class MotionPanel;
bool compatible(const QJsonObject &from,const QJsonObject &to);
QJsonObject graph(const QJsonObject &room,const QJsonArray &rooms);
QString changeNode(QJsonObject &room,const QJsonArray &rooms,const QString &operation,const QJsonObject &args);
QJsonArray entries(const QJsonObject &room,const QString &manifest);
class Workspace final : public QWidget {
public:
    using Apply=std::function<QString(const QJsonObject &)>;
    Workspace(const QJsonObject &room,const QString &manifest,Apply apply,QWidget *parent=nullptr);
    void refresh();
    QStackedWidget *stage=nullptr;
    Debugger *debugger=nullptr;
    std::function<void(int,int)> debugAction;
    std::function<void()> roomChanged;
    std::function<void()> openNodes,selectionChanged;
    std::function<void(int,int)> openCutscene;
    QPoint actionTarget() const;
    void selectAction(int spot,int rule);
    void showNodes();
    void graphVisible(bool open,bool expanded);
    void nodeDialog(QJsonObject node,bool add,QString operation={});
    void addHotspot();
    void addChoice(int spot);
    void editDialogue(int spot,int rule,bool reply=false);
    void removeNode(QJsonObject node);
    void applyNodes(QJsonObject draft);
    const QJsonArray &rooms() const {return destinations;}
    void editBackground();
    void tool(QString name);
    std::function<void(QString)> toolChanged;
    void editSprite(bool player=false,int initial=0);
    void paintBackground();
    void designFont();
    void spriteMenu(QMenu *menu,int mode,int index,QString label={});
    const Library *spriteModels=nullptr;
    void sharedSprites(int initial=-1);
    void createSprite(QPoint at={160,180});
    void edit();
    void openEntry(const QJsonObject &entry);
private:
    const QJsonObject &room;
    Apply apply;
    QComboBox *section;
    QTreeWidget *tree;
    QTextBrowser *detail;
    QString manifest;
    QJsonArray destinations;
    QPushButton *add,*addActionButton;
    Map *map;
    QStackedWidget *inspector;
    MotionPanel *motionPanel;
    QToolBar *compactBar;
    QWidget *entryButtons;
    QListWidget *palette;
    QPushButton *spriteButton,*interactionButton;
    QString currentTool;
    int handle=-1;
    void interaction();
    void place(QPoint point);
    void fillPalette();
    QPushButton *remove;
    int drag=-1;
    QPoint start,anchor;
    void addEntry(QPoint point,bool action=false);
    void storySettings();
    void removeEntry();
    void commit(QJsonObject draft);
    void form(QJsonObject draft,int mode,int index,int child,QString title);
    void describe();
    void menu(QPoint screen);
    void choose(int index);
    bool eventFilter(QObject *,QEvent *) override;
};
}
