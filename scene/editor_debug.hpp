#pragma once
#include <QScrollBar>
void Editor::setupDebug(QWidget *inspector,QVBoxLayout *layout) {
    inspector->resize(520,645);
    auto *media=new QLabel;media->setWordWrap(true);media->setTextFormat(Qt::PlainText);layout->addWidget(media);
    auto *watches=new QLineEdit;
    watches->setPlaceholderText("Pin counters by name, separated by commas");
    watches->setText(QSettings("PicoGameEngine","SceneStudio").value("play/watches").toString());
    auto *values=new QLabel;values->setWordWrap(true);values->setTextFormat(Qt::PlainText);
    auto *log=new QPlainTextEdit;log->setReadOnly(true);log->setMaximumBlockCount(120);
    log->setPlaceholderText("Execution history · newest first");
    log->setObjectName("ExecutionHistory");
    layout->addWidget(watches);layout->addWidget(values);layout->addWidget(log,1);
    connect(watches,&QLineEdit::editingFinished,inspector,[watches] {
        QSettings("PicoGameEngine","SceneStudio").setValue("play/watches",watches->text());
    });
    auto *poll=new QTimer(inspector);
    connect(poll,&QTimer::timeout,inspector,[this,watches,values,log,inspector,media] {
        if(!inspector->isVisible())return;
        media->setText(GpuRaster::instance().status()+"\n"+TrackPlayer::status());
        auto *state=tileWorkspace?tileWorkspace->liveState():playView()->liveState();
        if(!state) { values->setText("Stopped · previous execution history retained");return; }
        QStringList pinned;
        for(auto name:watches->text().split(',',Qt::SkipEmptyParts)) {
            name=name.trimmed();
            pinned<<name+" = "+(state->counters.contains(name)?QString::number(state->counters[name]):"unset");
        }
        values->setText(pinned.isEmpty()?"Execution history · newest first":pinned.join("   ·   "));
        const auto text=state->executionLog.join('\n');
        if(text!=log->toPlainText() && !log->textCursor().hasSelection()) {
            auto pos=log->verticalScrollBar()->value();log->setPlainText(text);log->verticalScrollBar()->setValue(pos);
        }
    });
    poll->start(200);
}
