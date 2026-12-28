#pragma once
#include "tool_form.hpp"
#include <QComboBox>
#include <QDialogButtonBox>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QShortcut>
#include <QSpinBox>
#include <QVBoxLayout>
#include <functional>

// A retained Tools tab for a single value. The caller captures the original
// target and validates it again when the user chooses Apply.
namespace draft_input {
using Submit=std::function<QString(QString,int)>;
inline void show(QWidget *owner,QString title,QString label,QWidget *field,Submit submit) {
    auto *form=new ToolForm(owner);
    form->setObjectName("DraftInput");
    form->setWindowTitle(title);
    auto *layout=new QVBoxLayout(form);
    auto *prompt=new QLabel(label);
    prompt->setWordWrap(true);
    prompt->setTextFormat(Qt::PlainText);
    prompt->setBuddy(field);
    field->setAccessibleName(label);
    field->setObjectName("DraftValue");
    layout->addWidget(prompt);
    layout->addWidget(field);
    auto *error=new QLabel;
    error->setWordWrap(true);
    error->setTextFormat(Qt::PlainText);
    error->hide();
    layout->addWidget(error);
    auto *buttons=new QDialogButtonBox(QDialogButtonBox::Apply|QDialogButtonBox::Cancel);
    layout->addWidget(buttons);
    layout->addStretch();
    auto *apply=buttons->button(QDialogButtonBox::Apply);
    auto *line=qobject_cast<QLineEdit*>(field);
    auto *box=qobject_cast<QComboBox*>(field);
    auto *number=qobject_cast<QSpinBox*>(field);
    auto changed=[form]{form->setProperty("roomDraft",true);};
    if(line)QObject::connect(line,&QLineEdit::textChanged,form,changed);
    if(box)QObject::connect(box,&QComboBox::currentTextChanged,form,changed);
    if(number)QObject::connect(number,&QSpinBox::valueChanged,form,changed);
    QObject::connect(buttons,&QDialogButtonBox::rejected,form,&QDialog::reject);
    QObject::connect(apply,&QPushButton::clicked,form,[=]{
        const auto value=line?line->text().trimmed():box?box->currentText():QString();
        QPointer<ToolForm> alive(form);
        auto issue=line && value.isEmpty()?QString("Enter a value."):submit(value,box?box->currentIndex():number?number->value():0);
        if(!alive)return;
        if(issue.isEmpty())form->accept();
        else {error->setText(issue);error->show();field->setFocus();}
    });
    for(auto key:{Qt::Key_Return,Qt::Key_Enter}) {
        auto *enter=new QShortcut(key,field);
        enter->setContext(Qt::WidgetWithChildrenShortcut);
        QObject::connect(enter,&QShortcut::activated,apply,&QPushButton::click);
    }
    form->present();
    field->setFocus();
    if(line)line->selectAll();
    if(number)number->selectAll();
}
inline void text(QWidget *owner,QString title,QString label,QString initial,std::function<QString(QString)> submit) {
    show(owner,title,label,new QLineEdit(initial),[submit](QString value,int){return submit(value);});
}
inline void choice(QWidget *owner,QString title,QString label,QStringList choices,int current,Submit submit,bool editable=false) {
    auto *box=new QComboBox;
    box->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    box->setMinimumContentsLength(12);
    box->setEditable(editable);
    box->addItems(choices);
    box->setCurrentIndex(current);
    show(owner,title,label,box,submit);
}
}
