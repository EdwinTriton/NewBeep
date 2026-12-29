#include "tapes.hpp"
#include <QUrl>
#include "sessioncache.hpp"
#include <QSettings>
#include <bb/system/SystemListDialog>
#include <bb/system/SystemToast>
#include <bps/led.h>
#include "notificationmanager.hpp"
#include "matrixapi.hpp"
#include "syncengine.hpp"

#include <bb/platform/Notification>
#include <bb/platform/NotificationType>
#include <bb/platform/NotificationDefaultApplicationSettings>
#include <bb/platform/NotificationPriorityPolicy>
#include <bb/platform/NotificationSettingsError>
#include <bb/system/InvokeRequest>

// Must match the <invoke-target id="..."> declared in bar-descriptor.xml.
// A first attempt used the app's own <id> (it.bbport.client) here on the
// assumption that a self-targeted invoke needs no separate registration --
// that was wrong: with no matching invoke-target, the Invocation Framework
// has nothing to resolve setTarget()'s id to, so tapping the notification
// silently did nothing instead of foregrounding the app on that room.
static const char *const kAppInvokeTarget = "it.bbport.client.notification";

NotificationManager::NotificationManager(MatrixApi *api, SyncEngine *syncEngine, QObject *parent) :
        QObject(parent),
        m_muteRevision(0),
        m_api(api),
        m_syncEngine(syncEngine)
{
    connect(m_api,SIGNAL(loggedInChanged()),this,SLOT(accountChanged()));
    if (m_syncEngine) {
        connect(m_syncEngine,SIGNAL(roomLeft(QString)),this,SLOT(clearAlert(QString)));
        connect(m_syncEngine, SIGNAL(roomSilenced(QString)), this, SLOT(clearAlert(QString)));
        connect(m_syncEngine, SIGNAL(roomUpdated(QString,QVariantMap)), this, SLOT(onRoomUpdated(QString,QVariantMap)));
    }

    bb::platform::NotificationDefaultApplicationSettings settings;
    settings.setPreview(bb::platform::NotificationPriorityPolicy::Allow);
    settings.apply();
}

namespace {
QString settingsFile()
{
    return QDir::homePath() + "/bbport_alerts.ini";
}

QString setting(MatrixApi *api, const QString &id)
{
    return SessionCache::digest((api->homeserver() + "|" + api->userId() + "|" + id).toUtf8());
}

bool flash(int choice, int count)
{
    static const led_color_t colors[] = {LED_COLOR_RED, LED_COLOR_GREEN, LED_COLOR_BLUE,
        LED_COLOR_CYAN, LED_COLOR_MAGENTA, LED_COLOR_YELLOW, LED_COLOR_WHITE};
    return choice > 0 && choice <= 7 && led_request_color("bbport", colors[choice-1], count) == BPS_SUCCESS;
}
}

bool NotificationManager::shy() const{
    return QSettings(settingsFile(),QSettings::IniFormat).value("superShy",false).toBool();
}
void NotificationManager::toggleShy(){
    QSettings prefs(settingsFile(),QSettings::IniFormat);
    prefs.setValue("superShy",!shy());prefs.sync();
    emit shyChanged();
}
void NotificationManager::chooseLed(const QString &room, const QVariantList &events)
{
    if (!m_syncEngine || room.isEmpty()) return;
    const QString account=setting(m_api,room);
    QHash<QString,QString> names=m_syncEngine->ledMembers(room);
    QStringList ids;
    // Keep active senders first, including bridges missing from lazy member state.
    QSet<QString> seen;
    for (int i=events.size()-1;i>=0;--i) {
        const QVariantMap event=events.at(i).toMap();
        const QString id=event.value("sender").toString();
        if (id.isEmpty() || id==m_api->userId() || seen.contains(id)) continue;
        seen.insert(id);
        ids.append(id);
        if (names.value(id).isEmpty()) names.insert(id,event.value("senderName").toString());
    }
    QStringList others=names.keys();
    others.sort();
    foreach (const QString &id, others)
        if (!id.isEmpty() && id!=m_api->userId() && !seen.contains(id)) ids.append(id);
    if (ids.isEmpty()) {
        bb::system::SystemToast *toast=new bb::system::SystemToast(this);
        toast->setBody("No sender available yet. Try again after chats sync.");
        connect(toast,SIGNAL(finished(bb::system::SystemUiResult::Type)),toast,SLOT(deleteLater()));
        toast->show();
        return;
    }
    int index=0;
    if (ids.size()>1) {
        bb::system::SystemListDialog pick("Next");
        pick.setTitle("Choose sender");
        QHash<QString,int> counts;
        foreach (const QString &id, ids) ++counts[names.value(id).simplified()];
        foreach (const QString &id, ids) {
            QString label=names.value(id).simplified();
            if (label.isEmpty()) label=id;
            else if (counts.value(label)>1) label+="  "+id;
            pick.appendItem(label,true,false);
        }
        if (pick.exec()!=bb::system::SystemUiResult::ConfirmButtonSelection || pick.selectedIndices().isEmpty()) return;
        index=pick.selectedIndices().first();
    }
    if (index<0 || index>=ids.size() || account!=setting(m_api,room)) return;
    const QString senderId=ids.at(index);
    const QString name=names.value(senderId).isEmpty()?senderId:names.value(senderId);
    QSettings prefs(settingsFile(), QSettings::IniFormat);
    const QString key = "led/" + setting(m_api, senderId);
    bb::system::SystemListDialog dialog("Save");
    dialog.setTitle("LED - " + name.simplified().left(36));
    QStringList choices;
    choices << "System default" << "Red" << "Green" << "Blue" << "Cyan" << "Magenta" << "Yellow" << "White";
    const int previous = prefs.value(key, 0).toInt();
    for (int i = 0; i < choices.size(); ++i) dialog.appendItem(choices.at(i), true, previous == i);
    if (dialog.exec() != bb::system::SystemUiResult::ConfirmButtonSelection || dialog.selectedIndices().isEmpty()) return;
    const int choice = dialog.selectedIndices().first();
    if (choice && !flash(choice, 3)) {
        bb::system::SystemToast *toast = new bb::system::SystemToast(this);
        toast->setBody("LED unavailable. Check NewBeep's LED permission.");
        connect(toast, SIGNAL(finished(bb::system::SystemUiResult::Type)), toast, SLOT(deleteLater()));
        toast->show();
        return;
    }
    prefs.setValue(key, choice);
}

void NotificationManager::setCurrentRoomId(const QString &roomId)
{
    m_currentRoomId = roomId;
    clearAlert(roomId);
}

bool NotificationManager::localMute(const QString &room) const
{
    QSettings prefs(settingsFile(), QSettings::IniFormat);
    return prefs.value("mute/" + setting(m_api, room), false).toBool();
}

void NotificationManager::toggleLocalMute(const QString &room)
{
    if (room.isEmpty()) return;
    QSettings prefs(settingsFile(), QSettings::IniFormat);
    const QString key = "mute/" + setting(m_api, room);
    const bool muted = !prefs.value(key, false).toBool();
    if (muted) prefs.setValue(key, true);
    else prefs.remove(key);
    prefs.sync();
    if (muted) clearAlert(room);
    ++m_muteRevision;
    emit muteChanged();
}

void NotificationManager::accountChanged()
{
    if(m_api->isLoggedIn())hub.open(setting(m_api,"account"));
    else if(!m_api->hasSavedSession())hub.reset();
    emit hubChanged();
}

void NotificationManager::clearAlert(const QString &roomId)
{
    if (roomId.isEmpty()) return;
    hub.remove(setting(m_api,roomId));
    QSettings prefs(settingsFile(), QSettings::IniFormat);
    const QString key = "hub/" + setting(m_api, roomId);
    const QString previous = prefs.value(key).toString();
    if (!previous.isEmpty()) bb::platform::Notification::deleteFromInbox(previous);
    prefs.remove(key);
    if (m_flashingRoom == roomId) {
        led_cancel("bbport");
        m_flashingRoom.clear();
    }
}

void NotificationManager::onRoomUpdated(const QString &roomId, const QVariantMap &summary)
{
    QString name = summary.value("name").toString();
    if (!name.isEmpty()) m_roomNames[roomId] = name;
}

void NotificationManager::onTimelineEvent(const QString &roomId, const QVariantMap &event)
{
    if (m_syncEngine && !m_syncEngine->isInitialSyncDone()) return;
    if (event.value("isOutgoing").toBool()) return;
    if (!m_currentRoomId.isEmpty() && roomId == m_currentRoomId) return; // already viewing this room

    if ((m_syncEngine && m_syncEngine->roomMuted(roomId)) || localMute(roomId)) return;

    QString msgtype = event.value("msgtype").toString();
    QString body = event.value("body").toString();
    QString preview;
    if (msgtype == "m.image") preview = QString::fromLatin1("Photo");
    else if (msgtype == "m.video") preview = QString::fromLatin1("Video");
    else if (msgtype == "m.audio") preview = QString::fromLatin1("Voice message");
    else if (msgtype == "m.file") preview = QString::fromLatin1("File");
    else if (msgtype == "m.sticker") preview = QString::fromUtf8("Sticker");
    else preview = body;
    if (preview.isEmpty()) return;

    const QString sender = event.value("sender").toString();
    QString title = event.value("senderName").toString().simplified();
    QString room = m_roomNames.value(roomId).simplified();
    if (room == roomId || room.startsWith("!") || room.startsWith("@")) room.clear();
    const QString local = sender.section(':', 0, 0).mid(1);
    if (title.isEmpty() || title == local || title == sender || title.startsWith("@")) title = room;
    if (title.isEmpty()) title = "NewBeep";
    title = title.left(56);
    preview = preview.simplified().left(110);
    if (preview.startsWith("Encrypted message -")) preview = "New encrypted message";
    QSettings prefs(settingsFile(), QSettings::IniFormat);
    const QString key = "hub/" + setting(m_api, roomId);
    const QString previous = prefs.value(key).toString();

    // Tapping the notification re-invokes this same app (see
    // ApplicationUI's InvokeManager::invoked() handler) carrying roomId as
    // the payload, so it can jump straight to that conversation instead of
    // just opening to whatever screen was last showing.
    bb::system::InvokeRequest invokeRequest;
    invokeRequest.setTarget(kAppInvokeTarget);
    invokeRequest.setAction("bb.action.OPEN");
    invokeRequest.setMimeType("application/x-bbport-room");
    invokeRequest.setData(roomId.toUtf8());

    bb::platform::Notification *notification = new bb::platform::Notification(this);
    // UI and headless sync both post here. Redact before either Hub path.
    prefs.sync();
    if(prefs.value("superShy",false).toBool()){
        title="NewBeep";
        preview="New message";
    }
    notification->setTitle(title);
    if (prefs.value("chirp", true).toBool()) {
        // BB10's notification service requires a public or shared file URI.
        QSettings appearance(Tapes::file(), QSettings::IniFormat);
        const QString name = Tapes::sound(appearance.value("logoColor", 0).toInt(),
                                          Tapes::original(appearance));
        const QString path = "/accounts/1000/shared/misc/" + name;
        if (!QFile::exists(path))
            QFile::copy(QDir::currentPath() + "/app/native/assets/" + name, path);
        if (QFile::exists(path)) notification->setSoundUrl(QUrl::fromLocalFile(path));
    }
    if (!prefs.value("preview", true).toBool()) preview = "New message";
    bool posted=hub.publish(setting(m_api,roomId),roomId,title,preview);
    if(posted)notification->setType(bb::platform::NotificationType::HubOff);
    notification->setBody(preview);
    notification->setInvokeRequest(invokeRequest);
    if (notification->notify() == bb::platform::NotificationError::None) {
        if (!previous.isEmpty()) bb::platform::Notification::deleteFromInbox(previous);
        if(posted)prefs.remove(key);else prefs.setValue(key, notification->key());
        if (flash(prefs.value("led/" + setting(m_api, sender), 0).toInt(), 6))
            m_flashingRoom = roomId;
    }
    notification->deleteLater();
}

bool NotificationManager::preference(const QString &key) const
{
    return QSettings(settingsFile(), QSettings::IniFormat).value(key, key != "click").toBool();
}

void NotificationManager::setPreference(const QString &key, bool enabled)
{
    if (key == "chirp" || key == "preview" || key == "click")
        QSettings(settingsFile(), QSettings::IniFormat).setValue(key, enabled);
}
