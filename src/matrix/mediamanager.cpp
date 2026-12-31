#include "tlsnetworkreply.hpp"
#include "cachepolicy.hpp"
#include "reelmp4.hpp"
#include "tapes.hpp"
#include "sessioncache.hpp"
#include <bps/netstatus.h>
#include "mediamanager.hpp"
#include "matrixapi.hpp"
#include "oggopusdecoder.hpp"
#include "oggopusencoder.hpp"
#include "bbportlog.hpp"

#include <bb/data/JsonDataAccess>

#include <olm/olm.h>
#include <olm/crypto.h>
#include <olm/base64.h>

extern "C" {
#include <crypto-algorithms/aes.h>
}

#include <QNetworkReply>
#include <QNetworkRequest>
#include <QProcess>
#include <QProcessEnvironment>
#include <QFile>
#include <QFileInfo>
#include <QDir>
#include <QCryptographicHash>
#include <QRegExp>
#include <QUrl>
#include <QDateTime>
#include <QTextStream>
#include <QtCore/qendian.h>
#include <cstdlib>

#include <bb/system/InvokeManager>
#include <bb/system/InvokeRequest>

using namespace bb::data;

// Video transcoding and Instagram media extraction used to be delegated to
// a dev-machine PC proxy script (long since removed); both features moved
// on-device using BerryCore's (github.com/sw7ft/BerryCore) bundled ffmpeg,
// plus parth-dl (github.com/parthmax2/parth-dl, `pip install parth-dl` on
// this same Python) for Instagram itself, invoked directly via QProcess.
// No PC involvement needed any more.
//
// parth-dl replaced an initial yt-dlp-based implementation entirely.
// yt-dlp's own Instagram extractor can't download a mixed carousel's
// photo entries at all (tries to resolve "video formats" for every
// sidecar child and errors out on the photo ones -- a known, maintainer-
// closed-wontfix limitation, github.com/yt-dlp/yt-dlp issue #7569, traced
// down to the extractor source: a photo child is never given downloadable
// formats no matter which URL reaches it). Several hand-rolled workarounds
// (Instagram's own "?img_index=N" link, each child's own shortcode as a
// permalink, scraping the plain post page's HTML for an embedded
// "display_url" JSON blob, calling Instagram's legacy GraphQL endpoint
// directly with the public X-IG-App-ID header plus a primed anonymous
// session's csrftoken/cookies) all dead-ended on a real device -- the
// GraphQL attempt got a flat HTTP 401 even with a fully primed guest
// session, confirming that endpoint now needs more than anonymous access.
// parth-dl's own `get_info(url)` Python API, by contrast, was confirmed by
// hand (on a real machine) to return every sidecar child's real CDN URL --
// video and photos alike, for the exact same mixed carousel -- with zero
// login, so BBport now shells out to that library for every Instagram
// fetch instead of re-deriving Instagram's extraction internals by hand.
static const char *kBerryCoreRoot = "/accounts/1000/shared/misc/berrycore";
static const char *kBerryCoreFfmpeg = "/accounts/1000/shared/misc/berrycore/bin/ffmpeg";
static const char *kBerryCorePython3 = "/accounts/1000/shared/misc/berrycore/bin/python3";

// The packaged helper keeps BB10 process arguments short and streams files to storage.
// ffmpeg needs BerryCore's LD_LIBRARY_PATH (built against its bundled QNX
// target tree, not BBNDK's). Mirrors berrycore/env.sh exactly.
//
// SSL_CERT_FILE is the standard OpenSSL/Python env var most TLS libraries
// (including stdlib ssl.create_default_context(), which parth-dl's own
// networking uses) check for a CA bundle -- confirmed necessary on a real
// device: parth-dl's own HTTPS calls failed with "CERTIFICATE_VERIFY_
// FAILED: unable to get local issuer certificate" without it, this
// environment's Python having no usable system trust store of its own
// (the same underlying gap --no-check-certificate papered over for
// yt-dlp). Pointing it at BBport's own already-bundled, already-proven-
// working CA bundle (the exact same file tlsnetworkreply.cpp's mbedTLS
// layer parses) fixes every Python HTTPS call spawned through this
// environment at once, with no per-library workaround needed.
static QProcessEnvironment berryCoreEnvironment()
{
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    QString root = QString::fromLatin1(kBerryCoreRoot);
    QString path = root + "/bin:" + root + "/sbin:" + env.value("PATH");
    QString ldLibraryPath = root + "/target_10_3_1_995/qnx6/armle-v7/usr/lib:" + root + "/lib:" + env.value("LD_LIBRARY_PATH");
    env.insert("PATH", path);
    env.insert("LD_LIBRARY_PATH", ldLibraryPath);
    env.insert("SSL_CERT_FILE", QDir::currentPath() + "/app/native/assets/cacert.pem");
    return env;
}

// Matrix uses unpadded standard base64 almost everywhere, but the
// EncryptedFile JWK key ("file".key.k) is unpadded base64URL (RFC 4648 §5:
// '-'/'_' instead of '+'/'/') -- olm's own decoder expects the standard
// alphabet, so translate before decoding. Same helper pattern as
// KeyBackupManager's SSSS unwrap (kept separate since these are different
// translation units and this one needs the url-safe variant too).
static QByteArray olmBase64Decode(QByteArray input, bool urlSafe = false)
{
    if (urlSafe) {
        input.replace('-', '+');
        input.replace('_', '/');
    }
    while (input.endsWith("=")) input.chop(1);
    size_t rawLen = _olm_decode_base64_length(input.size());
    if (rawLen == (size_t)-1) return QByteArray();
    QByteArray out(int(rawLen), '\0');
    _olm_decode_base64((const uint8_t*)input.constData(), input.size(), (uint8_t*)out.data());
    return out;
}

MediaManager::MediaManager(MatrixApi *api, qint64 startupBytes, QObject *parent) :
        QObject(parent),
        m_api(api),
        m_invokeManager(new bb::system::InvokeManager(this)),
        m_recordingCounter(0)
{
    m_cacheDir = QDir::homePath() + "/matrix_media";
    QDir().mkpath(m_cacheDir);
    QSettings prefs(Tapes::file(), QSettings::IniFormat);
    m_saver = prefs.value("saver", false).toBool();
    m_wifiOnly = prefs.value("wifiMedia", false).toBool();
    m_limit = prefs.value("cacheMB", 128).toInt();
    if (m_limit != 64 && m_limit != 128 && m_limit != 256) m_limit = 128;
    m_clearPending = false;
    m_hidden = false;
    m_cacheBytes = startupBytes;
    if (prefs.contains("clearDownloads")) prefs.remove("clearDownloads");
}

void MediaManager::cycleLimit()
{
    m_limit = m_limit == 256 ? 64 : m_limit * 2;
    QSettings(Tapes::file(), QSettings::IniFormat).setValue("cacheMB", m_limit);
    emit policyChanged();
}

void MediaManager::toggleClear()
{
    m_clearPending = !m_clearPending;
    QSettings(Tapes::file(), QSettings::IniFormat).setValue("clearDownloads", m_clearPending);
    emit policyChanged();
}

QString MediaManager::cacheSize() const
{
    if (m_cacheBytes < 0) m_cacheBytes = CachePolicy::sweep(m_cacheDir, m_limit, false);
    return QString::number(m_cacheBytes/1048576.0, 'f', 1) + " MB";
}

void MediaManager::setWifiOnly(bool value)
{
    if (m_wifiOnly == value) return;
    m_wifiOnly = value;
    QSettings(Tapes::file(), QSettings::IniFormat).setValue("wifiMedia", value);
    updatePolicy();
}

void MediaManager::updatePolicy()
{
    m_avatarQueue.clear();
    emit policyChanged();
}

bool MediaManager::wifiAvailable() const
{
    netstatus_info_t *info = 0;
    if (netstatus_get_info(&info) != BPS_SUCCESS || !info) return false;
    const char *name = netstatus_info_get_default_interface(info);
    netstatus_interface_details_t *details = 0;
    const bool wifi = name && netstatus_get_interface_details(name, &details) == BPS_SUCCESS
            && details && netstatus_interface_get_type(details) == NETSTATUS_INTERFACE_TYPE_WIFI;
    if (details) netstatus_free_interface_details(&details);
    netstatus_free_info(&info);
    return wifi;
}

bool MediaManager::autoMedia() const
{
    return automatic() && (!m_wifiOnly || wifiAvailable());
}

QString MediaManager::cachedMedia(const QString &uri) const
{
    const QString path = cachePathFor(uri);
    return QFileInfo(path).size() > 0 ? "file://" + path : QString();
}

MediaManager::~MediaManager()
{
}

bool MediaManager::splitMxc(const QString &mxcUri, QString *server, QString *mediaId)
{
    if (!mxcUri.startsWith("mxc://")) return false;
    QString rest = mxcUri.mid(QString("mxc://").length());
    int slashIdx = rest.indexOf('/');
    if (slashIdx < 0) return false;
    *server = rest.left(slashIdx);
    *mediaId = rest.mid(slashIdx + 1);
    return !server->isEmpty() && !mediaId->isEmpty();
}

QString MediaManager::cachePathFor(const QString &mxcUri) const
{
    QByteArray hash = QCryptographicHash::hash(mxcUri.toUtf8(), QCryptographicHash::Md5).toHex();
    return m_cacheDir + "/" + QString::fromLatin1(hash);
}

QString MediaManager::cachePathForThumbnail(const QString &mxcUri, int width, int height) const
{
    QString key = QString("%1|thumb|%2x%3").arg(mxcUri).arg(width).arg(height);
    QByteArray hash = QCryptographicHash::hash(key.toUtf8(), QCryptographicHash::Md5).toHex();
    return m_cacheDir + "/" + QString::fromLatin1(hash);
}

QString MediaManager::resolve(const QString &mxcUri, const QString &key, const QString &iv, const QString &sha256, bool isVideo)
{
    if (mxcUri.isEmpty()) return QString();

    QString cachePath = cachePathFor(mxcUri);
    if (QFileInfo(cachePath).size() > 0) {
        return "file://" + cachePath;
    }

    if (m_inFlight.contains(mxcUri)) return QString();

    QString server, mediaId;
    if (!splitMxc(mxcUri, &server, &mediaId)) { emit mediaFailed(mxcUri); return QString(); }

    if (!key.isEmpty()) {
        CryptoInfo info;
        info.key = key;
        info.iv = iv;
        info.sha256 = sha256;
        m_cryptoInfo[mxcUri] = info;
    }
    if (isVideo) m_videoDownload.insert(mxcUri);

    const QString suffix = QString("/download/%1/%2").arg(QString::fromLatin1(QUrl::toPercentEncoding(server)),
                                                        QString::fromLatin1(QUrl::toPercentEncoding(mediaId)));
    QString downloadPath = "/_matrix/client/v1/media" + suffix;
    QNetworkReply *reply = m_api->rawGet(downloadPath);
    reply->setProperty("legacyMedia", "/_matrix/media/r0" + suffix);
    m_inFlight.insert(mxcUri);
    m_downloadTarget[reply] = mxcUri;
    connect(reply, SIGNAL(finished()), this, SLOT(onDownloadFinished()));
    return QString();
}

bool MediaManager::decryptFile(const QByteArray &ciphertext, const CryptoInfo &info, QByteArray *plaintextOut)
{
    QByteArray aesKey = olmBase64Decode(info.key.toUtf8(), true /* url-safe */);
    QByteArray ivBytes = olmBase64Decode(info.iv.toUtf8(), false);
    if (aesKey.size() != 32 || ivBytes.size() != 16) return false;

    if (info.sha256.isEmpty()) return false;
    {
        void *utilMem = std::malloc(olm_utility_size());
        if (!utilMem) return false;
        OlmUtility *util = olm_utility(utilMem);
        QByteArray computed(int(olm_sha256_length(util)), '\0');
        olm_sha256(util, ciphertext.constData(), ciphertext.size(), computed.data(), computed.size());
        olm_clear_utility(util);
        std::free(utilMem);
        if (olmBase64Decode(computed) != olmBase64Decode(info.sha256.toUtf8(), true)) return false;
    }

    WORD keySchedule[60];
    aes_key_setup((const BYTE*)aesKey.constData(), keySchedule, 256);
    plaintextOut->resize(ciphertext.size());
    aes_decrypt_ctr((const BYTE*)ciphertext.constData(), ciphertext.size(),
            (BYTE*)plaintextOut->data(), keySchedule, 256, (const BYTE*)ivBytes.constData());
    return true;
}

void MediaManager::onDownloadFinished()
{
    QNetworkReply *reply = qobject_cast<QNetworkReply*>(sender());
    if (!reply) return;
    QString mxcUri = m_downloadTarget.take(reply);
    const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    const QString legacy = reply->property("legacyMedia").toString();
    if (!legacy.isEmpty() && (status == 404 || status == 405 || status == 400 || status == 501)) {
        reply->deleteLater();
        QNetworkReply *retry = m_api->rawGet(legacy);
        m_downloadTarget[retry] = mxcUri;
        connect(retry, SIGNAL(finished()), this, SLOT(onDownloadFinished()));
        return;
    }
    CryptoInfo crypto = m_cryptoInfo.take(mxcUri);
    bool isVideo = m_videoDownload.remove(mxcUri);
    // m_inFlight is deliberately NOT cleared here when isVideo -- it stays
    // held until the transcode round-trip below also finishes, so a
    // re-render mid-transcode (resolve() called again for the same mxcUri)
    // doesn't kick off a duplicate download.

    if (reply->error() != QNetworkReply::NoError || status < 200 || status >= 300) {
        m_inFlight.remove(mxcUri);
        reply->deleteLater();
        emit mediaFailed(mxcUri);
        return;
    }

#ifdef BBPORT_HAVE_NATIVE_TLS
    TlsNetworkReply *native = qobject_cast<TlsNetworkReply *>(reply);
    QByteArray data = native ? native->takeBody() : reply->readAll();
#else
    QByteArray data = reply->readAll();
#endif
    reply->deleteLater();

    if (!crypto.key.isEmpty()) {
        QByteArray plaintext;
        if (!decryptFile(data, crypto, &plaintext)) {
            m_inFlight.remove(mxcUri);
            emit mediaFailed(mxcUri);
            return;
        }
        data = plaintext;
    }

    // Voice notes from bridged contacts (WhatsApp/Signal via Beeper) arrive
    // as Ogg-Opus, which BB10's own MediaPlayer cannot play at all (no Opus
    // codec support on this OS) -- caught here by content sniffing (the
    // "OggS" magic), not by mimetype, since mimetype isn't threaded through
    // to this method. Transcoded to a plain PCM WAV file that MediaPlayer
    // can play; if decoding fails, the message is treated as a failed
    // download rather than caching an unplayable file.
    if (data.startsWith("OggS")) {
        const QString path = cachePathFor(mxcUri);
        const bool ok = OggOpusDecoder::decodeToFile(data, path);
        m_inFlight.remove(mxcUri);
        if (ok) {
            m_cacheBytes = -1;
            emit mediaReady(mxcUri, "file://" + path);
        } else emit mediaFailed(mxcUri);
        return;
    }
    if (isVideo) {
        // The Q5's hardware video decoder can't handle the resolution/
        // profile most phones export by default (audio plays fine, video
        // stays black -- a known BB10 platform limitation, not something
        // fixable on-device). Re-encoded right here via BerryCore's ffmpeg
        // into a profile the Q5 can actually decode.
        QByteArray hash = QCryptographicHash::hash(mxcUri.toUtf8(), QCryptographicHash::Md5).toHex();
        QString base = m_cacheDir + "/tmp_" + QString::fromLatin1(hash);
        QString inPath = base + "_in";
        QString outPath = base + "_out";
        QFile::remove(outPath);

        QFile inFile(inPath);
        if (!inFile.open(QIODevice::WriteOnly)) {
            m_inFlight.remove(mxcUri);
            emit mediaFailed(mxcUri);
            return;
        }
        if (inFile.write(data) != data.size() || !inFile.flush()) {
            inFile.close();
            QFile::remove(inPath);
            m_inFlight.remove(mxcUri);
            emit mediaFailed(mxcUri);
            return;
        }
        inFile.close();
        data.clear();

        FfmpegJob job;
        job.mxcUri = mxcUri;
        job.inPath = inPath;
        job.outPath = outPath;

        QStringList args;
        args << "-y" << "-i" << inPath
             << "-vf" << "scale='min(1280,iw)':-2"
             << "-c:v" << "libx264" << "-profile:v" << "high" << "-level" << "4.0"
             << "-b:v" << "2500k" << "-maxrate" << "2500k" << "-bufsize" << "5000k"
             << "-c:a" << "aac" << "-b:a" << "128k" << "-ar" << "44100"
             << "-movflags" << "+faststart"
             << "-threads" << "1" << "-f" << "mp4" << outPath;

        QProcess *proc = new QProcess(this);
        proc->setProcessEnvironment(berryCoreEnvironment());
        m_ffmpegJobs[proc] = job;
        connect(proc, SIGNAL(finished(int,QProcess::ExitStatus)), this, SLOT(onFfmpegFinished(int,QProcess::ExitStatus)));
        connect(proc, SIGNAL(error(QProcess::ProcessError)), this, SLOT(onFfmpegError(QProcess::ProcessError)));
        QTimer::singleShot(90000, proc, SLOT(kill()));
    proc->start(QString::fromLatin1(kBerryCoreFfmpeg), args);
        return;
    }

    m_inFlight.remove(mxcUri);
    QString cachePath = cachePathFor(mxcUri);
    m_cacheBytes = -1;
    if (!SessionCache::write(cachePath, data)) {
        emit mediaFailed(mxcUri);
        return;
    }

    emit mediaReady(mxcUri, "file://" + cachePath);
}

void MediaManager::onFfmpegFinished(int exitCode, QProcess::ExitStatus exitStatus)
{
    QProcess *proc = qobject_cast<QProcess*>(sender());
    if (!proc || !m_ffmpegJobs.contains(proc)) return; // error() already handled it
    finishFfmpegJob(proc, exitStatus == QProcess::NormalExit && exitCode == 0);
}

void MediaManager::onFfmpegError(QProcess::ProcessError error)
{
    Q_UNUSED(error);
    QProcess *proc = qobject_cast<QProcess*>(sender());
    // A QProcess that fails to start never emits finished(), so this is the
    // only signal we get in that case -- treat it the same as a nonzero
    // exit. On a crash Qt emits both error() and finished(); this guard
    // ensures only whichever fires first actually consumes the job.
    if (!proc || !m_ffmpegJobs.contains(proc)) return;
    finishFfmpegJob(proc, false);
}

// Falls back to caching the original, untranscoded video on any ffmpeg
// failure (missing binary, unsupported input, crash, ...) rather than
// failing the download outright -- NativeVideoPlayer's mm-renderer wrapper
// plays arbitrary H.264/etc. content directly, so an untranscoded video
// still works, just without the predictable size/profile ffmpeg gives it.
void MediaManager::finishFfmpegJob(QProcess *proc, bool succeeded)
{
    FfmpegJob job = m_ffmpegJobs.take(proc);
    proc->deleteLater();
    m_inFlight.remove(job.mxcUri);

    if(job.outPath.endsWith(".reel.mp4.part")){
        const QString finalPath=cachePathFor(job.mxcUri)+".reel.mp4";
        bool ready=succeeded && mp4Video(job.outPath,true) &&
            ::rename(QFile::encodeName(job.outPath).constData(),QFile::encodeName(finalPath).constData())==0;
        if(!ready&&mp4Video(job.inPath,false)){
            ready=::rename(QFile::encodeName(job.inPath).constData(),QFile::encodeName(finalPath).constData())==0;
        }
        if(!ready)m_reelFailure=proc->error()==QProcess::FailedToStart?"BerryCore FFmpeg could not start":"Video conversion failed";
        QFile::remove(job.inPath);QFile::remove(job.outPath);m_cacheBytes=-1;
        if(ready)emit instagramVideoReady(job.mxcUri,QUrl::fromLocalFile(finalPath).toString());
        else emit instagramVideoFailed(job.mxcUri);
        return;
    }
    QString cachePath = cachePathFor(job.mxcUri);
    QString sourcePath = (succeeded && QFile::exists(job.outPath)) ? job.outPath : job.inPath;

    m_cacheBytes = -1;
    if (QFileInfo(sourcePath).size() <= 0) sourcePath = job.inPath;
    bool ok = QFileInfo(sourcePath).size() > 0 &&
        ::rename(QFile::encodeName(sourcePath).constData(), QFile::encodeName(cachePath).constData()) == 0;
    QFile::remove(job.inPath);
    QFile::remove(job.outPath);

    if (!ok) {
        emit mediaFailed(job.mxcUri);
        return;
    }
    emit mediaReady(job.mxcUri, "file://" + cachePath);
}

QString MediaManager::fetchInstagramVideo(const QString &instagramUrl)
{
    QUrl link(instagramUrl);
    const QString host=link.host().toLower();
    if(link.scheme()!="https"||(host!="instagram.com"&&!host.endsWith(".instagram.com"))){
        m_reelFailure="Invalid Instagram link";emit instagramVideoFailed(instagramUrl);return QString();
    }
    m_reelFailure.clear();

    QString cachePath = cachePathFor(instagramUrl)+".reel.mp4";
    if (mp4Video(cachePath,false)) {
        return "file://" + cachePath;
    }
    if (m_inFlight.contains(instagramUrl)) return QString();
    m_inFlight.insert(instagramUrl);

    QString canonical=instagramUrl;
    if(link.path().startsWith("/reel/")||link.path().startsWith("/reels/")){
        QString id=link.path().section('/',2,2);
        if(QRegExp("[a-zA-Z0-9_-]+").exactMatch(id))canonical="https://www.instagram.com/reel/"+id+"/";
    }
    startInstagramFetch(instagramUrl,canonical,cachePathFor("reel:"+instagramUrl)+"_dl",false);
    return QString();
}

QString MediaManager::carouselBaseUrl(const QString &instagramUrl)
{
    int qIdx = instagramUrl.indexOf('?');
    return qIdx >= 0 ? instagramUrl.left(qIdx) : instagramUrl;
}

QString MediaManager::carouselCacheKey(const QString &baseUrl) const
{
    QByteArray hash = QCryptographicHash::hash(("carousel|" + baseUrl).toUtf8(), QCryptographicHash::Md5).toHex();
    return m_cacheDir + "/" + QString::fromLatin1(hash);
}

QString MediaManager::carouselManifestPath(const QString &baseUrl) const
{
    return carouselCacheKey(baseUrl) + "_manifest.json";
}

QVariantList MediaManager::loadCarouselManifest(const QString &baseUrl) const
{
    QVariantList empty;
    QFile f(carouselManifestPath(baseUrl));
    if (!f.open(QIODevice::ReadOnly)) return empty;
    QByteArray data = f.readAll();
    f.close();

    JsonDataAccess jda;
    QVariant parsed = jda.loadFromBuffer(data);
    if (jda.hasError()) return empty;

    QVariantList items = parsed.toList();
    for (int i = 0; i < items.size(); ++i) {
        QString path = items.at(i).toMap().value("url").toString();
        path.remove("file://");
        if (!path.startsWith(carouselCacheKey(baseUrl) + "_dl_") || QFileInfo(path).size() <= 0) return empty; // stale/partial cache -- refetch rather than serve broken paths
    }
    return items;
}

void MediaManager::saveCarouselManifest(const QString &baseUrl, const QVariantList &items) const
{
    JsonDataAccess jda;
    QByteArray buffer;
    jda.saveToBuffer(QVariant(items), &buffer);
    if (!jda.hasError()) SessionCache::write(carouselManifestPath(baseUrl), buffer);
}

QVariantList MediaManager::cachedCarousel(const QString &url) const
{
    return url.isEmpty() ? QVariantList() : loadCarouselManifest(carouselBaseUrl(url));
}

QVariantList MediaManager::fetchInstagramCarousel(const QString &instagramUrl)
{
    if (instagramUrl.isEmpty()) return QVariantList();

    QString baseUrl = carouselBaseUrl(instagramUrl);
    QVariantList cached = loadCarouselManifest(baseUrl);
    if (!cached.isEmpty()) return cached;

    QString inFlightKey = "carousel|" + baseUrl;
    if (m_inFlight.contains(inFlightKey)) return QVariantList();
    m_inFlight.insert(inFlightKey);

    startInstagramFetch(instagramUrl, baseUrl, carouselCacheKey(baseUrl) + "_dl", true);
    return QVariantList();
}

// Shared by fetchInstagramVideo() and fetchInstagramCarousel(): both are
// just "fetch every media entry of this Instagram post via parth-dl" with
// a different cache/signal shape on top (see finishInstagramFetch()).
// fetchUrl is the URL actually handed to parth-dl (query string stripped
// for a carousel -- see carouselBaseUrl()'s doc comment -- unchanged for a
// Reel link); instagramUrl is the exact link callers/signals identify the
// request by.
void MediaManager::startInstagramFetch(const QString &instagramUrl, const QString &fetchUrl, const QString &outPrefix, bool isCarousel)
{
    // Clear out any leftover from a previous run that never made it to
    // cleanup (e.g. the app was killed mid-fetch) -- otherwise the glob in
    // finishInstagramFetch() could match a stale file instead of (or
    // alongside) the one this run is about to produce.
    {
        QFileInfo prefixInfo(outPrefix);
        QStringList leftovers = QDir(prefixInfo.absolutePath())
                .entryList(QStringList() << (prefixInfo.fileName() + "_*"), QDir::Files);
        for (int i_name=0; i_name<leftovers.size(); ++i_name) {
            const QString &name = leftovers.at(i_name);
            QFile::remove(prefixInfo.absolutePath() + "/" + name);
        }
    }

    QStringList args;
    args << "-B" << (QDir::currentPath()+"/app/native/assets/instagram.py") << fetchUrl << outPrefix << (isCarousel?"gallery":"reel");



    QProcess *proc = new QProcess(this);
    proc->setProcessEnvironment(berryCoreEnvironment());
    InstagramFetchJob job;
    job.instagramUrl = instagramUrl;
    job.outPrefix = outPrefix;
    job.isCarousel = isCarousel;
    m_instagramFetchJobs[proc] = job;
    connect(proc, SIGNAL(finished(int,QProcess::ExitStatus)), this, SLOT(onInstagramFetchFinished(int,QProcess::ExitStatus)));
    connect(proc, SIGNAL(error(QProcess::ProcessError)), this, SLOT(onInstagramFetchError(QProcess::ProcessError)));


    // Guarantees finishInstagramFetch() always eventually runs even if the
    // Python process itself never exits (e.g. Instagram serves a login/
    // consent wall parth-dl's own retry logic doesn't recognize).
    QTimer *watchdog = new QTimer(this);
    watchdog->setSingleShot(true);
    m_instagramProcTimer[proc] = watchdog;
    m_instagramTimeoutTarget[watchdog] = proc;
    connect(watchdog, SIGNAL(timeout()), this, SLOT(onInstagramFetchTimeout()));
    watchdog->start(45000);
    proc->start(QString::fromLatin1(kBerryCorePython3), args);
}

void MediaManager::onInstagramFetchTimeout()
{
    QTimer *watchdog = qobject_cast<QTimer*>(sender());
    if (!watchdog) return;
    QProcess *proc = m_instagramTimeoutTarget.take(watchdog);
    watchdog->deleteLater();
    if (!proc || !m_instagramFetchJobs.contains(proc)) return; // already finished normally
    m_instagramProcTimer.remove(proc);
    debugLog("parth-dl timed out after 45s -- killing and failing the fetch");
    proc->setProperty("timeout",true);
    proc->kill();
    finishInstagramFetch(proc, false);
}

void MediaManager::onInstagramFetchFinished(int exitCode, QProcess::ExitStatus exitStatus)
{
    QProcess *proc = qobject_cast<QProcess*>(sender());
    if (!proc || !m_instagramFetchJobs.contains(proc)) return; // error() already handled it
    finishInstagramFetch(proc, exitStatus == QProcess::NormalExit && exitCode == 0);
}

void MediaManager::onInstagramFetchError(QProcess::ProcessError error)
{
    QProcess *proc = qobject_cast<QProcess*>(sender());
    if (!proc || !m_instagramFetchJobs.contains(proc)) return;
    debugLog(QString("parth-dl process error: %1 (%2)").arg(int(error)).arg(proc->errorString()));
    finishInstagramFetch(proc, false);
}

void MediaManager::finishInstagramFetch(QProcess *proc, bool succeeded)
{
    if (!m_instagramFetchJobs.contains(proc)) return;
    InstagramFetchJob job = m_instagramFetchJobs.take(proc);

    QTimer *watchdog = m_instagramProcTimer.take(proc);
    if (watchdog) {
        m_instagramTimeoutTarget.remove(watchdog);
        watchdog->stop();
        watchdog->deleteLater();
    }

    const QByteArray output = proc->readAllStandardOutput();
    const int countStart = output.lastIndexOf("NEWBEEP_COUNT=");
    const int expected = countStart < 0 ? 0 : output.mid(countStart + 14).split('\n').first().trimmed().toInt();
    proc->deleteLater();

    m_cacheBytes = -1;
    QFileInfo prefixInfo(job.outPrefix);
    QStringList matches = QDir(prefixInfo.absolutePath())
            .entryList(QStringList() << (prefixInfo.fileName() + "_*"), QDir::Files, QDir::Name);
    debugLog(QString("  parth-dl output matches: %1").arg(matches.join(", ")));

    // Filename -> 1-based slide index, to pair each media file back up with
    // its own "<prefix>_NN.dims" sidecar (see instagram.py's doc
    // comment) for real width/height, letting QML size the video surface
    // correctly instead of always falling back to a fixed square.
    QRegExp indexRe(QRegExp::escape(prefixInfo.fileName()) + "_(\\d+)\\..*");

    QVariantList items;
    if (succeeded) {
        for (int i_name=0; i_name<matches.size(); ++i_name) {
            const QString &name = matches.at(i_name);
            if (name.endsWith(".dims")) continue; // read by index below, not a media file itself
            QString mime = mimeTypeForFile(name);
            if (name.endsWith(".part") || QFileInfo(prefixInfo.absolutePath() + "/" + name).size() <= 0) continue;
            if (!mime.startsWith("image/") && !mime.startsWith("video/")) continue; // skip unknown leftovers
            QVariantMap item;
            item["type"] = mime.startsWith("video/") ? "video" : "image";
            item["url"] = "file://" + prefixInfo.absolutePath() + "/" + name;
            if (indexRe.exactMatch(name)) {
                QFile dimsFile(job.outPrefix + "_" + indexRe.cap(1) + ".dims");
                if (dimsFile.open(QIODevice::ReadOnly)) {
                    QStringList wh = QString::fromUtf8(dimsFile.readAll()).trimmed().split(' ');
                    if (wh.size() == 2 && wh.at(0).toInt() > 0 && wh.at(1).toInt() > 0) {
                        item["width"] = wh.at(0).toInt();
                        item["height"] = wh.at(1).toInt();
                    }
                }
            }
            items.append(item);
        }
        // .dims sidecars are consumed above; they never belong in the
        // cached manifest or get treated as a media item themselves.
        for (int i_name=0; i_name<matches.size(); ++i_name) {
            const QString &name = matches.at(i_name);
            if (name.endsWith(".dims")) QFile::remove(prefixInfo.absolutePath() + "/" + name);
        }
    }

    if (job.isCarousel) {
        QString baseUrl = carouselBaseUrl(job.instagramUrl);
        m_inFlight.remove("carousel|" + baseUrl);
        if (items.isEmpty()) {
            // Nothing usable is going into the manifest, so nothing
            // produced here should linger on disk either.
            for (int i_name=0; i_name<matches.size(); ++i_name) {
                const QString &name = matches.at(i_name);
                QFile::remove(prefixInfo.absolutePath() + "/" + name);
            }
            emit instagramCarouselFailed(job.instagramUrl);
            return;
        }
        // Show valid slides from a partial response, but retry on next open.
        if (items.size() == expected) saveCarouselManifest(baseUrl, items);
        else QFile::remove(carouselManifestPath(baseUrl));
        emit instagramCarouselReady(job.instagramUrl, items);
        return;
    }

    QString src;
    for(int i=0;i<items.size();++i){
        QVariantMap item=items.at(i).toMap();
        if(item.value("type").toString()!="video")continue;
        src=QUrl(item.value("url").toString()).toLocalFile();
        if(!src.isEmpty())break;
    }
    for(int i=0;i<matches.size();++i){
        const QString path=prefixInfo.absolutePath()+"/"+matches.at(i);
        if(path!=src)QFile::remove(path);
    }
    if(src.isEmpty()||QFileInfo(src).size()<32){
        if(!src.isEmpty())QFile::remove(src);
        m_inFlight.remove(job.instagramUrl);
        m_reelFailure=proc->property("timeout").toBool()?"Instagram timed out":
            proc->error()==QProcess::FailedToStart?"BerryCore Python could not start":
            proc->exitCode()==21?"Missing parth-dl in BerryCore":
            proc->exitCode()==22?"Instagram did not offer a public video":
            !succeeded?"Instagram helper failed":"No downloadable MP4";
        emit instagramVideoFailed(job.instagramUrl);
        return;
    }
    // A compatible MP4 can be played without a costly decode/re-encode pass.
    QString finalPath=cachePathFor(job.instagramUrl)+".reel.mp4";
    if(mp4Video(src,true)&&::rename(QFile::encodeName(src).constData(),QFile::encodeName(finalPath).constData())==0){
        m_inFlight.remove(job.instagramUrl);
        emit instagramVideoReady(job.instagramUrl,QUrl::fromLocalFile(finalPath).toString());return;
    }
    FfmpegJob video;
    video.mxcUri=job.instagramUrl;
    video.inPath=src;
    video.outPath=cachePathFor(job.instagramUrl)+".reel.mp4.part";
    QStringList args;
    args<<"-y"<<"-loglevel"<<"error"<<"-threads"<<"1"<<"-i"<<src
        <<"-map"<<"0:v:0"<<"-map"<<"0:a:0?"<<"-vf"
        <<"scale=432:768:force_original_aspect_ratio=decrease,pad=432:768:(ow-iw)/2:(oh-ih)/2,setsar=1"
        <<"-pix_fmt"<<"yuv420p"<<"-c:v"<<"libx264"<<"-preset"<<"ultrafast"<<"-profile:v"<<"baseline"
        <<"-r"<<"30"<<"-crf"<<"24"<<"-threads"<<"1"<<"-c:a"<<"aac"<<"-ac"<<"2"<<"-ar"<<"44100"
        <<"-movflags"<<"+faststart"<<"-f"<<"mp4"<<video.outPath;
    QProcess *encoder=new QProcess(this);
    encoder->setProcessEnvironment(berryCoreEnvironment());
    m_ffmpegJobs[encoder]=video;
    connect(encoder,SIGNAL(finished(int,QProcess::ExitStatus)),this,SLOT(onFfmpegFinished(int,QProcess::ExitStatus)));
    connect(encoder,SIGNAL(error(QProcess::ProcessError)),this,SLOT(onFfmpegError(QProcess::ProcessError)));
    QTimer::singleShot(150000,encoder,SLOT(kill()));
    encoder->start(QString::fromLatin1(kBerryCoreFfmpeg),args);
}

void MediaManager::openInstagram(const QString &url)
{
    QUrl link(url);
    if(link.scheme()!="https"||(link.host()!="instagram.com"&&!link.host().endsWith(".instagram.com")))return;
    bb::system::InvokeRequest request;
    request.setAction("bb.action.OPEN");
    request.setUri(link);
    m_invokeManager->invoke(request);
}

void MediaManager::openVideoExternally(const QString &localFileUrl)
{
    if (localFileUrl.isEmpty()) return;
    // No setTarget() call -- an unbound invoke lets the system resolve the
    // best-registered handler for this action/mimeType (the built-in Videos
    // app), the same "open with the default app" behavior as tapping a
    // video attachment in the system email/BBM apps.
    bb::system::InvokeRequest request;
    request.setAction("bb.action.VIEW");
    request.setMimeType("video/mp4");
    request.setUri(QUrl(localFileUrl));
    m_invokeManager->invoke(request);
}

QString MediaManager::avatar(const QString &uri, bool allowNetwork)
{
    if (uri.isEmpty()) return QString();
    const QString path = cachePathForThumbnail(uri, 96, 96);
    if (QFileInfo(path).size() > 0) return "file://" + path;
    if (!allowNetwork || !automatic() || m_thumbInFlight.contains(path) || m_avatarQueue.contains(uri)) return QString();
    if (m_avatarQueue.size() >= 32) m_avatarQueue.removeFirst();
    m_avatarQueue.append(uri);
    if (m_avatarQueue.size() == 1) QTimer::singleShot(0, this, SLOT(pumpAvatars()));
    return QString();
}

void MediaManager::pumpAvatars()
{
    while (!m_avatarQueue.isEmpty() && m_thumbInFlight.size() < 2) {
        if (!autoMedia() || !m_api->isLoggedIn()) { m_avatarQueue.clear(); break; }
        const QString uri = m_avatarQueue.takeFirst();
        const QString cached = resolveThumbnail(uri);
        if (!cached.isEmpty()) emit thumbnailReady(uri, cached);
    }
}

QString MediaManager::resolveThumbnail(const QString &mxcUri, int width, int height)
{
    if (mxcUri.isEmpty()) return QString();

    QString cachePath = cachePathForThumbnail(mxcUri, width, height);
    if (QFileInfo(cachePath).size() > 0) {
        return "file://" + cachePath;
    }
    if (!automatic()) return QString();
    if (m_thumbInFlight.contains(cachePath)) return QString();

    QString server, mediaId;
    if (!splitMxc(mxcUri, &server, &mediaId)) return QString();

    const QString suffix = QString("/thumbnail/%1/%2").arg(QString::fromLatin1(QUrl::toPercentEncoding(server)),
        QString::fromLatin1(QUrl::toPercentEncoding(mediaId)));
    const QString downloadPath = "/_matrix/client/v1/media" + suffix;
    QVariantMap query;
    query["width"] = QString::number(width);
    query["height"] = QString::number(height);
    query["method"] = "crop";
    QNetworkReply *reply = m_api->rawGet(downloadPath, query);
    reply->setProperty("legacyThumbnail", "/_matrix/media/r0" + suffix);
    reply->setProperty("thumbnailQuery", query);
    m_thumbInFlight.insert(cachePath);
    m_thumbDownloadTarget[reply] = mxcUri;
    m_thumbCachePath[reply] = cachePath;
    connect(reply, SIGNAL(finished()), this, SLOT(onThumbnailDownloadFinished()));
    return QString();
}

void MediaManager::onThumbnailDownloadFinished()
{
    QNetworkReply *reply = qobject_cast<QNetworkReply*>(sender());
    if (!reply) return;
    QString mxcUri = m_thumbDownloadTarget.take(reply);
    QString cachePath = m_thumbCachePath.take(reply);
    const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    const QString legacy = reply->property("legacyThumbnail").toString();
    if (!legacy.isEmpty() && (status == 400 || status == 404 || status == 405 || status == 501)
            && m_api->isLoggedIn() && autoMedia()) {
        QNetworkReply *retry = m_api->rawGet(legacy, reply->property("thumbnailQuery").toMap());
        reply->deleteLater();
        m_thumbDownloadTarget[retry] = mxcUri;
        m_thumbCachePath[retry] = cachePath;
        connect(retry, SIGNAL(finished()), this, SLOT(onThumbnailDownloadFinished()));
        return;
    }
    m_thumbInFlight.remove(cachePath);
    QTimer::singleShot(0, this, SLOT(pumpAvatars()));

    if (reply->error() != QNetworkReply::NoError || status < 200 || status >= 300) {
        reply->deleteLater();
        emit thumbnailFailed(mxcUri);
        return;
    }

#ifdef BBPORT_HAVE_NATIVE_TLS
    TlsNetworkReply *native = qobject_cast<TlsNetworkReply *>(reply);
    QByteArray data = native ? native->takeBody() : reply->readAll();
#else
    QByteArray data = reply->readAll();
#endif
    reply->deleteLater();

    m_cacheBytes = -1;
    if (!SessionCache::write(cachePath, data)) {
        emit thumbnailFailed(mxcUri);
        return;
    }

    emit thumbnailReady(mxcUri, "file://" + cachePath);
}

QString MediaManager::newRecordingPath()
{
    // Plain filesystem path, matching what upload()/QFile expect (and what
    // FilePicker's selectedFiles already hands sendImage() for photos) --
    // callers setting bb.multimedia.AudioRecorder::outputUrl (a QUrl) need
    // to prefix "file://" themselves.
    m_activeRecording = QString("%1/recording_%2_%3.m4a").arg(m_cacheDir).arg(QDateTime::currentMSecsSinceEpoch()).arg(++m_recordingCounter);
    return m_activeRecording;
}

bool MediaManager::discardRecording(const QString &path)
{
    if (path.isEmpty() || path != m_activeRecording) return false;
    m_activeRecording.clear();
    return !QFile::exists(path) || QFile::remove(path);
}

void MediaManager::debugLog(const QString &line)
{
    // bbportLog() writes to the same shared/misc file this used to write
    // directly (still readable via Term49/BerryCore with no PC round-trip)
    // AND to qDebug(), so these lines -- parth-dl's Instagram fetch command/
    // exit code/stdout/stderr in particular -- also show up live in
    // Momentics' console instead of only being visible via the file.
    bbportLog(line);
}

QString MediaManager::mimeTypeForFile(const QString &path) const
{
    QString ext = QFileInfo(path).suffix().toLower();
    if (ext == "jpg" || ext == "jpeg") return "image/jpeg";
    if (ext == "png") return "image/png";
    if (ext == "gif") return "image/gif";
    if (ext == "mp4") return "video/mp4";
    if (ext == "3gp") return "video/3gpp";
    if (ext == "amr") return "audio/amr";
    if (ext == "mp3") return "audio/mpeg";
    if (ext == "m4a") return "audio/mp4";
    if (ext == "ogg" || ext == "opus") return "audio/ogg";
    if (ext == "pdf") return "application/pdf";
    if (ext == "doc") return "application/msword";
    if (ext == "docx") return "application/vnd.openxmlformats-officedocument.wordprocessingml.document";
    if (ext == "xls") return "application/vnd.ms-excel";
    if (ext == "xlsx") return "application/vnd.openxmlformats-officedocument.spreadsheetml.sheet";
    if (ext == "txt") return "text/plain";
    if (ext == "zip") return "application/zip";
    return "application/octet-stream";
}

void MediaManager::uploadAudioAsOgg(const QString &localFilePath, bool encrypted)
{
    if (localFilePath.isEmpty()) return;

    QString wavPath = localFilePath + ".wav";
    QString outPath = localFilePath + ".ogg";
    QFile::remove(wavPath);
    QFile::remove(outPath);

    // AAC decode + WAV mux only -- both native to ffmpeg, unlike the actual
    // Opus encode this used to ask ffmpeg to do directly (see
    // finishAudioTranscodeJob()'s comment for why that no longer works on
    // this device's BerryCore build). Mono/48kHz here means
    // OggOpusEncoder::encodeFromPcm() downstream needs no resampling logic
    // of its own.
    QStringList args;
    args << "-y" << "-i" << localFilePath
         << "-ar" << "48000" << "-ac" << "1" << "-f" << "wav"
         << wavPath;

    AudioUploadJob job;
    job.originalPath = localFilePath;
    job.encrypted = encrypted;
    job.outPath = outPath;
    job.wavPath = wavPath;

    QProcess *proc = new QProcess(this);
    proc->setProcessEnvironment(berryCoreEnvironment());
    m_audioUploadJobs[proc] = job;
    connect(proc, SIGNAL(finished(int,QProcess::ExitStatus)), this, SLOT(onAudioTranscodeFinished(int,QProcess::ExitStatus)));
    connect(proc, SIGNAL(error(QProcess::ProcessError)), this, SLOT(onAudioTranscodeError(QProcess::ProcessError)));
    QTimer::singleShot(90000, proc, SLOT(kill()));
    proc->start(QString::fromLatin1(kBerryCoreFfmpeg), args);
}

void MediaManager::onAudioTranscodeFinished(int exitCode, QProcess::ExitStatus exitStatus)
{
    QProcess *proc = qobject_cast<QProcess*>(sender());
    if (!proc || !m_audioUploadJobs.contains(proc)) return;
    finishAudioTranscodeJob(proc, exitStatus == QProcess::NormalExit && exitCode == 0);
}

void MediaManager::onAudioTranscodeError(QProcess::ProcessError error)
{
    Q_UNUSED(error);
    QProcess *proc = qobject_cast<QProcess*>(sender());
    if (!proc || !m_audioUploadJobs.contains(proc)) return;
    finishAudioTranscodeJob(proc, false);
}

// Reads a RIFF/WAVE file (as ffmpeg's own "-f wav" writes it: fmt chunk
// might not immediately precede data, so this walks chunks by id rather
// than assuming fixed offsets) and returns just the "data" chunk's raw
// bytes -- the 16-bit PCM samples OggOpusEncoder::encodeFromPcm() wants.
static bool extractWavPcm(const QByteArray &wav, QByteArray *pcmOut)
{
    if (wav.size() < 12 || !wav.startsWith("RIFF") || wav.mid(8, 4) != "WAVE") return false;
    int pos = 12;
    while (pos + 8 <= wav.size()) {
        QByteArray chunkId = wav.mid(pos, 4);
        quint32 chunkSize = qFromLittleEndian<quint32>(reinterpret_cast<const uchar*>(wav.constData()) + pos + 4);
        int dataStart = pos + 8;
        if (dataStart + int(chunkSize) > wav.size()) break;
        if (chunkId == "data") {
            *pcmOut = wav.mid(dataStart, int(chunkSize));
            return !pcmOut->isEmpty();
        }
        pos = dataStart + int(chunkSize) + (chunkSize % 2); // chunks are word-aligned
    }
    return false;
}

// Falls back to uploading the original (untranscoded) recording if either
// step fails -- ffmpeg's AAC decode, or (new) the native Opus encode below
// -- same "never block the send outright" philosophy as finishFfmpegJob()
// for incoming video. The recipient still gets a playable file, just as
// plain audio/mp4 (no inline voice-bubble rendering) instead of a proper
// Ogg/Opus voice message.
void MediaManager::finishAudioTranscodeJob(QProcess *proc, bool succeeded)
{
    AudioUploadJob job = m_audioUploadJobs.take(proc);

    debugLog(QString("audio transcode finished path=%1 succeeded=%2 exitCode=%3")
                 .arg(job.originalPath).arg(succeeded).arg(proc->exitCode()));
    QString stdErr = QString::fromUtf8(proc->readAllStandardError());
    if (!stdErr.isEmpty()) debugLog("  ffmpeg stderr: " + stdErr.left(1500));

    proc->deleteLater();

    bool haveOgg = false;
    if (succeeded && QFile::exists(job.wavPath)) {
        QFile wavFile(job.wavPath);
        QByteArray pcm;
        if (wavFile.open(QIODevice::ReadOnly) && extractWavPcm(wavFile.readAll(), &pcm)) {
            QByteArray oggBytes;
            if (OggOpusEncoder::encodeFromPcm(pcm, 1, &oggBytes)) {
                QFile outFile(job.outPath);
                if (outFile.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
                    outFile.write(oggBytes);
                    outFile.close();
                    haveOgg = true;
                }
            } else {
                debugLog("  OggOpusEncoder::encodeFromPcm failed");
            }
        } else {
            debugLog("  couldn't read/parse ffmpeg's WAV output");
        }
    }
    QFile::remove(job.wavPath);

    if (!haveOgg) debugLog("  falling back to untranscoded m4a upload");
    QString uploadPath = haveOgg ? job.outPath : job.originalPath;
    if (haveOgg) m_uploadPathRemap[uploadPath] = job.originalPath;
    else QFile::remove(job.outPath);
    upload(uploadPath, job.encrypted);
}

static QString unpadded(const QByteArray &bytes, bool urlSafe = false)
{
    QByteArray result = bytes.toBase64();
    while (result.endsWith('=')) result.chop(1);
    if (urlSafe) result.replace('+', '-').replace('/', '_');
    return QString::fromLatin1(result);
}

// Matrix EncryptedFile v2. The JWK and original filename only travel
// inside the Megolm message. Never fall back to a clear upload on error.
static bool sealAttachment(QByteArray &data, QVariantMap &descriptor)
{
    QFile random("/dev/urandom");
    if (!random.open(QIODevice::ReadOnly)) return false;
    const QByteArray key = random.read(32);
    QByteArray iv = random.read(8);
    if (key.size() != 32 || iv.size() != 8) return false;
    iv.append(QByteArray(8, '\0'));
    WORD schedule[60];
    aes_key_setup((const BYTE*)key.constData(), schedule, 256);
    QByteArray encrypted(data.size(), '\0');
    aes_encrypt_ctr((const BYTE*)data.constData(), data.size(), (BYTE*)encrypted.data(),
                    schedule, 256, (const BYTE*)iv.constData());
    data = encrypted;
    QByteArray hash(32, '\0');
    _olm_crypto_sha256((const uint8_t*)data.constData(), data.size(), (uint8_t*)hash.data());
    QVariantMap jwk, hashes;
    jwk["kty"] = "oct";
    jwk["alg"] = "A256CTR";
    jwk["ext"] = true;
    jwk["key_ops"] = QVariantList() << "encrypt" << "decrypt";
    jwk["k"] = unpadded(key, true);
    hashes["sha256"] = unpadded(hash);
    descriptor["key"] = jwk;
    descriptor["iv"] = unpadded(iv);
    descriptor["hashes"] = hashes;
    descriptor["v"] = "v2";
    return true;
}

void MediaManager::upload(const QString &localFilePath, bool encrypted)
{
    QFile file(localFilePath);
    QByteArray data;
    if (file.open(QIODevice::ReadOnly)) data = file.readAll();
    QVariantMap descriptor;
    if (!m_api->isLoggedIn() || data.isEmpty() || data.size() != file.size()
            || (encrypted && !sealAttachment(data, descriptor))) {
        const QString original = m_uploadPathRemap.take(localFilePath);
        if (!original.isEmpty()) QFile::remove(localFilePath);
        emit uploadFinished(original.isEmpty() ? localFilePath : original, QString(), QString(), false, QVariantMap());
        return;
    }
    const QString mimeType = mimeTypeForFile(localFilePath);
    QString path = "/_matrix/media/r0/upload";
    if (!encrypted) path += "?filename=" + QString::fromLatin1(QUrl::toPercentEncoding(QFileInfo(localFilePath).fileName()));
    QNetworkReply *reply = m_api->apiPostRaw(path, data, encrypted ? QString("application/octet-stream") : mimeType);
    reply->setProperty("fileDescriptor", descriptor);
    m_uploadSourcePath[reply] = localFilePath;
    m_uploadMimeType[reply] = mimeType;
    connect(reply, SIGNAL(finished()), this, SLOT(onUploadFinished()));
}

void MediaManager::onUploadFinished()
{
    QNetworkReply *reply = qobject_cast<QNetworkReply*>(sender());
    if (!reply) return;
    QString localFilePath = m_uploadSourcePath.take(reply);
    QString mimeType = m_uploadMimeType.take(reply);

    bool ok = false;
    QVariant parsed = MatrixApi::parseJson(reply, &ok);
    reply->deleteLater();

    QVariantMap map = parsed.toMap();
    QString mxcUri = map.value("content_uri").toString();

    // uploadAudioAsOgg() uploads a throwaway "<original>.ogg" temp file, not
    // the path the caller actually asked to send -- report the original
    // path instead (so MessageListModel's m_pendingUploads lookup, keyed by
    // what it originally called sendAudio() with, still matches) and clean
    // the temp file up now that it has served its purpose either way.
    QString remapOriginal = m_uploadPathRemap.take(localFilePath);
    if (!remapOriginal.isEmpty()) {
        QFile::remove(localFilePath);
        localFilePath = remapOriginal;
    }

    if (!ok || mxcUri.isEmpty()) {
        emit uploadFinished(localFilePath, QString(), mimeType, false, QVariantMap());
        return;
    }
    emit uploadFinished(localFilePath, mxcUri, mimeType, true, reply->property("fileDescriptor").toMap());
}
