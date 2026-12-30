#include "score.hpp"
#include "saved_items.hpp"
#include "audio_preferences.hpp"
#include "tracker.hpp"
#include "midi.hpp"
#include "midi_pattern.hpp"
#include "midi_editor.hpp"
#include <QTabWidget>
#include <QContextMenuEvent>
#include <QPointer>
#include <QKeyEvent>
#include <QWheelEvent>
#include <QHideEvent>
#include "chip_audio.hpp"
#include "play_media.hpp"
#include "midi_transport.hpp"
#include "item_shortcuts.hpp"
#include "command_strip.hpp"
#include "studio_icons.hpp"
#include <QToolButton>
#include "save_path.hpp"
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QSignalBlocker>
#include <QFileDialog>
#include <QHeaderView>
#include "draft_input.hpp"
#include <QLabel>
#include <QLineEdit>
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
#include <QStandardPaths>
#include <QRegularExpression>
#include <QDateTime>
#include <QCryptographicHash>
#include <QProgressBar>
#include <QUuid>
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

class Timeline final : public QWidget {
    enum Drag { Idle, Pan, Insert, Move, Left, Right } drag=Idle;
    static constexpr int gutter=42, ruler=18, topTick=0x0fffffff;
    int offset=0,columns=32,originTick=0,originPitch=0;
    QPoint origin;
    NoteSpan picked{},draft{};
    int focused=-1;
    QPointer<QMenu> noteMenu;
    void openNote(const NoteSpan &n,QPoint pos) {
        if(drag!=Idle || !enabled()) return;
        focused=n.on;
        if(noteMenu) noteMenu->close();
        update();
        noteMenu=new QMenu(this);
        noteMenu->setAttribute(Qt::WA_DeleteOnClose);
        noteMenu->addAction("Edit note start…",this,[this,n]{openEvent(n.on);});
        noteMenu->addAction("Edit note end…",this,[this,n]{openEvent(n.off);});
        noteMenu->addAction("Delete Note",this,[this,n]{if(enabled() && focused==n.on)eraseNote(n.on);});
        noteMenu->popup(mapToGlobal(pos));
    }
    void keyboardMenu() {
        for(const auto &n:spans) if(visible(n) && n.on==focused) {
            openNote(n,box(n).intersected(rect()).center().toPoint());return;
        }
        for(const auto &n:spans) if(visible(n)) {
            openNote(n,box(n).intersected(rect()).center().toPoint());return;
        }
    }
    void contextMenuEvent(QContextMenuEvent *e) override {
        if(e->reason()==QContextMenuEvent::Keyboard) {keyboardMenu();return;}
        NoteSpan n{};
        auto part=hit(e->pos(),&n);
        if(part==Left || part==Right || part==Move) openNote(n,e->pos());
    }
    QList<NoteSpan> spans;
    double dx() const {return double(width()-gutter)/columns;}
    int rows() const {return qBound(8,(height()-ruler)/11,16);}
    double dy() const {return double(height()-ruler)/rows();}
    double x(int tick) const {return gutter+double(tick-offset)*dx()/grid;}
    int key(int y) const {return first+rows()-1-qBound(0,int((y-ruler)/dy()),rows()-1);}
    QRectF box(const NoteSpan &n) const {
        return {x(n.start)+1,ruler+(first+rows()-1-n.key)*dy()+1,qMax(5.,x(n.end)-x(n.start)-2),dy()-2};
    }
    bool visible(const NoteSpan &n) const {
        return (track<0 || track==n.track) && (channel<0 || channel==n.channel) &&
            n.key>=first && n.key<first+rows() && n.end>offset && n.start<offset+grid*columns;
    }
    Drag hit(QPoint pt,NoteSpan *found=nullptr) const {
        if(pt.x()<gutter || pt.y()<ruler) return Idle;
        for(auto it=spans.crbegin();it!=spans.crend();++it) if(visible(*it)) {
            const auto r=box(*it);
            if(!r.adjusted(-1,-1,1,1).contains(pt)) continue;
            if(found) *found=*it;
            auto edge=qMin(6.,r.width()*.26);
            if(pt.x()<=r.left()+edge) return Left;
            if(pt.x()>=r.right()-edge) return Right;
            return Move;
        }
        return Insert;
    }
    void view(int tick,int pitch) {
        offset=qBound(0,tick,topTick-columns*grid);
        if(first!=qBound(0,pitch,128-rows())) {
            first=qBound(0,pitch,128-rows());
            range(first);
        }
        update();
    }
    void mousePressEvent(QMouseEvent *e) override {
        if(drag!=Idle) return;
        setFocus();
        origin=e->pos(); originPitch=first;originTick=offset;
        if(e->button()==Qt::MiddleButton) {drag=Pan;setCursor(Qt::ClosedHandCursor);return;}
        if(e->button()!=Qt::LeftButton || !enabled()) return;
        if(origin.x()>=gutter && origin.y()<ruler) {
            cursor=offset+int((origin.x()-gutter)/dx())*grid;
            seek(cursor);update();return;
        }
        drag=hit(origin,&picked);
        focused=(drag==Left || drag==Right || drag==Move)?picked.on:-1;
        update();
        draft=picked;
        if(drag==Move) setCursor(Qt::ClosedHandCursor);
    }
    void dragTo(QPoint pt,Qt::KeyboardModifiers mods) {
        const double delta=(pt.x()-origin.x())/dx();
        if(drag==Pan) {
            view(originTick-qRound(delta)*grid,originPitch+qRound((pt.y()-origin.y())/dy()));
        } else if(drag==Left || drag==Right || drag==Move) {
            const int shift=mods&Qt::AltModifier?qRound(delta*grid):qRound(delta)*grid;
            draft=picked;
            if(drag==Left) draft.start=qBound(0,picked.start+shift,qMax(0,picked.end-1));
            if(drag==Right) draft.end=qBound(picked.start+1,picked.end+shift,topTick);
            if(drag==Move) {
                int ticks=qBound(-picked.start,shift,topTick-picked.end);
                draft.start+=ticks;draft.end+=ticks;
                draft.key=qBound(0,picked.key+qRound((origin.y()-pt.y())/dy()),127);
            }
            update();
        }
    }
    void mouseMoveEvent(QMouseEvent *e) override {
        if(drag!=Idle) {dragTo(e->pos(),e->modifiers());return;}
        const auto h=hit(e->pos());
        setCursor(h==Left || h==Right ? Qt::SizeHorCursor : h==Move ? Qt::OpenHandCursor : Qt::CrossCursor);
    }
    void mouseReleaseEvent(QMouseEvent *e) override {
        if(drag==Idle || e->button()!=(drag==Pan?Qt::MiddleButton:Qt::LeftButton)) return;
        dragTo(e->pos(),e->modifiers());
        const auto action=drag;
        cancel();
        if(action==Pan || !enabled()) return;
        if(action==Insert) add((offset/grid+int((origin.x()-gutter)/dx()))*grid,key(origin.y()));
        else if(action!=Idle && (draft.start!=picked.start || draft.end!=picked.end || draft.key!=picked.key))
            edit(draft);
    }
    int wheelDelta=0;
    void wheelEvent(QWheelEvent *e) override {
        if(drag!=Idle) return;
        wheelDelta+=e->angleDelta().y();
        const int steps=wheelDelta/120;
        wheelDelta%=120;
        if(e->modifiers()&Qt::ShiftModifier) view(offset-steps*grid*4,first);
        else if(e->modifiers()&Qt::AltModifier) view(offset,first+steps*2);
        else {
            const int old=columns;
            columns=qBound(4,columns-steps*4,64);
            view(offset+qRound((old-columns)*qBound(0.,(e->position().x()-gutter)/(width()-gutter),1.))*grid,first);
        }
        e->accept();
    }
    void keyPressEvent(QKeyEvent *e) override {
        if(e->key()==Qt::Key_Menu || (e->key()==Qt::Key_F10 && e->modifiers()==Qt::ShiftModifier)) {
            keyboardMenu();return;
        }
        if(e->matches(QKeySequence::Delete) && drag==Idle && enabled()) {deleteFocused();return;}
        if(e->key()==Qt::Key_Escape && drag!=Idle) {cancel();return;}
        if(e->key()==Qt::Key_Home) {columns=32;view(0,first);return;}
        QWidget::keyPressEvent(e);
    }
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        const auto pal=palette();
        p.fillRect(rect(),pal.base());
        auto font=p.font();font.setPixelSize(qBound(9,int(dy())-1,13));p.setFont(font);
        for(int i=0;i<rows();++i) {
            const int pitch=first+rows()-1-i;
            auto name=noteName(pitch);
            const int y=ruler+int(i*dy());
            if(name.contains("♯")) p.fillRect(0,y,width(),qCeil(dy()),pal.alternateBase());
            if(pressed.contains(pitch)) {
                p.fillRect(0,y,width(),qCeil(dy()),QColor(246,164,50,45));
                p.fillRect(0,y,gutter,qCeil(dy()),QColor("#ffc266"));
                p.setPen(QColor("#302314"));
            } else p.setPen(pal.text().color());
            p.drawText(QRectF(0,y,gutter-1,dy()),Qt::AlignCenter,name);
            p.setPen(pal.mid().color());p.drawLine(gutter,y,width(),y);
        }
        for(int i=0;i<columns;++i) {
            int at=gutter+qRound(i*dx()),beat=offset/grid+i;
            p.setPen(beat%4 ? pal.mid().color() : pal.placeholderText().color());
            p.drawLine(at,ruler,at,height());
            if(beat%4==0) {
                p.setPen(pal.text().color());p.drawText(QRectF(at+2,0,4*dx()-2,ruler),Qt::AlignVCenter,QString::number(beat+1));
            }
        }
        p.setClipRect(gutter,ruler,width()-gutter,height()-ruler);
        const bool moving=drag==Move || drag==Left || drag==Right;
        auto draw=[&](const NoteSpan &n,bool active) {
            const auto r=box(n);
            QColor fill=QColor::fromHsv((167+n.track*59+n.channel*23)%360,140,pal.base().color().lightness()>145?168:231);
            if(omitted.contains(n.on)) fill=QColor("#ff856e");
            p.setPen(active?QPen(pal.text(),1):QPen(Qt::NoPen));
            p.setBrush(fill);p.drawRoundedRect(r,2,2);
            if(r.width()>12) {
                p.setPen(QColor(0,0,0,130));
                for(double a:{r.left()+3,r.right()-3}) p.drawLine(QPointF(a,r.top()+2),QPointF(a,r.bottom()-2));
            }
        };
        for(const auto &n:spans) if(visible(n) && (!moving || n.on!=picked.on)) draw(n,n.on==focused);
        if(moving) draw(draft,true);
        if(!live) {
            const int pos=qRound(x(playhead>=0?playhead:cursor));
            if(pos>=gutter && pos<width()) {
                p.setClipRect(gutter,0,width()-gutter,height());
                const auto color=playhead>=0?QColor("#ffc266"):pal.highlight().color();
                p.setPen(QPen(color,2));p.drawLine(pos,0,pos,height());
                p.setBrush(color);p.drawPolygon(QPolygon{{pos-4,0},{pos+4,0},{pos,6}});
            }
            return;
        }
        // Pending notes are independent of the selected source track.
        p.setPen(Qt::NoPen);
        for(auto n:*live) {
            if(n.off<0) n.end=qMax(head,n.start+1);
            if(n.end<=offset || n.start>=offset+columns*grid || n.key<first || n.key>=first+rows()) continue;
            p.setBrush(n.off<0?QColor("#ffc266"):QColor("#ff737f"));
            p.drawRoundedRect(box(n),2,2);
        }
        p.setClipRect(gutter,0,width()-gutter,height());
        const int px=qRound(x(head));
        p.setPen(QPen(QColor("#ff5368"),2));
        p.drawLine(px,0,px,height());
        p.setBrush(QColor("#ff5368"));
        p.drawPolygon(QPolygon{{px-4,0},{px+4,0},{px,6}});
    }
    const QList<NoteSpan> *live=nullptr;
    QSet<int> pressed;
    int head=0;
public:
    int cursor=0,playhead=-1;
    QSet<int> omitted;
    std::function<void(int)> seek;
    void highlight(QSet<int> keys,int pitch=-1) {
        pressed=std::move(keys);
        if(pitch>=0 && (pitch<first || pitch>=first+rows())) view(offset,pitch-rows()/2);
        update();
    }
    void follow(int tick,int pitch=-1) {
        int left=offset;
        if(tick<left || tick>=left+columns*grid)
            left=qMax(0,tick/grid-columns/4)*grid;
        view(left,pitch>=0 && (pitch<first || pitch>=first+rows()) ? pitch-rows()/2 : first);
    }
    void recordingFrame(const QList<NoteSpan> *notes,int tick=0) {
        live=notes;head=tick;
        if(live && drag!=Pan) follow(tick);
        update();
    }
    int track=-1,channel=-1,first=58,grid=125;
    std::function<void(int,int)> add;
    std::function<void(int)> openEvent,eraseNote;
    void deleteFocused() {
        for(const auto &n:spans)if(visible(n) && focused==n.on){eraseNote(focused);return;}
    }
    std::function<void(int)> range;
    std::function<void(int)> limit;
    void resizeEvent(QResizeEvent *) override {
        if(limit) limit(128-rows());
    }
    std::function<void(NoteSpan)> edit;
    std::function<bool()> enabled;
    void cancel() {drag=Idle;setCursor(Qt::CrossCursor);update();}
    void refresh(const Song &s) {
        if(noteMenu) noteMenu->close();
        cancel();focused=-1;spans=s.notes();
    }
    void hideEvent(QHideEvent *) override {cancel();}
    void reset() {offset=0;columns=32;cancel();}
    Timeline() {
        setMinimumSize(310,102);
        setObjectName("MidiTimeline");
        setFocusPolicy(Qt::StrongFocus);setMouseTracking(true);
        setAccessibleName("MIDI piano roll");
        setToolTip("Click the ruler for playback start. Coral notes may be lost in conversion. Click empty space to add. Drag a note or either edge. Alt gives tick precision. Middle-drag to pan. Wheel zooms, Shift+wheel scrolls time and Alt+wheel scrolls pitch. Home resets the view. Esc cancels a drag. Right-click a note or press Shift+F10 to edit its events.");
    }
};

class ControllerPlot final : public QWidget {
public:
    QJsonArray existing;
    bool smooth=false;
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
            const int v=rampValue(low,high,start,end,tick,smooth);
            const auto pt=at(tick,v);
            if(!prev.isNull()) {p.drawLine(prev,QPointF(pt.x(),prev.y()));p.drawLine(QPointF(pt.x(),prev.y()),pt);}
            if(tick==start || tick==end) p.drawEllipse(pt,5,5);
            prev=pt;
            if(tick==end) break;
        }
    }
};

class PianoKey final : public QPushButton {
public:
    using QPushButton::QPushButton;
    void paintEvent(QPaintEvent *e) override {
        QPushButton::paintEvent(e);
        if(!property("held").toBool()) return;
        QPainter p(this);
        p.setPen(Qt::NoPen);p.setBrush(QColor("#ffc266"));
        p.drawRoundedRect(rect().adjusted(1,1,-1,-1),3,3);
        p.setPen(QColor("#302314"));p.drawText(rect(),Qt::AlignCenter,text());
    }
};

class MonitorLabel final : public QLabel {
public:
    using QLabel::QLabel;
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.setPen(palette().windowText().color());
        p.drawText(contentsRect(),alignment(),fontMetrics().elidedText(text(),Qt::ElideRight,contentsRect().width()));
    }
    bool event(QEvent *e) override {
        if(e->type()==QEvent::ToolTip) setToolTip(text());
        return QLabel::event(e);
    }
};

class Sequencer : public Editor, private Transport {
    struct Edit { Song song; QSet<int> muted; int track,arm; };
    QList<Edit> past,future;
    Edit snapshot() const {return {song,muted,trackId(),arm->currentIndex()};}
    void restoreEdit(Edit state) {
        song=std::move(state.song);muted=state.muted;modified=true;refresh();
        track->setCurrentIndex(state.track+1);arm->setCurrentIndex(state.arm);
        filterEvents();preview();
    }
    QString manifest,recoveryFile;
    bool modified=false,draining=false;
    qint64 snapshotAt=0;
    int savedEvents=0;
    QComboBox *recoveries=new QComboBox,*recordMode=new QComboBox,*arm=new QComboBox;
    QSpinBox *countField,*compensation,*cycle,*startAt;
    QCheckBox *onKey=new QCheckBox("First note"),*clickTrack=new QCheckBox("Metronome"),
              *solo=new QCheckBox("Solo selection"),*mute=new QCheckBox("Mute track");
    QSet<int> muted;
    QProgressBar *meter=new QProgressBar;
    QLabel *sustain=new QLabel("Pedal");
    QWidget *recordOptions=nullptr;
    const bool effect;
    QList<int> rows;
    QDir recoveryDir() const {return saved_items::recoveryDir(manifest);}
    bool recordingTake() const override {return recording;}
    void reloadTakes() override {if(!recording)listRecoveries();}
    void listRecoveries() {
        recoveries->clear();
        const auto dir=recoveryDir();
        const auto files=dir.entryInfoList({"*.mid"},QDir::Files|QDir::NoSymLinks,QDir::Time);
        for(const auto &file:files)
            recoveries->addItem(file.lastModified().toString("yyyy-MM-dd hh:mm:ss")+" · "+file.baseName().section('_',0,0),file.absoluteFilePath());
        if(files.isEmpty()) recoveries->addItem("No saved takes");
    }
    bool checkpointTake(const Song &draft) {
        auto dir=recoveryDir();
        if(!dir.mkpath(".")) return false;
        if(recoveryFile.isEmpty()) {
            auto title=name->text();
            title.replace(QRegularExpression("[^a-zA-Z0-9 -]"),"-");
            recoveryFile=dir.filePath(title+"_"+QUuid::createUuid().toString(QUuid::Id128)+".mid");
        }
        QSaveFile out(recoveryFile);
        const auto data=draft.bytes();
        return out.open(QIODevice::WriteOnly) && out.write(data)==data.size() && out.commit();
    }
    QTableWidget *table=new QTableWidget;
    Timeline *roll=new Timeline;
    QLabel *takeStatus=new QLabel;
    QList<PianoKey*> keyboard;
    qint64 lastFrame=0;
    QLabel *monitor=new MonitorLabel("Play a key or click the grid"),*summary=new QLabel,*report=new QLabel;
    QLineEdit *name=new QLineEdit;
    QComboBox *input=new QComboBox,*output=new QComboBox,*track=new QComboBox,*channel=new QComboBox,*voice=new QComboBox;
    QSpinBox *step,*offset,*velocity,*duration,*grid,*base;
    QPushButton *record,*play,*undo,*redo,*use;
    QCheckBox *thru=new QCheckBox("Thru"),*loop=new QCheckBox("Loop"),*clockOut=new QCheckBox("Send clock");
    QTimer timer,deviceWatch;
    QComboBox *chip=new QComboBox;
    const QSettings preferences{"PicoGameEngine","SceneStudio"};
    int gridTicks() const {
        return audio_preferences::ticks(song.division,preferences.value("midi/grid","1/16").toString());
    }
    bool refreshing=false;
    QBoxLayout *controls=nullptr,*transportStrip=nullptr;
    void resizeEvent(QResizeEvent *) override {
        if(transportStrip) transportStrip->setDirection(width()>=1000?QBoxLayout::LeftToRight:QBoxLayout::TopToBottom);
        if(controls) controls->setDirection(width()>=1000?QBoxLayout::LeftToRight:QBoxLayout::TopToBottom);
    }
    QComboBox *learn=new QComboBox;
    QCheckBox *allowSysEx=new QCheckBox("Receive SysEx");
    QLineEdit *exclusive=new QLineEdit;
    QCheckBox *sync=new QCheckBox("Record clock");
    QMap<QString,QVariantMap> mappings;
    QSet<QString> heldControls;
    QString inputKey() const {
        const auto label=input->currentText();
        const auto port=label.section(" · ",1);
        int matches=0;
        for(auto v:availableInputs) if(v.toString().section(" · ",1)==port) ++matches;
        const auto stable=matches==1 && !port.isEmpty()?port:label;
        return "midi/learn/"+QString::fromLatin1(stable.toUtf8().toHex());
    }
    void resetLearn() {
        learn->setCurrentIndex(0);
        heldControls.clear();
        const auto legacy="midi/learn/"+QString::fromLatin1(input->currentText().toUtf8().toHex());
        QSettings settings("PicoGameEngine","SceneStudio");
        if(legacy!=inputKey() && !settings.contains(inputKey()) && settings.contains(legacy))
            settings.setValue(inputKey(),settings.value(legacy));
        mappings[inputKey()]=settings.value(inputKey()).toMap();
    }
    int trackId() const {return track->currentIndex()-1;}
    int channelId() const {return channel->currentIndex()-1;}
    bool included(const Event &e) const {
        return (trackId()<0 || trackId()==e.track) &&
            (channelId()<0 || quint8(e.data[0])>=240 || (e.data[0]&15)==channelId());
    }
    TrackPlayer gamePlayer;
    QPushButton *gamePreview=nullptr,*publishButton=nullptr,*exportOriginal=nullptr;
    bool hasEdits() const override {return modified;}
    void arrangeTake() override {
        if(recording || !arrange) return;
        const auto data=score::fromMidi(source(),name->text());
        if(data.contains("error")) {report->setText(data["error"].toString());return;}
        arrange(data);
    }
    QJsonObject source() const override {
        return {{"song",song.json()},{"track",trackId()},{"channel",channelId()},
                {"mode",voice->currentData().toString()},{"startMs",offset->value()}};
    }
    void configurePublish(QString label) override {
        publishButton->setText(label);
        publishButton->setAccessibleName(QString(label).replace("&&","and"));
        publishButton->setVisible(!label.isEmpty());
    }
    void restoreSource(const QJsonObject &data) override {
        Song draft;
        if(!draft.fromJson(data["song"].toObject()).isEmpty()) {
            monitor->setText("Cannot read the editable source. Showing game tones.");
            return;
        }
        song=std::move(draft);
        refresh();
        track->setCurrentIndex(data["track"].toInt(-1)+1);
        channel->setCurrentIndex(data["channel"].toInt(-1)+1);
        voice->setCurrentIndex(qMax(0,voice->findData(data["mode"].toString("high"))));
        offset->setValue(data["startMs"].toInt());
        grid->setValue(gridTicks());duration->setValue(grid->value());
        roll->reset();preview();
        monitor->setText("Editable project arrangement");
    }
    QJsonObject conversion() const {
        return song.reduce(name->text(),step->value(),trackId(),channelId(),voice->currentData().toString(),offset->value());
    }
    void preview() {
        if(refreshing) return;
        roll->track=trackId();roll->channel=channelId();roll->first=base->value();
        if(roll->grid!=grid->value()) {roll->grid=grid->value();roll->reset();}
        roll->update();
        const auto result=conversion();
        QStringList warnings;
        for(auto text:result["warnings"].toArray()) warnings<<text.toString();
        use->setEnabled(!result.contains("error") && result["audible"].toBool() && !recording);
        gamePreview->setEnabled(use->isEnabled());
        publishButton->setEnabled(use->isEnabled());
        use->setToolTip(result.contains("error")?result["error"].toString():warnings.join(" "));
        publishButton->setToolTip("Apply the converted clip and save the scene. "+use->toolTip());
        roll->omitted.clear();
        for(auto v:result["omitted"].toArray()) roll->omitted.insert(v.toInt());
        report->setText(result.contains("error")?result["error"].toString():
            QString("%1 steps  ·  %2 bytes  ·  %3").arg(result["steps"].toInt()).arg(result["bytes"].toInt())
            .arg(warnings.isEmpty()?"One voice at a time":warnings.join(" ")));
        report->setToolTip(result["clip"].toString()+QString("\nPeak voices %1 · Muted steps %2 · Trimmed %3 ms · Max onset delay %4 ms")
            .arg(result["peakVoices"].toInt()).arg(result["mutedSteps"].toInt())
            .arg(result["trimmedMs"].toDouble(),0,'f',1).arg(result["maxOnsetDelayMs"].toDouble(),0,'f',1));
    }
    void refresh() {
        roll->refresh(song);
        exportOriginal->setEnabled(song.hasOriginal());
        exportOriginal->setToolTip(song.hasOriginal()
            ?"Save a byte-for-byte copy of the imported MIDI file without your edits."
            :"Import a MIDI file to keep an original. Export MIDI saves the current events.");
        refreshing=true;
        const int chosen=trackId();
        track->clear();track->addItem("All tracks");
        for(int i=0;i<song.tracks;++i) track->addItem(QString("Track %1").arg(i+1));
        track->setCurrentIndex(qBound(song.format==2?1:0,chosen+1,song.tracks));
        summary->setText(QString("Format %1   ·   %2   ·   %3 events   ·   %4")
            .arg(song.format).arg(song.tracks==1?QString("1 track"):QString("%1 tracks").arg(song.tracks)).arg(song.events.size())
            .arg(song.division&32768?"SMPTE":QString("%1 PPQ").arg(song.division)));
        undo->setEnabled(!past.isEmpty());redo->setEnabled(!future.isEmpty());
        const int chosenArm=arm->currentIndex();
        arm->clear();
        for(int i=0;i<song.tracks;++i) arm->addItem(QString("Track %1").arg(i+1));
        arm->setCurrentIndex(qBound(0,chosenArm,song.tracks-1));
        muted.removeIf([this](int i){return i>=song.tracks;});
        refreshing=false;filterEvents();preview();
    }
    int eventIndex(int row) const {return rows.value(row,-1);}
    void filterEvents() {
        if(refreshing) return;
        const QSignalBlocker block(mute);
        mute->setEnabled(trackId()>=0);mute->setChecked(muted.contains(trackId()));
        table->clearContents();table->setCurrentCell(-1,-1);
        rows.clear();
        int matches=0;
        for(int j=0;j<song.events.size();++j) if(included(song.events[j])) {
            ++matches;
            if(rows.size()<5000) rows.append(j);
        }
        table->setRowCount(rows.size());
        for(int i=0;i<rows.size();++i) {
            const auto &e=song.events[rows[i]];
            QStringList row{QString::number(e.track+1),QString::number(e.tick),QString::number(e.ms,'f',1),
                            describe(e.data).left(120),QString::fromLatin1(e.data.left(64).toHex(' '))};
            for(int j=0;j<row.size();++j) table->setItem(i,j,new QTableWidgetItem(row[j]));
        }
        table->setToolTip(matches>5000?"First 5000 matching events shown. Export MIDI keeps all events.":"Events in the chosen track and channel.");
    }
    void change(Song draft,int removedTrack=-1) {
        if(recording) {monitor->setText("Stop recording before editing.");return;}
        stop();
        auto issue=draft.prepare();
        if(!issue.isEmpty()) {monitor->setText(issue);return;}
        past.append(snapshot());
        if(removedTrack>=0) {
            QSet<int> remaining;
            for(int i:muted)if(i!=removedTrack)remaining.insert(i>removedTrack?i-1:i);
            muted=remaining;
            if(arm->currentIndex()>removedTrack)arm->setCurrentIndex(arm->currentIndex()-1);
        }
        if(past.size()>20) past.removeFirst();
        future.clear();
        song=std::move(draft);modified=true;
        refresh();
    }
    void addNote(int tick,int key) {
        Song draft=song;
        int ch=qMax(0,channelId()),t=qMax(0,trackId());
        draft.events.append(Event{t,tick,QByteArray(1,char(144+ch))+char(key)+char(velocity->value())});
        draft.events.append(Event{t,tick+duration->value(),QByteArray(1,char(128+ch))+char(key)+char(0)});
        change(draft);
    }
    void patternDialog(bool drums,int eventRow=-1) {
        if(recording) return;
        const Song source=song;
        int target=qMax(0,trackId()),ch=channelId(),tick=startAt->value();
        if(eventRow>=0) {
            const int index=eventRow;
            if(index<0) return;
            const auto &e=source.events[index];
            target=e.track;ch=e.data[0]&15;tick=e.tick;
            for(const auto &n:source.notes()) if(n.off==index) {tick=n.start;break;}
        }
        const int interval=grid->value();
        auto &dialog=*new ToolForm(this);
        dialog.setObjectName(drums?"DrumGrid":"NoteRange");
        dialog.setWindowTitle(drums?"Drum grid":"Edit note range");
        auto &layout=*new QVBoxLayout(&dialog);
        auto &heading=dialog.control<QLabel>(QString("Track %1 · %2 · From tick %3 · Grid %4")
            .arg(target+1).arg(drums?"Channel 10":ch<0?"All channels":QString("Channel %1").arg(ch+1)).arg(tick).arg(interval));
        layout.addWidget(&heading);
        QJsonObject args{{"track",target},{"channel",drums?9:ch},{"start",tick},{"grid",interval}};
        QMap<QString,QSpinBox*> fields;
        const int strength=velocity->value();
        auto &cells=dialog.control<QTableWidget>();
        cells.setVisible(drums);
        if(drums) {
            const QList<int> keys{36,38,39,42,46,45,50,49};
            cells.setObjectName("DrumSteps");
            cells.setRowCount(keys.size());cells.setColumnCount(16);
            cells.setVerticalHeaderLabels({"Kick","Snare","Clap","Closed hat","Open hat","Low tom","High tom","Crash"});
            cells.horizontalHeader()->setMinimumSectionSize(26);
            cells.horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
            cells.setMinimumSize(548,264);
            cells.setToolTip("Click a checkbox or press Space to add or remove a strike. Existing hits keep their velocity. Set Play from tick and Grid before opening.");
            QSet<int> hits;
            for(const auto &n:source.notes()) if(n.track==target && n.channel==9 && n.start>=tick &&
                    n.start<tick+16*interval && (n.start-tick)%interval==0)
                hits.insert(n.key*16+(n.start-tick)/interval);
            for(int r=0;r<keys.size();++r) for(int c=0;c<16;++c) {
                auto *item=new QTableWidgetItem;
                item->setFlags(Qt::ItemIsUserCheckable|Qt::ItemIsEnabled|Qt::ItemIsSelectable);
                item->setData(Qt::UserRole,keys[r]);
                const bool on=hits.contains(keys[r]*16+c);
                item->setData(Qt::UserRole+1,on);
                item->setCheckState(on?Qt::Checked:Qt::Unchecked);
                cells.setItem(r,c,item);
            }
            layout.addWidget(&cells);
        } else {
            auto &form=*new QFormLayout;
            auto field=[&](QString label,QString key,int min,int max,int value) {
                auto *box=new QSpinBox;
                box->setObjectName(key);box->setRange(min,max);box->setValue(value);
                fields.insert(key,box);form.addRow(label,box);
            };
            field("End tick (exclusive)","end",tick+1,0x0fffffff,tick+16*interval);
            field("Quantize strength %","strength",0,100,100);
            field("Swing % of one grid step","swing",0,75,0);
            field("Transpose by semitones","transpose",-36,36,0);
            field("Velocity (0 keeps original)","velocity",0,127,0);
            layout.addLayout(&form);
        }
        auto &info=dialog.control<QLabel>(drums?QString("Check to add at velocity %1. Uncheck to remove. Off-grid strikes stay unchanged.").arg(velocity->value()):
            "Only note starts in the selection move. Lengths stay unchanged.");
        info.setWordWrap(true);layout.addWidget(&info);
        auto &buttons=dialog.control<QDialogButtonBox>(QDialogButtonBox::Apply|QDialogButtonBox::Cancel);
        layout.addWidget(&buttons);
        connect(&buttons,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);
        connect(buttons.button(QDialogButtonBox::Apply),&QPushButton::clicked,&dialog,[=,&dialog,&cells,&info]() mutable {
            if(recording || song.json()!=source.json()) {info.setText("Song changed. Cancel and reopen.");return;}
            if(drums) {
                QJsonArray changes;
                for(int r=0;r<cells.rowCount();++r) for(int c=0;c<16;++c) {
                    const auto *item=cells.item(r,c);
                    bool on=item->checkState()==Qt::Checked;
                    if(on!=item->data(Qt::UserRole+1).toBool())
                        changes.append(QJsonArray{item->data(Qt::UserRole).toInt(),c,on?strength:0});
                }
                if(changes.isEmpty()) {dialog.reject();return;}
                args["hits"]=changes;
            } else for(auto i=fields.begin();i!=fields.end();++i) args[i.key()]=i.value()->value();
            auto draft=source;
            const auto issue=editPattern(draft,args);
            if(!issue.isEmpty()) {info.setText(issue);return;}
            change(draft);dialog.accept();
        });
        dialog.present();
        if(drums)cells.setFocus();else fields.value("end")->setFocus();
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
        auto &dialog=*new ToolForm(this);
        dialog.setObjectName("ControllerLane");
        dialog.setWindowTitle("Controller lane");
        dialog.resize(640,398);
        auto &layout=*new QVBoxLayout(&dialog);
        auto &fields=*new QGridLayout;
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
        auto &control=dialog.control<QComboBox>();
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
        auto &smooth=dialog.control<QCheckBox>("Smooth ramp");
        fields.addWidget(&smooth,2,4,1,2);
        auto &plot=dialog.control<ControllerPlot>();
        layout.addWidget(&plot,1);
        auto &info=dialog.control<QLabel>();
        info.setWordWrap(true);
        layout.addWidget(&info);
        auto &buttons=dialog.control<QDialogButtonBox>(QDialogButtonBox::Cancel);
        auto *clear=buttons.addButton("Clear range",QDialogButtonBox::DestructiveRole);
        auto *apply=buttons.addButton("Apply ramp",QDialogButtonBox::AcceptRole);
        apply->setObjectName("LaneApply");
        layout.addWidget(&buttons);
        auto input=[=,&control,&smooth] {
            return QJsonObject{{"track",tr->value()-1},{"channel",channelBox->value()-1},{"controller",control.currentData().toInt()},
                {"smooth",smooth.isChecked()},{"start",first->value()},{"end",last->value()},{"spacing",interval->value()},{"from",from->value()},
                {"to",first->value()==last->value()?from->value():to->value()}};
        };
        auto refreshPlot=[=,&plot,&smooth,&info] {
            plot.smooth=smooth.isChecked();plot.start=first->value();plot.end=last->value();plot.spacing=interval->value();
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
        connect(&smooth,&QCheckBox::toggled,&dialog,refreshPlot);
        auto refreshLane=[=,&plot] {
            plot.existing=source.lane(input())["points"].toArray();
            refreshPlot();
        };
        plot.setPoint=[=](bool left,int value){(left || first->value()==last->value()?from:to)->setValue(value);};
        for(auto *box:{tr,channelBox,first,last}) connect(box,&QSpinBox::valueChanged,&dialog,refreshLane);
        for(auto *box:{interval,from,to}) connect(box,&QSpinBox::valueChanged,&dialog,refreshPlot);
        connect(&control,&QComboBox::currentIndexChanged,&dialog,[=](int i) {
            for(auto *box:{from,to}) {box->setMaximum(i?127:16383);box->setValue(i?100:8192);}
            refreshLane();
        });
        auto commit=[=,&info,&dialog](const QString &operation) {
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
        connect(apply,&QPushButton::clicked,&dialog,[commit]{commit("ramp");});
        connect(clear,&QPushButton::clicked,&dialog,[commit]{commit("clear");});
        connect(&buttons,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);
        refreshLane();
        dialog.present();
        control.setFocus();
    }
    void eventEditor(int row) {
        if(recording || row>=song.events.size()) return;
        auto &d=*new ToolForm(this);
        d.setObjectName("MidiEvent");
        d.setWindowTitle(row<0?"Add MIDI event":"Edit MIDI event");
        auto &form=*new QFormLayout(&d);
        auto &t=d.control<QSpinBox>(),&tick=d.control<QSpinBox>();
        t.setRange(1,song.tracks);
        tick.setRange(0,0x0fffffff);
        auto &bytes=d.control<QLineEdit>();
        if(row>=0) {
            auto e=song.events[row];t.setValue(e.track+1);tick.setValue(e.tick);bytes.setText(e.data.toHex(' '));
        } else {t.setValue(qMax(0,trackId())+1);bytes.setText("b0 07 64");}
        form.addRow("Track",&t);form.addRow("Tick",&tick);form.addRow("Event bytes (hex)",&bytes);
        form.addRow(new QLabel("Examples   90 3c 64  ·  note on      b0 40 7f  ·  sustain"));
        auto &buttons=d.control<QDialogButtonBox>(QDialogButtonBox::Apply|QDialogButtonBox::Cancel);
        auto &error=d.control<QLabel>();
        error.setWordWrap(true);
        form.addRow(&error);
        form.addRow(&buttons);
        connect(&buttons,&QDialogButtonBox::rejected,&d,&QDialog::reject);
        connect(buttons.button(QDialogButtonBox::Apply),&QPushButton::clicked,&d,
                [this,row,original=song.json(),&bytes,&t,&tick,&d,&error]{
            if(recording || original!=song.json()){error.setText("Song changed. Cancel and reopen.");return;}
            auto raw=bytes.text().remove(' ').toLower().toLatin1();
            auto data=QByteArray::fromHex(raw);
            if(raw.isEmpty() || raw!=data.toHex()) {error.setText("Enter pairs of hex digits.");return;}
            Song draft=song;
            Event e{t.value()-1,tick.value(),data};
            if(row<0) draft.events.append(e);else draft.events[row]=e;
            auto issue=draft.prepare();
            if(!issue.isEmpty()){error.setText(issue);return;}
            change(draft);
            d.accept();
        });
        d.present();
        bytes.setFocus();
    }
    void loadFile(QString path,bool recovery=false) {
        if(path.isEmpty()) return;
        QFile file(path);Song draft;
        QString report;
        auto issue=studio_tracker::isModule(path)?studio_tracker::read(path,draft,report):
            (!file.open(QIODevice::ReadOnly) || file.size()>8388608)?QString("Cannot read MIDI (8 MiB limit)."):draft.read(file.readAll(),!recovery);
        if(!issue.isEmpty()) {monitor->setText(issue);return;}
        change(draft);
        recoveryFile.clear();lastRecovery={};
        roll->reset();startAt->setValue(0);muted.clear();mute->setChecked(false);
        const bool module=studio_tracker::isModule(path);
        track->setCurrentIndex(song.format==2 || module?1:0);
        channel->setCurrentIndex(0);
        auto title=QFileInfo(path).completeBaseName();
        title.replace(QRegularExpression("[^A-Za-z0-9_]"),"_");
        if(!title.isEmpty() && title.at(0).isDigit()) title.prepend('_');
        if(!recovery && !title.isEmpty()) name->setText(title.left(20));
        step->setValue(song.suggestedStep(trackId(),step->value()));
        offset->setValue(0);
        monitor->setText(report.isEmpty()?QFileInfo(path).fileName():report);
        grid->setValue(gridTicks());
        duration->setValue(grid->value());
    }
    enum class Export { Midi, Original, Project, Wav };
    void saveFile(Export kind) {
        const bool wav=kind==Export::Wav,original=kind==Export::Original;
        if(recording || (original && !song.hasOriginal())) return;
        QString suggested=name->text()+(wav?".wav":original?"-original.mid":".mid");
        if(kind==Export::Project) {
            QDir root=QFileInfo(manifest).absoluteDir();
            suggested=root.filePath((effect?"assets/audio/sfx/":"assets/audio/music/")+QFileInfo(suggested).fileName());
        }
        auto path=chooseSavePath(this,wav?"Render WAV":original?"Export Original MIDI":"Export MIDI",suggested,
                                 wav?"Wave (*.wav)":"MIDI (*.mid);;MIDI (*.midi)");
        if(path.isEmpty()) return;
        auto data=wav?song.render(trackId(),channelId(),chip->currentData().toString()):song.bytes(original);
        if(data.isEmpty()) {monitor->setText("Choose a nonempty sequence up to three minutes long.");return;}
        QSaveFile file(path);
        if(!file.open(QIODevice::WriteOnly) || file.write(data)!=data.size() || !file.commit()) monitor->setText(file.errorString());
        else {if(!wav && !original) modified=false;monitor->setText("Saved "+QFileInfo(path).fileName());}
    }
    QJsonArray availableInputs;
    bool desktopSession() const {
        return !QStringList{"--mcp","--mcp-ui","--mcp-device"}.contains(qApp->arguments().value(1));
    }
    void portsChanged(bool save=false) {
        echoes.clear();thru->setChecked(false);allowSysEx->setChecked(false);exclusive->clear();
        stop();
        auto issue=portsIO.connect(input->currentData().toString(),output->currentData().toString());
        if(!issue.isEmpty()) {
            monitor->setText(issue);
            QSignalBlocker a(input),b(output);input->setCurrentIndex(0);output->setCurrentIndex(0);
        } else {
            if(save) issue=rememberInput(availableInputs,input->currentIndex()?input->currentData().toString():"virtual");
            monitor->setText(issue.isEmpty() ? "Ready · "+input->currentText() : issue);
        }
        deviceWatch.stop();
        if(desktopSession() && preferences.value("midi/preferredInput","virtual")!="virtual") deviceWatch.start(1500);
        resetLearn();
    }
    void listPorts(QJsonObject p={},bool reconnect=false) {
        const auto priorOutput=output->currentData();
        if(p.isEmpty()) p=ports();
        availableInputs=p["inputs"].toArray();
        QSignalBlocker a(input),b(output);
        input->clear();input->addItem("On-screen keys");
        output->clear();output->addItem("Desktop synth");
        if(desktopSession()) {
            for(auto v:availableInputs) input->addItem(v.toString(),v.toString());
            for(auto v:p["outputs"].toArray()) output->addItem(v.toString(),v.toString());
            input->setCurrentIndex(qMax(0,input->findData(p["availableInput"].toString())));
            if(reconnect) output->setCurrentIndex(qMax(0,output->findData(priorOutput)));
        }
        portsChanged();
        if(!desktopSession() || p["preferredInput"]=="virtual")
            monitor->setText("Choose input in Devices or use the keys below");
        else if(p["availableInput"]=="virtual")
            monitor->setText("Keyboard unavailable · on-screen keys active");
    }
    void displayKeys(int pitch=-1) {
        QSet<int> keys;
        for(auto it=held.cbegin();it!=held.cend();++it) keys.insert(it.key()%128);
        for(int i=0;i<keyboard.size();++i) {
            auto *key=keyboard[i];
            const bool down=keys.contains(60+i);
            if(key->property("held").toBool()!=down) {key->setProperty("held",down);key->update();}
        }
        roll->highlight(keys,pitch);
    }
    void updateTake() {
        lastFrame=elapsed.elapsed();
        const auto ms=recordedMs();
        const auto time=QString("%1:%2.%3").arg(ms/60000,2,10,QChar('0'))
            .arg(ms/1000%60,2,10,QChar('0')).arg(ms/100%10);
        const auto count=liveNotes.size();
        QString status=full?"Limit reached":missingClock()?(lastPulse<0?"Waiting for clock":"Clock lost"):
            beatsLeft()?QString("Count in  %1").arg(beatsLeft()):waitKey?"Waiting for note":
            time+QString("  ·  %1 %2").arg(count).arg(count==1?"note":"notes");
        if(loopTicks && !waitKey && !beatsLeft()) status.prepend(QString("Pass %1  ·  ").arg(1+absoluteTick()/loopTicks));
        if(takeStatus->text()!="REC  "+status) {
            takeStatus->setText("REC  "+status);
            takeStatus->setAccessibleName("Recording · "+status);
        }
        takeStatus->setToolTip(QString("%1 events captured on track %2 · %3 clock losses · Longest host poll gap %4 ms")
            .arg(take.size()).arg(target+1).arg(clockLosses).arg(maxPollGap));
        roll->recordingFrame(&liveNotes,positionTick());
    }
    void drain(int limit=4096) {
        if(draining) return;
        draining=true;
        for(int i=0;i<limit;++i) {
            auto bytes=portsIO.receive();
            if(bytes.isEmpty()) break;
            incoming(bytes);
        }
        draining=false;
    }
    void stop() {
        gamePlayer.stop();
        if(recording) {drain();closeLoopNotes();}
        const bool wasRecording=recording;
        roll->playhead=-1;
        meter->setValue(0);sustain->setVisible(false);
        const bool commit=recording && !take.isEmpty();
        halt(clockOut->isChecked());
        displayKeys();
        if(wasRecording) {
            roll->recordingFrame(nullptr);
            takeStatus->hide();undo->show();redo->show();recordOptions->setEnabled(true);
            monitor->setText("No MIDI events received · check Devices");
        }
        if(commit) {
            Song draft;
            auto issue=finishRecording(draft);
            if(issue.isEmpty()) {
                change(draft);
                track->setCurrentIndex(target+1);
                arm->setCurrentIndex(target);
                muted.remove(target);mute->setChecked(false);
                startAt->setValue(0);
                if(!liveNotes.isEmpty()) {
                    int earliest=liveNotes.first().start;
                    for(const auto &n:std::as_const(liveNotes)) earliest=qMin(earliest,n.start);
                    const auto it=std::find_if(song.events.cbegin(),song.events.cend(),[this,earliest](const Event &e){
                        return e.track==target && e.tick==earliest;
                    });
                    if(it!=song.events.cend()) {
                        offset->setValue(mode=="overdub"?0:int(it->ms));
                        if(mode!="overdub") startAt->setValue(earliest);
                    }
                }
                channel->setCurrentIndex(0);
                if(!liveNotes.isEmpty()) roll->follow(liveNotes.first().start,liveNotes.first().key);
                monitor->setText(full?"Take truncated at the event limit.":
                    QString("Track %1  ·  %2 %3  ·  %4 %5").arg(target+1).arg(liveNotes.size())
                        .arg(liveNotes.size()==1?"note":"notes").arg(take.size()+pendingCount)
                        .arg(take.size()+pendingCount==1?"event":"events"));
                if(!checkpointTake(song)) monitor->setText("Recovery save failed · export MIDI before leaving");
                else {lastRecovery=song.json();recoveryFile.clear();}
                listRecoveries();
            } else monitor->setText(issue);
        }
        if(wasRecording) clearTake();
        sync->setEnabled(true);
        record->setText("Record");play->setEnabled(true);preview();
    }
    void start() {
        stop();
        auto issue=playSong(solo->isChecked()?trackId():-1,channelId(),chip->currentData().toString(),
                            output->currentIndex()==0,clockOut->isChecked(),startAt->value(),muted);
        if(!issue.isEmpty()) monitor->setText(issue);
    }
    void beginTake() {
        if(recording) {stop();return;}
        stop();
        drain();
        if(recording) return;
        const auto issue=beginRecording({{"mode",recordMode->currentData().toString()},
            {"track",arm->currentIndex()},{"firstNote",onKey->isChecked()},
            {"clock",sync->isChecked()},{"countIn",countField->value()},
            {"latencyMs",compensation->value()},{"metronome",clickTrack->isChecked()},
            {"loopTicks",cycle->value()}});
        if(!issue.isEmpty()) {monitor->setText(issue);return;}
        recoveryFile.clear();snapshotAt=0;savedEvents=0;
        sync->setEnabled(false);recordOptions->setEnabled(false);
        undo->hide();redo->hide();takeStatus->show();
        monitor->setText(input->currentText()+"  ·  waiting for input");
        roll->cancel();roll->follow(0);
        updateTake();
        record->setText("End take");play->setEnabled(false);preview();
    }
    void incoming(QByteArray bytes) {
        if(bytes.isEmpty()) return;
        auto s=quint8(bytes[0]);
        if(systemExclusive(bytes)) {
            if(allowSysEx->isChecked())monitor->setText("SysEx · "+bytes.toHex(' '));
            return;
        }
        if(sync->isChecked() && transportMessage(bytes)) {
            if((s==250 || s==251 || s==242) && !recording)beginTake();
            transport(bytes);displayKeys();
            return;
        }
        if(!channelEvent(bytes)) return;
        if(thru->isChecked() && echo(bytes))return;
        monitor->setText(describe(bytes)+"  ·  "+bytes.toHex(' '));
        if((s&0xe0)==128 || (s&0xf0)==176) {
            auto id=controlId(bytes);
            auto &map=mappings[inputKey()];
            bool down=pressed(bytes);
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
                case 6:stop();portsIO.panic();break;
                case 7:stop();startAt->setValue(0);break;
                case 8:clickTrack->toggle();click=clickTrack->isChecked();break;
                }
                return;
            }
        }
        if(thru->isChecked() && (input->currentData()==output->currentData() || !forward(bytes))) {
            thru->setChecked(false);monitor->setText("Thru needs a different, connected output.");
        }
        capture(bytes);
        const bool down=(s&240)==144 && bytes[2];
        if((s&224)==128) {
            int peak=0;
            for(const auto &keys:std::as_const(held)) for(int v:keys) peak=qMax(peak,v);
            meter->setValue(peak);
        }
        sustain->setVisible(!pedal.isEmpty());
        if((s&224)==128 || ((s&240)==176 && (bytes[1]==64 || bytes[1]==120 || bytes[1]==123))) {
            displayKeys(down?int(bytes[1]):-1);
            if(recording) updateTake();
            monitorInput(bytes,chip->currentData().toString(),
                         !output->currentIndex() && preferences.value("midi/monitorKeys",true).toBool());
        }
    }
    void poll() {
        monitorTransport();
        drain(256);
        if(recording) {
            metronome();closeLoopNotes();monitorBacking(chip->currentData().toString(),!output->currentIndex(),muted);
            if(elapsed.elapsed()-lastFrame>=30) updateTake();
            if(savedEvents!=take.size() && elapsed.elapsed()-snapshotAt>=2000) {
                snapshotAt=elapsed.elapsed();
                Song draft;
                if(finishRecording(draft).isEmpty() && checkpointTake(draft)) savedEvents=take.size();
            }
        }
        if(!playing) return;
        const auto issue=advance(output->currentIndex()!=0,clockOut->isChecked(),
            [this](const QByteArray &data){
                capture(data);
                const bool on=(quint8(data[0])&240)==144 && data[2];
                displayKeys(on?int(data[1]):-1);
                sustain->setVisible(!pedal.isEmpty());
                if(on) meter->setValue(int(data[2]));else if(held.isEmpty()) meter->setValue(0);
                monitor->setText(describe(data));
            });
        if(roll->playhead<0 || elapsed.elapsed()-lastFrame>=30) {
            lastFrame=elapsed.elapsed();roll->playhead=playbackTick();roll->follow(roll->playhead);
        }
        if(!issue.isEmpty()) {stop();monitor->setText(issue);return;}
        if(next>=playback.events.size()) {
            const bool repeat=loop->isChecked() && elapsed.elapsed()>0;
            stop();
            if(repeat) start();
        }
    }
public:
    void renameClip(QString title) override {name->setText(title);}
    QJsonObject lastRecovery;
    void suspend() override {
        roll->cancel();
        stop();
        if(modified && !recording && lastRecovery!=song.json()) {
            if(checkpointTake(song)) lastRecovery=song.json();
            else monitor->setText("Recovery failed. Export MIDI before closing.");
        }
        if(!isVisible()) {
            deviceWatch.stop();
            portsIO.connect({},{});
            // Resetting the controls must not reconnect or restart hot-plug polling.
            const QSignalBlocker in(input),out(output);
            input->setCurrentIndex(0);output->setCurrentIndex(0);
            player.reset();audio.reset();
            echoes.clear();thru->setChecked(false);allowSysEx->setChecked(false);exclusive->clear();
            resetLearn();
        }
    }
    void importFile(QString file) override {
        if(recording) stop();
        loadFile(file);
    }
    void showEvent(QShowEvent *) override {listPorts();timer.start(5);}
    void hideEvent(QHideEvent *) override {suspend();timer.stop();}
    bool event(QEvent *e) override {
        if(e->type()==QEvent::KeyPress || e->type()==QEvent::ShortcutOverride) {
            auto *key=static_cast<QKeyEvent*>(e);
            bool back=key->matches(QKeySequence::Undo),forward=key->matches(QKeySequence::Redo);
            if(back || forward || key->key()==Qt::Key_Escape || key->key()==Qt::Key_Space) {
                key->accept();
                if(e->type()==QEvent::KeyPress) {
                    if(back || forward) (back?undo:redo)->click();
                    else if(key->key()==Qt::Key_Escape) done({},false);
                    else if(recording || playing) stop(); else start();
                }
                return true;
            }
        }
        return QWidget::event(e);
    }
    Sequencer(QWidget *parent,QString clip,bool fx,QString file,QString chipId,QString project):Editor(parent),manifest(project),effect(fx) {
        song=Song::fromClip(clip);
        setObjectName("MidiStudio");
        setWindowTitle(fx?"MIDI · Sound FX":"MIDI · Music");
        setAccessibleName(windowTitle());
        setFocusPolicy(Qt::StrongFocus);
        chip->setObjectName("MidiChip");chip->setAccessibleName("Preview chip");
        for(auto id:studio_chip::chips()) chip->addItem(studio_chip::label(id),id);
        chip->setCurrentIndex(qMax(0,chip->findData(chipId)));
        connect(chip,&QComboBox::activated,this,[this]{if(playing) start();});
        auto *layout=new QVBoxLayout(this);
        layout->setContentsMargins(4,2,4,1);layout->setSpacing(2);
        auto *pages=new QTabWidget;
        pages->setObjectName("MidiPages");
        auto page=[pages](QString label) {
            auto *w=new QWidget;
            auto *box=new QVBoxLayout(w);
            box->setContentsMargins(4,2,4,1);box->setSpacing(2);
            pages->addTab(w,label);
            return box;
        };
        auto *piano=page("Piano roll"),*eventPage=page("Events"),*devices=page("Devices"),
             *files=page("Files"),*convert=page("Conversion"),*settings=page("Recording");
        recordOptions=settings->parentWidget();
        auto row=[](QVBoxLayout *box){
            auto *line=new QHBoxLayout;line->setSpacing(4);box->addLayout(line);return line;
        };
        auto button=[this](QHBoxLayout *line,QString title,auto run){
            QPushButton *b;
            if(title=="Undo" || title=="Redo" || title=="Play" || title=="Stop") {
                b=new CompactCommand(studio_icons::commandIcon(title),title);
                b->setAccessibleName(title);
            } else b=new QPushButton(title);
            b->setAutoDefault(false);line->addWidget(b);
            connect(b,&QPushButton::clicked,this,run);return b;
        };
        auto spin=[](QHBoxLayout *line,QString title,int min,int max,int value){
            auto *b=new QSpinBox;
            b->setRange(min,max);b->setValue(value);
            auto *label=new QLabel(title);label->setBuddy(b);
            line->addWidget(label);line->addWidget(b);return b;
        };
        auto *routing=row(settings);
        recordMode->setObjectName("MidiMode");recordMode->setAccessibleName("Recording mode");
        recordMode->addItem("New track","new");recordMode->addItem("Overdub","overdub");recordMode->addItem("Replace track","replace");
        routing->addWidget(recordMode);routing->addWidget(new QLabel("Record to"));
        arm->setObjectName("MidiArm");arm->setAccessibleName("Recording track");arm->setEnabled(false);
        routing->addWidget(arm);routing->addWidget(onKey);routing->addWidget(clickTrack);routing->addStretch();
        connect(recordMode,&QComboBox::currentIndexChanged,this,[this](int i){arm->setEnabled(i!=0);});
        auto *timing=row(settings);
        countField=spin(timing,"Count-in beats",0,16,0);countField->setObjectName("MidiCount");
        compensation=spin(timing,"Latency ms",-500,500,0);compensation->setObjectName("MidiLatency");
        compensation->setToolTip("Positive values move incoming notes earlier.");
        cycle=spin(timing,"Loop ticks",0,0x0fffffff,0);cycle->setObjectName("MidiCycle");cycle->setSpecialValueText("Off");
        cycle->setToolTip("Fold each pass onto the same track. Held notes end at the loop boundary.");
        connect(sync,&QCheckBox::toggled,this,[this](bool on){
            if(on) {countField->setValue(0);compensation->setValue(0);onKey->setChecked(false);}
            countField->setEnabled(!on);compensation->setEnabled(!on);onKey->setEnabled(!on);
        });
        auto *mix=row(settings);
        startAt=spin(mix,"Play from tick",0,0x0ffffffe,0);startAt->setObjectName("MidiStart");
        connect(startAt,&QSpinBox::valueChanged,this,[this](int value){roll->cursor=value;roll->update();});
        roll->seek=[this](int tick){startAt->setValue(tick);};
        solo->setChecked(true);mix->addWidget(solo);mix->addWidget(mute);
        connect(mute,&QCheckBox::toggled,this,[this](bool checked){
            if(trackId()<0) return;
            if(checked) {muted.insert(trackId());solo->setChecked(false);}
            else muted.remove(trackId());
        });
        auto *hintRecord=new QLabel("Replace track removes its channel events when a nonempty take ends. Undo restores the previous track. Loop ticks layers passes. Loop on the transport repeats playback.");
        hintRecord->setWordWrap(true);settings->addWidget(hintRecord);settings->addStretch();
        transportStrip=new QBoxLayout(QBoxLayout::TopToBottom);
        transportStrip->setSpacing(3);layout->addLayout(transportStrip);
        auto *transport=new QHBoxLayout;
        auto *commands=new QHBoxLayout;
        transport->setSpacing(4);commands->setSpacing(4);
        transportStrip->addLayout(transport,1);transportStrip->addLayout(commands);
        auto *back=button(transport,fx?"← Sound FX":"← Music",[this]{done({},false);});
        back->setObjectName("MidiBack");
        back->setToolTip("Return to the draft and keep this MIDI take in memory.");
        play=button(transport,"Play",[this]{start();});
        button(transport,"Stop",[this]{stop();});
        record=button(transport,"Record",[this]{beginTake();});
        record->setObjectName("MidiRecord");
        QPixmap dot(16,16);dot.fill(Qt::transparent);
        {QPainter p(&dot);p.setRenderHint(QPainter::Antialiasing);p.setPen(Qt::NoPen);
            p.setBrush(QColor("#ef5964"));p.drawEllipse(2,2,12,12);}
        record->setIcon(QIcon(dot));
        record->setToolTip("Start or end a take. Choose your keyboard on the Devices tab.");
        transport->addWidget(loop);
        takeStatus->setObjectName("MidiTakeStatus");
        takeStatus->setAccessibleName("Recording time and notes captured");
        takeStatus->setStyleSheet("QLabel { color: white; background: #ad2941; padding: 3px 6px; border-radius: 4px; }");
        takeStatus->hide();transport->addWidget(takeStatus);
        transport->addWidget(monitor,1);
        monitor->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
        monitor->setMinimumWidth(65);
        meter->setObjectName("MidiMeter");meter->setAccessibleName("Key velocity");meter->setRange(0,127);
        meter->setTextVisible(false);meter->setFixedSize(46,8);
        meter->setToolTip("Incoming key velocity");transport->addWidget(meter);
        sustain->hide();sustain->setToolTip("Sustain pedal down");transport->addWidget(sustain);
        auto *tools=row(files);
        button(tools,"Import MIDI…",[this]{
            if(!recording) loadFile(QFileDialog::getOpenFileName(this,"Import MIDI",{},"MIDI (*.mid *.midi)"));
        });
        auto *tracker=button(tools,"Tracker…",[this]{
            if(!recording) loadFile(chooseTracker(this));
        });
        tracker->setEnabled(studio_tracker::available());
        tracker->setToolTip(studio_tracker::available()?"Import tracker notes as editable tracks.":"Requires libopenmpt.");
        button(tools,"Export MIDI…",[this]{saveFile(Export::Midi);})->setToolTip("Save the edited events from all tracks.");
        exportOriginal=button(tools,"Export Original MIDI…",[this]{saveFile(Export::Original);});
        exportOriginal->setObjectName("MidiExportOriginal");
        undo=button(commands,"Undo",[this]{
            if(recording || past.isEmpty()) return;
            stop();future.append(snapshot());restoreEdit(past.takeLast());
        });
        redo=button(commands,"Redo",[this]{
            if(recording || future.isEmpty()) return;
            stop();past.append(snapshot());restoreEdit(future.takeLast());
        });
        tools->addStretch();
        summary->setWordWrap(true);
        auto *portsBar=row(devices);
        input->setObjectName("MidiInput");output->setObjectName("MidiOutput");
        input->setAccessibleName("MIDI input");output->setAccessibleName("MIDI output");
        portsBar->addWidget(new QLabel("Input"));
        for(auto *choice:{input,output}) {
            choice->setMaximumWidth(260);
            choice->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Fixed);
            choice->setMinimumWidth(80);
            if(choice==output) portsBar->addWidget(new QLabel("Output"));
            portsBar->addWidget(choice,1);
            connect(choice,&QComboBox::activated,this,[this,choice]{portsChanged(choice==input && desktopSession());});
        }
        button(portsBar,"Refresh ports",[this]{listPorts();});
        button(portsBar,"Panic",[this]{if(!playing && !recording) portsIO.panic();stop();monitor->setText("All notes off");});
        auto *mapping=row(devices);
        learn->setObjectName("MidiLearn");
        learn->addItem("MIDI Learn");
        for(auto target:targets().mid(1))learn->addItem(target=="Clear"?"Clear mappings":"Learn "+target);
        learn->setToolTip("Pick a command, then press a key, pad or CC button. Mappings are saved for this input.");
        connect(learn,&QComboBox::activated,this,[this](int index){
            if(index==5) {
                mappings[inputKey()].clear();
                QSettings("PicoGameEngine","SceneStudio").setValue(inputKey(),QVariantMap{});
                learn->setCurrentIndex(0);
                monitor->setText("Cleared assignments for this input");
            } else if(index) monitor->setText("Press a key, pad or CC button");
        });
        sync->setToolTip("Follow Clock, Start, Continue and Song Position. Stop pauses. End take commits.");
        mapping->addWidget(thru);mapping->addWidget(clockOut);
        mapping->addWidget(learn);mapping->addWidget(sync);mapping->addStretch();
        auto *tip=new QLabel("Choose an input once. Studio remembers it and reconnects when available. Choose On-screen keys to forget it. Leaving MIDI ends the take and releases both ports.");
        tip->setWordWrap(true);
        devices->addWidget(tip);
        auto *transfer=row(devices);
        exclusive->setPlaceholderText("F0 … F7 hex · up to 256 bytes");
        exclusive->setAccessibleName("SysEx message");
        auto *sendExclusive=new QPushButton("Send SysEx once");
        transfer->addWidget(allowSysEx);transfer->addWidget(exclusive);transfer->addWidget(sendExclusive);
        connect(sendExclusive,&QPushButton::clicked,this,[this]{
            auto hex=exclusive->text().remove(' ').toLatin1().toLower();
            auto msg=QByteArray::fromHex(hex);
            if(!desktopSession() || !output->currentIndex() || msg.toHex()!=hex || !systemExclusive(msg)) {
                monitor->setText("Select a physical output and enter one F0 … F7 message in the desktop editor.");return;
            }
            if(portsIO.send(msg)){exclusive->clear();monitor->setText("Sent to "+output->currentText());}
            else monitor->setText("Could not send SysEx.");
        });
        devices->addStretch();
        auto *bar=new QWidget;
        auto *filters=new QHBoxLayout(bar);
        filters->setContentsMargins(0,0,0,0);
        pages->setCornerWidget(bar,Qt::TopRightCorner);
        monitor->setAlignment(Qt::AlignLeft|Qt::AlignVCenter);
        monitor->setObjectName("MidiMonitor");monitor->setTextFormat(Qt::PlainText);
        auto *strip=new QBoxLayout(QBoxLayout::TopToBottom);
        strip->setSpacing(2);
        piano->addLayout(strip);
        auto *edit=new QHBoxLayout;
        edit->setSpacing(4);strip->addLayout(edit);
        controls=strip;
        track->setObjectName("MidiTrack");
        channel->addItem("All channels");
        for(int i=1;i<=16;++i) channel->addItem(QString("Channel %1").arg(i));
        track->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Fixed);
        track->setMinimumWidth(80);
        filters->addWidget(track,1);filters->addWidget(channel);
        layout->addWidget(pages,1);
        grid=spin(edit,"Grid",1,65535,gridTicks());grid->setObjectName("MidiGrid");
        duration=spin(edit,"Length",1,65535,gridTicks());
        velocity=spin(edit,"Velocity",1,127,preferences.value("midi/velocity",100).toInt());
        velocity->setObjectName("MidiVelocity");
        base=spin(edit,"Base",0,112,58);
        roll->limit=[this](int value){base->setMaximum(value);};
        base->setObjectName("MidiBase");
        roll->range=[this](int value){base->setValue(value);};
        roll->enabled=[this] {return !recording;};
        roll->eraseNote=[this](int index){
            if(recording)return;
            auto draft=song;
            auto issue=draft.removeNote(index);
            if(issue.isEmpty())change(std::move(draft));
            else monitor->setText(issue);
        };
        roll->openEvent=[this](int index){eventEditor(index);};
        roll->edit=[this](NoteSpan n){
            Song draft=song;
            const auto issue=draft.adjustNote(n.on,n.start,n.end,n.key);
            if(!issue.isEmpty()) {monitor->setText(issue);return;}
            change(std::move(draft));
            monitor->setText(noteName(n.key)+QString("  ·  Tick %1  ·  %2 ticks").arg(n.start).arg(n.end-n.start));
        };
        roll->add=[this](int tick,int key){addNote(tick,key);};
        auto *keys=new QHBoxLayout;
        keys->setSpacing(2);
        strip->addLayout(keys,1);
        piano->addWidget(roll,3);
        for(int i=60;i<=71;++i) {
            auto *b=new PianoKey(noteName(i));
            keyboard.append(b);
            b->setMinimumWidth(32);b->setAutoDefault(false);
            b->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Fixed);keys->addWidget(b,1);
            connect(b,&QPushButton::pressed,this,[this,i]{incoming(QByteArray(1,char(144+qMax(0,channelId())))+char(i)+char(velocity->value()));});
            connect(b,&QPushButton::released,this,[this,i]{incoming(QByteArray(1,char(128+qMax(0,channelId())))+char(i)+char(0));});
        }
        auto *events=row(eventPage);
        button(events,"Controller lane…",[this]{controllerLane();})->setObjectName("MidiLane");
        button(events,"Add event…",[this]{eventEditor(-1);});
        button(events,"Edit event…",[this]{if(table->currentRow()>=0) eventEditor(eventIndex(table->currentRow()));});
        button(events,"Delete event",[this]{
            int i=eventIndex(table->currentRow());
            if(i<0) return;
            auto draft=song;draft.events.removeAt(i);change(draft);
        });
        events->addStretch();
        events=row(eventPage);
        button(events,"Delete Note",[this]{
            const int index=eventIndex(table->currentRow());
            for(const auto &n:song.notes())if(n.on==index || n.off==index){roll->eraseNote(n.on);return;}
            monitor->setText("Choose the start or end of a paired note.");
        })->setToolTip("Delete both note events. On the piano roll select a note and press Delete.");
        button(events,"Transpose…",[this]{
            auto *amount=new QSpinBox;
            amount->setRange(-36,36);
            draft_input::show(this,"Transpose","Semitones",amount,
                [this,original=song.json(),tr=trackId(),ch=channelId()](QString,int delta)->QString {
                    if(recording || song.json()!=original || tr!=trackId() || ch!=channelId())
                        return "The song or selected track changed. Cancel and reopen Transpose.";
                    if(!delta)return {};
                    auto draft=song;
                    for(auto &e:draft.events) if(included(e) && (quint8(e.data[0])&224)==128) {
                        int key=e.data[1]+delta;
                        if(key<0 || key>127) return "Transpose exceeds the MIDI note range.";
                        e.data[1]=char(key);
                    }
                    change(draft);
                    return {};
            });
        });
        button(events,"Quantize",[this]{
            auto draft=song;
            const auto issue=draft.quantize(grid->value(),trackId(),channelId());
            if(issue.isEmpty()) change(draft);else monitor->setText(issue);
        });
        button(events,"Note range…",[this]{patternDialog(false);})->setObjectName("MidiRange");
        button(events,"Drum grid…",[this]{patternDialog(true);})->setObjectName("MidiDrums");
        events->addStretch();
        auto *previewRow=row(files);
        previewRow->addWidget(summary,1);
        previewRow->addWidget(new QLabel("Chip"));previewRow->addWidget(chip);
        button(previewRow,"Render WAV…",[this]{saveFile(Export::Wav);});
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
        auto *tracks=row(files);
        auto *removeTrack=button(tracks,"Remove Track",[this]{
            int i=trackId();
            if(recording)return;
            auto draft=song;
            auto issue=draft.removeTrack(i);
            if(!issue.isEmpty()){monitor->setText(issue);return;}
            if(QMessageBox::question(this,"Remove Track","Remove Track "+QString::number(i+1)+
                " with all its events, including any tempo changes?",QMessageBox::Yes|QMessageBox::Cancel,QMessageBox::Cancel)
                ==QMessageBox::Yes && !recording)change(std::move(draft),i);
        });
        removeTrack->setObjectName("RemoveMidiTrack");
        removeTrack->setToolTip("Choose one track in the track selector. Keep at least one track.");
        auto *quickRemove=new QToolButton;
        quickRemove->setIcon(studio_icons::commandIcon("Delete"));
        quickRemove->setText("Remove Track");
        quickRemove->setAccessibleName("Remove Track");
        quickRemove->setToolTip("Remove the selected MIDI track and its events. Select one track and keep at least one.");
        filters->insertWidget(1,quickRemove);
        connect(quickRemove,&QToolButton::clicked,removeTrack,&QPushButton::click);
        auto enableRemoval=[this,quickRemove,removeTrack] {
            const bool available=trackId()>=0 && song.tracks>1 && !recording;
            quickRemove->setEnabled(available);removeTrack->setEnabled(available);
        };
        connect(track,&QComboBox::currentIndexChanged,quickRemove,enableRemoval);
        enableRemoval();
        tracks->addStretch();
        auto *recovery=row(files);
        recoveries->setObjectName("MidiRecovery");recoveries->setAccessibleName("Local MIDI recovery");
        recoveries->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Fixed);
        recovery->addWidget(recoveries,1);
        button(recovery,"Recover take",[this]{
            if(!recording && !recoveries->currentData().toString().isEmpty()) loadFile(recoveries->currentData().toString(),true);
        })->setObjectName("MidiRecover");
        button(tracks,"Delete Saved Take…",[this]{
            const auto file=recoveries->currentData().toString();
            if(recording || file.isEmpty()){monitor->setText("Stop recording and choose a saved take.");return;}
            if(QMessageBox::question(this,"Delete Saved Take","Remove "+recoveries->currentText()+
                " from local recovery? The current song stays open.",QMessageBox::Yes|QMessageBox::Cancel,QMessageBox::Cancel)
                !=QMessageBox::Yes || recording)return;
            auto issue=saved_items::forget("take",QFileInfo(file).fileName(),false,manifest);
            if(!issue.isEmpty())monitor->setText(issue);
            listRecoveries();
        })->setObjectName("RemoveSavedTake");
        button(recovery,"Save to project…",[this]{saveFile(Export::Project);})->setEnabled(!manifest.isEmpty());
        listRecoveries();
        files->addStretch();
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
        eventPage->addWidget(table,3);
        connect(table,&QTableWidget::cellDoubleClicked,this,[this](int i,int){eventEditor(eventIndex(i));});
        itemShortcuts(table,[this](auto add,auto *item){
            const int row=eventIndex(item->row());
            add("Edit MIDI event…",[this,row]{eventEditor(row);});
            const int status=quint8(song.events.at(row).data[0])&240;
            if(status==128 || status==144) {
                add("Edit note range from here…",[this,row]{patternDialog(false,row);});
                if((song.events[row].data[0]&15)==9)
                    add("Open drum grid here…",[this,row]{patternDialog(true,row);});
            }
            if(status==176 || status==224) add("Open controller lane…",[this,row]{controllerLane(row);});
        });
        auto *target=row(convert);
        target->addWidget(new QLabel(fx?"Sound FX":"Music"));
        name->setObjectName("MidiClipName");name->setAccessibleName("Game clip name");
        name->setText(clip.section('|',0,0));name->setMaxLength(20);target->addWidget(name,1);
        offset=spin(target,"Start ms",0,99999999,0);
        step=spin(target,"Step ms",40,2000,clip.section('|',1,1).toInt());
        voice->setObjectName("MidiVoice");
        for(int i=0;i<audio_preferences::voices.size();++i)
            voice->addItem(audio_preferences::voiceNames.at(i),audio_preferences::voices.at(i));
        voice->setCurrentIndex(qMax(0,voice->findData(preferences.value("midi/voice","high"))));
        target->addWidget(voice);
        report->setWordWrap(true);report->setTextFormat(Qt::PlainText);convert->addWidget(report);
        auto *actions=row(convert);
        auto *hint=new QLabel("Use tones keeps up to 32 steps. Arrange the full take for longer playback.");
        hint->setWordWrap(true);actions->addWidget(hint);
        button(actions,"Arrange full take…",[this]{arrangeTake();})->setToolTip("Use the whole selected voice. MIDI timing maps to 480 ticks per beat. Pitches round to Hz. Instruments and controllers stay in the source.");
        actions->addStretch();
        gamePreview=button(commands,"Game preview",[this]{
            if(recording) return;
            stop();
            const auto data=conversion();
            if(data["audible"].toBool()) {
                gamePlayer.preview(data["clip"].toString());
                monitor->setText("Game preview · "+report->text());
            }
        });
        gamePreview->setObjectName("MidiGamePreview");
        gamePreview->setToolTip("Hear the converted game steps with the game voice. Stop ends the preview.");
        publishButton=button(commands,"Set music && save",[this]{
            if(recording || !publish) return;
            stop();
            const auto data=conversion();
            if(!data["audible"].toBool()) return;
            const auto issue=publish(data["clip"].toString(),source());
            if(!issue.isEmpty()) monitor->setText(issue);
        });
        publishButton->setObjectName("MidiPublish");
        publishButton->hide();
        use=button(commands,"Use tones",[this]{
            auto data=conversion();
            if(data.contains("error") || !data["audible"].toBool()) return;
            done(data["clip"].toString(),false);
        });
        use->setObjectName("MidiUse");
        button(actions,"Cancel",[this]{
            if((modified || recording) && QMessageBox::question(this,"Discard MIDI edits?",
                "Discard this MIDI draft? Export MIDI to keep your edits. Recorded takes remain in local recovery.",
                QMessageBox::Discard|QMessageBox::Cancel,QMessageBox::Cancel)!=QMessageBox::Discard) return;
            done({},true);
        })->setObjectName("MidiCancel");
        convert->addStretch();
        connect(base,&QSpinBox::valueChanged,this,[this](int value){roll->first=value;roll->update();});
        for(auto *box:{step,offset,grid}) connect(box,&QSpinBox::valueChanged,this,[this]{preview();});
        for(auto *choice:{track,channel,voice}) connect(choice,&QComboBox::currentIndexChanged,this,[this]{preview();});
        for(auto *choice:{track,channel}) connect(choice,&QComboBox::currentIndexChanged,this,[this]{filterEvents();});
        connect(name,&QLineEdit::textChanged,this,[this]{preview();});
        connect(&timer,&QTimer::timeout,this,[this]{poll();});
        timer.setTimerType(Qt::PreciseTimer);
        connect(&deviceWatch,&QTimer::timeout,this,[this]{
            const auto p=ports();
            const auto target=p["availableInput"].toString();
            const auto current=input->currentIndex()?input->currentData().toString():QString("virtual");
            // Do not change the routing of an active take on hot-plug.
            const bool lost=input->currentIndex()>0 && !portsIO.subscribed(input->currentData().toString());
            if(recording && lost) {
                stop();
                listPorts(p,true);
                monitor->setText("Input disconnected · take ended");
            } else if((target!=current || lost) && !recording && !playing) listPorts(p,true);
        });
        refresh();modified=false;loadFile(file);
        if(file.isEmpty())monitor->setText("MIDI pitch approximates Hz with ±2 semitone bends. Game Hz stay unchanged.");
    }
};
}
QString chooseTracker(QWidget *owner) {
    return QFileDialog::getOpenFileName(owner,"Import tracker module",{},
        "Tracker modules (*.xm *.mod *.s3m *.it *.mptm *.mtm *.669 *.stm *.far *.okt *.med)");
}
Editor *createEditor(QWidget *owner,QString clip,bool fx,QString file,QString chip,QString project) {
    return new Sequencer(owner,clip,fx,file,chip,project);
}
}
