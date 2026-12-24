#include "audio_preferences.hpp"
#include "item_shortcuts.hpp"
#include "studio_hints.hpp"
#include "project_assets.hpp"
#include "audio_studio.hpp"
#include "midi.hpp"
#include "tracker.hpp"
#include "chip_audio.hpp"
#include <QComboBox>
#include "play_media.hpp"
#include "save_path.hpp"
#include "asset_icons.hpp"
#include "command_strip.hpp"
#include "studio_icons.hpp"
#include <QApplication>
#include <QStyleOptionSpinBox>
#include <QClipboard>
#include <QSignalBlocker>
#include <QDataStream>
#include <QHideEvent>
#include <QElapsedTimer>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QRandomGenerator>
#include <QRegularExpressionValidator>
#include <QSaveFile>
#include <QSettings>
#include <QKeyEvent>
#include <QSpinBox>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>

namespace audio_studio {
namespace {
using studio_icons::commandIcon;
const QString theme="Firefly|125|262,0,330,392,440,392,330,0,294,330,392,0,330,294,262,0";
const QString chime="Crystal|60|392,494,659,784,1047,1319,1568,0,1047,1319,1568,2093";

bool valid(const QString &s) {
    return validateRules(QJsonArray{QJsonArray{"start","always","","music",s}},GameKind::Room).isEmpty();
}
int midi(int hz) {return hz ? qRound(69+12*std::log2(hz/440.0)) : -1;}
int frequency(int key) {return qBound(40,qRound(440*std::exp2((key-69)/12.0)),5000);}
QString noteName(int key) {
    static const QStringList names={"C","C♯","D","D♯","E","F","F♯","G","G♯","A","A♯","B"};
    return key<0 ? "Rest" : names[key%12]+QString::number(key/12-1);
}

struct Pattern {
    QString name;
    int ms;
    QList<int> notes;

    Pattern(QString title,int duration,const QList<int> &pitches)
        :name(title),ms(duration),notes(pitches) {}
    explicit Pattern(const QString &s) :name(s.section('|',0,0)),ms(s.section('|',1,1).toInt()) {
        for (auto f:s.section('|',2).split(',')) notes<<f.toInt();
    }
    QString value(int first=0) const {
        QStringList parts;
        for(int i=first;i<notes.size();++i) parts<<QString::number(notes[i]);
        return name+"|"+QString::number(ms)+"|"+parts.join(',');
    }
    int length() const {return notes.size()*ms;}
};

// Some platform styles draw dark arrows on dark spin buttons. Use the same
// icon engine and palette as the ribbon, keeping Qt's native hit areas.
class StepField final : public QSpinBox {
    void paintEvent(QPaintEvent *event) override {
        QSpinBox::paintEvent(event);
        QStyleOptionSpinBox option;
        initStyleOption(&option);
        QPainter p(this);
        for(auto control:{QStyle::SC_SpinBoxUp,QStyle::SC_SpinBoxDown}) {
            auto r=style()->subControlRect(QStyle::CC_SpinBox,&option,control,this);
            if(r.isEmpty()) continue;
            const bool up=control==QStyle::SC_SpinBoxUp;
            const bool enabled=stepEnabled().testFlag(up ? StepUpEnabled : StepDownEnabled);
            p.fillRect(r.adjusted(0,0,-1,-1),palette().button());
            commandIcon(up?"Oct +":"Oct −").paint(&p,r,Qt::AlignCenter,enabled?QIcon::Normal:QIcon::Disabled);
        }
    }
};

// Pitch is stored in Hz throughout. Switching views never quantizes a saved track.
class Roll final : public QWidget {
    static constexpr int gutter=65, header=23;
    int rows=12;
    int last=-1, lastPitch=0, origin=-1;
    QList<int> beforeDrag;
    bool erase=false;
    int index(int x) const {return qBound(0,int((x-gutter)/stepWidth()),int(notes.size())-1);}
    double stepWidth() const {return double(width()-gutter)/notes.size();}
    double rowHeight() const {return double(height()-header)/rows;}
    int pitch(int y) const {
        if(fx) return qBound(40,qRound(40*std::pow(125.0,double(height()-y)/(height()-header))),5000);
        return frequency(bottom+qBound(0,int((height()-y)/rowHeight()),rows-1));
    }
    int pitchY(int hz) const {
        return height()-qRound(std::log(qMax(40,hz)/40.)/std::log(125.)*(height()-header));
    }
    void stroke(QPoint pt,bool start) {
        int n=index(pt.x()), hz=erase ? 0 : pitch(pt.y());
        if(start) {
            checkpoint();
            anchor=n;
            origin=n;
            beforeDrag=notes;
            if(!erase && !fx && midi(notes[n])==midi(hz)) {
                // Pick up this note for a drag. A click alone auditions it.
                hz=notes[n];
            }
        } else if(n==last && hz==lastPitch) return;
        if(!start && (fx || erase) && last!=n) {
            const int direction=n>last?1:-1;
            for(int i=last+direction;i!=n;i+=direction)
                notes[i]=lastPitch+(hz-lastPitch)*(i-last)/(n-last);
        }
        if(!start && !fx && !erase) {
            notes=beforeDrag;
            notes[origin]=0;
            anchor=n;
        }
        notes[n]=hz;
        selected=last=n;
        lastPitch=hz;
        changed(hz);
        update();
    }
    void mousePressEvent(QMouseEvent *e) override {
        if(e->button()!=Qt::LeftButton && e->button()!=Qt::RightButton) return;
        setFocus();
        if(e->pos().y()<header) {
            selected=index(e->pos().x());
            if(!(e->modifiers()&Qt::ShiftModifier)) anchor=selected;
            changed(notes[selected]);update();return;
        }
        if(e->pos().x()<gutter) {audition(pitch(e->pos().y()));return;}
        erase=e->button()==Qt::RightButton;
        stroke(e->pos(),true);
    }
    void mouseMoveEvent(QMouseEvent *e) override {
        if(last>=0 && e->buttons()) stroke(e->pos(),false);
    }
    void mouseReleaseEvent(QMouseEvent *e) override {
        if(last>=0 && index(e->pos().x())!=last) stroke(e->pos(),false);
        last=-1;
    }
    void resizeEvent(QResizeEvent *) override {
        const int count=qBound(12,(height()-header)/15,17);
        bottom=qBound(27,bottom+(rows-12)/2-(count-12)/2,112-count);
        rows=count;
    }
    bool event(QEvent *event) override {
        if(event->type()==QEvent::ToolTip && !notes.isEmpty() && width()>gutter && height()>header) {
            auto *help=static_cast<QHelpEvent*>(event);
            auto pt=help->pos();
            const auto n=index(pt.x());
            const auto hz=pitch(pt.y());
            auto title=QString("Step %1 · ").arg(n+1)+(notes[n]?QString("%1 Hz").arg(notes[n]):"Rest");
            if(pt.y()<header)return studio_hints::show(this,help,title,"Click to select this step. Shift-click to extend the selection.");
            const auto pitchName=fx?QString("%1 Hz").arg(hz):noteName(midi(hz))+QString(" · %1 Hz").arg(hz);
            if(pt.x()<gutter)return studio_hints::show(this,help,pitchName,"Click to audition this pitch without changing the pattern.");
            return studio_hints::show(this,help,title,pitchName+" here. "+(fx?"Drag to draw a pitch curve. Right-click to erase.":"Click to place or hear a note. Drag to move it. Right-click for a rest."));
        }
        if(event->type()==QEvent::ShortcutOverride) {
            auto *key=static_cast<QKeyEvent*>(event);
            if(key->matches(QKeySequence::Copy) || key->matches(QKeySequence::Paste) ||
               key->key()==Qt::Key_Delete || key->key()==Qt::Key_Backspace ||
               (key->key()>=Qt::Key_Left && key->key()<=Qt::Key_Down)) {
                key->accept();
                return true;
            }
        }
        return QWidget::event(event);
    }
    void keyPressEvent(QKeyEvent *e) override {
        const int from=qMin(selected,anchor),to=qMax(selected,anchor);
        if(e->matches(QKeySequence::Copy)) {
            QStringList values;
            for(int i=from;i<=to;++i) values<<QString::number(notes[i]);
            QApplication::clipboard()->setText(values.join(','));
            return;
        }
        if(e->matches(QKeySequence::Paste)) {
            const QString data="Clip|100|"+QApplication::clipboard()->text().trimmed();
            if(data.size()>168 || !valid(data)) {message("Paste 1–32 comma-separated pitches in Hz. Use 0 for a rest.");return;}
            const auto source=Pattern(data).notes;
            if(from+source.size()>32) {message("This paste would exceed 32 steps.");return;}
            checkpoint();
            if(from+source.size()>notes.size()) notes.resize(from+source.size());
            std::copy(source.begin(),source.end(),notes.begin()+from);
            anchor=from;selected=from+source.size()-1;
            reveal();changed(notes[selected]);update();
            return;
        }
        switch(e->key()) {
        case Qt::Key_Left: selected=qMax(0,selected-1); break;
        case Qt::Key_Right: selected=qMin(int(notes.size())-1,selected+1); break;
        case Qt::Key_Delete: case Qt::Key_Backspace:
            checkpoint();
            for(int i=from;i<=to;++i) notes[i]=0;
            break;
        case Qt::Key_Up: case Qt::Key_Down: {
            checkpoint();
            int key=midi(notes[selected]);
            notes[selected]=frequency(key<0 ? bottom : key+(e->key()==Qt::Key_Up?1:-1));
            reveal(); break;
        }
        default: QWidget::keyPressEvent(e);return;
        }
        if(!(e->modifiers()&Qt::ShiftModifier)) anchor=selected;
        changed(notes[selected]);update();
    }
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        const auto pal=palette();
        const auto base=pal.base().color(), ink=pal.text().color();
        const auto accent=pal.highlight().color(), onAccent=pal.highlightedText().color();
        const auto line=pal.mid().color();
        const bool dark=base.lightness()<ink.lightness();
        auto tint=[](QColor c,int alpha){c.setAlpha(alpha);return c;};
        p.fillRect(rect(),base);
        p.setRenderHint(QPainter::Antialiasing);
        const auto w=stepWidth(),h=rowHeight();
        auto font=p.font();
        font.setPixelSize(qBound(10,qRound(h*.58),fontMetrics().height()));
        font.setBold(true);
        p.setFont(font);
        if(!fx) {
            for(int r=0;r<rows;++r) {
                int y=qRound(height()-(r+1)*h), rh=qRound(height()-r*h)-y;
                auto label=noteName(bottom+r);
                bool black=label.contains("♯");
                if(black!=dark) p.fillRect(gutter,y,width()-gutter,rh-1,pal.alternateBase());
                p.fillRect(0,y,gutter-3,rh,line);
                p.fillRect(0,y,gutter-3,rh-1,black==dark ? base : ink);
                p.setPen(black==dark ? ink : base);
                p.drawText(0,y,gutter-12,rh,Qt::AlignVCenter|Qt::AlignRight,label);
            }
        } else {
            for(int hz:{40,80,160,320,640,1280,2560,5000}) {
                int y=pitchY(hz);
                p.setPen(tint(line,120));
                p.drawLine(gutter,y,width(),y);
                p.setPen(ink);
                p.drawText(0,qBound(header,y-10,height()-20),gutter-12,20,Qt::AlignVCenter|Qt::AlignRight,QString::number(hz));
            }
        }
        p.setPen(ink);
        p.drawText(0,0,gutter,header,Qt::AlignCenter,fx?"Hz":"Note");
        for(int i=0;i<notes.size();++i) {
            double x=gutter+i*w;
            bool beat=i%4==0;
            p.setPen(beat ? line : tint(line,85));
            p.drawLine(QPointF(x,header),QPointF(x,height()));
            if(i>=qMin(selected,anchor) && i<=qMax(selected,anchor))
                p.fillRect(QRectF(x,0,w,height()),tint(accent,34));
            if(i==selected) p.fillRect(QRectF(x,0,w,header-1),accent);
            p.setPen(i==selected ? onAccent : beat ? accent : ink);
            p.drawText(QRectF(x,0,w,header),Qt::AlignCenter,QString::number(i+1));
            if(!notes[i]) continue;
            if(fx) {
                int y=pitchY(notes[i]);
                QLinearGradient g(0,y,0,height());
                g.setColorAt(0,tint(accent,155));
                g.setColorAt(1,tint(accent,15));
                p.fillRect(QRectF(x+1,y,w-2,height()-y),g);
                p.setPen(QPen(accent,3));
                p.drawLine(QPointF(x,y),QPointF(x+w,y));
                if(i && notes[i-1]) p.drawLine(QPointF(x,pitchY(notes[i-1])),QPointF(x,y));
                p.setPen(Qt::NoPen);p.setBrush(accent);p.drawEllipse(QPointF(x+w/2,y),4,4);
            } else {
                int key=midi(notes[i]), row=key-bottom;
                bool outside=row<0 || row>=rows;
                const QRectF cell(x+2,height()-(qBound(0,row,rows-1)+1)*h+1,w-4,h-2);
                p.setPen(Qt::NoPen);p.setBrush(outside?ink:accent);
                p.drawRoundedRect(cell,4,4);
                p.setPen(outside ? base : onAccent);
                QString label=outside ? (row<0?"↓":"↑") : noteName(key);
                if(cell.width()>p.fontMetrics().horizontalAdvance(label)) p.drawText(cell,Qt::AlignCenter,label);
            }
        }
        if(position>=0) {
            double x=gutter+w*position;
            p.setPen(QPen(base,4));
            p.drawLine(QPointF(x,header),QPointF(x,height()));
            p.setPen(QPen(ink,2));
            p.drawLine(QPointF(x,header),QPointF(x,height()));
            p.setBrush(ink);
            p.drawPolygon(QPolygonF{{x-4,header-5},{x+4,header-5},{x,header}});
        }
    }
public:
    int baseFor(int low) const {return qBound(27,low-1-(rows-12)/2,highestBase());}
    int highestBase() const {return 112-rows;} // 5,000 Hz rounds to MIDI note 111.
    bool fx=false;
    QList<int> notes{0};
    int bottom=60, selected=0, anchor=0;
    std::function<void(QString)> message;
    double position=-1;
    std::function<void()> checkpoint;
    std::function<void(int)> changed,audition;
    Roll() {
        setProperty("customHoverHelp",true);
        setMinimumSize(320,160);
        setObjectName("PianoRoll");
        setAccessibleName("Note and pitch grid");
        setCursor(Qt::CrossCursor);setFocusPolicy(Qt::StrongFocus);
    }
    void reveal() {
        int key=midi(notes[selected]);
        if(key>=0 && (key<bottom || key>=bottom+rows)) bottom=qBound(27,key-6,highestBase());
    }
};

class Composer final : public Workspace {
    QString project;
    QSettings library{"PicoGameEngine","SceneStudio"};
    QListWidget *list=new QListWidget;
    Roll *roll=new Roll;
    QLineEdit *name=new QLineEdit;
    QSpinBox *steps=new StepField, *ms=new StepField, *bpm=new StepField, *hz=new StepField;
    QLabel *duration=new QLabel, *selection=new QLabel, *feedback=new QLabel, *clock=new QLabel;
    QLabel *headingTools=new QLabel("Variations");
    QTabBar *tabs=new QTabBar;
    QComboBox *chip=new QComboBox;
    QString chips[2]={audio_preferences::chip(false),audio_preferences::chip(true)};
    bool previewEdits=QSettings("PicoGameEngine","SceneStudio").value("audio/previewEdits",true).toBool();
    void refreshPreferences(bool music,bool fx) override {
        previewEdits=QSettings("PicoGameEngine","SceneStudio").value("audio/previewEdits",true).toBool();
        if(music)chips[0]=audio_preferences::chip(false);
        if(fx)chips[1]=audio_preferences::chip(true);
        if(roll->fx?fx:music) {
            stop();
            chip->setCurrentIndex(chip->findData(chips[roll->fx]));
        }
    }
    QPushButton *loop,*undo,*redo,*insert,*test,*cancel;
    QPushButton *lockRhythm,*lockPitch;
    QWidget *octaves=new QWidget;
    bool updating=false,arena=false;
    ApplyTrack applyNode;
    bool nodeEffect=false, previousMode=false;

    struct Buffer {
        QString value;
        QStringList past, future;
        bool loop;
    };
    Buffer buffers[2]={{theme,{},{},true},{chime,{},{},false}};
    Buffer nodeBuffer;
    Buffer &buffer(bool fx){return applyNode && fx==nodeEffect ? nodeBuffer : buffers[fx];}
    Buffer &current(){return buffer(roll->fx);}
    Pattern pattern() const {
        return {name->text(),ms->value(),roll->notes};
    }
    void checkpoint() {
        auto &b=current();
        if(b.past.isEmpty() || b.past.last()!=b.value) b.past<<b.value;
        if(b.past.size()>100) b.past.removeFirst();
        b.future.clear();
    }
    void history(bool back) {
        auto &b=current();
        auto &source=back ? b.past : b.future;
        auto &dest=back ? b.future : b.past;
        if(source.isEmpty()) return;
        dest<<b.value;
        load(source.takeLast());
    }
    void sync() {
        updating=true;
        const auto clip=pattern();
        auto &b=current();
        b.value=clip.value();
        roll->anchor=qMin(int(clip.notes.size())-1,roll->anchor);
        list->clearSelection();
        for(int j=0;j<list->count();++j) {
            auto *item=list->item(j);
            if(item->data(Qt::UserRole)==b.value && item->data(Qt::UserRole+1).toBool()==roll->fx) {
                item->setSelected(true);
                break;
            }
        }
        int i=roll->selected;
        steps->setValue(clip.notes.size());
        hz->setValue(clip.notes[i]);
        selection->setText(QString("Step %1   /   %2").arg(i+1,2,10,QChar('0')).arg(noteName(midi(clip.notes[i]))));
        bpm->setValue(qRound(15000./clip.ms));
        const QString timing=roll->fx ? "Pitch curve" : QString("%1 BPM").arg(15000./clip.ms,0,'f',1);
        duration->setText(timing+QString("    ·    %1 s").arg(clip.length()/1000.,0,'f',3));
        undo->setEnabled(!b.past.isEmpty());
        redo->setEnabled(!b.future.isEmpty());
        roll->update();
        updating=false;
    }
    void load(const QString &value) {
        stop();
        Pattern p(value);
        updating=true;
        name->setText(p.name);
        ms->setValue(p.ms);
        roll->notes=p.notes;
        roll->anchor=roll->selected=qMin(roll->selected,int(p.notes.size())-1);
        auto voiced=p.notes;
        voiced.removeAll(0);
        if(!voiced.isEmpty()) {
            int low=midi(*std::min_element(voiced.begin(),voiced.end()));
            roll->bottom=roll->baseFor(low);
        }
        sync();
    }
    void mode(bool fx) {
        roll->fx=fx;
        chip->setCurrentIndex(chip->findData(chips[fx]));
        const QSignalBlocker block(tabs);
        tabs->setCurrentIndex(fx?1:0);
        if(tabChanged)tabChanged();
        loop->setChecked(current().loop);
        octaves->setVisible(!fx);
        bpm->setVisible(!fx);
        test->setVisible(!fx);
        updateAction();
        roll->selected=0;
        load(current().value);
        if(!list->selectedItems().isEmpty()) list->scrollToItem(list->selectedItems().first());
        message(fx?"Draw the pitch with a drag. Right-click for silence.":"Click to place a note. Drag to move it. Right-click to erase.");
    }
    void updateAction() {
        const bool fx=roll->fx;
        cancel->setVisible(bool(applyNode));
        insert->setText(applyNode?"Use track":fx?(arena?"Add on hit":"Add on pickup"):"Add on start");
        insert->setIcon(commandIcon(insert->text()));
        insert->setEnabled(!applyNode || fx==nodeEffect);
        insert->setToolTip(applyNode && fx!=nodeEffect ? "Return to the node’s tab to use its track" : QString());
    }
    void fillLibrary() {
        list->clear();
        auto section=[this](QString text) {
            auto *item=new QListWidgetItem(text,list);
            item->setFlags(Qt::ItemIsEnabled);
            item->setBackground(palette().button());
            auto font=list->font();
            font.setBold(true);
            item->setFont(font);
        };
        auto add=[this](QString s,bool fx) {
            if(!valid(s)) return;
            Pattern p(s);
            auto *item=new QListWidgetItem(fx ? icon() : studio_icons::glyph(studio_icons::Mark::Music),p.name,list);
            item->setData(Qt::UserRole,s);
            item->setData(Qt::UserRole+1,fx);
            item->setToolTip(QString("%1 steps · %2 ms").arg(p.notes.size()).arg(p.length()));
        };
        for(bool fx:{false,true}) {
            section(fx?"Sound FX":"Music");
            for(const auto &clip:factoryClips()) if(clip.effect==fx) add(clip.value,fx);
        }
        if (!project.isEmpty()) {
            project_assets::Store store(QFileInfo(project).absoluteDir());
            bool first=true;
            for (const auto &kind:{"music","sound"}) for (const auto &track:store.values(kind)) {
                if (first) {section("Project tracks");first=false;}
                add(track.second.toString(),QString(kind)=="sound");
            }
        }
        if(!library.childKeys().isEmpty()) section("My Tracks");
        for(auto key:library.childKeys())
            add(library.value(key).toString(),library.value("effects/"+key,false).toBool());
    }
    void message(const QString &text) {
        feedback->setText(text);
        feedback->setToolTip(text);
    }
    bool check() {
        if(valid(current().value)) return true;
        message("Use a name of 1–20 letters, digits or underscores. Start with a letter or underscore.");
        name->setFocus();
        return false;
    }
    void save() {
        if(!check()) return;
        auto key=name->text();
        if (!project.isEmpty()) {
            auto error=project_assets::Store(QFileInfo(project).absoluteDir()).save(roll->fx ? "sound" : "music",key,current().value);
            if (!error.isEmpty()) {message(error);return;}
            fillLibrary();sync();
            message("Saved to Project tracks. Existing rules keep their version.");
            return;
        }
        if(library.contains(key) && library.value(key)!=current().value &&
           QMessageBox::question(this,"Save track","Replace the saved track “"+key+"”?",QMessageBox::Yes|QMessageBox::No,QMessageBox::No)!=QMessageBox::Yes) return;
        library.setValue(key,current().value);
        library.setValue("effects/"+key,roll->fx);
        library.sync();
        fillLibrary();sync();
        message(library.status()==QSettings::NoError?"Saved to My Tracks on this computer. Existing nodes keep their copies.":"Could not save your local library.");
    }
    void exportWave() {
        if(!check()) return;
        auto path=chooseSavePath(this,"Export WAV",name->text()+".wav","Wave audio (*.wav)");
        if(path.isEmpty()) return;
        QSaveFile file(path);
        auto bytes=chips[roll->fx]=="studio"?wav(current().value):studio_midi::Song::fromClip(current().value).render(-1,-1,chips[roll->fx]);
        bool ok=!bytes.isEmpty() && file.open(QIODevice::WriteOnly) && file.write(bytes)==bytes.size() && file.commit();
        message(ok?"Exported one pass as 16-bit mono PCM.":"Could not export WAV · "+file.errorString());
    }
    void generate(bool mutate) {
        checkpoint();
        auto *random=QRandomGenerator::global();
        static constexpr int scale[]={0,2,4,7,9,12,14,16};
        int key=random->bounded(45,88);
        auto &notes=roll->notes;
        for(int &n:notes) {
            if(mutate && random->bounded(3)) continue;
            if(!lockRhythm->isChecked() && random->bounded(5)==0) {n=0;continue;}
            if(!n && lockRhythm->isChecked()) continue;
            if(lockPitch->isChecked()) {
                if(!n) n=roll->fx?440:frequency(roll->bottom);
                continue;
            }
            key=qBound(28,key+random->bounded(-9,10),97);
            n=frequency(roll->fx ? key : roll->bottom+scale[random->bounded(8)]);
        }
        stop();sync();
    }

    TrackPlayer player;
    QTimer tick;
    QElapsedTimer elapsed;
    int first=0, resume=-1;
    bool interrupted=false;
    void stop() override {
        tick.stop();player.stop();
        interrupted=false;resume=-1;
        roll->position=-1;roll->update();
        clock->setText("00.000");
    }
    void audition(int f) {
        if(f && !tick.isActive()) player.preview("Note|110|"+QString::number(f),chips[roll->fx]);
    }
    void start(int step=0,bool fx=false) {
        interrupted=fx;
        first=step;
        Pattern clip(fx?buffer(true).value:current().value);
        clip.name="Preview";
        player.preview(clip.value(step),chips[fx || roll->fx]);
        message(TrackPlayer::status());
        elapsed.restart();
        tick.start();
        advance();
    }
    void advance() {
        int now=elapsed.elapsed();
        if(interrupted) {
            if(now>=Pattern(buffer(true).value).length()) {
                if(resume>=roll->notes.size() && !loop->isChecked()) stop();
                else start(resume%roll->notes.size());
            }
            return;
        }
        const int time=first*ms->value()+now;
        if(time>=roll->notes.size()*ms->value()) {
            if(loop->isChecked()) start(); else stop();
            return;
        }
        roll->position=double(time)/ms->value();
        clock->setText(QString::number(time/1000.,'f',3).rightJustified(6,'0'));
        roll->update();
    }
    void playEffect() {
        if(!tick.isActive()) start();
        if(interrupted) return;
        resume=int(roll->position)+1;
        start(0,true);
        message("Effect takes priority · "+Pattern(buffer(true).value).name+"    /    "+TrackPlayer::status());
    }
    void hideEvent(QHideEvent *) override {stop();}
    void resizeEvent(QResizeEvent *) override {
        headingTools->setVisible(height()>=270);
    }
    void changeEvent(QEvent *event) override {
        QWidget::changeEvent(event);
        if(event->type()==QEvent::PaletteChange)
            for(int i=0;i<list->count();++i)
                if(!list->item(i)->data(Qt::UserRole).isValid())
                    list->item(i)->setBackground(palette().button());
    }
    bool event(QEvent *event) override {
        // Keep scene commands available, but route editing keys to the focused workspace.
        if(event->type()==QEvent::ShortcutOverride || event->type()==QEvent::KeyPress) {
            auto *key=static_cast<QKeyEvent*>(event);
            const bool back=key->matches(QKeySequence::Undo), forward=key->matches(QKeySequence::Redo);
            if(back || forward || key->key()==Qt::Key_Space || key->key()==Qt::Key_Escape) {
                key->accept();
                if(event->type()==QEvent::KeyPress) {
                    if(back || forward) history(back);
                    else if(key->key()==Qt::Key_Escape) dismiss();
                    else if(tick.isActive()) stop(); else start();
                }
                return true;
            }
        }
        return QWidget::event(event);
    }
    void setProject(const QString &manifest) override {
        project=project_assets::projectId(manifest).isEmpty() ? QString() : manifest;
        fillLibrary();
    }
    void openTrack(Clip clip) override {
        if (!valid(clip.value)) {message("Invalid project track.");return;}
        finishNode();
        mode(clip.effect);
        checkpoint();load(clip.value);
    }
    bool effectTab() const override {return roll->fx;}
    void selectTab(bool effect) override {tabs->setCurrentIndex(effect?1:0);}
    void editSequence(bool tracker) override {
        if(!check() || (tracker && !studio_tracker::available())) return;
        const auto path=tracker?studio_midi::chooseTracker(this):QString();
        if(tracker && path.isEmpty()) return;
        convert(path,roll->fx,false);
    }
    void openMidi(const QString &path,bool fx) override {
        convert(path,fx,!path.isEmpty());
    }
    void convert(const QString &path,bool fx,bool projectFile) {
        stop();
        const auto initial=buffer(fx).value;
        const auto value=studio_midi::editor(this,initial,fx,path,chips[fx]);
        if(value.isEmpty()) return;
        if(projectFile) finishNode();
        mode(fx);
        checkpoint();load(value);
        message("Converted to tones. The source stays unchanged.");
    }
    void setArena(bool enabled) override {arena=enabled;updateAction();}
    void editNode(Clip initial,ApplyTrack apply) override {
        if(!applyNode) previousMode=roll->fx;
        applyNode=std::move(apply);
        nodeEffect=initial.effect;
        const bool ok=valid(initial.value);
        nodeBuffer={ok ? initial.value : (nodeEffect?chime:theme),{},{},!nodeEffect};
        mode(nodeEffect);
        if(!ok) message("Invalid track. Use track replaces it with the displayed pattern. Cancel keeps the original.");
    }
    void finishNode() override {
        if(!applyNode) return;
        applyNode={};
        mode(previousMode);
    }
public:
    QSize sizeHint() const override {return {1000,380};}
    Composer() {
        setObjectName("AudioStudio");
        library.beginGroup("gameplay/tracks");
        auto *page=new QVBoxLayout(this);
        page->setContentsMargins(5,2,5,4);
        page->setSpacing(2);
        auto row=[](QVBoxLayout *box) {
            auto *line=new QHBoxLayout;
            line->setSpacing(4);
            box->addLayout(line);
            return line;
        };
        auto button=[this](QHBoxLayout *line,QString title,auto run,QString id="",QIcon glyph={}) {
            auto *b=new CompactCommand(glyph.isNull()?commandIcon(title):glyph,title);
            b->setObjectName(id);
            b->setAutoDefault(false);
            line->addWidget(b);
            connect(b,&QPushButton::clicked,this,run);
            return b;
        };

        // Match the scene ribbon. Playback stays put when the task changes.
        auto *top=row(page);
        tabs->setObjectName("CommandTabs");
        tabs->setAccessibleName("Audio tools");
        tabs->setDrawBase(false);
        tabs->setExpanding(false);
        tabs->addTab("Music");
        tabs->addTab("Sound FX");
        top->addWidget(tabs);
        button(top,"MIDI…",[this]{editSequence(false);},"MidiEditor")
            ->setToolTip("Record or edit MIDI and import tracker modules such as XM, MOD, IT and S3M.");
        auto *tracker=button(top,"Tracker…",[this]{editSequence(true);},"TrackerImport");
        tracker->setEnabled(studio_tracker::available());
        tracker->setToolTip(studio_tracker::available()?"Import tracker notes into the current Music or Sound FX draft.":"Requires libopenmpt.");
        connect(tabs,&QTabBar::currentChanged,this,[this](int i){mode(i==1);});
        top->addWidget(commandDivider());
        undo=button(top,"Undo",[this]{history(true);},"UndoClip");
        redo=button(top,"Redo",[this]{history(false);},"RedoClip");
        button(top,"Clear",[this]{checkpoint();stop();roll->notes.fill(0);sync();},"ClearClip");
        top->addStretch();
        auto field=[](QHBoxLayout *line,QString title,QSpinBox *spin){
            auto *label=new QLabel(title);
            label->setBuddy(spin);
            line->addWidget(label);
            line->addWidget(spin);
        };
        steps->setObjectName("Steps");steps->setRange(1,32);
        field(top,"Steps",steps);
        top->addSpacing(6);
        ms->setObjectName("StepMs");ms->setRange(40,2000);ms->setSuffix(" ms");
        field(top,"Step",ms);
        bpm->setRange(8,375);bpm->setSuffix(" BPM");bpm->setObjectName("BPM");
        bpm->setAccessibleName("Tempo in beats per minute");
        top->addWidget(bpm);
        top->addStretch();
        top->addWidget(commandDivider());
        clock->setObjectName("ViewLabel");
        clock->setMinimumWidth(fontMetrics().horizontalAdvance("88.888")+10);
        clock->setAlignment(Qt::AlignCenter);
        top->addWidget(clock);
        auto *play=new QToolButton;
        play->setObjectName("play");
        play->setIcon(author::icon(author::Icon::Play,true));
        play->setText("Play");
        play->setToolTip("Play the current track (Space)");
        play->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        connect(play,&QToolButton::clicked,this,[this]{start();});
        top->addWidget(play);
        button(top,"Stop",[this]{stop();},"StopClip");
        loop=button(top,"Loop",[this]{current().loop=loop->isChecked();},"LoopClip");
        loop->setCheckable(true);
        test=button(top,"Test FX",[this]{playEffect();},"TestFX");
        test->setToolTip("Interrupt this melody with the Sound FX clip, then resume on the next step.");
        auto policy=test->sizePolicy();
        policy.setRetainSizeWhenHidden(true);
        test->setSizePolicy(policy);

        auto *body=row(page);
        body->setSpacing(8);
        page->setStretchFactor(body,1);
        auto *side=new QVBoxLayout;
        body->addLayout(side);
        auto *heading=new QLabel("Track Library");
        heading->setObjectName("PanelHeading");
        side->addWidget(heading);
        list->setIconSize({18,18});
        list->setMinimumHeight(64);
        list->setObjectName("TrackLibrary");
        list->setAccessibleName(heading->text());
        list->setFixedWidth(fontMetrics().horizontalAdvance("MMMMMMMMMMMM")+34);
        side->addWidget(list,1);
        fillLibrary();
        connect(list,&QListWidget::itemClicked,this,[this](QListWidgetItem *item){
            auto s=item->data(Qt::UserRole).toString();
            if(s.isEmpty()) return;
            mode(item->data(Qt::UserRole+1).toBool());
            checkpoint();load(s);
        });
        itemShortcuts(list,[this](auto add,auto *item){
            if(item->data(Qt::UserRole).toString().isEmpty()) return;
            add(item->data(Qt::UserRole+1).toBool()?"Edit Sound FX":"Edit Music",
                [this,item]{list->itemClicked(item);});
            add("Preview",[this,item]{list->itemClicked(item);start();});
        });
        connect(list,&QListWidget::itemActivated,list,&QListWidget::itemClicked);

        body->addWidget(roll,1);
        setFocusProxy(roll);
        auto *inspector=new QVBoxLayout;
        inspector->setSpacing(1);
        body->addLayout(inspector);
        auto *track=row(inspector);
        track->addWidget(new QLabel("Track name"));
        name->setMaxLength(20);name->setObjectName("TrackName");name->setMinimumWidth(90);
        name->setValidator(new QRegularExpressionValidator(QRegularExpression("[A-Za-z_][A-Za-z0-9_]{0,19}"),name));
        name->setToolTip("Name · letters, digits and underscores");
        name->setAccessibleName("Track name");
        track->addWidget(name,1);
        auto *info=row(inspector);
        selection->setObjectName("ViewLabel");
        selection->setMinimumWidth(fontMetrics().horizontalAdvance("Step 32   /   C♯8")+14);
        info->addWidget(selection);
        hz->setObjectName("Frequency");hz->setRange(0,5000);hz->setSuffix(" Hz");hz->setSpecialValueText("Rest");
        hz->setAccessibleName("Selected step frequency");
        info->addWidget(hz);
        button(info,"Rest",[this]{hz->setValue(0);});
        auto *nav=row(inspector);
        auto *octave=new QHBoxLayout(octaves);
        octave->setContentsMargins(0,0,0,0);
        octave->setSpacing(4);

        button(octave,"Oct −",[this]{roll->bottom=qMax(27,roll->bottom-12);roll->update();})->setToolTip("Show the octave below");
        button(octave,"Oct +",[this]{roll->bottom=qMin(roll->highestBase(),roll->bottom+12);roll->update();})->setToolTip("Show the octave above");
        nav->addWidget(octaves);
        nav->addStretch();
        nav->addWidget(duration);
        headingTools->setObjectName("PanelHeading");
        headingTools->setSizePolicy(QSizePolicy::Preferred,QSizePolicy::Ignored);
        headingTools->setMaximumHeight(headingTools->sizeHint().height());
        inspector->addWidget(headingTools,1);
        auto *variations=row(inspector);
        button(variations,"Generate",[this]{generate(false);},"Generate",studio_icons::glyph(studio_icons::Mark::Dice));
        button(variations,"Mutate",[this]{generate(true);},"Mutate");
        variations=row(inspector);
        auto lock=studio_icons::glyph(studio_icons::Mark::Lock);
        lockRhythm=button(variations,"Lock rests",[this](bool on){if(on)lockPitch->setChecked(false);},"LockRests",lock);
        lockPitch=button(variations,"Lock pitch",[this](bool on){if(on)lockRhythm->setChecked(false);},"LockPitch",lock);
        lockRhythm->setCheckable(true);
        lockPitch->setCheckable(true);

        inspector->addStretch();

        auto *bottom=row(page);
        feedback->setTextFormat(Qt::PlainText);
        feedback->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
        feedback->setMinimumHeight(fontMetrics().height()+4);
        bottom->addWidget(new QLabel("Chip"));
        chip->setAccessibleName("Preview chip");
        chip->setObjectName("AudioChip");
        chip->setToolTip("Sound for desktop audition and WAV export. Game rules keep the original tone sequence.");
        for(auto id:studio_chip::chips()) chip->addItem(studio_chip::label(id),id);
        connect(chip,&QComboBox::activated,this,[this]{
            stop();
            chips[roll->fx]=chip->currentData().toString();
            message("Preview and WAV use "+chip->currentText()+". Games keep tones.");
        });
        bottom->addWidget(chip);
        bottom->addWidget(feedback,1);
        button(bottom,"Export WAV…",[this]{exportWave();});
        button(bottom,"Save track",[this]{save();},"SaveTrack")->setToolTip("Save to Project tracks or to My Tracks in a standalone scene");
        bottom->addWidget(commandDivider());
        cancel=button(bottom,"Cancel",[this]{back();},"CancelNode");
        insert=new QPushButton;
        insert->setAutoDefault(false);
        insert->setObjectName("Main");
        bottom->addWidget(insert);
        connect(insert,&QPushButton::clicked,this,[this]{
            if(!check()) return;
            stop();
            if(!applyNode) {add({current().value,roll->fx});return;}
            if(applyNode(current().value)) back();
            else message("The rule changed. Save this track, then reopen the node to edit it.");
        });
        tick.setInterval(12);tick.setTimerType(Qt::PreciseTimer);
        connect(&tick,&QTimer::timeout,this,[this]{advance();});
        roll->message=[this](QString text){message(text);};
        roll->checkpoint=[this]{checkpoint();stop();};
        roll->changed=[this](int f){sync();if(previewEdits)audition(f);};
        roll->audition=[this](int f){audition(f);};
        connect(name,&QLineEdit::textEdited,this,[this]{checkpoint();sync();});
        for(auto *spin:{steps,ms,bpm,hz}) spin->setKeyboardTracking(false);
        connect(steps,&QSpinBox::valueChanged,this,[this](int n){
            if(updating) return;
            checkpoint();stop();roll->notes.resize(n);roll->selected=qMin(roll->selected,n-1);sync();
        });
        connect(ms,&QSpinBox::valueChanged,this,[this]{if(!updating){checkpoint();stop();sync();}});
        connect(bpm,&QSpinBox::valueChanged,this,[this](int b){if(!updating) ms->setValue(qRound(15000./b));});
        connect(hz,&QSpinBox::valueChanged,this,[this](int n){
            if(updating) return;
            int &v=roll->notes[roll->selected];
            checkpoint();stop();
            v=n>0 && n<40 ? (v>=40?0:40) : n;
            roll->reveal();sync();if(previewEdits)audition(v);
        });
        mode(false);
    }
};
}

QList<Clip> factoryClips() {
    return {
        {theme,false},
        {"Meadow|180|392,494,587,0,494,440,392,0",false},
        {"Nightfall|150|220,262,330,392,440,0,392,330,196,247,294,370,392,0,330,294",false},
        {"Orbit|100|330,494,659,494,392,494,659,494,294,440,587,440,262,392,523,392",false},
        {chime,true},
        {"Coin|80|784,1047",true},
        {"Jump|45|196,247,330,440,587,784,1047,1319",true},
        {"Laser|40|2500,1860,1400,950,550,360,240,160,100,60",true},
        {"Hit|40|185,92,155,66,55,42",true},
        {"Step|80|196,131",true}};
}

QIcon icon(){return commandIcon("Audio Studio");}
Workspace *Workspace::create(){return new Composer;}

QByteArray wav(const QString &value) {
    if(!valid(value)) return {};
    constexpr int rate=22050;
    auto data=TrackPlayer::render(value,rate,1);
    QByteArray bytes;
    QDataStream out(&bytes,QIODevice::WriteOnly);
    out.setByteOrder(QDataStream::LittleEndian);
    out.writeRawData("RIFF",4);
    out<<quint32(36+data.size());
    out.writeRawData("WAVEfmt ",8);
    out<<quint32(16)<<quint16(1)<<quint16(1)<<quint32(rate)<<quint32(2*rate)<<quint16(2)<<quint16(16);
    out.writeRawData("data",4);
    out<<quint32(data.size());
    if(QSysInfo::ByteOrder==QSysInfo::BigEndian)
        for(int i=0;i<data.size();i+=2) std::swap(data[i],data[i+1]);
    return bytes+data;
}
}
