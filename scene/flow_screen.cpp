#include "tool_form.hpp"
#include "game_flow.hpp"
#include "flow_story.hpp"
#include <QScrollArea>
#include "asset_document.hpp"
#include <QCheckBox>
#include <QColorDialog>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSlider>
#include <QSpinBox>
#include <QVBoxLayout>
#include <algorithm>
#include <functional>

namespace flow {
namespace {
// The editable source stays square even when the device is rectangular. Keep overlay text
// separate from the artwork, so editing a title never overwrites the image.
class ScreenCanvas final : public QWidget {
    GameDisplay display;
    QPoint last;
    QImage original;
    bool dragging=false;
    QRect frame() const {
        auto target=display.fit(rect());
        int side=qMin(target.width(),target.height());
        return {target.left()+(target.width()-side)/2,target.top()+(target.height()-side)/2,side,side};
    }
    QPoint pixel(QPointF p) const {
        return ((p-frame().topLeft())*(320./frame().width())).toPoint();
    }
    void stroke(QPoint point) {
        if (move) {
            QPainter p(&image);
            p.fillRect(image.rect(),Qt::black);
            p.drawImage(point-last,original);
        } else {
            paintStroke(image,last,point,ink,brush);
            last=point;
        }
        update();
    }
    void mousePressEvent(QMouseEvent *e) override {
        if (storyPreview || !editable || !frame().contains(e->pos())) return;
        last=pixel(e->position());
        if (e->button()==Qt::RightButton) {
            if (image.valid(last)) colorChanged(image.pixelColor(last));
            return;
        }
        if (e->button()!=Qt::LeftButton || (move && image.isNull())) return;
        remember();
        if (image.isNull()) {image=QImage(320,320,QImage::Format_RGB32);image.fill(Qt::black);}
        if (move) original=image;
        dragging=true;
        stroke(last);
    }
    void mouseMoveEvent(QMouseEvent *e) override {
        if (dragging) stroke(pixel(e->position()));
    }
    void mouseReleaseEvent(QMouseEvent *e) override {
        if (dragging) stroke(pixel(e->position()));
        dragging=false;original={};
    }
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.fillRect(rect(),QColor("#0d151a"));
        auto preview=node;
        if(!storyPreview && preview.contains("story")) {
            preview.remove("story");
            preview.remove("title");
        }
        paintScreen(p,rect(),display,preview,image,choice,progress);
    }

  public:
    QJsonObject node;
    QImage image;
    QList<QImage> past,future;
    QColor ink=Qt::white;
    int brush=6,choice=0;
    double progress=.5;
    bool editable=false,move=false,storyPreview=false;
    std::function<void()> changed;
    std::function<void(QColor)> colorChanged;
    explicit ScreenCanvas(const QJsonObject &screen,GameDisplay board) : display(board),node(screen),image(picture(screen)) {
        setMinimumSize(230,220);
        setObjectName("ScreenArtwork");
    }
    void remember() {
        past.append(image);
        if (past.size()>32) past.removeFirst();
        future.clear();
        changed();
    }
    void history(QList<QImage> &from,QList<QImage> &to) {
        if (from.isEmpty()) return;
        to.append(image);image=from.takeLast();
        changed();update();
    }
};
}

void editScreen(QWidget *parent,const QJsonObject &screen,GameDisplay display,std::function<void(QJsonObject)> apply) {
    const auto kind=screen["kind"].toString();
    auto &d=*new ToolForm(parent);
    d.setObjectName("FlowScreenEditor");
    d.setWindowTitle(kind=="splash" ? "Logo Editor" : name(kind)+" Editor");
    auto *outer=new QVBoxLayout(&d);
    auto *row=new QHBoxLayout;
    outer->addLayout(row,1);
    auto *view=new ScreenCanvas(screen,display);
    row->addWidget(view,1);
    auto *tools=new QWidget;
    auto *scroll=new QScrollArea;
    scroll->setWidgetResizable(true);
    scroll->setMinimumWidth(294);
    scroll->setWidget(tools);
    row->addWidget(scroll);
    auto *panel=new QVBoxLayout(tools);
    panel->setContentsMargins(4,0,2,0);
    auto *heading=new QLabel(d.windowTitle());
    heading->setObjectName("PanelHeading");
    panel->addWidget(heading);
    auto *buttons=new QDialogButtonBox(QDialogButtonBox::Apply|QDialogButtonBox::Cancel);
    auto *commit=buttons->button(QDialogButtonBox::Apply);
    auto *form=new QFormLayout;
    form->setRowWrapPolicy(QFormLayout::WrapLongRows);
    panel->addLayout(form);
    if (kind=="credits") {
        auto *lines=new QPlainTextEdit(screen["title"].toString());
        form->addRow("Credits",lines);
        QObject::connect(lines,&QPlainTextEdit::textChanged,view,[=]{
            view->node["title"]=lines->toPlainText();view->update();
        });
    } else {
        auto *title=new QLineEdit(screen["title"].toString());
        title->setMaxLength(32);title->setClearButtonEnabled(true);
        form->addRow("Title",title);
        QObject::connect(title,&QLineEdit::textChanged,view,[=](QString text){
            view->node["title"]=text;view->update();
        });
    }
    if(kind=="splash") {
        auto *preview=new QCheckBox("Preview story");
        auto *slider=new QSlider(Qt::Horizontal);
        slider->setObjectName("StoryPreview");
        slider->setMinimumWidth(140);
        slider->setRange(0,100);
        slider->setAccessibleName("Story preview");
        slider->setEnabled(false);
        auto *pages=storyField(screen,[=](QJsonValue text){
            view->node["story"]=text;
            preview->setEnabled(!text.isUndefined());
            if(text.isUndefined())preview->setChecked(false);
            view->update();
        });
        preview->setEnabled(screen.contains("story"));
        auto *label=new QLabel("Story pages");
        label->setBuddy(pages);
        form->addRow(label);
        form->addRow(pages);
        form->addRow(preview);
        form->addRow(slider);
        QObject::connect(preview,&QCheckBox::toggled,view,[=](bool enabled){
            view->storyPreview=enabled;
            view->setCursor(enabled?Qt::ArrowCursor:Qt::CrossCursor);
            slider->setEnabled(enabled);
            view->update();
        });
        auto scrub=[=]{
            const int value=slider->value();
            const auto count=view->node["story"].toString().count("\n\n")+1;
            view->choice=count*value/101;
            view->progress=(value*count%101)/100.;
            view->update();
        };
        QObject::connect(slider,&QSlider::valueChanged,view,scrub);
        auto *issueLabel=new QLabel;
        issueLabel->setWordWrap(true);
        form->addRow(issueLabel);
        auto validate=[=]{
            scrub();
            const auto issue=storyIssue(view->node);
            commit->setEnabled(issue.isEmpty());
            issueLabel->setText(issue);
            issueLabel->setVisible(!issue.isEmpty());
        };
        QObject::connect(pages,&QPlainTextEdit::textChanged,view,validate);
        validate();
    }
    if (screen.contains("ms")) {
        auto *time=new QSpinBox;time->setRange(100,60000);time->setSingleStep(100);time->setSuffix(" ms");
        time->setValue(screen["ms"].toInt());
        form->addRow("Duration",time);
        QObject::connect(time,&QSpinBox::valueChanged,view,[=](int value){view->node["ms"]=value;view->update();});
        auto *skip=new QCheckBox("Allow skip");skip->setChecked(screen["skip"].toBool(true));
        form->addRow(skip);
        QObject::connect(skip,&QCheckBox::toggled,view,[=](bool on){view->node["skip"]=on;view->update();});
    }
    if (kind=="credits" || kind=="fade") {
        auto *time=new QSlider(Qt::Horizontal);
        time->setRange(0,100);time->setValue(50);form->addRow("Preview",time);
        QObject::connect(time,&QSlider::valueChanged,view,[=](int n){view->progress=n/100.;view->update();});
    } else {
        view->editable=true;
        view->setCursor(Qt::CrossCursor);
        const auto choices=screen.value("choices").toArray();
        for (int i=0;i<choices.size();++i) {
            auto *line=new QLineEdit(choices[i].toString());
            line->setMaxLength(26);
            form->addRow(QString("Button %1").arg(i+1),line);
            QObject::connect(line,&QLineEdit::textChanged,view,[=](QString text){
                auto a=view->node.value("choices").toArray();
                a[i]=text;view->node["choices"]=a;view->choice=i;view->update();
            });
        }
        auto *label=new QLabel("Artwork · 320 × 320 · RGB332");
        label->setObjectName("PanelHeading");panel->addWidget(label);
        auto pair=[&] {auto *buttons=new QHBoxLayout;panel->addLayout(buttons);return buttons;};
        auto action=[&](QHBoxLayout *layout,QString text,auto fn) {
            auto *b=new QPushButton(text);
            b->setAutoDefault(false);
            layout->addWidget(b);
            QObject::connect(b,&QPushButton::clicked,view,fn);
            return b;
        };
        auto *files=pair();
        action(files,"Import…",[=,&d]{
            const auto path=QFileDialog::getOpenFileName(&d,"Import artwork",{},"Images (*.png *.jpg *.jpeg *.bmp)");
            if (path.isEmpty()) return;
            auto next=picture({{"art",encodePicture(QImage(path))}});
            if (next.isNull()) {QMessageBox::warning(&d,"Artwork","Cannot open this image.");return;}
            view->remember();view->image=next;view->update();
        });
        action(files,"Export PNG…",[=,&d]{
            if (view->image.isNull()) {QMessageBox::information(&d,"Artwork","Paint or import an image first.");return;}
            const auto file=QFileDialog::getSaveFileName(&d,"Export artwork","artwork.png","PNG (*.png)");
            if (!file.isEmpty() && !view->image.save(file,"PNG")) QMessageBox::warning(&d,"Artwork","Cannot write the PNG.");
        });
        auto *brush=pair();
        auto *mode=new QComboBox;
        mode->addItems({"Brush","Move"});
        brush->addWidget(mode);
        QObject::connect(mode,&QComboBox::currentIndexChanged,view,[=](int index){
            view->move=index==1;view->setCursor(index ? Qt::OpenHandCursor : Qt::CrossCursor);
        });
        auto *size=new QSpinBox;
        size->setRange(1,80);size->setSuffix(" px");size->setValue(view->brush);brush->addWidget(size);
        QObject::connect(size,&QSpinBox::valueChanged,view,[=](int n){view->brush=n;});
        auto *color=action(brush,"Color…",[=,&d]{view->colorChanged(QColorDialog::getColor(view->ink,&d));});
        view->colorChanged=[=](QColor c){
            if (!c.isValid()) return;
            view->ink=QColor::fromRgb(author::unpack332(author::pack332(c.rgb())));
            color->setStyleSheet("border-bottom: 5px solid "+view->ink.name());
        };
        view->colorChanged(Qt::white);
        auto *commands=pair();
        action(commands,"Fill",[=]{
            view->remember();view->image=QImage(320,320,QImage::Format_RGB32);
            view->image.fill(view->ink);view->update();
        });
        action(commands,"Clear",[=]{view->remember();view->image={};view->update();});
        auto *history=pair();
        auto *undo=action(history,"Undo",[=]{view->history(view->past,view->future);});
        auto *redo=action(history,"Redo",[=]{view->history(view->future,view->past);});
        view->changed=[=]{undo->setEnabled(!view->past.isEmpty());redo->setEnabled(!view->future.isEmpty());};
        view->changed();
        auto *hint=new QLabel("Drag to paint or move the artwork. Right-click a pixel to pick its color.");
        hint->setWordWrap(true);panel->addWidget(hint);
    }
    panel->addStretch();

    commit->setDefault(true);
    outer->addWidget(buttons);
    QObject::connect(buttons,&QDialogButtonBox::rejected,&d,&QDialog::reject);
    QObject::connect(commit,&QPushButton::clicked,&d,[view,&d]{
        const auto lines=view->node["title"].toString().split('\n');
        if (lines.size()>32 || std::any_of(lines.begin(),lines.end(),[](QString s){return s.size()>32;})) {
            QMessageBox::warning(&d,"Credits","Use up to 32 lines with up to 32 characters each.");return;
        }
        for (auto line:view->node.value("choices").toArray()) if (line.toString().trimmed().isEmpty()) {
            QMessageBox::warning(&d,"Menu","Give each button a name.");return;
        }
        d.accept();
    });
    d.resize(748,510);
    QObject::connect(&d,&QDialog::accepted,&d,[view,apply]{
        auto result=view->node;
        if (view->image.isNull()) result.remove("art");
        else result["art"]=encodePicture(view->image);
        apply(result);
    });
    d.present();
}
}
