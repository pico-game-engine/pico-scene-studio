#include "score_editor.hpp"
#include "score.hpp"
#include "item_shortcuts.hpp"
#include "play_media.hpp"
#include <QCheckBox>
#include "draft_input.hpp"
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QScrollArea>
#include <QSpinBox>
#include <QVBoxLayout>

namespace score {
namespace {
using Obj=QJsonObject;
using Arr=QJsonArray;

class Timeline final : public QWidget {
    Obj state;
    const bool looping;
    QList<Obj> past,future;
    TrackPlayer player;
    QListWidget *patterns=new QListWidget,*timeline=new QListWidget,*notes=new QListWidget;
    QLineEdit *title=new QLineEdit;
    QSpinBox *tempo,*first,*last,*hz,*ticks,*grid,*shift,*cursor;
    QCheckBox *tie=new QCheckBox("Tie");
    QLabel *report=new QLabel;
    QPushButton *undo,*redo,*apply,*once=nullptr;
    Obj source() const {return state.value("source").toObject();}
    Obj doc() const {return source()["arrangement"].toObject();}
    Arr rows() const {return doc()["patterns"].toArray();}
    Arr order() const {return doc()["order"].toArray();}
    int pattern() const {return patterns->currentRow();}
    void message(const QString &s) {report->setText(s);report->setToolTip(s);}
    void summary() {
        if(looping && !state["loopAudible"].toBool() && state["audible"].toBool()) {
            message(once?"Add a note inside the loop or use Play once & save.":"Add a note inside the loop.");
            return;
        }
        message(QString("%1 / 256 events   ·   %2 / 4096 bytes   ·   %3 s   ·   %4 BPM   ·   Loop ticks %5–%6")
            .arg(state["events"].toInt()).arg(state["bytes"].toInt()).arg(state["durationMs"].toInt()/1000.,0,'f',3)
            .arg(60000000./doc()["tempoUs"].toInt(),0,'f',2).arg(state["loopStartTick"].toInt()).arg(state["loopEndTick"].toInt()));
    }
    void showNotes(int event=0) {
        const QSignalBlocker block(notes);
        notes->clear();
        if(pattern()<0) return;
        int time=0;
        for(auto v:rows()[pattern()].toObject()["events"].toArray()) {
            auto f=v.toArray();
            auto pitch=f[0]==0?QString("Rest"):QString("%1 Hz%2").arg(f[0].toInt()).arg(f[2].toBool()?"  tied":"");
            auto *item=new QListWidgetItem(QString("%1    ·    %2    ·    %3 ticks").arg(time).arg(pitch).arg(f[1].toInt()),notes);
            item->setData(Qt::UserRole,time);
            time+=f[1].toInt();
        }
        notes->setCurrentRow(qBound(0,event,notes->count()-1));
        selectNote();
    }
    void selectNote() {
        int i=notes->currentRow();
        if(i<0 || pattern()<0) return;
        auto f=rows()[pattern()].toObject()["events"].toArray()[i].toArray();
        hz->setValue(f[0].toInt());ticks->setValue(f[1].toInt());tie->setChecked(f[2].toBool());
        if(timeline->currentItem() && order()[timeline->currentRow()]==pattern())
            cursor->setValue(timeline->currentItem()->data(Qt::UserRole).toInt()+notes->item(i)->data(Qt::UserRole).toInt());
        summary();
    }
    void refresh(int p,int slot,int event) {
        player.stop();
        QSignalBlocker a(patterns),b(timeline);
        patterns->clear();timeline->clear();
        title->setText(state["clip"].toString().section('|',0,0));
        tempo->setValue(doc()["tempoUs"].toInt());
        auto seq=order(),list=rows();
        first->setMaximum(seq.size());last->setMaximum(seq.size());
        first->setValue(doc()["loopStart"].toInt()+1);last->setValue(doc()["loopEnd"].toInt());
        cursor->setMaximum(state["ticks"].toInt()-1);
        for(int i=0;i<list.size();++i) {
            auto item=list[i].toObject();
            patterns->addItem(item["name"].toString());
            patterns->item(i)->setToolTip(QString("%1 timeline uses · Edits affect every use").arg(seq.toVariantList().count(i)));
        }
        int tick=0;
        for(int i=0;i<seq.size();++i) {
            auto item=list[seq[i].toInt()].toObject();
            const auto part=i+1<first->value()?"Intro":i+1<=last->value()?"Loop":"Tail";
            auto *row=new QListWidgetItem(QString("%1   %2   ·   %3    [%4]").arg(i+1).arg(item["name"].toString()).arg(part).arg(tick),timeline);
            row->setData(Qt::UserRole,tick);
            for(auto v:item["events"].toArray())tick+=v.toArray()[1].toInt();
        }
        timeline->setCurrentRow(qBound(0,slot,timeline->count()-1));
        patterns->setCurrentRow(qBound(0,p,patterns->count()-1));
        showNotes(event);
        undo->setEnabled(!past.isEmpty());redo->setEnabled(!future.isEmpty());
        const bool silentLoop=looping && !state["loopAudible"].toBool();
        apply->setEnabled(state["audible"].toBool() && !silentLoop);
        apply->setToolTip(silentLoop?"Add a note inside the loop.":QString());
        if(once) once->setEnabled(state["audible"].toBool());
        summary();
    }
    void history(bool back) {
        auto &src=back?past:future;
        if(src.isEmpty())return;
        (back?future:past)<<state;
        state=src.takeLast();refresh(pattern(),timeline->currentRow(),notes->currentRow());
    }
    bool change(Obj edit) {
        const auto next=command({{"name",title->text()},{"source",source()},{"edit",edit}});
        if(next.contains("error")) {message(next["error"].toString());return false;}
        if(next==state) return true;
        const auto op=edit["operation"].toString();
        int id=pattern(),pos=timeline->currentRow(),event=notes->currentRow();
        if(op=="addPattern" || op=="duplicate") {id=patterns->count();event=0;}
        if(op=="place") pos=edit["position"].toInt();
        if(op=="move") pos=edit["to"].toInt();
        if(op=="insert") event=edit["index"].toInt();
        past<<state;if(past.size()>50)past.removeFirst();
        future.clear();state=next;refresh(id,pos,event);
        return true;
    }
    void patternCommand(const QString &op) {
        const int id=pattern();
        Obj edit{{"operation",op},{"pattern",id}};
        if(op=="place") edit["position"]=timeline->currentRow()+1;
        if(op=="addPattern" || op=="duplicate" || op=="rename") {
            draft_input::text(this,"Pattern name","Name",
                op=="addPattern"?"":patterns->currentItem()->text()+(op=="duplicate"?" copy":""),
                [this,id,edit,original=state](QString name) mutable ->QString{
                    if(state!=original || pattern()!=id)return "Pattern changed. Reopen the command.";
                    edit["label"]=name;
                    if(!change(edit))return "Check the pattern name and length.";
                    return {};
                });
            return;
        }
        change(edit);
    }
    void positionCommand(const QString &op,int delta=0) {
        const int i=timeline->currentRow();
        change({{"operation",op},{"position",i},{"to",i+delta}});
    }
    void editNotes(const QString &op) {
        const auto selected=notes->selectedItems();
        if(selected.isEmpty()) return;
        int index=notes->count();
        for(auto *item:selected) index=qMin(index,notes->row(item));
        const int n=selected.size();
        if(op=="insert") index+=n;
        change({{"operation",op},{"pattern",pattern()},{"index",index},{"count",n},
                {"hz",hz->value()},{"ticks",ticks->value()},{"tie",tie->isChecked()},
                {"grid",grid->value()},{"semitones",shift->value()}});
    }
    void hideEvent(QHideEvent *) override {player.stop();}
public:
    Obj draft() {return change({})?state:Obj{};}
    void stopPreview() {player.stop();}
    Timeline(Obj data,QString label,bool looping,bool allowOnce,Publish publish,std::function<void()> cancel,std::function<void(Obj)> midi,Share share)
        :state(data),looping(looping) {
        setObjectName("SongTimeline");
        auto *box=new QVBoxLayout(this);
        box->setContentsMargins(4,3,4,3);box->setSpacing(3);
        auto line=[](QBoxLayout *box) {
            auto *l=new QHBoxLayout;l->setSpacing(4);box->addLayout(l);return l;
        };
        auto button=[this](QBoxLayout *row,QString text,auto run) {
            auto *b=new QPushButton(text);
            b->setAutoDefault(false);row->addWidget(b);
            connect(b,&QPushButton::clicked,this,run);return b;
        };
        auto number=[](QBoxLayout *row,QString text,int low,int high,int initial) {
            auto *l=new QLabel(text);auto *s=new QSpinBox;
            s->setAccessibleName(text);s->setRange(low,high);s->setValue(initial);s->setKeyboardTracking(false);
            l->setBuddy(s);row->addWidget(l);row->addWidget(s);return s;
        };
        auto *top=line(box);
        top->addWidget(new QLabel("Song"));top->addWidget(title,1);
        title->setAccessibleName("Song name");title->setMaxLength(20);title->setMinimumWidth(75);
        tempo=number(top,"µs/beat",150000,8000000,500000);
        button(top,"Set tempo",[this]{change({{"operation","tempo"},{"tempoUs",tempo->value()}});});
        undo=button(top,"Undo",[this]{history(true);});redo=button(top,"Redo",[this]{history(false);});
        cursor=number(top,"Cursor tick",0,576000,0);
        button(top,"Play here",[this]{summary();player.preview(state["clip"].toString(),"studio",cursor->value());})
            ->setToolTip("Audition from the cursor through the tail, once.");
        button(top,"Stop",[this]{player.stop();});
        auto *body=line(box);
        auto column=[body](QString label,QListWidget *view,int stretch) {
            auto *col=new QVBoxLayout;col->setSpacing(2);body->addLayout(col,stretch);
            col->addWidget(new QLabel(label));col->addWidget(view,1);
            view->setAccessibleName(label);view->setMinimumSize(125,68);
            view->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Ignored);
            return col;
        };
        patterns->setObjectName("SongPatterns");timeline->setObjectName("SongOrder");notes->setObjectName("SongEvents");
        auto *library=column("Patterns",patterns,3);
        auto *p=line(library);
        button(p,"Add",[this]{patternCommand("addPattern");});
        button(p,"Duplicate",[this]{patternCommand("duplicate");});
        p=line(library);
        button(p,"Rename",[this]{patternCommand("rename");});
        button(p,"Remove pattern",[this]{patternCommand("removePattern");})->setToolTip("Remove all timeline uses first.");
        auto *track=column("Timeline · start tick",timeline,4);
        auto *t=line(track);
        button(t,"Place",[this]{patternCommand("place");})->setToolTip("Insert the selected pattern after the selected position.");
        button(t,"Earlier",[this]{positionCommand("move",-1);});
        button(t,"Later",[this]{positionCommand("move",1);});
        button(t,"Remove use",[this]{positionCommand("removeUse");});
        t=line(track);
        first=number(t,"Loop",1,64,1);last=number(t,"through",1,64,1);
        button(t,"Set loop",[this]{change({{"operation","markers"},{"loopStart",first->value()-1},{"loopEnd",last->value()}});})
            ->setToolTip("First and last positions included. Earlier entries play once. Play once includes the tail.");
        auto *events=column("Events · 480 ticks per beat",notes,4);
        notes->setSelectionMode(QAbstractItemView::ContiguousSelection);
        auto *e=line(events);
        hz=number(e,"Hz",0,5000,440);hz->setSpecialValueText("Rest");
        ticks=number(e,"Ticks",1,576000,480);
        e->addWidget(tie);tie->setToolTip("Continue the previous pitch without a new attack.");
        e=line(events);
        button(e,"Insert after",[this]{editNotes("insert");});
        button(e,"Set selected",[this]{editNotes("set");});
        button(e,"Remove events",[this]{editNotes("remove");});
        connect(patterns,&QListWidget::currentRowChanged,this,[this]{showNotes();});
        connect(timeline,&QListWidget::currentRowChanged,this,[this](int i){
            if(i<0)return;
            patterns->setCurrentRow(order()[i].toInt());
            showNotes();
        });
        connect(notes,&QListWidget::currentRowChanged,this,[this]{selectNote();});
        itemShortcuts(patterns,[this](auto add,auto *){
            add("Edit pattern",[this]{notes->setFocus();});
            add("Duplicate pattern…",[this]{patternCommand("duplicate");});
            add("Place on timeline",[this]{patternCommand("place");});
            add("Remove pattern",[this]{patternCommand("removePattern");});
        });
        itemShortcuts(timeline,[this](auto add,auto *){
            add("Edit this pattern",[this]{patterns->setCurrentRow(order()[timeline->currentRow()].toInt());notes->setFocus();});
            add("Remove use",[this]{positionCommand("removeUse");});
        });
        itemShortcuts(notes,[this](auto add,auto *item){
            notes->setCurrentItem(item,QItemSelectionModel::ClearAndSelect);
            add("Edit event",[this]{selectNote();hz->setFocus();});
            add("Remove event",[this]{editNotes("remove");});
        });
        auto *options=line(box);
        grid=number(options,"Snap ticks",1,7680,120);
        button(options,"Quantize selection",[this]{editNotes("quantize");});
        shift=number(options,"Semitones",-48,48,1);
        button(options,"Transpose selection",[this]{editNotes("transpose");});
        options->addStretch();
        if(source().contains("midi"))button(options,"Open source MIDI",[this,midi]{midi(source()["midi"].toObject());});
        if(share)button(options,"Shared clips…",[this,share]{
            if(change({}))share(state["clip"].toString(),source());
        });
        auto *steps=line(box);
        button(steps,"Repeat selection",[this]{editNotes("repeat");})->setToolTip("Insert a second copy after the selected events.");
        button(steps,"Arpeggio",[this]{editNotes("arpeggio");})->setToolTip("Divide each note into three steps using the Semitones interval (±1–12).");
        button(steps,"Vary pitch",[this]{editNotes("vary");})->setToolTip("Shift the selected notes within the Semitones range (1–12). Rests stay silent.");
        steps->addStretch();
        auto *bottom=line(box);
        report->setWordWrap(true);report->setTextFormat(Qt::PlainText);
        report->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);bottom->addWidget(report,1);
        auto save=[this,publish](bool single){
            if(!change({}))return;
            auto issue=publish(state["clip"].toString(),source(),single);
            message(issue.isEmpty()?"Scene saved":issue);
        };
        if(allowOnce)once=button(bottom,"Play once && save",[save]{save(true);});
        auto *close=button(bottom,"Cancel",cancel);
        apply=button(bottom,label,[save]{save(false);});
        apply->setObjectName("PublishArrangement");
        for(auto pair:{qMakePair(QKeySequence(QKeySequence::Undo),undo),qMakePair(QKeySequence(QKeySequence::Redo),redo),qMakePair(QKeySequence(Qt::Key_Escape),close)}) {
            auto *key=new QShortcut(pair.first,this);
            key->setContext(Qt::WidgetWithChildrenShortcut);
            connect(key,&QShortcut::activated,pair.second,&QPushButton::click);
        }
        refresh(0,0,0);
    }
};
}

QWidget *editor(Obj data,QString label,bool looping,bool allowOnce,Publish publish,std::function<void()> cancel,std::function<void(Obj)> midi,Share share) {
    auto *page=new QScrollArea;
    page->setWidgetResizable(true);
    page->setFrameShape(QFrame::NoFrame);
    page->setWidget(new Timeline(data,label,looping,allowOnce,publish,cancel,midi,share));
    return page;
}
QJsonObject draft(QWidget *page) {
    return static_cast<Timeline*>(static_cast<QScrollArea*>(page)->widget())->draft();
}
void stopPreview(QWidget *page) {
    static_cast<Timeline*>(static_cast<QScrollArea*>(page)->widget())->stopPreview();
}
}
