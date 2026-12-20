#pragma once
#include <QRegularExpression>
#include <QMap>
#include <algorithm>

// Integer grammar only. Limit nesting and saturate each operation, including
// intermediate products, identically on the desktop and MicroPython.
class CounterExpression {
    QString text;
    const QMap<QString,int> &values;
    QString prefix;
    const QMap<QString,int> *parameters;
    int pos=0;
    bool valid=true;
    bool take(QChar c) {
        while(pos<text.size() && text[pos]==' ') ++pos;
        if(pos==text.size() || text[pos]!=c) return false;
        ++pos;
        return true;
    }
    int parse(int priority=0,int depth=0) {
        if(depth>10) { valid=false;return 0; }
        int value=0;
        if(take('-')) value=-parse(3,depth+1);
        else if(take('(')) {
            value=parse(0,depth+1);
            if(!take(')')) valid=false;
        } else {
            static const QRegularExpression token(R"((?:(?:local|self|arg)\.)?[a-zA-Z_][a-zA-Z_0-9]{0,19}|[0-9]{1,6})");
            const auto part=token.match(text,pos,QRegularExpression::NormalMatch,QRegularExpression::AnchorAtOffsetMatchOption);
            if(!part.hasMatch()) {valid=false;return 0;}
            pos=part.capturedEnd();
            const auto name=part.captured();
            if(name.startsWith("arg.")) value=parameters ? parameters->value(name.mid(4)) : 0;
            else value=name[0].isDigit() ? name.toInt() : values.value(name.startsWith("self.") ? prefix+name.mid(5) : name);
        }
        while(valid) {
            QChar op;
            if(priority<2 && (take('*') || take('/') || take('%'))) op=text[pos-1];
            else if(priority<1 && (take('+') || take('-'))) op=text[pos-1];
            else break;
            const int b=parse(op=='+' || op=='-' ? 1 : 2,depth+1);
            if(op=='*') value=int(std::clamp<qint64>(qint64(value)*b,-999999,999999));
            else if(op=='+' || op=='-') value=std::clamp(value+(op=='+' ? b : -b),-999999,999999);
            else value=!b ? 0 : op=='/' ? value/b : value%b;
        }
        return value;
    }
public:
    CounterExpression(QString input,const QMap<QString,int> &counts,QString self="self.",const QMap<QString,int> *args=nullptr):text(input.trimmed()),values(counts),prefix(self),parameters(args){}
    bool evaluate(bool compare,int &result) {
        if(text.size()>96) return false;
        int a=parse();
        result=a;
        if(compare) {
            if(pos>=text.size() || !QString("<>!=").contains(text[pos])) return false;
            auto op=text[pos++];
            const bool eq=pos<text.size() && text[pos]=='=';
            if(eq) ++pos;
            else if(op=='=' || op=='!') return false;
            int b=parse();
            result=op=='!' ? a!=b : (eq && a==b) || (op=='<' && a<b) || (op=='>' && a>b);
        }
        return valid && pos==text.size();
    }
};
