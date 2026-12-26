#pragma once
#include "studio_hints.hpp"

inline void ObjectInspector::setupLogic() {
    behaviour=section("Behaviour","logic node editor graph rules signals state references target game settings");
    auto *summary=text();behaviour->box->addWidget(summary);
    auto *rules=button(behaviour->box,"Find in Scene rules",[this]{
        if(!current())return;
        e.nodePanel->open();
        const int node=e.nodeEditor->ruleForProp(bound);
        if(node>=0)e.nodeEditor->locateNode(node,bound);else e.nodeEditor->showSceneRules();
    });
    contextMenu(summary,[this](QMenu *menu){ruleMenu(menu);});
    contextMenu(rules,[this](QMenu *menu){ruleMenu(menu);});
    button(behaviour->box,"Node Library",[this]{e.nodePanel->open();e.nodeEditor->showLibrary();});
    button(behaviour->box,"Game Settings",[this]{e.nodePanel->open();e.nodeEditor->showSettings();});
    bindings<<[this,summary,rules]{
        if(!behaviour->available)return;
        QStringList refs;
        int n=0;
        for(auto v:e.scene.rules) {
            ++n;
            auto r=v.toArray();
            if(prop_refs::references(r,bound)) {
                QStringList actions;
                for(int j=3;j+1<r.size();j+=2)actions<<logic::caption(r[j].toString());
                refs<<QString("Rule %1 · %2").arg(n).arg(actions.join(" / "));
            }
        }
        rules->setVisible(room());
        for(int i=0;i<e.scene.objects.size();++i)
            if(e.scene.objects[i].event.openTarget==bound)refs<<"Opened by "+e.list->item(i+1)->text();
        int dest=e.scene.objectIndex(object().event.openTarget);
        if(dest>=0)refs<<"Opens "+e.list->item(dest+1)->text();
        if(e.scene.arena && object().asset=="humanoid")refs<<"Rival health and attacks use Game Settings.";
        summary->setText(refs.isEmpty()?"No linked scene rules.":refs.join('\n'));
    };

    behaviour->terms+=" state machine";
    auto *machine=components->addAction("State machine",[this]{
        if(writeRule({"machine"},"machine","idle;idle,use,active,-,0;active,use,idle,-,0"))reveal(behaviour);
    });
    auto *initial=combo(behaviour,"Initial state","InitialState",[this](QString value){
        auto definition=rule({"machine"}).value.split(';');
        definition[0]=value;
        writeRule({"machine"},"machine",definition.join(';'));
    });
    auto *editStates=button(behaviour->box,"Edit state machine",[this]{
        editBinding({"machine"});
    });
    auto *removeStates=button(behaviour->box,"Remove state machine",[this]{clearComponent("machine");});
    bindings<<[=]{
        machine->setVisible(room());
        auto b=room()?rule({"machine"}):properties::Binding{};
        bool editable=b.index>=0 && !b.ambiguous;
        machine->setEnabled(b.index<0);
        editStates->setVisible(b.index>=0);removeStates->setVisible(editable);
        initial->setVisible(editable);
        for(auto *label:initial->parentWidget()->findChildren<QLabel*>())
            if(label->buddy()==initial)label->setVisible(editable);
        if(!editable)return;
        auto transitions=b.value.split(';');
        QStringList states{transitions.takeFirst()};
        for(auto row:transitions)states<<row.section(',',0,0)<<row.section(',',2,2);
        states.removeDuplicates();initial->clear();
        for(auto state:states)initial->addItem(state,state);
    };
    movement=section("Movement and AI","speed follow chase flee patrol waypoint guard path radius distance facing wander");
    auto *mode=combo(movement,"On start","Motion",[this](QString op){
        if(rule(properties::motions).op==op)return;
        if(op.isEmpty())clearComponent("motion");
        else writeRule(properties::motions,op,actorDefault(op));
    });
    mode->addItem("None","");
    for(const auto &op:properties::motions)mode->addItem(logic::caption(op),op);
    auto *hint=text();movement->box->addWidget(hint);
    // Keep signal names and hand-drawn paths intact when a single number changes.
    for(int i=0;i<4;++i) {
        auto *label=new QLabel;
        auto *value=new QDoubleSpinBox;
        value->setKeyboardTracking(false);value->setSingleStep(.1);value->setDecimals(2);
        value->setObjectName("MotionField"+QString::number(i));
        auto *r=row(movement);r->addWidget(label);r->addWidget(value,1);
        connect(value,&QDoubleSpinBox::valueChanged,this,[this,i](double n){
            if(!current() || !room()) return;
            auto b=rule(properties::motions);
            auto route=b.value.split(';'),args=route.first().split(',');
            if(b.op.isEmpty() || i>=args.size())return;
            args[i]=QString::number(n);route[0]=args.join(',');
            writeRule(properties::motions,b.op,route.join(';'));
        });
        bindings<<[this,i,label,value]{
            if(!room())return;
            auto b=rule(properties::motions);
            QStringList fields;
            if(b.op=="guard")fields={"Distance","Field of view","Facing","Speed"};
            else if(b.op=="patrol")fields={"X offset","Z offset","Speed"};
            else if(b.op=="wander" || b.op=="chase" || b.op=="flee")fields={"Radius","Speed"};
            else if(!b.op.isEmpty() && b.op!="idle")fields={"Speed"};
            bool visible=!b.ambiguous && i<fields.size();
            label->setVisible(visible);value->setVisible(visible);
            if(!visible)return;
            label->setText(fields[i]);value->setAccessibleName(fields[i]);
            if(fields[i]=="Speed")value->setRange(b.op=="guard"?.1:.01,b.op=="guard"?20:40);
            else if(fields[i]=="Radius")value->setRange(.01,1000);
            else if(fields[i]=="Distance")value->setRange(.1,100);
            else if(fields[i]=="Field of view")value->setRange(1,360);
            else if(fields[i]=="Facing")value->setRange(-360,360);
            else value->setRange(-1000,1000);
            value->setToolTip(QString("%1 · %2 to %3").arg(fields[i]).arg(value->minimum()).arg(value->maximum()));
            value->setValue(b.value.section(';',0,0).split(',').value(i).toDouble());
        };
    }
    auto *path=button(movement->box,"Edit in Scene rules",[this]{editBinding(properties::motions);});
    auto *patrol=components->addAction("Patrol",[this]{
        if(writeRule(properties::motions,"patrol",actorDefault("patrol")))reveal(movement);
    });
    bindings<<[=]{
        patrol->setVisible(room());
        if(!room())return;
        auto b=rule(properties::motions);
        const bool hasTimeline=rule({"timeline"}).index>=0;
        patrol->setEnabled(b.index<0 && !hasTimeline);
        movement->heading->setText(b.index<0 || b.ambiguous?"Movement and AI":"Movement and AI   ·   "+logic::caption(b.op));
        mode->setCurrentIndex(b.ambiguous?-1:mode->findData(b.op));mode->setEnabled(!b.ambiguous && !hasTimeline);
        hint->setText(hasTimeline?"A startup timeline controls this prop.":b.ambiguous?"Multiple or conditional actions. Use Scene rules.":
            b.op=="guard"?"Signals · "+b.value.section(',',4,5).section(';',0,0):
            b.op=="route"?QString("%1 waypoints").arg(b.value.count(';')):"One continuous behaviour per prop.");
        path->setVisible(b.index>=0);
        path->setText(b.ambiguous?"Choose movement rule…":b.op=="guard"?"Guard patrol…":
                      b.op=="route"?"Edit waypoints…":"Edit in Scene rules");
    };
}
inline QStringList ObjectInspector::sharedSounds(int index) const {
    QStringList uses;
    if(index<0 || graph[index].sharedValue.isNull())return uses;
    for(int i=0;i<graph.size();++i) {
        if(i==index || graph[i].sharedValue!=graph[index].sharedValue)continue;
        int root=i;
        while(graph[root].input>=0)root=graph[root].input;
        const auto &when=graph[root];
        const int prop=e.scene.objectIndex(QUuid(when.value));
        const auto name=prop<0?QString():e.list->item(prop+1)->text()+" · ";
        uses<<QString("%1%2 · node %3").arg(name,logic::caption(when.op)).arg(i+1);
    }
    return uses;
}

inline void ObjectInspector::setupMedia() {
    animation=section("Animation","timeline keyframes poses loop playback fps billboard");
    auto *description=text();animation->box->addWidget(description);
    auto *timeline=button(animation->box,"Add timeline",[this]{
        if(!current() || !room())return;
        auto b=rule({"timeline"});
        if(b.index<0) {
            if(!writeRule({"timeline"},"timeline","0,0,0,0,0,1,-;1000,0,0,0,0,1,-"))return;
        }
        editBinding({"timeline"});
    });
    auto *cuts=button(animation->box,"Edit cutscene…",[this]{
        auto *menu=new QMenu(this);
        menu->setAttribute(Qt::WA_DeleteOnClose);
        ruleMenu(menu,{"cutscene"});
        if(menu->actions().size()==1){menu->actions().first()->trigger();delete menu;}
        else if(menu->isEmpty())delete menu;
        else {
            auto *focus=QApplication::focusWidget();
            menu->popup(focus?focus->mapToGlobal(focus->rect().center()):QCursor::pos());
        }
    });
    auto *remove=button(animation->box,"Remove timeline",[this]{clearComponent("timeline");});
    button(animation->box,"Asset Editor",[this]{e.toolsForRibbon.editAsset->trigger();});
    bindings<<[=]{
        if(!animation->available)return;
        auto a=e.library.constFind(object().asset);
        auto b=rule({"timeline"});
        QString label=a->billboard.isEmpty()?(a->animatedMesh?"Animated mesh":"Mesh"):
            QString("%1 poses · %2 directions · %3 fps").arg(a->poses).arg(a->directions).arg(a->fps);
        if(b.index>=0) label+=QString("\nTimeline · %1 keys").arg(b.value.count(';')+1);
        description->setText(label);
        cuts->setVisible(room() && std::any_of(graph.cbegin(),graph.cend(),[this](const auto &n){
            return n.op=="cutscene" && prop_refs::targets(n.op,n.value).contains(bound);
        }));
        timeline->setVisible(room());timeline->setText(b.index<0?"Add timeline":"Edit timeline…");
        remove->setVisible(room() && b.index>=0 && !b.ambiguous);
        timeline->setEnabled(b.index>=0 || rule(properties::motions).index<0);
    };
    audio=section("Audio","sound effect chime interaction contact collision play preview music");
    auto *chime=check(audio,"Play interaction chime","Chime",[this](bool on){editEvent([=](ObjectEvent &v){v.sound=on;});});
    auto *note=text();audio->box->addWidget(note);
    bindings<<[this,chime,note]{
        if(!freeProp())return;
        auto &ev=object().event;
        chime->setChecked(ev.sound);chime->setEnabled(!ev.trigger.isEmpty());
        note->setText(ev.trigger.isEmpty()?"Choose Touch or Interact for interaction sounds.":"Use Audio Studio to preview or compose a sound effect.");
    };
    for(const QString op:{"object","success","denied","contact"}) {
        const bool contact=op=="contact";
        const QString label=contact?"Contact FX":op=="success"?"Success FX":op=="denied"?"Denied FX":"Interaction FX";
        auto event=[this,op]{return op+":"+properties::key(object());};
        auto *edit=button(audio->box,label,[this,event,op]{
            if(!current() || !room())return;
            if(e.nodeEditor->pending() || e.nodeEditor->cuts->pending() ||
               graphRows!=e.scene.rules || graphLayout!=e.scene.nodeLayout) {
                message("Finish pending edits and reopen the effect.");return;
            }
            const auto trigger=event();
            const auto old=rule({"sound","soundIdle"},trigger);
            const auto id=bound;
            const auto token=object().editor;
            if(old.ambiguous) {
                auto *menu=new QMenu(this);menu->setAttribute(Qt::WA_DeleteOnClose);
                ruleMenu(menu,{"sound","soundIdle"},op);
                auto *button=effects.value(op);
                menu->popup(button->mapToGlobal(button->rect().center()));return;
            }
            const auto index=properties::actionIndex(graph,old.index);
            const auto target=index<0?trigger:graph[index].id.toString();
            const auto shared=sharedSounds(index);
            e.nodeEditor->editAudio({old.index<0?"pickup|95|660,880,1320":old.value,true,target},
                [this,id,trigger,old,token,target,shared](const QString &sound){
                    auto matches=[&]{
                        if(!current() || bound!=id || object().editor!=token || !room() || e.nodeEditor->pending() ||
                           graphRows!=e.scene.rules || graphLayout!=e.scene.nodeLayout)return false;
                        const auto b=rule({"sound","soundIdle"},trigger);
                        const int i=properties::actionIndex(graph,b.index);
                        return !b.ambiguous && b.index==old.index && b.value==old.value && b.op==old.op &&
                               (i<0 || (graph[i].id.toString()==target && sharedSounds(i)==shared));
                    };
                    if(!matches())return false;
                    if(!shared.isEmpty() && sound!=old.value) {
                        const auto question="Also update these linked sounds?\n"+shared.join("\n");
                        if(QMessageBox::question(this,"Shared sound",question,QMessageBox::Yes|QMessageBox::Cancel,
                                                  QMessageBox::Cancel)!=QMessageBox::Yes || !matches())return false;
                    }
                    return writeRule({"sound","soundIdle"},old.index<0?QString("sound"):old.op,sound,trigger);
                });
        });
        effects.insert(op,edit);
        audio->terms+=" "+label;
        auto *info=text();audio->box->addWidget(info);
        auto *clear=button(audio->box,"Clear",[this,op]{clearComponent(op);});
        clear->setAccessibleName("Clear "+label);
        clear->setToolTip("Remove this sound rule only. Other uses and the built-in chime stay unchanged.");
        contextMenu(edit,[this,edit,op,label,event](QMenu *menu){
            if(rule({"sound","soundIdle"},event()).ambiguous)ruleMenu(menu,{"sound","soundIdle"},op);
            else menu->addAction("Open Audio Studio · "+label,this,[this,edit,id=bound,rev=e.revision]{
                if(current() && room() && id==bound && rev==e.revision)edit->click();
            });
            removalMenu(menu,{op});
        });
        bindings<<[this,edit,clear,info,event,contact,label,op]{
            const bool available=room() && (contact || !object().event.trigger.isEmpty());
            edit->setVisible(available);clear->setVisible(false);info->hide();
            if(!available)return;
            const auto b=rule({"sound","soundIdle"},event());
            edit->setText(label+"…");
            QString details;
            if(b.ambiguous) details="Choose a rule to edit.";
            else if(b.index>=0) {
                details=b.value.section('|',0,0);
                const auto shared=sharedSounds(properties::actionIndex(graph,b.index));
                if(!shared.isEmpty())details+="\nShared with "+shared.join(", ");
            }
            info->setText(details);info->setVisible(!details.isEmpty());
            edit->setAccessibleName(label+" "+details);
            edit->setToolTip(studio_hints::operation(op)+"\n"+details);
            clear->setVisible(b.index>=0 && !b.ambiguous);
        };
    }
    button(audio->box,"Audio Studio",[this]{e.audioPanel->open();});
    components->addAction("Sound effect",[this]{reveal(audio);});
}
inline void ObjectInspector::setupDetails() {
    prefab=section("Prefab","source link overrides apply revert make unique save");
    auto *source=text();prefab->box->addWidget(source);
    button(prefab->box,"Save Prop Prefab…",[this]{e.toolsForRibbon.prefabs.first()->trigger();});
    auto *apply=button(prefab->box,"Apply to Linked Props",[this]{e.toolsForRibbon.prefabs.at(3)->trigger();});
    auto *revert=button(prefab->box,"Revert Linked Prop",[this]{e.toolsForRibbon.prefabs.at(4)->trigger();});
    auto *properties=button(prefab->box,"Linked Properties…",[this]{e.toolsForRibbon.prefabs.at(5)->trigger();});
    auto *unique=button(prefab->box,"Make unique",[this]{
        if(!current() || !e.applyNodes())return;
        auto draft=e.scene;
        int count=0;
        if(e.prepareLinked(draft,"unlink",count).isEmpty())e.applyLinked(std::move(draft));
    });
    bindings<<[=]{
        if(!freeProp())return;
        const auto &o=object();
        const auto link=QUuid(o.prefab["source"].toString());
        for(auto *w:{apply,revert,unique,properties})w->setVisible(!link.isNull());
        if(link.isNull()) {source->setText("Independent object");return;}
        const auto values=inheritedProps(o,link);
        QStringList changes;
        for(auto it=values.begin();it!=values.end();++it)if(it.value()!=o.prefab[it.key()]) changes<<it.key();
        source->setText("Linked · "+link.toString(QUuid::WithoutBraces).left(8)+"\n"+
            (changes.isEmpty()?QString("No overrides"):"Overrides · "+changes.join(", ")));
        source->setToolTip(link.toString());
    };
    performance=section("Performance","hardware budget triangles vertices texture memory instances residency streaming");
    auto *stats=text();performance->box->addWidget(stats);
    button(performance->box,"Resource budget",[this]{e.showBudget();});
    button(performance->box,"Check Game Compatibility",[this]{e.toolsForRibbon.checkDevice->trigger();});
    bindings<<[this,stats]{
        if(!single())return;
        const auto &o=object();
        auto a=e.library.constFind(o.asset);
        const SceneryPlan plan(e.scene);
        const auto count=std::count_if(e.scene.objects.cbegin(),e.scene.objects.cend(),[&](const auto &p){return p.asset==o.asset;});
        QStringList lines{QString("%1 instance(s) in this room").arg(count)};
        if(o.terrain)lines<<"Terrain · shared grid";
        else if(!a->billboard.isEmpty()) {
            lines<<QString("%1 × %1 · %2 poses").arg(a->resolution).arg(a->poses)
                 <<QString("%1 KiB per frame").arg(a->resolution*a->resolution*9./8192,0,'f',2);
        } else {
            lines<<QString("%1 triangles · %2 vertex entries").arg(a->faces.size()).arg(a->faces.size()*3)
                 <<QString("%1 KiB geometry before sharing").arg(a->faces.size()*76./1024,0,'f',2);
            if(!a->texture.isEmpty()) {
                auto img=author::readTexture(a->texture);
                lines<<QString("Texture · %1 × %2").arg(img.width()).arg(img.height());
            }
        }
        lines<<(!o.event.trigger.isEmpty() || plan.pinned.contains(o.id)?"Resident · gameplay reference":
                !plan.radius?"Streaming off":plan.pages(o,*a)?"Eligible for streaming":"Resident · asset type");
        stats->setText(lines.join('\n'));
    };
    debug=section("Debug","live state play inspector runtime position visibility collision health execution breakpoint");
    live=text();debug->box->addWidget(live);
    button(debug->box,"Play Inspector",[this]{e.playInspector->open();});
    button(debug->box,"Debug Scene",[this]{e.toolsForRibbon.debug->trigger();});
    bindings<<[this]{updateRuntime();};
}
inline void ObjectInspector::updateRuntime() {
    if(!single() || e.tileWorkspace) return;
    auto *view=e.playView();
    auto *state=view->liveState();
    if(!state) {live->setText("Start Play to inspect live values.");return;}
    const auto *actors=view->liveActors();
    QStringList lines;
    if(view->visiting()) {live->setText("Play has moved to another room.");return;}
    if(actors) {
        int i=actors->level.objectIndex(bound);
        if(i<0 || actors->destroyed.contains(bound)) {live->setText("Object is outside the active level or removed.");return;}
        const auto &o=actors->level.objects.at(i);
        lines<<QString("XYZ   %1   %2   %3").arg(o.position.x(),0,'f',2).arg(o.height,0,'f',2).arg(o.position.y(),0,'f',2);
        if(actors->motion.contains(bound))lines<<"Motion · "+logic::caption(actors->motion.value(bound).mode);
    }
    lines<<(state->hidden.contains(bound)?"Hidden":"Visible")<<(state->disabled.contains(bound)?"Disabled":"Enabled");
    if(state->room.machines.contains(bound)) lines<<"State · "+state->room.machines[bound].state;
    const auto prefix="@"+bound.toString(QUuid::WithoutBraces)+".";
    for(auto it=state->counters.cbegin();it!=state->counters.cend();++it)
        if(it.key().startsWith(prefix))lines<<it.key().mid(prefix.size())+"   "+QString::number(it.value());
    if(state->solidity.contains(bound))lines<<(state->solidity[bound]?"Solid":"Pass through");
    if(!state->recent.isEmpty()) lines<<"Latest scene event · "+state->recent.last();
    live->setText(lines.join('\n'));
}
