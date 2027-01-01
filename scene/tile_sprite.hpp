#pragma once
#include <QPainter>

namespace tile_art {
inline const QList<QColor> palette = {Qt::transparent, QColor("#fff2c9"), QColor("#edb44e"), QColor("#59bba8"),
                                       QColor("#281c38"), QColor("#ff514f"), QColor("#a04b26"), QColor("#a0eeff")};
inline const QStringList colorNames{"Transparent","Cream","Gold","Teal","Ink","Coral","Chestnut","Ice"};

inline void sprite(QPainter &p, QRect area, const QString &frame) {
    for (int y = 0; y < 8; ++y)
        for (int x = 0; x < 8;) {
            const int first = x++;
            while (x < 8 && frame[y * 8 + x] == frame[y * 8 + first])
                ++x;
            const int color = frame[y * 8 + first].digitValue();
            if (!color) continue;
            const int x0 = first * area.width() / 8, y0 = y * area.height() / 8;
            p.fillRect(area.x() + x0, area.y() + y0, x * area.width() / 8 - x0,
                       (y + 1) * area.height() / 8 - y0, palette[color]);
        }
}

} // namespace tile_art
