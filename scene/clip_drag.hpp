#pragma once
#include "audio_studio.hpp"
#include <QMimeData>

namespace audio_studio {
// Local drag payload. Foreign windows and text drops cannot supply rules.
class ClipDrag final : public QMimeData {
public:
    Clip clip;
    explicit ClipDrag(Clip value):clip(std::move(value)) {
        setData("application/x-pico-scene-clip","1");
    }
};
}
