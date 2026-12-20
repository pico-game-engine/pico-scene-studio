#pragma once
#include "studio_icons.hpp"
#include <QPixmap>
#include <QPointer>
#include <QGridLayout>
#include <QWidget>
#include <functional>

namespace dashboard {
using Run = std::function<void()>;
using Mark = studio_icons::Mark;
enum State { Action, Done, Pending, Optional, Included, Attention };
struct Task {
    QString name, detail;
    Run run;
    State state = Action;
};
struct Page {
    QString name;
    Mark icon;
    QString heading, description;
    QList<Task> tasks;
};
struct Model {
    QString title, subtitle, scene, screen, target, saveState;
    QPixmap preview;
    qint64 peak = -1;
    QString mapSize;
    QList<QPair<QString,QString>> counts;
    QList<Page> pages;
    Run settings, save, play, check, package, budget;
};

// Fully embedded editor workspace. No changes to the underlying dock tree.
class Workspace final : public QWidget {
public:
    explicit Workspace(QWidget *host, const Model &model);
    void leave(Run run = {});
protected:
    bool eventFilter(QObject *object,QEvent *event) override;
    void resizeEvent(QResizeEvent *) override;
private:
    QGridLayout *grid;
    QWidget *rail, *pages, *summary, *picker, *saveState;
    int columns = 0;
    QPointer<QWidget> priorFocus;
};
}
