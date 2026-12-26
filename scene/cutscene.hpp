#pragma once
#include <QJsonDocument>
#include <QJsonArray>
#include <QJsonObject>
#include <QMap>
#include <QUuid>
#include <algorithm>

namespace cutscene {
inline QJsonObject read(const QString &text) {
    return QJsonDocument::fromJson(text.toUtf8()).object();
}
inline QString write(const QJsonObject &value) {
    return QString::fromUtf8(QJsonDocument(value).toJson(QJsonDocument::Compact));
}
QString remapTargets(const QString &text,const QMap<QUuid,QUuid> &ids);
inline bool cue(const QString &kind) {
    return kind=="message" || kind=="music" || kind=="sound";
}
struct Plan {
    QString name;
    int duration=0;
    QMap<QString,QString> tracks;
    QList<QJsonArray> cues;
    explicit Plan(const QJsonObject &data) {
        name=data["name"].toString();
        duration=data["duration"].toInt();
        QMap<QString,QList<QJsonArray>> paths;
        for(auto entry:data["frames"].toArray()) {
            auto f=entry.toArray();
            if(cue(f[1].toString())) cues.append(f);
            else paths[f[1].toString()].append(f);
        }
        auto byTime=[](const QJsonArray &a,const QJsonArray &b){return a[0].toInt()<b[0].toInt();};
        std::stable_sort(cues.begin(),cues.end(),byTime);
        for(auto i=paths.begin();i!=paths.end();++i) {
            std::stable_sort(i->begin(),i->end(),byTime);
            QStringList keys;
            for(const auto &f:*i) {
                QStringList fields{QString::number(f[0].toInt())};
                for(int j=2;j<=6;++j) fields<<QString::number(f[j].toDouble(),'g',15);
                keys<<fields.join(',')+",-";
            }
            tracks[i.key()]=keys.join(';');
        }
    }
    explicit Plan(const QString &text):Plan(read(text)) {}
};
}
