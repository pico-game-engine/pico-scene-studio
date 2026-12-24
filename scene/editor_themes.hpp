#pragma once
#include <array>
#include <QString>

namespace editor_themes {
struct Theme {
    const char *name, *description, *surface, *base, *button, *ink, *accent, *onAccent, *line;
};

inline constexpr std::array<Theme, 5> themes{{
    {"Harbor", "Dark blue-gray and sea glass", "#202d33", "#182329", "#32464b", "#e3ecea", "#8ad6b8", "#142c26", "#647a80"},
    {"Graphite", "Neutral charcoal and soft lavender", "#303036", "#25252b", "#42414a", "#e9e5ed", "#c4b8dd", "#292335", "#78737e"},
    {"Forest", "Deep moss and sage", "#25342d", "#1d2923", "#394a3e", "#e1eadc", "#b2cb96", "#243121", "#708372"},
    {"Parchment", "Warm ivory and umber", "#ebe4d5", "#f7f0e2", "#ded4c0", "#3b352b", "#785436", "#fff4e5", "#958674"},
    {"Mist", "Soft blue-gray and lake blue", "#e0e8ed", "#edf3f6", "#cfdee5", "#233946", "#3b627a", "#f3f8fa", "#8197a3"}
}};

void preview(const QString &name);
}
