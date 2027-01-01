#pragma once
#include <QJsonObject>
#include <QPainter>
#include <QPainterPath>

// Stable Picoware board IDs and native sizes from picoware_boards_get_display_size.
// Keep this table local so the standalone editor needs no firmware checkout.
struct GameDisplay {
    int id;
    const char *name;
    int width, height;
    bool round = false;
    int levels = 0;
    bool preview332 = false;
    static int paletteIndex(QRgb c) {
        return (qRed(c)&224) | ((qGreen(c)&224)>>3) | (qBlue(c)>>6);
    }
    bool monochrome() const { return levels==2; }

    QSize size() const { return {width,height}; }
    QString dimensions() const { return QString("%1 × %2").arg(width).arg(height); }
    QString label() const { return QString::fromUtf8(name)+" · "+dimensions(); }
    QRect safeArea() const {
        const QRect screen(QPoint(),size());
        return round ? screen.adjusted(width*15/100,height*15/100,-width*15/100,-height*15/100) : screen;
    }
    QRect fit(QRect area) const {
        const QSize scaled=size().scaled(area.size(),Qt::KeepAspectRatio);
        return {area.x()+(area.width()-scaled.width())/2,area.y()+(area.height()-scaled.height())/2,
                scaled.width(),scaled.height()};
    }
    void present(QPainter &out,QRect area,QImage image) const {
        if(preview332 && !levels) {
            image=image.convertToFormat(QImage::Format_RGB32);
            for(int y=0;y<image.height();++y) {
                auto pixels=reinterpret_cast<QRgb *>(image.scanLine(y));
                for(int x=0;x<image.width();++x) {
                    const auto code=paletteIndex(pixels[x]);
                    pixels[x]=qRgb((code>>5)*255/7,((code>>2)&7)*255/7,(code&3)*85);
                }
            }
        }
        if (levels) {
            for (int y=0;y<image.height();++y) {
                auto *pixels=reinterpret_cast<QRgb *>(image.scanLine(y));
                for (int x=0;x<image.width();++x) {
                    const int shade=(qGray(pixels[x])*(levels-1)+127)/255;
                    const int value=shade*255/(levels-1);
                    pixels[x]=qRgb(value,value,value);
                }
            }
        }
        out.save();
        const QRect frame=fit(area);
        if (round) {
            QPainterPath mask;
            mask.addEllipse(QRectF(frame));
            out.setClipPath(mask,Qt::IntersectClip);
        }
        out.setRenderHint(QPainter::SmoothPixmapTransform,false);
        out.drawImage(frame,image);
        out.restore();
    }
};

inline constexpr GameDisplay gameDisplays[] = {
    {3,"PicoCalc (Pico 2 W)",320,320},
    {2,"PicoCalc (Pico 2)",320,320},
    {1,"PicoCalc (Pico W)",320,320},
    {0,"PicoCalc (Pico)",320,320},
    {7,"PicoCalc (Pimoroni 2 W)",320,320},
    {21,"PicoCalc (ESP32-P4)",320,320},
    {9,"M5Stack Cardputer / ADV",240,135},
    {22,"Cardputer Zero (preview only)",320,170},
    {12,"Flipper Zero",128,64,false,2},
    {17,"POOM",128,64,false,2},
    {8,"CrowPanel 10.1",1024,600},
    {19,"CrowPanel Watch 2.01",240,296,true},
    {11,"Pancake",320,480},
    {16,"Pico Duo",240,320},
    {13,"V8",240,320},
    {4,"Waveshare 1.28 RP2350",240,240,true},
    {5,"Waveshare 1.43 RP2350",466,466,true},
    {14,"Waveshare 1.69 RP2350",240,280},
    {10,"Waveshare 2.06 ESP32-S3",410,502,true},
    {18,"Waveshare 2.06 ESP32-C6",410,502,true},
    {6,"Waveshare 3.49 RP2350",172,640},
    {20,"Waveshare 3.5 ESP32-C5",320,480},
    {15,"Picoware Desktop",320,320}
};

struct GameTarget {
    bool automatic=false;
    GameDisplay display=gameDisplays[0];
    int colors=0; // Zero follows the board, including when Automatic runs on a different device.
    QJsonObject inputs;
    QString settingsKey;
    static GameTarget read(const QJsonObject &info) {
        const bool automatic=info.value("board")=="auto";
        const int id=info.value(automatic ? "previewBoard" : "board").toInt(3);
        auto display=gameDisplays[0];
        for (auto board:gameDisplays) if (board.id==id) display=board;
        const int levels=info.value("grayLevels").toInt();
        const int colors=levels==2 || levels==4 || levels==16 ? levels : 0;
        if (!display.monochrome()) display.levels=colors;
        display.preview332=info["preview332"].toBool();
        return {automatic,display,colors,info["inputs"].toObject(),info["appId"].toString()};
    }
    QString label() const {
        auto name=automatic ? QString("Automatic (device screen)") : display.label();
        const int tones=automatic ? colors : display.levels;
        if (tones) name+=tones==2 ? " · Black and white" : QString(" · %1 grays").arg(tones);
        return name+" · Picoware MicroPython";
    }
};
