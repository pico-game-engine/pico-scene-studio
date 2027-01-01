#include "project_route.hpp"
#include "device_install.hpp"
#include "input_map.hpp"
#include "tile_route.hpp"
#include "mcp.hpp"
#include <QRegularExpression>
#include <QCheckBox>
#include <QApplication>
#include <algorithm>
#include <climits>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QProcess>
#include <QTemporaryDir>
#include <QElapsedTimer>
#include <QThread>
#include <QPointer>
#include <QPlainTextEdit>
#include <QLineEdit>
#include <QLabel>
#include <QToolButton>
#include <QMessageBox>
#include <QVBoxLayout>

namespace project_route {
namespace {
constexpr auto format="studio-project-route-1";
QByteArray read(const QString &path) {
    QFile f(path);
    return f.open(QIODevice::ReadOnly)?f.readAll():QByteArray();
}

struct Plan {
    QJsonArray steps,marks,reference,inputs;
    QByteArray bytes;
    int ticks=0,ms=0;
    QString parse(QJsonObject doc) {
        if(doc.contains("example")) {
            if(doc.size()!=1 || doc["example"]!="honeybound")return "Choose the Honeybound example or supply steps.";
            doc=QJsonDocument::fromJson(read(":/examples/Honeybound.trail.json")).object();
        }
        if(doc.contains("format") && doc["format"]!=format)return "Unknown project route format.";
        auto rows=doc["steps"].toArray();
        if(rows.isEmpty() || rows.size()>320)return "Use 1–320 project steps.";
        QSet<QString> labels;
        for(const QJsonValue row:rows) {
            const auto key=row["key"].toString();
            const auto name=row["checkpoint"].toString().trimmed();
            const int dt=row["ms"].toInt(),repeat=row.toObject().value("repeat").toInt(1);
            const auto issue=QString("Step %1 · ").arg(steps.size()+1);
            if(key!="Wait" && (!game_input::keys(true).contains(key) || !game_input::keys(false).contains(key)))
                return issue+"Use a shared key such as Enter, J, Right or Wait.";
            if(dt<1 || dt>200 || repeat<1 || repeat>255 ||
               (row.toObject().contains("repeat") && row["repeat"].toInt()!=repeat) || (ticks+=repeat)>1500)
                return issue+"Use 1–200 ms, 1–255 repeats and at most 1500 ticks total.";
            ms+=dt*repeat;
            QJsonObject step{{"key",key},{"ms",dt},{"repeat",repeat}};
            if(row.toObject().contains("checkpoint")) {
                if(name.isEmpty() || name.size()>64 || name.contains('\n') || labels.contains(name) || labels.size()>=80)
                    return issue+"Use up to 80 unique checkpoint names of 1–64 characters.";
                labels.insert(name);
                marks.append(QJsonObject{{"name",name},{"step",steps.size()+1},{"timeMs",ms},{"key",key}});
                step["checkpoint"]=name;
            }
            bytes+=char(game_input::keys(false).value(key,-1)+1);
            bytes+=char(dt);
            bytes+=char(repeat);
            bytes+=char(!name.isEmpty());
            steps.append(step);
        }
        if(marks.isEmpty())return "Name at least one checkpoint.";
        reference=doc.value("checkpoints").toArray();
        inputs=doc["inputs"].toArray();
        if(doc.contains("checkpoints")) {
            if(reference.size()!=marks.size() || inputs.isEmpty() || inputs.size()>320)
                return "Keep the original checkpoint names or start a new reference.";
            for(int i=0;i<marks.size();++i)
                if(reference.at(i)["name"]!=marks.at(i)["name"] || !reference.at(i)["state"].isObject())
                    return "Checkpoint names must match the reference in order.";
        }
        return {};
    }
    QJsonArray points(const QJsonArray &states) const {
        auto items=marks;
        for(int i=0;i<items.size();++i) {
            auto mark=items.at(i).toObject();
            mark["state"]=states.at(i);
            items[i]=mark;
        }
        return items;
    }
};

QJsonObject difference(const QJsonArray &expected,const QJsonArray &actual,const QJsonArray &inputs,const Plan &plan) {
    if(expected.isEmpty())return {};
    QJsonObject input;
    int time=0;
    for(int i=0;i<qMax(inputs.size(),plan.steps.size());++i) {
        const auto a=inputs.at(i),b=plan.steps.at(i);
        const int ms=a["ms"].toInt();
        if(a!=b) {
            if(a["key"]==b["key"] && a["ms"]==b["ms"])
                time+=ms*qMin(a["repeat"].toInt(),b["repeat"].toInt());
            input={{"step",i+1},{"timeMs",time},{"field","input"},{"expected",a.toObject()},{"actual",b.toObject()}};
            break;
        }
        time+=ms*a["repeat"].toInt();
    }
    for(int i=0;i<expected.size();++i) {
        if(!input.isEmpty() && plan.marks[i]["timeMs"].toInt()>=time)return input;
        const auto a=expected[i]["state"].toObject(),b=actual[i]["state"].toObject();
        auto fields=a.keys();
        for(const auto &name:b.keys())if(!a.contains(name))fields.append(name);
        for(const auto &field:fields) {
            if(a[field]==b[field])continue;
            if(field=="camera" || field=="position") {
                const auto p=a[field].toArray(),q=b[field].toArray();
                if(p.size()==2 && q.size()==2 && qAbs(p[0].toDouble()-q[0].toDouble())<=.001 &&
                   qAbs(p[1].toDouble()-q[1].toDouble())<=.001)continue;
            }
            auto diff=plan.marks[i].toObject();
            diff["field"]=field;
            diff["expected"]=a.value(field).isUndefined()?QJsonValue::Null:a[field];
            diff["actual"]=b.value(field).isUndefined()?QJsonValue::Null:b[field];
            return diff;
        }
    }
    return input;
}

QString simulate(const QString &app,const GamePackage::Build &game,const QByteArray &script,QJsonObject &result) {
    const QString root=qEnvironmentVariable("PICOWARE_ROOT");
    const auto exe=root+"/builds/MicroPython/desktop/micropython";
    if(!QDir::isAbsolutePath(root) || !QFileInfo(exe).isExecutable())
        return "Set PICOWARE_ROOT to a Picoware checkout with the desktop MicroPython build.";
    QTemporaryDir sd;
    auto write=[&](QString path,const QByteArray &data) {
        QFile f(sd.filePath(path));
        return f.open(QIODevice::WriteOnly) && f.write(data)==data.size() && f.flush();
    };
    const QString base=GamePackage::gamesDir+app;
    if(!sd.isValid() || !QDir(sd.path()).mkpath(GamePackage::gamesDir) ||
       !write(base+game.extension,game.module) || !write(base+".dat",game.data) ||
       !write("replay.py",script+read(":/scene/route_sim.py")))return "Cannot prepare simulator SD.";
    QProcess process;
    process.setWorkingDirectory(sd.path());
    process.setProcessChannelMode(QProcess::MergedChannels);
    process.start(exe,{"-X","heapsize=1m","replay.py",root,app});
    if(!process.waitForStarted())return process.errorString();
    QElapsedTimer timer;
    timer.start();
    while(!process.waitForFinished(250) && process.state()!=QProcess::NotRunning) {
        if(timer.elapsed()<240000 && !QThread::currentThread()->isInterruptionRequested())continue;
        process.kill();
        process.waitForFinished();
        return "Simulator timed out.";
    }
    const auto output=process.readAll();
    QJsonArray points,blocks;
    for(const auto &line:output.split('\n')) {
        if(line.startsWith("STUDIO_TRACE "))blocks.append(QJsonDocument::fromJson(line.mid(13)).object());
        if(line.startsWith("STUDIO_POINT "))points.append(QJsonDocument::fromJson(line.mid(13)).object());
        if(line.startsWith("STUDIO_PLAY "))result["stats"]=QJsonDocument::fromJson(line.mid(12)).object();
    }
    if(process.exitCode()!=0 || process.exitStatus()!=QProcess::NormalExit || !result.contains("stats"))
        return "Simulator failed. "+QString::fromUtf8(output.right(700));
    result["points"]=points;
    if(!blocks.isEmpty())result["blocks"]=blocks;
    return {};
}

QString describe(QJsonValue v) {
    if(v.isString())return v.toString();
    if(v.isObject()) {
        const auto obj=v.toObject();
        if(obj.contains("key") && obj.contains("ms") && obj.contains("repeat"))
            return QString("%1 × %2 ticks (%3 ms)").arg(v["key"].toString()).arg(v["repeat"].toInt())
                    .arg(v["repeat"].toInt()*v["ms"].toInt());
        QStringList fields;
        for(auto it=obj.begin();it!=obj.end();++it)fields<<it.key()+" "+it.value().toVariant().toString();
        return fields.isEmpty()?"none":fields.join(", ");
    }
    const auto bytes=QJsonDocument(QJsonArray{v}).toJson(QJsonDocument::Compact);
    return QString::fromUtf8(bytes.mid(1,bytes.size()-2));
}

QString reportPoint(QJsonValue point) {
    const auto state=point["state"];
    auto title=QString("%1 ms · %2").arg(point["timeMs"].toInt()).arg(point["name"].toString());
    if(state["kind"]!="level")
        return title+QString(" · %1 · choice %2").arg(state["kind"].toString()).arg(state["choice"].toInt()+1);
    QStringList actions;
    for(const QJsonValue action:state["actions"].toArray())actions<<action.toString();
    const auto room=QFileInfo(state["room"].toString()).completeBaseName();
    title+=" · "+room+" · "+state["outcome"].toString();
    if(!state["save"].toString().isEmpty())title+=" · "+state["save"].toString();
    title+=QString("\nHP %1 · Score %2 · %3 · %4").arg(state["hp"].toInt()).arg(state["score"].toInt())
        .arg(state["grounded"].toBool()?"grounded":"airborne",actions.isEmpty()?"idle":actions.join(", "));
    auto pair=[](QJsonArray a){return QString("(%1, %2)").arg(a.at(0).toDouble(),0,'f',3).arg(a.at(1).toDouble(),0,'f',3);};
    title+="\nPosition "+pair(state["position"].toArray())+" · Camera "+pair(state["camera"].toArray());
    if(!state["timers"].toObject().isEmpty())title+="\nTimers (ms) · "+describe(state["timers"]);
    if(!state["counters"].toObject().isEmpty())title+="\nCounters · "+describe(state["counters"]);
    return title;
}

// Device blocks end at checkpoints or after 24 updates. The host can keep
// the whole route (at most 1500 ticks) without growing the board's heap.
QString summarize(const Plan &plan,QJsonObject &result,QJsonArray samples={}) {
    const auto blocks=result.take("blocks").toArray();
    const QStringList stages{"input","rules","spriteRead","draw","platform","flight","hud","swap","gc","audioRead"};
    const bool desktop=result["target"]=="desktop";
    QJsonObject totals;
    QJsonArray spans;
    int low=INT_MAX,misses=0,collections=0,longest=0;
    for(const QJsonValue block:blocks) {
        const auto us=block["us"].toArray(),costs=block["costs"].toArray();
        if(block["first"].toInt(-1)!=samples.size() || us.isEmpty() || us.size()>24 ||
           costs.size()!=stages.size() || block["lowBytes"].toInt(-1)<0)
            return "Missing or invalid timing block.";
        for(auto v:us)samples.append(v);
        QJsonObject stage;
        for(int i=0;i<stages.size();++i) {
            stage[stages[i]]=costs[i];
            totals[stages[i]]=totals.value(stages[i]).toInteger()+costs[i].toInteger();
        }
        low=qMin(low,block["lowBytes"].toInt());
        misses+=block["misses"].toInt();
        collections+=block["collections"].toInt();
        longest=qMax(longest,block["maxGcUs"].toInt());
        auto span=block.toObject();
        span.remove("costs");span.remove("us");
        span["ticks"]=us.size();
        span["stageUs"]=stage;
        spans.append(span);
    }
    if(samples.size()!=plan.ticks)return "Incomplete timing trace.";
    QVector<int> durations;
    for(const QJsonValue v:samples) {
        if(v.toInt(-1)<0)return "Invalid tick duration.";
        durations.append(v.toInt());
    }
    auto summary=[](QVector<int> values) {
        std::sort(values.begin(),values.end());
        const int n=values.size();
        return QJsonObject{{"medianUs",(values[(n-1)/2]+double(values[n/2]))/2.},
                           {"p95Us",values[(95*n-1)/100]},{"maxUs",values.last()}};
    };
    auto profile=summary(durations);
    profile["updateUs"]=samples;
    QJsonArray intervals;
    int first=0,end=0,blockIndex=0;
    for(const QJsonValue step:plan.steps) {
        end+=step["repeat"].toInt();
        if(!step["checkpoint"].isString())continue;
        auto interval=summary(durations.mid(first,end-first));
        interval["name"]=step["checkpoint"];
        interval["first"]=first;
        interval["ticks"]=end-first;
        if(!desktop) {
            int reads=0;
            while(blockIndex<spans.size() && spans.at(blockIndex)["first"].toInt()<end)
                reads+=spans.at(blockIndex++)["misses"].toInt();
            const auto last=spans.at(blockIndex-1);
            if(last["first"].toInt()+last["ticks"].toInt()!=end || last["freeBytes"].toInt(-1)<0)
                return "Missing checkpoint heap sample.";
            interval["spriteMisses"]=reads;
            interval["freeBytes"]=last["freeBytes"];
        }
        intervals.append(interval);
        first=end;
    }
    profile["intervals"]=intervals;
    if(!desktop) {
        profile["blocks"]=spans;
        profile["stageUs"]=totals;
        profile["minFreeBytes"]=low;
        profile["spriteMisses"]=misses;
        profile["collections"]=collections;
        profile["maxGcUs"]=longest;
    }
    result["profile"]=profile;
    return {};
}

QString timingReport(const QJsonObject &profile) {
    if(profile.isEmpty())return {};
    const int n=profile["updateUs"].toArray().size();
    auto ms=[](double us){return QString::number(us/1000.,'f',2);};
    const auto costs=profile["stageUs"].toObject();
    auto title=costs.isEmpty()?QString("Desktop logic"):QString("Update");
    title+=QString(" · median %1 ms · p95 %2 ms · max %3 ms")
        .arg(ms(profile["medianUs"].toDouble()),ms(profile["p95Us"].toDouble()),ms(profile["maxUs"].toDouble()));
    if(costs.isEmpty())return title;
    auto mean=[&](QString key){return ms(costs[key].toDouble()/n);};
    title+=QString("\nMean ms · input %1 · rules %2 · sprite reads %3 · audio reads %4")
        .arg(mean("input"),mean("rules"),mean("spriteRead"),mean("audioRead"));
    title+=QString("\nDraw %1 · map %2 · flight %3 · HUD %4 · swap %5")
        .arg(mean("draw"),mean("platform"),mean("flight"),mean("hud"),mean("swap"));
    title+=QString("\n%1 sprite misses · min free %2 KiB · %3 collections · longest %4 ms")
        .arg(profile["spriteMisses"].toInt()).arg(profile["minFreeBytes"].toInt()/1024)
        .arg(profile["collections"].toInt()).arg(ms(profile["maxGcUs"].toDouble()));
    return title;
}

void finish(const Plan &plan,const QJsonArray &states,QJsonObject &result) {
    const auto actual=plan.points(states);
    const auto diff=difference(plan.reference,actual,plan.inputs,plan);
    result["route"]=QJsonObject{{"format",format},{"steps",plan.steps},{"inputs",plan.steps},{"checkpoints",actual}};
    result["difference"]=diff;
    result["launched"]=true;
    QString summary=QString("%1 · %2 checks · %3 ms game · %4 ms elapsed")
        .arg(result["target"].toString()).arg(actual.size()).arg(plan.ms).arg(result.value("stats")["elapsedMs"].toInt());
    if(!diff.isEmpty())summary+=QString("\nStep %1 at %2 ms · %3 %4 · expected %5 · observed %6")
        .arg(diff["step"].toInt()).arg(diff["timeMs"].toInt()).arg(diff["name"].toString(),diff["field"].toString(),describe(diff["expected"]),describe(diff["actual"]));
    else summary+=plan.reference.isEmpty()?" · Reference recorded":" · All matched";
    const auto report=timingReport(result.value("profile").toObject());
    result["summary"]=report.isEmpty()?summary:summary+"\n"+report;
}
QString collected(const Plan &plan,QJsonObject &result) {
    if(result["trace"].toBool()) {
        auto issue=summarize(plan,result);
        if(!issue.isEmpty())return issue;
    }
    const auto states=result.take("points").toArray();
    if(states.size()!=plan.marks.size() || !result.value("stats")["cleanup"].toBool() || result.value("stats")["ticks"].toInt()!=plan.ticks)
        return "Incomplete replay. Cleanup or checkpoints could not be verified.";
    for(const QJsonValue state:states)
        if(!state["kind"].isString() || (state["kind"]=="level" && !TileRoute::validState(state)))
            return "Invalid checkpoint received.";
    finish(plan,states,result);
    return {};
}
}

QString run(QWidget *parent,const PlayWorld &world,const Library &library,const GamePackage::Build &game,
            const QString &app,const QJsonObject &request,QJsonObject &result,Completed completed) {
    const auto target=request["target"].toString();
    if(target!="desktop" && target!="simulator" && target!="device")return "Choose desktop, simulator or device.";
    if(request.contains("keys") || request.contains("capture"))return "Run a project route separately from timed keys or capture.";
    if(world.flow.isEmpty() || game.module.isEmpty())return "Open a project with a saved Game Flow.";
    for(const auto &room:world.rooms)
        if(!room.tiles || !room.tiles->beatmap.isEmpty())return "Project routes support tile levels without beatmaps.";
    Plan plan;
    auto issue=plan.parse(request["route"].toObject());
    if(!issue.isEmpty())return issue;
    const bool trace=request["trace"].toBool();
    result["trace"]=trace;
    const auto port=request["port"].toString();
    const auto identity=QJsonDocument(QJsonArray{target,port,app,game.digest(),trace,plan.steps,plan.inputs,plan.reference}).toJson(QJsonDocument::Compact);
    const auto digest=QString::fromLatin1(QCryptographicHash::hash(identity,QCryptographicHash::Sha256).toHex());
    result["target"]=target;
    result["routeDigest"]=digest;
    result["gameMs"]=plan.ms;
    result["ticks"]=plan.ticks;
    result["launched"]=false;
    QJsonObject preview{{"format",format},{"steps",plan.steps}};
    if(!plan.reference.isEmpty()) {
        preview["inputs"]=plan.inputs;
        preview["checkpoints"]=plan.reference;
    }
    result["route"]=preview;
    result["summary"]=QString("%1 · %2 steps · %3 checks · %4 ms game").arg(target).arg(plan.steps.size()).arg(plan.marks.size()).arg(plan.ms);
    if(!request["confirm"].toBool())return {};
    if(request["digest"]!=game.digest() || request["routeDigest"]!=digest)return "Review this build, route, target and port first.";
    QElapsedTimer elapsed;
    elapsed.start();
    if(target=="desktop" || plan.reference.isEmpty()) {
        QJsonArray timings;
        auto states=flow::trace(world,library,plan.steps,trace && target=="desktop"?&timings:nullptr);
        if(target=="desktop") {
            result["stats"]=QJsonObject{{"elapsedMs",elapsed.elapsed()},{"ticks",plan.ticks}};
            if(trace) {
                issue=summarize(plan,result,timings);
                if(!issue.isEmpty())return issue;
            }
            finish(plan,states,result);
            return {};
        }
        plan.reference=plan.points(states);
        plan.inputs=plan.steps;
    }
    const auto script=read(":/scene/route_player.py")+(trace?read(":/scene/route_profile.py"):QByteArray())+"\nROUTE=binascii.unhexlify('"+plan.bytes.toHex()+"')\n";
    if(target=="device") {
        if(port.isEmpty())return "Specify the PicoCalc port in the preview.";
        issue=testInstalledGame(parent,app,game,request,result,script);
        result.remove("steps");
    } else if(completed) {
        // The editor can keep working while this immutable build runs offscreen.
        auto reply=std::make_shared<QJsonObject>(result);
        auto *worker=QThread::create([app,game,script,reply,plan] {
            auto error=simulate(app,game,script,*reply);
            if(error.isEmpty())error=collected(plan,*reply);
            if(!error.isEmpty())reply->insert("summary",error);
        });
        QObject::connect(worker,&QThread::finished,parent,[completed,reply]{completed(*reply);});
        QObject::connect(worker,&QThread::finished,worker,&QObject::deleteLater);
        QObject::connect(qApp,&QCoreApplication::aboutToQuit,worker,[worker]{worker->requestInterruption();worker->wait();});
        worker->start();
        result["pending"]=true;
        return {};
    } else issue=simulate(app,game,script,result);
    if(!issue.isEmpty()) {
        if(target=="device")return issue+"\nReplay incomplete. If disconnected, reconnect and restart Picoware before retrying.";
        return issue;
    }
    if(target=="device" && result["flowSave"]!="preserved" && result["flowSave"]!="absent")
        return "Cannot verify the original Game Flow save.";
    return collected(plan,result);
}
QString document(const QString &project,const QString &root,const QJsonObject &recording,
                 const QJsonObject &args,QJsonObject &result) {
    if(project.isEmpty())return "Open a project first.";
    const auto op=args["operation"].toString();
    if(op=="fromRecording") {
        QJsonArray rows;
        QString held;
        for(const QJsonValue frame:recording["frames"].toArray()) {
            const auto prior=held;
            int presses=0;
            for(const QJsonValue edge:frame["input"].toArray()) {
                const auto key=edge["key"].toString();
                if(edge["down"].toBool()) {
                    if(!held.isEmpty() || ++presses>1)return "Record one key at a time for PicoCalc.";
                    held=key;
                } else if(key==held)held.clear();
            }
            if(presses && (held.isEmpty() || prior==held))return "Separate presses and releases by at least one tick.";
            const QString key=held.isEmpty()?"Wait":held;
            const auto previous=rows.isEmpty()?QJsonObject():rows.last().toObject();
            const auto count=previous["repeat"].toInt();
            const bool merge=previous["key"]==key && count<255;
            if(merge)rows.removeLast();
            rows.append(QJsonObject{{"key",key},{"ms",TileRoute::stepMs},{"repeat",merge?count+1:1}});
        }
        if(rows.isEmpty())return "Record a take first.";
        auto last=rows.last().toObject();
        last["checkpoint"]="End of take";
        rows.replace(rows.size()-1,last);
        Plan plan;
        auto issue=plan.parse({{"steps",rows}});
        if(!issue.isEmpty())return issue;
        result["route"]=QJsonObject{{"format",format},{"steps",rows}};
        return {};
    }
    const auto name=args["name"].toString().trimmed();
    if(!QRegularExpression("^[A-Za-z0-9_-][A-Za-z0-9_ -]{0,47}$").match(name).hasMatch())
        return "Use 1–48 letters, digits, spaces, underscores or dashes.";
    const auto folder=QFileInfo(project).absolutePath();
    const auto path=studio_mcp::path(root.isEmpty()?folder:root,QDir(folder).filePath(name+".trail.json"));
    if(path.isEmpty())return "Choose a project route inside the workspace.";
    auto doc=args["route"].toObject();
    if(op=="loadProject") {
        QFile f(path);
        if(!f.open(QIODevice::ReadOnly) || f.size()>TileRoute::maxBytes)return "Cannot read project route.";
        doc=QJsonDocument::fromJson(f.read(TileRoute::maxBytes)).object();
    } else if(op!="saveProject" || QFileInfo::exists(path))return "Choose a new route name.";
    Plan plan;
    const auto issue=plan.parse(doc);
    if(!issue.isEmpty())return issue;
    doc["steps"]=plan.steps;
    doc["format"]=format;
    doc.remove("example");
    const auto bytes=QJsonDocument(doc).toJson();
    if(bytes.size()>TileRoute::maxBytes)return "Route exceeds 4 MB.";
    if(op=="saveProject" && !args["preview"].toBool()) {
        result=studio_mcp::writeNew(path,bytes);
        if(result.contains("error"))return result.value("error").toString();
    }
    result["route"]=doc;
    return {};
}
namespace {
class RoutePanel final : public QWidget {
    Dispatch dispatch;
    QPlainTextEdit *edit=new QPlainTextEdit,*report=new QPlainTextEdit;
    QCheckBox *compare=new QCheckBox("Compare with reference"),*trace=new QCheckBox("Trace");
    QLineEdit *name=new QLineEdit,*port=new QLineEdit;
    QWidget *body=new QWidget;
    QJsonObject reference;

    QToolButton *button(QHBoxLayout *row,QString title,QString tip,std::function<void()> handle) {
        auto *b=new QToolButton;
        b->setText(title);
        b->setAccessibleName(title+" project route");
        b->setToolTip(tip);
        b->setObjectName("Trail_"+QString(title).remove(' '));
        b->setFocusPolicy(Qt::StrongFocus);
        row->addWidget(b);
        connect(b,&QToolButton::clicked,this,handle);
        return b;
    }
    void load(const QJsonObject &doc,QString message) {
        QStringList lines;
        for(const QJsonValue step:doc["steps"].toArray()) {
            auto line=QString("%1 %2 %3").arg(step["key"].toString()).arg(step["ms"].toInt()).arg(step["repeat"].toInt(1));
            if(step["checkpoint"].isString())line+=" | "+step["checkpoint"].toString();
            lines<<line;
        }
        edit->selectAll();
        edit->insertPlainText(lines.join('\n'));
        edit->moveCursor(QTextCursor::Start);
        reference=doc;
        compare->setEnabled(doc.contains("checkpoints"));
        compare->setChecked(compare->isEnabled());
        report->setPlainText(message);
        edit->setFocus();
    }
    QJsonObject draft() const {
        QJsonArray rows;
        for(const auto &line:edit->toPlainText().split('\n')) {
            if(line.trimmed().isEmpty())continue;
            const auto parts=line.simplified().split(' ');
            QJsonObject step{{"key",parts.value(0)},{"ms",parts.value(1).toInt()},{"repeat",parts.value(2).toInt()}};
            if(parts.size()>3) {
                if(parts[3]!="|")step["ms"]=0;
                else step["checkpoint"]=parts.mid(4).join(' ');
            }
            rows.append(step);
        }
        auto doc=compare->isChecked()?reference:QJsonObject();
        doc["steps"]=rows;
        return doc;
    }
    void file(QString operation) {
        QJsonObject result;
        const auto issue=dispatch({{"operation",operation},{"name",name->text()},{"route",draft()}},result,{});
        if(!issue.isEmpty())return report->setPlainText(issue);
        if(operation=="saveProject")return report->setPlainText("Saved "+name->text().trimmed()+".trail.json");
        load(result["route"].toObject(),operation=="fromRecording"?
             "Add any menu keys before the first tick. Ctrl+Z restores the previous text.":"Loaded "+name->text().trimmed()+".trail.json");
    }
    void showResult(const QJsonObject &result) {
        body->setEnabled(true);
        auto text=result["summary"].toString();
        if(result["launched"].toBool()) {
            const auto doc=result["route"].toObject();
            if(result["target"]=="desktop" && !compare->isChecked()) {
                reference=doc;
                compare->setEnabled(true);
                compare->setChecked(true);
            }
            const auto intervals=result["profile"]["intervals"].toArray();
            int index=0;
            for(const QJsonValue item:doc["checkpoints"].toArray()) {
                text+="\n\n"+reportPoint(item);
                if(index>=intervals.size())continue;
                const auto span=intervals.at(index++);
                text+=QString("\n%1 updates · median %2 ms · p95 %3 ms")
                    .arg(span["ticks"].toInt()).arg(span["medianUs"].toDouble()/1000.,0,'f',2)
                    .arg(span["p95Us"].toDouble()/1000.,0,'f',2);
                if(span["freeBytes"].isDouble())
                    text+=QString(" · %1 sprite misses · %2 KiB after GC")
                        .arg(span["spriteMisses"].toInt()).arg(span["freeBytes"].toInt()/1024);
            }
        }
        report->setPlainText(text);
        report->moveCursor(QTextCursor::Start);
    }
    void play(QString target) {
        QJsonObject args{{"target",target},{"route",draft()},{"trace",trace->isChecked()}},preview,result;
        if(target=="device")args["port"]=port->text().trimmed();
        auto issue=dispatch(args,preview,{});
        if(!issue.isEmpty())return report->setPlainText(issue);
        if(target=="device") {
            if(port->text().trimmed().isEmpty())return report->setPlainText("Enter the PicoCalc port.");
            if(QMessageBox::question(this,"Restart PicoCalc?",
                 "Test the verified installed game on "+port->text().trimmed()+" with temporary saves and restart Picoware?\n"+
                 preview["summary"].toString(),QMessageBox::Yes|QMessageBox::Cancel,QMessageBox::Cancel)!=QMessageBox::Yes)return;
        }
        args["confirm"]=true;
        args["digest"]=preview["digest"];
        args["routeDigest"]=preview["routeDigest"];
        issue=dispatch(args,result,[self=QPointer<RoutePanel>(this)](QJsonObject reply){if(self)self->showResult(reply);});
        if(!issue.isEmpty())return report->setPlainText(issue);
        if(result["pending"].toBool()) {
            body->setEnabled(false);
            report->setPlainText("Running simulator on a temporary copy…");
        } else showResult(result);
    }
public:
    RoutePanel(QWidget *parent,Dispatch command):QWidget(parent),dispatch(std::move(command)) {
        auto *box=new QVBoxLayout(this);
        box->setContentsMargins(0,0,0,0);
        auto *tools=new QHBoxLayout;
        box->addLayout(tools);
        auto *toggle=button(tools,"Project route","Replay named checkpoints across tile levels.",[]{});
        toggle->setCheckable(true);
        tools->addStretch();
        auto *content=new QWidget;
        auto *stack=new QVBoxLayout(content);
        stack->setContentsMargins(0,0,0,0);
        stack->addWidget(body);
        auto *form=new QVBoxLayout(body);
        form->setContentsMargins(0,0,0,0);
        auto row=[&]{auto *line=new QHBoxLayout;form->addLayout(line);return line;};
        auto *samples=row();
        button(samples,"Honeybound","Load the six-level example. Undo restores the previous text.",[this] {
            load(QJsonDocument::fromJson(read(":/examples/Honeybound.trail.json")).object(),"Choose Desktop to record a reference.");
        });
        button(samples,"From take","Use a single-key recording. Add menu keys before it.",[this]{file("fromRecording");});
        samples->addStretch();
        form->addWidget(new QLabel("Key   ms   repeats   |   checkpoint"));
        edit->setObjectName("TrailSteps");
        edit->setAccessibleName("Project route steps");
        edit->setPlaceholderText("Enter 75 1 | Start\nWait 75 1\nJ 75 6 | Held jump");
        edit->setTabChangesFocus(true);
        edit->setMinimumHeight(85);
        edit->setMaximumHeight(106);
        edit->setLineWrapMode(QPlainTextEdit::NoWrap);
        form->addWidget(edit);
        auto *files=row();
        name->setPlaceholderText("Project route name");
        name->setAccessibleName(name->placeholderText());
        name->setObjectName("TrailName");
        files->addWidget(name,1);
        button(files,"Save","Save a new .trail.json beside the project.",[this]{file("saveProject");});
        button(files,"Load","Load a saved project route.",[this]{file("loadProject");});
        compare->setObjectName("TrailCompare");
        compare->setEnabled(false);
        compare->setToolTip("Uncheck before Desktop to replace the reference. Simulator and PicoCalc default to a fresh desktop comparison.");
        form->addWidget(compare);
        trace->setObjectName("TrailTrace");
        trace->setAccessibleName("Trace project route performance");
        trace->setToolTip("Time each update. Desktop measures logic only. Simulator and PicoCalc include drawing and heap samples.");
        auto *targets=row();
        button(targets,"Desktop","Run Game Flow from the start in desktop Play.",[this]{play("desktop");});
        button(targets,"Simulator","Use the desktop MicroPython build under PICOWARE_ROOT.",[this]{play("simulator");});
        targets->addWidget(trace);
        targets->addStretch();
        auto *usb=row();
        port->setPlaceholderText("USB port");
        port->setAccessibleName("PicoCalc USB port");
        port->setObjectName("TrailPort");
        usb->addWidget(port,1);
        button(usb,"PicoCalc","Verify the installed game, replay and restart the device.",[this]{play("device");});
        report->setObjectName("TrailReport");
        report->setAccessibleName("Project route results");
        report->setReadOnly(true);
        report->setMinimumHeight(70);
        report->setMaximumHeight(94);
        report->setTabChangesFocus(true);
        report->setPlaceholderText("Run Desktop to capture checkpoints.");
        stack->addWidget(report);
        box->addWidget(content);
        content->hide();
        connect(toggle,&QToolButton::toggled,content,[this,content](bool open){
            content->setVisible(open);
            if(open)edit->setFocus();
        });
    }
};
}

QWidget *panel(QWidget *parent,Dispatch command) {return new RoutePanel(parent,std::move(command));}
}
