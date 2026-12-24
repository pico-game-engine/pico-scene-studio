#pragma once
#include "studio_icons.hpp"
#include <QDialog>
#include <QTimer>
#include <QLabel>
#include <QProgressBar>
#include <QPushButton>
#include <QVBoxLayout>
#include <functional>

struct TourStep {
    QString title,instruction,button;
    std::function<void()> launch;
};

// The walkthrough stays beside the editor. Navigation never edits the project
// or starts a device transfer. Each tool uses its usual editor command.
class FirstGame final : public QDialog {
    QVector<TourStep> steps;
    int index=0;
    QLabel *title=new QLabel,*instructions=new QLabel;
    QPushButton *launch=new QPushButton,*next=new QPushButton,*previous=new QPushButton("Back");
    QProgressBar *progress=new QProgressBar;
    QLabel *feedback=new QLabel;
    void check() {
        if(complete)feedback->setText(complete(index)?"✓ Step detected. Continue when ready.":"In progress · Next skips this step.");
    }
    void showStep() {
        const auto &step=steps[index];
        check();progress->setValue(index+1);
        title->setText(QString("%1 / %2    ").arg(index+1).arg(steps.size())+step.title);
        instructions->setText(step.instruction);
        launch->setIcon(studio_icons::commandIcon(step.button));
        launch->setText(step.button);
        previous->setEnabled(index>0);
        next->setText(index+1==steps.size()?"Finish":"Next");
        next->setIcon(studio_icons::commandIcon(next->text()));
    }
public:
    void selectStep(int number) {
        if(number<1 || number>steps.size()) return;
        index=number-1;
        showStep();
    }
    std::function<bool(int)> complete;
    FirstGame(QWidget *parent,QVector<TourStep> steps):QDialog(parent,Qt::Tool),steps(std::move(steps)) {
        setWindowTitle("First game walkthrough");
        setObjectName("FirstGameTour");
        setAttribute(Qt::WA_DeleteOnClose);
        setFixedWidth(360);
        auto *layout=new QVBoxLayout(this);
        layout->setContentsMargins(16,16,16,16);layout->setSpacing(10);
        auto font=title->font();font.setBold(true);title->setFont(font);
        progress->setRange(0,this->steps.size());progress->setTextVisible(false);progress->setFixedHeight(5);
        instructions->setWordWrap(true);instructions->setMinimumHeight(85);
        layout->addWidget(title);layout->addWidget(progress);layout->addWidget(instructions);
        layout->addWidget(feedback);
        auto *poll=new QTimer(this);connect(poll,&QTimer::timeout,this,[this]{check();});poll->start(300);
        layout->addWidget(launch);
        auto *nav=new QHBoxLayout;layout->addLayout(nav);
        nav->addWidget(previous);nav->addStretch();nav->addWidget(next);
        connect(launch,&QPushButton::clicked,this,[this]{auto run=this->steps[index].launch;run();});
        connect(previous,&QPushButton::clicked,this,[this]{--index;showStep();});
        connect(next,&QPushButton::clicked,this,[this]{
            if(index+1==this->steps.size()) {accept();return;}
            ++index;showStep();
        });
        showStep();
    }
};
