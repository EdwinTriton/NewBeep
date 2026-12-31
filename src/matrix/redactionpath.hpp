#ifndef NEWBEEP_REDACTIONPATH_HPP
#define NEWBEEP_REDACTIONPATH_HPP
#include <QUrl>

// A third chained QString::arg() replaces the %3 in encoded colons (%3A).
// Append each encoded segment exactly once, without reparsing it.
inline QString redactionPath(const QString &room, const QString &event, const QString &txn)
{
    return QString::fromLatin1("/rooms/") + QString::fromLatin1(QUrl::toPercentEncoding(room))
        + "/redact/" + QString::fromLatin1(QUrl::toPercentEncoding(event))
        + "/" + QString::fromLatin1(QUrl::toPercentEncoding(txn));
}
#endif
