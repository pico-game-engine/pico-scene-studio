#pragma once
#include "board.hpp"
#include <QJsonArray>
#include <QRadialGradient>

namespace king::animation
{
    struct Track
    {
        int id;
        QPoint origin;
        QList<QImage> frames;
    };
    struct Graphics
    {
        bool blank = false;
        QHash<QString, QImage> images;
        QHash<int, QHash<QString, QList<QImage>>> clips;
        QHash<int, QList<Track>> loops;
        QList<QImage> frames;
    };
    QString loadClips(const QString &manifest, const QJsonObject &room, Graphics &target);
    // A modal preview or export owns the loaded sprites for its lifetime.
    inline thread_local Graphics *graphics = nullptr;
    inline QImage art(const QString &name, int i)
    {
        const auto file = name + QString::number(i) + ".png";
        return graphics ? graphics->images.value(file) : QImage(":/examples/King/assets/graphics/" + file);
    }

    inline QImage canvas(int w, int h)
    {
        QImage frame(w, h, QImage::Format_ARGB32);
        frame.fill(Qt::transparent);
        return frame;
    }

    inline void drawFace(QPainter &p, const QImage &frame, const QJsonObject &motion)
    {
        if (frame.isNull())
            return;
        int y = motion["speech"].toArray().at(1).toInt() > 100 ? 4 : 172;
        p.fillRect(4, y, 64, 64, Qt::white);
        p.fillRect(5, y + 1, 62, 62, Qt::black);
        p.drawImage(36 - frame.width() / 2, y + 32 - frame.height() / 2, frame);
    }

    // The same face details are visible in the scene and in the larger cameo.
    // Coordinates are relative to the original (unmirrored) art, before breathing.
    enum Mood
    {
        Calm,
        Shock,
        Angry,
        Worried,
        Happy
    };
    inline QPoint eye(int id)
    {
        static const QPoint centers[] = {{25, 19}, {35, 14}, {31, 15}, {34, 15}, {28, 18}, {27, 15}, {56, 12}, {20, 8}, {21, 7}, {27, 16}, {39, 15}};
        return centers[id ? id - 5 : 0];
    }

    inline void react(QPainter &p, int id, int mood, bool talking)
    {
        if (!mood)
            return;
        p.save();
        p.translate(eye(id));
        const QColor ink("#36172b"), ivory("#fff8cb"), light("#fffddc"), blue("#32d5ff");
        auto line = [&](int x, int y, int u, int v, QColor c)
        {
            p.setPen(c);
            p.drawLine(x, y, u, v);
        };
        const bool small = id == 0 || id == 12 || id == 13 || id == 15;
        const bool pair = id >= 6 && id <= 10;
        const bool skull = id == 7;
        const int h = small ? 2 : 3;
        for (int i = 0; i <= (pair ? 1 : 0); ++i)
        {
            int x = pair ? i * 6 - 3 : 0;
            int y = i ? -1 : 0;
            if (mood == Happy)
            {
                line(x - 2, y, x, y - 2, ink);
                line(x, y - 2, x + 2, y, ink);
                line(x - 2, y + 2, x + 1, y + 2, QColor("#fc7861"));
                continue;
            }
            // A stepped contour rounds the sockets. Lower the brow over the
            // pupil for anger, lift it clear of the eye for surprise.
            p.fillRect(x - 2, y - h + 1, 5, 2 * h - 1, ink);
            p.fillRect(x - 1, y - h, 3, 2 * h + 1, ink);
            if (skull)
            {
                p.fillRect(x, y - 1, 2, 2, mood == Angry ? QColor("#ff572e") : light);
            }
            else
            {
                p.fillRect(x - 1, y - h + 1, 3, h * 2 - 1, light);
                p.fillRect(x + (mood == Worried ? -1 : 0), y - 1, 1, 3, ink);
            }
            int tilt = (i ? -1 : 1) * (mood == Angry ? 2 : mood == Worried ? -2
                                                                           : 0);
            int brow = y - h + (mood == Shock ? -2 : 1);
            if (mood != Shock)
            {
                line(x - 2, brow - tilt, x + 2, brow + tilt, skull ? ivory : ink);
                line(x - 2, brow - tilt - 1, x + 2, brow + tilt - 1, ink);
            }
            else
            {
                line(x - 2, brow + 1, x, brow, ink);
                line(x, brow, x + 2, brow + 1, ink);
            }
        }
        if (mood == Worried)
        {
            const int x = pair ? -8 : -5;
            p.fillRect(x, 0, 2, 5, blue);
            p.fillRect(x - 1, 3, 4, 2, blue);
            p.fillRect(x, 2, 1, 2, Qt::white);
        }
        if (id == 12 || id == 14)
        {
            p.restore();
            return;
        }
        // Stay inside the snout, beard, or lower jaw of each character.
        const QPoint jaws[] = {{1, 4}, {5, 8}, {5, 8}, {4, 8}, {1, 8}, {0, 7}, {10, 12}, {0, 0}, {6, 8}, {0, 0}, {2, 5}};
        p.translate(jaws[id ? id - 5 : 0]);
        const int r = small ? 2 : 4;
        if (mood == Shock || talking)
        {
            const int w = mood == Shock ? r - 1 : r;
            const int d = talking ? (small ? 3 : 5) : (small ? 2 : 4);
            p.fillRect(1 - w, -1, w * 2 - 1, d, ink);
            p.fillRect(-w, 0, w * 2 + 1, qMax(1, d - 2), ink);
            if (talking)
                p.fillRect(1 - w, d - 3, 2 * w - 1, 1, skull ? ivory : QColor("#ff817e"));
            if (skull)
                p.fillRect(-w - 1, d - 1, 2 * w + 3, 2, ivory);
        }
        else
        {
            const int bend = mood == Happy ? -2 : 1;
            line(-r, bend, -r + 2, 0, ink);
            line(-r + 2, 0, r - 2, 0, ink);
            line(r - 2, 0, r, bend, ink);
        }
        p.restore();
    }

    inline const QList<QImage> &playerFrames()
    {
        static QList<QImage> bundled;
        auto &frames = graphics ? graphics->frames : bundled;
        if (frames.isEmpty())
            frames = []
            {
                QList<QImage> result;
                for (int i = 0; i < 30; ++i)
                {
                    const bool breathing = i >= 26;
                    const int pose = breathing ? QList<int>{0, 4, 5, 6}[i - 26] : i;
                    auto sprite = pose < 10 ? art("cast", pose % 6) : art("action", (pose - 10) % 8);
                    if ((pose >= 6 && pose < 10) || pose >= 18)
                        sprite = sprite.transformed(QTransform().scale(-1, 1));
                    auto frame = canvas(44, 56);
                    QPainter p(&frame);
                    const int x = 22 - sprite.width() / 2;
                    if (breathing)
                    {
                        p.drawImage(x, 1, sprite, 0, 0, sprite.width(), 37);
                        p.drawImage(x, 38, sprite, 0, 38, sprite.width(), 18);
                    }
                    else
                        p.drawImage(x, 0, sprite);
                    p.end();
                    result.append(frame);
                }
                // 30..45 are four reactions, each closed/open and facing both ways.
                for (int side = 0; side < 2; ++side)
                    for (int mood = Shock; mood <= Happy; ++mood)
                        for (int talk = 0; talk < 2; ++talk)
                        {
                            auto frame = art("action", talk ? 6 : 4).convertToFormat(QImage::Format_ARGB32);
                            QPainter painter(&frame);
                            react(painter, 0, mood, talk);
                            painter.end();
                            result.append(side ? frame.transformed(QTransform().scale(-1, 1)) : frame);
                        }
                return result;
            }();
        return frames;
    }

    inline void glint(QPainter &p, int x, int y, int r, QColor color = QColor(255, 235, 130))
    {
        if (r <= 0)
            return;
        p.fillRect(x - r, y, r * 2 + 1, 1, color);
        p.fillRect(x, y - r, 1, 2 * r + 1, color);
        p.fillRect(x, y, 1, 1, Qt::white);
    }

    // Draw each face in its own local pixel coordinates. Separate jaw, beak,
    // spectacles and eye poses keep the silhouette recognisable at 320 pixels.
    inline void expression(QPainter &p, int id, int f)
    {
        const bool blink = f == 2, speak = f >= 3;
        const int gap = f == 4 ? 4 : 2;
        const QColor dark("#35152b"), pink("#f28179"), bone("#ffefd2");
        auto mouth = [&](int x, int y, int w)
        {
            p.fillRect(x, y, w, gap, dark);
            if (gap == 4)
                p.fillRect(x + 1, y + 2, w - 2, 2, pink);
        };
        auto lids = [&](int x, int y)
        {
            p.fillRect(x, y, 6, 5, QColor("#e9a675"));
            p.fillRect(x, y + 3, 6, 1, dark);
        };
        switch (id)
        {
        case 6:
            if (blink)
                glint(p, 37, 2, 3);
            if (speak)
                mouth(36, 21, 9);
            break;
        case 7:
            if (blink)
                glint(p, 25, 3, 3);
            if (speak)
            {
                p.fillRect(31, 22, 10, gap, dark);
                p.fillRect(31, 22 + gap, 11, 2, bone);
                p.fillRect(32, 24 + gap, 9, 1, dark);
            }
            break;
        case 8:
            if (f)
                glint(p, 9, 10, f == 1 ? 2 : 5, Qt::cyan);
            if (speak)
                mouth(35, 22, 6);
            else
                p.fillRect(34, 22, 7, 3, dark);
            break;
        case 9:
            if (blink)
                lids(23, 15);
            if (speak)
                mouth(26, 26, 6);
            if (f == 1)
                p.fillRect(39, 20, 2, 3, QColor("#65dafa"));
            break;
        case 10:
            if (f == 1 || blink)
                glint(p, blink ? 33 : 27, 14, 2, Qt::white);
            if (speak)
                mouth(25, 22, 5);
            break;
        case 11:
            if (blink)
            {
                p.fillRect(52, 10, 7, 5, QColor("#abc849"));
                p.fillRect(52, 13, 7, 1, dark);
            }
            if (speak)
            {
                p.fillRect(63, 23, 9, gap, dark);
                p.fillRect(69, 26 + gap, 4, 6, pink);
            }
            if (f == 1)
            {
                p.fillRect(81, 11, 3, 2, QColor("#ffe897"));
                p.fillRect(85, 7, 2, 2, QColor("#ffe897"));
            }
            break;
        case 12:
            if (blink)
                p.fillRect(19, 7, 3, 3, bone);
            if (speak)
            {
                p.fillRect(23, 10, 6, gap, dark);
                p.fillRect(23, 10 + gap, 5, 2, QColor("#ffac24"));
            }
            break;
        case 13:
            if (blink)
                lids(20, 5);
            if (speak)
            {
                p.fillRect(24, 13, 7, gap, dark);
                p.fillRect(28, 14 + gap, 4, 5, pink);
            }
            break;
        case 14:
            if (blink)
                glint(p, 28, 16, 3, Qt::white);
            if (speak)
            {
                p.setPen(dark);
                p.drawLine(33, 22, 43, 26);
                p.setPen(bone);
                p.drawLine(33, 23, 42, 26 + gap);
            }
            break;
        case 15:
            if (blink)
                glint(p, 51, 5, 4, Qt::cyan);
            if (speak)
                mouth(39, 18, 4);
            break;
        }
    }

    inline Track actor(int id, int x, int y, bool movingDog = false)
    {
        if (graphics && graphics->blank)
        {
            const int steps = id == 12 ? 8 : id == 7 || id == 8 ? 4
                                                                : 0;
            return {id, {x - 22, y - 56}, QList<QImage>(13 + steps, canvas(44, 56))};
        }
        const auto sprite = art("cast", id);
        const int w = qMax(sprite.width() + 4, id == 13 ? 56 : id == 8 ? 66
                                                                       : 36);
        int h = sprite.height() + 5;
        Track result{id, {x - w / 2, y - h}, {}};
        for (int f = 0; f < 13; ++f)
        {
            auto frame = canvas(w, h);
            QPainter p(&frame);
            p.setPen(Qt::NoPen);
            p.setBrush(QColor(31, 13, 39, 95));
            p.drawEllipse(QPoint(w / 2, h - 2), sprite.width() / 2, 2);
            // Keep feet planted as shoulders rise. The Lady floats freely.
            const int lift = (f == 1 || f == 4) ? (id == 15 ? 4 : 2) : (f == 2 ? 1 : 0);
            const int cut = id == 15 ? sprite.height() : sprite.height() * 2 / 3;
            p.translate((w - sprite.width()) / 2, 5);
            if (cut < sprite.height())
                p.drawImage(0, cut, sprite, 0, cut, sprite.width(), sprite.height() - cut);
            p.translate(0, -lift);
            p.drawImage(0, 0, sprite, 0, 0, sprite.width(), cut);
            if (lift && cut < sprite.height())
                p.drawImage(QRect(0, cut, sprite.width(), lift), sprite, QRect(0, cut - 1, sprite.width(), 1));
            if (f < 5)
                expression(p, id, f);
            else
            {
                const bool talk = (f - 5) % 2;
                expression(p, id, talk ? 4 : 0);
                react(p, id, 1 + (f - 5) / 2, talk);
            }
            p.end();
            result.frames.append(frame);
        }
        const int base = id == 8 ? 0 : id == 7 ? 4
                                   : id == 12  ? 8
                                   : movingDog ? 12
                                               : -1;
        if (base >= 0)
            for (int j = 0; j < (id == 12 ? 8 : 4); ++j)
            {
                auto frame = canvas(w, h);
                auto step = art("walk", base + j % 4);
                if (j >= 4)
                    step = step.transformed(QTransform().scale(-1, 1));
                QPainter(&frame).drawImage((w - step.width()) / 2, h - step.height(), step);
                result.frames.insert(5 + j, frame);
            }
        return result;
    }

    // A charge builds in the staff, jumps to the crown, then a moving ring
    // reveals the skeleton. Each frame fits in a pair of small SD strips.
    inline QList<Track> transformation()
    {
        Track upper{2, {108, 68}, {}}, lower{2, {108, 124}, {}};
        const auto human = art("cast", 6), bones = art("cast", 7);
        const QColor violet("#8221dc"), aqua("#1ef9fa"), mint("#c7ffba");
        for (int i = 0; i < 17; ++i)
        {
            auto sprite = canvas(132, 112);
            QPainter p(&sprite);
            p.translate(-upper.origin);
            const int lift = qBound(0, 12 - qAbs(i - 9) * 2, 12);
            const int sweep = qBound(0, (i - 5) * 10, 70);
            p.save();
            p.translate(0, -lift);
            p.save();
            p.setClipRect(122, 99 + sweep, 78, 70 - sweep);
            p.drawImage(125, 99, human);
            p.translate(125, 99);
            react(p, 6, i < 3 ? Happy : Shock, false);
            p.restore();
            if (sweep)
            {
                p.save();
                p.setClipRect(122, 99, 78, sweep);
                p.drawImage(130, 99, bones);
                p.translate(130, 99);
                react(p, 7, Shock, false);
                p.restore();
            }
            p.restore();
            if (i < 10)
            {
                glint(p, 225, 124, 5 + 2 * qMin(i, 9 - i), violet);
                glint(p, 225, 124, 3 + 2 * qMin(i, 9 - i), aqua);
                glint(p, 225, 124, 2 + i % 4, Qt::white);
            }
            if (i >= 2 && i < 10)
            {
                QPolygon bolt;
                bolt << QPoint(225, 124);
                for (int j = 1; j <= qMin(8, (i - 1) * 3); ++j)
                {
                    int x = 225 - 8 * j;
                    int y = 124 - j * 3 - lift * j / 8 - (j == 8 ? 0 : (i * 3 + j * 5) % 11 + 5);
                    bolt << QPoint(x, y);
                }
                for (auto pen : {QPen(violet, 7), QPen(aqua, 4), QPen(Qt::white, 2)})
                {
                    p.setPen(pen);
                    p.drawPolyline(bolt);
                }
                glint(p, bolt.last().x(), bolt.last().y(), 6, mint);
            }
            if (i >= 4 && i < 15)
            {
                int y = 99 + sweep - lift;
                const int r = qMin(42, qMin(i - 3, 15 - i) * 15);
                p.setBrush(Qt::NoBrush);
                for (int k = 0; k < 2; ++k)
                {
                    p.setPen(QPen(violet, 5));
                    p.drawEllipse(QPoint(160, y - k * 6), r - k * 4, 7);
                    p.setPen(QPen(k ? aqua : mint, 2));
                    p.drawEllipse(QPoint(160, y - k * 6), r - k * 4, 7);
                }
                glint(p, 160 + (i % 2 ? r : -r), y, 7, Qt::white);
            }
            if (i >= 4)
                for (int j = 0; j < 20; ++j)
                {
                    const int t = i - 4;
                    int x = 160 + ((j * 37) % 95 - 47) * qMin(t + 2, 9) / 9;
                    int y = 99 + ((j * 43 + t * 7) % 91) - t * 2;
                    glint(p, x, y, qMin(17 - i, 1 + (i + j * 3) % 4), j % 2 ? aqua : mint);
                }
            p.end();
            upper.frames.append(sprite.copy(0, 0, 132, 56));
            lower.frames.append(sprite.copy(0, 56, 132, 56));
        }
        return {upper, lower};
    }

    inline int roomFor(int stage) { return stage >= 13 ? stage - 5 : stage == 10 ? 7
                                                                 : stage >= 8    ? 0
                                                                                 : stage; }

    inline QList<Track> tracks(const QJsonObject &story, int stage)
    {
        QList<Track> layers;
        const int room = roomFor(stage);
        const auto background = art("room", room);
        auto effect = [&](QRect rect, auto draw)
        {
            Track t{1, rect.topLeft(), {}};
            for (int i = 0; i < 8; ++i)
            {
                auto patch = background.copy(rect);
                QPainter p(&patch);
                p.translate(-rect.topLeft());
                draw(p, i);
                p.end();
                t.frames.append(patch);
            }
            layers.append(t);
        };
        auto candles = [&](QPoint anchor, bool green = false)
        {
            effect({anchor.x() - 14, anchor.y() - 15, 29, 25}, [&](QPainter &p, int i)
                   {
            const int heights[]={5,7,4,6,5,4,7,6};
            int x=anchor.x(),y=anchor.y();
            int phase=(i+x)%8;
            QRadialGradient halo(x,y-3,8+heights[phase]);
            halo.setColorAt(0,green?QColor(184,255,37,160):QColor(255,168,26,185));
            halo.setColorAt(1,Qt::transparent);
            p.fillRect(x-14,y-15,29,25,halo);
            for(int j=-2;j<=2;++j) {
                int a=(phase+3*j+8)%8, u=x+4*j, v=y+4*qAbs(j);
                int h=heights[a];
                const int lean=(a%3)-1;
                p.fillRect(u-1,v-h+2,3,h-1,green ? QColor("#a3fe19") : QColor("#ff8b16"));
                p.fillRect(u+lean,v-h,1,3,QColor("#ffe55c"));
                p.fillRect(u,v-h+2,1,h-2,Qt::white);
            } });
        };
        if (!story["rooms"].toArray().at(room).toObject()["plain"].toBool())
            switch (room)
            {
            case 0:
                candles({19, 111});
                candles({247, 111});
                break;
            case 1:
                effect({134, 20, 63, 38}, [](QPainter &p, int i)
                       {
            for(int j=0;j<3;++j) {
                int x=141+i*7,y=31+j*6-(i<4 ? i : 8-i);
                p.setPen(QColor("#442746"));
                int flap=(i+j)%3-1;
                p.drawLine(x-3,y+flap*2,x,y);
                p.drawLine(x,y,x+3,y+flap*2);
            } });
                break;
            case 2:
                effect({25, 61, 48, 53}, [](QPainter &p, int i)
                       {
            const QPoint ring[]={{0,-19},{12,-13},{17,0},{12,13},{0,19},{-12,13},{-17,0},{-12,-13}};
            for(int j=0;j<3;++j) {
                QPoint a=ring[(i+j*3)%8]+QPoint(49,87);
                glint(p,a.x(),a.y(),3-j,QColor("#7affff"));
            } });
                break;
            case 3:
                effect({51, 84, 38, 33}, [](QPainter &p, int i)
                       {
            for(int j=0;j<7;++j) {
                int h=(i*3+j*7)%27;
                p.fillRect(53+j*5+h%4,114-h,2,3,h<15 ? Qt::yellow : QColor("#ff931b"));
            } });
                candles({141, 19});
                break;
            case 4:
                candles({128, 63}, true);
                candles({272, 79}, true);
                break;
            case 5:
                effect({32, 130, 62, 30}, [](QPainter &p, int i)
                       {
            for(int j=0;j<4;++j) {
                int h=(i*3+j*5)%21;
                p.fillRect(51+j+h/5,130+h,1,3,QColor("#e2faff"));
            }
            p.setPen(QColor("#aafaff"));
            p.setBrush(Qt::NoBrush);
            p.drawEllipse(QPoint(56,149),4+2*i,1+i/3); });
                break;
            case 6:
                effect({53, 39, 30, 49}, [](QPainter &p, int i)
                       { glint(p, 67, 45 + i * 5, 5 - qAbs(i - 3), Qt::white); });
                break;
            case 7:
                candles({79, 79});
                candles({222, 79});
                break;
            }
        bool normal = stage < 8 || stage >= 13;
        if (normal && graphics)
            layers += graphics->loops.value(room);
        auto cast = story["rooms"].toArray()[room].toObject()["cast"].toArray();
        if (stage == 8 || stage == 9)
            cast = QJsonArray{QJsonArray{stage == 8 ? 6 : 7, 160, 169}, QJsonArray{8, 246, 184}};
        if (stage == 12)
            cast = QJsonArray{QJsonValue(QJsonArray{8, 246, 184})};
        if (stage == 10)
            cast = QJsonArray{QJsonArray{6, 161, 182}, QJsonArray{12, 252, 179}};
        if (stage == 11)
            cast.append(QJsonArray{13, 101, 190});
        int placement = 0;
        for (auto entry : cast)
        {
            const auto row = entry.toArray();
            auto track = actor(row[0].toInt(), row[1].toInt(), row[2].toInt(), stage == 11);
            auto key = "cast:" + QString::number(placement++);
            if (normal && graphics && graphics->clips.value(room).contains(key))
                track.frames = graphics->clips.value(room).value(key);
            else if (graphics && graphics->blank)
                continue;
            layers.append(track);
        }
        if (stage == 12)
            layers.append(transformation());
        return layers;
    }
} // namespace king::animation
