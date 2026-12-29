#include "muterules.hpp"
#include "roompolicy.hpp"
#include "sessioncache.hpp"
#include "syncengine.hpp"
#include "matrixapi.hpp"
#include "keybackupmanager.hpp"
#include "olmcryptomanager.hpp"
#include "bbportlog.hpp"

#include <bb/data/JsonDataAccess>

#include <QNetworkReply>
#include <QTimer>
#include <QFile>
#include <QTextStream>
#include <QDir>
#include <QMapIterator>
#include <QHashIterator>
#include <QDateTime>
#include <QDebug>

using namespace bb::data;

static const int kSyncTimeoutMs = 30000;
static const int kFirstSyncTimeoutMs = 10000;
static const int kWatchdogGraceMs = 20000;
static const int kRetryBackoffInitialMs = 1000;
static const int kRetryBackoffMaxMs = 30000;

// Private to this app (QDir::homePath(), not shared/misc) since nothing
// outside BBport itself ever needs to read it -- just the next_batch token
// from the last successful /sync, so a relaunch (or a crash recovery) can
// resume with an incremental sync instead of paying for a full initial one
// again (which re-fetches every room's recent history and, before
// initialSyncDone existed, used to fire a notification for all of it).
static QString sinceTokenFilePath()
{
    return QDir::homePath() + "/sync_since_token.txt";
}

// The whole m_roomMeta hash (per-room name/avatar/last-message/etc, plus the
// hasExplicitName/hasExplicitAvatar bookkeeping flags -- NOT just the
// "summary" subset roomUpdated() emits) so a resumed incremental sync has
// something to show immediately instead of blank/raw-roomId rows: an
// incremental /sync only re-sends STATE THAT CHANGED, so a room with no new
// m.room.name/m.room.avatar since last launch would otherwise never refill
// those fields at all in a from-scratch process. Keeping the bookkeeping
// flags too (not just the display fields) also avoids a heuristic 1:1-name/
// avatar guess incorrectly overwriting an already-known explicit one the
// moment any member event shows up in the resumed sync's delta.
static QString roomCacheFilePath()
{
    return QDir::homePath() + "/room_cache.json";
}

// Media messages carry their mxc:// URI as plain content.url in unencrypted
// rooms, but as content.file.url (alongside the AES-256-CTR key/iv/hash
// needed to decrypt it, per the Matrix "EncryptedFile" format) in E2EE
// rooms -- MediaManager::resolve() is a no-op-for-decryption when
// key/iv/hash are left empty, so this always sets mediaMxc the same way
// regardless of which shape was present.
static void extractMediaFields(const QVariantMap &content, QVariantMap *outEvent)
{
    QString url = content.value("url").toString();
    if (!url.isEmpty()) {
        (*outEvent)["mediaMxc"] = url;
    } else {
        QVariantMap file = content.value("file").toMap();
        QString fileUrl = file.value("url").toString();
        if (!fileUrl.isEmpty()) {
            (*outEvent)["mediaMxc"] = fileUrl;
            (*outEvent)["mediaKey"] = file.value("key").toMap().value("k").toString();
            (*outEvent)["mediaIv"] = file.value("iv").toString();
            (*outEvent)["mediaHash"] = file.value("hashes").toMap().value("sha256").toString();
        }
    }
    QVariantMap info = content.value("info").toMap();
    (*outEvent)["mediaWidth"] = info.value("w").toInt();
    (*outEvent)["mediaHeight"] = info.value("h").toInt();
    (*outEvent)["mediaDuration"] = info.value("duration").toInt(); // ms, m.audio/m.video only

    // Beeper's Instagram bridge sends a Reel/post as a plain m.image (just
    // the static thumbnail) plus this external_url pointing at the real
    // Instagram page -- never an actual playable video. Flagging it here
    // lets the UI offer "watch as video", which fetches and extracts the
    // real video on-device via parth-dl (see MediaManager::fetchInstagramVideo())
    // -- Instagram's own extraction internals under the hood, so it can
    // break whenever Instagram changes how it serves media.
    QString externalUrl = content.value("external_url").toString();
    if (externalUrl.contains("instagram.com/p/") || externalUrl.contains("instagram.com/reel/") || externalUrl.contains("instagram.com/reels/")) {
        (*outEvent)["instagramUrl"] = externalUrl;
    }
}

// Rich replies (m.relates_to.m.in_reply_to.event_id) carry a legacy
// plain-text fallback baked into body -- one or more lines prefixed "> "
// quoting the parent, then a blank separator line, then the reply's own
// text -- so older clients show something reasonable. Returns the parent
// event id (empty if this isn't a reply) and, when it is, rewrites *body in
// place to just the replier's own text with the fallback stripped, per the
// spec's "stripping the fallback" algorithm.
static QString stripReplyFallback(const QVariantMap &content, QString *body)
{
    QString targetEventId = content.value("m.relates_to").toMap().value("m.in_reply_to").toMap().value("event_id").toString();
    if (targetEventId.isEmpty()) return QString();

    // Only strip a Matrix fallback if its quote has a separator and an
    // actual response. A reply can itself start with '>' or blank lines.
    QString normalized=*body;
    normalized.replace("\r\n","\n");
    if(normalized.startsWith("> ")){
        int end=normalized.indexOf("\n\n");
        if(end>0&&end+2<normalized.size()){
            QStringList quote=normalized.left(end).split('\n');
            bool fallback=true;
            for(int i=0;i<quote.size();++i)if(!quote.at(i).startsWith("> "))fallback=false;
            if(fallback)*body=normalized.mid(end+2);
        }
    }
    return targetEventId;
}

// True for an m.reaction event with an m.annotation relation, filling the
// target event id and emoji key. False (out-params untouched) for anything
// else, including malformed reactions with no usable relation.
static bool parseReaction(const QString &type, const QVariantMap &content, QString *targetEventId, QString *key)
{
    if (type != "m.reaction") return false;
    QVariantMap relatesTo = content.value("m.relates_to").toMap();
    if (relatesTo.value("rel_type").toString() != "m.annotation") return false;
    *targetEventId = relatesTo.value("event_id").toString();
    *key = relatesTo.value("key").toString();
    return !targetEventId->isEmpty() && !key->isEmpty();
}

SyncEngine::SyncEngine(MatrixApi *api, KeyBackupManager *keyBackup, OlmCryptoManager *olmCrypto, QObject *parent) :
        QObject(parent),
        m_api(api),
        m_keyBackup(keyBackup),
        m_olmCrypto(olmCrypto),
        m_reconnecting(false),
        m_running(false),
        m_singleShot(false),
        m_initialSyncDone(false),
        m_currentReply(0),
        m_watchdog(new QTimer(this)),
        m_retryBackoffMs(0),
        m_cycleStartMs(0),
        m_cycleDecryptOk(0),
        m_cycleDecryptFailed(0)
{
    if (m_olmCrypto) connect(this, SIGNAL(bridgeStatus(QString,QVariantMap,qint64)),
            m_olmCrypto, SLOT(onBridgeStatus(QString,QVariantMap,qint64)));
    m_checkKeysAfter=0;
    m_openAttempt=0;
    m_openRetry=new QTimer(this);
    m_openRetry->setSingleShot(true);
    connect(m_openRetry,SIGNAL(timeout()),this,SLOT(retryOpenRoom()));
    m_keyRetry=new QTimer(this);
    m_keyRetry->setSingleShot(true);
    connect(m_keyRetry,SIGNAL(timeout()),this,SLOT(retryMissingKeys()));
    m_watchdog->setSingleShot(true);
    connect(m_watchdog, SIGNAL(timeout()), this, SLOT(onWatchdogTimeout()));
    if (m_keyBackup) {
        connect(m_keyBackup, SIGNAL(sessionReady(QString,QString)), this, SLOT(onKeySessionReady(QString,QString)));
        connect(m_keyBackup, SIGNAL(unlockedChanged()), this, SLOT(onKeyBackupUnlocked()));
    }
}

SyncEngine::~SyncEngine()
{
}

bool SyncEngine::isRunning() const
{
    return m_running;
}

bool SyncEngine::isInitialSyncDone() const
{
    return m_initialSyncDone;
}

void SyncEngine::start()
{
    if (m_running) return;
    m_running = true;
    emit runningChanged();
    m_since = QString::fromUtf8(SessionCache::read(sinceTokenFilePath())).trimmed();
    loadRoomCache();
    if (m_roomMeta.isEmpty() || !QFile::exists(roomCacheFilePath() + ".v3")) m_since.clear();
    m_initialSyncDone = !m_since.isEmpty();
    emit initialSyncChanged();
    if (m_initialSyncDone) emit initialSyncCompleted();
    doSync();
}

void SyncEngine::startOnce()
{
    if (m_running) return;
    m_singleShot = true;
    m_running = true;
    emit runningChanged();
    m_since = QString::fromUtf8(SessionCache::read(sinceTokenFilePath())).trimmed();
    loadRoomCache();
    if (m_roomMeta.isEmpty()) m_since.clear();
    m_initialSyncDone = !m_since.isEmpty();
    emit initialSyncChanged();
    if (m_initialSyncDone) emit initialSyncCompleted();
    doSync();
}

void SyncEngine::stop()
{
    if (!m_running) return;
    m_running = false;
    m_watchdog->stop();
    if (m_currentReply) {
        m_currentReply->disconnect(this);
        m_currentReply->abort();
        m_currentReply = 0;
    }
    // stop() is only ever called from the logout button (see main.qml) --
    // never for a transient pause -- so the persisted sync position is
    // this account's now, not the next login's (possibly a different
    // account entirely). A resumed sync with a foreign/expired token isn't
    // dangerous (the homeserver just answers with a fresh one and its own
    // full sync), but it would defeat the whole point of skipping that.
    QFile::remove(sinceTokenFilePath());
    QFile::remove(roomCacheFilePath());
    QFile::remove(roomCacheFilePath() + ".v3");
    m_since.clear();
    m_initialSyncDone = false;
    emit initialSyncChanged();
    m_roomMeta.clear();
    m_mutedRooms.clear();
    pauseKeyRecovery();
    m_keyRetry->stop();m_attempts.clear();m_retryQueue.clear();m_checkKeysAfter=0;
    m_pendingEncrypted.clear();
    m_nextRequest.clear();
    m_memberDisplayNames.clear();
    m_memberAvatars.clear();
    m_roomMemberIds.clear();
    emit runningChanged();
}

void SyncEngine::refreshChats()
{
    if (!m_running || m_singleShot || !m_initialSyncDone || !m_api->isLoggedIn()) return;
    m_attempts.clear();
    if(!m_openRoom.isEmpty())retryRoomKeys(m_openRoom);
    m_retryQueue=m_pendingEncrypted.keys();
    retryMissingKeys();
    if (m_currentReply) {
        QNetworkReply *old = m_currentReply;
        old->disconnect(this);
        m_currentReply = 0;
        m_watchdog->stop();
        connect(old, SIGNAL(finished()), old, SLOT(deleteLater()));
        old->abort();
    }
    m_since.clear();
    m_initialSyncDone = false;
    emit initialSyncChanged();
    doSync();
}

void SyncEngine::acknowledgeRead(const QString &room, const QString &event)
{
    if (!m_roomMeta.contains(room) || event.isEmpty()) return;
    QVariantMap &meta = m_roomMeta[room];
    if (!RoomPolicy::acknowledge(meta, event)) return;
    publishRoom(room, meta);
    saveRoomCache();
}

bool SyncEngine::saveRoomCache()
{
    QVariantMap allRooms;
    QVariantList muted;
    const QStringList all_id258 = m_mutedRooms.values();
    for (int i_id=0; i_id<all_id258.size(); ++i_id) {
        const QString &id = all_id258.at(i_id);
        muted.append(id);
    }
    allRooms["_muted_v1"] = muted;
    QHashIterator<QString, QVariantMap> it(m_roomMeta);
    while (it.hasNext()) {
        it.next();
        allRooms[it.key()] = it.value();
    }

    JsonDataAccess jda;
    QByteArray buffer;
    jda.saveToBuffer(QVariant(allRooms), &buffer);
    return !jda.hasError() && SessionCache::write(roomCacheFilePath(), buffer);
}

void SyncEngine::loadRoomCache()
{
    QFile file(roomCacheFilePath());
    if (!file.open(QIODevice::ReadOnly)) return;
    QByteArray buffer = file.readAll();
    file.close();

    JsonDataAccess jda;
    QVariant parsed = jda.loadFromBuffer(buffer);
    if (jda.hasError()) return;

    QVariantMap cached = parsed.toMap();
    // A pre-mute checkpoint needs one full sync to obtain existing rules.
    if (!cached.contains("_muted_v1")) m_since.clear();
    m_mutedRooms.clear();
    const QVariantList muted = cached.take("_muted_v1").toList();
    for (int i_id=0; i_id<muted.size(); ++i_id) {
        const QVariant &id = muted.at(i_id);
        m_mutedRooms.insert(id.toString());
    }
    QMapIterator<QString, QVariant> it(cached);
    while (it.hasNext()) {
        it.next();
        QString roomId = it.key();
        QVariantMap meta = it.value().toMap();
        meta.remove("historyAnchorSent");
        QVariantMap names = meta.value("senderNames").toMap();
        QMapIterator<QString, QVariant> nameIt(names);
        while (nameIt.hasNext()) {
            nameIt.next();
            m_memberDisplayNames[roomId][nameIt.key()] = nameIt.value().toString();
        }
        m_roomMeta[roomId] = meta;

        publishRoom(roomId, meta);
    }
}

void SyncEngine::doSync()
{
    if (!m_running) return;
    if (m_currentReply) {
        // A stray/reentrant call while one is already in flight (observed
        // in a real console log as two simultaneous /sync requests sharing
        // the identical `since` token -- root cause not pinned down, but
        // every legitimate call path here already runs only after
        // onSyncReplyFinished() has reset m_currentReply to 0, so this can
        // only fire on a genuine duplicate call, never a normal one).
        // Beeper's server closing one of the two connections outright is
        // the likely source of some of the RemoteHostClosedError retries
        // seen alongside it -- see conversation.
        bbportLog("[BBport:sync] doSync() called while already in flight -- ignoring duplicate");
        return;
    }

    QVariantMap query;
    if (m_since.isEmpty()) {
        query["timeout"] = QString::number(kFirstSyncTimeoutMs);
        query["filter"] = QString(
            "{\"room\":{\"timeline\":{\"limit\":25},"
            "\"state\":{\"lazy_load_members\":true}},"
            "\"presence\":{\"types\":[]}}");
    } else {
        query["since"] = m_since;
        query["timeout"] = QString::number(m_singleShot ? 0 : kSyncTimeoutMs);
    }

    m_cycleStartMs = QDateTime::currentMSecsSinceEpoch();
    m_cycleDecryptOk = 0;
    m_cycleDecryptFailed = 0;
    bbportLog(QString("[BBport:sync] starting %1").arg(m_since.isEmpty() ? "full" : "incremental"));

    m_currentReply = m_api->apiGet("/sync", query);
    connect(m_currentReply, SIGNAL(finished()), this, SLOT(onSyncReplyFinished()));
    m_watchdog->start((m_since.isEmpty() ? kFirstSyncTimeoutMs : kSyncTimeoutMs) + kWatchdogGraceMs);
}

void SyncEngine::onWatchdogTimeout()
{
    bbportLog("[BBport:sync] watchdog fired -- aborting the in-flight /sync");
    if (m_currentReply) {
        m_currentReply->abort();
    }
}

void SyncEngine::onSyncReplyFinished()
{
    m_watchdog->stop();
    QNetworkReply *reply = qobject_cast<QNetworkReply*>(sender());
    if (reply != m_currentReply) {
        if (reply) reply->deleteLater();
        return;
    }
    m_currentReply = 0;

    bool ok = false;
    QVariant parsed = MatrixApi::parseJson(reply, &ok);
    QNetworkReply::NetworkError netError = reply->error();
    reply->deleteLater();

    if (!m_running) return;

    qint64 elapsedMs = QDateTime::currentMSecsSinceEpoch() - m_cycleStartMs;

    const QString code = parsed.toMap().value("errcode").toString();
    if (code == "M_UNKNOWN_TOKEN" || code == "M_MISSING_TOKEN" || reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() == 401) {
        stop();
        m_api->expireSession();
        if (m_singleShot) emit singleSyncFinished(false);
        return;
    }
    if (code == "M_UNKNOWN_POS" || (code == "M_INVALID_PARAM" && !m_since.isEmpty())) {
        m_since.clear();
        m_initialSyncDone = false;
        emit initialSyncChanged();
        QFile::remove(sinceTokenFilePath());
    }
    if (!ok || parsed.toMap().value("next_batch").toString().isEmpty()) {
        if (netError == QNetworkReply::OperationCanceledError) {
            // Our own watchdog aborting a long-poll that ran past its
            // timeout -- a normal part of the /sync cycle, not a failure,
            // so retry immediately and don't touch the backoff streak.
            bbportLog(QString("[BBport:sync] long-poll timed out after %1 ms (normal), retrying").arg(elapsedMs));
            if (m_singleShot) {
                // "Timed out with nothing new" is itself a perfectly normal
                // single-shot outcome, not a failure to report -- there was
                // simply nothing to fetch this wakeup.
                m_running = false;
                emit singleSyncFinished(true);
                return;
            }
            doSync();
            return;
        }
        bbportLog(QString("[BBport:sync] FAILED after %1 ms netError=%2 backoffMs=%3")
                      .arg(elapsedMs).arg(int(netError)).arg(m_retryBackoffMs));
        if (!m_reconnecting) { m_reconnecting = true; emit connectionChanged(); }
        emit syncError("Sync failed. Retrying...");
        if (m_singleShot) {
            // No backoff retry here -- the next scheduled headless wakeup
            // (6 minutes away, see ApplicationUI's registerTimer() call)
            // is this mode's own retry, so nothing further to do now.
            m_running = false;
            emit singleSyncFinished(false);
            return;
        }
        // A genuine failure (network error, bad JSON, server error): retry
        // with exponential backoff instead of immediately, so a lost/flaky
        // connection can't turn into a tight loop hammering the radio and
        // CPU with requests that just fail again instantly.
        m_retryBackoffMs = (m_retryBackoffMs == 0) ? kRetryBackoffInitialMs : qMin(m_retryBackoffMs * 2, kRetryBackoffMaxMs);
        QTimer::singleShot(m_retryBackoffMs, this, SLOT(doSync()));
        return;
    }

    m_retryBackoffMs = 0;

    if (m_reconnecting) { m_reconnecting = false; emit connectionChanged(); }
    QVariantMap root = parsed.toMap();
    // Account changes must take effect before any event in this batch.
    const QVariantList account = root.value("account_data").toMap().value("events").toList();
    bool rulesChanged = false;
    for (int i_item=0; i_item<account.size(); ++i_item) {
        const QVariant &item = account.at(i_item);
        const QVariantMap event = item.toMap();
        if (event.value("type").toString() != "m.push_rules") continue;
        const QVariantMap content = event.value("content").toMap();
        if (!content.contains("global")) continue;
        const QSet<QString> next = MuteRules::rooms(content.value("global").toMap());
        if (next != m_mutedRooms) {
            const QSet<QString> added = next - m_mutedRooms;
            m_mutedRooms = next;
            rulesChanged = true;
            const QStringList all_id441 = added.values();
            for (int i_id=0; i_id<all_id441.size(); ++i_id) {
                const QString &id = all_id441.at(i_id);
                emit roomSilenced(id);
            }
        }
    }
    QVariantList toDeviceEvents = root.value("to_device").toMap().value("events").toList();
    for (int i = 0; i < toDeviceEvents.size(); ++i) {
        emit toDeviceEvent(toDeviceEvents.at(i).toMap());
    }

    // Synced devices can exhaust their published one-time keys during a long
    // foreground session. Recheck the count before generating another batch.
    const QVariantMap counts=root.value("device_one_time_keys_count").toMap();
    const qint64 checkNow=QDateTime::currentMSecsSinceEpoch();
    if(!m_singleShot && m_olmCrypto && counts.contains("signed_curve25519")
            && counts.value("signed_curve25519").toInt()<10 && checkNow>=m_checkKeysAfter){
        if(m_checkKeysAfter)m_olmCrypto->start();
        m_checkKeysAfter=checkNow+300000;
    }
    const QVariantMap devices = root.value("device_lists").toMap();
    if (m_olmCrypto) m_olmCrypto->devicesChanged(devices.value("changed").toList() + devices.value("left").toList());
    QVariantMap roomsObj = root.value("rooms").toMap();
    processRoomsObject(roomsObj);
    // A routine idle long-poll (the common case: nothing happened for
    // ~30s) comes back with an empty "rooms" object -- saveRoomCache() used
    // to run unconditionally here regardless, meaning a full JSON
    // serialize + disk write of every room's metadata happened roughly
    // every 30 seconds for the entire time the app sits idle, forever.
    // Skipping it when nothing could have changed matches what the
    // function's own doc comment already claimed ("called after every
    // successful sync that changed anything") but the code didn't actually
    // implement.
    const bool full = m_since.isEmpty();
    const bool saved = (!full && !rulesChanged && roomsObj.isEmpty()) || saveRoomCache();
    m_since = root.value("next_batch").toString();
    if (saved) {
        SessionCache::write(sinceTokenFilePath(), m_since.toUtf8());
        if (full && !m_singleShot) SessionCache::write(roomCacheFilePath() + ".v3", "1");
    } else {
        QFile::remove(sinceTokenFilePath());
        QFile::remove(roomCacheFilePath() + ".v3");
    }

    if (!m_initialSyncDone) {
        m_initialSyncDone = true;
        emit initialSyncChanged();
        emit initialSyncCompleted();
    }

    bbportLog(QString("[BBport:sync] ok in %1 ms joinedRoomsWithActivity=%2 invites=%3 toDeviceEvents=%4 decryptOk=%5 decryptFailed=%6")
                  .arg(elapsedMs).arg(roomsObj.value("join").toMap().size())
                  .arg(roomsObj.value("invite").toMap().size()).arg(toDeviceEvents.size())
                  .arg(m_cycleDecryptOk).arg(m_cycleDecryptFailed));

    if (m_singleShot) {
        m_running = false;
        emit singleSyncFinished(true);
        return;
    }
    doSync();
}

void SyncEngine::processRoomsObject(const QVariantMap &roomsObj)
{
    const QStringList departed=roomsObj.value("leave").toMap().keys();
    for(int i=0;i<departed.size();++i){
        const QString left=departed.at(i);
        if (m_olmCrypto) m_olmCrypto->forgetRoom(left);
        m_roomMeta.remove(left);
        const QStringList all_key497 = m_pendingEncrypted.keys();
        for (int i_key=0; i_key<all_key497.size(); ++i_key) {
            const QString &key = all_key497.at(i_key);
            if (key.startsWith(left + "|")) m_pendingEncrypted.remove(key);
        }
        m_memberDisplayNames.remove(left);
        m_memberAvatars.remove(left);
        m_roomMemberIds.remove(left);
        emit roomLeft(left);
    }
    QVariantMap joinObj = roomsObj.value("join").toMap();
    QMapIterator<QString, QVariant> joinIt(joinObj);
    while (joinIt.hasNext()) {
        joinIt.next();
        processJoinedRoom(joinIt.key(), joinIt.value().toMap());
    }

    QVariantMap inviteObj = roomsObj.value("invite").toMap();
    QMapIterator<QString, QVariant> inviteIt(inviteObj);
    while (inviteIt.hasNext()) {
        inviteIt.next();
        processInvitedRoom(inviteIt.key(), inviteIt.value().toMap());
    }
}

QString SyncEngine::displayNameFor(const QString &roomId, const QVariantMap &memberEvent)
{
    Q_UNUSED(roomId);
    QVariantMap content = memberEvent.value("content").toMap();
    QString displayName = content.value("displayname").toString();
    if (!displayName.isEmpty()) return displayName;
    QString mxid = memberEvent.value("state_key").toString();
    int colonIdx = mxid.indexOf(':');
    QString local = colonIdx > 0 ? mxid.mid(1, colonIdx - 1) : mxid;
    return local.isEmpty() ? mxid : local;
}

QString SyncEngine::senderNameFor(const QString &roomId, const QString &sender) const
{
    QString name = m_memberDisplayNames.value(roomId).value(sender);
    if (!name.isEmpty()) return name;
    int colonIdx = sender.indexOf(':');
    QString local = colonIdx > 0 ? sender.mid(1, colonIdx - 1) : sender;
    return local.isEmpty() ? sender : local;
}

void SyncEngine::recordMemberInfo(const QString &roomId, const QVariantMap &memberEvent)
{
    QString mxid = memberEvent.value("state_key").toString();
    if (mxid.isEmpty()) return;
    QVariantMap content = memberEvent.value("content").toMap();

    QString avatarUrl = content.value("avatar_url").toString();
    if (!avatarUrl.isEmpty()) m_memberAvatars[roomId][mxid] = avatarUrl;

    QString displayName = content.value("displayname").toString();
    if (!displayName.isEmpty()) m_memberDisplayNames[roomId][mxid] = displayName;

    if (mxid != m_api->userId()) m_roomMemberIds[roomId].insert(mxid);
}

static void readRoomPolicy(QVariantMap &meta, const QString &type, const QVariantMap &event)
{
    const QVariantMap content = event.value("content").toMap();
    if (type == "m.room.encryption") {
        meta["encrypted"] = true;
        meta["rotation"] = content;
    } else if (type == "com.beeper.room_features") {
        meta["voiceTypes"] = content.value("file").toMap().value("org.matrix.msc3245.voice")
                .toMap().value("mime_types").toMap();
    }
}

void SyncEngine::processJoinedRoom(const QString &roomId, const QVariantMap &roomObj)
{
    QVariantMap meta = m_roomMeta.value(roomId);
    if (m_since.isEmpty() && m_olmCrypto) m_olmCrypto->invalidateRoom(roomId);
    QString selfUserId = m_api->userId();

    // --- state events: room name, avatar, member display names ---
    QVariantList stateEvents = roomObj.value("state").toMap().value("events").toList();
    for (int i = 0; i < stateEvents.size(); ++i) {
        QVariantMap ev = stateEvents.at(i).toMap();
        QString type = ev.value("type").toString();
        readRoomPolicy(meta, type, ev);
        if (m_olmCrypto && type == "m.room.member") m_olmCrypto->invalidateRoom(roomId);
        if (type == "m.room.name") {
            QString name = ev.value("content").toMap().value("name").toString();
            if (!name.isEmpty()) {
                meta["name"] = name;
                meta["hasExplicitName"] = true;
            }
        } else if (type == "m.room.avatar") {
            QString url = ev.value("content").toMap().value("url").toString();
            if (!url.isEmpty()) {
                meta["avatarMxc"] = url;
                meta["hasExplicitAvatar"] = true;
            }
        } else if (type == "m.room.member") {
            QString mxid = ev.value("state_key").toString();
            if (mxid != selfUserId) {
                if (!meta.value("hasExplicitName").toBool()) {
                    meta["name"] = displayNameFor(roomId, ev);
                }
                // DMs never set m.room.avatar (per spec/convention) --
                // clients are expected to show the other member's own
                // profile picture instead, same as the name fallback above.
                // A "group" room (more than one other member) can't
                // sensibly borrow a single member's avatar this way, but by
                // the time a second distinct other member shows up here,
                // hasExplicitAvatar being unset just means this keeps
                // getting overwritten with whichever member was seen last --
                // acceptable since real groups almost always DO set their
                // own m.room.avatar in practice.
                if (!meta.value("hasExplicitAvatar").toBool()) {
                    QString avatarUrl = ev.value("content").toMap().value("avatar_url").toString();
                    if (!avatarUrl.isEmpty()) meta["avatarMxc"] = avatarUrl;
                }
            }
            recordMemberInfo(roomId, ev);
        } else if (type == "m.room.encryption") {
            meta["encrypted"] = true;
        }
    }

    // --- timeline events: messages (and inline member changes for naming) ---
    QVariantMap timeline = roomObj.value("timeline").toMap();

    if (!meta.value("historyAnchorSent").toBool()) {
        QString prevBatch = timeline.value("prev_batch").toString();
        if (!prevBatch.isEmpty()) {
            meta["historyAnchorSent"] = true;
            emit roomHistoryAnchor(roomId, prevBatch);
        }
    }

    QVariantList timelineEvents = timeline.value("events").toList();
    for (int i = 0; i < timelineEvents.size(); ++i) {
        QVariantMap ev = timelineEvents.at(i).toMap();
        QString type = ev.value("type").toString();
        readRoomPolicy(meta, type, ev);
        if (m_olmCrypto && (type == "m.room.member" || type == "m.room.encryption"))
            m_olmCrypto->invalidateRoom(roomId);
        const QString cursor = ev.value("event_id").toString();
        if (!cursor.isEmpty()) meta["latestEvent"] = cursor;

        if (type == "m.room.member") {
            QString mxid = ev.value("state_key").toString();
            if (mxid != selfUserId) {
                if (!meta.value("hasExplicitName").toBool()) {
                    meta["name"] = displayNameFor(roomId, ev);
                }
                if (!meta.value("hasExplicitAvatar").toBool()) {
                    QString avatarUrl = ev.value("content").toMap().value("avatar_url").toString();
                    if (!avatarUrl.isEmpty()) meta["avatarMxc"] = avatarUrl;
                }
            }
            recordMemberInfo(roomId, ev);
            continue;
        }
        if (type == "m.room.name") {
            QString name = ev.value("content").toMap().value("name").toString();
            if (!name.isEmpty()) {
                meta["name"] = name;
                meta["hasExplicitName"] = true;
            }
            continue;
        }
        if (type == "m.room.avatar") {
            QString url = ev.value("content").toMap().value("url").toString();
            if (!url.isEmpty()) {
                meta["avatarMxc"] = url;
                meta["hasExplicitAvatar"] = true;
            }
            continue;
        }
        if (type == "m.room.redaction") {
            // A live deletion of a message we may already have cached/
            // displayed (see TimelineStore::onEventRedacted(), which does
            // the actual lookup-and-patch since only it holds the cache).
            // "redacts" moved from content to the top level of the event in
            // newer room versions; older ones still put it in content, so
            // check both.
            QString redactedEventId = ev.value("redacts").toString();
            if (redactedEventId.isEmpty()) redactedEventId = ev.value("content").toMap().value("redacts").toString();
            if (!redactedEventId.isEmpty()) emit eventRedacted(roomId, redactedEventId);
            continue;
        }
        // A message that was ALREADY redacted before we ever saw it (e.g.
        // deleted before this device joined/synced, or paginated in from
        // history) carries redacted_because instead of ever needing a
        // separate m.room.redaction to arrive -- content is also stripped
        // to {} server-side by this point, so there's nothing to decrypt/
        // parse even for what was originally an m.room.encrypted event.
        // Building the placeholder here, before the type-specific (and for
        // encrypted rooms, decryption-attempting) branches below, avoids
        // e.g. a redacted encrypted message wrongly showing "cannot
        // decrypt" instead of "deleted".
        if (ev.value("unsigned").toMap().contains("redacted_because")) {
            QVariantMap outEvent;
            outEvent["eventId"] = ev.value("event_id").toString();
            outEvent["sender"] = ev.value("sender").toString();
            outEvent["msgtype"] = "m.text";
            outEvent["body"] = QString::fromUtf8("Message deleted");
            outEvent["ts"] = ev.value("origin_server_ts").toLongLong();
            outEvent["isOutgoing"] = (ev.value("sender").toString() == selfUserId);
            outEvent["isRedacted"] = true;
            emit timelineEvent(roomId, outEvent);
            RoomPolicy::preview(meta, outEvent.value("ts").toLongLong(), ev.value("sender").toString(), QString::fromUtf8("Message deleted"));
            continue;
        }
        if (type == "com.beeper.message_send_status") {
            emit bridgeStatus(roomId, ev.value("content").toMap(), ev.value("origin_server_ts").toLongLong());
            continue;
        }
        if (type == "m.room.encrypted") {
            QVariantMap content = ev.value("content").toMap();
            QString sender = ev.value("sender").toString();
            QString eventId = ev.value("event_id").toString();
            qint64 ts = ev.value("origin_server_ts").toLongLong();
            QString algorithm = content.value("algorithm").toString();
            QString sessionId = content.value("session_id").toString();
            QString ciphertext = content.value("ciphertext").toString();


            meta["encrypted"] = true;

            QString plaintextJson;
            bool sessionDecrypted = m_keyBackup && algorithm == "m.megolm.v1.aes-sha2"
                    && m_keyBackup->decrypt(roomId, sessionId, ciphertext, &plaintextJson);

            bool decrypted = sessionDecrypted;
            if (sessionDecrypted) {
                // handled: true whenever the inner event was successfully
                // decoded, even if it wasn't message-shaped (e.g. a
                // reaction -- emitDecryptedMessage() emits reactionAdded()
                // itself and leaves *builtEvent empty in that case, so this
                // correctly skips the meta/lastBody update below without
                // falling through to the "couldn't decrypt" placeholder,
                // which used to happen for every reaction/sticker sent into
                // an E2EE room).
                QVariantMap builtEvent;
                bool handled = emitDecryptedMessage(roomId, sender, eventId, ts, plaintextJson, false, &builtEvent);
                if (!handled) {
                    decrypted = false;
                } else if (!builtEvent.isEmpty()) {
                    QString msgtype = builtEvent.value("msgtype").toString();
                    QString body = builtEvent.value("body").toString();
                    RoomPolicy::preview(meta, ts, sender, msgtype == "m.text" ? body : (msgtype == "m.image" ? QString::fromUtf8("\xf0\x9f\x93\xb7 Photo") : body));
                }
            }

            if (decrypted) {
                ++m_cycleDecryptOk;
            } else {
                ++m_cycleDecryptFailed;
                QVariantMap outEvent;
                outEvent["eventId"] = eventId;
                outEvent["sender"] = sender;
                outEvent["msgtype"] = "m.text";
                outEvent["senderName"] = senderNameFor(roomId, sender);
                outEvent["needsRoomKey"] = !sessionDecrypted;
                outEvent["body"] = sessionDecrypted ? "Unsupported event" : "Encrypted message - key unavailable";
                outEvent["ts"] = ts;
                outEvent["isOutgoing"] = (sender == selfUserId);
                emit timelineEvent(roomId, outEvent);

                RoomPolicy::preview(meta, ts, sender, QString::fromUtf8("\xf0\x9f\x94\x92 Encrypted message"));

                if (!sessionDecrypted && algorithm == "m.megolm.v1.aes-sha2")
                    queueEncrypted(roomId, ev);
            }
            continue;
        }
        if (type == "m.reaction") {
            QVariantMap content = ev.value("content").toMap();
            QString targetEventId, key;
            if (parseReaction(type, content, &targetEventId, &key)) {
                emit reactionAdded(roomId, targetEventId, key, ev.value("sender").toString(), ev.value("event_id").toString());
            }
            continue;
        }
        if (type != "m.room.message" && type != "m.sticker") continue;

        QVariantMap content = ev.value("content").toMap();
        QString sender = ev.value("sender").toString();
        QString msgtype = type == "m.sticker" ? QString("m.sticker") : content.value("msgtype").toString();
        QString body = content.value("body").toString();
        QString replyToEventId = stripReplyFallback(content, &body);
        qint64 ts = ev.value("origin_server_ts").toLongLong();

        QVariantMap outEvent;
        outEvent["eventId"] = ev.value("event_id").toString();
        outEvent["sender"] = sender;
        outEvent["msgtype"] = msgtype;
        outEvent["body"] = body;
        outEvent["ts"] = ts;
        outEvent["isOutgoing"] = (sender == selfUserId);
        outEvent["senderAvatarMxc"] = m_memberAvatars.value(roomId).value(sender);
        outEvent["senderName"] = senderNameFor(roomId, sender);
        outEvent["isGroupChat"] = m_roomMemberIds.value(roomId).size() > 1;
        if (!replyToEventId.isEmpty()) outEvent["replyToEventId"] = replyToEventId;
        if (msgtype == "m.image" || msgtype == "m.file" || msgtype == "m.video" || msgtype == "m.audio" || msgtype == "m.sticker") {
            extractMediaFields(content, &outEvent);
        }
        emit timelineEvent(roomId, outEvent);

        RoomPolicy::preview(meta, ts, sender, msgtype == "m.text" ? body : (msgtype == "m.image" ? QString::fromUtf8("\xf0\x9f\x93\xb7 Photo") : body));
    }

    // --- ephemeral events: typing + read receipts ---
    QVariantList ephemeralEvents = roomObj.value("ephemeral").toMap().value("events").toList();
    for (int i = 0; i < ephemeralEvents.size(); ++i) {
        QVariantMap ev = ephemeralEvents.at(i).toMap();
        QString type = ev.value("type").toString();
        QVariantMap content = ev.value("content").toMap();

        if (type == "m.typing") {
            QStringList userIds;
            QVariantList ids = content.value("user_ids").toList();
            for (int j = 0; j < ids.size(); ++j) {
                QString uid = ids.at(j).toString();
                if (uid != selfUserId) userIds << uid;
            }
            emit typingUpdated(roomId, userIds);
        } else if (type == "m.receipt") {
            QMapIterator<QString, QVariant> evIt(content);
            while (evIt.hasNext()) {
                evIt.next();
                QString eventId = evIt.key();
                QVariantMap readers = evIt.value().toMap().value("m.read").toMap();
                QStringList userIds;
                QMapIterator<QString, QVariant> readerIt(readers);
                while (readerIt.hasNext()) {
                    readerIt.next();
                    if (readerIt.key() != selfUserId) userIds << readerIt.key();
                }
                if (!userIds.isEmpty()) emit receiptUpdated(roomId, eventId, userIds);
            }
        }
    }

    QVariantMap names;
    QHashIterator<QString, QString> nameIt(m_memberDisplayNames.value(roomId));
    while (nameIt.hasNext() && names.size() < 64) {
        nameIt.next();
        names[nameIt.key()] = nameIt.value();
    }
    meta["senderNames"] = names;

    // --- unread counters ---
    QVariantMap unread = roomObj.value("unread_notifications").toMap();
    bool previouslyUnread=meta.value("unreadCount").toInt()>0;
    RoomPolicy::applyUnread(meta, unread);
    if(previouslyUnread&&unread.contains("notification_count")&&meta.value("unreadCount").toInt()==0)
        emit roomSilenced(roomId);

    m_roomMeta[roomId] = meta;

    publishRoom(roomId, meta);
}

void SyncEngine::processInvitedRoom(const QString &roomId, const QVariantMap &roomObj)
{
    QVariantList inviteStateEvents = roomObj.value("invite_state").toMap().value("events").toList();
    QString roomName = roomId;
    QString inviterId;
    for (int i = 0; i < inviteStateEvents.size(); ++i) {
        QVariantMap ev = inviteStateEvents.at(i).toMap();
        QString type = ev.value("type").toString();
        if (type == "m.room.name") {
            QString name = ev.value("content").toMap().value("name").toString();
            if (!name.isEmpty()) roomName = name;
        } else if (type == "m.room.member" && ev.value("content").toMap().value("membership").toString() == "invite") {
            inviterId = ev.value("sender").toString();
        }
    }
    emit inviteReceived(roomId, inviterId, roomName);
}

bool SyncEngine::emitDecryptedMessage(const QString &roomId, const QString &sender, const QString &eventId, qint64 ts, const QString &plaintextJson, bool isUpdate, QVariantMap *outBuiltEvent)
{
    JsonDataAccess jda;
    QVariant parsed = jda.loadFromBuffer(plaintextJson.toUtf8());
    if (jda.hasError()) return false;

    QVariantMap innerEvent = parsed.toMap();
    if (innerEvent.value("room_id").toString() != roomId) return false;
    QString innerType = innerEvent.value("type").toString();
    QVariantMap content = innerEvent.value("content").toMap();

    if (innerType == "com.beeper.message_send_status") {
        emit bridgeStatus(roomId, content, ts);

        return true;
    }
    if (innerType == "m.reaction") {
        // Handled here, not as a displayable event: *outBuiltEvent stays
        // empty on purpose, which the caller (processJoinedRoom's
        // m.room.encrypted branch) treats as "decrypted fine, nothing more
        // to show" rather than falling back to the "couldn't decrypt"
        // placeholder.
        QString targetEventId, key;
        if (parseReaction(innerType, content, &targetEventId, &key)) {
            emit reactionAdded(roomId, targetEventId, key, sender, eventId);
        }
        return true;
    }

    if (innerType != "m.room.message" && innerType != "m.sticker") return false;

    QString msgtype = innerType == "m.sticker" ? QString("m.sticker") : content.value("msgtype").toString();
    QString body = content.value("body").toString();
    QString replyToEventId = stripReplyFallback(content, &body);

    QVariantMap outEvent;
    outEvent["decrypted"] = true;
    outEvent["eventId"] = eventId;
    outEvent["sender"] = sender;
    outEvent["msgtype"] = msgtype;
    outEvent["body"] = body;
    outEvent["ts"] = ts;
    outEvent["isOutgoing"] = (sender == m_api->userId());
    outEvent["senderAvatarMxc"] = m_memberAvatars.value(roomId).value(sender);
    outEvent["senderName"] = senderNameFor(roomId, sender);
    outEvent["isGroupChat"] = m_roomMemberIds.value(roomId).size() > 1;
    if (!replyToEventId.isEmpty()) outEvent["replyToEventId"] = replyToEventId;
    if (msgtype == "m.image" || msgtype == "m.file" || msgtype == "m.video" || msgtype == "m.audio" || msgtype == "m.sticker") {
        extractMediaFields(content, &outEvent);
    }

    if (isUpdate) emit timelineEventUpdated(roomId, outEvent);
    else emit timelineEvent(roomId, outEvent);

    if (outBuiltEvent) *outBuiltEvent = outEvent;
    return true;
}

void SyncEngine::onKeyBackupUnlocked()
{
    // Messages that failed to decrypt (and got their "encrypted" placeholder
    // shown) *before* the backup was unlocked already called requestSession()
    // once, but it no-op'd immediately since m_keyBackup wasn't unlocked yet
    // -- so no HTTP request was ever actually made for them, and nothing
    // retries them on its own. Re-issue those now that we can actually fetch
    // sessions from the server backup.
    if (!m_keyBackup || !m_keyBackup->isUnlocked()) return;
    QStringList pendingKeys = m_pendingEncrypted.keys();
    for (int i = 0; i < pendingKeys.size(); ++i) {
        int sep = pendingKeys.at(i).lastIndexOf('|');
        if (sep < 0) continue;
        QString roomId = pendingKeys.at(i).left(sep);
        QString sessionId = pendingKeys.at(i).mid(sep + 1);
        m_keyBackup->requestSession(roomId, sessionId);
    }
}

void SyncEngine::onKeySessionReady(const QString &roomId, const QString &sessionId)
{
    QList<PendingEncryptedEvent> pending = m_pendingEncrypted.take(roomId + "|" + sessionId);
    if (pending.isEmpty() || !m_keyBackup) return;

    QVariantMap meta = m_roomMeta.value(roomId);
    bool metaChanged = false;

    for (int i = 0; i < pending.size(); ++i) {
        const PendingEncryptedEvent &ev = pending.at(i);
        QString plaintextJson;
        if (!m_keyBackup->decrypt(roomId, sessionId, ev.ciphertext, &plaintextJson)) {
            m_pendingEncrypted[roomId + "|" + sessionId].append(ev);
            continue;
        }

        QVariantMap builtEvent;
        if (!emitDecryptedMessage(roomId, ev.sender, ev.eventId, ev.ts, plaintextJson, true, &builtEvent)) continue;
        if (builtEvent.isEmpty()) continue; // handled (e.g. a reaction), not a displayable event

        if (ev.ts >= meta.value("lastTs").toLongLong()) {
            QString msgtype = builtEvent.value("msgtype").toString();
            QString body = builtEvent.value("body").toString();
            RoomPolicy::preview(meta, ev.ts, ev.sender, msgtype == "m.text" ? body : (msgtype == "m.image" ? QString::fromUtf8("\xf0\x9f\x93\xb7 Photo") : body));
            metaChanged = true;
        }
    }

    if (!metaChanged || !m_roomMeta.contains(roomId)) return;
    m_roomMeta[roomId] = meta;
    saveRoomCache();

    publishRoom(roomId, meta);
}

void SyncEngine::queueEncrypted(const QString &roomId, const QVariantMap &ev)
{
    const QVariantMap c = ev.value("content").toMap();
    const QString session = c.value("session_id").toString();
    if (!m_keyBackup || session.isEmpty() || c.value("algorithm").toString() != "m.megolm.v1.aes-sha2") return;
    PendingEncryptedEvent p;
    p.eventId = ev.value("event_id").toString();
    p.sender = ev.value("sender").toString();
    p.ts = ev.value("origin_server_ts").toLongLong();
    p.ciphertext = c.value("ciphertext").toString();
    p.senderKey = c.value("sender_key").toString();
    if (p.eventId.isEmpty() || p.ciphertext.isEmpty()) return;
    const QString key = roomId + "|" + session;
    QList<PendingEncryptedEvent> &waiting = m_pendingEncrypted[key];
    bool duplicate = false;
    for (int i = 0; i < waiting.size(); ++i)
        if (waiting.at(i).eventId == p.eventId) duplicate = true;
    if (!duplicate) waiting.append(p);
    if (waiting.size() > 256) waiting.removeFirst();
    if(!m_singleShot && !duplicate){
        if(roomId==m_openRoom&&(!m_openRetry->isActive()||m_openAttempt>1)){
            m_openAttempt=0;m_openRetry->start(6000);
        }
        if(!m_retryQueue.contains(key))m_retryQueue.append(key);
        m_attempts.remove(key);
        if(!m_keyRetry->isActive())m_keyRetry->start(32000);
    }
    m_keyBackup->requestSession(roomId, session);
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (m_olmCrypto && now >= m_nextRequest.value(key)) {
        m_nextRequest[key] = now + 120000;
        m_olmCrypto->requestRoomKey(roomId, session, c.value("sender_key").toString());
    }
}

void SyncEngine::retryMissingKeys()
{
    if(!m_running||m_singleShot||!m_api->isLoggedIn()||!m_keyBackup)return;
    const int count=qMin(4,m_retryQueue.size());
    for(int i=0;i<count;++i){
        QString key=m_retryQueue.takeFirst();
        if(!m_pendingEncrypted.contains(key)){m_attempts.remove(key);continue;}
        const int sep=key.lastIndexOf('|');
        if(sep<1)continue;
        QString room=key.left(sep), session=key.mid(sep+1);
        // The background service may have persisted the key since /sync.
        onKeySessionReady(room,session);
        if(!m_pendingEncrypted.contains(key)){m_attempts.remove(key);continue;}
        m_keyBackup->requestSession(room,session,!m_attempts.contains(key));
        const qint64 now=QDateTime::currentMSecsSinceEpoch();
        if(m_olmCrypto && now>=m_nextRequest.value(key)){
            m_nextRequest[key]=now+120000;
            m_olmCrypto->requestRoomKey(room,session,m_pendingEncrypted.value(key).first().senderKey);
        }
        if(++m_attempts[key]<4)m_retryQueue.append(key);
        else m_attempts.remove(key);
    }
    if(!m_retryQueue.isEmpty())m_keyRetry->start(32000);
}

void SyncEngine::pauseKeyRecovery(){
    m_openRetry->stop();m_openRoom.clear();m_openAttempt=0;
}
void SyncEngine::retryRoomKeys(const QString &roomId){
    const QString room=roomId;
    pauseKeyRecovery();
    if(m_singleShot||room.isEmpty())return;
    m_openRoom=room;
    m_openRetry->start(1);
}
void SyncEngine::retryOpenRoom(){
    if(!m_running||m_singleShot||m_openRoom.isEmpty()||!m_api->isLoggedIn()||!m_keyBackup)return;
    const QString room=m_openRoom,prefix=room+"|";
    // Independent of the account-wide history backlog. Prioritize recent sessions.
    QMultiMap<qint64,QString> recent;
    QHash<QString,QList<PendingEncryptedEvent> >::const_iterator it=m_pendingEncrypted.constBegin();
    for(;it!=m_pendingEncrypted.constEnd();++it){
        if(!it.key().startsWith(prefix)||it.value().isEmpty())continue;
        qint64 ts=0;
        for(int i=0;i<it.value().size();++i)ts=qMax(ts,it.value().at(i).ts);
        recent.insert(-ts,it.key());
    }
    int remaining=0;
    QMultiMap<qint64,QString>::const_iterator k=recent.constBegin();
    for(int n=0;k!=recent.constEnd()&&n<3;++k,++n){
        const QString key=k.value(),session=key.mid(prefix.size());
        onKeySessionReady(room,session);
        if(!m_pendingEncrypted.contains(key))continue;
        ++remaining;
        m_keyBackup->requestSession(room,session,true);
        const qint64 now=QDateTime::currentMSecsSinceEpoch();
        if(m_olmCrypto&&now>=m_nextRequest.value(key)){
            m_nextRequest[key]=now+120000;
            m_olmCrypto->requestRoomKey(room,session,m_pendingEncrypted.value(key).first().senderKey);
        }
    }
    static const int waits[]={6000,12000,24000,48000,60000,120000};
    if((remaining||recent.size()>3)&&room==m_openRoom&&m_openAttempt<6)
        m_openRetry->start(waits[m_openAttempt++]);
}

void SyncEngine::publishRoom(const QString &roomId, const QVariantMap &meta)
{
    QVariantMap summary = meta;
    const QStringList aliases = RoomPolicy::aliases(meta);
    if (summary.value("name").toString().trimmed().isEmpty())
        summary["name"] = aliases.isEmpty() ? roomId : aliases.first();
    summary["aliases"] = aliases.join(" ");
    summary.remove("senderNames");
    summary["unreadCount"] = meta.value("unreadCount").toInt();
    summary["lastBody"] = meta.value("lastBody").toString();
    summary["lastTs"] = meta.value("lastTs").toLongLong();
    summary["avatarMxc"] = meta.value("avatarMxc").toString();
    emit roomUpdated(roomId, summary);
}
