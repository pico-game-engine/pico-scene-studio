#pragma once
#include "editor_view.hpp"
#include <QWheelEvent>
#include <algorithm>
#include <cmath>

namespace view_nav {
enum class Motion { Orbit, Pan, Zoom, Dolly };

inline Motion middle(Qt::KeyboardModifiers mods, bool free) {
    const bool shift = mods.testFlag(Qt::ShiftModifier);
    if (mods.testFlag(Qt::ControlModifier))
        return free && shift ? Motion::Dolly : Motion::Zoom;
    return free && !shift ? Motion::Orbit : Motion::Pan;
}

// Wheel magnification increases on scroll up. Distance and span use its reciprocal.
inline double magnification(const QWheelEvent &event) {
    const double steps = event.pixelDelta().y() ? event.pixelDelta().y() / 100. : event.angleDelta().y() / 120.;
    return std::pow(1.25, std::clamp(steps, -8., 8.));
}
inline double zoomFactor(double dy) {
    return std::exp(std::clamp(dy * .012, -2., 2.));
}
inline QVector3D translation(Motion motion, const EditorCamera &view, double depth, QPointF delta) {
    const auto offset = motion == Motion::Dolly ? -view.forward * delta.y()
                                               : view.up * delta.y() - view.right * delta.x();
    return offset * view.unitsPerPixel(depth);
}
inline constexpr double degreesPerPixel = .3;
inline constexpr auto hint = "Middle-drag to orbit · Shift+middle to pan · Ctrl+middle or wheel to zoom";
} // namespace view_nav
