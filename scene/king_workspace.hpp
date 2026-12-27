#pragma once
#include <QWidget>
#include <QJsonObject>
#include <functional>
class QComboBox;
class QTreeWidget;
class QTreeWidgetItem;
class QTextBrowser;
namespace king {
class Map;
QJsonArray entries(const QJsonObject &room);
class Workspace final : public QWidget {
public:
    using Apply=std::function<QString(const QJsonObject &)>;
    Workspace(const QJsonObject &room,const QString &manifest,Apply apply,QWidget *parent=nullptr);
    void refresh();
    void edit();
    void openEntry(const QJsonObject &entry);
private:
    const QJsonObject &room;
    Apply apply;
    QComboBox *section;
    QTreeWidget *tree;
    QTextBrowser *detail;
    Map *map;
    void describe();
    void menu(QPoint screen);
    void choose(int index);
    bool eventFilter(QObject *,QEvent *) override;
};
}
