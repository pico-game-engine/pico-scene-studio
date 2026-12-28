#include "adventure_dialogue.hpp"
#include "adventure_items.hpp"
#include "adventure_motion.hpp"
#include "king_workspace.hpp"
#include "king.hpp"
#include "sprite_studio.hpp"
#include "studio_tools.hpp"
#include "tool_form.hpp"
#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QTabWidget>
#include <QShortcut>
#include <QTimer>
#include <QUuid>

namespace king::dialogue {
using Obj=QJsonObject;
using Array=QJsonArray;
namespace {
const QStringList verbs={"Custom","Look","Examine","Talk","Take","Use","Give","Combine"};
const QStringList expressions={"auto","neutral","shock","angry","worried","happy"};
const QStringList positions={"auto","top","bottom"};
bool identifier(QString s) {
    static const QRegularExpression label("^[A-Za-z][A-Za-z0-9_]{0,31}$");
    return label.match(s).hasMatch();
}
QString newId() {return "d"+QUuid::createUuid().toString(QUuid::Id128).left(16);}
bool hasOnly(const Obj &o,QStringList fields) {
    for(auto key:o.keys())if(!fields.contains(key))return false;
    return true;
}
bool inventory(QString v){return v=="Use" || v=="Give" || v=="Combine";}
bool actorExists(const Obj &room,int id) {
    if(id==0)return true;
    for(auto raw:room["cast"].toArray())if(raw.toArray().at(0)==id)return true;
    return false;
}
QString validatePage(const Obj &room,const Obj &p) {
    static const QRegularExpression ink("^#[A-Fa-f0-9]{6}$");
    if(!hasOnly(p,{"speaker","expression","position","color","portrait","key"}))
        return "Choose supported dialogue page settings.";
    if(p.contains("speaker") && !actorExists(room,p["speaker"].toInt(-1)))
        return "Choose a speaker still in the room. Reassign dialogue before removing a character.";
    if(p.contains("portrait") && !p["portrait"].isBool())return "Choose whether to show the portrait.";
    if(p.value("portrait").toBool() && !p.contains("speaker"))return "Select a speaker for this portrait.";
    if(p.contains("color") && !ink.match(p["color"].toString()).hasMatch())return "Use six hexadecimal colour digits after #.";
    if((p.contains("expression") && !expressions.contains(p["expression"].toString())) ||
       (p.contains("position") && !positions.contains(p["position"].toString())))return "Choose a speech position and expression.";
    return {};
}
}

QString speakerName(const Obj &room,int actor,bool royal) {
    if(actor<0)return "From text";
    if(actor==0)return royal?"Pip":"Player";
    if(royal)return actorLabel(false,actor,true);
    for(auto raw:room["cast"].toArray()) {
        auto row=raw.toArray();
        if(row.at(0)==actor)return row.at(3).toString("Character")+" #"+QString::number(actor-5);
    }
    return "Missing character";
}

QString validate(const Obj &room) {
    QSet<QString> ids,keys;
    for(auto raw:room["spots"].toArray()) {
        auto rules=raw.toObject()["rules"].toArray();
        QMap<QString,QString> parents;
        QSet<QString> triggers;
        for(auto rule:rules) {
            const auto row=rule.toArray();
            if(row.size()<5)continue;
            const auto m=row.at(4).toObject();
            auto id=m["id"].toString(),verb=m["verb"].toString();
            if(!hasOnly(m,{"id","verb","parent","once","fallback","repeat","pair","result","recipient","pages","cinematic"}) ||
               !identifier(id) || ids.contains(id) || !verbs.contains(verb))
                return "Use a unique dialogue ID, a supported verb and known branch settings.";
            ids.insert(id);
            if(m.contains("parent") && !identifier(m["parent"].toString()))return "Choose an existing parent action.";
            parents[id]=m["parent"].toString();
            for(auto k:{"once","fallback"})if(m.contains(k) && !m[k].isBool())return "Use on or off for branch settings.";
            const auto pages=m["pages"].toArray();
            auto text=row.at(3).toString();
            if(!m["pages"].isArray() || pages.size()!=(text.isEmpty()?0:text.count('|')+1))
                return "Keep one speaker record per line. Edit the pages in Dialogue.";
            for(auto rawPage:pages) {
                const auto p=rawPage.toObject();
                auto key=p["key"].toString();
                if(!identifier(key) || keys.contains(key))return "Choose a unique translation key per page.";
                keys.insert(key);
                auto error=validatePage(room,p);
                if(!error.isEmpty())return error;
            }
            if(m.contains("repeat")) {
                auto again=m["repeat"].toString();
                if(again.trimmed().isEmpty() || again.size()>108 || again.contains('|') ||
                   again.contains(QRegularExpression("[^ -~]")) || m["once"].toBool() || pages.isEmpty())
                    return "Use one printable repeat line with a first page and turn off Show once.";
            }
            if(inventory(verb)!=row.at(0).toString().startsWith('*'))return "Select the inventory verb and item in Dialogue.";
            if(inventory(verb)) {
                if(m.contains("parent"))return "Use inventory actions on the hotspot, outside the reply list.";
                triggers.insert(id);
            }
            if(verb=="Combine") {
                auto first=row.at(0).toString().mid(1),pair=m["pair"].toString(),result=m["result"].toString();
                if(!itemToken(pair) || !itemToken(result) || pair==first || result==first || result==pair)
                    return "Combine two different items into a third item.";
            } else if(m.contains("pair") || m.contains("result"))return "Only Combine takes a second item and result.";
            if(verb=="Give") {
                int actor=m["recipient"].toInt(-1);
                if(actor<=0 || !actorExists(room,actor))return "Choose a room character to receive the item.";
            } else if(m.contains("recipient"))return "Only Give takes a recipient.";
        }
        for(auto id:parents.keys()) {
            auto next=parents.value(id);
            QSet<QString> visited;
            while(!next.isEmpty()) {
                if(!parents.contains(next) || triggers.contains(next))return "Move or remove the replies before changing their parent action.";
                if(visited.contains(next))return "A reply cannot lead back to its own parent chain.";
                visited.insert(next);
                next=parents.value(next);
            }
        }
    }
    return {};
}

QString removeAction(Obj &room,int s,int r) {
    auto spots=room.value("spots").toArray();
    auto spot=spots.at(s).toObject();
    auto rules=spot.value("rules").toArray();
    if(r<0 || r>=rules.size())return "Choose an action in this room.";
    if(rules.size()==1)return "Keep one action or remove the hotspot.";
    rules.removeAt(r);
    spot["rules"]=rules;spots[s]=spot;
    auto draft=room;draft["spots"]=spots;
    auto issue=validateRoom(draft);
    if(!issue.isEmpty())return issue;
    const auto layout=room.value("nodeLayout").toObject();
    Obj kept;
    for(auto k:layout.keys()) {
        auto parts=k.split(':');
        if(parts.size()==4 && parts[0].toInt()==s) {
            int row=parts[1].toInt();
            if(row==r)continue;
            if(row>r)parts[1]=QString::number(row-1);
        }
        kept[parts.join(':')]=layout[k];
    }
    if(kept.isEmpty())draft.remove("nodeLayout");
    else draft["nodeLayout"]=kept;
    room=draft;
    return {};
}

// Legacy rows keep their four fields. The optional fifth field owns identity,
// branch settings and per-page presentation, never a copy of the spoken text.
Obj read(const Array &row) {
    auto fields=row.at(4).toObject();
    auto label=row.at(0).toString();
    if(label.startsWith('*'))fields["item"]=label.mid(1);
    else fields["label"]=label;
    if(!fields.contains("verb"))fields["verb"]=label.startsWith('*')?"Use":"Custom";
    auto lines=row.at(3).toString().split('|',Qt::SkipEmptyParts);
    auto pages=fields.value("pages").toArray();
    Array out;
    for(int i=0;i<lines.size();++i) {
        auto page=pages.at(i).toObject();
        page["text"]=lines[i];out.append(page);
    }
    fields["pages"]=out;
    return fields;
}
QString summary(const Obj &room,const Array &rule,bool royal) {
    if(rule.size()<5)return rule.at(3).toString();
    const auto fields=read(rule);
    QStringList lines;
    for(auto raw:fields["pages"].toArray()) {
        const auto p=raw.toObject();
        lines<<(p.contains("speaker")?speakerName(room,p["speaker"].toInt(),royal)+": ":QString())+p["text"].toString();
    }
    if(fields.contains("repeat"))lines<<"Again · "+fields["repeat"].toString();
    return lines.join('|');
}
namespace {
QString store(Array &row,Obj fields) {
    if(!fields.contains("id"))fields["id"]=newId();
    auto verb=fields.value("verb").toString("Custom");
    fields["verb"]=verb;
    auto item=fields.take("item").toString();
    auto label=fields.take("label").toString();
    if(inventory(verb)) {
        if(!itemToken(item))return "Choose an inventory item.";
        row[0]="*"+item;
    } else row[0]=label.isEmpty() && verb!="Custom"?verb:label;
    auto old=row.at(4).toObject();
    if(old.contains("id") && old.value("id")!=fields.value("id"))return "Keep the original dialogue ID.";
    if(fields.contains("pages") && !fields.value("pages").isArray())return "Supply a list of dialogue pages.";
    auto pages=fields.value("pages").toArray();
    QStringList words;
    for(int i=0;i<pages.size();++i) {
        auto p=pages.at(i).toObject();
        auto text=p.take("text").toString();
        if(text.trimmed().isEmpty() || text.contains('|'))return "Enter one nonempty line of dialogue per page.";
        if(!p.contains("key"))p["key"]=newId();
        pages[i]=p;words<<text;
    }
    fields["pages"]=pages;
    row[3]=words.join('|');
    if(row.size()==4)row.append(fields);else row[4]=fields;
    return {};
}
}
QString attach(Array &row) {return store(row,read(row));}
QString change(Obj &room,const Array &rooms,const Obj &node,const Obj &fields,bool reply) {
    auto spots=room.value("spots").toArray();
    int s=node["spot"].toInt(-1),r=node["rule"].toInt(-1);
    auto spot=spots.at(s).toObject();
    auto rules=spot.value("rules").toArray();
    auto row=rules.at(r).toArray();
    if(row.size()<4)return "Choose an action in this room.";
    auto next=fields;
    if(reply) {
        if(row.size()==4) {
            auto issue=store(row,read(row));
            if(!issue.isEmpty())return issue;
            rules[r]=row;
        }
        next["parent"]=row.at(4).toObject()["id"];
        r=rules.size();
        row=Array{"","","",""};
        rules.append(row);
    }
    if(!reply && row.at(4).toObject().contains("cinematic") && !next.contains("cinematic"))
        next["cinematic"]=row.at(4).toObject()["cinematic"];
    auto issue=store(row,next);
    if(!issue.isEmpty())return issue;
    rules[r]=row;spot["rules"]=rules;spots[s]=spot;
    auto draft=room;draft["spots"]=spots;
    issue=validateRoom(draft);
    if(issue.isEmpty())issue=checkExits(draft,rooms);
    if(issue.isEmpty())room=draft;
    return issue;
}

QString catalog(const QString &manifest,const Obj &room,const Obj &args,Obj &result) {
    const bool royal=illustrated(manifest,room);
    Array actors,lines;
    auto catalog=motionCatalog(room,royal);
    for(auto id:catalog.keys())actors.append(Obj{{"id",id.toInt()},{"name",speakerName(room,id.toInt(),royal)}});
    int s=0;
    for(auto raw:room["spots"].toArray()) {
        int r=0;
        for(auto rule:raw.toObject()["rules"].toArray()) {
            const auto record=read(rule.toArray());
            for(auto page:record["pages"].toArray()) {
                auto p=page.toObject();
                p["spot"]=s;p["rule"]=r;
                auto query=args["search"].toString();
                if(p.value("text").toString().contains(query,Qt::CaseInsensitive) ||
                   p.value("key").toString().contains(query,Qt::CaseInsensitive) ||
                   speakerName(room,p.value("speaker").toInt(-1),royal).contains(query,Qt::CaseInsensitive))lines.append(p);
            }
            if(record.contains("repeat")) {
                auto p=record["pages"].toArray().at(0).toObject();
                p["key"]=record["id"].toString()+".repeat";p["text"]=record["repeat"];
                p["spot"]=s;p["rule"]=r;
                auto query=args["search"].toString();
                if(p.value("text").toString().contains(query,Qt::CaseInsensitive) ||
                   p.value("key").toString().contains(query,Qt::CaseInsensitive) ||
                   speakerName(room,p.value("speaker").toInt(-1),royal).contains(query,Qt::CaseInsensitive))lines.append(p);
            }
            ++r;
        }
        ++s;
    }
    result={{"speakers",actors},{"lines",lines},{"verbs",Array::fromStringList(verbs)},
        {"positions",Array::fromStringList(positions)},{"expressions",Array::fromStringList(expressions)}};
    if(args.contains("page")) {
        auto page=args["page"].toObject();
        auto text=page.take("text");
        if(!text.isString())return "Supply the page text.";
        auto issue=validatePage(room,page);
        if(!issue.isEmpty())return issue;
        Obj preview,draft=room;
        issue=fontCommand(manifest,draft,{{"operation","font"},{"text",text},{"page",page}},preview);
        if(!issue.isEmpty())return issue;
        for(auto key:{"speech","previewPng","missing","font","pose"})if(preview.contains(key))result[key]=preview[key];
    }
    return {};
}
} // namespace king::dialogue

namespace king::dialogue {
class Editor final : public ToolForm {
    Obj fields,base;
    Array pages;
    QString manifest;
    QComboBox *index,*speaker,*expression,*position,*color,*verb,*item,*pair,*result,*recipient,*parent;
    QLineEdit *label,*repeat,*key;
    QCheckBox *portrait,*once,*fallback;
    QPlainTextEdit *words;
    QLabel *preview,*status;
    QFormLayout *branch;
    QTimer pending;
    int current=0;
    bool loading=true;
    QPushButton *remove;
    void load(int n) {
        loading=true;
        current=n;
        index->clear();
        for(int i=0;i<pages.size();++i)index->addItem("Page "+QString::number(i+1));
        index->setCurrentIndex(n);
        const auto p=pages.at(n).toObject();
        words->setPlainText(p["text"].toString());
        key->setText(p["key"].toString());
        speaker->setCurrentIndex(speaker->findData(p["speaker"].toInt(-1)));
        expression->setCurrentText(p["expression"].toString("auto"));
        position->setCurrentText(p["position"].toString("auto"));
        color->setCurrentText(p["color"].toString("auto"));
        portrait->setChecked(p["portrait"].toBool());
        remove->setEnabled(pages.size()>1 || !words->toPlainText().isEmpty());
        loading=false;
        pending.start();
    }
    void save() {
        auto p=pages.at(current).toObject();
        p["text"]=words->toPlainText();
        p["key"]=key->text();
        auto id=speaker->currentData().toInt();
        if(id>=0 && !p.contains("speaker")) {
            auto text=words->toPlainText();
            auto prefix=text.section(": ",0,0);
            if(text.contains(": "))for(int i=1;i<speaker->count();++i) {
                auto name=speaker->itemText(i);
                if(prefix==name || prefix==name.section(" #",0,0)) {
                    QSignalBlocker block(words);
                    words->setPlainText(text.mid(prefix.size()+2));p["text"]=words->toPlainText();break;
                }
            }
        }
        if(id>=0)p["speaker"]=id;else p.remove("speaker");
        for(auto name:{"expression","position","color","portrait"})p.remove(name);
        if(expression->currentIndex())p["expression"]=expression->currentText();
        if(position->currentIndex())p["position"]=position->currentText();
        if(color->currentText()!="auto")p["color"]=color->currentText();
        if(portrait->isChecked() || id>=0)p["portrait"]=portrait->isChecked();
        pages[current]=p;
        remove->setEnabled(pages.size()>1 || !p.value("text").toString().isEmpty());
    }
    void changed() {
        if(loading)return;
        save();setProperty("roomDraft",true);pending.start();
    }
    void refreshBranch() {
        auto v=verb->currentText();
        branch->setRowVisible(label,!inventory(v));
        branch->setRowVisible(item,inventory(v));
        branch->setRowVisible(pair,v=="Combine");
        branch->setRowVisible(result,v=="Combine");
        branch->setRowVisible(recipient,v=="Give");
        branch->setRowVisible(parent,!inventory(v) && parent->count()>1);
    }
    Obj record() {
        save();
        auto v=verb->currentText();
        Obj data{{"verb",v},{"pages",pages}};
        if(pages.size()==1 && words->toPlainText().isEmpty())data["pages"]=Array{};
        if(fields.contains("id"))data["id"]=fields.value("id");
        if(fields.contains("cinematic"))data["cinematic"]=fields.value("cinematic");
        if(inventory(v))data["item"]=item->currentText();
        else {
            data["label"]=label->text();
            if(parent->currentIndex()>0)data["parent"]=parent->currentData().toString();
        }
        if(v=="Combine"){data["pair"]=pair->currentText();data["result"]=result->currentText();}
        if(v=="Give")data["recipient"]=recipient->currentData().toInt();
        if(once->isChecked())data["once"]=true;
        if(fallback->isChecked())data["fallback"]=true;
        if(!repeat->text().isEmpty())data["repeat"]=repeat->text();
        return data;
    }
    void render() {
        if(!isVisible())return;
        auto page=pages.at(current).toObject();
        if(repeat->hasFocus() && !repeat->text().isEmpty()) {
            page=pages.first().toObject();page["text"]=repeat->text();
        }
        if(page.value("text").toString().isEmpty()) {preview->clear();status->setText("Enter a line to preview it.");return;}
        Obj out;
        auto error=catalog(manifest,base,{{"page",page}},out);
        if(!error.isEmpty()){preview->clear();status->setText(error);return;}
        auto image=sprites::decode(out["previewPng"].toString());
        preview->setPixmap(QPixmap::fromImage(image).scaledToWidth(qBound(204,width()-32,320)));
        status->setText(out["missing"].toString().isEmpty()?QString():"Missing glyphs "+out["missing"].toString());
    }
    void showEvent(QShowEvent *e) override {ToolForm::showEvent(e);pending.start();}
public:
    Editor(Workspace *owner,QString path,Obj room,Array rooms,int s,int r,bool reply,Workspace::Apply apply)
      :ToolForm(owner),base(room),manifest(path) {
        const auto spot=room.value("spots").toArray().at(s).toObject();
        const auto rules=spot["rules"].toArray();
        fields=reply?Obj{{"verb","Custom"}}:read(rules.at(r).toArray());
        setWindowTitle(reply?"Add reply":"Edit Dialogue");
        auto layout=new QVBoxLayout(this);
        auto heading=new QLabel(spot["name"].toString()+"  /  "+rules.at(r).toArray().at(0).toString());
        heading->setWordWrap(true);
        layout->addWidget(heading);
        auto tabs=new QTabWidget;
        layout->addWidget(tabs);
        auto tab=[&](QString title){
            auto widget=new QWidget;
            tabs->addTab(widget,title);
            auto form=new QFormLayout(widget);
            form->setRowWrapPolicy(QFormLayout::WrapLongRows);
            form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
            return form;
        };
        auto lines=tab("Lines");
        tabs->setObjectName("DialogueTabs");
        auto nav=new QHBoxLayout;
        nav->addWidget(index=new QComboBox,1);
        auto add=new QPushButton("Add");
        nav->addWidget(add);
        nav->addWidget(remove=new QPushButton("Remove"));
        add->setAccessibleName("Add page");remove->setAccessibleName("Remove page");
        lines->addRow(nav);
        lines->addRow(words=new QPlainTextEdit);
        words->setPlaceholderText("Speech, one page at a time");
        words->setAccessibleName("Dialogue text");
        words->setTabChangesFocus(true);
        words->setFixedHeight(68);
        lines->addRow("&Speaker",speaker=new QComboBox);
        speaker->setObjectName("DialogueSpeaker");
        speaker->addItem("From text",-1);
        lines->addRow("E&xpression",expression=new QComboBox);
        expression->addItems(expressions);
        lines->addRow("&Position",position=new QComboBox);
        position->addItems(positions);
        lines->addRow("&Colour",color=new QComboBox);
        color->setEditable(true);
        color->addItems({"auto","#ffffff","#ffda78","#aaffff","#ffc1d9"});
        lines->addRow(portrait=new QCheckBox("Show portrait"));
        branch=tab("Branch");
        branch->addRow("&Verb",verb=new QComboBox);
        for(auto v:verbs)if(!reply || !inventory(v))verb->addItem(v);
        verb->setCurrentText(fields.value("verb").toString());
        branch->addRow("&Label",label=new QLineEdit(fields.value("label").toString()));
        branch->addRow("Reply to",parent=new QComboBox);
        parent->addItem("Hotspot");
        if(!reply)for(int i=0;i<rules.size();++i) {
            auto row=rules.at(i).toArray();
            auto id=row.at(4).toObject()["id"].toString();
            if(i!=r && !id.isEmpty() && !row.at(0).toString().startsWith('*'))
                parent->addItem(row.at(0).toString()+" #"+QString::number(i+1),id);
        }
        if(fields.contains("parent"))parent->setCurrentIndex(parent->findData(fields.value("parent").toString()));
        auto items=projectItems(room,rooms);
        if(illustrated(path,room))
            for(auto token:flagNames())if(itemToken(token))items<<token;
        for(auto raw:rules)if(raw.toArray().at(0).toString().startsWith('*'))items<<raw.toArray().at(0).toString().mid(1);
        items.removeDuplicates();
        auto selector=[&](QString title,QString name) {
            auto box=new QComboBox;branch->addRow(title,box);
            box->setMinimumContentsLength(9);
            box->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
            box->setEditable(true);box->addItems(items);box->setCurrentText(fields.value(name).toString());
            return box;
        };
        item=selector("Item","item");pair=selector("With","pair");result=selector("Result","result");
        branch->addRow("Give to",recipient=new QComboBox);
        const auto royal=illustrated(path,room);
        for(auto id:motionCatalog(room,royal).keys()) {
            auto name=speakerName(room,id.toInt(),royal);
            speaker->addItem(name,id.toInt());
            if(id.toInt())recipient->addItem(name,id.toInt());
        }
        if(fields.contains("recipient"))recipient->setCurrentIndex(recipient->findData(fields.value("recipient").toInt()));
        for(auto box:{speaker,recipient,parent}) {
            box->setMinimumContentsLength(10);
            box->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        }
        branch->addRow(once=new QCheckBox("Show once"));once->setChecked(fields.value("once").toBool());
        branch->addRow(fallback=new QCheckBox("Fallback if no choices match"));
        fallback->setChecked(fields.value("fallback").toBool());
        branch->addRow("On repeat",repeat=new QLineEdit(fields.value("repeat").toString()));
        auto advanced=tab("Advanced");
        advanced->addRow("Page key",key=new QLineEdit);
        advanced->addRow("Action ID",new QLabel(fields.value("id").toString("Assigned on Apply")));
        refreshBranch();
        layout->addWidget(preview=new QLabel);
        preview->setObjectName("DialoguePreview");preview->setAlignment(Qt::AlignCenter);
        layout->addWidget(status=new QLabel);status->setWordWrap(true);
        auto buttons=new QDialogButtonBox(QDialogButtonBox::Apply|QDialogButtonBox::Cancel);
        layout->addWidget(buttons);
        auto applyButton=buttons->button(QDialogButtonBox::Apply);
        applyButton->setToolTip("Apply dialogue (Ctrl+Enter)");
        for(auto code:{Qt::Key_Return,Qt::Key_Enter}) {
            auto shortcut=new QShortcut(QKeySequence(Qt::CTRL|code),this);
            shortcut->setContext(Qt::WidgetWithChildrenShortcut);
            connect(shortcut,&QShortcut::activated,applyButton,&QPushButton::click);
        }
        pages=fields.value("pages").toArray();
        if(pages.isEmpty())pages.append(Obj{});
        for(int i=0;i<pages.size();++i) {
            auto page=pages.at(i).toObject();
            if(!page.contains("key"))page["key"]=newId();
            pages[i]=page;
        }
        connect(tabs,&QTabWidget::currentChanged,this,[this]{pending.start();});
        for(auto button:findChildren<QPushButton*>())button->setAutoDefault(false);
        pending.setSingleShot(true);pending.setInterval(140);
        connect(&pending,&QTimer::timeout,this,&Editor::render);
        connect(index,&QComboBox::currentIndexChanged,this,[this](int n){if(!loading && n>=0)load(n);});
        connect(add,&QPushButton::clicked,this,[this]{
            pages.insert(current+1,Obj{{"key",newId()}});load(current+1);changed();words->setFocus();
        });
        connect(remove,&QPushButton::clicked,this,[this]{
            pages.removeAt(current);
            if(pages.isEmpty())pages.append(Obj{{"key",newId()}});
            load(qMax(0,current-1));changed();
        });
        connect(verb,&QComboBox::currentTextChanged,this,[this](QString v){
            refreshBranch();
            if(v!="Custom" && !inventory(v) && (label->text().isEmpty() || verbs.contains(label->text())))label->setText(v);
        });
        for(auto box:{speaker,position,color,expression,verb,item,pair,result,recipient,parent})
            connect(box,&QComboBox::currentTextChanged,this,&Editor::changed);
        for(auto line:{label,repeat,key})connect(line,&QLineEdit::textChanged,this,&Editor::changed);
        for(auto check:{once,fallback,portrait})connect(check,&QCheckBox::toggled,this,&Editor::changed);
        connect(words,&QPlainTextEdit::textChanged,this,&Editor::changed);
        connect(buttons,&QDialogButtonBox::rejected,this,&QDialog::reject);
        connect(buttons->button(QDialogButtonBox::Apply),&QPushButton::clicked,this,[=]{
            pending.stop();
            auto draft=base;
            auto error=change(draft,rooms,{{"spot",s},{"rule",r}},record(),reply);
            QPointer<Editor> alive(this);
            if(error.isEmpty())error=apply(draft);
            if(!alive)return;
            if(error.isEmpty())accept();else status->setText(error);
        });
        load(0);
        if(reply){tabs->setCurrentIndex(1);label->setFocus();}else words->setFocus();
    }
};
}
namespace king {
void Workspace::editDialogue(int s,int r,bool reply) {
    auto row=room["spots"].toArray().at(s).toObject()["rules"].toArray().at(r).toArray();
    if(row.size()<4)return;
    auto id=QString("DialogueDraft_%1_%2_%3_%4_%5").arg(manifest,QString::number(room["id"].toInt())).arg(s).arg(r).arg(reply);
    if(ToolForm::resume(this,id))return;
    auto form=new dialogue::Editor(this,manifest,room,destinations,s,r,reply,[this,original=room](const QJsonObject &draft){
        if(original!=room)return QString("The room changed. Cancel and reopen the action.");
        return apply(draft);
    });
    form->setObjectName(id);form->present();
    if(!reply)form->findChild<QPlainTextEdit*>()->setFocus();
}
}
