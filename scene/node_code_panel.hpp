#pragma once
#include "node_graph.hpp"
#include <QWidget>

class QComboBox;
class QLabel;
class QPlainTextEdit;
class QPushButton;
namespace studio_nodes {
class CodePanel final : public QWidget {
    QComboBox *scope;
    QLabel *title,*summary,*feedback;
    QPlainTextEdit *editor;
    QPushButton *reset,*apply;
    QString initial,definition,local,original;
    bool resetting=false;
    int affected=0,overrides=0;
    void load();
    void updateState();
    void submit(bool preview);
  public:
    explicit CodePanel(QWidget *parent=nullptr);
    void open(const logic::Graph &graph,int index);
    bool dirty() const;
    QJsonObject draft() const;
    void restore(const QJsonObject &data);
    QUuid target;
    std::function<QString(bool,const QString &,bool)> save;
    std::function<void()> done,changed;
};
}
