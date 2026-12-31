#include "node_code_panel.hpp"
#include "node_catalog.hpp"
#include "node_choices.hpp"
#include "node_commands.hpp"
#include "item_shortcuts.hpp"
#include "subgraphs.hpp"
#include <QApplication>
#include <QLineEdit>
#include <QPainter>
#include <QStyledItemDelegate>
#include <QListWidget>
#include <QSplitter>
#include <QTabBar>
#include <QTextBlock>
#include <QComboBox>
#include <QFontDatabase>
#include <QLabel>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QShortcut>
#include <QSignalBlocker>
#include <QSyntaxHighlighter>
#include <QVBoxLayout>

namespace studio_nodes {
namespace {
// Keep real list items for keyboard navigation and accessibility. Paint both
// lines independently so long descriptions never hide the name or action.
class CodeRow final : public QStyledItemDelegate {
    const bool rule;
  public:
    CodeRow(QListWidget *view,bool branch):QStyledItemDelegate(view),rule(branch) {}
    QSize sizeHint(const QStyleOptionViewItem &opt,const QModelIndex &idx) const override {
        const int lines=idx.data().toString().contains('\n')?2:1;
        return {0,lines*opt.fontMetrics.height()+(rule?20:10)};
    }
    void paint(QPainter *p,const QStyleOptionViewItem &opt,const QModelIndex &idx) const override {
        const auto text=idx.data().toString();
        const auto &palette=opt.palette;
        const bool selected=opt.state & QStyle::State_Selected;
        const bool hover=opt.state & QStyle::State_MouseOver;
        const bool add=rule && idx.data(Qt::UserRole+1).toBool();
        const bool heading=!idx.data(Qt::UserRole).isValid();
        const bool dark=palette.base().color().lightness()<128;
        const auto accent=palette.highlight().color();
        const auto ink=palette.text().color();
        const QColor muted=dark?QColor("#acc2cc"):QColor("#445364");
        const QColor syntax=dark?QColor("#cdbfff"):QColor("#584187");
        const auto type=idx.data(Qt::UserRole+2).toInt();
        const auto tint=rule && (type==logic::Condition || type==logic::Else)
            ? QColor(dark?"#ffc578":"#935300"):accent;
        auto rect=opt.rect.adjusted(4,2,-4,-2);
        p->save();
        p->setRenderHint(QPainter::Antialiasing);
        if(rule && type>=logic::Action) {
            const int x=rect.left()+8;
            p->setPen(palette.mid().color());
            p->drawLine(x,opt.rect.top()-3,x,idx.row()+1==idx.model()->rowCount()?rect.center().y():opt.rect.bottom()+3);
            rect.adjust(20,0,0,0);
            p->drawLine(x,rect.center().y(),rect.left(),rect.center().y());
        }
        if(rule || selected || hover) {
            auto fill=tint;
            fill.setAlpha(selected?42:hover?30:rule && !add?14:0);
            p->setBrush(fill);
            QPen pen(selected || hover?tint:palette.mid().color());
            if(add)pen.setStyle(Qt::DashLine);
            if(opt.state & QStyle::State_HasFocus)pen.setWidth(2);
            p->setPen(pen);
            p->drawRoundedRect(rect,5,5);
        }
        auto line=[&](QRect box,const QString &label,QColor color,QFont font,int align=Qt::AlignLeft) {
            p->setFont(font);
            p->setPen(color);
            p->drawText(box,align|Qt::AlignVCenter,p->fontMetrics().elidedText(label,Qt::ElideRight,box.width()));
        };
        auto bold=opt.font;
        bold.setBold(true);
        rect.adjust(9,0,-9,0);
        if(add || heading)line(rect,text,tint,bold,add?Qt::AlignHCenter:Qt::AlignLeft);
        else {
            if(!rule) {
                line(rect,"+",accent,bold,Qt::AlignRight);
                rect.adjust(0,0,-16,0);
            }
            const int half=rect.height()/2;
            if(rule && selected) {
                const QPoint tip(rect.right()-7,rect.top()+half/2+3);
                p->setPen(QPen(tint,2,Qt::SolidLine,Qt::RoundCap));
                p->drawLine(tip-QPoint(4,4),tip);
                p->drawLine(tip,tip+QPoint(7,-7));
            }
            line(rect.adjusted(0,0,rule && selected?-18:0,-half),text.section('\n',0,0),rule?tint:syntax,
                 rule?bold:QFontDatabase::systemFont(QFontDatabase::FixedFont));
            line(rect.adjusted(0,half,0,0),text.section('\n',1),rule?ink:muted,opt.font);
        }
        p->restore();
    }
};

class Highlight final : public QSyntaxHighlighter {
  public:
    using QSyntaxHighlighter::QSyntaxHighlighter;
    void highlightBlock(const QString &text) override {
        static const QRegularExpression tokens(R"rx(("(?:[^"\\]|\\.)*"|^\s*#.*)|(\b(?:if|else|pass|value|original)\b)|(\b\d+\b)|(\b\w+(?=\s*\()))rx");
        auto matches=tokens.globalMatch(text);
        while(matches.hasNext()) {
            const auto m=matches.next();
            setFormat(m.capturedStart(),m.capturedLength(),QColor(m.capturedStart(1)>=0?"#94dfaa":
                m.capturedStart(2)>=0?"#ffbb7a":m.capturedStart(3)>=0?"#cfafff":"#75cfff"));
        }
    }
};
}

QString nodeSource(const logic::Node &node) {
    if(node.op=="code")
        return "# Replace pass with an action such as\n# message(\"Welcome\")\npass";
    const auto generic=logic::node_code::original(node);
    if(!node.takesValue() || node.value.isEmpty() || node.value.size()>4096)return generic;
    // Use assignment sugar only when the compiler will reconstruct the exact operand.
    static const QRegularExpression counter(R"(^((?:(?:self|local)\.)?[A-Za-z_]\w*)=(-?\d+)\z)");
    static const QRegularExpression integer(R"(^-?\d+\z)");
    if(node.op=="add" || node.op=="set") {
        const auto parts=counter.match(node.value);
        if(parts.hasMatch())return parts.captured(1)+(node.op=="add"?" += ":" = ")+parts.captured(2);
    }
    if(node.op.size()+node.value.size()+2>4096)return generic;
    if(integer.match(node.value).hasMatch())return node.op+"("+node.value+")";
    const auto literal=QJsonDocument(QJsonArray{node.value}).toJson(QJsonDocument::Compact);
    const auto text=node.op+"("+QString::fromUtf8(literal.mid(1,literal.size()-2))+")";
    return text.size()<=4096?text:generic;
}

QString codeLocation(const logic::Graph &graph,int index) {
    if(index<0 || index>=graph.size())return {};
    const auto &node=graph[index];
    QString location=logic::caption(node.op);
    if(node.type==logic::Action) {
        const auto row=std::count_if(graph.cbegin(),graph.cbegin()+index+1,
            [](const auto &n){return n.type==logic::Action;});
        location.prepend(QString("#%1 ").arg(row));
    } else if(node.type==logic::Else)location.prepend("Else · ");
    const auto fn=logic::subgraphs::owner(graph,index);
    if(!fn.isEmpty())location.prepend(fn+" › ");
    return location;
}

QString rulePreview(const logic::Graph &graph,int index) {
    if(index<0 || index>=graph.size())return {};
    auto describe=[&](int i) {
        const auto &n=graph[i];
        QString label=logic::caption(n.op);
        if(!graph.source(n).isEmpty())label+=" </>";
        else if(n.takesValue() && !n.value.isEmpty())
            label+=" ("+n.value.left(48).simplified()+(n.value.size()>48?"…":"")+")";
        if(n.type==logic::Else)label.prepend("Else · ");
        if(n.type==logic::Condition && n.join!="AND")label.prepend(n.join+" ");
        return label;
    };
    QStringList path;
    int i=index;
    // A disconnected or cyclic draft must still be inspectable.
    for(int count=0;i>=0 && i<graph.size() && count<8;++count) {
        path.prepend(describe(i));
        if(graph[i].type==logic::Trigger){i=-1;break;}
        i=graph[i].input;
        if(i<0)path.prepend("Disconnected");
    }
    if(i>=0)path.prepend("…");
    if(graph[index].type<logic::Action) {
        QStringList outputs;
        for(int j=0;j<graph.size();++j)if(graph[j].input==index) {
            if(outputs.size()==3){outputs<<"…";break;}
            outputs<<describe(j);
        }
        if(!outputs.isEmpty())path<<outputs.join("  /  ");
    }
    return path.join(" → ");
}

// The compiler exposes operands from local overrides and level definitions.
// Free text in messages and comments must never become variable names.
QJsonArray codeChoices(const logic::Graph &graph,int index,GameKind kind) {
    using namespace logic;
    QJsonArray rows;
    if(index<0 || index>=graph.size())return rows;
    const auto &node=graph[index];
    const bool action=node.type>=Action;
    const Catalog catalog(kind);
    const int root=subgraphs::root(graph,index);
    auto add=[&](QString group,QString label,QString detail,QString code) {
        rows.append(QJsonObject{{"group",group},{"label",label},{"detail",detail},{"code",code}});
    };
    // A typed function needs a Return on every path. A multi-step override
    // would move the return (and its parameters) into an untyped helper.
    if(node.op=="function" || (node.op=="always" && std::any_of(graph.cbegin(),graph.cend(),
            [index](const Node &n){return n.input==index && n.op=="return";}))) {
        add("Built-ins","original()","Keep the function and its return path","original()");
        return rows;
    }
    const bool returning=node.op=="return";
    auto number=[&](const QString &key,bool parameter) {
        if(returning)return nodeSource({Action,"return",key});
        if(parameter)return action?"local.result = "+key:key+" != 0";
        return action?key+" += 1":key+" >= 1";
    };
    auto test=[&](const QString &expr) {
        return action ? "if "+expr+":\n    pass" : expr;
    };
    QSet<QString> counters,flags;
    QMap<QString,QString> functions;
    static const QRegularExpression names(R"(\b(?:(?:local|self|arg)\.)?[a-zA-Z_]\w{0,19}\b)");
    auto expression=[&](const QString &text) {
        auto matches=names.globalMatch(text);
        while(matches.hasNext()) {
            const auto key=matches.next().captured();
            if(!key.startsWith("arg."))counters.insert(key);
        }
    };
    auto collect=[&](Type,const QString &op,const QString &value) {
        if(op=="add" || op=="set" || op=="equals" || op=="below" || op=="atleast" ||
           op=="calc" || op=="compare" || op=="return" || op=="once")expression(value);
        else if(op=="hud" && value.section('|',1,1)=="counter")expression(value.section('|',2,2));
        else if(op=="flag" || op=="setFlag" || op=="clearFlag")flags.insert(value);
        else if(op=="function")functions.insert(value.section('|',0,0),value);
        else if(op=="call" && value.contains('|')) {
            for(const auto &arg:value.section('|',1,1).split(','))
                if(!arg.contains('@'))expression(arg);
            expression(value.section('|',2,2));
        }
        return value;
    };
    if(node.type!=Trigger) {
        for(auto n:graph)subgraphs::mapOperands(graph,n,kind,collect);
        auto sorted=counters.values();
        sorted.sort(Qt::CaseInsensitive);
        for(const auto &name:sorted)if(!name.isEmpty())
            add("Variables",name,returning?"Return counter":action?"Counter · increase by one":"Counter · at least one",number(name,false));
        if(!returning && catalog.vocabulary.tests.contains("healthBelow"))
            add("Variables","player.health","Check player health",test("player.health < 25"));
        auto labels=flags.values();
        labels.sort(Qt::CaseInsensitive);
        for(const auto &flag:labels)if(!returning && !flag.isEmpty())
            add("Variables",flag,"Check flag",test(nodeSource({Condition,"flag",flag})));
    }
    if(node.takesValue())
        add("Variables","value","Use this node’s input",node_code::original(node));
    if(node.type!=Trigger) {
        if(root>=0 && graph[root].op=="function") {
            const auto params=graph[root].value.section('|',1,1).split(',',Qt::SkipEmptyParts);
            QString amount;
            for(const auto &param:params)if(param.endsWith(":int")) {amount=param.section(':',0,0);break;}
            for(const auto &param:params) {
                const auto key="arg."+param.section(':',0,0),type=param.section(':',1);
                QString code;
                if(type=="int" || type=="bool")code=number(key,true);
                else if(returning)continue;
                else if(action && type=="item" && !amount.isEmpty())code=nodeSource({Action,"grant",key+"=arg."+amount});
                else if(action && clip_arg::type(type))code=nodeSource({Action,type=="fx"?"sound":"music",key});
                if(!code.isEmpty())add("Parameters",key,type+" parameter",code);
            }
        }
        if(action && !returning && !functions.isEmpty()) {
            const auto blocked=subgraphs::recursiveTargets(graph,index);
            for(auto it=functions.cbegin();it!=functions.cend();++it)if(!blocked.contains(it.key()))
                add("Scene functions",it.key(),"Call "+it.value(),nodeSource({Action,"call",subgraphs::callExample(it.value())}));
        }
    }
    auto operations=[&](Type type,const QString &group) {
        for(const auto &op:catalog.operations(type)) {
            if(op=="code" || op=="call" || op=="function" || op=="go" || propReference(op))continue;
            // Multi-step code is compiled into a helper function. A new line
            // cannot inherit special permissions from the outer event.
            if(type==Action && !requiredTrigger(op).isEmpty())continue;
            Node sample{type,op};
            if(sample.takesValue()) {
                sample.value=defaultValue(op);
                if(!node_code::operandIssue(op,sample.value).isEmpty())continue;
            }
            const auto code=nodeSource(sample);
            add(group,op+(sample.takesValue()?"(…)":"()"),caption(op),
                type==Condition?test(code):code);
        }
    };
    if(node.type==Trigger)operations(Trigger,"Events");
    else if(!returning) {
        if(action)operations(Action,"Functions");
        operations(Condition,"Conditions");
    }
    add("Built-ins","original()","Run this node’s built-in operation","original()");
    if(action && !returning)add("Built-ins","pass","Do nothing","pass");
    return rows;
}

CodePanel::CodePanel(QWidget *parent):QWidget(parent) {
    setObjectName("NodeCodePanel");
    auto *outer=new QVBoxLayout(this);
    outer->setContentsMargins(5,3,5,4);
    outer->setSpacing(3);
    auto *route=new QHBoxLayout;
    back=new QPushButton("Back");
    back->setObjectName("CodeBack");
    auto *previous=new QShortcut(QKeySequence("Alt+Left"),this);
    previous->setContext(Qt::WidgetWithChildrenShortcut);
    connect(previous,&QShortcut::activated,back,&QPushButton::click);
    connect(back,&QPushButton::clicked,this,&CodePanel::goBack);
    route->addWidget(back);
    origin=new QLabel;
    origin->setObjectName("CodeOrigin");
    origin->setTextFormat(Qt::PlainText);
    origin->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    route->addWidget(origin,1);
    outer->addLayout(route);
    tabs=new QTabBar;
    tabs->setObjectName("CodePanes");
    tabs->addTab("Rule");
    tabs->addTab("Code");
    tabs->addTab("Variables && functions");
    tabs->setCurrentIndex(1);
    tabs->setExpanding(true);
    tabs->setElideMode(Qt::ElideRight);
    outer->addWidget(tabs);
    split=new QSplitter;
    split->setChildrenCollapsible(false);
    split->setHandleWidth(5);
    outer->addWidget(split,1);
    auto pane=[&](const QString &heading) {
        auto *page=new QWidget;
        auto *column=new QVBoxLayout(page);
        column->setContentsMargins(3,2,3,2);
        column->setSpacing(5);
        if(!heading.isEmpty()) {
            auto *label=new QLabel(heading);
            label->setObjectName("PanelHeading");
            auto font=label->font();
            font.setBold(true);
            label->setFont(font);
            label->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
            column->addWidget(label);
        }
        page->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Ignored);
        split->addWidget(page);
        return column;
    };
    auto list=[](QString name,QString label) {
        auto *view=new QListWidget;
        view->setObjectName(name);
        view->setAccessibleName(label);
        view->setMouseTracking(true);
        view->setItemDelegate(new CodeRow(view,name=="CodeBranches"));
        view->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        view->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
        view->setTextElideMode(Qt::ElideRight);
        view->setSpacing(2);
        view->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Ignored);
        return view;
    };
    auto *rule=pane("Scene rule");
    auto *hint=new QLabel("Ctrl-click to toggle · Shift-click for a range");
    hint->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    hint->setWordWrap(true);
    rule->addWidget(hint);
    branches=list("CodeBranches","Rule nodes and outcomes");
    branches->setSelectionMode(QAbstractItemView::ExtendedSelection);
    rule->addWidget(branches,1);
    auto *selection=new QHBoxLayout;
    auto *all=new QPushButton("Select All");
    all->setObjectName("SelectAllCodeNodes");
    all->setToolTip("Select every node card (Ctrl+A). Ctrl-click toggles cards. Shift-click selects a range.");
    selection->addWidget(all);
    connect(all,&QPushButton::clicked,branches,[this]{
        branches->setFocus();
        branches->selectAll();
    });
    connect(branches->model(),&QAbstractItemModel::modelReset,all,[all]{all->setEnabled(false);});
    connect(branches->model(),&QAbstractItemModel::rowsInserted,all,[all]{all->setEnabled(true);});
    remove=new QPushButton("Remove Node");
    remove->setObjectName("RemoveCodeNode");
    remove->setToolTip("Stage removal of selected cards (Delete). Ctrl-click or Shift-click to select several.");
    selection->addWidget(remove,1);
    rule->addLayout(selection);
    connect(remove,&QPushButton::clicked,this,[this]{removeSelected();});
    connect(branches,&QListWidget::itemSelectionChanged,this,[this]{
        const int count=selectedNodes().size();
        remove->setEnabled(count>0);
        remove->setText(count>1?QString("Remove %1 Nodes").arg(count):"Remove Node");
    });
    auto *del=new QShortcut(QKeySequence::Delete,branches);
    del->setContext(Qt::WidgetShortcut);
    connect(del,&QShortcut::activated,remove,&QPushButton::click);
    itemShortcuts(branches,[this](auto add,auto *item){
        const int target=item->data(Qt::UserRole).toInt();
        if(item->data(Qt::UserRole+1).toBool()) {
            add("Add Action",[this,target]{append(target);});
            return;
        }
        add("Edit Code",[this,target]{activateRow(target);});
        add(remove->text(),[this]{removeSelected();});
    },true);
    auto *layout=pane({});
    auto *library=pane("Variables & functions");
    search=new QLineEdit;
    search->setObjectName("CodeSearch");
    search->setClearButtonEnabled(true);
    search->setPlaceholderText("Search names or actions…");
    search->setAccessibleName("Search variables and functions");
    library->addWidget(search);
    entries=list("CodeChoices","Insert a code example");
    library->addWidget(entries,1);
    split->setSizes({255,416,276});
    split->setStretchFactor(1,1);
    split->widget(0)->setMinimumWidth(202);
    split->widget(1)->setMinimumWidth(286);
    split->widget(2)->setMinimumWidth(192);
    connect(tabs,&QTabBar::currentChanged,this,[this]{fit();});
    connect(search,&QLineEdit::textChanged,this,[this]{filter();});
    connect(search,&QLineEdit::returnPressed,this,[this]{insert(entries->currentItem());});
    auto *down=new QShortcut(Qt::Key_Down,search);
    down->setContext(Qt::WidgetShortcut);
    connect(down,&QShortcut::activated,entries,[this]{entries->setFocus();});
    auto wire=[this](QListWidget *view,auto activate) {
        connect(view,&QListWidget::itemClicked,this,activate);
        for(auto key:{Qt::Key_Return,Qt::Key_Enter,Qt::Key_Space}) {
            auto *shortcut=new QShortcut(key,view);
            shortcut->setContext(Qt::WidgetShortcut);
            connect(shortcut,&QShortcut::activated,view,[view,activate]{activate(view->currentItem());});
        }
    };
    wire(entries,[this](QListWidgetItem *item){insert(item);});
    wire(branches,[this](QListWidgetItem *item){
        if(!item || (QApplication::keyboardModifiers() & (Qt::ControlModifier|Qt::ShiftModifier)))return;
        const int next=item->data(Qt::UserRole).toInt();
        if(item->data(Qt::UserRole+1).toBool()) {
            append(next);
            return;
        }
        if(selectedNodes().size()<=1)activateRow(next);
    });
    auto *find=new QShortcut(QKeySequence("Ctrl+Space"),this);
    find->setContext(Qt::WidgetWithChildrenShortcut);
    connect(find,&QShortcut::activated,this,[this]{
        if(!isVisible())return;
        if(tabs->isVisible())tabs->setCurrentIndex(2);
        search->setFocus();search->selectAll();
    });
    auto *header=new QHBoxLayout;
    title=new QLabel;
    title->setObjectName("PanelHeading");
    auto heading=title->font();
    heading.setBold(true);
    title->setFont(heading);
    title->setTextFormat(Qt::PlainText);
    title->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    header->addWidget(title,1);
    scope=new QComboBox;
    scope->setAccessibleName("Code scope");
    scope->setObjectName("CodeScope");
    scope->addItems({"This node","Level definition"});
    header->addWidget(scope);
    layout->addLayout(header);
    context=new QLabel;
    context->setObjectName("NodeRulePreview");
    context->setTextFormat(Qt::PlainText);
    context->setTextInteractionFlags(Qt::TextSelectableByMouse);
    context->setWordWrap(true);
    context->setMaximumHeight(context->fontMetrics().lineSpacing()*2+4);
    context->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    layout->addWidget(context);
    summary=new QLabel;
    summary->setTextFormat(Qt::PlainText);
    summary->setWordWrap(true);
    layout->addWidget(summary);
    editor=new QPlainTextEdit;
    setFocusProxy(editor);
    editor->setObjectName("NodeCodeSource");
    editor->setAccessibleName("Node code");
    editor->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    editor->setLineWrapMode(QPlainTextEdit::NoWrap);
    editor->setTabStopDistance(4*editor->fontMetrics().horizontalAdvance(' '));
    editor->setStyleSheet("QPlainTextEdit { background:#151e26; color:#e4edf5; padding:6px; }");
    editor->setToolTip("Use operation(value), original() or a counter assignment. For if and else, indent one action per arm. See Node Editor help.");
    new Highlight(editor->document());
    layout->addWidget(editor,1);
    feedback=new QLabel;
    feedback->setTextFormat(Qt::PlainText);
    feedback->setWordWrap(true);
    feedback->setMaximumHeight(feedback->fontMetrics().lineSpacing()*2+4);
    feedback->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    outer->addWidget(feedback);
    auto *buttons=new QHBoxLayout;
    buttons->setSpacing(3);
    setStyleSheet("QPushButton { padding: 4px 5px; }"
                  "QPushButton#CancelCode,QPushButton#ApplyCode { padding: 6px 6px; }");
    auto button=[&](QString text,auto fn) {
        auto *b=new QPushButton(text);
        b->setMinimumWidth(0);
        connect(b,&QPushButton::clicked,this,fn);
        buttons->addWidget(b);
        return b;
    };
    reset=button("Reset",[this]{
        resetting=true;
        const QSignalBlocker guard(editor);
        editor->setPlainText(scope->currentIndex()==1?original:definition.isEmpty()?concrete:definition);
        updateState();
    });
    reset->setToolTip("Stage removal of this override or definition. Apply Code confirms it. Cancel leaves it intact.");
    auto *check=button("Check",[this]{submit(true);});
    check->setObjectName("CheckCode");
    buttons->addStretch();
    auto *discard=button("Cancel",[this]{cancel();});
    discard->setObjectName("CancelCode");
    apply=button("Apply Code",[this]{submit(false);});
    apply->setObjectName("ApplyCode");
    apply->setProperty("studioApply",true);
    for(auto *b:{discard,apply})b->setMinimumWidth(b->sizeHint().width());
    // Keep both draft actions anchored even in a 310 px dock.
    for(auto *b:{reset,check})b->setAccessibleName(b->text());
    check->setToolTip("Check code without applying changes.");
    outer->addLayout(buttons);
    connect(scope,&QComboBox::currentIndexChanged,this,[this]{load();});
    connect(editor,&QPlainTextEdit::textChanged,this,[this]{resetting=false;updateState();});
    auto *escape=new QShortcut(QKeySequence(Qt::Key_Escape),this);
    escape->setContext(Qt::WidgetWithChildrenShortcut);
    connect(escape,&QShortcut::activated,this,[this]{
        if(tabs->currentIndex()!=1 || search->hasFocus() || entries->hasFocus() || branches->hasFocus()) {
            tabs->setCurrentIndex(1);editor->setFocus();
        } else cancel();
    });
}

void CodePanel::resizeEvent(QResizeEvent *event) {
    QWidget::resizeEvent(event);
    fit();
}
void CodePanel::fit() {
    updateRoute();
    const bool compact=width()<345;
    auto *check=findChild<QPushButton*>("CheckCode");
    for(auto *b:{reset,check})
        b->setText(compact && !b->icon().isNull()?QString():b->accessibleName());
    context->setVisible(height()>=320);
    summary->setVisible(height()>=260);
    const bool narrow=width()<770;
    tabs->setVisible(narrow);
    for(int i=0;i<3;++i) {
        split->setStretchFactor(i,narrow || i==1 ? 1 : 0);
        split->widget(i)->setVisible(!narrow || tabs->currentIndex()==i);
    }
}
void CodePanel::clear() {
    trail.clear();
    openedFrom.clear();
    parked.clear();
    additions.clear();
    base={};
    graph={};
    staged=false;
    anchor={};
    index=-1;
    branches->clear();
    entries->clear();
    const QSignalBlocker guard(editor);
    editor->clear();
}
bool CodePanel::matches(const logic::Graph &source) const {
    return !anchor.isNull() && logic::encode(source)==logic::encode(base);
}
void CodePanel::open(const logic::Graph &source,int next,GameKind game,QString from) {
    trail.clear();
    openedFrom=(from.isEmpty()?QString("Scene rules"):from)+" › "+codeLocation(source,next);
    parked.clear();
    additions.clear();
    staged=false;
    anchor=source.at(next).id;
    base=graph=source;
    kind=game;
    selectNode(next);
}
void CodePanel::committed(const logic::Graph &source) {
    base=graph=source;
    additions.clear();
    staged=false;
}
void CodePanel::appended(const logic::Graph &source,int next) {
    park();
    // Track an additions-only draft so removing its last new action can
    // also discard any generated functions and restore the original wires.
    if(!staged || !additions.isEmpty())additions.insert(source.at(next).id);
    staged=true;
    graph=source;
    selectNode(next);
}
void CodePanel::activateRow(int target) {
    if(target!=index) {
        if(index>=0) {
            if(trail.size()>=100)trail.removeFirst();
            trail.append(graph.at(index).id);
        }
        park();
        selectNode(target);
    }
    tabs->setCurrentIndex(1);
    editor->setFocus();
}
void CodePanel::addSelected() {
    if(index>=0)append(index);
}
QSet<int> CodePanel::selectedNodes() const {
    QSet<int> nodes;
    for(const auto *item:branches->selectedItems())
        if(!item->data(Qt::UserRole+1).toBool())nodes.insert(item->data(Qt::UserRole).toInt());
    return nodes;
}
void CodePanel::removeSelected() {
    const auto requested=selectedNodes();
    if(requested.isEmpty())return;
    auto drop=requested;
    QString issue;
    if(!reviewRemoval(graph,drop,issue)) {
        if(!issue.isEmpty()){tabs->setCurrentIndex(1);report(issue);}
        return;
    }
    park();
    QStringList names;
    bool addedOnly=true;
    for(int i=0;i<graph.size();++i)if(drop.contains(i)) {
        const auto &node=graph.at(i);
        names<<logic::caption(node.op);
        if(additions.remove(node.id))parked.remove(node.id);
        else if(requested.contains(i))addedOnly=false;
    }
    int keep=index;
    for(int steps=0;keep>=0 && drop.contains(keep) && steps<graph.size();++steps)
        keep=graph.at(keep).input;
    if(drop.contains(keep))keep=-1;
    const auto keepId=keep>=0?graph.at(keep).id:QUuid{};
    if(addedOnly && additions.isEmpty()) {
        graph=base;
        staged=false;
    } else {
        if(!addedOnly)additions.clear();
        removeNodes(graph,drop);
        staged=true;
    }
    int next=-1;
    for(int i=0;i<graph.size();++i)
        if(graph.at(i).id==(staged?keepId:anchor)){next=i;break;}
    selectNode(next);
    const auto detail=QString("Removing %1 · ").arg(drop.size())+names.join(", ");
    if(index<0) {
        context->setText(detail);
        context->setToolTip(detail.toHtmlEscaped());
    }
    report(staged?detail:"New actions discarded.");
}
void CodePanel::showBranch() {
    using namespace logic;
    branches->clear();
    const int root=subgraphs::root(graph,index);
    QVector<QList<int>> children(graph.size());
    for(int i=0;i<graph.size();++i) {
        const int parent=graph.at(i).input;
        if(parent>=0 && parent<graph.size())children[parent]<<i;
    }
    auto row=[&](int i,QString text,bool add=false) {
        auto *item=new QListWidgetItem(text,branches);
        item->setData(Qt::UserRole,i);
        item->setData(Qt::UserRole+1,add);
        item->setToolTip(text.toHtmlEscaped());
        item->setData(Qt::UserRole+2,graph.at(i).type);
        if(add)item->setFlags(item->flags() & ~Qt::ItemIsSelectable);
        else if(i==index)branches->setCurrentItem(item);
    };
    QList<int> todo{root>=0?root:index};
    QSet<int> seen;
    while(!todo.isEmpty()) {
        const int i=todo.takeLast();
        if(seen.contains(i))continue;
        seen.insert(i);
        const auto &n=graph.at(i);
        const QString label=n.type==Trigger?"WHEN":n.type==Condition?n.join=="AND"?"IF":n.join:n.type==Else?"ELSE":"THEN";
        auto detail=caption(n.op);
        if(n.takesValue() && !n.value.isEmpty())detail+=" · "+
            (propName && propReference(n.op)?propName(n.value):displayValue(n).left(45).simplified());
        row(i,label+(parked.contains(n.id)?"  • Draft":"")+"\n"+detail);
        if(n.type>=Action && n.input>=0)row(i,"＋ Add action",true);
        else if(children[i].isEmpty() && n.type<Action)row(i,"＋ Add action",true);
        for(auto it=children[i].crbegin();it!=children[i].crend();++it)todo<<*it;
    }
    // A branch extraction can move an edited action into another function.
    for(int i=0;i<graph.size();++i)if(!seen.contains(i) && parked.contains(graph.at(i).id))
        row(i,"DRAFT\n"+caption(graph.at(i).op));
    if(branches->currentItem())branches->scrollToItem(branches->currentItem());
}
void CodePanel::showChoices() {
    entries->clear();
    search->clear();
    QString group;
    for(const auto &value:codeChoices(graph,index,kind)) {
        const auto data=value.toObject();
        if(data["group"].toString()!=group) {
            group=data["group"].toString();
            auto *titleItem=new QListWidgetItem(group.toUpper(),entries);
            titleItem->setFlags(Qt::NoItemFlags);
        }
        const auto label=data["label"].toString(),detail=data["detail"].toString(),code=data["code"].toString();
        auto *item=new QListWidgetItem(label+"\n"+detail,entries);
        item->setData(Qt::UserRole,code);
        item->setData(Qt::UserRole+2,group=="Parameters");
        item->setData(Qt::UserRole+1,group+" "+label+" "+detail+" "+code);
        item->setToolTip("<b>"+detail.toHtmlEscaped()+"</b><pre>"+code.toHtmlEscaped()+"</pre>");
    }
    filter();
}
void CodePanel::filter() {
    const auto query=search->text().trimmed();
    QListWidgetItem *heading=nullptr,*first=nullptr;
    for(int i=0;i<entries->count();++i) {
        auto *item=entries->item(i);
        if(!item->data(Qt::UserRole).isValid()) {
            heading=item;
            heading->setHidden(true);
            continue;
        }
        const bool match=item->data(Qt::UserRole+1).toString().contains(query,Qt::CaseInsensitive);
        item->setHidden(!match);
        if(match) {
            if(heading)heading->setHidden(false);
            if(!first)first=item;
        }
    }
    entries->setCurrentItem(first);
    entries->scrollToTop();
    if(!first)report("No matching variables or functions.");
    else if(feedback->text()=="No matching variables or functions.")updateState();
}
void CodePanel::insert(QListWidgetItem *item) {
    if(!item || item->isHidden() || !item->data(Qt::UserRole).isValid())return;
    auto code=item->data(Qt::UserRole).toString();
    auto cursor=editor->textCursor();
    const auto text=editor->toPlainText();
    // Only the original function has access to its parameters.
    const auto &node=graph.at(index);
    const bool parameter=item->data(Qt::UserRole+2).toBool();
    if(parameter && node.type>=logic::Action && node.op!="return" && text!=concrete &&
       !text.isEmpty() && cursor.selectionEnd()-cursor.selectionStart()!=text.size()) {
        report("Parameters need a single action. Select all to replace this draft.");
        return;
    }
    if(node.type<logic::Action || node.op=="return" || parameter ||
       (node.op=="code" && text==concrete) || text.trimmed()=="pass")
        cursor.select(QTextCursor::Document);
    const bool arm=cursor.block().text().trimmed()=="pass" && !code.contains('\n') &&
                   (!cursor.hasSelection() || cursor.selectedText()=="pass");
    if(arm) {
        cursor.movePosition(QTextCursor::EndOfBlock);
        cursor.movePosition(QTextCursor::Left,QTextCursor::KeepAnchor,4);
    } else if(!cursor.hasSelection() && !cursor.atBlockStart())cursor.movePosition(QTextCursor::EndOfBlock);
    const int start=cursor.selectionStart(),end=cursor.selectionEnd();
    if(!arm && start>0 && text.at(start-1)!='\n')code.prepend('\n');
    if(!arm && end<text.size() && text.at(end)!='\n')code.append('\n');
    if(text.size()-end+start+code.size()>4096){report("Keep node code within 4096 characters.");return;}
    cursor.insertText(code);
    if(code.endsWith("    pass"))cursor.movePosition(QTextCursor::Left,QTextCursor::KeepAnchor,4);
    editor->setTextCursor(cursor);
    tabs->setCurrentIndex(1);
    editor->setFocus();
}
void CodePanel::selectNode(int next) {
    index=next;
    tabs->setCurrentIndex(1);
    editor->setReadOnly(index<0);
    search->setEnabled(index>=0);
    if(index<0) {
        branches->clear();
        remove->setEnabled(false);
        entries->clear();
        title->setText("Remove rule");
        updateRoute();
        context->clear();
        const QSignalBlocker guard(editor);
        editor->clear();
        resetting=false;
        updateState();
        apply->setFocus();
        return;
    }
    const auto &node=graph.at(index);
    if(!staged)anchor=node.id;
    const auto saved=parked.take(node.id);
    definition=graph.definitions.value(node.definitionKey());
    local=node.code;
    original=logic::node_code::original(node);
    concrete=nodeSource(node);
    context->setText(rulePreview(graph,index));
    context->setToolTip(context->text().toHtmlEscaped());
    affected=overrides=0;
    const auto key=node.definitionKey();
    for(const auto &n:std::as_const(graph))if(n.definitionKey()==key) {
        if(n.code.isEmpty())++affected;else ++overrides;
    }
    const auto name=codeLocation(graph,index);
    title->setText(name);title->setToolTip("Edit Code · "+name);
    summary->setToolTip("Built-in: "+original+"\nvalue = "+node.value.left(240));
    {
        const QSignalBlocker guard(scope);
        scope->setCurrentIndex(0);
    }
    load();
    if(!saved.isEmpty())restore(saved);
    showBranch();
    showChoices();
    updateRoute();
}
int CodePanel::nextDraft() const {
    if(parked.isEmpty())return -1;
    for(int i=0;i<graph.size();++i)if(parked.contains(graph.at(i).id))return i;
    return -1;
}

void CodePanel::updateRoute() {
    if(openedFrom.isEmpty())return;
    QString text="From "+openedFrom;
    const int next=nextDraft();
    if(next>=0)text+="    •    Next draft › "+codeLocation(graph,next);
    origin->setToolTip(text.toHtmlEscaped());
    origin->setAccessibleName(text);
    origin->setText(fontMetrics().elidedText(text,Qt::ElideMiddle,
        qMax(0,width()-back->sizeHint().width()-24)));
    back->setToolTip(trail.isEmpty()?"Back to "+openedFrom+" (Alt+Left). Finish pending edits first.":
        "Previous code card (Alt+Left). Keeps your drafts.");
}

void CodePanel::goBack() {
    while(!trail.isEmpty()) {
        const auto id=trail.takeLast();
        for(int i=0;i<graph.size();++i)if(i!=index && graph.at(i).id==id) {
            park();
            selectNode(i);
            return;
        }
    }
    if(dirty()) {
        tabs->setCurrentIndex(1);
        report("Apply or Cancel the current draft before leaving Edit Code.");
        editor->setFocus();
    } else done();
}

void CodePanel::load() {
    const bool shared=scope->currentIndex()==1;
    const auto inherited=definition.isEmpty()?(shared?original:concrete):definition;
    initial=shared || local.isEmpty()?inherited:local;
    resetting=false;
    const QSignalBlocker guard(editor);
    editor->setPlainText(initial);
    editor->moveCursor(QTextCursor::End);
    editor->setFocus();
    updateState();
}
bool CodePanel::edited() const {return index>=0 && (resetting || initial!=editor->toPlainText());}
void CodePanel::updateState() {
    const bool shared=scope->currentIndex()==1;
    const bool edited=this->edited();
    scope->setEnabled(index>=0 && !edited);
    reset->setEnabled(index>=0 && !resetting && !(shared?definition:local).isEmpty());
    apply->setEnabled(staged || edited);
    apply->setText(staged?"Apply":"Apply Code");
    summary->setText(index<0?"This rule will be removed. Other rules stay unchanged.":shared?QString("Changes %1 matching nodes and future uses in this level. Keeps %2 local overrides.").arg(affected).arg(overrides)
        :!local.isEmpty()?"Local override · Reset to inherit the definition.":definition.isEmpty()?
        "Edits override this node. Use value to follow its input.":"Inherited from the level. Editing creates a local override.");
    report(staged?"Rule changes staged. Apply to keep them or Cancel to discard.":resetting?"Reset staged. Apply Code to confirm.":edited?"Check the draft or apply it to the graph.":"Ctrl+Space searches variables and functions.");
    if(changed)changed();
}
void CodePanel::submit(bool preview) {
    const auto text=editor->toPlainText();
    std::optional<QString> source;
    if(edited())source=resetting?QString():text;
    auto issue=source && !resetting && text.trimmed().isEmpty()?QString("Enter code or use Reset."):
        save(index,scope->currentIndex()==1,source,preview);
    if(issue.isEmpty() && !preview){finish();return;}
    report(issue.isEmpty()?"Code is valid. The graph is unchanged.":issue);
}
void CodePanel::report(const QString &error) {
    feedback->setText(error);
    feedback->setToolTip(error);
}
void CodePanel::cancel() {
    if(staged) {
        graph=base;
        staged=false;
        additions.clear();
    }
    finish();
}
void CodePanel::finish() {
    // Only resume drafts whose original node survived Apply or Cancel.
    if(!parked.isEmpty()) {
        QSet<QUuid> surviving;
        const int next=nextDraft();
        for(const auto &node:std::as_const(graph))surviving.insert(node.id);
        for(auto it=parked.begin();it!=parked.end();)
            if(!surviving.contains(it.key()))it=parked.erase(it);
            else ++it;
        if(next>=0) {
            selectNode(next);
            report("Resumed your draft for "+codeLocation(graph,next)+".");
            return;
        }
    }
    done();
}
QJsonObject CodePanel::currentDraft() const {
    return {{"id",graph.at(index).id.toString()},{"scope",scope->currentIndex()},
            {"code",editor->toPlainText()},{"reset",resetting},{"cursor",editor->textCursor().position()}};
}
void CodePanel::park() {
    if(edited())parked.insert(graph.at(index).id,currentDraft());
}
QJsonObject CodePanel::draft() const {
    auto result=index<0?QJsonObject{}:currentDraft();
    if(staged) {
        result["workingId"]=result["id"].toString();
        result["id"]=anchor.toString();
        result["workingGraph"]=logic::encode(graph);
        QJsonArray added;
        for(const auto &id:additions)added.append(id.toString());
        result["added"]=added;
    }
    QJsonArray others;
    for(const auto &data:parked)others.append(data);
    if(!others.isEmpty())result["others"]=others;
    return result;
}
void CodePanel::restore(const QJsonObject &data) {
    if(data.contains("workingGraph")) {
        const auto rows=data["workingGraph"].toArray();
        const auto recovered=logic::decode(rows,true);
        const auto active=QUuid(data["workingId"].toString());
        int next=-1;
        for(int i=0;i<recovered.size();++i)if(recovered[i].id==active)next=i;
        if(!data["workingGraph"].isArray() || recovered.size()!=rows.size() || (!active.isNull() && next<0)) {
            report("Cannot recover the changed rule.");
            return;
        }
        staged=true;
        graph=recovered;
        for(const auto &id:data["added"].toArray())additions.insert(QUuid(id.toString()));
        selectNode(next);
    }
    if(data.contains("others")) {
        QSet<QUuid> available;
        for(const auto &n:std::as_const(base))available.insert(n.id);
        for(const auto &n:std::as_const(graph))available.insert(n.id);
        for(const auto &other:data["others"].toArray()) {
            const auto draft=other.toObject();
            const auto id=QUuid(draft["id"].toString());
            if((index<0 || id!=graph.at(index).id) && available.contains(id))parked.insert(id,draft);
        }
        if(index>=0)showBranch();
        updateRoute();
    }
    if(index<0)return;
    scope->setCurrentIndex(data["scope"].toInt()==1?1:0);
    editor->setPlainText(data["code"].toString());
    auto cursor=editor->textCursor();
    cursor.setPosition(qBound(0,data["cursor"].toInt(),editor->document()->characterCount()-1));
    editor->setTextCursor(cursor);
    resetting=data["reset"].toBool();updateState();
}
}
