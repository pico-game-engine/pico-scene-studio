#include "rule_items.hpp"
#include "tool_form.hpp"
#include "interaction_fields.hpp"
#include "event_dialog.hpp"
#include "project.hpp"
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDirIterator>
#include <QFormLayout>
#include <QLineEdit>
#include <QSpinBox>
#include <QLabel>
#include <QUuid>

void itemChoices(QComboBox &box, const Scene &scene, const QString &value) {
    QStringList names;
    for (const auto &obj : scene.objects) names << obj.event.required << obj.event.give;
    ruleItems(scene.tiles?scene.tiles->rules:scene.rules,[&](const QString &item){names<<item;},true);
    names << scene.hud.item << value;
    names.removeAll(""); names.removeDuplicates(); names.sort(Qt::CaseInsensitive);
    box.clear(); box.setEditable(true);
    box.lineEdit()->setMaxLength(interaction_fields::capacity("give",value));
    box.addItem(""); box.addItems(names); box.setCurrentText(value);
}

void sceneChoices(QComboBox &dest, const QString &manifest, const QString &current) {
    dest.clear();
    dest.addItem("Stay here",QString());
    if (!manifest.isEmpty()) {
        QDirIterator entries(QFileInfo(manifest).absolutePath(),{"*.picoscene"},QDir::Files,QDirIterator::Subdirectories);
        while (entries.hasNext()) {
            const QString path = relativeProjectScene(manifest,entries.next());
            if (!path.isEmpty()) dest.addItem(path,path);
        }
    }
    if (!current.isEmpty() && dest.findData(current)<0) dest.addItem(current,current);
    dest.setCurrentIndex(dest.findData(current));
    if (dest.currentIndex()<0) dest.setCurrentIndex(0);
}

namespace {
void buttons(QDialog &dialog, QFormLayout &form) {
    auto *bar = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    QObject::connect(bar,&QDialogButtonBox::accepted,&dialog,&QDialog::accept);
    QObject::connect(bar,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);
    form.addRow(bar);
}
}

void editOpenTarget(QWidget *parent,const ObjectEvent &event,const Scene &scene,const Library &library,int source,std::function<void(QUuid,int)> apply) {
    auto &dialog=*new ToolForm(parent);
    dialog.setWindowTitle("Open target");
    auto &form=*new QFormLayout(&dialog);
    auto &target=dialog.control<QComboBox>();
    target.setObjectName("openTarget");
    target.addItem("None",QUuid());
    for (int i=0;i<scene.objects.size();++i) {
        if (!scene.canOpen(source,i)) continue;
        const auto &obj=scene.objects[i];
        target.addItem(QString("%1 #%2").arg(library.constFind(obj.asset)->name).arg(i+1),obj.id);
    }
    target.setCurrentIndex(qMax(0,target.findData(event.openTarget)));
    auto &duration=dialog.control<QSpinBox>();
    duration.setRange(1,300);
    duration.setSuffix(" s");
    duration.setValue(event.openSeconds);
    duration.setEnabled(target.currentIndex()>0);
    QObject::connect(&target,&QComboBox::currentIndexChanged,&duration,[&](int i){duration.setEnabled(i>0);});
    form.addRow("Target prop",&target);
    form.addRow("Open for",&duration);
    auto *hint=new QLabel(target.count()==1 ? "Add another free prop to this room first." :
        "The prop disappears and you can walk through it.\nUse the switch again to restart the timer.");
    form.addRow(hint);
    buttons(dialog,form);
    QObject::connect(&dialog,&QDialog::accepted,&dialog,[apply,&target,&duration]{
        apply(target.currentData().toUuid(),duration.value());
    });
    dialog.present();
}
