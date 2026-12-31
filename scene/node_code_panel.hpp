#pragma once
#include "node_graph.hpp"
#include <QWidget>
#include <optional>

class QComboBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QListWidgetItem;
class QPlainTextEdit;
class QPushButton;
class QSplitter;
class QTabBar;
namespace studio_nodes {
// Shared by Edit Code and the read-only graph.open_editor preview.
QString nodeSource(const logic::Node &node);
QString codeLocation(const logic::Graph &graph,int index);
QString rulePreview(const logic::Graph &graph,int index);
QJsonArray codeChoices(const logic::Graph &graph,int index,GameKind kind);

class CodePanel final : public QWidget {
    QComboBox *scope;
    QLabel *title,*summary,*context,*feedback;
    QPlainTextEdit *editor;
    QPushButton *reset,*apply,*remove,*back;
    QLabel *origin;
    QList<QUuid> trail;
    QString openedFrom;
    void updateRoute();
    void goBack();
    int nextDraft() const;
    QSplitter *split;
    QTabBar *tabs;
    QListWidget *branches,*entries;
    QLineEdit *search;
    logic::Graph base,graph;
    QUuid anchor;
    QSet<QUuid> additions;
    bool staged=false;
    QSet<int> selectedNodes() const;
    void activateRow(int target);
    void cancel();
    GameKind kind=GameKind::Room;
    int index=-1;
    QMap<QUuid,QJsonObject> parked;
    QString initial,definition,local,original,concrete;
    bool resetting=false;
    int affected=0,overrides=0;
    void load();
    void selectNode(int next);
    void showBranch();
    void showChoices();
    void filter();
    void insert(QListWidgetItem *item);
    void fit();
    void resizeEvent(QResizeEvent *) override;
    void updateState();
    void submit(bool preview);
    void finish();
    bool edited() const;
    QJsonObject currentDraft() const;
    void park();
  public:
    explicit CodePanel(QWidget *parent=nullptr);
    void open(const logic::Graph &source,int next,GameKind game,QString from={});
    bool matches(const logic::Graph &source) const;
    void appended(const logic::Graph &source,int next);
    const logic::Graph &workingGraph() const { return graph; }
    void committed(const logic::Graph &source);
    void removeSelected();
    void addSelected();
    void clear();
    void report(const QString &error);
    bool dirty() const { return staged || edited() || !parked.isEmpty(); }
    QJsonObject draft() const;
    void restore(const QJsonObject &data);
    std::function<QString(int,bool,const std::optional<QString> &,bool)> save;
    std::function<bool(const logic::Graph &,QSet<int> &,QString &)> reviewRemoval;
    std::function<void(int)> append;
    std::function<QString(const QString &)> propName;
    std::function<void()> done,changed;
};
}
