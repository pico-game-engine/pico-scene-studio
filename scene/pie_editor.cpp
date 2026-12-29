#include "tool_form.hpp"
#include "canvas_feedback.hpp"
#include <optional>
#include "pie_layout.hpp"
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDrag>
#include <QDragEnterEvent>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QListWidget>
#include <QMimeData>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QSignalBlocker>
#include <QVBoxLayout>
#include <array>
#include <functional>

namespace {
constexpr char commandMime[] = "application/x-scene-studio-pie-command";
constexpr auto contexts = [] {
    std::array<PieContext,int(PieContext::Count)> all{};
    for (int i=0; i<int(all.size()); ++i) all[i]=PieContext(i);
    return all;
}();

class CommandList final : public canvas_feedback::Source<QListWidget> {
    QMimeData *mimeData(const QList<QListWidgetItem*> &items) const override {
        if(items.isEmpty())return nullptr;
        auto *data=new QMimeData;
        data->setData(commandMime,QByteArray::number(items.first()->data(Qt::UserRole).toInt()));
        return data;
    }
    Qt::DropActions supportedDropActions() const override {return Qt::CopyAction;}
};
class EditorWheel final : public QWidget {
  public:
    EditorWheel() {
        setFixedSize(300,300);
        setObjectName("PiePreview");
        setAccessibleName("Pie menu preview");
        setAccessibleDescription("Select a slice with the arrows. Hold Ctrl and press an arrow to swap slices.");
        setFocusPolicy(Qt::StrongFocus);
        setAcceptDrops(true);
    }
    PieContext context=PieContext::Object;
    QList<PieCommand> slices;
    int selected = 0, existing = -1;
    bool fromList=false;
    int commandSlice=-1;
    bool readCommand(const QMimeData *data,PieCommand &command) const {
        bool ok=false;
        command=PieCommand(data->data(commandMime).toInt(&ok));
        return ok && pieDefinition(context).available.contains(command);
    }
    std::optional<QPoint> cursor;
    void clearDrop(){cursor.reset();update();}
    std::function<void()> changed;
    std::function<void(PieCommand)> assign;
    void select(int slice) {
        selected = slice;
        changed();
        update();
    }
  protected:
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        paintPie(p,rect(),palette(),context,slices,selected,true,existing);
        if(!fromList && !cursor)return;
        const int over=cursor?pieSector(*cursor,rect(),slices.size()):-1;
        for(int i=0;i<slices.size();++i)if(i!=pressed)
            canvas_feedback::destination(p,pieLabelRect(rect(),i,slices.size()),over==i);
        if(cursor) {
            const bool valid=over>=0 && over!=pressed;
            const QString label=pressed>=0?"Swap slices":commandSlice<0?"Assign command":
                commandSlice==over?"Already assigned":"Swap slices";
            canvas_feedback::hint(p,rect(),*cursor,valid?label:"Choose another slice",valid);
        }
    }
    void mousePressEvent(QMouseEvent *e) override {
        if (e->button() != Qt::LeftButton) return;
        pressed = pieSector(e->position(), rect(), slices.size());
        if (pressed >= 0) select(pressed);
    }
    void mouseMoveEvent(QMouseEvent *e) override {
        if(pressed>=0){cursor=e->pos();update();}
    }
    void mouseReleaseEvent(QMouseEvent *e) override {
        clearDrop();
        const int to = pieSector(e->position(), rect(), slices.size());
        if (e->button() == Qt::LeftButton && pressed >= 0 && to >= 0 && pressed != to) {
            slices.swapItemsAt(pressed,to);
            select(to);
        }
        pressed = -1;
    }
    void keyPressEvent(QKeyEvent *e) override {
        const int key = e->key();
        if (key != Qt::Key_Left && key != Qt::Key_Up && key != Qt::Key_Right && key != Qt::Key_Down) {
            QWidget::keyPressEvent(e);
            return;
        }
        const int step = key == Qt::Key_Left || key == Qt::Key_Up ? -1 : 1;
        const int to = (selected + step + slices.size()) % slices.size();
        if (e->modifiers() & Qt::ControlModifier) slices.swapItemsAt(selected,to);
        select(to);
    }
    void dragEnterEvent(QDragEnterEvent *e) override {
        PieCommand command;
        if(!readCommand(e->mimeData(),command))return;
        commandSlice=slices.indexOf(command);
        cursor=e->position().toPoint();update();e->acceptProposedAction();
    }
    void dragMoveEvent(QDragMoveEvent *e) override {
        const int to = pieSector(e->position(),rect(),slices.size());
        cursor=e->position().toPoint();update();
        if (to < 0) { e->ignore(); return; }
        e->acceptProposedAction();
    }
    void dragLeaveEvent(QDragLeaveEvent *) override {clearDrop();}
    void dropEvent(QDropEvent *e) override {
        clearDrop();
        const int to = pieSector(e->position(),rect(),slices.size());
        PieCommand command;
        if(to<0 || !readCommand(e->mimeData(),command)){e->ignore();return;}
        selected=to;assign(command);e->acceptProposedAction();
    }
  private:
    int pressed = -1;
};
}

void editPieMenus(QWidget *parent) {
    if(ToolForm::resume(parent,"PieEditor"))return;
    auto &dialog=*new ToolForm(parent);
    dialog.setObjectName("PieEditor");
    dialog.setProperty("workspaceTool",true);
    dialog.setWindowTitle("Pie Menu Editor");
    auto *outer = new QVBoxLayout(&dialog);
    auto *contextRow = new QHBoxLayout;
    auto *context = new QComboBox;
    context->setAccessibleName("Menu context");
    auto *contextLabel = new QLabel("&Menu");
    contextLabel->setBuddy(context);
    contextRow->addWidget(contextLabel);
    contextRow->addWidget(context,1);
    auto *defaults = new QPushButton("Restore Defaults");
    defaults->setToolTip("Restore the original slices for this menu");
    contextRow->addWidget(defaults);
    outer->addLayout(contextRow);
    auto *hint = new QLabel("Drag a command onto a slice. Drag one slice onto another to swap them.");
    hint->setWordWrap(true);
    outer->addWidget(hint);
    auto *body = new QHBoxLayout;
    auto *wheel = new EditorWheel;
    body->addWidget(wheel);
    auto *commands = new CommandList;
    commands->setAccessibleName("Available commands");
    commands->previewDrag=[wheel](bool on){wheel->fromList=on;wheel->clearDrop();};
    commands->setDragEnabled(true);
    auto *catalog = new QVBoxLayout;
    auto *label = new QLabel("&Commands");
    label->setBuddy(commands);
    catalog->addWidget(label);
    catalog->addWidget(commands);
    auto *assign = new QPushButton("Assign to Slice");
    catalog->addWidget(assign);
    body->addLayout(catalog,1);
    outer->addLayout(body);
    auto *row = new QHBoxLayout;
    auto *add = new QPushButton("Add Slice");
    auto *remove = new QPushButton("Remove Slice");
    row->addWidget(add);
    row->addWidget(remove);
    row->addStretch();
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    row->addWidget(buttons);
    outer->addLayout(row);
    auto &draft=dialog.keep<std::array<QList<PieCommand>,contexts.size()>>();
    for (auto ctx : contexts) {
        context->addItem(pieDefinition(ctx).name);
        draft[int(ctx)] = loadPie(ctx);
    }
    const auto original = draft;
    auto current = [=] { return contexts.at(context->currentIndex()); };
    auto candidate = [=] { return PieCommand(commands->currentItem()->data(Qt::UserRole).toInt()); };
    auto updateCandidate = [=] {
        const bool hasCommand = commands->currentItem() != nullptr;
        wheel->existing = hasCommand ? wheel->slices.indexOf(candidate()) : -1;
        const bool swap = wheel->existing >= 0 && wheel->existing != wheel->selected;
        assign->setText(swap ? "Swap Slices" : "Assign to Slice");
        assign->setEnabled(hasCommand && wheel->existing != wheel->selected);
        add->setEnabled(hasCommand && wheel->existing < 0 && wheel->slices.size() < 8);
        wheel->update();
    };
    wheel->changed = [=,&draft] {
        draft[int(current())] = wheel->slices;
        for (int i=0; i<commands->count(); ++i)
            if (PieCommand(commands->item(i)->data(Qt::UserRole).toInt()) == wheel->slices[wheel->selected])
                commands->setCurrentRow(i);
        updateCandidate();
        remove->setEnabled(wheel->slices.size() > 2);
        defaults->setEnabled(wheel->slices != pieDefinition(current()).defaults);
    };
    wheel->assign = [=](PieCommand cmd) {
        if (!pieDefinition(current()).available.contains(cmd)) return;
        const int other = wheel->slices.indexOf(cmd);
        if (other >= 0) wheel->slices.swapItemsAt(other,wheel->selected);
        else wheel->slices[wheel->selected] = cmd;
        wheel->select(wheel->selected);
    };
    auto loadContext = [=,&draft] {
        const QSignalBlocker guard(commands);
        commands->clear();
        wheel->context=current();
        for (auto cmd : pieDefinition(current()).available) {
            auto *item = new QListWidgetItem(pieLabel(current(),cmd),commands);
            item->setToolTip(pieHint(current(),cmd));
            item->setData(Qt::UserRole,int(cmd));
        }
        wheel->slices = draft[int(current())];
        wheel->select(0);
    };
    QObject::connect(context,&QComboBox::currentIndexChanged,&dialog,loadContext);
    QObject::connect(commands,&QListWidget::currentRowChanged,&dialog,updateCandidate);
    QObject::connect(assign,&QPushButton::clicked,&dialog,[=] { wheel->assign(candidate()); });
    QObject::connect(commands,&QListWidget::itemActivated,&dialog,[=] { wheel->assign(candidate()); });
    QObject::connect(add,&QPushButton::clicked,&dialog,[=] {
        const int to = wheel->selected + 1;
        wheel->slices.insert(to,candidate());
        wheel->select(to);
    });
    QObject::connect(remove,&QPushButton::clicked,&dialog,[=] {
        wheel->slices.removeAt(wheel->selected);
        wheel->select(qMin(wheel->selected, int(wheel->slices.size())-1));
    });
    QObject::connect(defaults,&QPushButton::clicked,&dialog,[=] {
        wheel->slices = pieDefinition(current()).defaults;
        wheel->select(0);
    });
    QObject::connect(buttons,&QDialogButtonBox::accepted,&dialog,&QDialog::accept);
    QObject::connect(buttons,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);
    loadContext();
    dialog.resize(560,420);
    QObject::connect(&dialog,&QDialog::accepted,&dialog,[original,&draft]{
        for (auto ctx : contexts)
            if (draft[int(ctx)] != original[int(ctx)]) savePie(ctx,draft[int(ctx)]);
    });
    dialog.present();
    context->setFocus();
}
