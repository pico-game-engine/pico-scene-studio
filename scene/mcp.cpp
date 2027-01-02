#include "mcp.hpp"
#include "tracker.hpp"
#include <QApplication>
#include <QBuffer>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QTimer>
#include <QWidget>
#include <cstdio>
#include <cstring>
#include <QHash>
#ifdef Q_OS_WIN
#include <windows.h>
#include <io.h>
#include <fcntl.h>
#else
#include <QSocketNotifier>
#include <cerrno>
#include <csignal>
#include <unistd.h>
#endif

namespace studio_mcp {
using Object=QJsonObject;
using Array=QJsonArray;
Object error(const QString &message) {return {{"error",message}};}

QString path(const QString &root,const QString &requested) {
    if(requested.isEmpty() || requested.contains(QChar(0))) return {};
    QFileInfo file(QDir(root),requested);
    if(file.isSymLink() || file.fileName()==".." || file.fileName()==".") return {};
    const auto parent=file.absoluteDir().canonicalPath();
    if(parent.isEmpty()) return {};
    const auto result=QDir(parent).filePath(file.fileName());
    const auto relative=QDir(root).relativeFilePath(result);
    if(relative==".." || relative.startsWith("../") || QDir::isAbsolutePath(relative)) return {};
    return result;
}

Object writeNew(const QString &path,const QByteArray &data) {
    QFile output(path);
    if(path.isEmpty() || data.isEmpty() || !output.open(QIODevice::NewOnly|QIODevice::WriteOnly))
        return error("Choose a new file in the workspace.");
    if(output.write(data)!=data.size() || !output.flush()) {
        output.remove();
        return error("Incomplete write.");
    }
    return {{"path",path},{"bytes",data.size()}};
}

static Array catalogue(bool ui) {
    Array tools;
    auto add=[&](QString name,QString description,QString parameters={}) {
        Object properties;
        Array required;
        for(auto field:parameters.split(' ',Qt::SkipEmptyParts)) {
            const bool optional=field.startsWith('?');
            if(optional) field.remove(0,1);
            const auto key=field.section(':',0,0);
            const auto type=field.contains(':')?field.section(':',1):"string";
            if(!optional) required<<key;
            Object schema{{"type",type}};
            if(type=="array") schema["items"]=Object{};
            properties[key]=schema;
        }
        tools.append(Object{{"name",name},{"description",description},
            {"inputSchema",Object{{"type","object"},{"properties",properties},{"required",required},{"additionalProperties",false}}},
            {"outputSchema",Object{{"type","object"},{"additionalProperties",true}}}});
    };
    add("studio.status","Inspect workspace, selection, pending edits, history, file, project and revision. includeDrafts returns pending graph, flow, settings and designer recovery data.","?includeDrafts:boolean");
    add("studio.coverage","Audit palette commands and other editor operations against discovered tools. Includes stable commandId values, workspace counts, access limits and verification gaps.");
    add("studio.recovery","List unlocked workspace recovery snapshots. Pass path to preview. Restore an unsaved copy with that path, digest, revision and confirm=true. Save it to a new file.","?path ?digest ?revision:integer ?confirm:boolean");
    add("studio.saved_items","Personal libraries require --mcp-ui. List kind track (My Tracks), take (saved MIDI takes) or preset (generator presets). Use kind generator to list favorites and recovery (last changed recipe), favorite name and enabled to toggle. For presets use read by name or save with recipe and optional replace. Pass exact remove or save name with preview=true or confirm=true.","kind ?favorite ?enabled:boolean ?remove ?read ?save ?recipe:object ?replace:boolean ?preview:boolean ?confirm:boolean");
    add("studio.welcome","Read workspace recent files and startup preference. Changing showOnStartup requires confirm=true.","?showOnStartup:boolean ?preview:boolean ?confirm:boolean");
    add("studio.walkthrough","Read the First game walkthrough or show a step by one-based number without launching its action.","?step:integer");
    add("studio.log","Read up to 500 log lines from this session. Opening the desktop log folder requires --mcp-ui and confirm=true.","?lines:integer ?openFolder:boolean ?confirm:boolean");
    add("studio.repeat","Inspect the last repeatable project check, build check or debug command. Pass confirm=true to repeat.","revision:integer ?confirm:boolean");
    add("studio.quit","Close this clean, stopped MCP editor with confirm=true. Refuses unsaved edits.","revision:integer confirm:boolean");
    add("studio.commands","List editor commands, availability and shortcuts. Set shortcut by commandId or numeric id (empty clears) or reset=true. Preview or confirm=true. Interactive dispatch requires --mcp-ui.","?commandId ?id:integer ?shortcut ?reset:boolean ?preview:boolean ?confirm:boolean");
    add("studio.problems","Run editor checks and return source locations and lastFailure. Pass the exact lastFailure text as dismissFailure to clear that failure and its retry action.","?dismissFailure");
    add("studio.undo","Undo the last scene edit.","revision:integer");
    add("studio.redo","Redo a scene edit.","revision:integer");
    add("studio.capture","Capture a new PNG. target=game captures active Play, editor (default) captures Studio or the active dialog.","path ?target");
    add("sprite.drafts","Personal Sprite Animator recovery in --mcp-ui. List interrupted drafts, read by id, or remove by id with preview or confirm. Pass returned prop document to sprite.compose as source.document, font document to adventure.king editFont as font, or background document to editRoom as room.backdrop.","?id ?remove:boolean ?preview:boolean ?confirm:boolean");
    add("sprite.shortcuts","In --mcp-ui list Sprite Animator shortcuts. Set command by its name with keys (array of portable sequences, empty clears), or reset=true. Preview first, confirm=true persists.","?command ?keys:array ?reset:boolean ?preview:boolean ?confirm:boolean");
    add("sprite.compose","Create, inspect and edit a sprite without changing a scene. Replace asset with recipe from asset.generators. Extra modes directions or walk (humanoid recipe) use count 4 or 8 directions per pose, 16 frames total. source {width,height,count} defaults to 32x32, or {sheet:base64 PNG,width,height} in row order, or {asset:key,mode:poses|still|turntable,size:32,count:8,pose:0,front:0..3,elevation:15,outline:false,palette:false}. Use asset.list for mesh keys or source.model with a packed project.asset_read value instead of asset. Source can also contain document from a previous result or animation (base64 GIF or APNG). Optional first,last are inclusive zero-based pose or animation ranges. Optional source.name, source.ticks (120ms units). Use edits [{frame,through,action:mark,mark:{clip,pivot:[x,y],points:{name:[x,y]},event},merge:true}] to annotate a range. Empty mark without merge clears. edits is a list of {frame,action} with zero-based frame. Actions blank, duplicate, remove, reset, clear, flipX, flipY, rotate, moveFrame (to), shift (dx,dy), reverse, or pencil, erase, line, rect, ellipse, fill with x,y,x2,y2,color,brush,filled. Layer actions addLayer, duplicateLayer, renameLayer (name), selectLayer, moveLayer (to), showLayer (visible), removeLayer. Use layer (zero-based from bottom), through (last frame inclusive) and region [x,y,width,height] on pixel edits. Optional hold (this frame), ticks (all), png, pixels or copyFrom. Returns png and reusable sheet (base64 PNG including timing), holds, dimensions. path exports a new PNG or editable .picosprite with confirm=true, preview=true skips writing.","source:object ?edits:array ?frame:integer ?path ?confirm:boolean ?preview:boolean");
    add("adventure.king","2D adventures and A Slightly Dead King. Operation debug in an open room accepts action inspect, configure, start, step, resume, pause, input or stop. Supply revision for changes. Preview start with seed (array of choices from inspect) and optional zero-based graph.list index, -1 for entrance. Configure breakpoint by index (-1 clears) and overlay. Input takes key (arrows, enter, esc, i, m, h, tick). Returns events, actors, variables, flags, items, areas, ranges and suspended state. cinematics lists room sequences, actors, tracks, actions and bindings. Sample with sequenceId and atMs. editCinematics replaces sequences [{id,name,duration,opening?,cues:[{track,at,length,value,actor?}]}] and bindings [{spot,rule,sequence}]. Times are multiples of 120 ms. Use preview or confirm and revision. dialogue lists speakers, expressions, positions, verbs and translation lines filtered by search. Pass page {speaker,text,expression,color,position,portrait} to preview. play returns the last 32 lines in history as [room,speaker,name,text,key], filtered by optional search. motion lists actors, states, named clips and current settings. editMotion replaces motion {actors:{slot:{speed:1..24,facing:auto|left|right,states:{state:clip}}},routes:{id:{name,points:[[x,y]]}},areas:[[left,top,right,bottom]]}. Player slot 0. Use graph.add_step op=motion with cue. Preview or confirm with revision. Operation font returns the shared font, owner, 95 glyphs, costs, missing characters and previewPng for optional text. editFont takes font {name,spacing:0..4,baseline:5..9,weight:1..2,style:outline|shadow|plain,glyphs:{A:{width:1..8,rows:[9 bit masks]}}}. removeFont restores defaults. Preview or confirm with revision. Use editRoom props [asset,x,y,{front:true,scroll:-100..100,drift:-8..8,clip:name}] for foreground, parallax and drift. sprite or editSprite kind background paints a layered 320x240 backdrop. Use sprite.compose mark edits for clips, pivots, points and events. Operation sprite inspects a placement (kind cast or props and zero-based index, or kind player), returning frame names and base64 PNG for frame. editSprite accepts pixels [[x,y,#AARRGGBB]], png (base64), copyFrom frame, or action reset, duplicate or remove. For shared sprites use operation sprite kind shared to list, optional clip UUID to inspect. Use editSprite kind shared with action publish (source), placeShared, editShared, removeShared or detach (prop index). Use clip UUID on place, edit and removal. Edit only from the owner room. For a new independent prop use editSprite kind props action create, source and edits as in sprite.compose, optional x,y for its feet. Existing props also accept edits, hold per frame and ticks for all frames (1..30). Use preview or revision and confirm. editRoom supports walk [top,bottom,startX,startY] and optional spot owner cast:N or props:N aligned to its placement. Operation importSprite returns a source for props [source,x,y]. In blank adventures editRoom accepts cast [slot,x,y,speakerName] and props [source,x,y,{item:Fuse,hide:true}]. Omit the fourth field to clear it. Inspect vocabulary for item names, then use graph.add_step give/has/take and graph.update_node use with that name. Operation story inspects the first room and lists Classic court artwork sizes. editStory takes story {intro (pages separated by |), endings (three strings), hints (arrays of condition and two lines), first and second (ending conditions), bonusIf, bonus, credits, classic (boolean), optional faces (18 arrays of expressions for Pip, king, wizard using auto, neutral, shock, angry, worried or happy)}. For Classic court supply path to the PNG folder on first import. removeStory detaches these settings and retains artwork. Preview or supply revision and confirm=true. Operation background imports a workspace PNG at path. Use preview=true or revision and confirm=true. With an adventure room open, inspect also returns room, vocabulary and revision. editRoom accepts the complete room object plus preview=true or revision and confirm=true. Use studio.undo and scene.save. play with fromRoom=true skips the opening. check validates all rooms and graphics. Patch commands apply only outside the project. inspect returns rooms and numbered dialogue including Look and Look again. In play, m opens Look around, arrows move the lens, enter examines, esc closes. motion.focus gives the selected pixel coordinates. preview/apply take id and text (one line per page); undo, save/open dialogue patch at path, build a new Picoware zip at path. play replays keys from title and returns state and motion (up/down/left/right/enter/esc/i/h/m/s/l/tick, save slot lasts one replay). Each tick advances animation by 120 ms. apply, undo, open, save and build require confirm=true.","operation ?seed:array ?breakpoint:integer ?overlay:boolean ?key ?id:integer ?text ?keys:array ?path ?confirm:boolean ?room:object ?preview:boolean ?revision:integer ?fromRoom:boolean ?story:object ?page:object ?search ?sequenceId ?atMs:integer ?sequences:array ?bindings:array ?motion:object ?font:object ?kind ?index:integer ?frame:integer ?pixels:array ?png ?copyFrom:integer ?action ?clip ?ticks:integer ?hold:integer ?source:object ?edits:array ?x:integer ?y:integer");
    add("project.create","Create and open a project in a new folder. Choose exactly one preset (room, tiles, adventure, rhythm) for a blank game or example (room, keydoor, tiles, exploration, maze, dungeon, escape, quest, mystery, arena, candlelight, moonvault, king, kingRebuilt, picoTennis, village, beatFoundry, honeybound, neonHarbor, midnightRun) for a sample copy. Legacy starter selects the corresponding preset when available.","path ?preset ?example ?starter");
    add("project.open","Open a .picoproject in this workspace.","path");
    add("project.dashboard","Read Project Dashboard counts, task states, progress and warnings without opening a window.");
    add("prefab.save","Save selected free props and their logic in a new .picoprefab file.","revision:integer path");
    add("prefab.insert","Insert a .picoprefab two units along X from selection or spawn. Set linked=true to inherit properties.","revision:integer path ?linked:boolean ?preview:boolean");
    add("prefab.update","Apply, revert, unlink or refresh a linked prop from its original path. Use lowercase operation, optional property (yaw, pitch, roll, sx, sy, sz, height or interaction fields). Preview changes before confirm=true.","revision:integer operation ?property ?path ?preview:boolean ?confirm:boolean");
    add("build.output","Read the latest Build Output report and path.");
    add("project.inspect","Inspect the standalone level or list the Project Explorer hierarchy, tabs, items, levels, currentRoom, openingRoom, Game Flow entry, unreachable levels, settings and shared assets.");
    add("project.organize","Edit Project Explorer groups without changing scene filenames or links. Operations addGroup (name, parent), move (room or group, parent), rename (room or group, name), removeGroup (group, promote contents), undo, redo, closeTab (room). Group paths use / and an empty parent means Levels. Preview then confirm=true.","revision:integer operation ?group ?parent ?room ?name ?preview:boolean ?confirm:boolean");
    add("project.from_scene","Create and open a new project from the current level, including unsaved standalone content, linked rooms and project input map. Requires a new folder.","revision:integer path");
    add("project.upgrade","Upgrade an older project into a new folder and open the copy.","revision:integer path");
    add("project.remove_level","Move an unused, closed project level to recovery by relative room. Preview first, then confirm.","revision:integer room ?preview:boolean ?confirm:boolean");
    add("project.create_level","Set kind to adventure, tiles, rhythm or room. Connect all four types in one Game Flow. Create and open a blank level in an optional parent group. With duplicate=true copy the current saved level or sourceRoom. Preview checks the name, source and group.","revision:integer name ?kind ?duplicate:boolean ?sourceRoom ?parent ?preview:boolean");
    add("project.open_level","Open a relative room listed by project.inspect.","revision:integer room");
    add("project.set_opening","Set and open a project room. Saved Game Flow takes precedence. Confirm with overwrite=true.","revision:integer room ?preview:boolean ?overwrite:boolean");
    add("project.boards","List stable board IDs, displays, preview-only targets, desktopKeys and deviceKeys for Input Manager.");
    add("project.settings","Patch appId (Game_ plus 1–192 ASCII letters, digits or underscores), title, author, version, board (ID or auto), previewBoard (auto only), preview332 (boolean, Play only), grayLevels (0/2/4/16) or inputs. A tile input named Pause toggles pause. inputs replaces all actions, e.g. {\"Jump\":{\"desktop\":[\"Space\"],\"device\":[\"Enter\"],\"3\":[\"J\"]}}. Numeric board lists override device per action. See project.boards. Review inputReview with preview=true, save with overwrite=true.","revision:integer settings:object ?preview:boolean ?overwrite:boolean");
    add("project.share_rules","Publish the current saved 3D graph to other rooms. targets maps project room paths to objects of Start counter overrides. Match props by ID or unique instance name. Use preview=true then confirm=true with the returned digest. Originals go to recovery. For tiles use operation inspect to list groups, levels, nodes, presets and a snapshot for optional stale-level checks. create takes name, uses [{room,nodeId or index,local?}], optional value string. insert takes name,preset key,parameter index,uses [{room,local?}]. link takes groupId and uses. update takes groupId,value. override, reset or unlink take groupId,room,nodeId (override needs value). remove takes an unused groupId. Preview and confirm, then studio.undo restores all files.","revision:integer ?targets:object ?operation ?snapshot ?groupId ?name ?room ?nodeId ?value ?preset ?parameter:integer ?uses:array ?preview:boolean ?confirm:boolean ?digest");
    add("project.asset","Inspect or change saved project assets. Use operation inspect, import (path), rename (id, name without extension), replace (id, replacement ID), restore (id, original .picoasset path), delete (unused id to recovery), removeSource (relative source path to recovery), cleanup (unused assets and dependencies, pass the preview digest when confirming). Optional manifest for repair before opening. Use preview=true then confirm=true. Replacement reloads affected scenes.","revision:integer operation ?manifest ?id ?path ?source ?name ?replacement ?digest ?preview:boolean ?confirm:boolean");
    add("project.asset_read","Read a shared asset by project.inspect ID. Meshes include the library key and generator recipe when available.","id");
    add("game.settings","Inspect HUD and Arena settings. Supply hud (item, corner) or arena (enemyHP, shield, interval, optional cooldown and reload in ms, damage, magazine with 0 for unlimited) to edit one. Project HUD writes require overwrite=true.","revision:integer ?hud:object ?arena:object ?preview:boolean ?overwrite:boolean");
    add("world.inspect","List 3D rooms, outgoing links, eligible door IDs and current player start.");
    add("world.update","Set door destination (relative room or empty to stay) or player start as one undoable edit.","revision:integer ?door ?destination ?x:number ?z:number ?heading:number ?preview:boolean");
    add("play.project","Start Play Game with the saved Game Flow. Use play.inspect, play.input and play.stop.","revision:integer");
    add("build.budget","Report per-room peakBytes after import, beforeImportBytes including the player allowance, and staticGeometry partition estimates. See build.check runtime for exported counts.");
    add("flow.inspect","Read the project Game Flow graph, ports and levels with engine, doors and discovered progress IDs for carry.");
    add("flow.edit","Use put with kind save/load/deleteSave and value slot (flow for Continue), setSetting or settingIs with value music=0, sound=1, lowPower=0 or difficulty=2, deleteSetting with value name. Save points to a checkpoint level, load to its fallback, settingIs to True/False. Splash Screen nodes accept story text. Each page is a speaker and up to two lines of 1–32 characters. Separate pages with a blank line. Stack two 320x160 frames in art (base64 RGB332). ms per page, skip enables Enter or J for next and I for skip. Omit story for a still. Use paint with id, optional texture asset key and strokes [{x,y,toX,toY,width,color}] on a 320x320 screen. Level nodes accept checkpoint=true to save on entry. Set resume on a menu to a one-based button number to continue, using its wire as fallback. Level nodes accept carry such as item:Key,flag:ready,counter:gold,quest:courier. Branch test stage takes courier=1. Return a draft from the current or supplied graph. Use put (id, node). New music and sound nodes default to Meadow and Coin when clip is omitted. Pass a clip from graph.presets to choose another. Also supports connect (id, zero-based port, target), remove (id, optional reconnect for a single exit), removeButton (id, port), group (id, optional saveAs with confirm), insertGroup (group, x, y). Branch uses test equals/atleast/below/count with value name=N or has/lacks/flag with a name. Outputs True then False. Use flow.check and flow.save to commit.","revision:integer operation ?texture ?strokes:array ?graph:object ?node:object ?id ?port:integer ?target ?reconnect:boolean ?group:object ?x:integer ?y:integer ?saveAs ?confirm:boolean");
    add("flow.check","Validate Game Flow. Separate music and sound nodes take clip strings from graph.presets and one to target. Music loops across screens, stopMusic ends it, sound waits for completion.","graph:object");
    add("flow.save","Validate and write Game Flow to the current project manifest. Requires overwrite=true. Use flow.check first.","revision:integer graph:object overwrite:boolean");
    add("project.archive","Write a new editable ZIP from saved files. For an interrupted adventure use recovered=true and the current revision to include the recovered room. Preview leaves files unchanged. To check an existing ZIP, pass path and destination (a new folder). Repeat with digest and confirm=true to extract a verified copy, then use project.open on the returned project.","path ?recovered:boolean ?revision:integer ?preview:boolean ?destination ?digest ?confirm:boolean");
    add("scene.new","Open an empty standalone 3D scene if all edits have been saved.","revision:integer");
    add("city.inspect","Inspect grid addresses, object IDs, model availability and allowed choices.");
    add("city.import","Import the standard city .sprite3d models from a workspace folder into the session. saveToLibrary=true persists them.","revision:integer path ?preview:boolean ?saveToLibrary:boolean");
    add("city.place","Place a road, lot or block, or edit an existing road or lot by ID. Use axis X or Z for roads and lot 1–20 for buildings. Choice is a zero-based index. Preview terrainChanges for affected IDs and sample counts.","revision:integer kind col:integer row:integer ?axis ?lot:integer ?choice:integer ?id ?preview:boolean");
    add("city.full","Generate a standalone city using available models. Preview counts first. Requires confirm=true and saved edits.","revision:integer ?preview:boolean ?confirm:boolean");
    add("scene.open","Open an existing .picoscene in this workspace.","path");
    add("scene.inspect","Return editable scene JSON, including tile art, transforms, events and rules.");
    add("scene.apply","Validate a complete scene.inspect document and apply as one undoable edit. Keep the game type.","revision:integer document:object ?preview:boolean");
    add("scene.save","Save a new or recovered scene with path or update the current file with overwrite=true. Recovery requires a new path. Use scene.copy for a separate copy.","revision:integer ?path ?overwrite:boolean");
    add("scene.copy","Write a new portable .picoscene without changing the open file.","path");
    add("scene.objects","List object IDs, positions, rotations, scales, selection, visibility and locks.");
    add("scene.select","Select an active prop by UUID, optionally including additional object IDs.","id ?also:array");
    add("scene.arrange","Arrange the current selection. Use alignX/Y/Z, distributeX/Y/Z or transform with optional pitch, yaw, roll in degrees and scale factor. Preview returns proposed objects.","revision:integer operation ?pitch:number ?yaw:number ?roll:number ?factor:number ?preview:boolean");
    add("scene.visibility","Apply hide, isolate or lock to the selection, or showAll or unlockAll. Session only. Inspect with scene.objects.","revision:integer operation");
    add("studio.settings","Inspect editor settings, defaults, choices, ranges and capabilities including ribbonMode, Music and FX chips, MIDI and tracker conversion. Patch settings with preview=true or persist with confirm=true. No device connections or execution permissions.","?settings:object ?preview:boolean ?confirm:boolean");
    add("studio.view","List or switch 3D editor views. Navigate scene, asset or path with motion orbit, pan, zoom or dolly. In Tile Map use target tiles with pan, zoom or fit, or omit motion to read camera cell size and origin. dx and dy are logical pixels, right and down positive. Zoom and dolly use dy only, negative zooms in. Preview validates without moving.","?view ?target ?motion ?dx:number ?dy:number ?preview:boolean");
    add("studio.layout","List layouts, ribbon groups and pins. Set workspace=sprite, mesh or generator for the Sprite Animator, Mesh or Asset Generator ribbon. Use operation ribbon with ribbon {mode: 0 expanded, 1 compact, 2 collapsed, order: group IDs, hidden: group IDs, pins: command names}. Preview or confirm=true. Layouts support save, restore, remove (name, preview or confirm) and reset with confirm=true, plus overwrite=true to replace.","?operation ?workspace ?name ?ribbon:object ?preview:boolean ?confirm:boolean ?overwrite:boolean");
    add("studio.panels","Use panel=tileAssets for the 2D Asset Library. Set snapNodes and nodeGrid (4 to 128) for this editor session. List panel keys and tool tabs. Use panel=sprite to toggle Sprite Animator and inspect spriteTabs and spriteTab. Send spriteTab alone to resume an open tab by zero-based index. Use panel=explorer for Project Explorer or panel=cutscene to show or hide the timeline and inspect its draft. Set open or use toggle=true for a panel or ribbon shortcut. Inspect docks and dockGroups. Use dock=group or merge with panel and target dock IDs, split or splitGroup with target and edge, dock or dockGroup with edge (left/right/top/bottom), reorder with zero-based index, activate or hide a tab, separate, collapse, expand, detach or detachGroup. Preview with preview=true. For saved Asset Editor docks use workspace=mesh and preview or confirm.","?panel ?dock ?target ?edge ?index:integer ?workspace ?preview:boolean ?confirm:boolean ?spriteTab:integer ?open:boolean ?toggle:boolean ?expanded:boolean ?minimap:boolean ?snapNodes:boolean ?nodeGrid:integer");
    add("studio.pie","List contexts, available commands and slice order. Supply context and 2–8 unique command keys to save an order. Use confirm=true to persist.","?context ?commands:array ?preview:boolean ?confirm:boolean");
    add("studio.help","Search the offline guide or read a listed HTML article as text.","?query ?article");
    add("studio.about","Inspect the Studio version and supported access mode.");
    add("studio.history","Inspect scene Undo history and current position.");
    add("scene.remove","Remove selected props as one Undo step. Retarget dependent rules first.","revision:integer ?preview:boolean");
    add("scene.duplicate","Duplicate props and linked rules in one Undo step. Preview returns temporary ids and added rules.","revision:integer ?preview:boolean");
    add("object.inspect","Read a prop by scene.objects ID, including labels, transform, interaction, streamable, rule numbers and components with nodeId and sharedWith. Use graph.update_node for rule edits.","id");
    add("object.update","Patch asset (key from asset.list), name, tags, layer, x, y, z, pitch, yaw, roll or scale [x,y,z]. Use ground=true to snap. Or supply only removeComponent with a key from object.inspect. Preview first.","revision:integer id properties:object ?preview:boolean");
    add("object.event","Patch interaction fields from object.inspect. Prompt 24, required/give 28, message/otherwise 80 characters. Preview reports relinked props. Set trigger to touch, interact or empty to clear. Set openTarget to empty to unlink.","revision:integer id event:object ?preview:boolean");
    add("object.behavior","Read behavior by prop ID. Use saveAs to save the current behavior as a reusable project group. Supply assembly or preset from graph.presets with optional prompt, required, give, message, otherwise inputs. A single Damage enemy accepts integer hp and damage plus text drop and signal. A portal requires inputs.destination. Preview changes (added, removed, shared and retained rules) before confirm=true replaces interaction, contact and matching collision rules. Include layout to keep notes.","revision:integer id ?saveAs ?assembly:object ?preset ?inputs:object ?preview:boolean ?confirm:boolean");
    add("object.copy_behavior","Copy active behavior to the other selected props. Preview affected IDs and rule changes before confirm=true.","revision:integer ?preview:boolean ?confirm:boolean");
    add("scene.player","Inspect or change the 3D player start, heading and eye height.","revision:integer ?x:number ?z:number ?heading:number ?eyeHeight:number ?preview:boolean");
    add("asset.list","List available asset keys, names, categories and favorites for scene.place.");
    add("asset.organize","Change a library category or favorite flag. confirm=true persists local preferences.","revision:integer asset ?category ?favorite:boolean ?preview:boolean ?confirm:boolean");
    add("asset.inspect","Inspect mesh animation and budget. outline=true returns a base64 outlinePNG. uv=true reports seams, pins, islands, stretch and UV diagnostics. geometry=true includes diagnostics, triangle mates and UVs. texture=true returns RGB565-LE texture hex. Supply pose for posed vertices.","asset ?geometry:boolean ?texture:boolean ?pose:integer ?uv:boolean ?outline:boolean");
    add("asset.generators","List uvOperations, mesh primitives, meshOperations, selections, precisionTools, generators, styles and node sources with slider limits, step and defaults in fields, commonFields and componentFields for asset.generate.");
    add("asset.generate","Preview an empty draft with recipe {} and preview=true. Optional profile (Minimal, Low, Standard, Detailed) reduces unlocked details and reports budget. bakeBillboard also keeps sourceAsset and accepts size 8/16, directions 1/4/8 and walk for humanoids. Optional style index and six custom hex colors. Graph commands use op create, add (source,parent), edit (index,values), remove (index). Model root is 0. Expose node keys with values.expose. Preview up to 24 variations using mode all, shape, materials or similar, count and batchSeed. Recipe locks contain field keys or seed, ranges map numeric keys to [min,max]. Omit batch options to compile one recipe from asset.generators into a new session model. saveToLibrary=true also saves to your user library.","revision:integer name recipe:object ?profile ?bakeBillboard:boolean ?walk:boolean ?directions:integer ?size:integer ?preview:boolean ?saveToLibrary:boolean ?mode ?count:integer ?batchSeed:integer ?style:integer ?colors:array ?commands:array");
    add("asset.edit","Use operation=Repair Mesh alone to repair the whole model. Set preview=true to review repair.before, repair.after, removed, flipped and separated indices. Edit UVs with uv={op,whole,faces,edges,corners,width,height,margin,sharp,dx,dy,degrees,sx,sy}. See asset.generators uvOperations. Set whole=true or select indices. Use autoUnwrap to suggest seams and pack, unwrap to respect marks, preview=true to inspect without saving. Copy an asset or start with a primitive from asset.generators and optional size. selection from selections expands indices before editing (selection alone requires preview). precision from precisionTools takes amount as dimension, alignment coordinate, grid spacing or target vertex index, optional axis and linked (default true). geometry includes diagnostics. Set preview=true and geometry=true to inspect faces without saving. Use operation from asset.generators meshOperations, amount (default 0.1, Decimate 50 percent), axis (0–2) and faces or edges/vertices (3*triangle + corner, edge starts at corner). Use color (#RRGGBB), scale or offset [x,y,z], optional face indices, animation from asset.inspect, removePart (non-root index, reparent faces and children), texture (width, height, fill, rects), projectUV (-1 auto or 0–2) or bakeBillboard. Supply id for undoable replacement, all=true for matching instances. saveToLibrary=true persists.","revision:integer ?asset ?primitive ?size:number ?geometry:boolean name ?id ?all:boolean ?operation ?selection ?precision ?linked:boolean ?amount:number ?axis:integer ?edges:array ?vertices:array ?faces:array ?color ?scale:array ?offset:array ?animation:object ?removePart:integer ?texture:object ?projectUV:integer ?uv:object ?bakeBillboard:boolean ?preview:boolean ?saveToLibrary:boolean");
    add("terrain.inspect","List terrain IDs, presets, brush names and materials, or read a surface and samples by ID.","?id");
    add("terrain.generate","Generate terrain or replace the specified surface. Settings include preset index, seed, width, depth, cells (8/16/32), frequency, water, roughness and elevation.","revision:integer ?id ?settings:object ?preview:boolean");
    add("terrain.sculpt","Apply a brush at world x,z. Paint uses a material index. Flatten uses target height.","revision:integer id brush x:number z:number ?radius:number ?strength:number ?target:number ?material:integer ?preview:boolean");
    add("terrain.scatter","Scatter an asset or its category on dry terrain, using reproducible placement and one Undo step.","revision:integer id asset ?category:boolean ?seed:integer ?count:integer ?low:number ?high:number ?slope:number ?preview:boolean");
    add("terrain.save","Save terrain to your library and associate this instance. Supply both column and row (zero-based) to bake a static 8x8 mesh instead. Requires confirm=true. Undo restores the instance only.","revision:integer id name ?column:integer ?row:integer ?preview:boolean ?confirm:boolean");
    add("terrain.snap","Snap free props by UUID to the highest terrain. Set align=true for Align to Slope. Billboards stay upright. Returns the resulting transforms.","revision:integer ids:array ?align:boolean ?preview:boolean");
    add("scene.place","Place an asset at x,z in the active 3D room.","revision:integer asset x:number z:number");
    add("tiles.actor","Add, update or remove a tile actor by unique signal name. Composite operations take actor {name}. group adds members (ordered list of still actor names, first is origin), optional decoration=true. move adds x,y. place adds source,x,y to duplicate. layout edits shared parts [{name,x,y}] in draw order and areas [{name,x,y,w,h}] in local cells. ungroup, removeUse and deleteSource take name only. Review preview and map.sources, map.uses via tiles.inspect. Actor fields: name, x, y, behavior (still, horizontal, vertical, chase, navigate, route, ground). Ground patrol turns at unsupported cells. Inspect groundPatrols for turn points, route ([[x,y],...] 1–32 points), radius (0–64 pursuit cells), pace (1–16 steps), damage (0–100), pixels (64 palette digits 0–7). Inspect live positions with play.inspect. For saved levels use operation batch with batch [{room,operation:add/update/remove,actor}]. List via project.share_rules inspect. Preview then supply confirm and digest. One studio.undo restores the batch.","revision:integer operation ?actor:object ?batch:array ?snapshot ?confirm:boolean ?digest ?preview:boolean");
    add("tiles.inspect","Use library=true alone for the 2D Asset Library (name, category, pixels), mapTiles (255 slots, frame, cells, pixels) and active brush. Read groundPatrols (left/right turn columns), pits (x,y,width,zone,ownsRule), the map, goal, objective, displayed goalText, layers, player start, sprite pixels, blocking playError, nonblocking goalWarning and available brushes. For rhythm charts inspect linked, startClip, shiftClip and timing. Request bar 1–128 at speed 50, 75 or 100 to get practice notes and a clip for midi.render.","?bar:integer ?speed:integer ?library:boolean");
    add("tiles.edit","Assign artwork without painting via assign {slot,pixels,replace?}. Preview first, review affected cells and set replace=true to overwrite. Use brush {pick:[x,y]} to sample a cell or {mark} for Gameplay (. # * P !). Send brush alone to select {pixels} from tiles.inspect library, {slot:1..255} or {active:false} to deselect. Optional layer Background or Foreground. If full, review mapTiles then send pixels, slot and replace:true. Selection does not edit. For structured painting supply sprites and strokes together using integer mark 1..255 (0 erases) and slot+9 as frame. Extended map art layers are numeric rows. On its own, pit {operation,x,y,width?} paints a horizontal pit (paint), adopts an existing gap between matching floor cells (adopt), or restores ground (erase). Use pit {operation:move,x,y,toX,toY} to relocate one. Preview returns review, pits, map and groundPatrols. Set beatmap {notes:[[step,lane,hold]],lanes? (4 or 7, default 4, Left Down Up Right 9 O 0),keys?,stepMs?,goal?,window?,offset?,shift?,fastMs?,machine?,linked?} or {} to remove. Linked charts generate Start and Shift music. Use replaceMusic to confirm replacing independent music. Supply startClip or shiftClip to edit music independently. fromMusic derives unlinked notes from the clips. Preview first. A MIDI song and optional track replace notes using lane keys. Edit a tile game as one undo step. Set width (3–192 columns) and height (3–64 rows). Set goal to collectAll (default) or rules (optional gems, use finish in the graph). Set objective to up to 28 characters for rules mode. Apply strokes [{layer,x,y,mark,width?,height?}] and sprites [{frame,recipe,edits?}] from asset.generators, [{frame,pixels}] (64 digits 0–7 for Transparent, Cream, Gold, Teal, Ink, Coral, Chestnut, Ice) or [{frame,edits}] (sprite.compose drawing edits on one 8x8 frame mapped to the tile palette) with zero-based coordinates and frame indices. Cropping requires confirmCrop=true.","revision:integer ?assign:object ?brush:object ?pit:object ?title ?goal ?objective ?sound:boolean ?width:integer ?height:integer ?strokes:array ?sprites:array ?preview:boolean ?confirmCrop:boolean ?beatmap:object ?song:object ?track:integer ?startClip ?shiftClip ?fromMusic:boolean ?replaceMusic:boolean");
    add("hud.inspect","List UI Designer layers with their triggers, node IDs, coordinates, content and panel buttons.");
    add("hud.edit","Add or patch UI Designer layers, or remove with {nodeId,remove:true} in one edit. Use nodeId for updates. New HUD fields: label, type, content, x, y. For wind use content right or up and x 0-224. Panels: type, title, portrait, buttons [{label,signal}]. Optional trigger start, interact or signal:name on creation.","revision:integer layers:array ?preview:boolean");
    add("graph.route_result","Route a typed call once. Use success (nonzero) and denied (zero), or for int use cases [{value:integer,name:string}] with 1–8 distinct integers and optional fallback. Choose unused function names. Forwards outer inputs and keeps the original typed node ID.","revision:integer ?index:integer ?nodeId ?success ?denied ?wrapper ?cases:array ?fallback ?preview:boolean");
    add("graph.save_group","Save connected rules with their functions, signals, timers and answer handlers under a new project group name. Select by nodeIds or indices. Preview before confirm=true. Use the returned key with graph.insert_preset.","revision:integer name ?nodeIds:array ?indices:array ?preview:boolean ?confirm:boolean");
    add("graph.list","Fire projectile nodes expose projectile settings. Fly formation nodes expose flight {x,y,width,height,offsetX,offsetY,durationMs}. Start timer nodes include delayMs. Sample flightPreview {index or nodeId,ms?,wing?} with phase-relative milliseconds and optional hit area name for wing highlighting. Use project=true with search to return results across rooms (including the current graph draft) and errors for unreadable rooms. Open the room with project.open_level and use graph.open_editor with direction=only to focus. Optional search filters rule matches by words or #number, returning matching action indices in explorer order. For adventure rooms returns action chains, catalog and destinations. Use the revision-scoped index with graph.update_node, graph.add_step or graph.remove (indices). Return objectIds on nodes referencing props directly or via their trigger for object.inspect. Return objectTriggers with structured defaults (also in catalog watch.choices, with firstActions for graph.add_step), searchable catalog, notes, code (local override), levelCode (shared definition), builtInCode, persistent nodeId, revision-scoped index, parameters, arguments, ports and rule order. Use input or shareFrom in graph.update_node to connect.","?search ?project:boolean ?flightPreview:object");
    add("graph.presets","List built-in and project groups, clips and prop behaviors. Use keys for graph.insert_preset or object.behavior and clip and family for graph.place_clip. With nodeId or index, wires.objectTriggers lists eligible upstream triggers. Wires also lists compatible inputSources, outputTargets and valueTargets by node ID, addTypes for new outputs, addOperations and inputOperations keyed by node type for compatible new operations, stepActions for immediate graph.add_step, and linkedActions for graph.add_step with shareValue=true. Also lists matching named choices from the scene, project and built-ins for graph.update_node.","?nodeId ?index:integer");
    add("graph.insert_preset","Insert a built-in or project group by key from graph.presets, isolating its definitions and timers.","revision:integer key ?preview:boolean");
    add("graph.append","Append a connected set of nodes. Same shape as graph.apply. Input indices refer to the combined graph.","revision:integer nodes:array ?preview:boolean");
    add("graph.duplicate","Duplicate selected nodes with fresh IDs, preserving internal links and action order.","revision:integer ?indices:array ?nodeIds:array ?preview:boolean");
    add("graph.remove","Remove nodes and newly unused parents. Removing one simple condition reconnects its steps. scope=node (default), rule (include dependent steps and Else), subgraph (unused Function entry). Preview returns removedNodeIds.","revision:integer ?scope ?indices:array ?nodeIds:array ?preview:boolean");
    add("graph.reorder","Move an action earlier or later by one rule without changing its inputs or coordinates.","revision:integer ?index:integer ?nodeId direction ?preview:boolean");
    add("graph.add_step","In tiles, parallax takes background speed percent (0–100),rain streaks (0–48) for platform maps. retryPost takes X,Y above ground at start. travelPercent takes value 1–100 for grounded travel and continuous patrols. Use lowPower on/off, save/load/deleteSave with value slot name, setSetting with value music=0, sound=1, lowPower=0 or difficulty=2, getSetting or deleteSetting with value name. Adventure op reply adds a child choice with dialogue {label,verb,pages:[{speaker,text}],once,fallback,repeat}. Adventure op motion takes cue {actor:slot,state,route:1..32 for walk,when:before|after|page number as string,ticks:1..60}. Supply objectId and trigger from graph.list objectTriggers defaults to add an independent object trigger with its first action. Returns triggerId. To replace a compatible input, use op=watch with nodeId, objectId and trigger. Add Action appends to the selected Action or Else branch, another node or an objectId outcome (object, success, denied, contact). With shareValue=true choose an op from graph.presets wires.linkedActions and a source node to add a linked action on the same branch. Omit value to use the branch prop for prop actions and the graph.list default, then select a clip with graph.update_node choice. Optional delayMs creates a timer. Prop actions on outcomes take just the payload. lob value is propId|dx,dz,rise,arc,ms,bouncePercent,contactTest,hit,miss (relative cm, integer expressions). attach takes childId|parentId at unconditional start.","revision:integer op ?cue:object ?dialogue:object ?value ?nodeId ?index:integer ?objectId ?trigger:object ?outcome ?delayMs:integer ?shareValue:boolean ?preview:boolean");
    add("graph.split_branches","Turn a condition with Action and Else into calls to two named, editable subgraphs.","revision:integer ?index:integer ?nodeId ?preview:boolean");
    add("graph.extract","Extract consecutive actions by nodeIds or indices into one subgraph and leave a call at their original position.","revision:integer ?indices:array ?nodeIds:array name ?preview:boolean");
    add("graph.rename","Rename a subgraph and its callers.","revision:integer current name ?preview:boolean");
    add("graph.place_clip","Drop a clip of family Music or Sound FX on a trigger, condition or same-type clip by index. Omit index to add a rule. x and y position new rules.","revision:integer family clip ?index:integer ?nodeId ?x:number ?y:number ?preview:boolean");
    add("graph.check","Validate current or supplied nodes and report graph diagnostics.","?nodes:array");
    add("graph.draft","Preview the pending visual scene graph with operation apply or discard. Repeat with the preview digest, revision and confirm=true. Applying uses one Undo step.","operation ?revision:integer ?digest ?confirm:boolean");
    add("graph.apply","Replace nodes as one edit. Each node has type (trigger/condition/action/else), op, value, input (index), x, y. Read graph.list first. Structured flight and delayMs override value. Optional flightPreview as in graph.list.","revision:integer nodes:array ?preview:boolean ?flightPreview:object");
    add("graph.set_parameters","Edit all matching Function entries. Pass an ordered array of {name,type} with int, bool, item, music or fx. Give quantity can use arg.item=arg.quantity. Return type is int or bool. Calls and bodies must still validate. Use graph.apply for simultaneous changes.","revision:integer ?nodeId ?index:integer parameters:array ?returnType ?preview:boolean");
    add("graph.set_arguments","Edit a typed call by nodeId or index. Pass arguments keyed by parameter name. Use {item: Coin}, {family: Music or Sound FX, clip: Name|ms|Hz,Hz}, an integer, bool, expression or matching arg.name.","revision:integer ?index:integer ?nodeId arguments:object ?resultCounter ?preview:boolean");
    add("graph.update_node","On Fire projectile patch projectile {actor,pattern (single/burst/spread),speed,damage,intervalMs (0 fires once),warningMs,sprite (0 pollen or 1–255 tile)}. On Fly formation patch flight {x,y,width,height,offsetX,offsetY,durationMs} with integer fields. On Start timer set delayMs. Optional flightPreview as in graph.list. Replace the dialogue object on a say node using graph.list. Page fields key, text, speaker, expression, color, position, portrait. Give uses item and recipient. Combine uses item, pair, result. Adventure op motion takes cue {actor:slot,state,route:1..32 for walk,when:before|after|page number as string,ticks:1..60}. Move with x and y, optional grid (0 for free or 4 to 128) and indices for additional nodes to translate with the anchor. Address by nodeId or index. Adventure nodes accept x and y to position a node, or input to move a requirement or effect after a compatible node within the same hotspot. Supply trigger from graph.list objectTriggers to replace a trigger, including trigger.objectId to choose a new prop. For Edit Code send code or resetCode=true separately, codeScope node (default) or level (same operation, local overrides win). Use operation(value), original(), counter assignments or if/else with one indented action each. Preview returns affectedNodeIds. For cutscene set sequence {name,duration,frames} in ms or {name,duration,sources:{id:{name,duration,frames}},clips:[{source,start,length,in,out,loops,bind,aim,target,point,relative}],muted,locked}. Shared source IDs update together. insertKeyMs samples a pose on track (camera by default, player or prop UUID). shareFromId links entire cutscenes across triggers. Optional sequence.setRoom is a saved 3D project level for this action only (camera and cues), omit for current level. Only source and start required per placement. Camera aim point/object/follow/path/orbit, point [x,z], target or bind prop UUID. Optional camera field 8 [[inX,inZ,inHeight],[outX,outZ,outHeight]] for Bezier offsets. Preview returns baked frames. Poses [ms,camera or prop UUID,x,z,height,yaw,scale], cues [ms,message or music or sound,text or clip]. Pass choice with a label from graph.presets for this node to select a named value. Use inputId and shareFromId for persistent connections. stepMs sets clip timing. shareFrom links to a compatible node index, -1 detaches.","revision:integer ?index:integer ?nodeId ?projectile:object ?flight:object ?delayMs:integer ?flightPreview:object ?op ?cue:object ?dialogue:object ?value ?trigger:object ?sequence:object ?insertKeyMs:integer ?track ?choice ?note ?code ?codeScope ?resetCode:boolean ?stepMs:integer ?shareFrom:integer ?shareFromId ?input:integer ?inputId ?x:number ?y:number ?grid:integer ?indices:array ?preview:boolean");
    add("graph.open_editor","For a selection without a dialog use index with direction only, upstream or downstream. preview=true returns indices without navigating. Otherwise select a node by nodeId or index and open its editor. For adventure steps use index from graph.list. Cutscenes open in the cutscene panel. Use editCode=true to open Edit Code or combine it with preview=true to inspect location (function and rule number where applicable), source, rulePreview and searchable choices (group, label, detail, code) without opening. Use the resulting source with graph.update_node to check or apply.","?index:integer ?nodeId ?revision:integer ?editCode:boolean ?direction ?preview:boolean");
    for(auto kind:{"music","fx"}) {
        const auto prefix=QString("audio.")+kind;
        add(prefix+".add","Add a game clip. replace=true sets the unique unconditional rule for trigger (default start for music, pickup or hit for FX). source={song,track,channel,mode,startMs} preserves the editable project arrangement. saveScene=true explicitly saves the current file. Preview first.","revision:integer clip ?trigger ?once:boolean ?replace:boolean ?source:object ?saveScene:boolean ?preview:boolean");
        add(prefix+".edit","Read clip and editable source by nodeId alone. Supply clip and revision to update it. Optional project source={song,track,channel,mode,startMs}. saveScene=true explicitly saves the current file. Clip alone opens Audio Studio.","?clip ?nodeId ?revision:integer ?preview:boolean ?source:object ?saveScene:boolean");
    }
    if(studio_tracker::available()) add("tracker.read","Import XM, MOD, S3M, IT or another module as one MIDI track per column. Pass song to midi.convert.","path");
    add("audio.shared","Inspect shared clips and exact saved scene nodes. operation inspect (default, supply clipId to include its MIDI source), create (family music or fx and clip, or room and nodeId), duplicate, update (clip or name), link or unique (room and nodeId), remove unused, undo last shared edit, or locate a room and nodeId. Use clipId for shared items. For writes supply revision, preview=true then repeat with confirm=true and digest. Optional source preserves MIDI. Use midi.render for preview.","?operation ?revision:integer ?family ?clip ?name ?source:object ?room ?nodeId ?clipId ?preview:boolean ?confirm:boolean ?digest");
    add("audio.arrange","Build or inspect a 480 PPQ timeline from clip or source.arrangement={version:1,tempoUs,patterns:[{name,events:[[Hz,ticks,tie]]}],order:[pattern index],loopStart,loopEnd}. Positions and indices start at zero. End exclusive. Optional edit.operation: addPattern(label), duplicate/rename(pattern,label), removePattern(pattern), place(pattern,position), removeUse(position), move(position,to), markers(loopStart,loopEnd), tempo(tempoUs), insert/set(pattern,index,hz,ticks,tie), remove/quantize/transpose(pattern,index,count,grid or semitones), repeat(pattern,index,count), arpeggio/vary(pattern,index,count,semitones from -12 to 12 except zero). Returns a new clip, source, limits, events including unused patterns, audible for one pass and loopAudible for the repeating region. Keep the prior source for Undo. Preview with midi.render, apply via audio.music or audio.fx add/edit.","?clip ?name ?source:object ?edit:object");
    add("audio.note","Inspect a run of identical game steps at zero-based step. Set start, length or hz to move or resize it. Returns a new clip without replacing adjacent pitches.","clip step:integer ?start:integer ?length:integer ?hz:integer");
    add("midi.notes","Use remove=note with index or remove=track with track to remove a paired note or whole track. For a range use track, start, exclusive end, grid, strength 0–100, swing 0–75, transpose ±36 and velocity 0–127 (0 preserves). For drums use track, channel 9, start, grid and hits [[key,step 0–15,velocity]], zero deletes. List paired notes, quantize with grid ticks (optional track and channel), or edit by the returned index from the same song. Set start and exclusive end in absolute ticks and key 0-127. Returns an edited copy. Read fresh indices after an edit.","song:object ?remove ?index:integer ?start:integer ?end:integer ?key:integer ?grid:integer ?track:integer ?channel:integer ?strength:integer ?swing:integer ?transpose:integer ?velocity:integer ?hits:array");
    add("midi.lane","Inspect or edit one MIDI controller lane on a zero-based track and channel. Use controller 0–127 or -1 for pitch bend. Set operation to inspect, ramp or clear. Set smooth for eased ramps. Inclusive tick range, values 0–127 or 0–16383 for bend. Returns a new song.","song:object track:integer channel:integer controller:integer ?operation ?start:integer ?end:integer ?from:integer ?to:integer ?spacing:integer ?smooth:boolean");
    add("midi.read","Read a .mid or .midi as tracks of [absolute tick, hexadecimal event] pairs. Set includeOriginal=true to retain the exact file in song.originalBase64 through edits and conversion with includeSource.","path ?includeOriginal:boolean");
    add("midi.write","Write edited events to a new MIDI file. Set original=true to export the exact file retained by midi.read with includeOriginal=true.","path song:object ?original:boolean");
    add("midi.convert","Set arrange=true for the complete single voice in ticks, including source. Otherwise preview conversion to a tone clip, including audible and omitted note indices. track and channel are zero-based, -1 mixes all. mode: high, low or arp. Omit stepMs to detect regular notes (fallback 125). includeSource returns the source for audio.music.add/edit or audio.fx.add/edit.","song:object name ?arrange:boolean ?stepMs:integer ?includeSource:boolean ?track:integer ?channel:integer ?mode ?startMs:integer");
    add("midi.from_clip","Convert Name|stepMs|Hz,... to an editable MIDI document.","clip");
    add("audio.chips","List available synth and emulated chip IDs.");
    add("audio.preview","Audition an audible game clip once using the music or fx preview chip without loading it into the draft.","clip family");
    add("midi.render","Render a song to a new PCM WAV using an ID from audio.chips. For Game preview supply clip and path only. With a T1 clip startTick auditions from the cursor.","?song:object ?clip ?startTick:integer path ?track:integer ?channel:integer ?chip");
    add("midi.vgm","Write chip register commands to VGM for sn76489, ym2413 or ym2612.","song:object path chip ?track:integer ?channel:integer");
    add("midi.ports","List MIDI ports, preferredInput and availableInput (virtual when disconnected). Set remember to an exact input (--mcp-device) or virtual with confirm=true to save the editor preference. Does not connect.","?remember ?confirm:boolean");
    add("midi.live","Status includes inputDisconnected, clockLosses and maxPollGapMs (host only). Use learn with target Play, Stop, Record, Loop, Panic, Rewind, Metronome or Clear and confirm. Open can enable thru (virtual + silent tests loopback) or receiveSysEx. Use sendSysEx with device matching exact open output, hex and confirm. Play accepts clockOut. Session operations: open with input=virtual or exact midi.ports input, output=silent (default), desktop or exact port, optional song and chip, monitorKeys=true for held desktop key previews. Hardware requires --mcp-device. Open, record, play and close require confirm=true. Use status, event (virtual channel message hex), stop, cancel, undo, redo or panic. Status includes held keys with velocities and the take elapsedMs, tick, events and recordedNotes. Record mode new, replace or overdub with zero-based track, firstNote, countIn beats, metronome, latencyMs, loopTicks or external clock (F8, FA, FB, FC and F2 position). Overdub monitors existing notes on desktop, respects mute and reports backingNotes. Play from startTick with track solo, channel and mute array. Snapshot returns the current song without stopping. Stop closes held notes and commits. Close releases ports.","operation ?input ?output ?song:object ?chip ?hex ?confirm:boolean ?monitorKeys:boolean ?track:integer ?channel:integer ?mute:array ?mode ?startTick:integer ?countIn:integer ?loopTicks:integer ?latencyMs:integer ?firstNote:boolean ?clock:boolean ?metronome:boolean ?clockOut:boolean ?thru:boolean ?receiveSysEx:boolean ?device ?target");
    add("play.breakpoint","Inspect the scene breakpoint. Set row (1-based graph.list rule or adventure node number, 0 clears) with revision and optional preview. At a break use operation step, resume or clear. Armed input/start returns queued, poll play.inspect for debug state.","?revision:integer ?row:integer ?operation ?preview:boolean");
    add("play.set_counter","Edit a gameplay counter in paused Play only. Does not change the scene.","name value:integer");
    add("play.start","Start or resume Play Scene. For a fresh session use mode debug or separate. Adventure rooms support mode debug. Use adventure.king debug to seed items or start at a node. When queued, poll play.inspect for debug.paused or completion.","?mode");
    add("play.focus","Enable or disable Focus game for an active 3D scene in the main window.","enabled:boolean");
    add("play.pause","Pause scene playback.");
    add("play.stop","Stop scene playback.");
    add("play.route","Tile Play Inspector route from a clean level start, in fixed 20 ms steps for up to 30 seconds. Supply revision and operation record, replay, compare (live second take), stop, save, load, clear (memory only) or restore (undo clear). Save and load require a name beside the saved scene, without .route.json. Save never overwrites. Preview validates only. Use play.input during record or compare, then poll play.inspect for route and first difference. For build.play use fromRecording, saveProject (name and route), or loadProject (name), stored as name.trail.json beside the project.","revision:integer operation ?name ?preview:boolean ?route:object");
    add("play.input","Send a game key such as Return, Right, Space or E. mode: press, release or tap. When queued, poll play.inspect for debug.paused or completion.","key ?mode");
    add("play.inspect","Read debug state, tile mode, position, score, tile.profile timings, recent rules, active clips, queuedMusic, musicGain, musicMarkerBeats, effectPriority, effectDecision, remaining FX time, variables, timers and liveValues by graph index. During scene play, state.bag maps inventory names to quantities. Streamed rooms report active, placed and streamRadius. Tile routes include the first difference. Set includeRoute to return the recorded frames.","?includeRoute:boolean");
    add("build.check","Check the SD player and data without installing. Report size and whether mpy-cross compiled the player.");
    add("build.package","Use preview=true to inspect the Games entry, player, SD data, savePath and checkpointSchema without writing. ZIP names never set the app ID. Write a new playable ZIP using path or a named profile. Returns the output path, compiled status, player and data paths and hashes. Review any memory warning before allowLarge=true.","?path ?profile ?allowLarge:boolean ?preview:boolean");
    add("build.checkpoint","Review a previousPackage ZIP against the current Game Flow. Optionally inspect a .flow.sav checkpoint. Status is compatible, reviewable, incompatible or unknown. Preview with a new .flow.sav destination, then repeat with reviewDigest and confirm=true to write only a reviewed migration copy. Workspace files only. No USB access.","revision:integer ?previousPackage ?checkpoint ?destination ?preview:boolean ?reviewDigest ?confirm:boolean");
    add("build.profile","Use remove=true with name and preview or confirm to forget a profile. List workspace package profiles or save and activate a named folder. Use confirm=true and overwrite=true to replace.","?name ?path ?remove:boolean ?preview:boolean ?confirm:boolean ?overwrite:boolean");
    add("build.header","Export the current 3D scene and materials in a new folder. Stream scenery controls paging. Preview returns active at spawn, placed and streamRadius. Use a simple C++ identifier for name.","revision:integer path name ?preview:boolean");
    add("build.devices","List connected PicoCalc USB ports. Requires --mcp-device.");
    add("build.play","Verify both SD files, test the installed PicoCalc game, then reset. Preview first. Use --mcp-device with port, preview digest and confirm=true. keys is a space-separated sequence of deviceKeys from project.boards (Delete for PicoCalc Delete, Backspace exits), center, colon or wait with optional :ms holds. End with back to check desktop return and relaunch with desktop network checks off. capture returns a PNG in base64 before Back. Running the game can change its saves. For isolated tile Game Flow replay instead specify target desktop, simulator or device and route {steps:[{key,ms,repeat,checkpoint}]} or {example:honeybound}. Use Wait to release. Checkpoints are optional per step. Preview then confirm with digest and routeDigest. Reuse returned route as a reference. Set trace=true to measure per-tick timings separately from game time. Simulator and device also report stage costs, sprite misses and heap samples. See profile.updateUs, profile.intervals by checkpoint and profile.blocks for stage totals. Simulator needs PICOWARE_ROOT.","revision:integer ?port ?digest ?confirm:boolean ?keys ?capture:boolean ?allowLarge:boolean ?route:object ?target ?routeDigest ?trace:boolean");
    add("build.install","Preview appId, sdPath, dataPath, savePath, checkpointSchema, compiled status, moduleDigest, dataDigest and a combined digest without USB access. Installation requires --mcp-device, port, digest from preview and confirm=true. Only approve a specific replacement or legacy backup by its returned checksum.","revision:integer ?port ?digest ?confirm:boolean ?approved ?legacyApproved ?allowLarge:boolean");
    add("build.app","Write a self-contained .py source file. Use build.package for a compiled player and separate SD data. Review any memory warning before allowLarge=true.","path ?allowLarge:boolean");
    if(ui) {
        add("studio.command","Queue an interactive editor command by ID, including dialog-based commands.","id:integer");
        add("ui.list","List visible controls in the active window. IDs expire with their widgets.");
        add("ui.key","Queue a key combination, such as Shift+F10, for a visible control.","id:integer key");
        add("ui.pointer","Click or drag within a visible control. Coordinates are relative to that control.","id:integer x:integer y:integer ?endX:integer ?endY:integer ?right:boolean ?shift:boolean");
        add("ui.invoke","Click a button or set a field by ID. For lists and combos pass a zero-based row.","id:integer ?text ?row:integer ?number:number");
    }
    return tools;
}

QSet<QString> toolNames(bool ui) {
    QSet<QString> result;
    for(const auto &item:catalogue(ui)) result.insert(item.toObject()["name"].toString());
    return result;
}

static QString validate(const Object &schema,const Object &args) {
    const auto fields=schema["properties"].toObject();
    for(auto key:schema["required"].toArray())
        if(!args.contains(key.toString())) return "Missing "+key.toString();
    for(auto i=args.begin();i!=args.end();++i) {
        auto type=fields[i.key()].toObject()["type"].toString();
        const auto v=i.value();
        if((type=="string" && v.isString()) || (type=="number" && v.isDouble()) ||
           (type=="integer" && v.isDouble() && v.toDouble()==v.toInt()) ||
           (type=="array" && v.isArray()) || (type=="boolean" && v.isBool()) ||
           (type=="object" && v.isObject())) continue;
        return "Invalid argument "+i.key();
    }
    return {};
}

class Server : public QObject {
    const Array tools;
    QHash<QString,Object> schemas;
    Handler dispatch;
    QByteArray buffer;
    bool initialized=false,discard=false,closed=false;
    const bool interactive;
    void disconnected() {
        closed=true;
        // A headless client cannot answer a close confirmation. Keep any
        // recovery copy intact and never overwrite a scene on disconnect.
        if(interactive)QCoreApplication::quit();
        else QCoreApplication::exit(0);
    }
    void send(const Object &response) {
        auto bytes=QJsonDocument(response).toJson(QJsonDocument::Compact)+'\n';
        if(std::fwrite(bytes.constData(),1,bytes.size(),stdout)!=size_t(bytes.size()) || std::fflush(stdout))
            disconnected();
    }
    void request(const QByteArray &line) {
        QJsonParseError parse;
        auto body=QJsonDocument::fromJson(line,&parse).object();
        const auto id=body.value("id");
        Object response{{"jsonrpc","2.0"},{"id",id.isUndefined()?QJsonValue(QJsonValue::Null):id}};
        auto fail=[&](int code,const QString &message){
            response["error"]=Object{{"code",code},{"message",message}};
            send(response);
        };
        if(parse.error) return fail(-32700,"Invalid JSON");
        if(body["jsonrpc"]!="2.0" || !body["method"].isString()) return fail(-32600,"Invalid request");
        if(id.isUndefined()) return;
        if(!id.isString() && !(id.isDouble() && id.toInteger()==id.toDouble())) {
            response["id"]=QJsonValue::Null;
            return fail(-32600,"Invalid request ID");
        }
        if(body.contains("params") && !body["params"].isObject()) return fail(-32602,"Expected params object");
        const auto method=body["method"].toString();
        const auto params=body["params"].toObject();
        Object result;
        if(method=="initialize") {
            auto version=params["protocolVersion"].toString();
            if(!QStringList{"2024-11-05","2025-03-26","2025-06-18","2025-11-25"}.contains(version)) version="2025-11-25";
            result={{"protocolVersion",version},{"capabilities",Object{{"tools",Object{}}}},
                    {"serverInfo",Object{{"name","pico-scene-studio"},{"version",STUDIO_VERSION}}}};
            initialized=true;
        } else if(method=="ping") {}
        else if(!initialized) return fail(-32002,"Initialize first");
        else if(method=="tools/list") result={{"tools",tools}};
        else if(method=="tools/call") {
            auto name=params["name"].toString();
            auto args=params["arguments"].toObject();
            const auto schema=schemas.value(name);
            if(schema.isEmpty()) return fail(-32602,"Unknown tool");
            auto issue=validate(schema,args);
            if(!issue.isEmpty() || (params.contains("arguments") && !params["arguments"].isObject()))
                return fail(-32602,issue.isEmpty()?"Expected arguments object":issue);
            auto data=dispatch(name,args);
            result={{"structuredContent",data},{"isError",data.contains("error")},
                    {"content",Array{Object{{"type","text"},{"text",QString::fromUtf8(QJsonDocument(data).toJson(QJsonDocument::Compact))}}}}};
        } else return fail(-32601,"Method not found");
        response["result"]=result;
        send(response);
    }
    void read() {
        if(closed)return;
        char chunk[65536];
#ifdef Q_OS_WIN
        DWORD available=0;
        if(!PeekNamedPipe(GetStdHandle(STD_INPUT_HANDLE),nullptr,0,nullptr,&available,nullptr)) return disconnected();
        if(!available) return;
        int n=_read(0,chunk,qMin<DWORD>(sizeof(chunk),available));
#else
        auto n=::read(0,chunk,sizeof(chunk));
        if(n<0 && (errno==EINTR || errno==EAGAIN)) return;
#endif
        if(n<=0) return disconnected();
        constexpr qsizetype limit=32*1024*1024;
        const char *from=chunk,*end=chunk+n;
        while(from<end && !closed) {
            const auto newline=static_cast<const char *>(std::memchr(from,'\n',end-from));
            const auto count=(newline?newline:end)-from;
            if(!discard) {
                if(count>limit-buffer.size()) {
                    buffer.clear();
                    discard=true;
                    send({{"jsonrpc","2.0"},{"id",QJsonValue::Null},
                          {"error",Object{{"code",-32700},{"message","Request exceeds 32 MiB"}}}});
                } else buffer.append(from,count);
            }
            if(!newline)break;
            from=newline+1;
            if(!std::exchange(discard,false)) {
                auto line=std::exchange(buffer,{});
                if(!line.trimmed().isEmpty()) request(line);
            }
        }
    }
public:
    Server(QWidget *window,Handler handler,bool ui):QObject(window),tools(catalogue(ui)),dispatch(handler),interactive(ui) {
        for(const auto tool:tools) {
            const auto entry=tool.toObject();
            schemas.insert(entry["name"].toString(),entry["inputSchema"].toObject());
        }
#ifdef Q_OS_WIN
        _setmode(0,_O_BINARY);
        _setmode(1,_O_BINARY);
        auto *timer=new QTimer(this);
        connect(timer,&QTimer::timeout,this,[this]{read();});
        timer->start(10);
#else
        // Handle a missing reader through send(), including pipelined requests.
        std::signal(SIGPIPE,SIG_IGN);
        auto *input=new QSocketNotifier(0,QSocketNotifier::Read,this);
        connect(input,&QSocketNotifier::activated,this,[this,input]{
            input->setEnabled(false);
            read();
            if(!closed)input->setEnabled(true);
        });
#endif
    }
};
void serve(QWidget *window,Handler handler,bool ui) {new Server(window,handler,ui);}
}
