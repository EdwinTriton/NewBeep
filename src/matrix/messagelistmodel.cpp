#include "roompolicy.hpp"
#include "redactionpath.hpp"
#include "messagelistmodel.hpp"
#include "matrixapi.hpp"
#include "timelinestore.hpp"
#include "mediamanager.hpp"
#include "keybackupmanager.hpp"
#include "olmcryptomanager.hpp"
#include "bbportlog.hpp"

#include <bb/cascades/ArrayDataModel>
#include <bb/data/JsonDataAccess>
#include <bb/system/Clipboard>

#include <QNetworkReply>
#include <QTimer>
#include <QSettings>
#include "tapes.hpp"
#include <QUrl>
#include <QDateTime>
#include <QFileInfo>
#include <QMapIterator>

using namespace bb::cascades;
using namespace bb::data;

static const int kTypingStopDelayMs = 4000;
static const int kHistoryPageSize = 30;

MessageRowActions::MessageRowActions(MessageListModel *owner) :
        QObject(owner), m_owner(owner)
{
}

void MessageRowActions::setData(const QString &eventId, const QString &senderId, const QString &senderShort, const QString &bodyPreview, const QString &msgtype, bool isOutgoing)
{
    m_eventId = eventId;
    m_senderId = senderId;
    m_senderShort = senderShort;
    m_bodyPreview = bodyPreview;
    m_msgtype = msgtype;
    m_isOutgoing = isOutgoing;
}

void MessageListModel::chooseRoomLed(const QString &roomId)
{
    if (m_store && !roomId.isEmpty()) emit ledRequested(roomId, m_store->eventsForRoom(roomId));
}

void MessageRowActions::reply()
{
    if (m_owner) m_owner->setReplyTarget(m_eventId, m_senderId, m_senderShort, m_bodyPreview);
}

void MessageRowActions::edit()
{
    if (m_owner && m_msgtype == "m.text" && m_isOutgoing) m_owner->setEditTarget(m_eventId, m_bodyPreview);
}

void MessageRowActions::copy()
{
    if (m_msgtype != "m.text") return;
    bb::system::Clipboard clipboard;
    clipboard.clear();
    clipboard.insert("text/plain", m_bodyPreview.toUtf8());
}

void MessageRowActions::remove()
{
    if (m_owner && !redacted) m_owner->redactMessage(m_eventId);
}

void MessageRowActions::seek(int ms)
{
    if (m_owner && m_owner->playingAudioEventId() == m_eventId) m_owner->setSeekRequestMs(ms);
}

// Same msgtype->preview-label mapping the composer's reply banner needs,
// previously duplicated in QML (main.qml's onTriggered) -- centralized here
// since rowActionsFor() below needs it too now.
static QString previewTextFor(const QVariantMap &item)
{
    QString msgtype = item.value("msgtype").toString();
    if (msgtype == "m.text") return item.value("body").toString();
    if (msgtype == "m.image") return QString::fromUtf8("Photo");
    if (msgtype == "m.video") return QString::fromUtf8("Video");
    if (msgtype == "m.audio") return QString::fromUtf8("Voice message");
    if (msgtype == "m.sticker") return QString::fromUtf8("Sticker");
    return QString::fromUtf8("File");
}

// Same shape as SyncEngine's helper of the same name: media messages carry
// their mxc:// URI as plain content.url in unencrypted rooms, or as
// content.file.url (plus the AES-256-CTR key/iv/hash) in E2EE rooms.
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
    (*outEvent)["mediaDuration"] = info.value("duration").toInt();

    // Same Instagram-Reel detection as SyncEngine's helper of the same name.
    QString externalUrl = content.value("external_url").toString();
    if (externalUrl.contains("instagram.com/p/") || externalUrl.contains("instagram.com/reel/") || externalUrl.contains("instagram.com/reels/")) {
        (*outEvent)["instagramUrl"] = externalUrl;
    }
}

// Same shape as SyncEngine's helper of the same name.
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

// Same shape as SyncEngine's helper of the same name.
static bool parseReaction(const QString &type, const QVariantMap &content, QString *targetEventId, QString *key)
{
    if (type != "m.reaction") return false;
    QVariantMap relatesTo = content.value("m.relates_to").toMap();
    if (relatesTo.value("rel_type").toString() != "m.annotation") return false;
    *targetEventId = relatesTo.value("event_id").toString();
    *key = relatesTo.value("key").toString();
    return !targetEventId->isEmpty() && !key->isEmpty();
}

MessageListModel::MessageListModel(MatrixApi *api, TimelineStore *store, MediaManager *media, KeyBackupManager *keyBackup, OlmCryptoManager *olmCrypto, QObject *parent) :
        QObject(parent),
        m_api(api),
        m_store(store),
        m_media(media),
        m_keyBackup(keyBackup),
        m_olmCrypto(olmCrypto),
        m_model(new ArrayDataModel(this)),
        m_sending(false),
        m_loadingHistory(false),
        m_historyExhausted(false),
        m_typingActiveSent(false),
        m_typingStopTimer(new QTimer(this)),
        m_roomMembersKnown(false),
        m_roomIsGroupChat(false),
        m_audioIsPlaying(false),
        m_audioPositionMs(0),
        m_audioDurationMs(0),
        m_seekRequestMs(0)
{
    m_historyGeneration = 0;
    m_foreground = true;
    connect(m_api, SIGNAL(loggedInChanged()), this, SLOT(onAccountChanged()));
    m_instagramVideoResult["ok"] = false;
    m_instagramVideoResult["eventId"] = QString();
    connect(m_store, SIGNAL(eventAppended(QString,QVariantMap)), this, SLOT(onEventAppended(QString,QVariantMap)));
    connect(m_store, SIGNAL(eventUpdated(QString,QVariantMap)), this, SLOT(onEventUpdated(QString,QVariantMap)));
    connect(m_store, SIGNAL(historyPrepended(QString,QVariantList)), this, SLOT(onHistoryPrepended(QString,QVariantList)));
    connect(m_store, SIGNAL(typingChanged(QString,QStringList)), this, SLOT(onTypingChanged(QString,QStringList)));
    connect(m_store, SIGNAL(receiptChanged(QString,QString,QStringList)), this, SLOT(onReceiptChanged(QString,QString,QStringList)));
    connect(m_store, SIGNAL(reactionsChanged(QString,QString,QVariantList)), this, SLOT(onReactionsChanged(QString,QString,QVariantList)));
    connect(m_media, SIGNAL(mediaReady(QString,QString)), this, SLOT(onMediaReady(QString,QString)));
    connect(m_media, SIGNAL(mediaFailed(QString)), this, SLOT(onMediaFailed(QString)));
    connect(m_media, SIGNAL(thumbnailReady(QString,QString)), this, SLOT(onThumbnailReady(QString,QString)));
    connect(m_media, SIGNAL(instagramVideoReady(QString,QString)), this, SLOT(onInstagramVideoReady(QString,QString)));
    connect(m_media, SIGNAL(instagramVideoFailed(QString)), this, SLOT(onInstagramVideoFailed(QString)));
    connect(m_media, SIGNAL(instagramCarouselReady(QString,QVariantList)), this, SLOT(onInstagramCarouselReady(QString,QVariantList)));
    connect(m_media, SIGNAL(instagramCarouselFailed(QString)), this, SLOT(onInstagramCarouselFailed(QString)));
    connect(m_media, SIGNAL(uploadFinished(QString,QString,QString,bool,QVariantMap)), this, SLOT(onUploadFinished(QString,QString,QString,bool,QVariantMap)));
    connect(m_olmCrypto, SIGNAL(sendSucceeded(QString)), this, SLOT(onEncryptedSendSucceeded(QString)));
    connect(m_olmCrypto, SIGNAL(sendFailed(QString,QString)), this, SLOT(onEncryptedSendFailed(QString,QString)));

    const QSettings prefs(Tapes::file(),QSettings::IniFormat);
    m_recentEmoji=prefs.value("chat/recents").toStringList().mid(0,8);
    m_recentsDirty=false;
    m_defaultReaction=prefs.value("chat/defaultReaction").toString();
    if(m_defaultReaction.isEmpty() || m_defaultReaction.size()>32)
        m_defaultReaction=QString::fromUtf8("\xf0\x9f\x90\xb0");
    m_pulseTimer=new QTimer(this);
    m_pulseTimer->setSingleShot(true);
    connect(m_pulseTimer,SIGNAL(timeout()),this,SLOT(clearReactionPulse()));
    m_tapTimer=new QTimer(this);
    m_tapTimer->setSingleShot(true);
    m_tapMedia=false;
    m_mediaTapSerial=0;
    connect(m_tapTimer,SIGNAL(timeout()),this,SLOT(finishBubbleTap()));
    m_typingStopTimer->setSingleShot(true);
    connect(m_typingStopTimer, SIGNAL(timeout()), this, SLOT(onTypingStopTimeout()));
}

MessageListModel::~MessageListModel()
{
    saveRecents();
}

void MessageListModel::rememberEmoji(const QString &key)
{
    if(key.isEmpty() || key.size()>32 || m_recentEmoji.value(0)==key)return;
    m_recentEmoji.removeAll(key);
    m_recentEmoji.prepend(key);
    if(m_recentEmoji.size()>8)m_recentEmoji.removeLast();
    if(!m_recentsDirty)QTimer::singleShot(800,this,SLOT(saveRecents()));
    m_recentsDirty=true;
}

void MessageListModel::saveRecents()
{
    if(!m_recentsDirty)return;
    QSettings(Tapes::file(),QSettings::IniFormat).setValue("chat/recents",m_recentEmoji);
    m_recentsDirty=false;
}

QString MessageListModel::roomId() const
{
    return m_roomId;
}

QObject* MessageListModel::model() const
{
    return m_model;
}

QString MessageListModel::typingText() const
{
    return m_typingText;
}

bool MessageListModel::isSending() const
{
    return m_sending;
}

QString MessageListModel::lastSendError() const
{
    return m_lastSendError;
}

bool MessageListModel::attachmentBusy() const
{
    if (m_roomId.isEmpty()) return false;
    const QList<PendingUpload> all_upload227 = m_pendingUploads.values();
    for (int i_upload=0; i_upload<all_upload227.size(); ++i_upload) {
        const PendingUpload &upload = all_upload227.at(i_upload);
        if (upload.roomId == m_roomId) return true;
    }
    return m_otherSends.values().contains(m_roomId);
}

void MessageListModel::setSending(bool sending)
{
    if (m_sending == sending) return;
    m_sending = sending;
    emit sendingChanged();
}

bool MessageListModel::isLoadingHistory() const
{
    return m_loadingHistory;
}

bool MessageListModel::isHistoryExhausted() const
{
    return m_historyExhausted;
}

void MessageListModel::setLoadingHistory(bool loading)
{
    if (m_loadingHistory == loading) return;
    m_loadingHistory = loading;
    emit loadingHistoryChanged();
}

void MessageListModel::setHistoryExhausted(bool exhausted)
{
    if (m_historyExhausted == exhausted) return;
    m_historyExhausted = exhausted;
    emit historyExhaustedChanged();
}

// A ListItemComponent delegate in this Cascades build turns out NOT to
// inherit main.qml's document context at all -- confirmed on-device via the
// QML debug console, which showed "ReferenceError: Can't find variable:
// messageListModel" for every binding inside the message bubble delegate
// that referenced this object directly, even though the exact same
// identifier resolves fine at Page/ListView scope (e.g. in
// messageView.onTriggered). ListItemData -- the per-row QVariantMap --
// is the only channel that reliably reaches the delegate, so playback state
// is written into the relevant row's own item instead of being exposed only
// as a Q_PROPERTY for the delegate to (unsuccessfully) reach out for.
void MessageListModel::patchAudioPlaybackItem(const QString &eventId, bool playing, int positionMs, int durationMs)
{
    if (eventId.isEmpty()) return;
    for (int i = 0; i < m_model->size(); ++i) {
        QVariantMap item = m_model->value(i).toMap();
        if (item.value("eventId").toString() == eventId) {
            item["isPlayingAudio"] = playing;
            item["audioLivePositionMs"] = positionMs;
            item["audioLiveDurationMs"] = durationMs;
            m_model->replace(i, item);
            break;
        }
    }
}

QString MessageListModel::playingAudioEventId() const { return m_playingAudioEventId; }

void MessageListModel::setPlayingAudioEventId(const QString &eventId)
{
    if (m_playingAudioEventId == eventId) return;
    // Clear the previous track's row so it doesn't keep showing stale
    // position/duration or a "playing" chip once a different one is loaded.
    if (!m_playingAudioEventId.isEmpty()) {
        patchAudioPlaybackItem(m_playingAudioEventId, false, 0, 0);
    }
    m_playingAudioEventId = eventId;
    emit playingAudioEventIdChanged();
    patchAudioPlaybackItem(m_playingAudioEventId, m_audioIsPlaying, m_audioPositionMs, m_audioDurationMs);
}

bool MessageListModel::audioIsPlaying() const { return m_audioIsPlaying; }

void MessageListModel::setAudioIsPlaying(bool playing)
{
    if (m_audioIsPlaying == playing) return;
    m_audioIsPlaying = playing;
    emit audioIsPlayingChanged();
    patchAudioPlaybackItem(m_playingAudioEventId, m_audioIsPlaying, m_audioPositionMs, m_audioDurationMs);
}

int MessageListModel::audioPositionMs() const { return m_audioPositionMs; }

void MessageListModel::setAudioPositionMs(int ms)
{
    if (m_audioPositionMs == ms) return;
    m_audioPositionMs = ms;
    emit audioPositionMsChanged();
    patchAudioPlaybackItem(m_playingAudioEventId, m_audioIsPlaying, m_audioPositionMs, m_audioDurationMs);
}

int MessageListModel::audioDurationMs() const { return m_audioDurationMs; }

void MessageListModel::setAudioDurationMs(int ms)
{
    if (m_audioDurationMs == ms) return;
    m_audioDurationMs = ms;
    emit audioDurationMsChanged();
    patchAudioPlaybackItem(m_playingAudioEventId, m_audioIsPlaying, m_audioPositionMs, m_audioDurationMs);
}

int MessageListModel::seekRequestMs() const { return m_seekRequestMs; }

void MessageListModel::setSeekRequestMs(int ms)
{
    // Deliberately no early-return-on-equal here: this is a one-shot
    // "please seek to this position" request, not steady-state UI state --
    // dragging back to a millisecond already requested (e.g. after playback
    // moved past it) must still re-fire seekRequestMsChanged().
    m_seekRequestMs = ms;
    emit seekRequestMsChanged();
}

QVariantMap MessageListModel::instagramVideoResult() const { return m_instagramVideoResult; }

QVariantMap MessageListModel::toDisplayItem(const QVariantMap &rawEvent) const
{
    QVariantMap item = rawEvent;
    qint64 ts = rawEvent.value("ts").toLongLong();
    item["timeText"] = QDateTime::fromMSecsSinceEpoch(ts).toLocalTime().toString("HH:mm");

    QString sender = rawEvent.value("sender").toString();
    // Prefer the authoritative /joined_members-backed cache (complete,
    // covers history-paginated senders too) over the per-event senderName
    // SyncEngine attaches on the fly (best-effort, lazy_load_members-
    // limited); fall back to the MXID local part if neither has it yet.
    QString senderName = m_roomMemberNames.value(sender);
    if (senderName.isEmpty()) senderName = rawEvent.value("senderName").toString();
    if (senderName.isEmpty()) {
        int colonIdx = sender.indexOf(':');
        senderName = colonIdx > 0 ? sender.mid(1, colonIdx - 1) : sender;
    }
    item["senderShort"] = senderName.isEmpty() ? sender : senderName;
    item["isGroupChat"] = m_roomMembersKnown ? m_roomIsGroupChat : rawEvent.value("isGroupChat").toBool();

    QString mediaMxc = rawEvent.value("mediaMxc").toString();
    if (!mediaMxc.isEmpty()) {
        item["mediaLocalUrl"] = m_media->cachedMedia(mediaMxc);
        item["mediaDeferred"] = item.value("mediaLocalUrl").toString().isEmpty();
    }

    QString senderAvatarMxc = m_roomMemberAvatars.value(sender);
    if (senderAvatarMxc.isEmpty()) senderAvatarMxc = rawEvent.value("senderAvatarMxc").toString();
    if (!senderAvatarMxc.isEmpty()) {
        if (item.value("senderAvatarMxc").toString() != senderAvatarMxc)
            item.remove("senderAvatarLocalUrl");
        item["senderAvatarMxc"] = senderAvatarMxc;
    }

    QString replyToEventId = rawEvent.value("replyToEventId").toString();
    if (!replyToEventId.isEmpty()) {
        // Best-effort: the parent is usually already cached (replies always
        // target an earlier event in the same room), but if it scrolled out
        // of TimelineStore's bounded cache or hasn't been paginated in yet,
        // fall back to a generic label rather than showing nothing.
        item["replyPreview"] = QString::fromUtf8("Original message");
        QVariantList roomEvents = m_store->eventsForRoom(m_roomId);
        for (int i = 0; i < roomEvents.size(); ++i) {
            QVariantMap parent = roomEvents.at(i).toMap();
            if (parent.value("eventId").toString() != replyToEventId) continue;
            QString parentSender = parent.value("sender").toString();
            QString parentName = m_roomMemberNames.value(parentSender);
            if (parentName.isEmpty()) parentName = parent.value("senderName").toString();
            if (parentName.isEmpty()) {
                int parentColonIdx = parentSender.indexOf(':');
                parentName = parentColonIdx > 0 ? parentSender.mid(1, parentColonIdx - 1) : parentSender;
            }
            QString parentBody = parent.value("body").toString();
            if (parentBody.length() > 80) parentBody = parentBody.left(80) + QString::fromUtf8("\xe2\x80\xa6");
            item["quoteAuthor"] = parentName.isEmpty() ? parentSender : parentName;
            item["replyPreview"] = parentBody.isEmpty() ? QString("Original message") : parentBody;
            break;
        }
    }

    QString eventId = item.value("eventId").toString();
    if (!eventId.isEmpty()) {
        MessageRowActions *row = rowActionsFor(eventId, sender, item.value("senderShort").toString(),
                previewTextFor(item), item.value("msgtype").toString(), item.value("isOutgoing").toBool());
        row->redacted = item.value("isRedacted").toBool();
        item["actions"] = QVariant::fromValue<QObject*>(row);
    }
    return item;
}

MessageRowActions* MessageListModel::rowActionsFor(const QString &eventId, const QString &senderId, const QString &senderShort, const QString &bodyPreview, const QString &msgtype, bool isOutgoing) const
{
    MessageRowActions *actions = m_rowActions.value(eventId);
    if (!actions) {
        actions = new MessageRowActions(const_cast<MessageListModel*>(this));
        m_rowActions.insert(eventId, actions);
    }
    actions->setData(eventId, senderId, senderShort, bodyPreview, msgtype, isOutgoing);
    return actions;
}

void MessageListModel::setRoomId(const QString &roomId)
{
    if (m_roomId == roomId) return;
    cancelBubbleTap();
    clearReactionPulse();
    if (m_typingActiveSent && m_api->isLoggedIn()) sendTypingState(false);
    jumpCancel();
    ++m_historyGeneration;
    m_autoQueue.clear();
    m_roomId = roomId;
    emit attachmentBusyChanged();
    setSending(m_textSends.values().contains(roomId));
    emit draftChanged();
    m_model->clear();
    // Let Cascades release recycled delegate bindings before retiring their actions.
    for(QHash<QString,MessageRowActions*>::const_iterator it=m_rowActions.constBegin();it!=m_rowActions.constEnd();++it)
        it.value()->deleteLater();
    m_rowActions.clear();
    clearReplyTarget();
    clearEditTarget();
    // Both are per-room UI state that must not leak into whichever room is
    // opened next: an edit target left staged from a different room would
    // let sendText() build an m.replace pointing at an event that doesn't
    // even exist in the new room (wrong roomId + foreign eventId); a stale
    // send-failure banner would just be misleading, showing "invio non
    // riuscito" for a room nothing was ever sent in.
    if (!m_lastSendError.isEmpty()) {
        m_lastSendError.clear();
        emit sendFailed(m_lastSendError);
    }
    setLoadingHistory(false);
    setHistoryExhausted(false);
    m_roomMemberNames.clear();
    m_roomMemberAvatars.clear();
    m_roomMembersKnown = false;
    m_roomIsGroupChat = false;
    if (roomId.isEmpty()) {
        m_typingText.clear();
        emit typingTextChanged();
        emit roomIdChanged();
        return;
    }
    fetchRoomMembers(roomId);

    QVariantList cached = m_store->eventsForRoom(roomId);
    // Temporary diagnostic (see conversation -- rooms reported opening empty
    // on first login, only fixed by leaving and reopening): this is a
    // one-time snapshot read of TimelineStore at the moment the room is
    // opened, not a query that re-runs later, so an empty result here means
    // either the room genuinely has no history yet, or this room's slice of
    // the first /sync response hadn't been processed into TimelineStore yet
    // when the user tapped in.
    bbportLog(QString("[BBport:room] setRoomId %1 cached=%2 prevBatch=%3")
                  .arg(roomId).arg(cached.size()).arg(m_store->prevBatchFor(roomId).isEmpty() ? "empty" : "set"));
    QVariantList displayItems;
    for (int i = cached.size() - 1; i >= 0; --i) {
        displayItems << toDisplayItem(cached.at(i).toMap());
    }
    m_model->append(displayItems);

    // A resumed sync might have only a single new message.
    if (cached.size() < kHistoryPageSize) loadOlderMessages();

    QStringList typingUsers = m_store->typingUsersForRoom(roomId);
    m_typingText = typingUsers.isEmpty() ? QString() : QString("Typing...");

    emit roomIdChanged();
    emit typingTextChanged();

    if (m_model->size() > 0)
        markRead(m_latestEvents.value(roomId, m_model->value(0).toMap().value("eventId").toString()));
}

void MessageListModel::fetchRoomMembers(const QString &roomId)
{
    QString path = QString("/rooms/%1/joined_members").arg(QString(QUrl::toPercentEncoding(roomId)));
    QNetworkReply *reply = m_api->apiGet(path);
    m_roomMembersReplyRoom[reply] = roomId;
    connect(reply, SIGNAL(finished()), this, SLOT(onRoomMembersReplyFinished()));
}

void MessageListModel::onRoomMembersReplyFinished()
{
    QNetworkReply *reply = qobject_cast<QNetworkReply*>(sender());
    if (!reply) return;
    QString roomId = m_roomMembersReplyRoom.take(reply);
    bool ok = false;
    QVariant parsed = MatrixApi::parseJson(reply, &ok);
    reply->deleteLater();
    if (!ok || roomId != m_roomId) return; // stale: user switched rooms before this landed

    QVariantMap joined = parsed.toMap().value("joined").toMap();
    QString selfUserId = m_api->userId();
    int otherCount = 0;
    QMapIterator<QString, QVariant> it(joined);
    while (it.hasNext()) {
        it.next();
        QString userId = it.key();
        QVariantMap info = it.value().toMap();
        QString displayName = info.value("display_name").toString();
        if (!displayName.isEmpty()) m_roomMemberNames[userId] = displayName;
        QString avatarUrl = info.value("avatar_url").toString();
        if (!avatarUrl.isEmpty()) m_roomMemberAvatars[userId] = avatarUrl;
        if (userId != selfUserId) ++otherCount;
    }
    m_roomIsGroupChat = otherCount > 1;
    m_roomMembersKnown = true;

    // Refresh everything already rendered: some items may have been built
    // with the raw-MXID fallback name before this fetch landed.
    for (int i = 0; i < m_model->size(); ++i) {
        m_model->replace(i, toDisplayItem(m_model->value(i).toMap()));
    }
}

void MessageListModel::onEventAppended(const QString &roomId, const QVariantMap &event)
{
    if (roomId != m_roomId) return;
    // Temporary diagnostic (see setRoomId()'s comment) -- confirms whether a
    // room opened before its first-sync data landed actually does receive
    // this live signal afterwards (it should, since TimelineStore's
    // eventAppended is connected in the constructor regardless of which
    // room is currently open).
    bbportLog(QString("[BBport:room] onEventAppended room=%1 eventId=%2 modelSizeNow=%3")
                  .arg(roomId, event.value("eventId").toString()).arg(m_model->size() + 1));
    m_model->insert(0, toDisplayItem(event));
    // The following room summary includes reactions after this bubble.
}

void MessageListModel::onHistoryPrepended(const QString &roomId, const QVariantList &events)
{
    if (roomId != m_roomId || events.isEmpty()) return;
    // Insert at the far end one item at a time to preserve the viewport.
    for (int i = events.size() - 1; i >= 0; --i)
        m_model->append(toDisplayItem(events.at(i).toMap()));
}

void MessageListModel::onEventUpdated(const QString &roomId, const QVariantMap &event)
{
    if (roomId != m_roomId) return;
    QString eventId = event.value("eventId").toString();
    for (int i = 0; i < m_model->size(); ++i) {
        QVariantMap existing = m_model->value(i).toMap();
        if (existing.value("eventId").toString() == eventId) {
            QVariantMap merged = toDisplayItem(event);
            m_model->replace(i, merged);
            break;
        }
    }
}

void MessageListModel::onTypingChanged(const QString &roomId, const QStringList &userIds)
{
    if (roomId != m_roomId) return;
    if (m_typingText.isEmpty() == userIds.isEmpty()) return;
    m_typingText = userIds.isEmpty() ? QString() : QString("Typing...");
    emit typingTextChanged();
}

void MessageListModel::onReceiptChanged(const QString &roomId, const QString &eventId, const QStringList &userIds)
{
    if (roomId != m_roomId) return;
    for (int i = 0; i < m_model->size(); ++i) {
        QVariantMap item = m_model->value(i).toMap();
        if (item.value("eventId").toString() == eventId) {
            if (userIds.isEmpty() || item.value("seen").toBool() || item.value("isRedacted").toBool()
                    || !item.value("isOutgoing").toBool()) return;
            item["seen"] = true;
            m_model->replace(i, item);
            break;
        }
    }
}

void MessageListModel::onReactionsChanged(const QString &roomId, const QString &eventId, const QVariantList &reactions)
{
    if (roomId != m_roomId) return;
    for (int i = 0; i < m_model->size(); ++i) {
        QVariantMap item = m_model->value(i).toMap();
        if (item.value("eventId").toString() == eventId) {
            item["reactions"] = reactions;
            m_model->replace(i, item);
            break;
        }
    }
}

void MessageListModel::requestMedia(const QString &room, const QString &event, bool manual)
{
    if (room.isEmpty() || room != m_roomId || event.isEmpty()) return;
    if (!manual) {
        if (!m_media->automatic() || m_autoQueue.contains(event)) return;
        if (m_autoQueue.size() >= 24) m_autoQueue.removeFirst();
        m_autoQueue.append(event);
        if (m_autoQueue.size() == 1 && m_activeAuto.isEmpty())
            QTimer::singleShot(0, this, SLOT(pumpMedia()));
        return;
    }
    m_autoQueue.removeAll(event);
    // Delegate creation can run inside model insertion. Never replace a row from that stack.
    QMetaObject::invokeMethod(this, "loadMediaRow", Qt::QueuedConnection,
        Q_ARG(QString, room), Q_ARG(QString, event), Q_ARG(bool, manual));
}

void MessageListModel::pumpMedia()
{
    if (!m_foreground || !m_media->autoMedia()) { m_autoQueue.clear(); return; }
    while (m_activeAuto.isEmpty() && !m_autoQueue.isEmpty()) {
        const QString event = m_autoQueue.takeFirst();
        loadMediaRow(m_roomId, event, false);
    }
}

void MessageListModel::loadMediaRow(const QString &room, const QString &event, bool manual)
{
    if (room != m_roomId || !m_api->isLoggedIn()) return;
    for (int i = 0; i < m_model->size(); ++i) {
        QVariantMap item = m_model->value(i).toMap();
        if (item.value("eventId").toString() != event) continue;
        const QString uri = item.value("mediaMxc").toString();
        if (uri.isEmpty() || !item.value("mediaLocalUrl").toString().isEmpty()) return;
        if (!manual && (!item.value("mediaDeferred").toBool() || item.value("mediaDownloadFailed").toBool())) return;
        if (!manual) m_activeAuto = uri;
        item["mediaDeferred"] = false;
        item["mediaDownloadFailed"] = false;
        m_model->replace(i, item);
        const QString path = m_media->resolve(uri, item.value("mediaKey").toString(),
            item.value("mediaIv").toString(), item.value("mediaHash").toString(),
            item.value("msgtype").toString() == "m.video");
        if (!path.isEmpty()) onMediaReady(uri, path);
        return;
    }
}

void MessageListModel::onMediaReady(const QString &mxcUri, const QString &localFileUrl)
{
    if (m_activeAuto == mxcUri) {
        m_activeAuto.clear();
        if (!m_autoQueue.isEmpty()) QTimer::singleShot(0, this, SLOT(pumpMedia()));
    }
    for (int i = 0; i < m_model->size(); ++i) {
        QVariantMap item = m_model->value(i).toMap();
        if (item.value("mediaMxc").toString() == mxcUri) {
            item["mediaDownloadFailed"] = false;
            item["mediaDeferred"] = false;
            item["mediaLocalUrl"] = localFileUrl;
            m_model->replace(i, item);
        }
    }
}

void MessageListModel::onMediaFailed(const QString &mxcUri)
{
    if (m_activeAuto == mxcUri) {
        m_activeAuto.clear();
        if (!m_autoQueue.isEmpty()) QTimer::singleShot(0, this, SLOT(pumpMedia()));
    }
    for (int i = 0; i < m_model->size(); ++i) {
        QVariantMap item = m_model->value(i).toMap();
        if (item.value("mediaMxc").toString() == mxcUri) {
            item["mediaDownloadFailed"] = true;
            m_model->replace(i, item);
        }
    }
}

void MessageListModel::onThumbnailReady(const QString &mxcUri, const QString &localFileUrl)
{
    for (int i = 0; i < m_model->size(); ++i) {
        QVariantMap item = m_model->value(i).toMap();
        if (item.value("senderAvatarMxc").toString() == mxcUri) {
            item["senderAvatarLocalUrl"] = localFileUrl;
            m_model->replace(i, item);
        }
    }
}

void MessageListModel::onInstagramVideoReady(const QString &instagramUrl, const QString &localFileUrl)
{
    // Never put a movie into mediaLocalUrl: this row is still an image.
    m_instagramVideoResult["instagramUrl"]=instagramUrl;
    m_instagramVideoResult["ok"]=true;
    m_instagramVideoResult["localFileUrl"]=localFileUrl;
    m_instagramVideoResult["serial"]=m_instagramVideoResult.value("serial").toInt()+1;
    emit instagramVideoResultChanged();
}

void MessageListModel::onInstagramVideoFailed(const QString &instagramUrl)
{
    m_instagramVideoResult["instagramUrl"]=instagramUrl;
    m_instagramVideoResult["reason"]=m_media->reelFailure();
    m_instagramVideoResult["ok"]=false;
    m_instagramVideoResult["localFileUrl"]=QString();
    m_instagramVideoResult["serial"]=m_instagramVideoResult.value("serial").toInt()+1;
    emit instagramVideoResultChanged();
}

void MessageListModel::onInstagramCarouselReady(const QString &instagramUrl, const QVariantList &items)
{
    QString eventId;
    for (int i = 0; i < m_model->size(); ++i) {
        const QVariantMap item = m_model->value(i).toMap();
        if (item.value("instagramUrl").toString() == instagramUrl) {
            eventId = item.value("eventId").toString();
            break;
        }
    }
    m_instagramCarouselResult["ok"] = true;
    m_instagramCarouselResult["eventId"] = eventId;
    m_instagramCarouselResult["instagramUrl"] = instagramUrl;
    m_instagramCarouselResult["items"] = items;
    emit instagramCarouselResultChanged();
}

void MessageListModel::onInstagramCarouselFailed(const QString &instagramUrl)
{
    QString eventId;
    for (int i = 0; i < m_model->size(); ++i) {
        const QVariantMap item = m_model->value(i).toMap();
        if (item.value("instagramUrl").toString() == instagramUrl) {
            eventId = item.value("eventId").toString();
            break;
        }
    }
    m_instagramCarouselResult["ok"] = false;
    m_instagramCarouselResult["eventId"] = eventId;
    m_instagramCarouselResult["instagramUrl"] = instagramUrl;
    m_instagramCarouselResult["items"] = QVariantList();
    emit instagramCarouselResultChanged();
}

QVariantMap MessageListModel::instagramCarouselResult() const { return m_instagramCarouselResult; }

QVariantMap MessageListModel::replyTarget() const { return m_replyTarget; }

bool MessageListModel::hasReplyTarget() const { return !m_replyTarget.value("eventId").toString().isEmpty(); }

void MessageListModel::setReplyTarget(const QString &eventId, const QString &senderId, const QString &senderShort, const QString &bodyPreview)
{
    clearEditTarget();
    m_replyTarget["eventId"] = eventId;
    m_replyTarget["senderId"] = senderId;
    m_replyTarget["senderShort"] = senderShort;
    m_replyTarget["bodyPreview"] = bodyPreview;
    emit replyTargetChanged();
}

void MessageListModel::clearReplyTarget()
{
    if (m_replyTarget.isEmpty()) return;
    m_replyTarget.clear();
    emit replyTargetChanged();
}

QVariantMap MessageListModel::editTarget() const { return m_editTarget; }

bool MessageListModel::hasEditTarget() const { return !m_editTarget.value("eventId").toString().isEmpty(); }

void MessageListModel::setEditTarget(const QString &eventId, const QString &body)
{
    // Mutually exclusive with replying -- editing replaces the composer's
    // whole content, so any staged reply no longer makes sense once the
    // user picks "Edit" instead.
    clearReplyTarget();
    m_editTarget["eventId"] = eventId;
    m_editTarget["body"] = body;
    emit editTargetChanged();
}

void MessageListModel::clearEditTarget()
{
    if (m_editTarget.isEmpty()) return;
    m_editTarget.clear();
    emit editTargetChanged();
}

void MessageListModel::clearReactionPulse()
{
    m_pulseTimer->stop();
    if(m_reactingEvent.isEmpty())return;
    m_reactingEvent.clear();
    emit reactionPulseChanged();
}

void MessageListModel::setDefaultReaction(const QString &key)
{
    if(key.isEmpty() || key.size()>32 || key==m_defaultReaction) return;
    m_defaultReaction=key;
    QSettings(Tapes::file(),QSettings::IniFormat).setValue("chat/defaultReaction",key);
    emit defaultReactionChanged();
}

// Index paths shift when sync inserts a new row. Resolve the event again on
// dispatch. Never keep a delegate, actions pointer or media payload in a timer.
int MessageListModel::mediaTapRow(const QString &room) const
{
    if(room!=m_roomId || m_tapEvent.isEmpty()) return -1;
    for(int i=0;i<m_model->size();++i)
        if(m_model->value(i).toMap().value("eventId").toString()==m_tapEvent) return i;
    return -1;
}

void MessageListModel::cancelBubbleTap()
{
    m_tapTimer->stop();
    m_tapEvent.clear();
    m_tapMedia=false;
}

void MessageListModel::bubbleTap(const QString &room,const QString &event,bool media)
{
    if(room.isEmpty() || room!=m_roomId || event.isEmpty()) return;
    if(m_tapTimer->isActive() && m_tapEvent==event){
        cancelBubbleTap();
        reactTo(room,event,m_defaultReaction);
        return;
    }
    m_tapEvent=event;
    m_tapMedia=media;
    m_tapTimer->start(310);
}

void MessageListModel::finishBubbleTap()
{
    if(m_tapMedia && !m_tapEvent.isEmpty()){
        ++m_mediaTapSerial;
        emit mediaTapChanged();
    }
    cancelBubbleTap();
}

void MessageListModel::reactTo(const QString &room,const QString &event,const QString &key)
{
    if(room.isEmpty() || room!=m_roomId || event.isEmpty() || key.isEmpty() || key.size()>32) return;
    // This per-room index already follows row updates and is reset on room changes.
    const MessageRowActions *row=m_rowActions.value(event,0);
    if(row && !row->redacted) sendReaction(event,key);
}

void MessageListModel::sendReaction(const QString &targetEventId, const QString &key)
{
    if (m_roomId.isEmpty() || targetEventId.isEmpty() || key.isEmpty() || !canSend()) return;

    rememberEmoji(key);
    if(key==m_defaultReaction){
        m_reactingEvent=targetEventId;
        m_pulseTimer->start(480);
        emit reactionPulseChanged();
    }
    QVariantMap relatesTo;
    relatesTo["rel_type"] = "m.annotation";
    relatesTo["event_id"] = targetEventId;
    relatesTo["key"] = key;
    QVariantMap content;
    content["m.relates_to"] = relatesTo;

    QString txnId = m_api->nextTxnId();

    if (m_olmCrypto && m_olmCrypto->isRoomEncrypted(m_roomId)) {
        m_reactionSends[txnId] = m_roomId;
        m_olmCrypto->encryptAndSend(m_roomId, content, txnId, "m.reaction");
        return;
    }

    QString path = QString("/rooms/%1/send/m.reaction/%2")
            .arg(QString(QUrl::toPercentEncoding(m_roomId)))
            .arg(QString(QUrl::toPercentEncoding(txnId)));
    QNetworkReply *reply = m_api->apiPut(path, content);
    connect(reply, SIGNAL(finished()), this, SLOT(onGenericActionReplyFinished()));
}

void MessageListModel::redactMessage(const QString &eventId)
{
    if (m_roomId.isEmpty() || eventId.isEmpty() || !m_rowActions.contains(eventId)) return;

    // m.room.redaction is never encrypted, even in an E2EE room -- the
    // homeserver has to be able to act on it regardless of room encryption.
    QString txnId = m_api->nextTxnId();
    const QString path = redactionPath(m_roomId, eventId, txnId);
    QNetworkReply *reply = m_api->apiPut(path, QVariantMap());
    connect(reply, SIGNAL(finished()), this, SLOT(onGenericActionReplyFinished()));
}

void MessageListModel::onGenericActionReplyFinished()
{
    QNetworkReply *reply = qobject_cast<QNetworkReply*>(sender());
    if (!reply) return;

    bool ok = false;
    QVariant parsed = MatrixApi::parseJson(reply, &ok);
    reply->deleteLater();

    if (!ok || !parsed.toMap().contains("event_id")) {
        QVariantMap errMap = parsed.toMap();
        QString detail = errMap.value("error").toString();
        QString message = detail.isEmpty() ? "Operation failed." : detail;
        m_lastSendError = message;
        emit sendFailed(message);
    }
}

void MessageListModel::sendText(const QString &body)
{
    if (m_sending || m_roomId.isEmpty() || body.trimmed().isEmpty()) return;
    m_drafts[m_roomId] = body;
    if (!canSend()) return;

    setSending(true);
    sendTypingState(false);

    QVariantMap content;
    content["msgtype"] = "m.text";

    QString editEventId = m_editTarget.value("eventId").toString();
    QString replyEventId = m_replyTarget.value("eventId").toString();

    if (!editEventId.isEmpty()) {
        // m.replace: the same content shape as a normal message, PLUS
        // m.new_content carrying the real new text and m.relates_to pointing
        // at the original event. body/formatted_body at the top level are a
        // fallback preview for clients that don't understand edits (per
        // spec convention, prefixed with "* ").
        QVariantMap newContent;
        newContent["msgtype"] = "m.text";
        newContent["body"] = body;
        content["m.new_content"] = newContent;

        QVariantMap relatesTo;
        relatesTo["rel_type"] = "m.replace";
        relatesTo["event_id"] = editEventId;
        content["m.relates_to"] = relatesTo;

        content["body"] = "* " + body;

    } else if (!replyEventId.isEmpty()) {
        // Matches a real reply event this exact Beeper/Element combination
        // produced (captured directly from the wire and compared against):
        // plain body (the reply text alone, no "> quoted" prefix and no
        // format/formatted_body at all), m.relates_to.m.in_reply_to, and
        // m.mentions.user_ids naming the parent's sender -- the current
        // "intentional mentions" convention, not just the older rich-reply
        // fallback. The original hand-built <mx-reply> HTML fallback this
        // replaced was closer to an older Element convention that isn't
        // what's actually produced here, and evidently wasn't being treated
        // as a real reply as a result.
        QString senderId = m_replyTarget.value("senderId").toString();

        QVariantMap inReplyTo;
        inReplyTo["event_id"] = replyEventId;
        QVariantMap relatesTo;
        relatesTo["m.in_reply_to"] = inReplyTo;
        content["m.relates_to"] = relatesTo;

        if (!senderId.isEmpty()) {
            QVariantMap mentions;
            mentions["user_ids"] = QVariantList() << senderId;
            content["m.mentions"] = mentions;
        }

        content["body"] = body;

    } else {
        content["body"] = body;
    }

    QString txnId = m_api->nextTxnId();
    m_textSends[txnId] = m_roomId;

    if (m_olmCrypto && m_olmCrypto->isRoomEncrypted(m_roomId)) {
        // Asynchronous: onEncryptedSendSucceeded()/onEncryptedSendFailed()
        // clear m_sending once the whole encrypt-and-send chain finishes.
        m_olmCrypto->encryptAndSend(m_roomId, content, txnId);
        return;
    }

    QString path = QString("/rooms/%1/send/m.room.message/%2")
            .arg(QString(QUrl::toPercentEncoding(m_roomId)))
            .arg(QString(QUrl::toPercentEncoding(txnId)));

    QNetworkReply *reply = m_api->apiPut(path, content);
    reply->setProperty("sendTxn", txnId);
    connect(reply, SIGNAL(finished()), this, SLOT(onSendReplyFinished()));
}

bool MessageListModel::canSend()
{
    if (!m_lastSendError.isEmpty()) {
        m_lastSendError.clear();
        emit sendFailed(m_lastSendError);
    }
    if (m_api->isLoggedIn() && m_olmCrypto && m_olmCrypto->roomKnown(m_roomId)) return true;
    m_lastSendError = "Waiting for chat details. Try again after sync.";
    emit sendFailed(m_lastSendError);
    return false;
}

void MessageListModel::setDraft(const QString &room, const QString &text)
{
    if (room.isEmpty() || room != m_roomId || m_sending) return;
    if (text.isEmpty()) m_drafts.remove(room);
    else m_drafts[room] = text;
}

void MessageListModel::onEncryptedSendSucceeded(const QString &txnId)
{
    if (m_reactionSends.remove(txnId)) return;
    if (m_otherSends.remove(txnId)) emit attachmentBusyChanged();
    if (!m_textSends.contains(txnId)) return;
    const QString room = m_textSends.take(txnId);
    m_drafts.remove(room);
    if (room != m_roomId) return;
    clearReplyTarget();
    clearEditTarget();
    setSending(false);
    emit draftChanged();
}

void MessageListModel::onEncryptedSendFailed(const QString &txnId, const QString &error)
{
    const bool text = m_textSends.contains(txnId);
    const bool reaction=m_reactionSends.contains(txnId);
    const QString room = text ? m_textSends.take(txnId) : reaction ? m_reactionSends.take(txnId) : m_otherSends.take(txnId);
    if (!text && !reaction) emit attachmentBusyChanged();
    if (room.isEmpty() || room != m_roomId) return;
    if (text) setSending(false);
    m_lastSendError = error;
    emit sendFailed(error);
}

void MessageListModel::onSendReplyFinished()
{
    QNetworkReply *reply = qobject_cast<QNetworkReply*>(sender());
    if (!reply) return;
    const QString txn = reply->property("sendTxn").toString();
    bool ok = false;
    const QVariantMap result = MatrixApi::parseJson(reply, &ok).toMap();
    reply->deleteLater();
    if (ok && result.contains("event_id")) onEncryptedSendSucceeded(txn);
    else onEncryptedSendFailed(txn, result.value("error", "Could not send. Check your connection.").toString());
}

void MessageListModel::onAccountChanged()
{
    if (m_api->isLoggedIn()) return;
    m_store->reset();
    m_latestEvents.clear(); m_receipts.clear(); m_acknowledged.clear();
    m_drafts.clear();
    m_textSends.clear();
    m_otherSends.clear();
    m_reactionSends.clear();
    m_pendingUploads.clear();
    setRoomId(QString());
    setSending(false);
}

void MessageListModel::roomLeft(const QString &room)
{
    m_drafts.remove(room);
    m_latestEvents.remove(room); m_receipts.remove(room); m_acknowledged.remove(room);
    if (room == m_roomId) setRoomId(QString());
}

void MessageListModel::appHidden()
{
    m_foreground = false;
    m_autoQueue.clear();
    if (m_typingActiveSent) sendTypingState(false);
}

void MessageListModel::appVisible()
{
    m_foreground = true;
    if (m_model->size() && !m_roomId.isEmpty())
        markRead(m_latestEvents.value(m_roomId, m_model->value(0).toMap().value("eventId").toString()));
}

void MessageListModel::sendImage(const QString &source)
{
    const QString localFilePath = source.startsWith("file:") ? QUrl(source).toLocalFile() : source;
    if (m_roomId.isEmpty() || localFilePath.isEmpty()) return;
    if (!canSend() || m_pendingUploads.contains(localFilePath)) return;
    PendingUpload pending;
    pending.encrypted = m_olmCrypto->isRoomEncrypted(m_roomId);
    pending.roomId = m_roomId;
    pending.msgtype = "m.image";
    pending.durationMs = 0;
    m_pendingUploads[localFilePath] = pending;
    emit attachmentBusyChanged();
    m_media->upload(localFilePath, pending.encrypted);
}

void MessageListModel::sendVideo(const QString &source)
{
    const QString localFilePath = source.startsWith("file:") ? QUrl(source).toLocalFile() : source;
    if (m_roomId.isEmpty() || localFilePath.isEmpty()) return;
    if (!canSend() || m_pendingUploads.contains(localFilePath)) return;
    PendingUpload pending;
    pending.encrypted = m_olmCrypto->isRoomEncrypted(m_roomId);
    pending.roomId = m_roomId;
    pending.msgtype = "m.video";
    pending.durationMs = 0;
    m_pendingUploads[localFilePath] = pending;
    emit attachmentBusyChanged();
    m_media->upload(localFilePath, pending.encrypted);
}

void MessageListModel::sendFile(const QString &source)
{
    const QString localFilePath = source.startsWith("file:") ? QUrl(source).toLocalFile() : source;
    if (m_roomId.isEmpty() || localFilePath.isEmpty()) return;
    if (!canSend() || m_pendingUploads.contains(localFilePath)) return;
    PendingUpload pending;
    pending.encrypted = m_olmCrypto->isRoomEncrypted(m_roomId);
    pending.roomId = m_roomId;
    pending.msgtype = "m.file";
    pending.durationMs = 0;
    m_pendingUploads[localFilePath] = pending;
    emit attachmentBusyChanged();
    m_media->upload(localFilePath, pending.encrypted);
}

void MessageListModel::sendAudioFile(const QString &source)
{
    const QString localFilePath = source.startsWith("file:") ? QUrl(source).toLocalFile() : source;
    if (m_roomId.isEmpty() || localFilePath.isEmpty()) return;
    if (!canSend() || m_pendingUploads.contains(localFilePath)) return;
    PendingUpload pending;
    pending.encrypted = m_olmCrypto->isRoomEncrypted(m_roomId);
    pending.roomId = m_roomId;
    pending.msgtype = "m.audio";
    pending.durationMs = 0;
    m_pendingUploads[localFilePath] = pending;
    emit attachmentBusyChanged();
    m_media->upload(localFilePath, pending.encrypted);
}

void MessageListModel::sendAudio(const QString &source, int durationMs)
{
    const QString localFilePath = source.startsWith("file:") ? QUrl(source).toLocalFile() : source;
    if (m_roomId.isEmpty() || localFilePath.isEmpty()) return;
    if (!canSend() || m_pendingUploads.contains(localFilePath)) return;
    PendingUpload pending;
    pending.encrypted = m_olmCrypto->isRoomEncrypted(m_roomId);
    pending.roomId = m_roomId;
    pending.msgtype = "m.audio";
    pending.durationMs = qMax(1, durationMs);
    const QString voice = m_olmCrypto->voiceType(m_roomId);
    if (voice.isEmpty()) {
        m_lastSendError = "This chat does not advertise a compatible voice format.";
        emit sendFailed(m_lastSendError);
        return;
    }
    m_pendingUploads[localFilePath] = pending;
    emit attachmentBusyChanged();
    if (voice == "audio/ogg") m_media->uploadAudioAsOgg(localFilePath, pending.encrypted);
    else m_media->upload(localFilePath, pending.encrypted);
}

void MessageListModel::onUploadFinished(const QString &localFilePath, const QString &mxcUri, const QString &mimeType, bool ok, const QVariantMap &file)
{
    if (!m_pendingUploads.contains(localFilePath)) return;
    PendingUpload pending = m_pendingUploads.take(localFilePath);
    if (!m_api->isLoggedIn() || !m_olmCrypto || !m_olmCrypto->roomKnown(pending.roomId) || !ok || pending.encrypted != !file.isEmpty() ||
        pending.encrypted != m_olmCrypto->isRoomEncrypted(pending.roomId)) {
        emit attachmentBusyChanged();
        if (pending.roomId == m_roomId) {
            if (pending.msgtype == "m.audio") m_lastSendError = "Failed to send audio.";
            else if (pending.msgtype == "m.video") m_lastSendError = "Failed to send video.";
            else if (pending.msgtype == "m.file") m_lastSendError = "Failed to send file.";
            else m_lastSendError = "Failed to upload image.";
            emit sendFailed(m_lastSendError);
        }
        return;
    }

    QVariantMap info;
    info["mimetype"] = mimeType;
    info["size"] = (qlonglong)QFileInfo(localFilePath).size();
    if (pending.msgtype == "m.audio" && pending.durationMs > 0) {
        info["duration"] = pending.durationMs;
    }

    const bool isVoiceMessage = pending.msgtype == "m.audio" && pending.durationMs > 0;
    QString body = QFileInfo(localFilePath).fileName();
    if (isVoiceMessage) {
        if (!m_olmCrypto->supportsVoice(pending.roomId, mimeType)) {
            emit attachmentBusyChanged();
            if (pending.roomId == m_roomId) {
                m_lastSendError = "Voice conversion failed. Recording not sent.";
                emit sendFailed(m_lastSendError);
            }
            return;
        }
        body = mimeType == "audio/ogg" ? "Voice message.ogg" : "Voice message.m4a";
    }

    QVariantMap content;
    content["msgtype"] = pending.msgtype;
    content["body"] = body;
    if (pending.encrypted) {
        QVariantMap sealed = file;
        sealed["url"] = mxcUri;
        content["file"] = sealed;
    } else content["url"] = mxcUri;
    content["info"] = info;
    if (isVoiceMessage) RoomPolicy::markRecording(content, pending.durationMs);

    QString txnId = m_api->nextTxnId();

    if (pending.encrypted) {
        m_otherSends[txnId] = pending.roomId;
        m_olmCrypto->encryptAndSend(pending.roomId, content, txnId);
        return;
    }

    QString path = QString("/rooms/%1/send/m.room.message/%2")
            .arg(QString(QUrl::toPercentEncoding(pending.roomId)))
            .arg(QString(QUrl::toPercentEncoding(txnId)));

    QNetworkReply *reply = m_api->apiPut(path, content);
    m_otherSends[txnId] = pending.roomId;
    reply->setProperty("sendTxn", txnId);
    connect(reply, SIGNAL(finished()), this, SLOT(onSendReplyFinished()));
}

void MessageListModel::sendTypingState(bool typing)
{
    if (m_roomId.isEmpty()) return;
    if (typing && (!m_foreground || m_sending)) return;
    if (typing == m_typingActiveSent) {
        if (typing) m_typingStopTimer->start(kTypingStopDelayMs);
        return;
    }
    m_typingActiveSent = typing;

    QVariantMap content;
    content["typing"] = typing;
    if (typing) content["timeout"] = kTypingStopDelayMs + 2000;

    QString path = QString("/rooms/%1/typing/%2")
            .arg(QString(QUrl::toPercentEncoding(m_roomId)))
            .arg(QString(QUrl::toPercentEncoding(m_api->userId())));

    QNetworkReply *reply = m_api->apiPut(path, content);
    connect(reply, SIGNAL(finished()), reply, SLOT(deleteLater()));

    if (typing) m_typingStopTimer->start(kTypingStopDelayMs);
    else m_typingStopTimer->stop();
}

void MessageListModel::setTypingActive(bool active)
{
    sendTypingState(active);
}

void MessageListModel::onTypingStopTimeout()
{
    sendTypingState(false);
}

void MessageListModel::observeRoom(const QString &room, const QVariantMap &summary)
{
    const QString latest = summary.value("latestEvent").toString();
    if (latest.isEmpty()) return;
    m_latestEvents[room] = latest;
    if (room == m_roomId && m_model->size() > 0) markRead(latest);
}

void MessageListModel::markRead(const QString &eventId)
{
    if (!m_foreground || !m_api->isLoggedIn() || m_roomId.isEmpty() || eventId.isEmpty()) return;
    if (m_receipts.contains(m_roomId) || m_acknowledged.value(m_roomId) == eventId) return;
    const QString path = QString("/rooms/%1/receipt/m.read/%2")
            .arg(QString(QUrl::toPercentEncoding(m_roomId)))
            .arg(QString(QUrl::toPercentEncoding(eventId)));
    m_receipts[m_roomId] = eventId;
    QNetworkReply *reply = m_api->apiPost(path, QVariantMap());
    reply->setProperty("readRoom", m_roomId);
    reply->setProperty("readEvent", eventId);
    connect(reply, SIGNAL(finished()), this, SLOT(receiptFinished()));
}

void MessageListModel::receiptFinished()
{
    QNetworkReply *reply = qobject_cast<QNetworkReply*>(sender());
    if (!reply) return;
    reply->deleteLater();
    const QString room = reply->property("readRoom").toString();
    const QString event = reply->property("readEvent").toString();
    if (m_receipts.value(room) != event || !m_api->isLoggedIn()) return;
    m_receipts.remove(room);
    const int code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    if (reply->error() == QNetworkReply::NoError && code >= 200 && code < 300) {
        m_acknowledged[room] = event;
        emit receiptAccepted(room, event);
    }
    const QString latest = m_latestEvents.value(room);
    if (room == m_roomId && !latest.isEmpty() && latest != event) markRead(latest);
}

void MessageListModel::jumpCancel(){
    m_jumpTarget.clear();m_jumpBudget=0;
}

void MessageListModel::jumpToOriginal(const QString &room,const QString &event){
    if(room.isEmpty()||room!=m_roomId||event.isEmpty())return;
    m_jumpTarget=event;
    m_jumpBudget=5;
    QTimer::singleShot(0,this,SLOT(resolveJump()));
}

void MessageListModel::resolveJump(){
    if(m_jumpTarget.isEmpty()||m_roomId.isEmpty())return;
    int index=-1;
    for(int i=0;i<m_model->size();++i){
        if(m_model->value(i).toMap().value("eventId").toString()==m_jumpTarget){index=i;break;}
    }
    if(index<0){
        if(m_loadingHistory)return;
        if(!m_historyExhausted&&m_jumpBudget>0){
            --m_jumpBudget;
            loadOlderMessages();
            return;
        }
    }
    m_jumpResult["room"]=m_roomId;
    m_jumpResult["event"]=m_jumpTarget;
    m_jumpResult["index"]=index;
    m_jumpResult["seq"]=m_jumpResult.value("seq").toInt()+1;
    jumpCancel();
    emit jumpResultChanged();
}

void MessageListModel::loadOlderMessages()
{
    if (m_roomId.isEmpty() || m_loadingHistory || m_historyExhausted) return;

    QString from = m_model->size() ? m_store->prevBatchFor(m_roomId) : QString();
    // After an incremental sync a few new events can exist without a
    // history cursor. Fetch from the live end and deduplicate by event ID.
    bool bootstrap = from.isEmpty();
    setLoadingHistory(true);

    QString path = QString("/rooms/%1/messages").arg(QString(QUrl::toPercentEncoding(m_roomId)));
    QVariantMap query;
    query["dir"] = "b";
    query["limit"] = QString::number(kHistoryPageSize);
    if (!bootstrap) query["from"] = from;

    QNetworkReply *reply = m_api->apiGet(path, query);
    reply->setProperty("bbport_history_room", m_roomId);
    reply->setProperty("historyFrom", from);
    reply->setProperty("generation", m_historyGeneration);
    connect(reply, SIGNAL(finished()), this, SLOT(onHistoryReplyFinished()));
}

void MessageListModel::onHistoryReplyFinished()
{
    QNetworkReply *reply = qobject_cast<QNetworkReply*>(sender());
    if (!reply) return;
    QString roomId = reply->property("bbport_history_room").toString();
    if (roomId != m_roomId || reply->property("generation").toInt() != m_historyGeneration || !m_api->isLoggedIn()) { reply->deleteLater(); return; }
    setLoadingHistory(false);
    bool ok = false;
    QVariant parsed = MatrixApi::parseJson(reply, &ok);
    reply->deleteLater();
    if (!ok){
        m_jumpBudget=0;
        QTimer::singleShot(0,this,SLOT(resolveJump()));
        return;
    }

    QVariantMap map = parsed.toMap();
    QVariantList chunk = map.value("chunk").toList();
    QString end = map.value("end").toString();

    if (end.isEmpty() || end == reply->property("historyFrom").toString())
        setHistoryExhausted(true);
    m_store->setPrevBatch(roomId, end);

    // "chunk" for dir=b is newest-first (closest to "from" first); reverse
    // to oldest-first so prependHistory() inserts in correct reading order.
    QVariantList built;
    for (int i = chunk.size() - 1; i >= 0; --i) {
        QVariantMap outEvent;
        if (buildHistoryEvent(chunk.at(i).toMap(), &outEvent)) built << outEvent;
    }
    bool firstPage = m_model->size() == 0;
    if (!built.isEmpty()) m_store->prependHistory(roomId, built);
    if (firstPage && !chunk.isEmpty()) {
        const QString cursor = chunk.first().toMap().value("event_id").toString();
        markRead(m_latestEvents.value(roomId, cursor));
    }

    // Reactions are applied after prependHistory() so their target events
    // (if in this same page) are already in the store to attach to.
    for (int i = 0; i < chunk.size(); ++i) {
        QString targetEventId, key, sender, reactionEventId;
        if (extractHistoryReaction(chunk.at(i).toMap(), &targetEventId, &key, &sender, &reactionEventId)) {
            m_store->onReactionAdded(roomId, targetEventId, key, sender, reactionEventId);
        }
    }
    if(!m_jumpTarget.isEmpty())QTimer::singleShot(0,this,SLOT(resolveJump()));
}

bool MessageListModel::extractHistoryReaction(const QVariantMap &ev, QString *targetEventId, QString *key, QString *sender, QString *reactionEventId) const
{
    QString type = ev.value("type").toString();
    QVariantMap content = ev.value("content").toMap();

    if (type == "m.room.encrypted") {
        QString algorithm = content.value("algorithm").toString();
        QString sessionId = content.value("session_id").toString();
        QString ciphertext = content.value("ciphertext").toString();
        QString plaintextJson;
        if (!m_keyBackup || algorithm != "m.megolm.v1.aes-sha2"
                || !m_keyBackup->decrypt(m_roomId, sessionId, ciphertext, &plaintextJson)) {
            return false;
        }
        JsonDataAccess jda;
        QVariant inner = jda.loadFromBuffer(plaintextJson.toUtf8());
        if (jda.hasError() || inner.toMap().value("room_id").toString() != m_roomId) return false;
        type = inner.toMap().value("type").toString();
        content = inner.toMap().value("content").toMap();
    }

    if (!parseReaction(type, content, targetEventId, key)) return false;
    *sender = ev.value("sender").toString();
    *reactionEventId = ev.value("event_id").toString();
    return true;
}

bool MessageListModel::buildHistoryEvent(const QVariantMap &ev, QVariantMap *outEvent) const
{
    QString type = ev.value("type").toString();
    if (type == "com.beeper.message_send_status") {
        m_store->onBridgeStatus(m_roomId, ev.value("content").toMap(), ev.value("origin_server_ts").toLongLong());
        return false;
    }
    if (type != "m.room.message" && type != "m.room.encrypted" && type != "m.sticker") return false;

    QString eventId = ev.value("event_id").toString();
    QString sender = ev.value("sender").toString();
    qint64 ts = ev.value("origin_server_ts").toLongLong();
    bool isOutgoing = (sender == m_api->userId());
    QVariantMap content = ev.value("content").toMap();

    // Same "already redacted before we ever saw it" case SyncEngine handles
    // for live sync -- history-paginated messages carry the exact same
    // unsigned.redacted_because shape, content stripped to {} server-side.
    if (ev.value("unsigned").toMap().contains("redacted_because")) {
        (*outEvent)["eventId"] = eventId;
        (*outEvent)["sender"] = sender;
        (*outEvent)["msgtype"] = "m.text";
        (*outEvent)["body"] = QString::fromUtf8("Message deleted");
        (*outEvent)["ts"] = ts;
        (*outEvent)["isOutgoing"] = isOutgoing;
        (*outEvent)["isRedacted"] = true;
        return true;
    }

    if (type == "m.room.encrypted") {
        QString algorithm = content.value("algorithm").toString();
        QString sessionId = content.value("session_id").toString();
        QString ciphertext = content.value("ciphertext").toString();

        QString innerType;
        QString plaintextJson;
        if (m_keyBackup && algorithm == "m.megolm.v1.aes-sha2"
                && m_keyBackup->decrypt(m_roomId, sessionId, ciphertext, &plaintextJson)) {
            JsonDataAccess jda;
            QVariant inner = jda.loadFromBuffer(plaintextJson.toUtf8());
            if (jda.hasError() || inner.toMap().value("room_id").toString() != m_roomId) return false;
            innerType = inner.toMap().value("type").toString();
            if (innerType == "com.beeper.message_send_status") {
                m_store->onBridgeStatus(m_roomId, inner.toMap().value("content").toMap(), ts);
                return false;
            }
            if (!jda.hasError() && (innerType == "m.room.message" || innerType == "m.sticker")) {
                content = inner.toMap().value("content").toMap();
            } else {
                content = QVariantMap();
            }
        } else {
            content = QVariantMap();
        }
        if (innerType == "m.sticker") type = "m.sticker"; // reuse the plaintext m.sticker path below

        if (content.isEmpty()) {
            if (!innerType.isEmpty()) return false;
            (*outEvent)["needsRoomKey"] = true;
            emit missingHistoryKey(m_roomId, ev);
            (*outEvent)["eventId"] = eventId;
            (*outEvent)["sender"] = sender;
            (*outEvent)["msgtype"] = "m.text";
            (*outEvent)["body"] = QString::fromLatin1("Encrypted message - key unavailable");
            (*outEvent)["ts"] = ts;
            (*outEvent)["isOutgoing"] = isOutgoing;
            return true;
        }
    }

    if(ev.value("type").toString()=="m.room.encrypted") (*outEvent)["decrypted"]=true;
    QString msgtype = type == "m.sticker" ? QString("m.sticker") : content.value("msgtype").toString();
    QString body = content.value("body").toString();
    QString replyToEventId = stripReplyFallback(content, &body);
    (*outEvent)["eventId"] = eventId;
    (*outEvent)["sender"] = sender;
    (*outEvent)["msgtype"] = msgtype;
    (*outEvent)["body"] = body;
    (*outEvent)["ts"] = ts;
    (*outEvent)["isOutgoing"] = isOutgoing;
    if (!replyToEventId.isEmpty()) (*outEvent)["replyToEventId"] = replyToEventId;
    if (msgtype == "m.image" || msgtype == "m.file" || msgtype == "m.video" || msgtype == "m.audio" || msgtype == "m.sticker") {
        extractMediaFields(content, outEvent);
    }
    return true;
}
