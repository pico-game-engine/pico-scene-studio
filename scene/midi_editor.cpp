#include "audio_preferences.hpp"
#include "tracker.hpp"
#include "midi.hpp"
#include "chip_audio.hpp"
#include "play_media.hpp"
#include "midi_ports.hpp"
#include "item_shortcuts.hpp"
#include "save_path.hpp"
#include <QApplication>
#include <QAudioOutput>
#include <QBuffer>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QSignalBlocker>
#include <QElapsedTimer>
#include <QFileDialog>
#include <QHeaderView>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMediaPlayer>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QSaveFile>
#include <QSettings>
#include <QSpinBox>
#include <QTableWidget>
#include <QGridLayout>
#include <QTimer>
#include <QVBoxLayout>
#include <cmath>

namespace studio_midi {
namespace {
QString noteName(int key) {
    static const QStringList names{"C","C♯","D","D♯","E","F","F♯","G","G♯","A","A♯","B"};
    return names[key%12]+QString::number(key/12-1);
}
QString describe(const QByteArray &v) {
    if(v.isEmpty()) return {};
    const int s=quint8(v[0]);
    if(s>=240) {
        if(s==255 && v.size()>=2) {
            if(v[1]==3) return "Name · "+QString::fromUtf8(v.mid(2));
            if(v[1]==47) return "End of track";
            if(v[1]==81) return "Tempo";
            return "Metadata";
        }
        if(s==248) return "Clock";
        return "System";
    }
    const auto channel=QString("Ch %1  ·  ").arg(1+(s&15));
    if(v.size()==3 && (s&0xe0)==128)
        return channel+((s<144 || !v[2])?"Off  ":"On  ")+noteName(v[1])+QString("  ·  velocity %1").arg(int(v[2]));
    if(s<176) return channel+"Key pressure";
    if(s<192) return channel+QString("CC %1 = %2").arg(int(v[1])).arg(int(v[2]));
    if(s<208) return channel+"Program "+QString::number(v[1]+1);
    if(s<224) return channel+"Pressure";
    return channel+"Pitch bend "+QString::number(v[1]+128*v[2]);
}

class Timeline : public QWidget {
public:
    const Song *song=nullptr;
    int track=-1,channel=-1,first=48,grid=125;
    std::function<void(int,int)> add;
    Timeline() {
        setMinimumHeight(170);
        setObjectName("MidiTimeline");
        setToolTip("Click to add a note. Change the pitch range with Base. The grid spans 32 steps.");
    }
    void mousePressEvent(QMouseEvent *e) override {
        if(e->button()==Qt::LeftButton && e->pos().x()>=42 && add)
            add((e->pos().x()-42)*32/(width()-42)*grid,first+15-e->pos().y()*16/height());
    }
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.fillRect(rect(),QColor("#17212e"));
        const double dx=(width()-42)/32.,dy=height()/16.;
        auto font=p.font();font.setPixelSize(qBound(9,int(dy)-1,13));p.setFont(font);
        for(int i=0;i<16;++i) {
            auto name=noteName(first+15-i);
            p.fillRect(QRectF(0,i*dy,41,dy-1),QColor(name.contains("♯")?"#354359":"#465871"));
            p.setPen(QColor("#eef4ff"));p.drawText(QRectF(0,i*dy,41,dy),Qt::AlignCenter,name);
            p.setPen(QColor("#273544"));p.drawLine(42,int(i*dy),width(),int(i*dy));
        }
        for(int i=0;i<32;++i) {
            p.setPen(QColor(i%4?"#273544":"#485e75"));
            p.drawLine(int(42+i*dx),0,int(42+i*dx),height());
        }
        if(!song) return;
        QHash<int,int> starts;
        for(const auto &e:song->events) {
            if(track>=0 && e.track!=track) continue;
            const int s=quint8(e.data[0]),ch=s&15;
            if((s&0xe0)!=128 || (channel>=0 && channel!=ch)) continue;
            int key=e.data[1],id=e.track*2048+ch*128+key;
            if(key<first || key>=first+16) continue;
            if(s>=144 && e.data[2]) starts[id]=e.tick;
            else if(starts.contains(id)) {
                int tick=starts.take(id);
                if(tick>=grid*32) continue;
                p.fillRect(QRectF(43+dx*tick/grid,(first+15-key)*dy+1,qMax(3.,dx*(qMin(grid*32,e.tick)-tick)/grid-2),dy-2),
                           QColor::fromHsv((167+e.track*59+ch*23)%360,140,231));
            }
        }
    }
};

class ControllerPlot final : public QWidget {
public:
    QJsonArray existing;
    int start=0,end=1,low=0,high=127,limit=127,spacing=1;
    std::function<void(bool,int)> setPoint;
    ControllerPlot() {
        setMinimumSize(440,160);
        setObjectName("ControllerPlot");
        setCursor(Qt::CrossCursor);
        setToolTip("Drag the left or right end to change its value. Gray shows existing events. Teal shows the replacement.");
    }
    QRect chart() const {return rect().adjusted(52,15,-18,-28);}
    void point(QPoint pos) {
        const auto box=chart();
        int value=qBound(0,qRound(limit*double(box.bottom()-pos.y())/(box.height()-1)),limit);
        setPoint(pos.x()<=box.center().x(),value);
    }
    void mousePressEvent(QMouseEvent *e) override {if(e->button()==Qt::LeftButton) point(e->pos());}
    void mouseMoveEvent(QMouseEvent *e) override {if(e->buttons()&Qt::LeftButton) point(e->pos());}
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.fillRect(rect(),QColor("#17212e"));
        auto box=chart();
        auto at=[&](int tick,int value) {
            double ratio=end==start?.5:double(tick-start)/(end-start);
            return QPointF(box.left()+ratio*(box.width()-1),box.bottom()-double(value)*(box.height()-1)/limit);
        };
        for(int i=0;i<=4;++i) {
            int v=qRound(limit*i/4.),y=qRound(at(start,v).y());
            p.setPen(QColor("#405263"));p.drawLine(box.left(),y,box.right(),y);
            p.setPen(QColor("#ced7e5"));p.drawText(QRect(0,y-10,46,20),Qt::AlignVCenter|Qt::AlignRight,QString::number(v));
        }
        auto axis=QRect(box.left(),box.bottom()+4,box.width(),22);
        p.drawText(axis,Qt::AlignLeft,QString::number(start));
        p.drawText(axis,Qt::AlignRight,QString::number(end));
        if(end<start) return;
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(QPen(QColor("#a8b7cc"),2));
        QPointF prev;
        for(auto point:existing) {
            auto pair=point.toArray();
            auto pt=at(pair[0].toInt(),pair[1].toInt());
            if(!prev.isNull()) {p.drawLine(prev,QPointF(pt.x(),prev.y()));p.drawLine(QPointF(pt.x(),prev.y()),pt);}
            p.drawPoint(pt);
            prev=pt;
        }
        p.setPen(QPen(QColor("#6bd8bc"),2));p.setBrush(QColor("#6bd8bc"));
        if((end-start+spacing-1)/spacing>=4096) return;
        prev={};
        for(int tick=start;;tick=qMin(end,tick+spacing)) {
            const int v=end==start?low:qRound(low+(high-low)*double(tick-start)/(end-start));
            const auto pt=at(tick,v);
            if(!prev.isNull()) {p.drawLine(prev,QPointF(pt.x(),prev.y()));p.drawLine(QPointF(pt.x(),prev.y()),pt);}
            if(tick==start || tick==end) p.drawEllipse(pt,5,5);
            prev=pt;
            if(tick==end) break;
        }
    }
};

class Sequencer : public QDialog {
    Song song;
    QList<Song> past,future;
    QTableWidget *table=new QTableWidget;
    Timeline *roll=new Timeline;
    QLabel *monitor=new QLabel("Play a key or click the grid"),*summary=new QLabel,*report=new QLabel;
    QLineEdit *name=new QLineEdit;
    QComboBox *input=new QComboBox,*output=new QComboBox,*track=new QComboBox,*channel=new QComboBox,*voice=new QComboBox;
    QSpinBox *step,*offset,*velocity,*duration,*grid,*base;
    QPushButton *record,*play,*undo,*redo,*use;
    QCheckBox *thru=new QCheckBox("Thru"),*loop=new QCheckBox("Loop"),*clockOut=new QCheckBox("Send clock");
    QTimer timer;
    QElapsedTimer elapsed;
    QComboBox *chip=new QComboBox;
    TrackPlayer monitorPlayer;
    const QSettings preferences{"PicoGameEngine","SceneStudio"};
    const bool monitorKeys=preferences.value("midi/monitorKeys",true).toBool();
    int gridTicks() const {
        return audio_preferences::ticks(song.division,preferences.value("midi/grid","1/16").toString());
    }
    std::unique_ptr<QAudioOutput> audio;
    QBuffer pcm;
    std::unique_ptr<QMediaPlayer> player;
    Ports portsIO;
    bool recording=false,playing=false,refreshing=false;
    QComboBox *learn=new QComboBox;
    QCheckBox *sync=new QCheckBox("Record clock");
    QMap<QString,QVariantMap> mappings;
    QSet<QString> heldControls;
    int next=0,pulses=0,recordTrack=0,recordPulses=0;
    QString inputKey() const {
        return "midi/learn/"+QString::fromLatin1(input->currentText().toUtf8().toHex());
    }
    void resetLearn() {
        learn->setCurrentIndex(0);
        heldControls.clear();
        if(!mappings.contains(inputKey()))
            mappings[inputKey()]=QSettings("PicoGameEngine","SceneStudio").value(inputKey()).toMap();
    }
    QList<Event> take;
    int trackId() const {return track->currentIndex()-1;}
    int channelId() const {return channel->currentIndex()-1;}
    bool included(const Event &e) const {
        return (trackId()<0 || trackId()==e.track) &&
            (channelId()<0 || quint8(e.data[0])>=240 || (e.data[0]&15)==channelId());
    }
    QJsonObject conversion() const {
        return song.reduce(name->text(),step->value(),trackId(),channelId(),voice->currentData().toString(),offset->value());
    }
    void preview() {
        if(refreshing) return;
        roll->track=trackId();roll->channel=channelId();roll->first=base->value();roll->grid=grid->value();roll->update();
        const auto result=conversion();
        QStringList warnings;
        for(auto text:result["warnings"].toArray()) warnings<<text.toString();
        use->setEnabled(!result.contains("error") && !recording);
        report->setText(result.contains("error")?result["error"].toString():
            QString("%1 steps  ·  %2 bytes  ·  %3").arg(result["steps"].toInt()).arg(result["bytes"].toInt())
            .arg(warnings.isEmpty()?"One voice at a time":warnings.join(" ")));
        report->setToolTip(result["clip"].toString());
    }
    void refresh() {
        refreshing=true;
        const int chosen=trackId();
        track->clear();track->addItem("All tracks");
        for(int i=0;i<song.tracks;++i) track->addItem(QString("Track %1").arg(i+1));
        track->setCurrentIndex(qBound(song.format==2?1:0,chosen+1,song.tracks));
        summary->setText(QString("Format %1   ·   %2   ·   %3 events   ·   %4")
            .arg(song.format).arg(song.tracks==1?QString("1 track"):QString("%1 tracks").arg(song.tracks)).arg(song.events.size())
            .arg(song.division&32768?"SMPTE":QString("%1 PPQ").arg(song.division)));
        undo->setEnabled(!past.isEmpty());redo->setEnabled(!future.isEmpty());
        table->clearContents();
        table->setRowCount(qMin(5000,int(song.events.size())));
        for(int i=0;i<table->rowCount();++i) {
            const auto &e=song.events[i];
            QStringList row{QString::number(e.track+1),QString::number(e.tick),QString::number(e.ms,'f',1),
                            describe(e.data).left(120),QString::fromLatin1(e.data.left(64).toHex(' '))};
            for(int j=0;j<row.size();++j) table->setItem(i,j,new QTableWidgetItem(row[j]));
        }
        if(table->rowCount()<song.events.size()) summary->setText(summary->text()+"  ·  first 5000 shown");
        refreshing=false;preview();
    }
    void change(Song draft) {
        if(recording) {monitor->setText("Stop recording before editing.");return;}
        stop();
        auto issue=draft.prepare();
        if(!issue.isEmpty()) {monitor->setText(issue);return;}
        past.append(song);
        if(past.size()>20) past.removeFirst();
        future.clear();
        song=std::move(draft);
        refresh();
    }
    void addNote(int tick,int key) {
        Song draft=song;
        int ch=qMax(0,channelId()),t=qMax(0,trackId());
        draft.events.append(Event{t,tick,QByteArray(1,char(144+ch))+char(key)+char(velocity->value())});
        draft.events.append(Event{t,tick+duration->value(),QByteArray(1,char(128+ch))+char(key)+char(0)});
        change(draft);
    }
    void controllerLane(int row=-1) {
        if(recording) {monitor->setText("Stop recording before editing.");return;}
        stop();
        const auto source=song;
        int t=qMax(0,trackId()),ch=qMax(0,channelId()),cc=7,start=0,end=grid->value()*8,v=100;
        if(row>=0) {
            if(row>=song.events.size()) return;
            const auto &e=song.events.at(row);
            const int status=quint8(e.data[0])&240;
            if(status!=176 && status!=224) return;
            t=e.track;ch=e.data[0]&15;cc=status==224?-1:e.data[1];
            v=cc<0?e.data[1]+128*e.data[2]:e.data[2];start=end=e.tick;
        }
        QDialog dialog(this);
        dialog.setObjectName("ControllerLane");
        dialog.setWindowTitle("Controller lane");
        dialog.resize(640,398);
        QVBoxLayout layout(&dialog);
        QGridLayout fields;
        layout.addLayout(&fields);
        auto number=[&](int r,int c,QString title,QString id,int min,int max,int value) {
            auto *box=new QSpinBox;
            box->setObjectName(id);box->setRange(min,max);box->setValue(value);
            auto *label=new QLabel(title);label->setBuddy(box);
            fields.addWidget(label,r,c*2);fields.addWidget(box,r,c*2+1);
            return box;
        };
        auto *tr=number(0,0,"Track","LaneTrack",1,song.tracks,t+1);
        auto *channelBox=number(0,1,"Channel","LaneChannel",1,16,ch+1);
        QComboBox control;
        control.setObjectName("LaneControl");
        control.addItem("Pitch bend",-1);
        const QMap<int,QString> names{{1,"Modulation"},{7,"Volume"},{10,"Pan"},{11,"Expression"},{64,"Sustain"},{74,"Brightness"}};
        for(int i=0;i<=127;++i) control.addItem(QString("CC %1").arg(i)+(names.contains(i)?" · "+names[i]:QString()),i);
        control.setCurrentIndex(cc+1);
        fields.addWidget(&control,0,4,1,2);
        auto *first=number(1,0,"Start tick","LaneStart",0,0x0fffffff,start);
        auto *last=number(1,1,"End tick","LaneEnd",0,0x0fffffff,end);
        auto *interval=number(1,2,"Spacing","LaneSpacing",1,0x0fffffff,grid->value());
        auto *from=number(2,0,"From","LaneFrom",0,cc<0?16383:127,v);
        auto *to=number(2,1,"To","LaneTo",0,cc<0?16383:127,row<0?30:v);
        ControllerPlot plot;
        layout.addWidget(&plot,1);
        QLabel info;
        info.setWordWrap(true);
        layout.addWidget(&info);
        QDialogButtonBox buttons(QDialogButtonBox::Cancel);
        auto *clear=buttons.addButton("Clear range",QDialogButtonBox::DestructiveRole);
        auto *apply=buttons.addButton("Apply ramp",QDialogButtonBox::AcceptRole);
        apply->setObjectName("LaneApply");
        layout.addWidget(&buttons);
        auto input=[&] {
            return QJsonObject{{"track",tr->value()-1},{"channel",channelBox->value()-1},{"controller",control.currentData().toInt()},
                {"start",first->value()},{"end",last->value()},{"spacing",interval->value()},{"from",from->value()},
                {"to",first->value()==last->value()?from->value():to->value()}};
        };
        auto refreshPlot=[&] {
            plot.start=first->value();plot.end=last->value();plot.spacing=interval->value();
            plot.low=from->value();plot.high=to->value();plot.limit=from->maximum();
            to->setEnabled(plot.start!=plot.end);
            plot.update();
            const auto count=1+(plot.end-plot.start+plot.spacing-1)/plot.spacing;
            const bool valid=plot.end>=plot.start;
            apply->setEnabled(valid && count<=4096);
            clear->setEnabled(valid && !plot.existing.isEmpty());
            info.setText(!valid?"End tick must follow or equal Start tick.":count>4096?"Increase spacing to stay within 4,096 points.":
                QString("Gray · %1 events in range     Teal · %2 replacement points     Drag either end to change its value.")
                .arg(plot.existing.size()).arg(count));
        };
        auto refreshLane=[&] {
            plot.existing=source.lane(input())["points"].toArray();
            refreshPlot();
        };
        plot.setPoint=[&](bool left,int value){(left || first->value()==last->value()?from:to)->setValue(value);};
        for(auto *box:{tr,channelBox,first,last}) connect(box,&QSpinBox::valueChanged,&dialog,refreshLane);
        for(auto *box:{interval,from,to}) connect(box,&QSpinBox::valueChanged,&dialog,refreshPlot);
        connect(&control,&QComboBox::currentIndexChanged,&dialog,[&](int i) {
            for(auto *box:{from,to}) {box->setMaximum(i?127:16383);box->setValue(i?100:8192);}
            refreshLane();
        });
        auto commit=[&](const QString &operation) {
            if(recording || song.json()!=source.json()) {info.setText("Song changed. Cancel and reopen the lane.");return;}
            auto args=input();args["operation"]=operation;
            const auto data=source.lane(args);
            if(data.contains("error")) {info.setText(data["error"].toString());return;}
            Song draft;
            const auto issue=draft.fromJson(data["song"].toObject());
            if(!issue.isEmpty()) {info.setText(issue);return;}
            change(draft);
            dialog.accept();
        };
        connect(apply,&QPushButton::clicked,&dialog,[&]{commit("ramp");});
        connect(clear,&QPushButton::clicked,&dialog,[&]{commit("clear");});
        connect(&buttons,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);
        refreshLane();
        dialog.exec();
    }
    void eventEditor(int row) {
        if(recording || row>=song.events.size()) return;
        QDialog d(this);
        d.setWindowTitle(row<0?"Add MIDI event":"Edit MIDI event");
        QFormLayout form(&d);
        QSpinBox tick,t;
        t.setRange(1,song.tracks);
        tick.setRange(0,0x0fffffff);
        QLineEdit bytes;
        if(row>=0) {
            auto e=song.events[row];t.setValue(e.track+1);tick.setValue(e.tick);bytes.setText(e.data.toHex(' '));
        } else {t.setValue(qMax(0,trackId())+1);bytes.setText("b0 07 64");}
        form.addRow("Track",&t);form.addRow("Tick",&tick);form.addRow("Event bytes (hex)",&bytes);
        form.addRow(new QLabel("Examples   90 3c 64  ·  note on      b0 40 7f  ·  sustain"));
        QDialogButtonBox buttons(QDialogButtonBox::Ok|QDialogButtonBox::Cancel);
        form.addRow(&buttons);
        connect(&buttons,&QDialogButtonBox::accepted,&d,&QDialog::accept);
        connect(&buttons,&QDialogButtonBox::rejected,&d,&QDialog::reject);
        if(d.exec()!=Accepted) return;
        auto raw=bytes.text().remove(' ').toLower().toLatin1();
        auto data=QByteArray::fromHex(raw);
        if(raw!=data.toHex()) {monitor->setText("Enter pairs of hex digits.");return;}
        Song draft=song;
        Event e{t.value()-1,tick.value(),data};
        if(row<0) draft.events.append(e);else draft.events[row]=e;
        change(draft);
    }
    void loadFile(QString path) {
        if(path.isEmpty()) return;
        QFile file(path);Song draft;
        QString report;
        auto issue=studio_tracker::isModule(path)?studio_tracker::read(path,draft,report):
            (!file.open(QIODevice::ReadOnly) || file.size()>8388608)?QString("Cannot read MIDI (8 MiB limit)."):draft.read(file.readAll());
        if(!issue.isEmpty()) {monitor->setText(issue);return;}
        change(draft);
        track->setCurrentIndex(song.format==2?1:0);
        channel->setCurrentIndex(0);
        offset->setValue(0);
        monitor->setText(report.isEmpty()?QFileInfo(path).fileName():report);
        grid->setValue(gridTicks());
        duration->setValue(grid->value());
    }
    void saveFile(bool wav) {
        auto path=chooseSavePath(this,wav?"Render WAV":"Export MIDI",name->text()+(wav?".wav":".mid"),
                                 wav?"Wave (*.wav)":"MIDI (*.mid *.midi)");
        if(path.isEmpty()) return;
        auto data=wav?song.render(trackId(),channelId(),chip->currentData().toString()):song.bytes();
        if(data.isEmpty()) {monitor->setText("Choose a nonempty sequence up to three minutes long.");return;}
        QSaveFile file(path);
        if(!file.open(QIODevice::WriteOnly) || file.write(data)!=data.size() || !file.commit()) monitor->setText(file.errorString());
        else monitor->setText("Saved "+QFileInfo(path).fileName());
    }
    void portsChanged() {
        stop();
        auto issue=portsIO.connect(input->currentData().toString(),output->currentData().toString());
        if(!issue.isEmpty()) {
            monitor->setText(issue);
            QSignalBlocker a(input),b(output);input->setCurrentIndex(0);output->setCurrentIndex(0);
        } else monitor->setText("Ready · play a note to check input");
        resetLearn();
    }
    void listPorts() {
        stop();portsIO.connect({},{});
        auto p=ports();
        QSignalBlocker a(input),b(output);
        input->clear();input->addItem("On-screen keys");
        output->clear();output->addItem("Desktop synth");
        for(auto v:p["inputs"].toArray()) input->addItem(v.toString(),v.toString());
        for(auto v:p["outputs"].toArray()) output->addItem(v.toString(),v.toString());
        resetLearn();
        monitor->setText(p["backend"].toString()+"  ·  Play a key to check input");
    }
    void stop() {
        if(playing && clockOut->isChecked()) portsIO.send(QByteArray(1,char(252)));
        if(playing || recording) portsIO.panic();
        playing=false;
        monitorPlayer.stop();
        if(player) {player->stop();player->setSourceDevice(nullptr);}
        pcm.close();
        if(recording) {
            recording=false;
            if(!take.isEmpty()) {
                auto draft=song;
                if(draft.tracks==256) {monitor->setText("Track limit reached.");return;}
                ++draft.tracks;
                if(draft.format==0) draft.format=1;
                draft.events+=take;
                change(draft);
                track->setCurrentIndex(recordTrack+1);
            }
            take.clear();
        }
        sync->setEnabled(true);
        record->setText("Record");play->setEnabled(true);preview();
    }
    void start() {
        stop();
        if(song.events.isEmpty() || (song.format==2 && trackId()<0)) return;
        if(output->currentIndex()==0) {
            auto bytes=song.render(trackId(),channelId(),chip->currentData().toString());
            if(bytes.isEmpty()) {monitor->setText("Select up to three minutes to preview.");return;}
            pcm.setData(bytes);pcm.open(QIODevice::ReadOnly);
            if(!player) {
                audio=std::make_unique<QAudioOutput>();
                player=std::make_unique<QMediaPlayer>();
                player->setAudioOutput(audio.get());
            }
            player->setSourceDevice(&pcm,QUrl("file:///preview.wav"));player->play();
        } else if(clockOut->isChecked()) portsIO.send(QByteArray(1,char(250)));
        next=pulses=0;elapsed.start();playing=true;
    }
    void beginTake() {
        if(recording) {stop();return;}
        stop();
        if(song.tracks>=256 || song.division&32768 || song.format==2) {
            monitor->setText("Record into a format 0 or 1 song with musical ticks and fewer than 256 tracks.");return;
        }
        recordTrack=song.tracks;
        recordPulses=0;sync->setEnabled(false);
        elapsed.start();take.clear();recording=true;
        record->setText("End take");play->setEnabled(false);preview();
    }
    double tickAt(double ms) const {
        double base=0,scale=song.division/500.;
        for(auto &e:song.events) {
            if(e.ms>ms) break;
            if(e.data.size()==5 && e.data.startsWith(QByteArray::fromHex("ff51"))) {
                int us=quint8(e.data[2])*65536+quint8(e.data[3])*256+quint8(e.data[4]);
                scale=song.division*1000./us;base=e.tick-e.ms*scale;
            }
        }
        return qBound(0.,base+ms*scale,double(0x0fffffff));
    }
    void incoming(QByteArray bytes) {
        if(bytes.isEmpty()) return;
        auto s=quint8(bytes[0]);
        if(sync->isChecked() && s>=248) {
            if(s==250 && !recording) beginTake();
            if(s==252 && recording) stop();
            if(s==248 && recording && recordPulses<100000000) ++recordPulses;
            return;
        }
        if(s<128 || s>=240 || bytes.size()!=((s&224)==192?2:3)) return;
        monitor->setText(describe(bytes)+"  ·  "+bytes.toHex(' '));
        if((s&0xe0)==128 || (s&0xf0)==176) {
            auto id=QString::number(((s<160?(s|16):s)<<8)+quint8(bytes[1]));
            auto &map=mappings[inputKey()];
            bool down=(s>=144 && s<160 && bytes[2]) || (s>=176 && bytes[2]>=64);
            if(!down) heldControls.remove(id);
            if(down && heldControls.contains(id)) return;
            if(down && (learn->currentIndex() || map.contains(id))) heldControls.insert(id);
            if(learn->currentIndex() && down) {
                map[id]=learn->currentIndex();
                QSettings("PicoGameEngine","SceneStudio").setValue(inputKey(),map);
                monitor->setText("Assigned · "+learn->currentText());
                learn->setCurrentIndex(0);
                return;
            }
            if(map.contains(id)) {
                if(down) switch(map[id].toInt()) {
                case 1:if(!recording) start();break;
                case 2:stop();break;
                case 3:beginTake();break;
                case 4:loop->toggle();break;
                }
                return;
            }
        }
        if(thru->isChecked()) portsIO.send(bytes);
        if(monitorKeys && !playing && !output->currentIndex() && (s&240)==144 && bytes[2]) {
            auto hz=qRound(440*std::exp2((bytes[1]-69)/12.));
            if(hz>=40 && hz<=5000)
                monitorPlayer.preview("Key|180|"+QString::number(hz),chip->currentData().toString());
        }
        if(recording && take.size()+song.events.size()<99999)
            take.append(Event{recordTrack,qRound(sync->isChecked()?qMin(268435455.,recordPulses*(song.division/24.)):tickAt(elapsed.elapsed())),bytes});
    }
    void poll() {
        for(int i=0;i<128;++i) {
            auto bytes=portsIO.receive();
            if(bytes.isEmpty()) break;
            incoming(bytes);
        }
        if(!playing) return;
        auto now=elapsed.elapsed();
        if(output->currentIndex() && clockOut->isChecked() && !(song.division&32768)) {
            int due=int(tickAt(now)*24/song.division);
            if(due>pulses+48) pulses=due-48;
            while(pulses<due) {portsIO.send(QByteArray(1,char(248)));++pulses;}
        }
        while(next<song.events.size() && song.events[next].ms<=now) {
            auto &e=song.events[next++];
            if(!included(e) || quint8(e.data[0])>=240) continue;
            if(output->currentIndex() && !portsIO.send(e.data)) {stop();monitor->setText("MIDI output lost. Refresh ports.");return;}
            monitor->setText(describe(e.data));
        }
        if(next>=song.events.size()) {
            stop();
            if(loop->isChecked() && now>0) start();
        }
    }
public:
    QString resultClip;
    Sequencer(QWidget *parent,QString clip,bool fx,QString file,QString chipId):QDialog(parent),song(Song::fromClip(clip)) {
        setObjectName("MidiStudio");
        setWindowTitle(fx?"MIDI · Sound FX":"MIDI · Music");
        resize(1050,730);
        chip->setObjectName("MidiChip");chip->setAccessibleName("Preview chip");
        for(auto id:studio_chip::chips()) chip->addItem(studio_chip::label(id),id);
        chip->setCurrentIndex(qMax(0,chip->findData(chipId)));
        connect(chip,&QComboBox::activated,this,[this]{if(playing) start();});
        auto *layout=new QVBoxLayout(this);
        auto row=[&]{auto *line=new QHBoxLayout;layout->addLayout(line);return line;};
        auto button=[this](QHBoxLayout *line,QString title,auto run){
            auto *b=new QPushButton(title);
            b->setAutoDefault(false);line->addWidget(b);
            connect(b,&QPushButton::clicked,this,run);return b;
        };
        auto spin=[](QHBoxLayout *line,QString title,int min,int max,int value){
            auto *b=new QSpinBox;
            b->setRange(min,max);b->setValue(value);
            auto *label=new QLabel(title);label->setBuddy(b);
            line->addWidget(label);line->addWidget(b);return b;
        };
        auto *tools=row();
        button(tools,"Import MIDI…",[this]{
            if(!recording) loadFile(QFileDialog::getOpenFileName(this,"Import MIDI",{},"MIDI (*.mid *.midi)"));
        });
        auto *tracker=button(tools,"Tracker…",[this]{
            if(!recording) loadFile(chooseTracker(this));
        });
        tracker->setEnabled(studio_tracker::available());
        tracker->setToolTip(studio_tracker::available()?"Import tracker notes as editable tracks.":"Requires libopenmpt.");
        button(tools,"Export MIDI…",[this]{if(!recording) saveFile(false);});
        button(tools,"Render WAV…",[this]{if(!recording) saveFile(true);});
        undo=button(tools,"Undo",[this]{
            if(recording || past.isEmpty()) return;
            stop();future.append(song);song=past.takeLast();refresh();
        });
        redo=button(tools,"Redo",[this]{
            if(recording || future.isEmpty()) return;
            stop();past.append(song);song=future.takeLast();refresh();
        });
        tools->addStretch();
        summary->setWordWrap(true);
        auto *portsBar=row();
        input->setObjectName("MidiInput");output->setObjectName("MidiOutput");
        for(auto *choice:{input,output}) {
            choice->setMaximumWidth(260);
            choice->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Fixed);
            choice->setMinimumWidth(80);
            portsBar->addWidget(choice,1);
            connect(choice,&QComboBox::activated,this,[this]{portsChanged();});
        }
        button(portsBar,"Refresh ports",[this]{listPorts();});
        portsBar->addWidget(thru);portsBar->addWidget(clockOut);
        button(portsBar,"Panic",[this]{if(!playing && !recording) portsIO.panic();stop();monitor->setText("All notes off");});
        auto *transport=row();
        learn->setObjectName("MidiLearn");
        learn->addItems({"MIDI Learn","Learn Play","Learn Stop","Learn Record","Learn Loop","Clear mappings"});
        learn->setToolTip("Pick a command, then press a key, pad or CC button. Mappings are saved for this input.");
        connect(learn,&QComboBox::activated,this,[this](int index){
            if(index==5) {
                mappings[inputKey()].clear();
                QSettings("PicoGameEngine","SceneStudio").remove(inputKey());
                learn->setCurrentIndex(0);
                monitor->setText("Cleared assignments for this input");
            } else if(index) monitor->setText("Press a key, pad or CC button");
        });
        sync->setToolTip("Start and stop takes from incoming MIDI transport. Use clock pulses for note timing.");
        transport->addWidget(learn);transport->addWidget(sync);
        play=button(transport,"Play",[this]{start();});
        button(transport,"Stop",[this]{stop();});
        transport->addWidget(loop);
        record=button(transport,"Record",[this]{beginTake();});
        record->setObjectName("MidiRecord");
        monitor->setWordWrap(true);
        monitor->setObjectName("MidiMonitor");monitor->setTextFormat(Qt::PlainText);
        transport->addWidget(monitor,1);
        auto *edit=row();
        track->setObjectName("MidiTrack");
        channel->addItem("All channels");
        for(int i=1;i<=16;++i) channel->addItem(QString("Channel %1").arg(i));
        track->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Fixed);
        track->setMinimumWidth(90);
        edit->addWidget(track,1);edit->addWidget(channel);
        grid=spin(edit,"Grid",1,65535,gridTicks());grid->setObjectName("MidiGrid");
        duration=spin(edit,"Length",1,65535,gridTicks());
        velocity=spin(edit,"Velocity",1,127,preferences.value("midi/velocity",100).toInt());
        velocity->setObjectName("MidiVelocity");
        base=spin(edit,"Base",0,112,54);
        roll->song=&song;
        roll->add=[this](int tick,int key){addNote(tick,key);};
        layout->addWidget(roll,3);
        auto *keys=row();
        for(int i=60;i<=71;++i) {
            auto *b=new QPushButton(noteName(i));b->setMinimumWidth(32);b->setAutoDefault(false);
            b->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Fixed);keys->addWidget(b,1);
            connect(b,&QPushButton::pressed,this,[this,i]{incoming(QByteArray(1,char(144+qMax(0,channelId())))+char(i)+char(velocity->value()));});
            connect(b,&QPushButton::released,this,[this,i]{incoming(QByteArray(1,char(128+qMax(0,channelId())))+char(i)+char(0));});
        }
        auto *events=row();
        button(events,"Controller lane…",[this]{controllerLane();})->setObjectName("MidiLane");
        button(events,"Add event…",[this]{eventEditor(-1);});
        button(events,"Edit event…",[this]{if(table->currentRow()>=0) eventEditor(table->currentRow());});
        button(events,"Delete event",[this]{
            int i=table->currentRow();
            if(i<0) return;
            auto draft=song;draft.events.removeAt(i);change(draft);
        });
        button(events,"Transpose…",[this]{
            bool ok;
            int delta=QInputDialog::getInt(this,"Transpose","Semitones",0,-36,36,1,&ok);
            if(!ok || !delta) return;
            auto draft=song;
            for(auto &e:draft.events) if(included(e) && (quint8(e.data[0])&224)==128) {
                int key=e.data[1]+delta;
                if(key<0 || key>127) {monitor->setText("Transpose exceeds the MIDI note range.");return;}
                e.data[1]=char(key);
            }
            change(draft);
        });
        button(events,"Quantize",[this]{
            auto draft=song;
            for(auto &e:draft.events) if(included(e) && (quint8(e.data[0])&224)==128)
                e.tick=qRound(e.tick/double(grid->value()))*grid->value();
            change(draft);
        });
        events->addStretch();
        auto *previewRow=row();
        previewRow->addWidget(summary,1);
        previewRow->addWidget(new QLabel("Chip"));previewRow->addWidget(chip);
        auto *exportLog=button(previewRow,"Export VGM…",[this]{
            if(recording) return;
            auto data=song.vgm(trackId(),channelId(),chip->currentData().toString());
            if(data.isEmpty()) {monitor->setText("Choose one sequence up to three minutes long.");return;}
            auto path=chooseSavePath(this,"Export VGM",name->text()+".vgm","VGM (*.vgm)");
            if(path.isEmpty()) return;
            QSaveFile out(path);
            if(!out.open(QIODevice::WriteOnly) || out.write(data)!=data.size() || !out.commit()) monitor->setText(out.errorString());
            else monitor->setText("Saved "+QFileInfo(path).fileName());
        });
        auto refreshChip=[this,exportLog]{
            exportLog->setEnabled(QStringList{"sn76489","ym2413","ym2612"}.contains(chip->currentData().toString()));
        };
        connect(chip,&QComboBox::currentIndexChanged,this,refreshChip);
        refreshChip();
        table->setObjectName("MidiEvents");
        table->setColumnCount(5);
        table->setHorizontalHeaderLabels({"Track","Tick","Time (ms)","Event","Data (hex)"});
        table->setSelectionBehavior(QAbstractItemView::SelectRows);
        table->setSelectionMode(QAbstractItemView::SingleSelection);
        table->setEditTriggers(QAbstractItemView::NoEditTriggers);
        table->setColumnWidth(3,300);table->horizontalHeader()->setStretchLastSection(true);
        table->verticalHeader()->setDefaultSectionSize(24);
        layout->addWidget(table,3);
        connect(table,&QTableWidget::cellDoubleClicked,this,[this](int i,int){eventEditor(i);});
        itemShortcuts(table,[this](auto add,auto *item){
            const int row=item->row();
            add("Edit MIDI event…",[this,row]{eventEditor(row);});
            const int status=quint8(song.events.at(row).data[0])&240;
            if(status==176 || status==224) add("Open controller lane…",[this,row]{controllerLane(row);});
        });
        auto *target=row();
        target->addWidget(new QLabel(fx?"Sound FX":"Music"));
        name->setText(clip.section('|',0,0));name->setMaxLength(20);target->addWidget(name,1);
        offset=spin(target,"Start ms",0,99999999,0);
        step=spin(target,"Step ms",40,2000,clip.section('|',1,1).toInt());
        voice->setObjectName("MidiVoice");
        for(int i=0;i<audio_preferences::voices.size();++i)
            voice->addItem(audio_preferences::voiceNames.at(i),audio_preferences::voices.at(i));
        voice->setCurrentIndex(qMax(0,voice->findData(preferences.value("midi/voice","high"))));
        target->addWidget(voice);
        report->setWordWrap(true);report->setTextFormat(Qt::PlainText);layout->addWidget(report);
        auto *actions=row();
        auto *hint=new QLabel("Export MIDI to keep all tracks. The game clip holds up to 32 tones.");
        hint->setWordWrap(true);actions->addWidget(hint);
        actions->addStretch();
        use=button(actions,"Use tones",[this]{
            auto data=conversion();
            if(data.contains("error")) return;
            resultClip=data["clip"].toString();accept();
        });
        button(actions,"Cancel",[this]{reject();});
        for(auto *box:{step,offset,base,grid}) connect(box,&QSpinBox::valueChanged,this,[this]{preview();});
        for(auto *choice:{track,channel,voice}) connect(choice,&QComboBox::currentIndexChanged,this,[this]{preview();});
        connect(name,&QLineEdit::textChanged,this,[this]{preview();});
        connect(&timer,&QTimer::timeout,this,[this]{poll();});
        timer.setTimerType(Qt::PreciseTimer);timer.start(5);
        refresh();listPorts();loadFile(file);
    }
};
}
QString chooseTracker(QWidget *owner) {
    return QFileDialog::getOpenFileName(owner,"Import tracker module",{},
        "Tracker modules (*.xm *.mod *.s3m *.it *.mptm *.mtm *.669 *.stm *.far *.okt *.med)");
}
QString editor(QWidget *owner,QString clip,bool fx,QString file,QString chip) {
    Sequencer dialog(owner,clip,fx,file,chip);
    return dialog.exec()==QDialog::Accepted?dialog.resultClip:QString();
}
}
