#include <QPointer>
#include "studio_hints.hpp"
#include <QAbstractButton>
#include <QAbstractItemView>
#include <QAbstractSpinBox>
#include <QAction>
#include <QApplication>
#include <QBoxLayout>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMenuBar>
#include <QPlainTextEdit>
#include <QProgressBar>
#include <QRegularExpression>
#include <QScrollBar>
#include <QSlider>
#include <QSpinBox>
#include <QSplitterHandle>
#include <QTabBar>
#include <QTextEdit>
#include <QToolButton>
#include <QToolTip>

namespace studio_hints {
QString operation(const QString &op) {
    static const QHash<QString,QString> tips{
#include "node_hints.inc"
    };
    return tips.value(op);
}
QString flow(const QString &kind) {
    if(kind=="branch")return "Check the last level’s variables, flags or inventory and follow True or False.";
    if(kind=="music")return "Loop music across screens until Stop Music, a Level or Exit.";
    if(kind=="sound")return "Play the sound once, then follow Next.";
    if(kind=="save")return "Save the next Level entrance in this slot. Enable Save checkpoint on entry on that Level.";
    if(kind=="load")return "Resume the saved Level. Connect the fallback for a missing or incompatible save.";
    if(kind=="deleteSave")return "Remove only the named Game Flow save. Connect a confirmation menu first.";
    if(kind=="setSetting")return "Save a switch (music, sound, lowPower) or custom integer across launches.";
    if(kind=="settingIs")return "Follow True if the saved setting equals this number. Missing custom settings read as zero.";
    if(kind=="deleteSetting")return "Reset only this game setting to its default.";
    if(kind=="stopMusic")return "Silence screen music and continue immediately.";
    static const QHash<QString,QString> tips{
        {"start","The game begins here. Connect Next to the first screen or level."},
        {"level","Play the linked scene. Route Completed and Failed to the next screens."},
        {"menu","Show menu choices. Connect each choice to its own destination."},
        {"splash","Show an opening image or title before continuing."},
        {"credits","Show credits, then continue along Next."},
        {"over","Offer choices at the end of a game, such as retry or return to the menu."},
        {"fade","Display a timed transition before continuing."},
        {"exit","Leave the running game."}
    };
    return tips.value(kind);
}

namespace {
QString clean(QString s) {
    s=s.section('\t',0,0).trimmed();
    s.replace("&&",QChar(0x1f)).remove('&').replace(QChar(0x1f),'&');
    for(auto suffix:{" ↗"," ▾","…",":"}) if(s.endsWith(suffix))s.chop(QString(suffix).size());
    return s.trimmed();
}
QString hint(const QString &key) {
    static const QHash<QString,QString> tips{
#include "command_hints.inc"
        {"Input Manager","Map game actions to desktop keys and Picoware buttons for Input pressed, held and released."},
        {"Project Settings","Edit the game title, version, author, display and target board."},
        {"Project Browser","Browse saved scenes and choose the opening scene."},
        {"Project Assets","Inspect project files, dependencies and unused assets."},
        {"New Game","Create an empty 3D scene, tile map or point and click adventure."},
        {"Examples","Browse sample games and create an independent, editable copy."},
        {"Project Dashboard","Review progress, connected levels and the hardware budget. Open a workflow stage to continue."},
        {"New level","Create a scene in this project. Connect it in Game Flow to include it in the game."},
        {"Duplicate level","Save a separate copy of the active level in the project’s scenes folder."},
        {"Save","Write the current document and apply valid node changes."},
        {"Save as","Write a copy under a different name or location."},
        {"Undo","Reverse the most recent edit in the active editor."},
        {"Redo","Restore the last edit you undid."},
        {"Scene Objects","Select the player start or objects in the current scene."},
        {"Object Properties","Inspect the selection and edit its transform, interactions, collision, motion and sound."},
        {"Properties","Inspect or change settings for the current selection."},
        {"Object Nodes","Edit how the selected prop responds to touch or interaction."},
        {"Scene rules","Connect triggers to conditions and actions for this scene."},
        {"Node Editor","Open the visual editor for scene rules, object interactions and Game Flow."},
        {"Node Library","Find reusable presets and saved groups to add to your graph."},
        {"Game Flow","Connect the opening screen, levels, endings and menu choices."},
        {"Game Settings","Edit gameplay options for this type of scene."},
        {"World Map","Review room connections, doors and player starts."},
        {"Add Node","Choose a trigger, condition, action or Else branch to add to the graph."},
        {"Add Rule","Create a starter rule that you can edit and connect."},
        {"Trigger","Choose the event that starts this rule."},
        {"Condition","Choose a test to decide whether to run the connected actions."},
        {"Action","Choose what happens when the rule passes."},
        {"Else","Choose what happens when the condition fails."},
        {"Edit Node","Change the selected operation or its settings."},
        {"Duplicate Nodes","Copy the selected nodes and their internal connections."},
        {"Delete Nodes","Remove the selected nodes and their connections."},
        {"Save Group","Save a reusable copy in the Node Library. Later changes to an inserted copy stay in its graph."},
        {"Check rules","Check the draft graph for missing connections and invalid values."},
        {"Add Connected","Add a compatible node beside the selected one and connect it."},
        {"Frame All","Fit all nodes in the current view."},
        {"Frame","Center the selection in the view."},
        {"Apply","Validate the current changes and apply them to the document."},
        {"Revert","Discard pending changes and reload the last applied values."},
        {"UI Designer","Lay out the game’s HUD, panels and controls on the target screen."},
        {"Audio Studio","Compose and preview a melody or sound effect for a gameplay rule."},
        {"Music","Edit a repeating melody on the piano roll."},
        {"Sound FX","Draw a short pitch curve for a one-shot effect."},
        {"Track Library","Choose a saved pattern to load into the composer."},
        {"Frequency","Set the selected step’s pitch in hertz. Zero adds a rest."},
        {"Steps","Change the pattern length. Each step holds a single pitch or a rest."},
        {"StepMs","Set how long each note or rest lasts, in milliseconds."},
        {"StopClip","Stop the preview without clearing the notes or changing the game rules."},
        {"LoopClip","Repeat this preview until you press Stop. This setting only affects the composer."},
        {"Rest","Silence the selected step without changing the timing."},
        {"Mutate","Randomly change a few steps in this pattern."},
        {"LockRests","Keep the current rest positions when generating a variation."},
        {"LockPitch","Keep the pitches of surviving notes while varying the rest positions."},
        {"Export WAV","Render the pattern to a WAV file for listening outside Studio."},
        {"CancelNode","Return to the node without applying the edited track."},
        {"BPM","Set the tempo in beats per minute. Studio converts it to a whole number of milliseconds per step."},
        {"Use track","Apply this pattern to the linked audio rule and return to the graph."},
        {"Add on start","Create a Game starts rule that loops this music."},
        {"Add on pickup","Create an Item picked up rule that plays this effect."},
        {"Add on hit","Play this effect when a shot hits an arena rival."},
        {"Play Scene","Play the current scene directly, without starting at the title screen."},
        {"Play Game","Start the project from Game Flow or its opening scene."},
        {"Debug Scene","Play this scene with the Play Inspector open."},
        {"Play Inspector","Inspect counters, inventory and recent events while playing."},
        {"Check Game Compatibility","Build in memory and review the report without installing anything."},
        {"Check Game","Check whether this game can be built for the target."},
        {"Package Game","Export a player ZIP containing the game and instructions."},
        {"Archive Project","Save an editable backup of the project and its assets."},
        {"Build Output","Review the most recent build result and open the output folder."},
        {"Resource budget","Estimate startup memory use and review expensive resources."},
        {"Design","Select, move and configure objects in the scene."},
        {"Insert","Place assets, prefabs and other content in the scene."},
        {"Gameplay","Open the graph, audio and interface tools or test your game."},
        {"Terrain","Shape the ground and edit the selected terrain."},
        {"City","Create and edit roads, lots and buildings."},
        {"View","Choose a viewport, panel or workspace layout."},
        {"Build","Check compatibility and export or install the game."},
        {"Transform","Edit position, orientation and scale. Right-click a number for copy, paste and reset."},
        {"Identity","Edit tags and layer names. Editor visibility and locks do not change gameplay."},
        {"Appearance","Change the asset or its initial in-game visibility and interaction state."},
        {"Interaction","Choose the trigger, requirements, reward and destination for this prop."},
        {"Collision","Configure blocking, shape, layer and mask. View custom boxes in 2D Layout."},
        {"Behaviour","Find scene rules linked to this object and edit its state machine."},
        {"Movement and AI","Choose one starting movement and tune speed, patrol or detection."},
        {"Animation","Inspect animation data and open the prop’s timeline."},
        {"Audio","Set the built-in chime or assign a custom interaction or contact effect."},
        {"Prefab","Inspect inherited values and apply, revert or detach linked changes."},
        {"Performance","Review instances, geometry cost and streaming eligibility for this prop."},
        {"Debug","Watch live values and inspect events during Play."},
        {"InstanceName","Name this instance in Scene Objects without renaming its shared asset."},
        {"PropertySearch","Filter sections by setting or topic, such as collision, sound or scale. Clear to restore the previous folds."},
        {"PropertyTags","Label this selection with comma-separated editor tags."},
        {"PropertyLayer","Group selected objects under an editor label. Collision layers are separate."},
        {"PropertyAsset","Replace the selected model while keeping its placement and interaction."},
        {"PropertyVisible","Set whether the prop is visible at game start. Hiding it in the editor is separate."},
        {"PropertyEnabled","Set whether the prop can be interacted with at game start."},
        {"PropertyTrigger","Touch activates automatically. Interact requires the player to use the prop. None removes the object event."},
        {"PropertyPrompt","Text shown when the player is close enough to interact."},
        {"PropertyRequired","Require this item before the prop grants a reward or changes rooms."},
        {"PropertyGive","Give the player this item after the interaction succeeds."},
        {"PropertyMessage","Show this message when the interaction succeeds."},
        {"PropertyOtherwise","Show this message when the player lacks the required item."},
        {"PropertyDestination","Choose a saved scene to enter after success. Clear Finish game and Open target first."},
        {"PropertyTarget","Choose the prop that will open temporarily. Use Stay here and clear Finish game first."},
        {"PropertyOpenSeconds","How long the target stays open, in seconds."},
        {"PropertyOnce","Allow this event to succeed only once."},
        {"PropertyRemove","Hide this prop after a successful activation."},
        {"PropertyFinish","Complete this level when the event succeeds. Clear the destination and open target first."},
        {"PropertyBlocking","Automatic follows the object’s default. Pass through lets the player cross it."},
        {"PropertyShape","Use the model or a custom solid, sensor or platform box."},
        {"PropertyShowBox","Draw the selected custom collision footprint on the 2D map."},
        {"PropertyMotion","Choose the continuous behaviour applied when the room starts."},
        {"PropertyInitialState","Choose the prop’s starting state from those defined in its state machine."},
        {"PropertyLinkScale","Preserve the current proportions when you edit a scale field."},
        {"PropertyChime","Play the built-in tone after the interaction succeeds."},
        {"Fit box to model","Fit a centered collision box around the model at its current rotation and scale."},
        {"BoxLayer","Choose which collision layers this box belongs to."},
        {"BoxMask","Choose which layers this box can contact. Bit 1 includes the player."},
        {"Interaction FX","Compose an effect for an attempt to use this prop. It can play before the item check."},
        {"Contact FX","Compose a sound for player contact with this prop."},
        {"Copy pose","Copy the active object’s position, rotation and scale."},
        {"Paste pose","Apply the copied transform to the active object."},
        {"Make unique","Detach this instance from its linked prefab while keeping its current values."},
        {"Hardware budget","Compare estimated startup memory with the reference budget."},
        {"Asset Editor","Edit the selected asset or create one for the library."},
        {"Asset Library","Search models, sprites and terrain to place in the scene."},
        {"Add Asset","Open the library and choose an asset to place."},
        {"AssetCanvas","Select and edit the active asset. Use the current tool to change its geometry or artwork."},
        {"ScreenArtwork","Edit the screen artwork with the selected tool."},
        {"Search","Find matching commands or entries. Clear the field to see all results."},
        {"Reset","Restore default values for the selected settings."},
        {"Duplicate","Create a separate copy of the current selection."},
        {"Delete","Remove the current selection."},
        {"Locate","Find the selected prop’s source asset in the library."},
        {"Transform Group","Rotate or scale the selected props together around a shared pivot."},
        {"Add Component","Attach a preset, collision box, movement, state machine or sound to this prop."}
    };
    if(key.startsWith("Dock ") && key!="Dock panel")
        return "Attach the panel to the "+key.mid(5).toLower()+" edge. Drag the divider to resize it.";
    return tips.value(key);
}
// A command such as New, Frame or Presets has different effects in the
// asset workspace. QAction parents also identify the scope of menu entries.
QString commandHint(const QObject *origin,QString label) {
    auto key=label.section(" · ",0,0).trimmed();
    for(auto *owner=origin;owner;owner=owner->parent()) {
        if(owner->objectName()!="AssetWorkspace")continue;
        static const QHash<QString,QString> assets{
#include "asset_hints.inc"
        };
        if(assets.contains(key))return assets.value(key);
        if(key.startsWith('#') && key.size()==7)return "Use this color for painting faces or pixels.";
        break;
    }
    static const QRegularExpression distance("^([0-9.]+) units?$");
    auto match=distance.match(key);
    if(match.hasMatch())return "Move in increments of "+match.captured(1)+" world units when snapping.";
    return hint(key);
}
QString readable(QString id) {
    if(id.startsWith("qt_")) return {};
    static const QRegularExpression boundaries("([a-z0-9])([A-Z])");
    return id.replace(boundaries,"\\1 \\2").replace('_',' ').trimmed();
}
QString labelFor(QWidget *w) {
    if(!w->accessibleName().isEmpty())return w->accessibleName();
    auto *parent=w->parentWidget();
    if(!parent) return {};
    for(auto *l:parent->findChildren<QLabel*>(QString(),Qt::FindDirectChildrenOnly))
        if(l->buddy()==w)return clean(l->text());
    if(auto *form=qobject_cast<QFormLayout*>(parent->layout()))
        if(auto *l=qobject_cast<QLabel*>(form->labelForField(w)))return clean(l->text());
    if(auto *box=qobject_cast<QBoxLayout*>(parent->layout())) {
        int i=box->indexOf(w);
        if(i>0) if(auto *l=qobject_cast<QLabel*>(box->itemAt(i-1)->widget()))
            if(l->text().size()<50 && !l->text().contains('<'))return clean(l->text());
    }
    return readable(w->objectName());
}
QString combine(QString label,QString tip) {
    if(label.isEmpty() || tip.startsWith(label,Qt::CaseInsensitive))return tip;
    return tip.isEmpty()?label:label+"\n"+tip;
}
// QAction::toolTip() defaults to the action text, including mnemonic markers.
// Compact controls may also supply the same label with a shortcut appended.
bool labelOnly(const QString &detail,const QString &label,const QString &shortcut={}) {
    if(detail.isEmpty())return true;
    const auto text=clean(detail);
    if(text==label)return true;
    if(shortcut.isEmpty())return false;
    return text==label+" ("+shortcut+")" || text==label+" · "+shortcut;
}

QString actionHelp(const QAction *a,QString title,QString detail,const QWidget *button=nullptr) {
    const QObject *origin=button ? static_cast<const QObject*>(button) : a;
    const auto name=a ? clean(a->text()) : title;
    const auto key=a ? a->shortcut().toString(QKeySequence::NativeText) : QString();
    if(title.isEmpty())title=name;
    if(labelOnly(detail,title,key) || labelOnly(detail,name,key)) {
        detail=a ? a->toolTip() : QString();
        if(labelOnly(detail,name,key))detail=commandHint(origin,name);
        if(detail.isEmpty())detail=commandHint(origin,title);
    }
    if(a && a->isEnabled() && a->isChecked() && a->property("panelToggle").toBool())
        detail="Click again to hide the panel.";
    if(a && !a->isEnabled() && !a->statusTip().isEmpty() && !detail.contains(a->statusTip())) {
        if(!detail.isEmpty())detail+="\n";
        detail+=a->statusTip();
    }
    if(detail.isEmpty())return {};
    auto result=combine(title,detail);
    if(!key.isEmpty() && !result.contains(key))result+="  ("+key+")";
    return result;
}
}

QString command(const QAction *a) {
    if(!a || a->isSeparator())return {};
    return actionHelp(a,clean(a->text()),{});
}

QString describe(QWidget *w,QPoint where) {
    if(!w) return {};
    if(auto *menu=qobject_cast<QMenu*>(w))return command(menu->actionAt(where));
    if(auto *bar=qobject_cast<QMenuBar*>(w))return command(bar->actionAt(where));
    if(auto *bar=qobject_cast<QTabBar*>(w)) {
        const int i=bar->tabAt(where);
        if(i<0)return {};
        if(!bar->tabToolTip(i).isEmpty())return bar->tabToolTip(i);
        auto title=clean(bar->tabText(i));
        return combine(title,commandHint(w,title));
    }
    if(auto *view=qobject_cast<QAbstractItemView*>(w->parentWidget());view && w==view->viewport()) {
        if(auto *h=qobject_cast<QHeaderView*>(view)) {
            int i=h->logicalIndexAt(where);
            if(i<0 || !h->model())return {};
            auto text=h->model()->headerData(i,h->orientation(),Qt::ToolTipRole).toString();
            if(!text.isEmpty())return text;
            return combine(h->model()->headerData(i,h->orientation()).toString(),
                           h->sectionsClickable()?"Click to select or sort. Drag a divider to resize.":"");
        }
        auto item=view->indexAt(where);
        if(item.isValid()) {
            auto tip=item.data(Qt::ToolTipRole).toString();
            if(!tip.isEmpty())return tip;
            auto title=item.data().toString();
            auto description=item.data(Qt::AccessibleDescriptionRole).toString();
            if(description.isEmpty())description=hint(clean(title));
            if(view->objectName()=="sceneObjects")description="Select this entry to inspect its properties and any linked logic.";
            if(view->objectName()=="assetList")description="Drag into the scene to place this asset.";
            return combine(title,description);
        }
        return view->toolTip();
    }
    if(auto *label=qobject_cast<QLabel*>(w)) {
        if(!label->toolTip().isEmpty())return label->toolTip();
        if(label->buddy() && label->buddy()!=label && !qobject_cast<QLabel*>(label->buddy()))return describe(label->buddy(),{});
        return {};
    }
    if(auto *edit=qobject_cast<QLineEdit*>(w)) {
        if(qobject_cast<QAbstractSpinBox*>(w->parentWidget()) || qobject_cast<QComboBox*>(w->parentWidget()))
            return describe(w->parentWidget(),where);
        if(edit->echoMode()!=QLineEdit::Normal)return edit->toolTip();
    }
    QString detail=w->toolTip();
    if(detail.isEmpty())detail=w->accessibleDescription();
    if(detail.isEmpty())detail=w->statusTip();
    const auto specific=hint(w->objectName());
    if(auto *b=qobject_cast<QAbstractButton*>(w)) {
        auto *tool=qobject_cast<QToolButton*>(w);
        auto title=clean(b->text());
        const auto key=b->shortcut().toString(QKeySequence::NativeText);
        if(!b->accessibleName().isEmpty() && (title.isEmpty() || b->objectName()=="PropertySection" ||
           b->objectName()=="PanelButton" || b->accessibleName()=="Add Component"))
            title=clean(b->accessibleName());
        if(labelOnly(detail,title,key)) {
            detail=specific;
            if(w->objectName()=="Generate")detail="Create a new audio pattern using the current variation settings.";
        }
        auto *action=tool ? tool->defaultAction() : nullptr;
        // The ribbon already synchronized the full action description. An alias
        // such as Check Game must not produce a second heading or shortcut.
        if(action && !detail.isEmpty() && detail==command(action))return detail;
        auto result=actionHelp(action,title,detail,b);
        if(!result.isEmpty() && !key.isEmpty() && !result.contains(key))result+="  ("+key+")";
        return result;
    }
    if(!detail.isEmpty() && specific.isEmpty() && !labelOnly(detail,clean(w->accessibleName())))return detail;
    if(qobject_cast<QSplitterHandle*>(w))return "Drag to resize the adjacent panels.";
    if(auto *s=qobject_cast<QScrollBar*>(w)) return s->orientation()==Qt::Horizontal?"Scroll left or right.":"Scroll up or down.";
    if(w->objectName()=="AssetCanvas" || w->objectName()=="ScreenArtwork")return specific;
    if(!qobject_cast<QAbstractSpinBox*>(w) && !qobject_cast<QLineEdit*>(w) && !qobject_cast<QComboBox*>(w) &&
       !qobject_cast<QSlider*>(w) && !qobject_cast<QTextEdit*>(w) && !qobject_cast<QPlainTextEdit*>(w) &&
       !qobject_cast<QProgressBar*>(w)) return {};
    auto title=labelFor(w);
    if(!specific.isEmpty() && !specific.contains(detail) && !labelOnly(detail,title))
        detail=specific+"\n"+detail;
    else if(!specific.isEmpty())detail=specific;
    else if(labelOnly(detail,title))detail=commandHint(w,title);
    if(auto *s=qobject_cast<QDoubleSpinBox*>(w)) {
        if(!detail.isEmpty())detail+="\n";
        detail+=QString("Range  %1 to %2%3   ·   Step %4").arg(s->minimum()).arg(s->maximum()).arg(s->suffix()).arg(s->singleStep());
    } else if(auto *s=qobject_cast<QSpinBox*>(w)) {
        if(!detail.isEmpty())detail+="\n";
        detail+=QString("Range  %1 to %2%3").arg(s->minimum()).arg(s->maximum()).arg(s->suffix());
    } else if(auto *s=qobject_cast<QSlider*>(w)) {
        detail+=QString("  %1 to %2").arg(s->minimum()).arg(s->maximum());
    } else if(auto *c=qobject_cast<QComboBox*>(w)) {
        auto option=c->currentData(Qt::ToolTipRole).toString();
        if(!option.isEmpty() && !detail.contains(option))detail+=(detail.isEmpty()?"":"\n")+option;
        if(detail.isEmpty())detail=c->isEditable()?"Choose a value or type your own.":"Open the list to select an option.";
        if(!c->currentText().isEmpty())detail+="\nSelected · "+c->currentText();
    } else if(auto *edit=qobject_cast<QLineEdit*>(w)) {
        if(detail.isEmpty())detail=edit->placeholderText();
        if(detail.isEmpty())detail=edit->isReadOnly()?"Select text to copy it.":"Enter a value and press Enter to confirm.";
    } else if(detail.isEmpty() && title.isEmpty())detail="Select text to copy it.";
    return combine(title,detail);
}

bool show(QWidget *w,QHelpEvent *event,const QString &title,const QString &details) {
    const auto text=combine(title,details).trimmed();
    if(text.isEmpty())return false;
    // User-defined names and file paths are plain text, even when they contain markup.
    auto html=text.toHtmlEscaped();
    const auto split=html.indexOf('\n');
    if(split>0 && split<80)html="<b>"+html.left(split)+"</b>"+html.mid(split);
    html.replace('\n',"<br>");
    QToolTip::showText(event->globalPos(),"<div>"+html+"</div>",w);
    event->accept();
    return true;
}

namespace {
class HelpFilter final : public QObject {
public:
    using QObject::QObject;
    bool eventFilter(QObject *obj,QEvent *event) override {
        if(event->type()!=QEvent::ToolTip)return false;
        auto *w=qobject_cast<QWidget*>(obj);
        if(!w || w->property("customHoverHelp").toBool())return false;
        auto *help=static_cast<QHelpEvent*>(event);
        return show(w,help,{},describe(w,help->pos()));
    }
};
}
void install() {
    static QPointer<HelpFilter> filter;
    if(filter)return;
    filter=new HelpFilter(qApp);
    qApp->installEventFilter(filter);
}
}
