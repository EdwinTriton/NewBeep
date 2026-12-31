#include "timelinestore.hpp"

#include <QSet>
#include <QHashIterator>

TimelineStore::TimelineStore(QObject *parent) :
        QObject(parent)
{
}

TimelineStore::~TimelineStore()
{
}

QVariantList TimelineStore::eventsForRoom(const QString &roomId) const
{
    QVariantList result;
    QList<QVariantMap> events = m_events.value(roomId);
    for (int i = 0; i < events.size(); ++i) result << events.at(i);
    return result;
}

QStringList TimelineStore::typingUsersForRoom(const QString &roomId) const
{
    return m_typingUsers.value(roomId);
}

static QVariantList countsFor(const QHash<QString, QSet<QString> > &perKey)
{
    QVariantList reactions;
    QHashIterator<QString, QSet<QString> > it(perKey);
    while (it.hasNext()) {
        it.next();
        if (it.value().isEmpty()) continue;
        QVariantMap r;
        r["key"] = it.key();
        r["count"] = it.value().size();
        reactions << r;
    }

    return reactions;
}

QVariantMap TimelineStore::withStatus(const QString &room, QVariantMap ev) const
{
    // History, delayed key recovery and edits can arrive after the reactions.
    const QString id=ev.value("eventId").toString();
    if(!id.isEmpty() && !ev.value("isRedacted").toBool()){
        const QHash<QString,QSet<QString> > counts=m_reactions.value(room+"|"+id);
        if(!counts.isEmpty())ev["reactions"]=countsFor(counts);
    }
    if (ev.value("isOutgoing").toBool() && !ev.value("isRedacted").toBool()) {
        if (m_earlyReads.value(room).contains(id)) ev["seen"] = true;
        const QVariantMap report = m_status.value(room).value(ev.value("eventId").toString());
        if (!report.isEmpty()) {
            ev["bridgeStatus"] = report.value("status");
            ev["bridgeReason"] = report.value("reason");
        }
    }
    return ev;
}

void TimelineStore::onBridgeStatus(const QString &room, const QVariantMap &content, qint64 ts)
{
    const QVariantMap rel = content.value("m.relates_to").toMap();
    const QString id = rel.value("event_id").toString();
    const QString status = content.value("status").toString();
    if (id.isEmpty() || rel.value("rel_type").toString() != "m.reference") return;
    if (status != "FAIL_RETRIABLE" && status != "FAIL_PERMANENT" &&
        status != "SUCCESS" && status != "PENDING") return;
    QHash<QString,QVariantMap> &reports = m_status[room];
    if (reports.value(id).value("ts").toLongLong() > ts) return;
    if (!reports.contains(id) && reports.size() >= 512) reports.erase(reports.begin());
    reports[id]["status"] = status;
    reports[id]["reason"] = content.value("reason").toString().left(80);
    reports[id]["ts"] = ts;
    QList<QVariantMap> &events = m_events[room];
    for (int i = events.size()-1; i >= 0; --i) {
        if (events.at(i).value("eventId").toString() != id) continue;
        events[i] = withStatus(room, events.at(i));
        emit eventUpdated(room, events.at(i));
        break;
    }
}

void TimelineStore::onTimelineEvent(const QString &roomId, const QVariantMap &event)
{
    QList<QVariantMap> &events = m_events[roomId];

    QString eventId = event.value("eventId").toString();
    if (!eventId.isEmpty()) {
        for (int i = 0; i < events.size(); ++i) {
            if (events.at(i).value("eventId").toString() != eventId) continue;
            if(events.at(i).value("needsRoomKey").toBool() && event.value("decrypted").toBool())
                onTimelineEventUpdated(roomId,event);
            return;
        }
    }

    events.append(withStatus(roomId, event));
    while (events.size() > kMaxEventsPerRoom) events.removeFirst();

    emit eventAppended(roomId, events.last());
}

void TimelineStore::onTimelineEventUpdated(const QString &roomId, const QVariantMap &event)
{
    QList<QVariantMap> &events = m_events[roomId];
    QString eventId = event.value("eventId").toString();
    for (int i = 0; i < events.size(); ++i) {
        if (events.at(i).value("eventId").toString() == eventId) {
            if (events.at(i).value("isRedacted").toBool()) return;
            QVariantMap updated = withStatus(roomId, event);
            if (events.at(i).value("seen").toBool() && updated.value("isOutgoing").toBool()
                    && !updated.value("isRedacted").toBool()) updated["seen"] = true;
            events[i] = updated;
            emit eventUpdated(roomId, events.at(i));
            return;
        }
    }
}

void TimelineStore::onEventRedacted(const QString &roomId, const QString &eventId)
{
    QList<QVariantMap> &events = m_events[roomId];
    for (int i = 0; i < events.size(); ++i) {
        if (events.at(i).value("eventId").toString() != eventId) continue;

        QVariantMap redacted = events.at(i);
        redacted["msgtype"] = "m.text";
        redacted["body"] = QString::fromUtf8("Message deleted");
        redacted["isRedacted"] = true;
            redacted.remove("seen");
        // Redaction strips the original content server-side per spec --
        // clear anything that would otherwise still try to render/download
        // stale media, a reply preview, or an Instagram Reel link for a
        // message that no longer has any of that.
        redacted.remove("mediaMxc");
        redacted.remove("mediaLocalUrl");
        redacted.remove("mediaKey");
        redacted.remove("mediaIv");
        redacted.remove("mediaHash");
        redacted.remove("mediaWidth");
        redacted.remove("mediaHeight");
        redacted.remove("mediaDuration");
        redacted.remove("replyToEventId");
        redacted.remove("replyPreview");
        redacted.remove("instagramUrl");

        events[i] = redacted;
        emit eventUpdated(roomId, redacted);
        return;
    }
}

QString TimelineStore::prevBatchFor(const QString &roomId) const
{
    return m_prevBatch.value(roomId);
}

void TimelineStore::setPrevBatch(const QString &roomId, const QString &token)
{
    m_prevBatch[roomId] = token;
}

void TimelineStore::onRoomHistoryAnchor(const QString &roomId, const QString &prevBatch)
{
    if (m_prevBatch.contains(roomId)) return;
    m_prevBatch[roomId] = prevBatch;
}

void TimelineStore::prependHistory(const QString &roomId, const QVariantList &events)
{
    QList<QVariantMap> &existing = m_events[roomId];

    QSet<QString> existingIds;
    for (int i = 0; i < existing.size(); ++i) {
        QString id = existing.at(i).value("eventId").toString();
        if (!id.isEmpty()) existingIds.insert(id);
    }

    QList<QVariantMap> toPrepend;
    QVariantList announced;
    for (int i = 0; i < events.size(); ++i) {
        QVariantMap ev = events.at(i).toMap();
        QString id = ev.value("eventId").toString();
        if (!id.isEmpty() && existingIds.contains(id)) {
            if(ev.value("decrypted").toBool()){
                for(int j=0;j<existing.size();++j){
                    if(existing.at(j).value("eventId").toString()!=id)continue;
                    if(existing.at(j).value("needsRoomKey").toBool())onTimelineEventUpdated(roomId,ev);
                    break;
                }
            }
            continue;
        }
        if (!id.isEmpty()) existingIds.insert(id);
        ev = withStatus(roomId, ev);
        toPrepend.append(ev);
        announced << ev;
    }
    if (toPrepend.isEmpty()) return;

    existing = toPrepend + existing;
    emit historyPrepended(roomId, announced);
}

void TimelineStore::onTypingUpdated(const QString &roomId, const QStringList &userIds)
{
    if (m_typingUsers.value(roomId) == userIds) return;
    if (userIds.isEmpty()) m_typingUsers.remove(roomId);
    else m_typingUsers[roomId] = userIds;
    emit typingChanged(roomId, userIds);
}

void TimelineStore::onReactionAdded(const QString &roomId, const QString &targetEventId, const QString &key, const QString &sender, const QString &reactionEventId)
{
    Q_UNUSED(reactionEventId);
    if(targetEventId.isEmpty() || key.isEmpty() || sender.isEmpty())return;
    QString mapKey = roomId + "|" + targetEventId;
    QSet<QString> &senders = m_reactions[mapKey][key];
    if (senders.contains(sender)) return; // already counted
    senders.insert(sender);

    const QVariantList reactions=countsFor(m_reactions.value(mapKey));

    QList<QVariantMap> &events = m_events[roomId];
    for (int i = 0; i < events.size(); ++i) {
        if (events.at(i).value("eventId").toString() == targetEventId) {
            QVariantMap ev = events.at(i);
            ev["reactions"] = reactions;
            events[i] = ev;
            break;
        }
    }
    emit reactionsChanged(roomId, targetEventId, reactions);
}

void TimelineStore::onReceiptUpdated(const QString &roomId, const QString &eventId, const QStringList &userIds)
{
    if (roomId.isEmpty() || eventId.isEmpty() || userIds.isEmpty()) return;
    QList<QVariantMap> &events = m_events[roomId];
    for (int i = events.size() - 1; i >= 0; --i) {
        if (events.at(i).value("eventId").toString() == eventId) {
            QVariantMap ev = events.at(i);
            if (!ev.value("isOutgoing").toBool() || ev.value("isRedacted").toBool()
                    || ev.value("seen").toBool()) return;
            ev["seen"] = true;
            events[i] = ev;
            emit receiptChanged(roomId, eventId, userIds);
            return;
        }
    }
    // An initial sync can deliver a receipt before the history page.
    QSet<QString> &early = m_earlyReads[roomId];
    if (early.contains(eventId)) return;
    if (early.size() >= 64) early.erase(early.begin());
    early.insert(eventId);
    emit receiptChanged(roomId, eventId, userIds);
}
