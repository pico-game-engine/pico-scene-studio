#include "tracker.hpp"
#include <QFile>
#include <QFileInfo>
#ifdef STUDIO_OPENMPT
#include <libopenmpt/libopenmpt.hpp>
#include <sstream>
#endif

namespace studio_tracker {
bool available() {
#ifdef STUDIO_OPENMPT
    return true;
#else
    return false;
#endif
}
bool isModule(const QString &path) {
    return QStringList{"xm","mod","s3m","it","mptm","mtm","669","stm","far","okt","med"}.contains(QFileInfo(path).suffix().toLower());
}
bool isSequence(const QString &path) {
    return isModule(path) || path.endsWith(".mid",Qt::CaseInsensitive) || path.endsWith(".midi",Qt::CaseInsensitive);
}
QString read(const QString &path,studio_midi::Song &result,QString &report) {
#ifndef STUDIO_OPENMPT
    return "This build lacks libopenmpt tracker support.";
#else
    QFile f(path);
    if(!isModule(path) || !f.open(QIODevice::ReadOnly) || f.size()>8388608)
        return "Choose a tracker module up to 8 MiB.";
    try {
        const auto bytes=f.readAll();
        std::ostringstream log;
        openmpt::module mod(bytes.constData(),size_t(bytes.size()),log,
            {{"load.skip_samples","1"},{"load.skip_plugins","1"},{"play.at_end","stop"}});
        mod.set_repeat_count(0);
        studio_midi::Song song;
        song.format=1;
        song.division=500; // One tick per millisecond at the default tempo.
        song.tracks=mod.get_num_channels();
        if(song.tracks<1 || song.tracks>256) return "Unsupported tracker channel count.";
        QList<int> held(song.tracks,-1);
        auto note=[&](int ch,int tick,int key,bool on) {
            int channel=ch%15;
            if(channel>=9) ++channel; // Avoid the MIDI percussion channel.
            QByteArray msg(1,char((on?0x90:0x80)|channel));
            song.events.append(studio_midi::Event{ch,tick,msg+char(key)+char(on?100:0)});
        };
        // Follow the player's order jumps, pattern delays and tempo changes.
        // Querying after each millisecond also catches very short rows.
        int lastOrder=-1,lastRow=-1,tick=0,notes=0;
        std::int16_t scratch[8];
        while(tick<180000 && mod.read(8000,8,scratch)) {
            const int order=mod.get_current_order(),row=mod.get_current_row();
            if(lastOrder!=order || lastRow!=row) {
                lastOrder=order;lastRow=row;
                int pattern=mod.get_current_pattern();
                for(int ch=0;ch<song.tracks;++ch) {
                    const int value=mod.get_pattern_row_channel_command(pattern,row,ch,openmpt::module::command_note);
                    if(!value) continue;
                    if(held[ch]>=0) note(ch,tick,held[ch],false);
                    held[ch]=-1;
                    if(value<=120) {
                        held[ch]=value-1;
                        note(ch,tick,held[ch],true);
                        ++notes;
                    }
                }
                if(song.events.size()>99000) return "Tracker has too many note events.";
            }
            ++tick;
        }
        if(!notes) return "No pitched notes found in the module.";
        for(int ch=0;ch<song.tracks;++ch) {
            if(held[ch]>=0) note(ch,tick,held[ch],false);
            song.events.append(studio_midi::Event{ch,tick,QByteArray::fromHex("ff2f")});
        }
        auto issue=song.prepare();
        if(!issue.isEmpty()) return issue;
        report=QString("%1 · %2 notes · One track per column. Samples and note effects omitted.")
            .arg(QString::fromStdString(mod.get_metadata("type")).toUpper()).arg(notes);
        if(tick==180000) report+=" Limited to 3 minutes.";
        result=std::move(song);
        return {};
    } catch(const std::exception &) {
        return "Cannot decode this tracker module.";
    }
#endif
}
}
