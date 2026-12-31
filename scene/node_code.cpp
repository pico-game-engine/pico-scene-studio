#include "node_graph.hpp"
#include "node_operands.hpp"
#include <QRegularExpression>

// Code is compiled entirely in Studio. The player gets ordinary, validated
// operations. No text from the editor is evaluated as Python or shell code.
namespace logic::node_code {
QString operandIssue(const QString &,const QString &);

QString original(const Node &node) {
    if(node.op=="code")return "pass";
    return node.op+(node.takesValue()?"(value)":"()");
}

namespace {
struct Step { QString op,value; };
struct Line { int number; bool indented; QString text; };

class Compiler {
    const RuleVocabulary vocabulary;
    QSet<QString> reserved;
    QJsonArray helpers;
    QString error;
    int line=1;
    const OperandMap *map=nullptr;
    QStringList sourceLines;
    QString replacement;

    Step fail(QString message) {
        if(error.isEmpty())error=QString("Line %1 · %2").arg(line).arg(message);
        return {};
    }
    Step parse(const Node &node,Type type,QString text) {
        const auto &ops=type==Trigger?vocabulary.triggers:type==Condition?vocabulary.tests:vocabulary.actions;
        Step result;
        static const QRegularExpression assign(R"(^((?:(?:self|local)\.)?[A-Za-z_]\w*)\s*(\+=|-=|=(?!=))\s*(.+)$)");
        static const QRegularExpression hp(R"(^player\.health\s*<\s*(\d+)$)");
        static const QRegularExpression call(R"(^([A-Za-z_]\w*)\s*\((.*)\)$)");
        static const QRegularExpression integer(R"(^-?\d+$)");
        const auto assignment=assign.match(text);
        if(text=="original()" && (type==node.type || (type>=Action && node.type>=Action)))
            result={node.op,node.value};
        else if(type>=Action && text=="pass")result={"code",{}};
        else if(type>=Action && assignment.hasMatch()) {
            const auto key=assignment.captured(1),op=assignment.captured(2),rhs=assignment.captured(3);
            if(integer.match(rhs).hasMatch() && op!="-=")
                result={op=="="?"set":"add",key+"="+rhs};
            else result={"calc",key+"="+(op=="="?rhs:key+op.left(1)+"("+rhs+")")};
        } else if(type==Condition && hp.match(text).hasMatch())
            result={"healthBelow",hp.match(text).captured(1)};
        else if(type==Condition && !call.match(text).hasMatch() && text.contains(QRegularExpression("[=<>!]")))
            result={"compare",text};
        else {
            const auto match=call.match(text);
            if(!match.hasMatch())return fail("Use a node operation such as "+original(node)+".");
            result.op=match.captured(1);
            const auto arg=match.captured(2).trimmed();
            if(arg=="value")result.value=node.value;
            else if(arg.startsWith('"')) {
                const auto literal=QJsonDocument::fromJson(("["+arg+"]").toUtf8()).array();
                if(literal.size()!=1 || !literal.first().isString())return fail("Use one double-quoted string.");
                result.value=literal.first().toString();
            } else if(arg.isEmpty() || integer.match(arg).hasMatch())result.value=arg;
            else return fail("Use value, a number or a double-quoted string.");
        }
        if(!ops.contains(result.op))return fail("Unavailable operation for this node: "+result.op);
        if(type==Trigger && !namedTrigger(result.op)) {
            if(!result.value.isEmpty())return fail("This event takes no argument.");
        } else {
            const auto issue=operandIssue(result.op,result.value);
            if(!issue.isEmpty())return fail(issue);
        }
        if(map && error.isEmpty()) {
            const auto next=(*map)(type,result.op,result.value);
            if(next!=result.value) {
                // In a multi-step override another operation may also use value.
                // Keep its operand intact when localizing a callback.
                if(text=="original()" || (sourceLines.size()==1 && call.match(text).captured(2).trimmed()=="value"))
                    replacement=next;
                else {
                    auto &raw=sourceLines[line-1];
                    const auto literal=QJsonDocument(QJsonArray{next}).toJson(QJsonDocument::Compact);
                    const int start=raw.indexOf('(')+1;
                    raw.replace(start,raw.lastIndexOf(')')-start,QString::fromUtf8(literal.mid(1,literal.size()-2)));
                }
            }
        }
        return result;
    }

    Step program(const Node &node,const QString &source) {
        if(source.size()>4096)return fail("Keep node code within 4096 characters.");
        QList<Line> lines;
        int number=0;
        for(const auto &raw:source.split('\n')) {
            ++number;
            auto text=raw.trimmed();
            if(!text.isEmpty() && !text.startsWith('#'))lines.append({number,raw.front().isSpace(),text});
        }
        if(lines.isEmpty())return fail("Enter code or use Reset.");
        line=lines.first().number;
        if(lines.first().indented)return fail("Start at the left margin.");
        if(node.type<Action) {
            if(lines.size()!=1)return fail("Use one event or one condition.");
            return parse(node,node.type,lines.first().text);
        }
        if(lines.size()==1 && !lines.first().text.startsWith("if "))
            return parse(node,Action,lines.first().text);

        // A private function keeps the outer rule, its Else wire, execution
        // position and breakpoint intact. Emit helper rows after all real rows.
        const auto name="nc_"+node.id.toString(QUuid::Id128).left(16);
        if(reserved.contains(name))return fail("A function already uses "+name+".");
        reserved.insert(name);
        const auto event="function:"+name;
        int steps=0;
        for(int i=0;i<lines.size() && error.isEmpty();++i) {
            const auto &current=lines[i];
            line=current.number;
            if(++steps>32)return fail("Use at most 32 steps per node.");
            if(current.indented)return fail("Unexpected indentation.");
            Step test{"always",{}};
            const bool branch=current.text.startsWith("if ");
            if(branch) {
                if(!current.text.endsWith(':'))return fail("End the if condition with a colon.");
                test=parse(node,Condition,current.text.mid(3,current.text.size()-4).trimmed());
                if(++i>=lines.size() || !lines[i].indented)return fail("Indent one action below if.");
                line=lines[i].number;
            }
            const auto yes=parse(node,Action,lines[i].text);
            QJsonArray row{event,test.op,test.value,yes.op,yes.value};
            if(branch && i+1<lines.size() && !lines[i+1].indented && lines[i+1].text=="else:") {
                line=lines[++i].number;
                if(++i>=lines.size() || !lines[i].indented)return fail("Indent one action below else.");
                line=lines[i].number;
                const auto no=parse(node,Action,lines[i].text);
                row.append(no.op);row.append(no.value);
            }
            helpers.append(row);
        }
        return {"call",name};
    }

  public:
    explicit Compiler(GameKind kind):vocabulary(kind){}
    void operands(Node &n,const QString &body,const OperandMap &fn) {
        map=&fn;
        sourceLines=body.split('\n');
        replacement=n.value;
        program(n,body);
        if(!error.isEmpty())return;
        n.value=replacement;
        const auto updated=sourceLines.join('\n');
        if(updated!=body)n.code=updated;
    }
    QString lower(const Graph &graph,Graph &native) {
        native=graph;
        for(const auto &n:graph)if(n.op=="function" || n.op=="call")reserved.insert(n.value.section('|',0,0));
        for(int i=0;i<graph.size();++i) {
            const auto &n=graph[i];
            const auto body=graph.source(n);
            if(body.isEmpty())continue;
            line=1;
            const auto step=program(n,body);
            if(!error.isEmpty()) {
                problem=i;
                return QString("%1 · %2").arg(caption(n.op),error);
            }
            native[i].op=step.op;native[i].value=step.value;
            native[i].sharedValue={};
        }
        return {};
    }
    int problem=-1;
    const QJsonArray &extra() const {return helpers;}
};
}

void mapCode(Node &node,const QString &body,GameKind kind,const OperandMap &fn) {
    Compiler(kind).operands(node,body,fn);
}

QString compile(const Graph &graph,GameKind kind,QJsonArray &rows,int *problem) {
    Compiler compiler(kind);
    Graph native;
    rows={};
    const auto issue=compiler.lower(graph,native);
    if(!issue.isEmpty()) {
        if(problem)*problem=compiler.problem;
        return issue;
    }
    return compileNative(native,kind,rows,problem,compiler.extra());
}

QString change(Graph &graph,int index,bool shared,const QString &source,GameKind kind) {
    if(index<0 || index>=graph.size())return "Choose a node.";
    if(source.size()>4096 || (!source.isEmpty() && source.trimmed().isEmpty()))return "Enter code or use Reset.";
    auto next=graph;
    const auto key=graph[index].definitionKey();
    if(shared) {
        if(source.isEmpty())next.definitions.remove(key);
        else next.definitions.insert(key,source);
    } else next[index].code=source;
    // Check the definition even if every current instance is overridden.
    auto check=next;
    if(shared)check[index].code.clear();
    Graph native;
    const auto issue=Compiler(kind).lower(check,native);
    if(!issue.isEmpty())return issue;
    graph=std::move(next);
    return {};
}
}
