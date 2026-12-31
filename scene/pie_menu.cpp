#include "pie_layout.hpp"
#include "studio_hints.hpp"
#include <QAction>
#include <QApplication>
#include <QEventLoop>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPointer>
#include <QPushButton>
#include <QResizeEvent>
#include <QWidget>

namespace {
// Native buttons expose each sector's name, focus, enabled state and press action to Qt accessibility.
class SliceButton final : public QPushButton {
  public:
    using QPushButton::QPushButton;
  protected:
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.setPen(palette().color(window()->focusWidget() == this ? QPalette::HighlightedText : QPalette::ButtonText));
        p.drawText(rect(), Qt::AlignCenter | Qt::TextWordWrap, text());
    }
};

class CanvasPie final : public QWidget {
  public:
    CanvasPie(QWidget *host, PieContext context, QList<PieCommand> layout, const QSet<PieCommand> &disabled, int selectionCount, const QHash<PieCommand,QAction *> &actions, QEventLoop &loop)
        : QWidget(host), context(context), layout(std::move(layout)), loop(loop) {
        setObjectName("CanvasPie");
        setAccessibleName("Canvas actions");
        QStringList labels;
        for (int i = 0; i < this->layout.size(); ++i) {
            const auto cmd = this->layout[i];
            QString label = pieLabel(context,cmd);
            if ((cmd==PieCommand::Trigger || cmd==PieCommand::Select || cmd==PieCommand::AddAction || cmd==PieCommand::AddConnected || cmd==PieCommand::FlowEdit ||
                 cmd==PieCommand::NodeDesigner || cmd==PieCommand::EditAsset || cmd==PieCommand::Delete) && actions.value(cmd))
                label=actions.value(cmd)->text();
            if (selectionCount > 1 && (cmd == PieCommand::Duplicate || cmd == PieCommand::Remove))
                label += QString(" %1 objects").arg(selectionCount);
            labels << label;
            auto *button = new SliceButton(label, this);
            auto *action=actions.value(cmd);
            const auto tip=action && !action->isEnabled() && !action->statusTip().isEmpty()
                ? action->statusTip() : pieHint(context,cmd);
            button->setToolTip(tip);
            button->setAutoDefault(false);
            button->setMouseTracking(true);
            button->setEnabled(!disabled.contains(cmd));
            buttons.append(button);
            connect(button, &QPushButton::clicked, this, [this, i] { choice = i; this->loop.quit(); });
        }
        connect(qApp, &QApplication::focusChanged, this, [this](QWidget *, QWidget *now) {
            const int index = buttons.indexOf(qobject_cast<QPushButton *>(now));
            if (index >= 0 || now == this) {
                current = index;
                update();
            }
        });
        setAccessibleDescription(labels.join(", ") + ". Use arrows and Enter, or click a sector.");
        setFocusPolicy(Qt::StrongFocus);
        setMouseTracking(true);
        qApp->installEventFilter(this);
    }

    int choice = -1;

  protected:
    void resizeEvent(QResizeEvent *) override {
        for (int i = 0; i < buttons.size(); ++i)
            buttons[i]->setGeometry(pieLabelRect(rect(), i, buttons.size()).toAlignedRect());
    }
    void highlight(int index) {
        current = index;
        if (index >= 0) buttons[index]->setFocus();
        else setFocus();
        update();
    }
    void paintEvent(QPaintEvent *) override {
        QPainter painter(this);
        paintPie(painter, rect(), palette(), context, layout, current, false);
    }

    bool eventFilter(QObject *watched, QEvent *event) override {
        if (watched == parentWidget() && (event->type() == QEvent::Hide || event->type() == QEvent::Resize ||
                                          event->type() == QEvent::WindowDeactivate)) {
            loop.quit();
        }
        // The hit region is the entire sector, not just its rectangular text label.
        if (event->type()==QEvent::ToolTip) {
            auto *help=static_cast<QHelpEvent*>(event);
            int i=pieSector(mapFromGlobal(help->globalPos()),rect(),buttons.size());
            if(i>=0)studio_hints::show(this,help,buttons[i]->text(),buttons[i]->toolTip());
            return true;
        }
        if (event->type() == QEvent::Wheel || event->type() == QEvent::ContextMenu ||
            event->type() == QEvent::MouseButtonRelease || event->type() == QEvent::MouseButtonDblClick)
            return true;
        if (event->type() == QEvent::ShortcutOverride) { event->accept(); return true; }
        if (event->type() == QEvent::KeyPress) {
            const int key = static_cast<QKeyEvent *>(event)->key();
            if (key == Qt::Key_Escape) loop.quit();
            else if (key == Qt::Key_Return || key == Qt::Key_Enter || key == Qt::Key_Space) {
                if (current >= 0) buttons[current]->click();
            } else if (key == Qt::Key_Left || key == Qt::Key_Up || key == Qt::Key_Right || key == Qt::Key_Down ||
                       key == Qt::Key_Tab || key == Qt::Key_Backtab) {
                const int step = key == Qt::Key_Left || key == Qt::Key_Up || key == Qt::Key_Backtab ? -1 : 1;
                int index = current < 0 && step < 0 ? 0 : current;
                for (int i = 0; i < layout.size(); ++i) {
                    index = (index + step + layout.size()) % layout.size();
                    if (buttons[index]->isEnabled()) { highlight(index); break; }
                }
            }
            return true;
        }
        if (event->type() == QEvent::MouseMove || event->type() == QEvent::MouseButtonPress) {
            const auto *mouse = static_cast<QMouseEvent *>(event);
            const int index = pieSector(mapFromGlobal(mouse->globalPosition()), rect(), layout.size());
            highlight(index >= 0 && buttons[index]->isEnabled() ? index : -1);
            if (event->type() == QEvent::MouseButtonPress) {
                if (mouse->button() == Qt::LeftButton && index >= 0 && !buttons[index]->isEnabled()) return true;
                if (mouse->button() == Qt::LeftButton) choice = index;
                loop.quit();
            }
            return true;
        }
        return false;
    }

  private:
    PieContext context;
    QList<PieCommand> layout;
    QEventLoop &loop;
    QList<QPushButton *> buttons;
    int current = -1;
};
}

void showPieMenu(QWidget *view, QPoint global, PieContext context, const QHash<PieCommand, QAction *> &actions, int selectionCount) {
    auto layout = loadPie(context);
    if ((context==PieContext::SceneNode || context==PieContext::ObjectNode) && actions.contains(PieCommand::NodeDesigner)) {
        // Preserve saved wheels. On a full wheel specialize Edit for this node.
        if (layout.size()==8 && layout.contains(PieCommand::Edit))
            layout[layout.indexOf(PieCommand::Edit)]=PieCommand::NodeDesigner;
        else layout.append(PieCommand::NodeDesigner);
    }
    if(context==PieContext::SceneNode && actions.contains(PieCommand::RouteInteger)) {
        if(layout.size()>=8) layout.removeOne(PieCommand::Edit);
        layout.append(PieCommand::RouteInteger);
    }
    if(actions.contains(PieCommand::Trigger) && !layout.contains(PieCommand::Trigger) &&
       (context==PieContext::ObjectNode || context==PieContext::SceneNode))
        layout.append(PieCommand::Trigger);
    if((context==PieContext::SceneNode || context==PieContext::ObjectNode) &&
       actions.contains(PieCommand::Properties) && !layout.contains(PieCommand::Properties))
        layout.append(PieCommand::Properties);
    if(actions.contains(PieCommand::EditCode))
        layout.append(PieCommand::EditCode);
    QSet<PieCommand> disabled;
    QList<QPointer<QAction>> entries;
    for (auto cmd : layout) {
        auto *action = actions.value(cmd);
        entries.append(action);
        if (!action || !action->isEnabled()) disabled.insert(cmd);
    }
    if (disabled.size() == layout.size()) return;
    auto *host = view->window();
    QPointer<QWidget> focus = QApplication::focusWidget();
    QEventLoop loop;
    QPointer<CanvasPie> pie = new CanvasPie(host, context, layout, disabled, selectionCount, actions, loop);
    QObject::connect(pie, &QObject::destroyed, &loop, &QEventLoop::quit);
    QObject::connect(view, &QObject::destroyed, &loop, &QEventLoop::quit);
    // Context shortcuts can extend an eight-sector saved layout. Give the
    // extra labels the same arc length while keeping the wheel inside its host.
    const int diameter=layout.size()>8 ? int(layout.size())*38 : layout.size()>6 ? 284 : 244;
    const int size=qMin(diameter,qMin(host->width(),host->height()));
    const QPoint pos = host->mapFromGlobal(global) - QPoint(size/2, size/2);
    pie->setGeometry(qBound(0, pos.x(), host->width()-size), qBound(0, pos.y(), host->height()-size), size, size);
    pie->show();
    pie->raise();
    pie->setFocus();
    loop.exec();
    if (!pie) return;
    const int choice = pie->choice;
    delete pie;
    if (focus && host->isActiveWindow()) focus->setFocus();
    if (choice >= 0 && entries[choice] && entries[choice]->isEnabled()) entries[choice]->trigger();
}
