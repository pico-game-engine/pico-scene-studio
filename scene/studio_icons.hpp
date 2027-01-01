#pragma once
#include <QIcon>
#include <QString>

namespace studio_icons {
enum class Mark {
    Search, Ribbon, More, Issues, Stop, Check, TestDevice, Debug, Inspector, Build, Terminal,
    Settings, Live, Map, City, Road, Plot, Terrain, Scatter, Eye, Hide, Lock, Isolate, Group,
    AlignX, AlignY, AlignZ, SpaceX, SpaceY, SpaceZ, Link, Paste, Pin, Star, Add, Close, Up, Down,
    Expand, Return, Dock, Home, List, Gauge, Device, Arrange, Floor, Wall, Gem, Flag, Dice, Audio, Music, Midi, Tracker, Loop, Rest, Pit
};
QIcon glyph(Mark mark);
QIcon commandIcon(QString label);
void installButtonIcons();
}
