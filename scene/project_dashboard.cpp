#include "project_dashboard.hpp"
#include "asset_icons.hpp"
#include <QApplication>
#include <QButtonGroup>
#include <QComboBox>
#include <QAction>
#include <QKeyEvent>
#include <QLabel>
#include <QPainter>
#include <QProgressBar>
#include <QPushButton>
#include <QScrollArea>
#include <QToolButton>
#include <QVBoxLayout>

namespace dashboard {
namespace {
QLabel *label(const QString &text, const char *role = "detail") {
    auto *l = new QLabel;
    l->setTextFormat(Qt::PlainText);
    l->setText(text);
    l->setObjectName(role);
    return l;
}
QVBoxLayout *column(QWidget *w, int margin, int gap) {
    auto *box = new QVBoxLayout(w);
    box->setContentsMargins(margin,margin,margin,margin);
    box->setSpacing(gap);
    return box;
}
QHBoxLayout *row(QVBoxLayout *parent, int spacing = 10) {
    auto *r = new QHBoxLayout;
    r->setSpacing(spacing);
    parent->addLayout(r);
    return r;
}
QFrame *card() {
    auto *w = new QFrame;
    w->setObjectName("DashboardCard");
    return w;
}
QProgressBar *meter(int value,int total,const QString &name) {
    auto *bar = new QProgressBar;
    bar->setAccessibleName(name);
    bar->setRange(0,qMax(1,total));
    bar->setValue(qMin(value,total));
    bar->setTextVisible(false);
    bar->setFixedHeight(6);
    return bar;
}
class SceneImage final : public QWidget {
    QPixmap image;
public:
    explicit SceneImage(const QPixmap &source) : image(source) {
        setFixedHeight(154);
        setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Fixed);
    }
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.fillRect(rect(),palette().base());
        p.setRenderHint(QPainter::SmoothPixmapTransform);
        const auto size = image.size().scaled(this->size(),Qt::KeepAspectRatio);
        p.drawPixmap(QRect(QPoint((width()-size.width())/2,(height()-size.height())/2),size),image);
    }
};
class TaskButton final : public QAbstractButton {
public:
    explicit TaskButton(const Task &task) {
        setAccessibleName(task.name);
        setAccessibleDescription(task.detail);
        setObjectName("Task");
        setFocusPolicy(Qt::StrongFocus);
        setCursor(Qt::PointingHandCursor);
        setAttribute(Qt::WA_StyledBackground);
        setAttribute(Qt::WA_Hover);
        setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Preferred);
        auto *box = new QHBoxLayout(this);
        box->setContentsMargins(10,9,10,9);
        box->setSpacing(12);
        if(task.state!=Action) {
            auto *dot=label(task.state==Done || task.state==Included ? "✓" : task.state==Attention ? "!" : task.state==Optional ? "–" : "",
                            task.state==Done || task.state==Included ? "done" : task.state==Attention ? "attention" : "pending");
            dot->setFixedSize(21,21);
            dot->setAlignment(Qt::AlignCenter);
            box->addWidget(dot);
        }
        auto *lines=new QVBoxLayout;
        lines->setSpacing(3);
        auto *name=label(task.name,"taskName");
        auto *note=label(task.detail);
        name->setWordWrap(true);
        note->setWordWrap(true);
        lines->addWidget(name);
        lines->addWidget(note);
        box->addLayout(lines,1);
        auto *arrow=label("›","arrow");
        box->addWidget(arrow);
        for(auto *child:findChildren<QLabel*>()) child->setAttribute(Qt::WA_TransparentForMouseEvents);
    }
    QSize sizeHint() const override { return layout()->sizeHint(); }
    void paintEvent(QPaintEvent *) override {}
};
}

Workspace::Workspace(QWidget *host,const Model &m) : QWidget(host),priorFocus(QApplication::focusWidget()) {
    setObjectName("ProjectDashboard");
    setFocusPolicy(Qt::StrongFocus);
    setAttribute(Qt::WA_StyledBackground);
    const auto p=palette();
    const auto mix=[](QColor a,QColor b,int amount){
        auto channel=[&](int x,int y){return (x*(100-amount)+y*amount)/100;};
        return QColor(channel(a.red(),b.red()),channel(a.green(),b.green()),channel(a.blue(),b.blue())).name();
    };
    const auto bg=p.window().color(), ink=p.windowText().color(), accent=p.highlight().color();
    const auto border=mix(bg,ink,17), quiet=mix(bg,ink,73);
    setStyleSheet(QString(R"(
        QWidget#ProjectDashboard, QScrollArea#body, QWidget#sheet { background:%1; }
        QFrame#DashboardCard, QFrame#bar { background:%2; border:1px solid %3; border-radius:7px; }
        QFrame#bar { border-radius:0px; }
        QLabel#detail, QLabel#eyebrow { color:%4; }
        QLabel#eyebrow { font-weight:600; letter-spacing:1px; }
        QLabel#heading { font-size:19px; font-weight:600; }
        QLabel#projectName { font-size:25px; font-weight:600; }
        QLabel#taskName, QLabel#amount { font-size:14px; font-weight:600; }
        QLabel#arrow { font-size:21px; color:%4; }
        QLabel#amount { color:%5; }
        QLabel#pending, QLabel#attention, QLabel#done { border-radius:10px; font-weight:bold; }
        QLabel#pending { border:1px solid %4; color:%4; }
        QLabel#done { background:%5; color:%6; }
        QLabel#attention { background:%8; color:%6; }
        QAbstractButton#Task { background:transparent; border:1px solid transparent; border-bottom-color:%3; }
        QAbstractButton#Task:hover, QAbstractButton#Task:focus { background:%7; border-radius:5px; border-color:%5; }
        QToolButton#stage { border:1px solid transparent; background:transparent; padding:9px 12px; text-align:left; }
        QToolButton#stage:hover, QToolButton#stage:focus { border-color:%5; }
        QToolButton#stage:checked { background:%5; border-color:%5; color:%6; font-weight:bold; }
        QProgressBar { border:none; border-radius:3px; background:%3; }
        QProgressBar::chunk { background:%5; border-radius:3px; }
        QProgressBar#over::chunk { background:%8; }
        QPushButton#publish { background:%5; color:%6; border-color:%5; font-weight:bold; }
        QPushButton#publish:hover, QPushButton#publish:focus { border-color:%9; }
        QPushButton#plain { background:transparent; border-color:transparent; color:%5; padding:3px; }
        QPushButton#plain:hover, QPushButton#plain:focus { border-color:%5; }
    )").arg(p.base().color().name(),bg.name(),border,quiet,accent.name(),p.highlightedText().color().name(),
             mix(bg,accent,16),bg.lightness()<128 ? "#ffc37a" : "#973b16",ink.name()));
    auto command=[this](QString text,QIcon icon,Run run,const char *role="action") {
        auto *b=new QPushButton(icon,text);
        b->setObjectName(role);
        b->setCursor(Qt::PointingHandCursor);
        connect(b,&QPushButton::clicked,this,[this,run]{leave(run);});
        return b;
    };
    auto *root=column(this,0,0);
    auto *bar=card();bar->setObjectName("bar");
    auto *head=new QHBoxLayout(bar);
    head->setContentsMargins(21,11,18,11);
    auto *symbol=label("");
    symbol->setPixmap(studio_icons::glyph(Mark::Home).pixmap(23,23));
    head->addWidget(symbol);
    head->addWidget(label("Project Dashboard","heading"));
    head->addStretch();
    head->addWidget(command("Back to editor",studio_icons::glyph(Mark::Return),{}));
    root->addWidget(bar);
    auto *scroll=new QScrollArea;
    scroll->setObjectName("body");
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidgetResizable(true);
    auto *sheet=new QWidget;
    sheet->setObjectName("sheet");
    scroll->setWidget(sheet);
    root->addWidget(scroll,1);
    auto *shell=new QHBoxLayout(sheet);
    shell->setContentsMargins(16,16,16,16);
    auto *paper=new QWidget;
    paper->setMaximumWidth(1400);
    shell->addWidget(paper,1);
    auto *body=column(paper,0,16);
    auto *title=row(body);
    auto *words=new QVBoxLayout;
    words->setSpacing(4);
    auto *name=label(m.title,"projectName");
    name->setWordWrap(true);
    auto *subtitle=label(m.subtitle);
    subtitle->setWordWrap(true);
    words->addWidget(name);words->addWidget(subtitle);
    title->addLayout(words,1);
    if(m.settings) title->addWidget(command("Project Settings…",studio_icons::glyph(Mark::Settings),m.settings));

    grid=new QGridLayout;
    grid->setSpacing(16);
    body->addLayout(grid);
    body->addStretch();
    // Only one navigation control joins the grid at a time. Own both
    // even if the workspace never crosses the narrow breakpoint.
    rail=card();
    rail->setParent(paper);
    auto *nav=column(rail,10,4);
    auto *group=new QButtonGroup(this);
    auto *choice=new QComboBox(paper);
    choice->setAccessibleName("Workflow stage");
    picker=choice;
    pages=new QWidget;
    auto *stages=column(pages,0,0);
    for(int i=0;i<m.pages.size();++i) {
        const auto &page=m.pages[i];
        auto *button=new QToolButton;
        button->setObjectName("stage");
        button->setText(page.name);
        choice->addItem(studio_icons::glyph(page.icon),page.name);
        button->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        button->setIcon(studio_icons::glyph(page.icon));
        button->setIconSize({19,19});
        button->setCursor(Qt::PointingHandCursor);
        button->setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Fixed);
        button->setCheckable(true);
        group->addButton(button,i);
        nav->addWidget(button);
        if(i==0) {
            button->setChecked(true);
            nav->addSpacing(14);
            auto *caption=label("WORKFLOW","eyebrow");
            caption->setMargin(6);nav->addWidget(caption);
        }
        auto *box=card();
        auto *list=column(box,16,4);
        auto *top=row(list);
        top->addWidget(label(page.heading,"heading"));
        top->addStretch();
        int done=0,total=0;
        for(const auto &item:page.tasks) {
            done+=item.state==Done;
            total+=item.state==Done || item.state==Pending || item.state==Attention;
        }
        if(total) {
            top->addWidget(label(QString("%1 / %2").arg(done).arg(total),"amount"));
            list->addSpacing(6);
            list->addWidget(meter(done,total,page.heading));
        }
        auto *note=label(page.description);
        note->setWordWrap(true);
        list->addSpacing(6);
        list->addWidget(note);
        list->addSpacing(6);
        for(const auto &task:page.tasks) {
            auto *b=new TaskButton(task);
            b->setEnabled(bool(task.run));
            connect(b,&QAbstractButton::clicked,this,[this,run=task.run]{leave(run);});
            list->addWidget(b);
        }
        list->addStretch();
        stages->addWidget(box);
        box->setVisible(i==0);
    }
    nav->addStretch();
    connect(group,&QButtonGroup::idClicked,choice,&QComboBox::setCurrentIndex);
    connect(choice,&QComboBox::currentIndexChanged,this,[=](int index){
        group->button(index)->setChecked(true);
        for(int i=0;i<stages->count();++i) stages->itemAt(i)->widget()->setVisible(i==index);
        scroll->ensureVisible(0,0);
    });
    summary=card();
    auto *side=column(summary,15,9);
    side->addWidget(label("CURRENT SCENE","eyebrow"));
    if(!m.preview.isNull()) side->addWidget(new SceneImage(m.preview));
    auto *sceneName=label(m.scene,"taskName");
    sceneName->setWordWrap(true);
    side->addWidget(sceneName);
    auto *display=label(m.target+" · "+m.screen);
    display->setWordWrap(true);
    side->addWidget(display);
    side->addSpacing(9);
    auto *hardware=row(side);
    hardware->addWidget(label("HARDWARE BUDGET","eyebrow"));
    hardware->addStretch();
    hardware->addWidget(command("Details",{},m.budget,"plain"));
    if(m.peak>=0) {
        side->addWidget(label(QString("%1 / 176 KiB").arg(m.peak/1024.,0,'f',1),"amount"));
        auto *bar=meter(int(qMin<qint64>(m.peak,176*1024)),176*1024,"Estimated startup peak");
        if(m.peak>=176*1024) bar->setObjectName("over");
        side->addWidget(bar);
        auto *note=label(m.peak>=176*1024 ? "Over the PicoCalc reference budget" : "Startup estimate · PicoCalc reference");
        note->setWordWrap(true);
        side->addWidget(note);
    } else {
        side->addWidget(label(m.mapSize,"amount"));
        auto *note=label("Run Check for compatibility.");
        note->setWordWrap(true);
        side->addWidget(note);
    }
    side->addSpacing(10);
    side->addWidget(label("GAME CONTENT","eyebrow"));
    for(const auto &stat:m.counts) {
        auto *line=row(side);
        line->addWidget(label(stat.first));line->addStretch();line->addWidget(label(stat.second,"taskName"));
    }
    side->addStretch();
    auto *foot=card();foot->setObjectName("bar");
    auto *buttons=new QGridLayout(foot);
    buttons->setContentsMargins(16,10,16,10);
    buttons->setColumnStretch(0,1);
    auto *state=label(m.saveState);
    state->setWordWrap(true);
    saveState=state;
    buttons->addWidget(state,0,0);
    if(m.save) buttons->addWidget(command("Save",author::icon(author::Icon::Save),m.save),0,1);
    if(m.play) buttons->addWidget(command("Play Game  F9",author::icon(author::Icon::Play),m.play),0,2);
    buttons->addWidget(command("Check  F8",studio_icons::glyph(Mark::Check),m.check),0,3);
    buttons->addWidget(command("Package Game…",{},m.package,"publish"),0,4);
    root->addWidget(foot);
    setGeometry(host->rect());
    show();raise();setFocus();
    qApp->installEventFilter(this);
}

void Workspace::resizeEvent(QResizeEvent *event) {
    QWidget::resizeEvent(event);
    const int next=width()>=1020 ? 3 : width()>=700 ? 2 : 1;
    saveState->setVisible(width()>=680);
    if(next==columns) return;
    columns=next;
    for(auto *widget:{rail,picker,pages,summary}) grid->removeWidget(widget);
    rail->setFixedWidth(183);
    rail->setVisible(columns!=1);
    picker->setVisible(columns==1);
    summary->setMaximumWidth(columns==3 ? 302 : QWIDGETSIZE_MAX);
    grid->addWidget(columns==1 ? picker : rail,0,0,Qt::AlignTop);
    grid->addWidget(pages,columns==1 ? 1 : 0,columns==1 ? 0 : 1,Qt::AlignTop);
    grid->addWidget(summary,columns==3 ? 0 : columns==1 ? 2 : 1,columns==3 ? 2 : columns==1 ? 0 : 1,Qt::AlignTop);
    grid->setColumnStretch(0,columns==1 ? 1 : 0);
    grid->setColumnStretch(1,columns==1 ? 0 : 2);
    grid->setColumnStretch(2,columns==3 ? 1 : 0);
}
bool Workspace::eventFilter(QObject *object,QEvent *event) {
    if(object==parentWidget() && event->type()==QEvent::Resize) setGeometry(parentWidget()->rect());
    if(!isVisible() || QApplication::activeWindow()!=window() || QApplication::activePopupWidget()) return false;
    if((event->type()==QEvent::ShortcutOverride || event->type()==QEvent::KeyPress)
       && static_cast<QKeyEvent*>(event)->key()==Qt::Key_Escape) {
        event->accept();
        if(event->type()==QEvent::KeyPress) leave();
        return true;
    }
    // Restore the editor before running its normal menu shortcuts (F5, F8, F9, Save).
    if(event->type()==QEvent::Shortcut && object->objectName()!="DashboardAction") leave();
    return false;
}
void Workspace::leave(Run run) {
    qApp->removeEventFilter(this);
    hide();
    deleteLater();
    if(priorFocus && priorFocus->isVisible()) priorFocus->setFocus();
    if(run) run();
}
}
