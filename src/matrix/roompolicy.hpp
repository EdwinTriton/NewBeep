#ifndef NEWBEEP_ROOMPOLICY_HPP
#define NEWBEEP_ROOMPOLICY_HPP
#include <QVariantMap>
#include <QStringList>

namespace RoomPolicy {
inline int support(const QVariantMap &types, const QString &mime)
{
    return types.value(mime, types.value("audio/*", types.value("*/*", -1))).toInt();
}

inline QString voiceType(const QVariantMap &types)
{
    // Native BB10 audio avoids transcoding unless the bridge prefers Opus.
    if (types.isEmpty()) return "audio/mp4";
    int mp4 = support(types, "audio/mp4");
    int ogg = support(types, "audio/ogg");
    if (ogg >= 0 && ogg > mp4) return "audio/ogg";
    if (mp4 >= 0) return "audio/mp4";
    return QString();
}

inline void markRecording(QVariantMap &content, int duration)
{
    QVariantMap audio;
    audio["duration"] = duration;
    content["org.matrix.msc1767.audio"] = audio;
    content["org.matrix.msc3245.voice"] = QVariantMap();
}

inline bool expired(qint64 now, qint64 created, unsigned count, const QVariantMap &policy)
{
    qint64 ageLimit = policy.value("rotation_period_ms").toLongLong();
    qint64 countLimit = policy.value("rotation_period_msgs").toLongLong();
    if (ageLimit <= 0 || ageLimit > 604800000) ageLimit = 604800000;
    if (countLimit <= 0 || countLimit > 100) countLimit = 100;
    return now < created || now - created >= ageLimit || count >= countLimit;
}

inline bool keyFailure(const QVariantMap &content)
{
    if (!content.value("status").toString().startsWith("FAIL_")) return false;
    QString msg = content.value("message").toString() + " " + content.value("error").toString();
    return content.value("reason").toString() == "com.beeper.undecryptable_event" ||
           msg.contains("outdated encryption session", Qt::CaseInsensitive);
}

inline void preview(QVariantMap &meta, qint64 ts, const QString &sender, const QString &body)
{
    if (ts < meta.value("lastTs").toLongLong()) return;
    meta["lastTs"] = ts;
    meta["lastSender"] = sender;
    meta["lastBody"] = body;
}

inline bool acknowledge(QVariantMap &meta, const QString &event)
{
    if (event.isEmpty()) return false;
    const QString latest = meta.value("latestEvent").toString();
    if (!latest.isEmpty() && latest != event) return false;
    meta["latestEvent"] = event;
    meta["readThrough"] = event;
    if (meta.value("unreadCount").toInt() == 0) return false;
    meta["unreadCount"] = 0;
    return true;
}

inline void applyUnread(QVariantMap &meta, const QVariantMap &unread)
{
    if (unread.contains("notification_count")) meta["unreadCount"] = unread.value("notification_count").toInt();
    if (!meta.value("latestEvent").toString().isEmpty() && meta.value("readThrough") == meta.value("latestEvent"))
        meta["unreadCount"] = 0;
}

inline QStringList aliases(const QVariantMap &meta)
{
    QStringList names;
    QVariantMap members = meta.value("senderNames").toMap();
    for (QVariantMap::const_iterator it = members.constBegin(); it != members.constEnd(); ++it) {
        names << it.value().toString() << it.key().section(':', 0, 0).mid(1);
    }
    return names;
}
}
#endif
