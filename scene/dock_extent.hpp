#pragma once
#include <QDockWidget>
#include <QLayout>
#include <QMainWindow>

namespace dock_groups {
inline void restoreExtent(QMainWindow *host, QDockWidget *owner, QSize size) {
    if (!owner || owner->isHidden() || size.isEmpty()) return;
    const auto area = host->dockWidgetArea(owner);
    const bool side = area == Qt::LeftDockWidgetArea || area == Qt::RightDockWidgetArea;
    const auto minimum = owner->minimumSize();
    const auto maximum = owner->maximumSize();
    const auto required = minimum.expandedTo(owner->minimumSizeHint());
    const auto spare = (host->size() - host->minimumSizeHint()).expandedTo(QSize(0, 0));
    const auto target = size.expandedTo(required).boundedTo(required + spare).boundedTo(maximum);
    // Both scene views are also docks. resizeDocks alone can distribute
    // the requested change across them and restore only half the distance.
    // Constrain the splitter for one layout pass, then let it move freely.
    if (side) owner->setFixedWidth(target.width());
    else owner->setFixedHeight(target.height());
    host->layout()->activate();
    owner->setMinimumSize(minimum);
    owner->setMaximumSize(maximum);
}
}
