#pragma once
#include <QString>

// Existing scenes can contain longer text. Loading or editing a different
// field must never truncate it. New values follow the Object Nodes limits.
namespace interaction_fields {
inline int limit(const QString &key) {
    if(key=="prompt")return 24;
    if(key=="required" || key=="has" || key=="give")return 28;
    if(key=="message" || key=="otherwise" || key=="Otherwise" || key=="finish")return 80;
    return 0;
}
inline int capacity(const QString &key,const QString &existing) {
    return qMax(limit(key),int(existing.size()));
}
}
