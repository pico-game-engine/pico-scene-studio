#pragma once
#include "sprite_panel.hpp"
#include <QFileDialog>
#include <QVBoxLayout>

namespace sprites {
// Use Qt's file controls inside a workspace tab. Closing the page cancels
// the request and a closed owner cannot receive a late selection.
inline void pickFile(QWidget *owner,QString title,QString filter,QString saveAs,
                     std::function<void(QString)> use) {
    // Keep an import beside the form that requested it, including a detached
    // Tools dock. Opening the Sprite Animator here would split the workspace.
    ToolShelf *shelf=nullptr;
    for(auto *w=owner;w && !shelf;w=w->parentWidget())shelf=dynamic_cast<ToolShelf*>(w);
    if(SpritePage::resume(owner,title,shelf))return;
    auto *page=new SpritePage(owner);
    page->setWindowTitle(title);
    auto *layout=new QVBoxLayout(page);
    auto *picker=new QFileDialog(page,title,{},filter);
    picker->setOption(QFileDialog::DontUseNativeDialog);
    picker->setWindowFlags(Qt::Widget);
    picker->setFileMode(saveAs.isEmpty()?QFileDialog::ExistingFile:QFileDialog::AnyFile);
    if(!saveAs.isEmpty()) {
        picker->setAcceptMode(QFileDialog::AcceptSave);
        picker->selectFile(saveAs);
        picker->setDefaultSuffix(QFileInfo(saveAs).suffix());
    }
    layout->addWidget(picker);
    QObject::connect(picker,&QFileDialog::fileSelected,page,[page,use](const QString &path){
        page->accept();use(path);
    });
    QObject::connect(picker,&QDialog::rejected,page,&QDialog::reject);
    page->openTab(title,false,shelf);
    picker->show();
}
}
