#pragma once
#include <QJsonObject>
#include <QPlainTextEdit>
#include <functional>

namespace flow {
inline QString storyIssue(const QJsonObject &screen) {
    if(!screen.contains("story"))return {};
    const auto text=screen["story"];
    if(screen["kind"]!="splash" || !text.isString())
        return "Story pages require text on a Splash Screen.";
    const auto pages=text.toString().split("\n\n");
    if(pages.size()>12)return "Use at most 12 story pages.";
    for(const auto &page:pages) {
        const auto lines=page.split('\n');
        if(lines.size()>3)return "Use a speaker and up to two lines per page. Leave a blank line between pages.";
        for(const auto &line:lines)
            if(line.trimmed().isEmpty() || line.size()>32)
                return "Use 1–32 characters per line. Leave one blank line between pages.";
    }
    return {};
}

inline QPlainTextEdit *storyField(const QJsonObject &screen,std::function<void(QJsonValue)> change) {
    auto *box=new QPlainTextEdit(screen["story"].toString());
    box->setObjectName("StoryPages");
    box->setAccessibleName("Story pages");
    box->setMaximumHeight(100);
    box->setPlaceholderText("Speaker\nDialogue\n\nNext speaker");
    box->setToolTip("Speaker and up to two lines, 32 characters each. Separate pages with a blank line. "
                    "Duration applies per page. Stack two 320 × 160 frames in the artwork. Clear to show a still logo.");
    QObject::connect(box,&QPlainTextEdit::textChanged,box,[box,change]{
        const auto text=box->toPlainText();
        change(text.isEmpty()?QJsonValue(QJsonValue::Undefined):QJsonValue(text));
    });
    return box;
}
}
