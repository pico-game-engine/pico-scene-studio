#pragma once
#include "cutscene.hpp"
#include "viewport.hpp"
#include "tile_workspace.hpp"
#include "node_graph.hpp"
#include <QContextMenuEvent>
#include <QDialog>
#include <QDialogButtonBox>
#include <QComboBox>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPushButton>
#include <QSlider>
#include <QSpinBox>
#include <QTableWidget>
#include <QTimer>
#include <QVBoxLayout>

namespace studio_nodes {
class SequenceTable final : public QTableWidget {
public:
    SequenceTable():QTableWidget(0,8) {}
    std::function<void()> removeFrame;
    void frameMenu(int row,const QPoint &pos) {
        if(row<0 || row>=rowCount()) return;
        setCurrentCell(row,0);
        QMenu menu(this);
        auto *edit=menu.addAction("Edit time");
        auto *remove=menu.addAction("Remove frame");
        const auto *choice=menu.exec(pos);
        if(choice==edit) editItem(item(row,0));
        if(choice==remove) removeFrame();
    }
    void contextMenuEvent(QContextMenuEvent *event) override {
        if(event->reason()==QContextMenuEvent::Keyboard)
            frameMenu(currentRow(),viewport()->mapToGlobal(visualRect(currentIndex()).center()));
        else frameMenu(rowAt(event->pos().y()),event->globalPos());
        event->accept();
    }
    void keyPressEvent(QKeyEvent *event) override {
        if(event->key()==Qt::Key_Menu || (event->key()==Qt::Key_F10 && event->modifiers()==Qt::ShiftModifier))
            frameMenu(currentRow(),viewport()->mapToGlobal(visualRect(currentIndex()).center()));
        else QTableWidget::keyPressEvent(event);
    }
};

inline void cutsceneDialog(QWidget *parent,const Scene &scene,const Library &library,
        const logic::Graph &graph,const QString &value,const std::function<QString(QString)> &propName,
        const std::function<void(QString)> &apply) {
    const auto source=cutscene::read(value);
    Scene copy=scene;
    QDialog d(parent);
    d.setObjectName("CutsceneEditor");
    d.setWindowTitle("Edit cutscene");
    d.resize(790,618);
    QVBoxLayout layout(&d);
    QHBoxLayout header;
    layout.addLayout(&header);
    QLineEdit name(source["name"].toString());
    name.setObjectName("SequenceName");name.setMaxLength(13);
    QSpinBox length;
    length.setAccessibleName("Duration in milliseconds");
    length.setRange(1,60000);length.setValue(source["duration"].toInt(1500));
    header.addWidget(new QLabel("Name"));header.addWidget(&name);
    header.addWidget(new QLabel("Duration (ms)"));header.addWidget(&length);
    Preview view(copy,library);
    view.setAttribute(Qt::WA_TransparentForMouseEvents);
    view.setFocusPolicy(Qt::NoFocus);
    auto *tiles=copy.tiles?tileCutPreview(*copy.tiles,&d):nullptr;
    if(tiles) {
        tiles->setAttribute(Qt::WA_TransparentForMouseEvents);
        tiles->setFocusPolicy(Qt::NoFocus);
        layout.addWidget(tiles,2);
    } else layout.addWidget(&view,2);
    QLabel line;
    line.setTextFormat(Qt::PlainText);
    line.setAlignment(Qt::AlignCenter);
    layout.addWidget(&line);
    QHBoxLayout transport;
    layout.addLayout(&transport);
    QPushButton play("Play from here"),stop("Stop");
    QSlider scrub(Qt::Horizontal);
    scrub.setObjectName("SequenceTime");scrub.setAccessibleName("Sequence time in milliseconds");
    scrub.setRange(0,length.value());
    QLabel time;
    transport.addWidget(&play);transport.addWidget(&stop);transport.addWidget(&scrub,1);transport.addWidget(&time);
    SequenceTable table;
    table.setObjectName("SequenceFrames");
    table.setHorizontalHeaderLabels({"ms","Track","X","Z","Height","Yaw (°)","Scale","Line or clip"});
    if(tiles) {
        table.horizontalHeaderItem(3)->setText("Y");
        for(int col=4;col<7;++col) table.hideColumn(col);
    }
    table.setSelectionBehavior(QAbstractItemView::SelectRows);
    table.setSelectionMode(QAbstractItemView::SingleSelection);
    table.setMinimumHeight(138);
    table.setColumnWidth(0,65);table.setColumnWidth(1,162);
    for(int col=2;col<7;++col) table.setColumnWidth(col,61);
    table.horizontalHeader()->setStretchLastSection(true);
    table.setColumnWidth(7,155);
    table.setToolTip("Double-click or press F2 to edit. Camera poses are absolute. Prop poses are offsets from the original pose.");
    layout.addWidget(&table,1);
    QHBoxLayout buttons;
    layout.addLayout(&buttons);
    QComboBox target;
    target.setAccessibleName("Track for new frame");
    target.setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    target.addItem("Camera","camera");
    if(tiles) target.addItem("Player","player");
    for(int i=0;i<scene.objects.size();++i) if(scene.canOpen(-1,i)) {
        auto id=scene.objects[i].id.toString(QUuid::WithoutBraces);
        target.addItem(propName(id),id);
    }
    target.addItem("Dialogue","message");target.addItem("Music","music");target.addItem("Sound FX","sound");
    QPushButton add("Add frame"),remove("Remove frame");
    buttons.addWidget(&target,1);buttons.addWidget(&add);buttons.addWidget(&remove);
    QLabel status;
    status.setWordWrap(true);
    layout.addWidget(&status);
    QDialogButtonBox actions(QDialogButtonBox::Apply|QDialogButtonBox::Cancel);
    layout.addWidget(&actions);
    std::function<void()> changed;
    auto append=[&](QJsonArray row) {
        QSignalBlocker block(&table);
        int r=table.rowCount();
        table.insertRow(r);
        const auto kind=row.at(1).toString();
        int match=target.findData(kind);
        for(int j=0;j<8;++j) {
            auto *cell=new QTableWidgetItem;
            if(j==0) cell->setText(QString::number(row.at(0).toInt()));
            else if(j==1) {
                cell->setText(match<0?"Missing prop":target.itemText(match));cell->setData(Qt::UserRole,kind);
                cell->setFlags(cell->flags() & ~Qt::ItemIsEditable);
            } else if(!cutscene::cue(kind) && j<7) cell->setText(QString::number(row.at(j).toDouble(),'g',15));
            else if(j==7 && kind=="message") cell->setText(row.at(2).toString());
            else cell->setFlags(Qt::NoItemFlags);
            table.setItem(r,j,cell);
        }
        if(kind=="music" || kind=="sound") {
            auto *box=new QComboBox;
            box->setAccessibleName(kind=="music"?"Music clip":"Sound FX clip");
            box->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
            box->addItem("Choose clip…","");
            int index=0;
            for(const auto &n:graph) {
                ++index;
                if(!(kind=="sound"?logic::effectClip(n.op):logic::musicClip(n.op)) ||
                   n.value.isEmpty() || n.value.startsWith("arg.") || box->findData(n.value)>=0) continue;
                box->addItem(n.value.section('|',0,0)+QString(" · node %1").arg(index),n.value);
            }
            const auto prior=row.at(2).toString();
            if(box->findData(prior)<0) box->addItem(prior.section('|',0,0)+" · saved copy",prior);
            box->setCurrentIndex(box->findData(prior));
            box->setToolTip("Copies the selected scene clip. Edit its source from the original audio node.");
            table.setCellWidget(r,7,box);
            QObject::connect(box,&QComboBox::currentIndexChanged,&table,[&changed]{changed();});
        }
        table.setCurrentCell(r,0);
    };
    for(auto entry:source["frames"].toArray()) append(entry.toArray());
    auto data=[&] {
        QJsonArray rows;
        for(int r=0;r<table.rowCount();++r) {
            auto kind=table.item(r,1)->data(Qt::UserRole).toString();
            bool ok;
            int at=table.item(r,0)->text().toInt(&ok);
            QJsonArray row{ok?at:-1,kind};
            if(auto *box=qobject_cast<QComboBox*>(table.cellWidget(r,7))) row.append(box->currentData().toString());
            else if(kind=="message") row.append(table.item(r,7)->text());
            else for(int c=2;c<7;++c) {
                double field=table.item(r,c)->text().toDouble(&ok);
                row.append(ok?QJsonValue(field):QJsonValue());
            }
            rows.append(row);
        }
        return QJsonObject{{"name",name.text()},{"duration",length.value()},{"frames",rows}};
    };
    auto validate=[&](const QJsonObject &draft) {
        QJsonArray rows{QJsonArray{"start","always","","cutscene",cutscene::write(draft)}};
        auto issue=validateRules(rows,tiles?GameKind::Tiles:GameKind::Room);
        return issue.isEmpty()?scene.checkTargets(rows):issue;
    };
    QTimer timer;
    QElapsedTimer clock;
    int origin=0,previous=-1;
    TrackPlayer player;
    PlayState mix;
    auto halt=[&]{timer.stop();player.stop();mix=PlayState();};
    auto sample=[&] {
        const auto draft=data();
        const auto issue=validate(draft);
        const int at=scrub.value();
        time.setText(QString("%1 ms").arg(at));
        status.setText(issue.isEmpty()?"On signal "+name.text()+"Done · "+name.text()+"Skipped is 1 after Enter skips.":issue);
        if(!issue.isEmpty()) {halt();return;}
        if(tiles) scrubTileCut(tiles,draft,at);
        else {
            copy=scene;
            view.scrubCut(copy,scene,draft,at);
        }
        line.clear();
        const cutscene::Plan plan(draft);
        if(timer.isActive()) mix.advance(qMax(0,at-previous),[](const QString &){});
        for(const auto &cue:plan.cues) {
            const int tick=cue[0].toInt();
            if(tick>at) break;
            if(cue[1]=="message") {
                if(at-tick<2500) line.setText(cue[2].toString());
            } else if(timer.isActive() && tick>previous) {
                if(cue[1]=="music") mix.startMusic(cue[2].toString());
                else mix.requestEffect(cue[2].toString(),false);
            }
        }
        if(timer.isActive()) player.sync(mix);
        previous=at;
    };
    QObject::connect(&length,&QSpinBox::valueChanged,&scrub,&QSlider::setMaximum);
    QObject::connect(&scrub,&QSlider::sliderPressed,&d,halt);
    QObject::connect(&scrub,&QSlider::valueChanged,&d,sample);
    QObject::connect(&play,&QPushButton::clicked,&d,[&]{
        halt();
        if(scrub.value()==length.value()) scrub.setValue(0);
        origin=scrub.value();previous=origin-1;clock.start();timer.start(33);sample();
    });
    QObject::connect(&timer,&QTimer::timeout,&d,[&]{
        scrub.setValue(qMin<qint64>(origin+clock.elapsed(),length.value()));
        if(scrub.value()==length.value()) halt();
    });
    QObject::connect(&stop,&QPushButton::clicked,&d,halt);
    changed=[&]{halt();sample();};
    QObject::connect(&table,&QTableWidget::cellChanged,&d,changed);
    QObject::connect(&name,&QLineEdit::textChanged,&d,changed);
    QObject::connect(&length,&QSpinBox::valueChanged,&d,changed);
    QObject::connect(&add,&QPushButton::clicked,&d,[&]{
        halt();
        auto kind=target.currentData().toString();
        int at=scrub.value();
        if(cutscene::cue(kind)) append({at,kind,""});
        else if(tiles) append({at,kind,scene.tiles->start().x(),scene.tiles->start().y(),0,0,1});
        else if(kind=="camera") append({at,kind,scene.spawn.x(),scene.spawn.y(),scene.eyeHeight,scene.heading,1});
        else append({at,kind,0,0,0,0,1});
        sample();
    });
    table.removeFrame=[&]{
        if(table.currentRow()<0) return;
        halt();table.removeRow(table.currentRow());sample();
    };
    QObject::connect(&remove,&QPushButton::clicked,&d,table.removeFrame);
    QObject::connect(&actions,&QDialogButtonBox::rejected,&d,&QDialog::reject);
    QObject::connect(actions.button(QDialogButtonBox::Apply),&QPushButton::clicked,&d,[&]{
        const auto draft=data();
        auto issue=validate(draft);
        if(!issue.isEmpty()) {status.setText(issue);return;}
        if(draft!=source) apply(cutscene::write(draft));
        d.accept();
    });
    QTimer::singleShot(0,&d,sample);
    d.exec();
    halt();
    view.endSession();
}
}
