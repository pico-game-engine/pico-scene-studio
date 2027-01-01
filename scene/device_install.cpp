#include <QUuid>
#include <QImage>
#include <QBuffer>
#include <QJsonDocument>
#include <QJsonArray>
#include "game_package.hpp"
#include "input_map.hpp"
#include "device_install.hpp"
#include <QDialog>
#include <QDir>
#include <QFile>
#include <QInputDialog>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QProcess>
#include <QProgressBar>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <QTimer>
#include <QVBoxLayout>

namespace {
class TransferDialog : public QDialog {
public:
    using QDialog::QDialog;
    // The device may be replacing the previous app. Finish the transaction or
    // let the inactivity timer release the serial port before closing.
    void reject() override {}
};

struct CommandResult {
    QString output, error, stage;
};

CommandResult run(QWidget *parent, const QString &exe, const QStringList &args, const QString &message) {
    TransferDialog dialog(parent);
    dialog.setWindowTitle("Install on PicoCalc");
    dialog.setWindowFlag(Qt::WindowCloseButtonHint,false);
    dialog.setMinimumWidth(420);
    QVBoxLayout layout(&dialog);
    QLabel detail(message);
    QProgressBar progress;
    progress.setRange(0,0);
    QLabel elapsed;
    QTimer clock;int seconds=0;
    QObject::connect(&clock,&QTimer::timeout,&dialog,[&]{elapsed.setText(QString("%1 s elapsed · keep the board connected").arg(++seconds));});
    clock.start(1000);
    layout.addWidget(&elapsed);
    layout.addWidget(&detail);
    layout.addWidget(&progress);

    QProcess process;
    auto env = QProcessEnvironment::systemEnvironment();
    env.insert("PYTHONUNBUFFERED","1");
    process.setProcessEnvironment(env);
    process.setProcessChannelMode(QProcess::MergedChannels);
    QTimer watchdog;
    watchdog.setSingleShot(true);
    watchdog.setInterval(60000);
    CommandResult result;
    QByteArray output;
    qsizetype consumed = 0;
    auto read = [&] {
        output += process.readAll();
        qsizetype end;
        while ((end = output.indexOf('\n', consumed)) >= 0) {
            const QByteArray line = output.mid(consumed,end-consumed).trimmed();
            if (line.startsWith("STUDIO: ")) {
                detail.setText(QString::fromUtf8(line.mid(8)));
                progress.setRange(0,4);
                progress.setValue(line.contains("Verifying")?3:line.contains("Copied")?2:1);
                progress.setFormat("Stage %v of %m");
            } else if(line.startsWith("STUDIO_VERIFIED ")) {
                progress.setValue(4);detail.setText("Checksum verified · restarting Picoware");
            }
            consumed = end+1;
        }
    };
    QObject::connect(&process,&QProcess::readyRead,&dialog,[&] { watchdog.start(); read(); });
    QObject::connect(&watchdog,&QTimer::timeout,&dialog,[&] {
        result.error = "Timed out waiting for mpremote. Reconnect the board and retry.";
        process.kill();
    });
    QObject::connect(&process,&QProcess::finished,&dialog,[&](int code,QProcess::ExitStatus status) {
        read();
        if (result.error.isEmpty() && (code != 0 || status != QProcess::NormalExit))
            result.error = "mpremote could not complete the command.";
        dialog.accept();
    });
    QObject::connect(&process,&QProcess::errorOccurred,&dialog,[&](QProcess::ProcessError e) {
        if (e == QProcess::FailedToStart) {
            result.error = process.errorString();
            dialog.accept();
        }
    });
    QTimer::singleShot(0,&dialog,[&] { watchdog.start(); process.start(exe,args); });
    dialog.exec();
    result.stage=detail.text();
    result.output = QString::fromUtf8(output).trimmed();
    return result;
}

bool store(const QString &path, const QByteArray &bytes) {
    QFile f(path);
    return f.open(QIODevice::WriteOnly) && f.write(bytes)==bytes.size() && f.flush();
}

QString commandError(const CommandResult &cmd) {
    return "Last stage · "+cmd.stage+"\n"+cmd.error+"\n"+cmd.output.right(2000)+"\nCheck USB and close other serial tools before retrying.";
}
}

static QString findPicoCalcs(QWidget *parent,QString &tool,QStringList &ports,QStringList &devices,QStringList &serials) {
    tool = GamePackage::findTool("mpremote");
    if (tool.isEmpty()) return
#ifdef Q_OS_MACOS
        "On macOS, run 'brew install mpremote'. Alternatively, use 'uv tool install mpremote'. "
#else
        "Install mpremote with 'uv tool install mpremote' or 'pipx install mpremote'. "
#endif
        "Make it available on PATH and retry.";
    const auto list = run(parent,tool,{"connect","list"},"Looking for a connected PicoCalc…");
    if (!list.error.isEmpty()) return commandError(list);
    // Raspberry Pi MicroPython CDC interface. The on-device script checks the
    // Picoware board ID before mounting the SD card or changing any files.
    const QRegularExpression pico(R"(^(.+?)\s+(\S+)\s+2e8a:0005(?:\s|$))",
                                  QRegularExpression::CaseInsensitiveOption);
    for (const auto &line : list.output.split('\n')) {
        const auto match = pico.match(line.trimmed());
        if (!match.hasMatch()) continue;
        ports << match.captured(1);
        serials << match.captured(2);
        devices << (match.captured(2)=="None" ? ports.last() : ports.last()+"  ("+match.captured(2)+")");
    }
    if (ports.isEmpty()) return "No PicoCalc USB serial port found. Connect a powered PicoCalc "
                                "with a USB data cable and start Picoware normally.";
    return {};
}

QStringList picoCalcPorts(QString &error) {
    QString tool;
    QStringList ports,devices,serials;
    error=findPicoCalcs(nullptr,tool,ports,devices,serials);
    return ports;
}

static QByteArray buildIdentity(const GamePackage::Build &game) {
    return "EXT = '"+game.extension.toLatin1()+"'\nMODULE_HASH = '"+game.moduleDigest().toLatin1()+
           "'\nDATA_HASH = '"+game.dataDigest().toLatin1()+"'\n";
}

InstallResult installOnPicoCalc(QWidget *parent,const QString &name,const GamePackage::Build &game,const InstallRequest *request) {
    if(!GamePackage::validAppId(name))return {{},"Invalid app ID. Check Project Settings."};
    QString tool;
    QStringList ports,devices,serials;
    const auto issue=findPicoCalcs(parent,tool,ports,devices,serials);
    if(!issue.isEmpty()) return {{},issue};
    int index=0;
    if(request) {
        const QRegularExpression hash("^[0-9a-f]{64}\\z");
        for(const auto &value:{request->approved,request->legacyApproved})
            if(!value.isEmpty() && !hash.match(value).hasMatch()) return {{}, "Invalid replacement checksum."};
        if(ports.count(request->port)!=1) return {{}, "Choose one connected PicoCalc port."};
        index=ports.indexOf(request->port);
    } else if (ports.size()>1) {
        bool ok = false;
        const QString choice = QInputDialog::getItem(parent,"Install on PicoCalc","Choose the connected PicoCalc",
                                                      devices,0,false,&ok);
        if (!ok) return {{},{},true};
        index = devices.indexOf(choice);
    }
    const QString device = ports[index];
    const QString serial = serials[index];
    const QString selector = serial != "None" && serials.count(serial)==1 ? "id:"+serial : "port:"+device;
    const auto digest=game.digest().toLatin1();
    QTemporaryDir tmp;
    QFile script(":/scene/install_app.py");
    if (!tmp.isValid() || !QDir(tmp.path()).mkdir("upload") || !script.open(QIODevice::ReadOnly) ||
        !store(tmp.filePath("upload/game.bin"),game.module) ||
        !store(tmp.filePath("upload/data.bin"),game.data))
        return {device,"Could not prepare the temporary install files."};

    const auto installer = buildIdentity(game)+"APP_NAME = '"+name.toLatin1()+"'\nEXPECTED = '"+digest+"'\n";
    const auto source = script.readAll();
    const QString path = tmp.filePath("install.py");
    QByteArray approved, legacyApproved;
    if(request) {
        approved=request->approved.toLatin1();
        legacyApproved=request->legacyApproved.toLatin1();
    }
    for (;;) {
        if (!store(path,installer+"APPROVED = '"+approved+"'\nLEGACY_APPROVED = '"+legacyApproved+"'\n"+source))
            return {device,"Could not prepare the install script."};
        // Keep Picoware stopped during the prompt. Booting the desktop here can
        // take the USB connection away before the approved transfer begins.
        const auto cmd = run(parent,tool,{"connect",selector,"soft-reset","mount",tmp.filePath("upload"),
                                         "run",path,"umount","exec","--no-follow",
                                         "if not conflict:\n import time, machine\n time.sleep_ms(100)\n machine.reset()"},
                             "Connecting to "+device+"…\n"+game.paths(name).join('\n'));
        bool verified = false, legacy = false;
        QByteArray conflict;
        for (const auto &raw : cmd.output.split('\n')) {
            const auto line = raw.trimmed();
            if (line.startsWith("STUDIO_ERROR ")) return {device,line.mid(13)};
            if (line == "STUDIO_VERIFIED "+QString::fromLatin1(digest)) verified = true;
            const auto match = QRegularExpression("^STUDIO_(CONFLICT|LEGACY) ([0-9a-f]{64})$").match(line);
            if (match.hasMatch()) {
                legacy = match.captured(1)=="LEGACY";
                conflict = match.captured(2).toLatin1();
            }
        }
        if (!cmd.error.isEmpty()) {
            const QString context = verified ? "The SD app was verified. Restart Picoware to finish.\n" : QString();
            return {device,context+commandError(cmd)};
        }
        if (verified) return {device,{}};
        auto &approval = legacy ? legacyApproved : approved;
        if (conflict.isEmpty() || !approval.isEmpty())
            return {device,"The PicoCalc did not confirm the SD checksum. Reconnect and retry."};

        if(request) {
            const auto reset=run(parent,tool,{"connect",selector,"resume","reset"},"Restarting Picoware…");
            InstallResult result{device,legacy?"Legacy Apps copy needs backup approval.":"Installed game needs replacement approval."};
            if(!reset.error.isEmpty()) result.error+=" "+commandError(reset);
            (legacy?result.legacy:result.conflict)=QString::fromLatin1(conflict);
            return result;
        }
        const auto dest = QString::fromLatin1(GamePackage::gamesDir)+name+game.extension+" and "+name+".dat";
        const auto message = legacy
            ? "Picoware may load picoware/apps/"+name+".py before the game. Install and verify "+dest+
              ", then rename the Apps copy to "+name+".py.studio-previous?"
            : "Replace the existing Games copy of "+name+" (including its .py or .mpy player and any .dat file) with "+dest+"?";
        QMessageBox prompt(QMessageBox::Warning, legacy ? "Move game to Games?" : "Replace installed game?",
                           message+"\n\n"+game.paths(name).join('\n'), QMessageBox::Cancel, parent);
        auto *replace = prompt.addButton(legacy ? "Back Up and Install" : "Replace", QMessageBox::AcceptRole);
        prompt.setDefaultButton(QMessageBox::Cancel);
        prompt.exec();
        if (prompt.clickedButton() != replace) {
            const auto reset = run(parent, tool, {"connect",selector,"resume","reset"}, "Restarting Picoware…");
            if (!reset.error.isEmpty()) return {device,"Install cancelled. Restart Picoware manually.\n"+commandError(reset)};
            return {device,{},true};
        }
        approval = conflict;
    }
}

QString testInstalledGame(QWidget *parent,const QString &app,const GamePackage::Build &game,
                          const QJsonObject &request,QJsonObject &result,const QByteArray &route) {
    const auto digest=game.digest();
    if(!QRegularExpression("^Game_[A-Za-z0-9_]+\\z").match(app).hasMatch() ||
       !QRegularExpression("^[a-f0-9]{64}\\z").match(digest).hasMatch()) return "Invalid game identity.";
    QJsonArray steps,codes;
    QMap<QString,int> buttons{{"WAIT",-1},{"CENTER",4},{"COLON",63}};
    const auto &device=game_input::keys(false);
    for(auto i=device.begin();i!=device.end();++i) buttons.insert(i.key().toUpper(),i.value());
    bool back=false;
    int total=0;
    for(const auto &part:request["keys"].toString().simplified().toUpper().split(' ',Qt::SkipEmptyParts)) {
        const auto key=part.section(':',0,0);
        if(back || (key=="BACK" && (part!=key || steps.size()>=64)))
            return "Use back once at the end without a hold.";
        if(key=="BACK") {
            back=true;
            steps.append(QJsonArray{key,0});
            continue;
        }
        if(key=="BACKSPACE") return "Backspace exits the game on PicoCalc. Use Delete for device button 73.";
        bool ok=true;
        const int ms=part.contains(':')?part.section(':',1).toInt(&ok):0;
        if(!buttons.contains(key) ||
           !ok || ms<0 || ms>5000 || (total+=ms)>20000 || steps.size()>=64)
            return "Use up to 64 keys, optional holds of 0–5000 ms and 20 s total. Example: center right:500 wait:250";
        steps.append(QJsonArray{key,ms});
        codes.append(QJsonArray{buttons.value(key),ms});
    }
    result["steps"]=steps;
    result["checkBack"]=back;
    result["launched"]=false;
    if(!request["confirm"].toBool()) return {};
    if(request["digest"].toString()!=digest) return "Review this build first.";
    QString tool;
    QStringList ports,devices,serials;
    const auto issue=findPicoCalcs(parent,tool,ports,devices,serials);
    if(!issue.isEmpty()) return issue;
    const auto port=request["port"].toString();
    if(ports.count(port)!=1) return "Choose one connected PicoCalc port.";
    const auto serial=serials.at(ports.indexOf(port));
    const auto selector=serial!="None" && serials.count(serial)==1?"id:"+serial:"port:"+port;
    QTemporaryDir tmp;
    QFile source(":/scene/device_play.py");
    if(!tmp.isValid() || !source.open(QIODevice::ReadOnly)) return "Cannot read the device test.";
    const auto script=tmp.filePath("play.py");
    const QByteArray shot=request["capture"].toBool()?("Studio"+QUuid::createUuid().toByteArray(QUuid::Id128).left(12)+".bmp"):QByteArray();
    const auto prefix=buildIdentity(game)+"APP='"+app.toLatin1()+"'\nEXPECTED='"+digest.toLatin1()+"'\nSHOT='"+shot+
        "'\nCHECK_BACK="+QByteArray(back?"True":"False")+"\nSTEPS="+QJsonDocument(codes).toJson(QJsonDocument::Compact)+"\n";
    if(!store(script,prefix+route+source.readAll())) return "Cannot prepare the device test.";
    auto cmd=run(parent,tool,{"connect",selector,"soft-reset","run",script},"Testing "+app+" on "+port);
    const auto reset=run(parent,tool,{"connect",selector,"resume","reset"},"Restarting Picoware…");
    if(!cmd.error.isEmpty()) return commandError(cmd);
    if(!reset.error.isEmpty()) return commandError(reset);
    QByteArray bmp;
    QJsonObject stats;
    QJsonArray points,blocks;
    bool done=false;
    for(auto line:cmd.output.split('\n')) {
        line=line.trimmed();
        if(line.startsWith("STUDIO_TRACE "))blocks.append(QJsonDocument::fromJson(line.mid(13).toUtf8()).object());
        if(line.startsWith("STUDIO_SLOT "))result["flowSave"]=line.mid(12);
        if(line.startsWith("STUDIO_POINT "))points.append(QJsonDocument::fromJson(line.mid(13).toUtf8()).object());
        if(line.startsWith("STUDIO_PLAY ")) stats=QJsonDocument::fromJson(line.mid(12).toUtf8()).object();
        if(line.startsWith("STUDIO_BMP ")) bmp+=QByteArray::fromBase64(line.mid(11).toLatin1());
        if(line=="STUDIO_DONE "+digest) done=true;
    }
    if(!done || stats.isEmpty()) return "Device test incomplete. "+cmd.output.right(800);
    if(!shot.isEmpty()) {
        QBuffer png;
        png.open(QIODevice::WriteOnly);
        if(!QImage::fromData(bmp,"BMP").save(&png,"PNG")) return "Cannot read the device screenshot.";
        result["png"]=QString::fromLatin1(png.data().toBase64());
    }
    if(!route.isEmpty())result["points"]=points;
    if(!blocks.isEmpty())result["blocks"]=blocks;
    result["stats"]=stats;
    result["launched"]=true;
    return {};
}
