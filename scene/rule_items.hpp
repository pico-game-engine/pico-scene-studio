#pragma once
#include <QJsonArray>
#include <QStringList>

// Possible literal awards, including conditional and Else actions. An argument
// supplied to Call is a suggestion, not proof that the function awards it.
template<class Add>
void ruleItems(const QString &op,const QString &value,Add add,bool includeArguments=false) {
    if(op=="give")add(value);
    else if(op=="trade" || (op=="grant" && !value.contains("=arg.")))
        add(value.section('|',-1).section('=',0,0));
    else if(op=="loot") {
        for(const auto &item:value.split('|'))add(item);
    } else if(op=="quest" || op=="strike") {
        const auto item=op=="quest"?value.section('|',4,4):value.section('|',1).section(',',2,2);
        if(!item.isEmpty() && item!="-")add(item);
    } else if(includeArguments && op=="call") {
        for(const auto &arg:value.section('|',1,1).split(','))
            if(arg.startsWith("item@"))add(arg.mid(5));
    }
}
template<class Add>
void ruleItems(const QJsonArray &rows,Add add,bool includeArguments=false) {
    for(const auto &v:rows) {
        const auto row=v.toArray();
        for(int i=3;i+1<row.size();i+=2)
            ruleItems(row[i].toString(),row[i+1].toString(),add,includeArguments);
    }
}
