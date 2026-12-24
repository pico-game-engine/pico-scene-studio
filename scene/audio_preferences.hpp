#pragma once
#include "chip_audio.hpp"
#include <QSettings>

namespace audio_preferences {
inline QString chipKey(bool fx) {return fx?"audio/fxChip":"audio/musicChip";}
inline QString chip(bool fx) {
    auto id=QSettings("PicoGameEngine","SceneStudio").value(chipKey(fx),"studio").toString();
    return studio_chip::chips().contains(id)?id:QStringLiteral("studio");
}
inline const QStringList voices{"high","low","arp"};
inline const QStringList grids{"1/4","1/8","1/16","1/32"};
inline const QStringList voiceNames{"Highest note","Lowest note","Arpeggio"};
inline int ticks(int division,const QString &grid) {
    // SMPTE files use a time grid instead of beats.
    if(division&32768) return 100;
    return qMax(1,division/(1<<qMax(0,grids.indexOf(grid))));
}
}
