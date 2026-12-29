#pragma once
#include <QApplication>
#include <QDir>
#include <QFont>

// The offscreen plugin has no native Windows font database. A missing Qt
// fonts directory otherwise gives us placeholder glyphs and bogus widths.
inline void prepareWidgetTests() {
    qputenv("QT_FORCE_STDERR_LOGGING","1");
#ifdef Q_OS_WIN
    if(qEnvironmentVariable("QT_QPA_PLATFORM")=="offscreen" && !qEnvironmentVariableIsSet("QT_QPA_FONTDIR"))
        qputenv("QT_QPA_FONTDIR",QDir(qEnvironmentVariable("SystemRoot")).filePath("Fonts").toUtf8());
#endif
}

inline void setTestFont(QApplication &app) {
    if(app.platformName()!="offscreen")return;
    auto font=app.font();
#ifdef Q_OS_WIN
    font.setFamily("Segoe UI");
#endif
    // Keep point sizes valid for controls that derive smaller fonts.
    font.setPointSizeF(9);
    app.setFont(font);
}
