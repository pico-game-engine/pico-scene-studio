#include "input_map.hpp"
#include "board.hpp"
#include "gameplay.hpp"
#include <QJsonArray>

namespace game_input {
// Device codes follow Picoware input/input_buttons.h and input_char_to_button.
// Enter reports Center. Back, Home and F1 have system duties on the device.
static QMap<QString,int> catalog(bool desktop) {
    QMap<QString,int> result;
    auto add=[&](QString name,int key,int button) {
        const int code=desktop?key:button;
        if(code>=0) result.insert(name,code);
    };
    add("Left",Qt::Key_Left,3); add("Right",Qt::Key_Right,2);
    add("Up",Qt::Key_Up,0); add("Down",Qt::Key_Down,1);
    add("Enter",Qt::Key_Return,4); add("Space",Qt::Key_Space,43);
    add("Start",-1,6); add("Tab",Qt::Key_Tab,82);
    add("End",Qt::Key_End,86); add("Backspace",Qt::Key_Backspace,-1);
    add("Ctrl",Qt::Key_Control,-1); add("Shift",Qt::Key_Shift,-1);
    add("Home",Qt::Key_Home,-1); add("Delete",Qt::Key_Delete,73);
    add("Ctrl+Up",-1,97); add("Ctrl+Down",-1,98);
    for(int i=0;i<26;++i) add(QChar('A'+i),Qt::Key_A+i,7+i);
    for(int i=0;i<10;++i) {
        add(QString::number(i),Qt::Key_0+i,33+i);
        add("Ctrl+"+QString::number(i),-1,100+i);
    }
    for(int i=2;i<=10;++i)
        add("F"+QString::number(i),i==5 || i==10 ? -1 : Qt::Key_F1+i-1,86+i);
    const QString symbols=R"keys(!@#$%^&*()-_+=[]{};:'",./\<>?~|`)keys";
    for(int i=0;i<symbols.size();++i)
        add(symbols[i],symbols[i].unicode(),i<29 ? 44+i : 83+i-29);
    return result;
}

const QMap<QString,int> &keys(bool desktop) {
    static const auto pc=catalog(true),device=catalog(false);
    return desktop ? pc : device;
}

// Older projects called device button 73 Backspace. PicoCalc sends it for
// Delete. Preserve the button on load without changing the desktop binding.
QJsonObject readSettings(QJsonObject settings) {
    if(!settings.value("inputs").isObject()) return settings;
    auto inputs=settings.value("inputs").toObject();
    for(const auto &name:inputs.keys()) {
        auto action=inputs.value(name).toObject();
        for(const auto &profile:action.keys()) {
            if(profile=="desktop") continue;
            auto list=action.value(profile).toArray();
            if(!list.contains("Backspace")) continue;
            for(int i=0;i<list.size();++i) if(list.at(i)=="Backspace") list[i]="Delete";
            action[profile]=list;
            inputs[name]=action;
        }
    }
    settings["inputs"]=inputs;
    return settings;
}

static QJsonArray effective(const QJsonObject &action,const QString &profile) {
    if(profile!="desktop" && !action.contains(profile)) return action["device"].toArray();
    return action[profile].toArray();
}

QString validate(const QJsonValue &value) {
    if(!value.isObject()) return "Inputs must be an object of named actions.";
    const auto inputs=value.toObject();
    if(inputs.size()>64) return "Use up to 64 input actions.";
    QStringList profiles{"desktop","device"};
    QSet<QString> configured{"desktop","device"};
    for(auto board:gameDisplays) if(board.id!=22) profiles<<QString::number(board.id);
    for(auto i=inputs.begin();i!=inputs.end();++i) {
        if(!validAction(i.key()))
            return "Start an action with a letter or underscore. Use up to 20 letters, digits or underscores.";
        if(!i.value().isObject()) return "Provide key lists for "+i.key()+".";
        const auto action=i.value().toObject();
        bool assigned=false;
        for(auto p=action.begin();p!=action.end();++p) {
            if(!profiles.contains(p.key())) return "Unknown input profile "+p.key()+".";
            configured.insert(p.key());
            if(!p.value().isArray() || p.value().toArray().size()>8)
                return "Use a list of up to eight keys per profile for "+i.key()+".";
            for(auto key:p.value().toArray()) {
                if(!keys(p.key()=="desktop").contains(key.toString()))
                    return "Unsupported key “"+key.toString()+"” for "+i.key()+" in "+p.key()+".";
                assigned=true;
            }
        }
        if(!assigned) return "Add at least one key for "+i.key()+".";
    }
    for(const auto &profile:profiles) {
        // A board with no overrides inherits the already checked device map.
        if(!configured.contains(profile)) continue;
        QMap<QString,QString> used;
        for(auto i=inputs.begin();i!=inputs.end();++i)
            for(auto k:effective(i.value().toObject(),profile)) {
                const auto key=k.toString();
                if(used.contains(key)) {
                    auto label=profile;
                    for(auto b:gameDisplays) if(QString::number(b.id)==profile) label=b.name;
                    if(used.value(key)==i.key())
                        return QString("%1 · %2 is listed twice for %3.").arg(label,key,i.key());
                    return QString("%1 · %2 is assigned to both %3 and %4.").arg(label,key,used[key],i.key());
                }
                used[key]=i.key();
            }
    }
    return {};
}

QMap<int,QString> resolve(const QJsonObject &inputs,const QString &profile) {
    QMap<int,QString> result;
    const auto &codes=keys(profile=="desktop");
    for(auto i=inputs.begin();i!=inputs.end();++i)
        for(auto k:effective(i.value().toObject(),profile))
            if(codes.contains(k.toString())) result[codes.value(k.toString())]=i.key();
    return result;
}

// A branch per override keeps only the live board's dictionary in RAM.
// The export boundary validates each name against the rule identifier grammar.
QByteArray playerProfiles(const QJsonObject &inputs) {
    if(inputs.isEmpty()) return {};
    QStringList profiles;
    for(const auto &action:inputs)
        for(const auto &p:action.toObject().keys())
            if(p!="desktop" && p!="device" && !profiles.contains(p)) profiles<<p;
    profiles<<"device";
    QByteArray result="\ndef _board_inputs(board):\n";
    for(const auto &p:profiles) {
        const auto buttons=resolve(inputs,p);
        if(p!="device") result+="    if board=="+QByteArray::number(p.toInt())+":\n    ";
        result+="    return {";
        for(auto i=buttons.begin();i!=buttons.end();++i)
            result+=QByteArray::number(i.key())+":'"+i.value().toLatin1()+"',";
        result+="}\n";
    }
    return result;
}
}
