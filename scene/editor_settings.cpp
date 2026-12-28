#include "editor_settings.hpp"
#include "tool_form.hpp"
#include "editor_themes.hpp"
#include "appearance.hpp"
#include "audio_preferences.hpp"
#include "blender.hpp"
#include "gpu_raster.hpp"
#include "studio_icons.hpp"
#include "midi.hpp"
#include "pie_menu.hpp"
#include "ribbon.hpp"
#include <QMouseEvent>
#include <QScrollBar>
#include <QStyle>
#include <QTimer>
#include <QToolButton>
#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QJsonArray>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QPainter>
#include <QPushButton>
#include <QScrollArea>
#include <QShortcut>
#include <QSpinBox>
#include <QStackedWidget>
#include <QStyledItemDelegate>
#include <QVBoxLayout>
#include <algorithm>

namespace {
using Mark=studio_icons::Mark;

QLabel *heading(QString text,int extra=0) {
    auto *label=new QLabel(text);
    auto font=label->font();
    if(font.pointSizeF()>0)font.setPointSizeF(font.pointSizeF()+extra);
    else font.setPixelSize(font.pixelSize()+extra);
    font.setBold(true);
    label->setFont(font);
    return label;
}
QLabel *description(QString text) {
    auto *label=new QLabel(text);
    label->setTextFormat(Qt::PlainText);
    label->setWordWrap(true);
    label->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    return label;
}

// Keep native list navigation and accessibility while drawing each candidate
// with its own colors, independent of the currently previewed palette.
class ThemeRow final : public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;
    QSize sizeHint(const QStyleOptionViewItem &opt,const QModelIndex &) const override {
        return {260,qMax(70,2*opt.fontMetrics.height()+30)};
    }
    void paint(QPainter *p,const QStyleOptionViewItem &o,const QModelIndex &index) const override {
        const auto &t=editor_themes::themes.at(index.row());
        const auto palette=qApp->palette();
        const bool selected=o.state & QStyle::State_Selected;
        const auto bg=palette.base().color(),accent=palette.highlight().color();
        p->save();
        p->setRenderHint(QPainter::Antialiasing);
        QRect r=o.rect.adjusted(1,3,-2,-3);
        p->setPen(selected?QPen(accent,2):QPen(Qt::NoPen));
        p->setBrush(o.state & QStyle::State_MouseOver?palette.button().color():bg);
        p->drawRoundedRect(r,7,7);
        const int cy=r.center().y();
        const QRect sample(r.left()+12,cy-21,75,42);
        p->setPen(QColor(t.line));p->setBrush(QColor(t.surface));p->drawRoundedRect(sample,4,4);
        p->setPen(Qt::NoPen);
        p->fillRect(sample.adjusted(4,4,-4,-31),QColor(t.button));
        p->fillRect(sample.adjusted(5,5,-55,-32),QColor(t.accent));
        p->fillRect(sample.adjusted(4,14,-48,-4),QColor(t.base));
        for(int i=0;i<3;++i)p->fillRect(sample.left()+7,sample.top()+18+i*6,14-i*2,2,QColor(t.ink));
        p->setBrush(QColor(t.accent));
        p->drawRoundedRect(sample.adjusted(34,17,-8,-16),2,2);
        p->fillRect(sample.adjusted(34,30,-21,-9),QColor(t.line));
        const int start=sample.right()+14;
        const bool colors=r.width()>438;
        const int room=r.right()-start-(colors?132:46);
        auto font=o.font;font.setBold(true);
        p->setFont(font);p->setPen(palette.text().color());
        p->drawText(QRect(start,r.top(),room,r.height()/2-2),Qt::AlignLeft|Qt::AlignBottom,t.name);
        p->setFont(o.font);
        p->drawText(QRect(start,cy+3,room,r.height()/2-3),Qt::AlignLeft|Qt::AlignTop,
                    o.fontMetrics.elidedText(t.description,Qt::ElideRight,room));
        if(colors) {
            int x=r.right()-112;
            for(auto color:{t.base,t.button,t.ink,t.accent}) {
                p->setPen(QColor(t.line));p->setBrush(QColor(color));
                p->drawEllipse(QPoint(x,cy),7,7);x+=18;
            }
        }
        p->setBrush(selected?accent:Qt::transparent);
        p->setPen(QPen(selected?accent:palette.mid().color(),1.5));
        p->drawEllipse(QPoint(r.right()-23,cy),9,9);
        if(selected) {
            p->setPen(QPen(palette.highlightedText().color(),2,Qt::SolidLine,Qt::RoundCap));
            p->drawLine(r.right()-27,cy,r.right()-24,cy+3);
            p->drawLine(r.right()-24,cy+3,r.right()-19,cy-3);
        }
        p->restore();
    }
};

class SettingsDialog final : public ToolForm {
public:
    using ToolForm::ToolForm;
    // The active category already provides scrolling. Do not let the outer
    // Tools scroll area size this form to the tallest category.
    bool hasHeightForWidth() const override {return false;}
    int heightForWidth(int) const override {return -1;}
    QSize minimumSizeHint() const override {return {345,290};}
    void keyPressEvent(QKeyEvent *key) override {
        auto *search=findChild<QLineEdit*>("FindSettings");
        if(key->key()==Qt::Key_Escape && search && !search->text().isEmpty()) {
            search->clear();
            key->accept();
            return;
        }
        ToolForm::keyPressEvent(key);
    }
    std::function<void()> fit;
    void resizeEvent(QResizeEvent *event) override {
        QDialog::resizeEvent(event);
        if(fit)fit();
    }
};

class SettingRow final : public QFrame {
public:
    QCheckBox *toggle=nullptr;
    QBoxLayout *line=new QBoxLayout(QBoxLayout::LeftToRight,this);
    QWidget *controls=nullptr;
    void resizeEvent(QResizeEvent *event) override {
        QFrame::resizeEvent(event);
        if(!controls)return;
        bool stack=width()<controls->sizeHint().width()+fontMetrics().horizontalAdvance("Graphics card")+58;
        line->setDirection(stack?QBoxLayout::TopToBottom:QBoxLayout::LeftToRight);
        line->setAlignment(controls,stack?Qt::AlignRight:Qt::AlignVCenter);
    }
    void mousePressEvent(QMouseEvent *e) override {
        if(toggle && !controls->geometry().contains(e->pos()) && e->button()==Qt::LeftButton) {armed=true;e->accept();return;}
        QFrame::mousePressEvent(e);
    }
    void mouseReleaseEvent(QMouseEvent *e) override {
        if(armed && e->button()==Qt::LeftButton) {
            armed=false;
            if(rect().contains(e->pos())){toggle->setFocus(Qt::MouseFocusReason);toggle->click();}
            e->accept();return;
        }
        QFrame::mouseReleaseEvent(e);
    }
private:
    bool armed=false;
};

class Switch final : public QCheckBox {
public:
    QSize sizeHint() const override {return {44,28};}
    bool hitButton(const QPoint &pos) const override {return rect().contains(pos);}
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);p.setRenderHint(QPainter::Antialiasing);
        auto pal=qApp->palette();
        p.setPen(hasFocus()?QPen(pal.text().color(),2):QPen(Qt::NoPen));
        p.setBrush(isChecked()?pal.highlight():pal.mid());
        p.drawRoundedRect(rect().adjusted(2,4,-2,-4),10,10);
        p.setPen(Qt::NoPen);
        p.setBrush(isChecked()?pal.highlightedText():pal.base());
        p.drawEllipse(QPoint(isChecked()?width()-13:13,height()/2),7,7);
    }
};
}

void EditorSettings::show(QWidget *parent) const {
    if(ToolForm::resume(parent,"EditorSettings"))return;
    auto &d=*new SettingsDialog(parent);
    d.setProperty("workspaceTool",true);
    d.setWindowTitle("Editor Settings");
    d.setObjectName("EditorSettings");
    d.resize(824,566);
    auto &outer=*new QVBoxLayout(&d);
    // Each category scrolls independently. Keep the footer and category
    // selector inside the dock even after a theme changes the style metrics.
    outer.setSizeConstraint(QLayout::SetNoConstraint);
    d.setMinimumSize(345,290);
    d.setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Ignored);
    outer.setContentsMargins(0,0,0,0);outer.setSpacing(0);
    auto *body=new QBoxLayout(QBoxLayout::LeftToRight);
    body->setSpacing(0);
    outer.addLayout(body,1);
    auto *side=new QFrame;
    side->setObjectName("SettingsSide");
    body->addWidget(side);
    auto *rail=new QVBoxLayout(side);
    rail->setContentsMargins(12,21,12,16);rail->setSpacing(14);
    auto *title=heading("Settings",4);
    title->setIndent(5);rail->addWidget(title);
    auto *search=new QLineEdit;
    search->setObjectName("FindSettings");search->setAccessibleName("Find settings");
    search->setPlaceholderText("Find settings");search->setClearButtonEnabled(true);
    search->addAction(studio_icons::glyph(Mark::Search),QLineEdit::LeadingPosition);
    search->setToolTip("Find settings (Ctrl+F). Press Esc to clear.");
    rail->addWidget(search);
    auto *nav=new QListWidget;
    nav->setObjectName("SettingsNav");nav->setAccessibleName("Settings categories");
    nav->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    nav->setIconSize({18,18});nav->setSpacing(1);
    rail->addWidget(nav,1);
    auto *stack=new QStackedWidget;
    body->addWidget(stack,1);
    auto *footer=new QFrame;
    footer->setObjectName("SettingsFooter");
    outer.addWidget(footer);
    auto *bar=new QHBoxLayout(footer);
    bar->setContentsMargins(14,12,18,12);
    auto *reset=new QPushButton("Reset");
    reset->setAutoDefault(false);
    auto *resetMenu=new QMenu(reset);
    auto *resetPage=resetMenu->addAction("Reset this page");
    auto *resetAll=resetMenu->addAction("Restore Defaults");
    reset->setMenu(resetMenu);
    bar->addWidget(reset);
    auto *status=description("");
    status->setAlignment(Qt::AlignVCenter|Qt::AlignLeft);
    status->setObjectName("SettingsStatus");
    status->setMinimumWidth(85);
    bar->addWidget(status,1);
    auto *buttons=new QDialogButtonBox(QDialogButtonBox::Ok|QDialogButtonBox::Cancel|QDialogButtonBox::Apply);
    auto *apply=buttons->button(QDialogButtonBox::Apply);
    auto *ok=buttons->button(QDialogButtonBox::Ok);
    ok->setObjectName("SaveSettings");
    ok->setIcon(editorToolIcon(studio_icons::glyph(Mark::Check).pixmap(32),true));
    bar->addWidget(buttons);

    const auto state=inspect();
    const auto choices=state["choices"].toObject(),defaults=state["defaults"].toObject();
    const auto caps=state["capabilities"].toObject();
    auto &baseline=d.keep<QJsonObject>(state["settings"].toObject());
    QSettings prefs("PicoGameEngine","SceneStudio");
    auto &savedPath=d.keep<QString>(prefs.value(Blender::setting).toString());
    auto &savedDevice=d.keep<QString>(GpuRaster::deviceId());
    auto &draft=d.keep<QJsonObject>(baseline);
    auto *path=new QLineEdit(savedPath);
    auto *device=new QComboBox;
    auto changes=[&draft,&baseline]{
        QJsonObject patch;
        for(auto it=draft.begin();it!=draft.end();++it)if(it.value()!=baseline[it.key()])patch[it.key()]=it.value();
        return patch;
    };
    struct Hit {QWidget *row,*control;QString keywords;};
    struct Page {
        QVBoxLayout *layout;
        QScrollArea *scroll;
        QString name,keywords;
        QStringList keys;
        QList<Hit> hits;
    };
    auto &pages=d.keep<QList<Page>>();
    auto &resets=d.keep<QMap<QString,QToolButton*>>();
    auto current=[path,device,&draft](const QString &key)->QJsonValue {
        if(key=="blenderPath")return path->text().trimmed();
        if(key=="GraphicsDevice")return device->currentData().toString();
        return draft.value(key);
    };
    auto original=[&savedPath,&savedDevice,&baseline](const QString &key)->QJsonValue {
        if(key=="blenderPath")return savedPath;
        if(key=="GraphicsDevice")return savedDevice;
        return baseline.value(key);
    };
    auto message=[status,body](QString text) {
        status->setText(text);
        status->setVisible(!text.isEmpty() || body->direction()==QBoxLayout::LeftToRight);
    };
    auto changed=[=,&pages,&resets] {
        bool dirty=false;
        for(int i=0;i<pages.size();++i) {
            bool modified=false;
            for(const auto &key:pages[i].keys) {
                modified|=current(key)!=original(key);
                resets[key]->setEnabled(current(key)!=(defaults.contains(key)?defaults.value(key):QJsonValue(QString())));
            }
            dirty|=modified;
            nav->item(i)->setText(pages[i].name+(modified?"  •":""));
        }
        apply->setEnabled(dirty);
        message(dirty?"Unsaved changes":QString());
    };
    auto page=[&](Mark icon,QString name,QString hint,QString keywords) {
        auto *item=new QListWidgetItem(studio_icons::glyph(icon),name,nav);
        item->setToolTip(name);
        auto *scroll=new QScrollArea;
        scroll->setFrameShape(QFrame::NoFrame);scroll->setWidgetResizable(true);
        scroll->setFocusPolicy(Qt::NoFocus);
        auto *content=new QWidget;content->setObjectName("SettingsPage");
        auto *layout=new QVBoxLayout(content);
        layout->setContentsMargins(21,19,21,18);layout->setSpacing(8);
        layout->setAlignment(Qt::AlignTop);
        auto *header=new QHBoxLayout;
        header->addWidget(heading(name,6),1);
        layout->addLayout(header);
        layout->addWidget(description(hint));
        layout->addSpacing(5);
        scroll->setWidget(content);stack->addWidget(scroll);
        pages.append(Page{layout,scroll,name,name+" "+hint+" "+keywords,{},{}});
        return pages.size()-1;
    };
    auto restore=[=,&d](const QString &key) {
        if(key=="theme")d.findChild<QListWidget*>("Themes")->setCurrentRow(0);
        else if(key=="GraphicsDevice")device->setCurrentIndex(0);
        else if(key=="blenderPath")path->clear();
        else if(auto *box=d.findChild<QComboBox*>(key))box->setCurrentIndex(box->findData(defaults[key].toString()));
        else if(auto *spin=d.findChild<QSpinBox*>(key))spin->setValue(defaults[key].toInt());
        else if(auto *toggle=d.findChild<QCheckBox*>(key))toggle->setChecked(defaults[key].toBool());
    };
    auto resetButton=[&](QString key,QString label) {
        auto *button=new QToolButton;
        button->setObjectName("Reset_"+key);
        button->setIcon(studio_icons::commandIcon("Reset"));
        button->setAccessibleName("Reset "+label);
        button->setToolTip("Reset "+label+" to default");
        button->setFixedSize(26,26);
        QObject::connect(button,&QToolButton::clicked,&d,[restore,key]{restore(key);});
        pages.last().keys<<key;
        resets[key]=button;
        return button;
    };
    const int fieldWidth=qMax(146,d.fontMetrics().horizontalAdvance("Textured + Edges")+40);
    auto row=[&](QString label,QString help,QWidget *control,QString extra=QString()) {
        auto *frame=new SettingRow;
        frame->setObjectName("SettingRow");
        auto *line=frame->line;
        line->setContentsMargins(13,9,10,9);line->setSpacing(10);
        auto *text=new QVBoxLayout;
        text->setSpacing(3);
        auto *name=heading(label);
        name->setWordWrap(true);
        name->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
        text->addWidget(name);
        if(!help.isEmpty())text->addWidget(description(help));
        line->addLayout(text,1);
        if(control) {
            name->setBuddy(control);
            control->setAccessibleName(label);control->setAccessibleDescription(help);
            frame->controls=new QWidget;
            auto *tools=new QHBoxLayout(frame->controls);
            tools->setContentsMargins(0,0,0,0);tools->setSpacing(7);
            tools->addWidget(control);
            if(!qobject_cast<QPushButton*>(control)) {
                if(auto *toggle=qobject_cast<QCheckBox*>(control)) {
                    frame->toggle=toggle;
                    frame->setCursor(Qt::PointingHandCursor);
                    for(auto *child:frame->findChildren<QLabel*>())child->setAttribute(Qt::WA_TransparentForMouseEvents);
                } else control->setFixedWidth(fieldWidth);
                tools->addWidget(resetButton(control->objectName(),label));
            }
            line->addWidget(frame->controls,0,Qt::AlignVCenter);
        }
        pages.last().layout->addWidget(frame);
        pages.last().hits.append({frame,control,label+" "+help+" "+extra+" "+(control?control->objectName():QString())});
        return frame;
    };
    auto field=[&](QString key,QString label,QString help=QString())->QWidget* {
        QWidget *control=nullptr;
        QString terms;
        if(choices.contains(key)) {
            auto *box=new QComboBox;
            for(auto entry:choices[key].toArray()) {
                auto id=entry.toString(),caption=id;
                if(key.endsWith("Chip"))caption=studio_chip::label(id);
                if(key=="midiVoice")caption=audio_preferences::voiceNames.at(audio_preferences::voices.indexOf(id));
                terms+=" "+caption+" "+id;
                box->addItem(caption,id);
            }
            box->setCurrentIndex(box->findData(baseline[key].toString()));

            QObject::connect(box,&QComboBox::currentIndexChanged,&d,[changed,key,box,&draft]{
                draft[key]=box->currentData().toString();changed();
            });
            control=box;
        } else if(state["ranges"].toObject().contains(key)) {
            auto *spin=new QSpinBox;
            auto limits=state["ranges"].toObject()[key].toArray();
            spin->setRange(limits.first().toInt(),limits.last().toInt());
            spin->setValue(baseline[key].toInt());
            QObject::connect(spin,&QSpinBox::valueChanged,&d,[changed,key,&draft](int value){draft[key]=value;changed();});
            control=spin;
        } else {
            auto *toggle=new Switch;
            toggle->setFixedSize(toggle->sizeHint());
            toggle->setChecked(baseline[key].toBool());
            QObject::connect(toggle,&QCheckBox::toggled,&d,[changed,key,&draft](bool on){draft[key]=on;changed();});
            control=toggle;
        }
        control->setObjectName(key);
        if(key=="liveNodes")terms+=" auto apply realtime";
        if(key=="snapLayers")terms+=" align snapping HUD UI designer";
        if(key=="midiVelocity")terms+=" strength volume";
        if(key=="midiGrid")terms+=" timing quantize";
        if(key=="midiVoice")terms+=" tracker conversion";
        if(key=="monitorKeys")terms+=" keyboard monitoring";
        if(key=="ribbonMode")terms+=" toolbar";
        if(key=="fxChip")terms+=" effects sfx";
        if(key=="renderer")terms+=" gpu opengl";
        row(label,help,control,terms);
        return control;
    };

    page(Mark::Eye,"Appearance","Preview a theme across the whole editor. Your game keeps its own colors.",editorThemes().join(' '));
    auto *themes=new QListWidget;
    themes->setObjectName("Themes");themes->setAccessibleName("Editor theme");
    themes->setItemDelegate(new ThemeRow(themes));
    themes->setMouseTracking(true);
    themes->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    themes->addItems(editorThemes());
    themes->setFixedHeight(themes->count()*themes->sizeHintForRow(0)+4);
    themes->setCurrentRow(editorThemes().indexOf(editorTheme()));
    auto *themeLine=pages.last().layout->itemAt(0)->layout();
    themeLine->addWidget(resetButton("theme","theme"));
    pages.last().layout->addWidget(themes);
    pages.last().hits.append({themes,themes,"theme colors palette "+editorThemes().join(' ')});
    pages.last().layout->addStretch();
    auto revealTheme=[themes,scroll=pages.first().scroll] {
        if(!themes->isVisible())return;
        const auto rect=themes->visualItemRect(themes->currentItem());
        const auto pos=themes->viewport()->mapTo(scroll->widget(),rect.center());
        scroll->ensureVisible(pos.x(),pos.y(),0,rect.height()/2+5);
    };
    QObject::connect(themes,&QListWidget::currentTextChanged,&d,[&draft,&d,changed,revealTheme](QString name){
        if(name.isEmpty())return;
        draft["theme"]=name;editor_themes::preview(name);changed();
        QTimer::singleShot(0,&d,revealTheme);
    });

    page(Mark::Ribbon,"Workspace","Set up startup, ribbon size and playtesting.","welcome launch toolbar compact expanded collapsed");
    field("welcome","Show Welcome on startup","Recovery prompts still appear if a session was interrupted.");
    field("ribbonMode","Ribbon size","Preserves your pinned commands and group order.");
    field("expandPlay","Expand the 3D view during Play","Use the full scene area in Split or Quad View.");
    auto command=[&](QString name,QString text,QString hint,auto fn) {
        auto *b=new QPushButton(text);
        b->setObjectName(name);b->setAutoDefault(false);b->setToolTip(hint);
        QObject::connect(b,&QPushButton::clicked,&d,fn);
        return b;
    };
    auto *groups=command("RibbonGroups","Customize ribbon…","Reorder or hide groups.",[ribbon=ribbon]{ribbon->customize();});
    auto *shortcutPage=new QWidget;
    (new QVBoxLayout(shortcutPage))->setContentsMargins(0,0,0,0);
    auto *keys=command("EditKeys","Keyboard shortcuts…","Assign shortcuts and pin commands.",[shortcutPage,editShortcuts=editShortcuts]{editShortcuts(shortcutPage);});
    auto *pies=command("PieEditor","Pie Menu Editor…","Change right-click menu slices.",[parent]{editPieMenus(parent);});
    auto *workspace=pages.last().layout;
    workspace->addSpacing(6);
    workspace->addWidget(heading("Customize the workspace",1));
    workspace->addWidget(description("These editors save their own changes independently of this window."));
    auto *tools=new QGridLayout;
    for(auto *b:{groups,keys,pies}) {
        tools->addWidget(b,0,tools->count());
        pages.last().hits.append({b,b,b->text()+" "+b->toolTip()});
    }
    workspace->addLayout(tools);
    workspace->addWidget(shortcutPage);
    workspace->addStretch();

    page(Mark::Map,"Display","Choose how the editor draws your scene.","gpu opengl graphics card grid");
    auto *backend=static_cast<QComboBox*>(field("renderer","3D renderer"));
    device->setObjectName("GraphicsDevice");
    device->addItem("Automatic",QString());
    const auto cards=DeviceContext::available();
    for(const auto &card:cards) {
        QString label=card.name;
        if(std::count_if(cards.begin(),cards.end(),[&](const auto &other){return other.name==card.name;})>1)
            label+=" · "+card.id.right(8);
        device->addItem(label,card.id);
    }
    if(!savedDevice.isEmpty() && device->findData(savedDevice)<0)device->addItem("Unavailable GPU · "+savedDevice.right(8),savedDevice);
    device->setCurrentIndex(qMax(0,device->findData(savedDevice)));
    auto cardTip=[device]{device->setToolTip(device->currentText());};
    cardTip();QObject::connect(device,&QComboBox::currentIndexChanged,&d,cardTip);
    row("Graphics card",{},device,"gpu "+device->currentText());
    auto *gpu=description(GpuRaster::instance().status());
    pages.last().layout->addWidget(gpu);
    auto enableDevice=[=]{device->setEnabled(backend->currentIndex()==1 && device->count()>1);};
    QObject::connect(backend,&QComboBox::currentIndexChanged,&d,enableDevice);enableDevice();
    QObject::connect(device,&QComboBox::currentIndexChanged,&d,changed);
    field("shading","3D shading");
    field("grid3D","Show 3D grid");
    field("layout","2D layout");
    field("grid2D","Show 2D grid");

    page(Mark::Arrange,"Nodes and checks","Choose when to apply edits and check project references.","rules game logic designer hud snapping");
    field("liveNodes","Live node updates","Apply valid scene rules immediately. Save the project separately.");
    field("snapLayers","Snap layers to 8 px","Align HUD and panel layers as you drag in UI Designer.");
    field("autoCheck","Automatically check project","Refresh Problems after edits.");
    field("previewLinkedChanges","Preview linked changes","Review affected references before applying linked edits.");
    field("relinkItems","Update item references on rename","Keep item names in related rules in sync.");

    page(Mark::Audio,"Audio Studio","Choose desktop voices for previews and WAV export. Game clips keep their original tones.","chip chiptune music effects sound fx synth");
    field("musicChip","Music chip","Default voice for the Music tab.");
    field("fxChip","Sound FX chip","Default voice for the Sound FX tab.");
    field("previewEdits","Preview edits","Hear pitches as you draw or change notes. The piano keys and Play still work when this is off.");
    row("Working on a clip","Changing a chip here updates that tab immediately on Apply. Use Chip in Audio Studio for a temporary override.",nullptr);

    page(Mark::Midi,"MIDI and Tracker","Defaults for the next MIDI window. Existing clips and source files stay unchanged.","keyboard input recording xm it mod s3m mptm tracker import conversion");
    field("midiGrid","Grid and note length","Follow the song’s beat division. Timecode files use 100 ticks.");
    field("midiVelocity","Note velocity","For grid notes and on-screen keys. Hardware keeps its velocity.");
    field("monitorKeys","Monitor keys","Hear incoming notes. Recording also works when muted.");
    field("midiVoice","Convert chords","Reduce MIDI and tracker chords to one game voice.");
    row(caps["tracker"].toBool()?"Tracker import available":"Tracker import unavailable",
        caps["tracker"].toBool()?"Open XM, MOD, IT and S3M files with Tracker… in Audio Studio.":"This build needs libopenmpt to read tracker modules.",nullptr);
    auto *ports=description("");
    ports->setObjectName("MidiDiagnostics");ports->hide();
    auto *refresh=command("RefreshMidiPorts","Refresh ports","List MIDI inputs and outputs without connecting.",[ports,scroll=pages.last().scroll] {
        auto info=studio_midi::ports();
        auto names=[&](QString key){
            auto list=info[key].toArray().toVariantList();
            QStringList result;
            for(const auto &port:list)result<<port.toString();
            return result.isEmpty()?QString("None"):result.join("\n");
        };
        ports->setText(info["backend"].toString()+"\nInputs · "+names("inputs")+"\nOutputs · "+names("outputs"));
        ports->show();
        QTimer::singleShot(0,ports,[scroll,ports]{scroll->ensureWidgetVisible(ports,0,8);});
    });
    row("Keyboard and ports","List devices without connecting. Select ports in MIDI…",refresh,"diagnostics inputs outputs midi learn");
    pages.last().layout->addWidget(ports);

    const int integrations=page(Mark::Link,"Integrations","Manage external tools and check this session’s agent access.","blender executable bridge mcp server agent permissions");
    auto *external=pages.last().layout;
    auto *blenderLabel=heading("Blender executable");
    blenderLabel->setBuddy(path);
    external->addWidget(blenderLabel);
    path->setObjectName("blenderPath");path->setClearButtonEnabled(true);
    path->setAccessibleName("Blender executable");path->setPlaceholderText("Automatic");
    auto *files=new QHBoxLayout;
    files->addWidget(path,1);
    auto *browse=new QPushButton("Browse…");browse->setAutoDefault(false);
    files->addWidget(browse);
    files->addWidget(resetButton("blenderPath","Blender executable"));
    pages.last().hits.append({path,path,"blender executable bridge path browse"});
    external->addLayout(files);
    auto *detected=description("");
    auto detect=[path,detected,changed]{
        auto file=Blender::executable(path->text());
        detected->setText(file.isEmpty()?"Blender executable not found.":QDir::toNativeSeparators(file));
        changed();
    };
    QObject::connect(path,&QLineEdit::textChanged,&d,detect);
    QObject::connect(browse,&QPushButton::clicked,&d,[&d,path]{
        auto file=QFileDialog::getOpenFileName(&d,"Choose Blender",path->text());
        if(!file.isEmpty())path->setText(QDir::toNativeSeparators(file));
    });
    external->addWidget(detected);
    external->addWidget(description("Choose Blender 5.0 or newer. Leave the field empty for automatic detection."));
    external->addSpacing(12);
    const auto mode=caps["mcpMode"].toString();
    row("MCP access",mode=="off"?"Off · This editor was started without an MCP workspace.":
        mode=="--mcp-ui"?"Interactive · Agents can open editor dialogs.":
        mode=="--mcp-device"?"Device mode · Device tools are available with explicit confirmation.":
        "Workspace · Structured tools only.",nullptr);
    external->addWidget(description("MCP access is set at launch. Start a separate session with --mcp and a workspace directory to use structured tools."));

    auto *empty=description("No settings match. Try a shorter search.");
    empty->setAlignment(Qt::AlignCenter);
    stack->addWidget(empty);
    int sidebar=0;
    for(const auto &p:pages)sidebar=qMax(sidebar,nav->fontMetrics().horizontalAdvance(p.name+"  •")+96);
    auto &compact=d.keep<bool>(false);
    auto &columns=d.keep<int>(3);
    side->setFixedWidth(sidebar);
    d.fit=[=,&d,&outer,&compact,&columns] {
        bool narrow=d.width()<sidebar+360;
        if(compact!=narrow) {
            compact=narrow;
            title->setVisible(!narrow);
            if(narrow) {
                bar->removeWidget(status);
                outer.insertWidget(1,status);
                status->setContentsMargins(12,0,12,0);
                status->setVisible(!status->text().isEmpty());
            } else {
                outer.removeWidget(status);
                bar->insertWidget(1,status,1);
                status->setContentsMargins(0,0,0,0);
                status->show();
            }
            body->setDirection(narrow?QBoxLayout::TopToBottom:QBoxLayout::LeftToRight);
            side->setMinimumSize(0,0);side->setMaximumSize(QWIDGETSIZE_MAX,QWIDGETSIZE_MAX);
            rail->setContentsMargins(12,narrow?7:21,12,narrow?3:16);
            rail->setSpacing(narrow?4:14);
            nav->setFlow(narrow?QListView::LeftToRight:QListView::TopToBottom);
            nav->setHorizontalScrollBarPolicy(narrow?Qt::ScrollBarAsNeeded:Qt::ScrollBarAlwaysOff);
            nav->setVerticalScrollBarPolicy(narrow?Qt::ScrollBarAlwaysOff:Qt::ScrollBarAsNeeded);
            if(narrow)side->setFixedHeight(search->sizeHint().height()+nav->sizeHintForRow(0)+35);
            else side->setFixedWidth(sidebar);
            nav->scrollToItem(nav->currentItem());
        }
        int width=d.width()-(narrow?0:sidebar)-58;
        int n=width>groups->sizeHint().width()+keys->sizeHint().width()+pies->sizeHint().width()+16?3:1;
        if(n!=columns) {
            columns=n;
            int k=0;
            for(auto *b:{groups,keys,pies}) {tools->removeWidget(b);tools->addWidget(b,k/n,k%n);++k;}
        }
        if(themes->hasFocus())QTimer::singleShot(0,&d,revealTheme);
    };
    QWidget *last=nav;
    auto tab=[&](QWidget *next){QWidget::setTabOrder(last,next);last=next;};
    QWidget::setTabOrder(search,nav);
    for(const auto &p:pages)for(const auto &hit:p.hits) if(hit.control) {
        tab(hit.control);
        if(hit.control==path)tab(browse);
        if(auto *b=resets.value(hit.control==themes?"theme":hit.control->objectName()))tab(b);
    }
    tab(reset);tab(ok);tab(buttons->button(QDialogButtonBox::Cancel));tab(apply);

    // Score individual rows first. A category name may qualify a row
    // ("midi grid"), but unrelated words in different rows cannot match.
    auto &terms=d.keep<QStringList>();
    auto &highlight=d.keep<QWidget*>(nullptr);
    auto &target=d.keep<QWidget*>(nullptr);
    auto score=[&terms](QString text,QString category) {
        int result=0;
        for(const auto &word:terms) {
            if(text.contains(word,Qt::CaseInsensitive))++result;
            else if(!category.contains(word,Qt::CaseInsensitive))return -1;
        }
        return result;
    };
    auto match=[&pages,score](int i) {
        const auto &p=pages.at(i);
        Hit best{};
        int high=0;
        for(const auto &hit:p.hits) {
            int rank=score(hit.keywords,p.name);
            if(rank>high){best=hit;high=rank;}
        }
        return best;
    };
    auto showMatch=[=,&d,&highlight,&target,&terms,&pages] {
        const int i=nav->currentRow();
        auto hit=i<0?Hit{}:match(i);
        auto mark=[](QWidget *w,bool on) {
            if(!w)return;
            w->setProperty("settingsMatch",on);
            w->style()->unpolish(w);w->style()->polish(w);w->update();
        };
        if(highlight!=hit.row){mark(highlight,false);highlight=hit.row;mark(highlight,true);}
        target=hit.control;
        if(i<0)return;
        auto *scroll=pages[i].scroll;
        if(i==0){QTimer::singleShot(0,&d,revealTheme);return;}
        if(!terms.isEmpty() && !highlight)scroll->verticalScrollBar()->setValue(0);
        if(highlight)QTimer::singleShot(0,&d,[&highlight,scroll,row=highlight]{
            if(row==highlight && row->isVisible())scroll->ensureWidgetVisible(row,0,10);
        });
    };
    QObject::connect(nav,&QListWidget::currentRowChanged,&d,[=,&pages](int i){
        stack->setCurrentIndex(i<0?pages.size():i);resetPage->setEnabled(i>=0);
        showMatch();
    });
    nav->setCurrentRow(0);
    QObject::connect(search,&QLineEdit::textChanged,&d,[=,&terms,&pages](const QString &text){
        terms=text.simplified().split(' ',Qt::SkipEmptyParts);
        int first=-1;
        for(int i=0;i<pages.size();++i) {
            const bool found=score(pages[i].keywords,{})>=0 || match(i).row;
            nav->item(i)->setHidden(!found);
            if(found && first<0)first=i;
        }
        if(nav->currentRow()<0 || nav->currentItem()->isHidden())nav->setCurrentRow(first);
        showMatch();
    });
    auto *find=new QShortcut(QKeySequence::Find,&d);
    find->setContext(Qt::WidgetWithChildrenShortcut);
    QObject::connect(find,&QShortcut::activated,search,[search]{search->setFocus();search->selectAll();});
    for(auto key:{Qt::Key_Return,Qt::Key_Enter}) {
        auto *enter=new QShortcut(QKeySequence(key),search);
        enter->setContext(Qt::WidgetShortcut);
        QObject::connect(enter,&QShortcut::activated,&d,[&target,nav]{
            if(target && target->isEnabled())target->setFocus(Qt::TabFocusReason);
            else if(nav->currentRow()>=0)nav->setFocus();
        });
    }
    auto resetValues=[&pages,nav,restore](bool all) {
        int i=nav->currentRow();
        if(!all && i<0)return;
        for(int index=0;index<pages.size();++index)
            if(all || index==i)for(const auto &key:pages.at(index).keys)restore(key);
    };
    QObject::connect(resetPage,&QAction::triggered,&d,[resetValues]{resetValues(false);});
    QObject::connect(resetAll,&QAction::triggered,&d,[resetValues]{resetValues(true);});
    auto save=[=,settings=*this,&savedPath,&savedDevice,&draft,&baseline]{
        const auto live=settings.inspect()["settings"].toObject();
        for(const auto &key:changes().keys()) {
            if(live[key]!=baseline[key] && live[key]!=draft[key]) {
                message("Settings changed elsewhere. Cancel and reopen before applying.");
                return false;
            }
        }
        auto file=path->text().trimmed();
        if(file!=savedPath && !file.isEmpty() && Blender::executable(file).isEmpty()) {
            search->clear();nav->setCurrentRow(integrations);path->setFocus();
            message("Choose an executable or clear the path.");
            return false;
        }
        QVariantMap local;
        if(savedPath!=file)local[Blender::setting]=file;
        if(savedDevice!=device->currentData().toString())local["display/device"]=device->currentData();
        const auto result=settings.update(changes(),false,true,local);
        if(result.contains("error")) {message(result["error"].toString());return false;}
        savedPath=file;
        if(savedDevice!=device->currentData().toString()) {
            savedDevice=device->currentData().toString();
            GpuRaster::setDeviceId(savedDevice);
            if(GpuRaster::enabled())settings.menus["renderer"]->actions().at(backend->currentIndex())->trigger();
        }
        gpu->setText(GpuRaster::instance().status());
        baseline=draft=result["settings"].toObject();
        changed();message("Settings saved");
        return true;
    };
    QObject::connect(apply,&QPushButton::clicked,&d,save);
    QObject::connect(buttons,&QDialogButtonBox::accepted,&d,[&d,save]{if(save())d.accept();});
    QObject::connect(buttons,&QDialogButtonBox::rejected,&d,&QDialog::reject);
    detect();
    QObject::connect(&d,&QDialog::rejected,&d,[&draft,&baseline]{
        if(draft["theme"]!=baseline["theme"])editor_themes::preview(editorTheme());
    });
    d.present();
    themes->setFocus();
}
