#pragma once
#include "midi.hpp"

namespace studio_tracker {
bool available();
bool isModule(const QString &path);
bool isSequence(const QString &path);
QString read(const QString &path,studio_midi::Song &result,QString &report);
}
