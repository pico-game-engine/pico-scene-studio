#include "checkpoint_review.hpp"
#include "flow_progress.hpp"
#include "game_package.hpp"
#include "mcp.hpp"
#include <QFileDialog>
#include <QFormLayout>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QToolButton>
#include <QVBoxLayout>
#include <QDir>
#include <QFile>
#include <QTemporaryFile>
#include <archive.h>
#include <archive_entry.h>
#include <memory>

namespace checkpoint {
namespace {
constexpr auto format="studio-flow-schema-1";
constexpr int slotLimit=65536;
QString hash(const QByteArray &bytes) {
    return QString::fromLatin1(QCryptographicHash::hash(bytes,QCryptographicHash::Sha256).toHex());
}

bool isId(const QJsonValue &value) {
    static const QRegularExpression id(R"(\A[a-f0-9]{64}\z)");
    return id.match(value.toString()).hasMatch();
}

bool strings(const QJsonValue &value) {
    if(!value.isArray())return false;
    for(const QJsonValue v:value.toArray())if(v.toString().isEmpty())return false;
    return true;
}

// The metadata stays in the distribution ZIP. Never extract or execute an
// earlier player to inspect it. Old packages without metadata remain unknown.
QJsonObject previous(const QString &path) {
    std::unique_ptr<archive,decltype(&archive_read_free)> zip(archive_read_new(),archive_read_free);
    if(!zip)return {};
    archive_read_support_format_zip(zip.get());
    if(archive_read_open_filename(zip.get(),QFile::encodeName(path).constData(),16384)!=ARCHIVE_OK)return {};
    archive_entry *entry=nullptr;
    for(int n=0;n<16 && archive_read_next_header(zip.get(),&entry)==ARCHIVE_OK;++n) {
        if(QByteArray(archive_entry_pathname(entry))!="GameFlow.json")continue;
        const auto size=archive_entry_size(entry);
        if(size<1 || size>4*1024*1024 || archive_entry_filetype(entry)!=AE_IFREG)return {};
        QByteArray bytes(size,Qt::Uninitialized);
        if(archive_read_data(zip.get(),bytes.data(),size)!=size)return {};
        auto old=QJsonDocument::fromJson(bytes).object();
        if(old["format"]!=format || !isId(old["id"]) || !isId(old["scope"]) ||
           !GamePackage::validAppId(old["appId"].toString()) || !old["levels"].isObject() ||
           !strings(old["rooms"]) || !strings(old["story"]))return {};
        if(old["levels"].toObject().size()>1024)return {};
        for(const auto raw:old["levels"].toObject()) {
            const auto level=raw.toObject();
            if(level["scene"].toString().isEmpty() || !level["checkpoint"].isBool() ||
               !strings(level["carry"]) || !strings(level["progress"]) ||
               !QStringList{"tiles","room","adventure"}.contains(level["engine"].toString()))return {};
        }
        return old;
    }
    return {};
}

QStringList delta(const QString &label,QJsonArray a,QJsonArray b) {
    QStringList changes;
    for(const auto entry:a)if(!b.contains(entry))changes<<label+" removed "+entry.toString();
    for(const auto entry:b)if(!a.contains(entry))changes<<label+" added "+entry.toString();
    return changes;
}

QJsonObject compare(const QString &key,const QJsonObject &old,const QJsonObject &current) {
    const auto a=old["levels"][key].toObject(),b=current["levels"][key].toObject();
    QString state="reviewable";
    QStringList why;
    if(old.isEmpty() || !a["checkpoint"].toBool()) {
        state="unknown";
        why<< (old.isEmpty()?"Previous checkpoint schema unavailable.":"No prior checkpoint at this level.");
    } else if(old["appId"]!=current["appId"] || old["scope"]!=current["scope"]) {
        state="incompatible";
        why<<"The Games entry or project identity changed.";
    } else if(!b["checkpoint"].toBool() || a["scene"]!=b["scene"] || a["engine"]!=b["engine"]) {
        state="incompatible";
        why<<"Level removed, replaced or no longer a checkpoint.";
    } else if(old["id"]==current["id"]) {
        state="compatible";
        why<<"Matching save schema.";
    } else {
        const auto before=a["carry"].toArray(),after=b["carry"].toArray();
        why<<delta("Carry",before,after)<<delta("Level",a["progress"].toArray(),b["progress"].toArray());
        for(const auto entry:before) {
            if(!after.contains(entry) ||
               (a["progress"].toArray().contains(entry) && !b["progress"].toArray().contains(entry)))
                state="incompatible";
        }
        if(why.isEmpty())why<<"Save version changed. Level and carried names match.";
        if(state=="reviewable")why<<"Review gameplay changes before copying progress.";
    }
    return {{"node",key},{"scene",a.isEmpty()?b["scene"]:a["scene"]},{"status",state},
            {"reasons",QJsonArray::fromStringList(why)}};
}

// Mirror the nine-field entry record in flow_app.py. A migration can change
// only its schema ID. Reject a record if the new level would drop a value.
QString validateSlot(const QJsonArray &slot,const QJsonObject &schema) {
    if(slot.size()!=9 || !isId(slot[0]) || slot[1].toString().isEmpty() || !slot[2].isString() ||
       !strings(slot[3]) || !slot[4].isObject() || !strings(slot[5]) || !slot[6].isObject() ||
       !slot[7].isObject() || !slot[8].isString())return "Invalid checkpoint record.";
    const auto level=schema["levels"][slot[1].toString()].toObject();
    if(!level["checkpoint"].toBool())return "Missing checkpoint level.";
    if(!slot[2].toString().isEmpty() && !schema["rooms"].toArray().contains(slot[2]))
        return "Previous level missing · "+slot[2].toString();
    const auto carry=level["carry"].toArray();
    QStringList used;
    for(const auto flag:slot[5].toArray())used<<"flag:"+flag.toString();
    for(int i:{4,6,7}) {
        const auto fields=slot[i].toObject();
        for(auto it=fields.begin();it!=fields.end();++it) {
            const auto key=it.key();
            const auto v=it.value();
            if(i==7) {
                if(!v.isString() || !slot[4].toObject().contains("$"+key))return "Invalid quest · "+key;
                used<<"quest:"+key;
            } else {
                if(!v.isDouble() || v.toDouble()!=v.toInteger() ||
                   (i==6 && (v.toInteger()<1 || v.toInteger()>999999)))return "Invalid quantity · "+key;
                used<<(i==6?"item:"+key:key.startsWith('$')?"quest:"+key.mid(1):"counter:"+key);
            }
        }
    }
    if(!slot[8].toString().isEmpty() && !slot[7].toObject().contains(slot[8].toString()))
        return "Missing tracked quest.";
    if(!used.isEmpty() && (slot[2].toString().isEmpty() || slot[2]==level["scene"]))
        return "Missing source for carried progress.";
    for(const auto &entry:used)if(!carry.contains(entry))return "Unsupported carry · "+entry;
    return {};
}

QString publish(const QString &path,const QByteArray &bytes) {
    // Same-directory rename publishes a complete new copy only. Never
    // replace a live slot, a backup or a file created since the preview.
    QTemporaryFile temp(path+".XXXXXX");
    if(!temp.open() || temp.write(bytes)!=bytes.size() || !temp.flush() ||
       !temp.seek(0) || temp.readAll()!=bytes)return "Cannot verify the temporary copy.";
    temp.close();
    if(!temp.rename(path))return "Could not publish a new copy. Check the destination.";
    temp.setAutoRemove(false);
    return {};
}
}

QJsonObject schema(const PlayWorld &world) {
    QJsonObject levels;
    QStringList story;
    for(auto it=world.flow.begin();it!=world.flow.end();++it) {
        const auto node=it.value().toObject();
        if(node["kind"]!="level")continue;
        const auto scene=node["scene"].toString();
        auto info=flow::describe(world.rooms.value(scene));
        info.remove("doors");
        info["scene"]=scene;
        info["checkpoint"]=node["checkpoint"].toBool();
        QStringList carry;
        for(auto part:node["carry"].toString().split(',',Qt::SkipEmptyParts))carry<<part.trimmed();
        carry.sort();
        info["carry"]=QJsonArray::fromStringList(carry);
        if(info["engine"]=="adventure")
            for(auto entry:info["progress"].toArray())story<<entry.toString().section(':',1);
        levels[it.key()]=info;
    }
    story.removeDuplicates();
    story.sort();
    return {{"format",format},{"id",QString::fromLatin1(flow::progressId(world))},
            {"scope",hash(world.flow["start"]["scope"].toString().toUtf8())},
            {"rooms",QJsonArray::fromStringList(world.rooms.keys())},
            {"story",QJsonArray::fromStringList(story)},{"levels",levels}};
}

QJsonObject review(const QString &app,const QJsonObject &schema,const QJsonObject &request,const QString &root) {
    using studio_mcp::error;
    if(!GamePackage::validAppId(app) || schema.isEmpty())return error("Open a Game Flow project with a valid app ID.");
    auto current=schema;
    current["appId"]=app;
    auto resolve=[&](QString key) {
        const auto input=request[key].toString();
        if(input.isEmpty())return QString();
        return root.isEmpty()?QFileInfo(input).absoluteFilePath():studio_mcp::path(root,input);
    };
    const auto zip=resolve("previousPackage"),source=resolve("checkpoint"),dest=resolve("destination");
    const bool confirm=request["confirm"].toBool();
    if(confirm && request["preview"].toBool())return error("Choose preview or confirm.");
    if(request.contains("previousPackage") && (!zip.endsWith(".zip",Qt::CaseInsensitive) || !QFileInfo(zip).isFile()))
        return error("Choose an existing previous ZIP.");
    if(request.contains("checkpoint") && (!source.endsWith(".flow.sav") || !QFileInfo(source).isFile()))
        return error("Choose an existing .flow.sav file.");
    if(request.contains("destination") && (!dest.endsWith(".flow.sav") || QFileInfo::exists(dest) ||
        QFileInfo(dest).isSymLink() || QFileInfo::exists(dest+".bak") || QFileInfo::exists(dest+".tmp")))
        return error("Choose a new .flow.sav path with no temporary or backup slot.");
    auto old=zip.isEmpty()?QJsonObject():previous(zip);
    QByteArray bytes;
    QJsonArray slot;
    if(!source.isEmpty()) {
        QFile file(source);
        if(!file.open(QIODevice::ReadOnly))return error("Cannot read the checkpoint.");
        bytes=file.read(slotLimit+1);
        if(bytes.size()>slotLimit)return error("The checkpoint exceeds 64 KiB.");
        slot=QJsonDocument::fromJson(bytes).array();
        if(zip.isEmpty() && slot.at(0)==current["id"])old=current;
    }
    const auto previousLevels=old.value("levels").toObject();
    auto keys=previousLevels.keys()+current["levels"].toObject().keys();
    keys.removeDuplicates();
    keys.sort();
    QJsonArray rows;
    QJsonObject selected;
    QStringList changes;
    if(!old.isEmpty())changes=delta("Level",old["rooms"].toArray(),current["rooms"].toArray());
    for(const auto &key:keys) {
        const auto a=previousLevels.value(key),b=current["levels"][key];
        if(!old.isEmpty()) {
            changes<<delta(key+" progress",a["progress"].toArray(),b["progress"].toArray())
                   <<delta(key+" carry",a["carry"].toArray(),b["carry"].toArray());
        }
        if(!a["checkpoint"].toBool() && !b["checkpoint"].toBool())continue;
        const auto row=compare(key,old,current);
        rows.append(row);
        if(key==slot.at(1).toString())selected=row;
    }
    QString status="unknown",reason;
    if(!source.isEmpty()) {
        if(!isId(slot.at(0)))reason="Unrecognized checkpoint format.";
        else if(slot.at(0)!=old["id"])reason="Choose the package that created this save.";
        else {
            reason=validateSlot(slot,old);
            if(reason.isEmpty()) {
                status=selected["status"].toString("incompatible");
                reason=validateSlot(slot,current);
                if(reason.isEmpty() && status=="reviewable") {
                    for(auto flag:slot.at(3).toArray())
                        if(!old["story"].toArray().contains(flag) || !current["story"].toArray().contains(flag))
                            reason="Unverified story flag or item · "+flag.toString();
                }
                if(!reason.isEmpty())status="incompatible";
                else if(status=="incompatible")reason=selected["reasons"].toArray().at(0).toString();
            } else status="incompatible";
        }
    }
    const bool ready=status=="reviewable" && !dest.isEmpty();
    QJsonObject out{{"appId",app},{"schema",current},{"previousId",old["id"]},{"checkpoints",rows},
                    {"changes",QJsonArray::fromStringList(changes)},{"status",status},{"reason",reason},
                    {"node",slot.at(1).toString()},{"canWrite",ready},{"written",false}};
    if(!ready)return confirm?error("Only a reviewed, eligible checkpoint can be copied."):out;
    const auto digest=hash(QJsonDocument(QJsonArray{current,old,zip,source,hash(bytes),dest}).toJson(QJsonDocument::Compact));
    out["reviewDigest"]=digest;
    out["destination"]=dest;
    if(!confirm)return out;
    if(request["reviewDigest"]!=digest)return error("The review changed. Preview this checkpoint and destination again.");
    // Preserve the original JSON representation, including integer precision.
    const auto offset=bytes.indexOf(slot.at(0).toString().toLatin1());
    if(offset<0)return error("Unsupported schema ID encoding.");
    bytes.replace(offset,64,current["id"].toString().toLatin1());
    slot[0]=current["id"];
    if(QJsonDocument::fromJson(bytes).array()!=slot)return error("Could not verify the migrated checkpoint.");
    const auto issue=publish(dest,bytes);
    if(!issue.isEmpty())return error(issue);
    out["written"]=true;
    out["canWrite"]=false;
    return out;
}
QWidget *panel(QWidget *parent,std::function<QJsonObject(const QJsonObject &)> run) {
    auto *box=new QWidget(parent);
    auto *layout=new QVBoxLayout(box);
    layout->setContentsMargins(0,0,0,0);
    auto *toggle=new QToolButton;
    toggle->setObjectName("CheckpointReview");
    toggle->setText("Review checkpoints");
    toggle->setCheckable(true);
    toggle->setToolTip("Compare an earlier ZIP with the open Game Flow. Preview never writes a save.");
    layout->addWidget(toggle);
    auto *body=new QWidget;
    auto *stack=new QVBoxLayout(body);
    stack->setContentsMargins(0,0,0,0);
    auto *form=new QFormLayout;
    stack->addLayout(form);
    form->setContentsMargins(0,0,0,0);
    form->setRowWrapPolicy(QFormLayout::WrapLongRows);
    auto field=[&](QString label,QString name,QString hint) {
        auto *line=new QLineEdit;
        line->setAccessibleName(label);
        line->setObjectName(name);
        line->setPlaceholderText(hint);
        line->setToolTip(hint);
        auto *row=new QHBoxLayout;
        row->addWidget(line,1);
        auto *browse=new QToolButton;
        browse->setText("…");
        browse->setAccessibleName("Browse for "+label);
        browse->setToolTip(browse->accessibleName());
        row->addWidget(browse);
        form->addRow(label,row);
        QObject::connect(browse,&QToolButton::clicked,line,[=] {
            auto path=name=="CheckpointDestination"?
                QFileDialog::getSaveFileName(box,"New checkpoint copy",line->text(),"Checkpoint (*.flow.sav)",nullptr,QFileDialog::DontConfirmOverwrite):
                QFileDialog::getOpenFileName(box,label,line->text(),name=="CheckpointPackage"?"Game package (*.zip)":"Checkpoint (*.flow.sav)");
            if(!path.isEmpty())line->setText(path);
        });
        return line;
    };
    auto *zip=field("Previous ZIP","CheckpointPackage","Package that created the save");
    auto *source=field("Checkpoint","CheckpointSource","Optional .flow.sav file");
    auto *dest=field("New copy","CheckpointDestination","Unused .flow.sav path for migration");
    auto *report=new QPlainTextEdit;
    report->setObjectName("CheckpointReport");
    report->setAccessibleName("Checkpoint compatibility");
    report->setReadOnly(true);
    report->setPlaceholderText("Choose an earlier package and preview changes. The original save stays untouched.");
    report->setMinimumHeight(110);
    report->setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Ignored);
    report->setTabChangesFocus(true);
    stack->addWidget(report,1);
    auto *buttons=new QHBoxLayout;
    auto button=[&](QString name,QString label) {
        auto *action=new QPushButton(label);
        action->setObjectName(name);
        action->setAutoDefault(false);
        buttons->addWidget(action);
        return action;
    };
    auto *preview=button("CheckpointPreview","Preview");
    auto *write=button("CheckpointWrite","Write copy");
    write->setToolTip("Write a new file with the reviewed save version. Existing files are never replaced.");
    auto *cancel=button("CheckpointCancel","Cancel");
    stack->addLayout(buttons);
    layout->addWidget(body,1);
    body->hide();
    QObject::connect(toggle,&QToolButton::toggled,body,[=](bool visible) {
        body->setVisible(visible);
        if(visible)zip->setFocus();
    });
    write->setEnabled(false);
    for(auto *line:{zip,source,dest})
        QObject::connect(line,&QLineEdit::textChanged,box,[=] {
            report->clear();
            write->setEnabled(false);
            write->setProperty("digest",QVariant());
        });
    QObject::connect(cancel,&QPushButton::clicked,box,[=] {
        zip->clear();source->clear();dest->clear();report->clear();
        toggle->setChecked(false);
        toggle->setFocus();
    });
    auto review=[=](bool confirm) {
        QJsonObject args;
        if(!zip->text().isEmpty())args["previousPackage"]=zip->text();
        if(!source->text().isEmpty())args["checkpoint"]=source->text();
        if(!dest->text().isEmpty())args["destination"]=dest->text();
        if(confirm) {
            args["confirm"]=true;
            args["reviewDigest"]=write->property("digest").toString();
        }
        const auto result=run(args);
        write->setEnabled(result["canWrite"].toBool());
        write->setProperty("digest",result["reviewDigest"].toString());
        if(result.contains("error"))return report->setPlainText(result["error"].toString());
        QStringList text{result["appId"].toString()};
        const auto key=result["node"].toString();
        const auto scene=result["schema"]["levels"][key]["scene"].toString();
        if(result["written"].toBool())text.prepend("Saved a new copy · "+result["destination"].toString());
        else if(!source->text().isEmpty())text<<("Save · "+key+" · "+scene+" · "+result["status"].toString());
        if(!result["reason"].toString().isEmpty())text<<result["reason"].toString();
        if(write->isEnabled())text<<"Review changes before writing a separate copy.";
        else if(result["status"]=="reviewable" && !result["written"].toBool())
            text<<"Choose a new copy path and preview again.";
        const auto rows=result["checkpoints"].toArray();
        QStringList notes;
        for(const QJsonValue row:rows) {
            text<<row["node"].toString()+" · "+row["scene"].toString()+" · "+row["status"].toString();
            for(const auto reason:row["reasons"].toArray()) {
                const auto message=reason.toString();
                if(message.startsWith("Carry ") || message.startsWith("Level added ") || message.startsWith("Level removed "))continue;
                if(!notes.contains(message))notes<<message;
            }
        }
        text<<notes;
        for(auto change:result["changes"].toArray())text<<change.toString();
        if(result["checkpoints"].toArray().isEmpty())text<<"No checkpoint levels to compare.";
        report->setPlainText(text.join('\n'));
    };
    QObject::connect(preview,&QPushButton::clicked,box,[=]{review(false);});
    QObject::connect(write,&QPushButton::clicked,box,[=]{review(true);});
    return box;
}
}
