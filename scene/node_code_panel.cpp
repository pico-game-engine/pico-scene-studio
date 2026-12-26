#include "node_code_panel.hpp"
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

CodePanel::CodePanel(QWidget *parent):QWidget(parent) {
    setObjectName("NodeCodePanel");
    auto *layout=new QVBoxLayout(this);
    layout->setContentsMargins(8,5,8,5);layout->setSpacing(4);
    auto *header=new QHBoxLayout;
    title=new QLabel;
    title->setObjectName("PanelHeading");
    title->setTextFormat(Qt::PlainText);
    title->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    header->addWidget(title,1);
    scope=new QComboBox;
    scope->setAccessibleName("Code scope");
    scope->setObjectName("CodeScope");
    scope->addItems({"This node","Level definition"});
    header->addWidget(scope);
    layout->addLayout(header);
    summary=new QLabel;
    summary->setTextFormat(Qt::PlainText);
    summary->setWordWrap(true);
    layout->addWidget(summary);
    editor=new QPlainTextEdit;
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
    feedback->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    layout->addWidget(feedback);
    auto *buttons=new QHBoxLayout;
    buttons->setSpacing(3);
    setStyleSheet("QPushButton { padding: 4px 5px; }");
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
        editor->setPlainText(scope->currentIndex()==0 && !definition.isEmpty()?definition:original);
        updateState();
    });
    reset->setToolTip("Stage removal of this override or definition. Apply Code confirms it. Cancel leaves it intact.");
    button("Check",[this]{submit(true);});
    buttons->addStretch();
    button("Cancel",[this]{done();});
    apply=button("Apply Code",[this]{submit(false);});
    layout->addLayout(buttons);
    connect(scope,&QComboBox::currentIndexChanged,this,[this]{load();});
    connect(editor,&QPlainTextEdit::textChanged,this,[this]{resetting=false;updateState();});
    auto *escape=new QShortcut(QKeySequence(Qt::Key_Escape),this);
    escape->setContext(Qt::WidgetWithChildrenShortcut);
    connect(escape,&QShortcut::activated,this,[this]{done();});
}

void CodePanel::open(const logic::Graph &graph,int index) {
    const auto &node=graph[index];
    target=node.id;
    definition=graph.definitions.value(node.definitionKey());
    local=node.code;
    original=logic::node_code::original(node);
    affected=overrides=0;
    for(const auto &n:graph)if(n.definitionKey()==node.definitionKey()) {
        if(n.code.isEmpty())++affected;else ++overrides;
    }
    auto name="Edit Code · "+logic::caption(node.op);
    if(node.takesValue() && !node.value.isEmpty() && node.value.size()<=30)
        name+=" · "+node.value;
    title->setText(name);title->setToolTip(name);
    summary->setToolTip("Built-in: "+original+"\nvalue = "+node.value.left(240));
    const QSignalBlocker guard(scope);
    scope->setCurrentIndex(0);
    load();
}
void CodePanel::load() {
    const bool shared=scope->currentIndex()==1;
    const auto inherited=definition.isEmpty()?original:definition;
    initial=shared || local.isEmpty()?inherited:local;
    resetting=false;
    const QSignalBlocker guard(editor);
    editor->setPlainText(initial);
    editor->setFocus();
    updateState();
}
bool CodePanel::dirty() const {return resetting || initial!=editor->toPlainText();}
void CodePanel::updateState() {
    const bool shared=scope->currentIndex()==1;
    const bool edited=dirty();
    scope->setEnabled(!edited);
    reset->setEnabled(!resetting && !(shared?definition:local).isEmpty());
    apply->setEnabled(edited);
    summary->setText(shared?QString("Changes %1 matching nodes and future uses in this level. Keeps %2 local overrides.").arg(affected).arg(overrides)
        :!local.isEmpty()?"Local override · Reset to inherit the definition.":definition.isEmpty()?
        "Editing creates a local override. Use value for the node’s input.":"Inherited from the level. Editing creates a local override.");
    feedback->setText(resetting?"Reset staged. Apply Code to confirm.":edited?"Check the draft or apply it to the graph.":"Use original() to run the built-in operation.");
    if(changed)changed();
}
void CodePanel::submit(bool preview) {
    const auto text=editor->toPlainText();
    auto issue=!resetting && text.trimmed().isEmpty()?QString("Enter code or use Reset."):
        save(scope->currentIndex()==1,resetting?QString():text,preview);
    if(issue.isEmpty() && !preview){done();return;}
    feedback->setText(issue.isEmpty()?"Code is valid. The graph is unchanged.":issue);
    feedback->setToolTip(feedback->text());
}
QJsonObject CodePanel::draft() const {
    return {{"id",target.toString()},{"scope",scope->currentIndex()},{"code",editor->toPlainText()},{"reset",resetting}};
}
void CodePanel::restore(const QJsonObject &data) {
    scope->setCurrentIndex(data["scope"].toInt()==1?1:0);
    editor->setPlainText(data["code"].toString());
    resetting=data["reset"].toBool();updateState();
}
}
