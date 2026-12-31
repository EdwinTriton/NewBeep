#include "matrix/tapes.hpp"
#include <sys/keycodes.h>
#include <QUrl>
#include <QRegExp>
/*
 * Copyright (c) 2011-2015 BlackBerry Limited.
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 * http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

#include "applicationui.hpp"

#include "matrix/matrixapi.hpp"
#include "matrix/keybackupmanager.hpp"
#include "matrix/olmcryptomanager.hpp"
#include "matrix/syncengine.hpp"
#include "matrix/timelinestore.hpp"
#include "matrix/mediamanager.hpp"
#include "matrix/roomlistmodel.hpp"
#include "matrix/messagelistmodel.hpp"
#include "matrix/nativevideoplayer.hpp"
#include "matrix/notificationmanager.hpp"

#include <QtDeclarative/qdeclarative.h>
#include <QFile>
#include <QDir>
#include <QTextStream>

#include <unistd.h>

#include <bb/cascades/Application>
#include <bb/cascades/QmlDocument>
#include <bb/cascades/AbstractPane>
#include <bb/cascades/LocaleHandler>
#include <bb/cascades/SceneCover>
#include <bb/cascades/Container>
#include <bb/system/InvokeManager>
#include <bb/system/InvokeRequest>
#include <bb/system/InvokeTimerRequest>
#include <bb/system/InvokeRecurrenceRule>
#include <bb/system/InvokeReply>
#include <bb/system/InvokeTargetReply>

#include "matrix/bbportlog.hpp"

#include <bb/cascades/ThemeSupport>
#include <bb/cascades/Color>
#include <QDeclarativeEngine>
#include <QDeclarativeContext>
#include <QSettings>
#include <QDateTime>
#include <QUuid>
#include "tripshare.hpp"
#include <QDir>

using namespace bb::cascades;

static QString appearanceFile()
{
    return Tapes::file();
}

// Pick once before the first scene. The same palette survives the switch
// from Launch.qml to sign-in and timeline sync, including theme updates.
static QString pickLoadingLine()
{
    static const char *const lines[] = {
        "Waking up the bunnies...",
        "The bunny knows something.",
        "Hop, skip & sync!",
        "Bunny is typing...",
        "No rabbits were harmed.",
        "You got my Attention!",
        "What's your ETA?",
        "OMG, you're back!",
        "Hype Boy is online.",
        "Something Supernatural...",
        "How Sweet it is to see you.",
        "New Jeans. Old phone.",
        "You've got beeps!",
        "Downloading good feelings...",
        "Rewinding the cassette...",
        "Everything looks better in pixels.",
        "Who needs a smartphone anyway?",
        "Powered by nostalgia and 2 GB of RAM.",
        "Small screen, big feelings.",
        "Now with 37% more bunny!",
        "Probably working as intended.",
        "Now loading the loading screen!",
        "Absolutely zero microtransactions!",
        "98% cute. 2% C++.",
        "Stay in the loop. \xe2\x99\xa1",
        "Meet me where the pixels end."
    };
    const unsigned count = sizeof(lines) / sizeof(lines[0]);
    return QString::fromUtf8(lines[QUuid::createUuid().data1 % count]);
}

void ApplicationUI::applyPalette()
{
    // Keep the images and native control accent in sync with all QML delegates.
#include "theme_data.inc"
    const unsigned int rgb = m_palette.value("native").toString().mid(1).toUInt(0, 16);
    Application::instance()->themeSupport()->setPrimaryColor(Color::fromARGB(0xff000000u | rgb));
}

void ApplicationUI::nextLogoColor()
{
    // Stable saved IDs: Attention, Bubble Gum, Super Shy, Supernatural, Hype Boy.
    static const int nextTape[] = {3, 2, 0, 4, 1};
    changeTape(nextTape[m_logoColor]);
}

void ApplicationUI::previousTape()
{
    static const int previous[] = {2, 4, 1, 0, 3};
    changeTape(previous[m_logoColor]);
}

bool ApplicationUI::shiftKey(int key) const
{
    return key == KEYCODE_LEFT_SHIFT || key == KEYCODE_RIGHT_SHIFT;
}

bool ApplicationUI::motion() const
{
    return !m_saver && QSettings(appearanceFile(), QSettings::IniFormat).value("motion", true).toBool();
}

void ApplicationUI::setMotion(bool enabled)
{
    if (m_saver || enabled == motion()) return;
    QSettings(appearanceFile(), QSettings::IniFormat).setValue("motion", enabled);
    emit motionChanged();
}

bool ApplicationUI::originalTone() const
{
    return Tapes::original(QSettings(appearanceFile(), QSettings::IniFormat));
}

void ApplicationUI::setOriginalTone(bool enabled)
{
    if (enabled == originalTone()) return;
    QSettings(appearanceFile(), QSettings::IniFormat).setValue("originalTone", enabled);
    emit toneChanged();
}

QString ApplicationUI::previewTone(bool original) const
{
    return QUrl::fromLocalFile(QDir::currentPath() + "/app/native/assets/" +
            Tapes::sound(m_logoColor, original)).toString();
}

void ApplicationUI::setSaver(bool enabled)
{
    if (m_saver == enabled) return;
    m_saver = enabled;
    QSettings(appearanceFile(), QSettings::IniFormat).setValue("saver", enabled);
    m_mediaManager->setSaver(enabled);
    if(!enabled)startService();
    registerSyncTimer();
    emit saverChanged();
    emit motionChanged();
}

void ApplicationUI::changeTape(int tape)
{
    m_logoColor = tape;
    QSettings(appearanceFile(), QSettings::IniFormat).setValue("logoColor", m_logoColor);
    applyPalette();
    emit logoColorChanged();
}

#include "matrix/cachepolicy.hpp"
#include <QThread>
#include <QTimer>
class LaunchSweep : public QThread {
public:
    QString directory;
    int limit;
    qint64 bytes;
    LaunchSweep(QObject *parent):QThread(parent),limit(128),bytes(-1){}
    ~LaunchSweep(){wait();}
    void run(){
        QDir().mkpath(directory);
        bytes=CachePolicy::sweep(directory,limit,true);
    }
};
ApplicationUI::ApplicationUI() :
        QObject()
{
    m_eta=0;
    m_waitingForService=scheduled=started=false;pendingScene=0;m_roomListModel=0;
    m_timerBusy = m_timerFailed = m_requestedSaver = false;
    QSettings prefs(appearanceFile(),QSettings::IniFormat);
    m_saver = prefs.value("saver", false).toBool();
    m_logoColor = prefs.value("logoColor", 0).toInt();
    if (m_logoColor < 0 || m_logoColor >= 5) m_logoColor = 0;
    m_palette["loadingLine"] = pickLoadingLine();
    applyPalette();
    QmlDocument *launch=QmlDocument::create("asset:///Launch.qml").parent(this);
    launch->setContextProperty("beepStyle",this);
    AbstractPane *first=launch->createRootObject<AbstractPane>();
    if(first)Application::instance()->setScene(first);

    // Tapping a notification (see NotificationManager) re-invokes this app
    // with the roomId as payload; invoked() fires the same way whether the
    // app was already running or this is the launch that started it, so one
    // connection covers both cases.
    m_invokeManager = new bb::system::InvokeManager(this);
    connect(m_invokeManager, SIGNAL(invoked(bb::system::InvokeRequest)), this, SLOT(onInvoked(bb::system::InvokeRequest)));

    // A fallback for a device that never delivers its initial layout signal.
    QTimer::singleShot(200,this,SLOT(beginLaunch()));
}
void ApplicationUI::firstLayout(){
    if(scheduled||started)return;
    scheduled=true;
    QTimer::singleShot(0,this,SLOT(beginLaunch()));
}
void ApplicationUI::beginLaunch(){
    if(started)return;
    started=true;
    // Foreground liveness marker: ApplicationHeadless checks this (see its
    // own comment) before doing its own sync pass, so the two never end up
    // running /sync concurrently for the same account -- confirmed on a
    // real device this was actually happening (a headless wakeup landing
    // while this app was already open, both mid-sync at once), which risked
    // not just wasted battery/radio but the same incoming message getting
    // a duplicate Hub notification from both sides independently. Written
    // as a plain PID, not a heartbeat/lock file: a stale one left behind by
    // a crash is harmless, since kill(pid, 0) (see the headless side)
    // correctly reports a dead PID as not running with no staleness window
    // to reason about. Never explicitly removed on exit for the same
    // reason -- there'd be nothing to gain from it.
    QFile pidFile(QDir::homePath() + "/foreground.pid");
    if (pidFile.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text)) {
        pidFile.write(QByteArray::number(getpid()));
    }

    pidFile.close();

    QSettings prefs(appearanceFile(),QSettings::IniFormat);
    // Keep the cache exclusively owned until pruning ends. The rest of the
    // startup work can proceed concurrently without reading downloaded media.
    LaunchSweep *worker=new LaunchSweep(this);
    worker->directory=QDir::homePath()+"/matrix_media";
    worker->limit=prefs.value("cacheMB",128).toInt();
    if(worker->limit!=64&&worker->limit!=128&&worker->limit!=256)worker->limit=128;
    if(prefs.value("clearDownloads",false).toBool())worker->limit=0;
    connect(worker,SIGNAL(finished()),this,SLOT(finishLaunch()),Qt::QueuedConnection);
    m_mainDocument=0;m_launchBytes=-1;
    worker->start();
    QTimer::singleShot(0,this,SLOT(prepareLaunch()));
}
void ApplicationUI::openInstagramProfile(const QString &handle)
{
    if (!m_invokeManager || !QRegExp("[A-Za-z0-9_][A-Za-z0-9_.]{0,29}").exactMatch(handle)
            || handle.endsWith('.') || handle.contains("..")) return;
    bb::system::InvokeRequest req;
    req.setAction("bb.action.OPEN");
    req.setTarget("sys.browser");
    req.setUri(QUrl("https://www.instagram.com/" + handle + "/"));
    bb::system::InvokeTargetReply *reply = m_invokeManager->invoke(req);
    if (reply) connect(reply, SIGNAL(finished()), reply, SLOT(deleteLater()));
}

void ApplicationUI::prepareLaunch()
{
    if(!lease.take(true)){
        if(!m_waitingForService){
            m_waitingForService=true;
            bb::system::InvokeRequest req;
            req.setTarget("it.bbport.client.headless");req.setAction("it.bbport.client.START");
            bb::system::InvokeTargetReply *reply=m_invokeManager->invoke(req);
            if(reply)connect(reply,SIGNAL(finished()),reply,SLOT(deleteLater()));
        }
        QTimer::singleShot(100,this,SLOT(prepareLaunch()));return;
    }
    // Let Cascades process the launch scene first. Parsing the main document
    // can overlap cache cleanup. No delegates are instantiated until both finish.
    // --- Matrix backend wiring ---
    m_matrixApi = new MatrixApi(this);
    m_keyBackupManager = new KeyBackupManager(m_matrixApi, this);
    m_olmCryptoManager = new OlmCryptoManager(m_matrixApi, m_keyBackupManager, this);
    m_matrixApi->setPreferredDeviceId(m_olmCryptoManager->deviceId());
    m_syncEngine = new SyncEngine(m_matrixApi, m_keyBackupManager, m_olmCryptoManager, this);
    m_timelineStore = new TimelineStore(this);
    // prepare the localization
    m_pTranslator = new QTranslator(this);
    m_pLocaleHandler = new LocaleHandler(this);

    bool res = QObject::connect(m_pLocaleHandler, SIGNAL(systemLanguageChanged()), this, SLOT(onSystemLanguageChanged()));
    // This is only available in Debug builds
    Q_ASSERT(res);
    // Since the variable is not used in the app, this is added to avoid a
    // compiler warning
    Q_UNUSED(res);

    // initial load
    onSystemLanguageChanged();

    // bb::multimedia::MediaPlayer + ForeignWindowControl (the documented
    // Cascades way to play video) binds correctly on-device (windowAttached,
    // videoDimensions all fire) but renders solid black regardless of
    // codec/resolution/config -- confirmed via a real device A/B test that a
    // bare mm-renderer + Screen sample shows video fine on the same phone,
    // isolating the bug to Cascades' own MediaPlayer wrapper specifically.
    // NativeVideoPlayer talks to mm-renderer directly instead.
    qmlRegisterType<NativeVideoPlayer>("it.bbport", 1, 0, "NativeVideoPlayer");

    // Create scene document from main.qml asset, the parent is set
    // to ensure the document gets destroyed properly at shut down.
    // ListView delegates have separate contexts. Register once above both documents.
    QmlDocument::defaultDeclarativeEngine()->rootContext()->setContextProperty("beepStyle", this);
    m_mainDocument = QmlDocument::create("asset:///main.qml").parent(this);

    showChats();
}
void ApplicationUI::finishLaunch()
{
    LaunchSweep *worker=static_cast<LaunchSweep*>(sender());
    if(!worker||m_roomListModel)return;
    worker->wait();
    m_launchBytes=worker->bytes;
    worker->deleteLater();
    showChats();
}
void ApplicationUI::showChats()
{
    if(!m_mainDocument||m_launchBytes<0||m_roomListModel)return;
    m_mediaManager = new MediaManager(m_matrixApi,m_launchBytes,this);
    connect(Application::instance(), SIGNAL(thumbnail()), m_mediaManager, SLOT(appHidden()));
    connect(Application::instance(), SIGNAL(invisible()), m_mediaManager, SLOT(appHidden()));
    connect(Application::instance(), SIGNAL(fullscreen()), m_mediaManager, SLOT(appVisible()));
    m_roomListModel = new RoomListModel(m_matrixApi, m_mediaManager, this);
    m_messageListModel = new MessageListModel(m_matrixApi, m_timelineStore, m_mediaManager, m_keyBackupManager, m_olmCryptoManager, this);
    m_notificationManager = new NotificationManager(m_matrixApi, m_syncEngine, this);

    connect(m_syncEngine, SIGNAL(roomLeft(QString)), m_roomListModel, SLOT(removeRoom(QString)));
    connect(m_syncEngine, SIGNAL(roomLeft(QString)), m_messageListModel, SLOT(roomLeft(QString)));
    connect(Application::instance(), SIGNAL(thumbnail()), m_messageListModel, SLOT(appHidden()));
    connect(Application::instance(), SIGNAL(invisible()), m_messageListModel, SLOT(appHidden()));
    connect(Application::instance(), SIGNAL(fullscreen()), m_messageListModel, SLOT(appVisible()));
    connect(Application::instance(), SIGNAL(thumbnail()), m_notificationManager, SLOT(suspendRoom()));
    connect(Application::instance(), SIGNAL(invisible()), m_notificationManager, SLOT(suspendRoom()));
    connect(Application::instance(), SIGNAL(fullscreen()), this, SLOT(onCurrentRoomIdChanged()));
    connect(m_messageListModel, SIGNAL(ledRequested(QString,QVariantList)), m_notificationManager, SLOT(chooseLed(QString,QVariantList)));
    connect(Application::instance(), SIGNAL(thumbnail()), m_syncEngine, SLOT(pauseKeyRecovery()));
    connect(Application::instance(), SIGNAL(invisible()), m_syncEngine, SLOT(pauseKeyRecovery()));
    connect(m_messageListModel, SIGNAL(missingHistoryKey(QString,QVariantMap)), m_syncEngine, SLOT(queueEncrypted(QString,QVariantMap)));
    connect(m_matrixApi, SIGNAL(loginSucceeded()), m_syncEngine, SLOT(start()));
    connect(m_matrixApi, SIGNAL(loginSucceeded()), m_olmCryptoManager, SLOT(start()));

    connect(m_syncEngine, SIGNAL(roomUpdated(QString,QVariantMap)), m_roomListModel, SLOT(upsertRoom(QString,QVariantMap)));
    connect(m_syncEngine, SIGNAL(roomUpdated(QString,QVariantMap)), m_messageListModel, SLOT(observeRoom(QString,QVariantMap)));
    connect(m_messageListModel, SIGNAL(receiptAccepted(QString,QString)), m_syncEngine, SLOT(acknowledgeRead(QString,QString)));
    connect(m_syncEngine, SIGNAL(typingUpdated(QString,QStringList)), m_roomListModel, SLOT(setTyping(QString,QStringList)));
    connect(m_syncEngine, SIGNAL(inviteReceived(QString,QString,QString)), m_roomListModel, SLOT(addInvite(QString,QString,QString)));

    connect(m_syncEngine, SIGNAL(timelineEvent(QString,QVariantMap)), m_timelineStore, SLOT(onTimelineEvent(QString,QVariantMap)));
    connect(m_syncEngine, SIGNAL(bridgeStatus(QString,QVariantMap,qint64)), m_timelineStore, SLOT(onBridgeStatus(QString,QVariantMap,qint64)));
    connect(m_syncEngine, SIGNAL(timelineEventUpdated(QString,QVariantMap)), m_timelineStore, SLOT(onTimelineEventUpdated(QString,QVariantMap)));
    connect(m_syncEngine, SIGNAL(typingUpdated(QString,QStringList)), m_timelineStore, SLOT(onTypingUpdated(QString,QStringList)));
    connect(m_syncEngine, SIGNAL(receiptUpdated(QString,QString,QStringList)), m_timelineStore, SLOT(onReceiptUpdated(QString,QString,QStringList)));
    connect(m_syncEngine, SIGNAL(reactionAdded(QString,QString,QString,QString,QString)), m_timelineStore, SLOT(onReactionAdded(QString,QString,QString,QString,QString)));
    connect(m_syncEngine, SIGNAL(roomHistoryAnchor(QString,QString)), m_timelineStore, SLOT(onRoomHistoryAnchor(QString,QString)));
    connect(m_syncEngine, SIGNAL(eventRedacted(QString,QString)), m_timelineStore, SLOT(onEventRedacted(QString,QString)));

    connect(m_syncEngine, SIGNAL(timelineEvent(QString,QVariantMap)), m_notificationManager, SLOT(onTimelineEvent(QString,QVariantMap)));
    // roomIdChanged() itself carries no argument, so this needs a small
    // bridge slot to re-read messageListModel's own roomId() and forward it
    // on -- NotificationManager doesn't hold a MessageListModel pointer at
    // all (see notificationmanager.hpp's own comment on why).
    connect(m_messageListModel, SIGNAL(roomIdChanged()), this, SLOT(onCurrentRoomIdChanged()));

    connect(m_syncEngine, SIGNAL(roomUpdated(QString,QVariantMap)), m_olmCryptoManager, SLOT(onRoomUpdated(QString,QVariantMap)));
    connect(m_syncEngine, SIGNAL(toDeviceEvent(QVariantMap)), m_olmCryptoManager, SLOT(handleToDeviceEvent(QVariantMap)));

    QmlDocument *qml=m_mainDocument;
    qml->setContextProperty("beepStyle", this);
    qml->setContextProperty("notifications", m_notificationManager);
    qml->setContextProperty("matrixApi", m_matrixApi);
    qml->setContextProperty("keyBackupManager", m_keyBackupManager);
    qml->setContextProperty("olmCryptoManager", m_olmCryptoManager);
    qml->setContextProperty("syncEngine", m_syncEngine);
    qml->setContextProperty("mediaManager", m_mediaManager);
    qml->setContextProperty("roomListModel", m_roomListModel);
    qml->setContextProperty("messageListModel", m_messageListModel);

    // Create root object for the UI
    AbstractPane *root = qml->createRootObject<AbstractPane>();

    if (qml->hasErrors() || !root) {
        // A QML parse/binding error here previously went straight into
        // Application::instance()->setScene(0) (or a half-built root) with
        // no diagnostic at all -- on a device with no signed debug token
        // there's no other way to see what broke. Written to shared/misc,
        // same place/convention as every other on-device diagnostic log
        // this project uses (retrievable via Term49 `cat`).
        QFile errFile("/accounts/1000/shared/misc/bbport_qml_load_error.txt");
        if (errFile.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text)) {
            QTextStream out(&errFile);
            out << "main.qml failed to load. hasErrors=" << qml->hasErrors()
                << " root=" << (root ? "non-null" : "null") << "\n";
        }
        if (!root) return;
    }

    pendingScene=root;
    connect(m_syncEngine,SIGNAL(initialSyncCompleted()),this,SLOT(revealInbox()),Qt::QueuedConnection);
    connect(m_matrixApi,SIGNAL(loginFailed(QString)),this,SLOT(revealInbox()),Qt::QueuedConnection);
    connect(m_matrixApi,SIGNAL(loginSucceeded()),this,SLOT(startService()),Qt::QueuedConnection);

    // Active Frame (the multitasking/"open apps" preview shown when the app
    // is minimized): a small always-live QML view showing the total unread
    // message count, bound straight to roomListModel.totalUnreadCount so it
    // stays current with no manual refresh plumbing needed.
    QmlDocument *coverQml = QmlDocument::create("asset:///cover.qml").parent(this);
    coverQml->setContextProperty("beepStyle", this);
    coverQml->setContextProperty("roomListModel", m_roomListModel);
    Container *coverContent = coverQml->createRootObject<Container>();
    m_cover = new SceneCover(this);
    m_cover->setContent(coverContent);
    Application::instance()->setCover(m_cover);

    if (!m_launchRoom.isEmpty()) {
        m_roomListModel->requestOpenRoom(m_launchRoom);
        m_launchRoom.clear();
    }
    // If a previous login left session.json behind (see MatrixApi::saveSession()),
    // try it before the user ever sees the login form -- main.qml gates its
    // "Signing in..." state on matrixApi.hasSavedSession so it doesn't just
    // flash the empty login form for the brief whoami round-trip this
    // triggers. A missing/revoked/expired token falls back to loginFailed()
    // and the ordinary form with no extra handling needed here.
    m_matrixApi->tryAutoLogin();
    if(!m_matrixApi->isBusy())revealInbox();
    if(pendingScene)QTimer::singleShot(15000,this,SLOT(launchExpired()));

    registerSyncTimer();
}

void ApplicationUI::launchExpired(){revealInbox();}
void ApplicationUI::revealInbox(){
    if(!pendingScene)return;
    AbstractPane *root=qobject_cast<AbstractPane*>(pendingScene);
    pendingScene=0;
    if(root)Application::instance()->setScene(root);
}
void ApplicationUI::startService(){
    if(m_saver||!m_matrixApi->isLoggedIn())return;
    bb::system::InvokeRequest req;
    req.setTarget("it.bbport.client.headless");
    req.setAction("it.bbport.client.START");
    bb::system::InvokeTargetReply *reply=m_invokeManager->invoke(req);
    if(reply)connect(reply,SIGNAL(finished()),reply,SLOT(deleteLater()));
}
void ApplicationUI::registerSyncTimer()
{
    // The navigator replaces the same timer ID. Serialize updates so a
    // delayed reply cannot silently undo a rapid change in Settings.
    if (m_timerBusy) return;
    m_requestedSaver = m_saver;
    bb::system::InvokeRecurrenceRule headlessRule(bb::system::InvokeRecurrenceRuleFrequency::Minutely);
    headlessRule.setInterval(m_saver ? 15 : 6);
    bb::system::InvokeTimerRequest headlessTimer("it.bbport.client.headlessSyncTimer", headlessRule, "it.bbport.client.headless");
    bb::system::InvokeReply *timerReply = m_invokeManager->registerTimer(headlessTimer);
    if (timerReply) {
        m_timerBusy = true;
        connect(timerReply, SIGNAL(finished()), this, SLOT(onHeadlessTimerRegistered()));
    } else {
        m_timerFailed = true;
        emit timerStatusChanged();
    }
}

void ApplicationUI::onCurrentRoomIdChanged()
{
    m_notificationManager->setCurrentRoomId(m_messageListModel->roomId());
    m_syncEngine->retryRoomKeys(m_messageListModel->roomId());
}

void ApplicationUI::onHeadlessTimerRegistered()
{
    bb::system::InvokeReply *reply = qobject_cast<bb::system::InvokeReply*>(sender());
    if (!reply) return;
    m_timerBusy = false;
    m_timerFailed = int(reply->error()) != 0;
    reply->deleteLater();
    emit timerStatusChanged();
    if (m_requestedSaver != m_saver) registerSyncTimer();
}

QString ApplicationUI::eta() const
{
    const QDateTime now=QDateTime::currentDateTime();
    if(m_eta<=now.toMSecsSinceEpoch())return QString();
    const QDateTime arrival=QDateTime::fromMSecsSinceEpoch(m_eta).toLocalTime();
    return arrival.toString(arrival.date()==now.date()?"HH:mm":"HH:mm (dd MMM)")+(m_tripLink.isEmpty()?QString():QString(" + route"));
}
QString ApplicationUI::takeEta()
{
    const QString value=TripShare::draft(m_eta,QDateTime::currentMSecsSinceEpoch(),m_tripLink);
    m_eta=0;m_tripLink.clear();
    emit etaChanged();
    return value;
}
void ApplicationUI::expireEta(){
    if(m_eta && eta().isEmpty())takeEta();
}
void ApplicationUI::onInvoked(const bb::system::InvokeRequest &request)
{
    const bool trip=request.mimeType()=="application/vnd.newlines.trip";
    if(trip||request.mimeType()=="application/vnd.newlines.eta"){
        QString link;qint64 arrival=0;
        if(!TripShare::parse(request.data(),trip,arrival,link))return;
        const qint64 delay=arrival-QDateTime::currentDateTimeUtc().toMSecsSinceEpoch();
        if(delay<=0||delay>16LL*86400000)return;
        m_eta=arrival;m_tripLink=link;
        QTimer::singleShot(int(delay)+250,this,SLOT(expireEta()));
        emit etaChanged();
        return;
    }
    QString roomId = QString::fromUtf8(request.data());
    if(request.uri().scheme()=="pim"||request.mimeType()=="application/vnd.newbeep.chat")
        roomId=NewBeepHub::room(request.uri().toString()+" "+roomId);
    if (roomId.isEmpty()) return;
    if (!m_roomListModel) { m_launchRoom=roomId; return; }
    m_roomListModel->requestOpenRoom(roomId);
}

void ApplicationUI::onSystemLanguageChanged()
{
    QCoreApplication::instance()->removeTranslator(m_pTranslator);
    // Initiate, load and install the application translation files.
    QString locale_string = QLocale().name();
    QString file_name = QString("BBport_%1").arg(locale_string);
    if (m_pTranslator->load(file_name, "app/native/qm")) {
        QCoreApplication::instance()->installTranslator(m_pTranslator);
    }
}
