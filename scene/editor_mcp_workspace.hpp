#include "saved_items.hpp"
#pragma once
#include "pie_layout.hpp"
#include <QTemporaryDir>
#include <QTextDocument>

QJsonObject Editor::workspaceTool(const QString &name,const QJsonObject &args,const QString &root) {
    using namespace studio_mcp;
    using Obj=QJsonObject;
    using Arr=QJsonArray;
    const auto label=args["name"].toString().trimmed();
    const auto preview=args["preview"].toBool();
    const auto confirm=args["confirm"].toBool();
    const auto target=path(root,args["path"].toString());
    if(name=="studio.welcome") {
        QSettings prefs("PicoGameEngine","SceneStudio");
        if(args.contains("showOnStartup")) {
            auto result=editorSettings().update({{"welcome",args["showOnStartup"]}},preview,confirm);
            if(result.contains("error"))return error(result["error"].toString());
        }
        Arr recent;
        for(const auto &file:prefs.value("files/recent").toStringList()) {
            const auto checked=path(root,file);
            if(!checked.isEmpty() && QFileInfo(checked).isFile()) recent.append(checked);
        }
        return {{"recent",recent},{"showOnStartup",preview && args.contains("showOnStartup")?args["showOnStartup"].toBool():prefs.value("files/welcome",false).toBool()},
                {"actions",Arr{"project.create","project.open","scene.open","studio.help"}}};
    }
    if(name=="studio.walkthrough") {
        const auto step=args["step"].toInt();
        if(args.contains("step")) {
            if(step<1 || step>walkthrough.size()) return error("Choose a step from the walkthrough.");
            walkthroughAction->trigger();
            if(!currentTour) return error("Walkthrough is unavailable.");
            currentTour->selectStep(step);
        }
        Arr steps;
        for(const auto &s:std::as_const(walkthrough))
            steps.append(Obj{{"title",s.title},{"instruction",s.instruction},{"button",s.button}});
        return {{"steps",steps},{"visible",currentTour && currentTour->isVisible()}};
    }
    if(name=="studio.log") {
        int count=args["lines"].toInt(100);
        if(count<1 || count>500) return error("Choose 1–500 session lines.");
        const bool open=args["openFolder"].toBool();
        if(open) {
            if(!confirm || !qApp->arguments().contains("--mcp-ui")) return error("Opening the folder requires --mcp-ui and confirm=true.");
            if(!StudioLog::openFolder()) return error("Could not open the Studio log folder.");
        }
        return {{"lines",Arr::fromStringList(StudioLog::sessionLines(count))},{"opened",open}};
    }
    if(name=="studio.repeat") {
        const auto operation=repeatCommand?repeatCommand->property("repeatTool").toString():QString();
        const auto enabled=repeatCommand && repeatCommand->isEnabled() && !operation.isEmpty();
        Obj info{{"tool",operation},{"available",enabled}};
        if(confirm) {
            if(!enabled) return error("Run Check project, Check Game Compatibility or Debug Scene first.");
            Obj input;
            if(operation=="play.start") input["mode"]="debug";
            auto result=tool(operation,input,root);
            if(result.contains("error")) return result;
            info["result"]=result;
        }
        return info;
    }
    if(name=="studio.quit") {
        if(!confirm || isWindowModified() || nodeEditor->designerPending() || toolShelf->count() || spriteShelf->count())
            return error("Finish any open forms and save edits before confirming Quit.");
        QTimer::singleShot(0,this,[this,expected=revision] {
            if(expected==revision && !isWindowModified() && !stop->isEnabled() && !projectPlayer &&
               !nodeEditor->pending() && !nodeEditor->designerPending() && !toolShelf->count() && !spriteShelf->count() &&
               !QApplication::activeModalWidget()) close();
        });
        return {{"queued",true}};
    }
    if(name=="studio.about") return {{"name",qApp->applicationName()},{"version",qApp->applicationVersion()},
        {"deviceAccess",mcpDevice},{"interactive",qApp->arguments().contains("--mcp-ui")}};
    if(name=="studio.help") {
        Arr results;
        const auto search=args["query"].toString().trimmed();
        const auto article=args["article"].toString();
        QDir guide(":/help");
        for(const auto &file:guide.entryList({"*.html"},QDir::Files,QDir::Name)) {
            if(!article.isEmpty() && article!=file) continue;
            QFile input(guide.filePath(file));
            if(!input.open(QIODevice::ReadOnly)) continue;
            QTextDocument doc;
            doc.setHtml(QString::fromUtf8(input.readAll()));
            const auto title=doc.metaInformation(QTextDocument::DocumentTitle);
            const auto body=doc.toPlainText();
            if(!article.isEmpty()) return {{"article",file},{"title",title},{"text",body}};
            if(search.isEmpty() || title.contains(search,Qt::CaseInsensitive) || body.contains(search,Qt::CaseInsensitive))
                results.append(Obj{{"article",file},{"title",title}});
        }
        if(!article.isEmpty()) return error("Choose a guide article from studio.help.");
        return {{"articles",results}};
    }
    if(name=="studio.panels") {
        if(args.contains("nodeGrid") && !studio_nodes::validGrid(args["nodeGrid"].toInt()))
            return error("Choose a grid spacing of 4 to 128.");
        const QMap<QString,CanvasPanel*> available{{"tools",toolShelf->panel},{"audio",audioPanel},
            {"designer",designerPanel},{"cutscene",cutscenePanel},{"help",helpPanel},{"nodes",nodePanel},{"inspector",playInspector},
            {"properties",inspectorPanel},{"assets",libraryPanel},{"objects",panels.first()}};
        if (args.contains("dock") || args.contains("workspace")) {
            for (auto key:args.keys()) {
                if (!QStringList{"dock","panel","target","edge","index","preview","confirm","workspace"}.contains(key))
                    return error("Send dock operations separately from panel and graph toggles.");
            }
            if (args.contains("workspace")) {
                if (args["workspace"]!="mesh" || (args.contains("dock") && !preview && !confirm))
                    return error("Use workspace=mesh and preview or confirm saved Asset Editor changes.");
                author::Workspace workspace(this,library,{},-1);
                return workspace.dockCommand(args);
            }
            Obj request=args;
            QMap<QString,QWidget *> ids{{"sprite",spriteShelf->panel},{"problems",problems},
                {"rooms",roomsDock},{"explorer",roomsDock},{"terrain",terrainPanel}};
            for (auto it=available.cbegin();it!=available.cend();++it) ids[it.key()]=it.value();
            for (auto field:{"panel","target"}) {
                auto key=args[field].toString();
                if (ids.contains(key)) request[field]=ids[key]->objectName();
                if (request.value(field)==terrainPanel->objectName() && (scene.arena || scene.tiles || stop->isEnabled()))
                    return error("Terrain is unavailable in this workspace.");
            }
            return dock_groups::command(this,request);
        }
        for (auto key:{"target","index","edge","preview","confirm"})
            if (args.contains(key)) return error("Supply a dock operation.");
        if(args.contains("spriteTab")) {
            int tab=args["spriteTab"].toInt(-1);
            if(tab<0 || tab>=spriteShelf->count() || args.contains("panel") || args.contains("toggle") || args.contains("open"))
                return error("Choose an existing spriteTab without a panel toggle.");
            spriteShelf->showForm(spriteShelf->form(tab));
        }
        if(args.contains("panel") || args.contains("open") || args.contains("toggle")) {
            const auto key=args["panel"].toString();
            auto *panel=available.value(key);
            auto *action=panel ? panel->toggleAction() : panelShortcuts.value(key);
            if(!action || args.contains("open")==args.contains("toggle") ||
               (args.contains("toggle") && !args["toggle"].toBool()))
                return error("Choose a panel and supply either open or toggle=true.");
            if(!action->isEnabled() || !action->isVisible() ||
               (panel && scene.tiles && !sharedPanels.contains(panel)) ||
               (key=="terrain" && (scene.arena || scene.tiles || stop->isEnabled())))
                return error("This panel is unavailable in the current workspace.");
            const bool show=args.contains("toggle") ? !action->isChecked() : args["open"].toBool();
            if(show && key=="worldMap" && !action->isChecked() && nodeEditor->pending())
                return error("Apply or discard pending node edits before opening the world map.");
            if(panel && show) panel->open();
            else if(action->isChecked()!=show) action->trigger();
        }
        if(args.contains("nodeGrid"))nodeEditor->setNodeGrid(args["nodeGrid"].toInt());
        if(args.contains("snapNodes"))nodeEditor->snapNodes->setChecked(args["snapNodes"].toBool());
        for(auto key:{"expanded","minimap"}) if(args.contains(key)) {
            auto *action=QString(key)=="expanded"?nodeEditor->expandGraph:nodeEditor->minimap;
            if(action->isChecked()!=args[key].toBool())action->trigger();
        }
        Obj state;
        for(auto it=available.begin();it!=available.end();++it) state[it.key()]=it.value()->toggleAction()->isChecked();
        for(auto it=panelShortcuts.begin();it!=panelShortcuts.end();++it) state[it.key()]=it.value()->isChecked();
        Arr tabs;
        for(int i=0;i<toolShelf->count();++i) tabs.append(toolShelf->tabText(i));
        Arr spriteTabs;
        for(int i=0;i<spriteShelf->count();++i)spriteTabs.append(spriteShelf->tabText(i));
        auto layout=dock_groups::command(this,{});
        return {{"docks",layout["docks"]},{"dockGroups",layout["dockGroups"]},{"panels",state},{"spriteTabs",spriteTabs},{"spriteTab",spriteShelf->currentIndex()},{"cutscene",nodeEditor->cuts->state()},{"tools",tabs},{"expanded",nodeEditor->expandGraph->isChecked()},
                {"minimap",nodeEditor->minimap->isChecked()},{"snapNodes",nodeEditor->snapNodes->isChecked()},{"nodeGrid",nodeEditor->nodeGrid}};
    }
    if(name=="studio.pie") {
        const auto key=args["context"].toString();
        if(args.contains("commands") && key.isEmpty()) return error("Choose a pie context.");
        Arr contexts;
        for(int i=0;i<int(PieContext::Count);++i) {
            const auto ctx=PieContext(i);
            const auto &def=pieDefinition(ctx);
            if(!key.isEmpty() && key!=def.key) continue;
            auto layout=loadPie(ctx);
            Arr choices;
            QMap<QString,PieCommand> known;
            for(auto cmd:def.available) {
                known.insert(pieKey(cmd),cmd);
                choices.append(Obj{{"key",pieKey(cmd)},{"label",pieLabel(ctx,cmd)},{"hint",pieHint(ctx,cmd)}});
            }
            if(args.contains("commands")) {
                layout.clear();
                for(auto value:args["commands"].toArray()) {
                    auto it=known.constFind(value.toString());
                    if(it==known.cend() || layout.contains(it.value())) return error("Unknown or duplicate pie command.");
                    layout.append(it.value());
                }
                if(layout.size()<2 || layout.size()>8) return error("Choose 2–8 commands.");
                if(!preview) {
                    if(!confirm) return error("Saving a pie menu requires confirm=true.");
                    savePie(ctx,layout);
                }
            }
            Arr saved,defaults;
            for(auto cmd:layout) saved.append(pieKey(cmd));
            for(auto cmd:def.defaults) defaults.append(pieKey(cmd));
            contexts.append(Obj{{"context",def.key},{"name",def.name},{"commands",saved},
                                 {"defaults",defaults},{"available",choices}});
        }
        if(contexts.isEmpty()) return error("Unknown pie context.");
        return {{"contexts",contexts}};
    }
    if(name=="build.header") {
        if(scene.tiles || QFileInfo::exists(target) || !QRegularExpression("^[A-Za-z][A-Za-z0-9_]{0,79}\\z").match(label).hasMatch())
            return error("Use a new folder and a simple name for a 3D scene.");
        HeaderStats stats;
        const auto bytes=generateHeader(scene,library,label,&stats);
        if(bytes.isEmpty()) return error("Could not generate the header.");
        const auto fileName=label+".hpp";
        if(!preview) {
            QTemporaryDir stage(QFileInfo(target).dir().filePath(".studio-header-XXXXXX"));
            if(!stage.isValid()) return error("Cannot prepare the export folder.");
            QString issue;
            if(!writeMaterials(stage.path(),scene,library,issue)) return error(issue);
            auto result=writeNew(stage.filePath(fileName),bytes);
            if(result.contains("error")) return result;
            if(!QDir().rename(stage.path(),target)) return error("Cannot publish the new header folder.");
            stage.setAutoRemove(false);
            lastOutput=QDir(target).filePath(fileName);
            buildLog="C++ header exported\n"+stats.summary()+"\nSaved to   "+lastOutput;
        }
        return {{"path",QDir(target).filePath(fileName)},{"bytes",bytes.size()},
                {"placed",stats.placed},{"active",stats.active},{"streamRadius",stats.radius}};
    }
    QSettings prefs("PicoGameEngine","SceneStudio");
    if(name=="build.profile") {
        prefs.beginGroup("packages");
        auto names=prefs.value("names").toStringList();
        if(args["remove"].toBool()) {
            if(args.contains("path") || (!confirm && !preview) || !names.contains(label) ||
                path(root,prefs.value(studio_commands::key(label)).toString()).isEmpty())return error("Choose a workspace profile and preview or confirm.");
            auto issue=saved_items::forget("profile",label,preview);
            if(!issue.isEmpty())return error(issue);
            names=prefs.value("names").toStringList();
        } else if(args.contains("name") || args.contains("path")) {
            if(preview)return error("Use preview with remove=true.");
            if(label.isEmpty() || label.size()>100 || target.isEmpty() || !QFileInfo(target).isDir())
                return error("Supply a profile name and an existing workspace folder.");
            if(!confirm || (names.contains(label) && !args["overwrite"].toBool()))
                return error("Use confirm=true and overwrite=true when replacing a profile.");
            setPackageProfile(label,target);
            names=prefs.value("names").toStringList();
        }
        Obj profiles;
        for(const auto &profile:names) {
            auto folder=prefs.value(studio_commands::key(profile)).toString();
            if(!path(root,folder).isEmpty() && QFileInfo(folder).isDir()) profiles[profile]=folder;
        }
        const auto active=prefs.value("active").toString();
        return {{"profiles",profiles},{"active",profiles.contains(active)?active:QString()}};
    }
    if(name!="studio.layout") return error("Unknown workspace operation.");
    if(args.contains("workspace")) {
        Obj result;
        QString issue;
        if(args["workspace"]=="generator" || args["workspace"]=="mesh") {
            author::Workspace workspace(this,library,{},-1);
            auto *ribbon=args["workspace"]=="mesh" ? workspace.meshRibbon : workspace.generatorRibbon;
            issue=ribbon->settingsCommand(args,result);
        } else if(args["workspace"]=="sprite") issue=sprites::ribbonSettings(args,result);
        else return error("Choose workspace sprite, mesh or generator, or omit it for the scene.");
        if(!issue.isEmpty())return error(issue);
        return result;
    }
    prefs.beginGroup("workspaces");
    const auto operation=args["operation"].toString("list");
    const auto names=prefs.value("names").toStringList();
    if(operation=="remove") {
        if(args.contains("ribbon") || (!confirm && !preview))return error("Preview or confirm the layout removal.");
        auto issue=saved_items::forget("layout",label,preview);
        if(!issue.isEmpty())return error(issue);
        return {{"layouts",Arr::fromStringList(saved_items::names("layout"))},{"preview",preview}};
    }
    if(operation!="ribbon" && (args.contains("ribbon") || preview))
        return error("Use operation ribbon to customize or preview the ribbon.");
    if(operation=="ribbon") {
        if(!args["ribbon"].isObject())return error("Supply ribbon settings.");
        if(!preview && !confirm)return error("Changing the ribbon requires confirm=true.");
        auto changes=args["ribbon"].toObject();
        auto issue=ribbon->configure(changes.toVariantMap(),preview);
        if(!issue.isEmpty())return error(issue);
        auto result=Obj::fromVariantMap(ribbon->state());
        if(preview)for(auto it=changes.begin();it!=changes.end();++it)result[it.key()]=it.value();
        return {{"ribbon",result},{"preview",preview}};
    }
    if(operation!="list") {
        if(!confirm) return error("Changing workspace layouts requires confirm=true.");
        if(scene.tiles) return error("Open a 3D scene to change workspace layouts.");
        if(operation=="reset") defaultLayoutAction->trigger();
        else {
            const bool save=operation=="save";
            if(!save && operation!="restore") return error("Choose list, save, restore or reset.");
            if(label.isEmpty() || label.size()>100 || (!save && !names.contains(label))) return error("Invalid layout name.");
            if(save && names.contains(label) && !args["overwrite"].toBool()) return error("Use overwrite=true to replace a layout.");
            auto issue=useLayout(label,save);
            if(!issue.isEmpty()) return error(issue);
        }
    }
    return {{"layouts",Arr::fromStringList(prefs.value("names").toStringList())},{"view",viewChoice->currentText()},
            {"ribbon",Obj::fromVariantMap(ribbon->state())},{"groups",Arr::fromStringList(ribbon->groupNames())},
            {"commands",Arr::fromStringList(ribbon->commandNames())}};
}
