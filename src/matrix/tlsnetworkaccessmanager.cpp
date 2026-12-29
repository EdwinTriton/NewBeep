#include "tlsnetworkaccessmanager.hpp"

#ifdef BBPORT_HAVE_NATIVE_TLS

#include "tlsnetworkreply.hpp"
#include "bbportlog.hpp"

#include <QUrl>
#include <QNetworkRequest>

namespace {
// Not tuned beyond "clearly bigger than one, clearly smaller than the
// hundreds seen in the crash log" -- see conversation. Room to revisit if it
// turns out to be too conservative for e.g. a media-heavy room opening.
const int kMaxConcurrentTlsRequests = 6;
}

TlsNetworkAccessManager::TlsNetworkAccessManager(QObject *parent) :
        QNetworkAccessManager(parent),
        m_activeCount(0)
{
}

QNetworkReply* TlsNetworkAccessManager::createRequest(Operation op, const QNetworkRequest &request,
                                                       QIODevice *outgoingData)
{
    if (request.url().scheme().compare("https", Qt::CaseInsensitive) != 0) {
        return QNetworkAccessManager::createRequest(op, request, outgoingData);
    }

    QByteArray body;
    if (outgoingData) {
        body = outgoingData->readAll();
    }
    TlsNetworkReply *reply = new TlsNetworkReply(op, request, body, this);
    connect(reply, SIGNAL(finished()), this, SLOT(onManagedReplyFinished()));

    // SyncEngine already keeps at most one /sync in flight at a time (see
    // its m_currentReply) -- queuing it behind a burst of secondary
    // requests (avatar thumbnails, room-key forwards) would stall the whole
    // sync loop for no benefit, so it always bypasses the cap.
    const QString path = request.url().path();
    bool isSync = path.endsWith("/sync");
    // Reserve capacity for room sends and the key exchange they depend on.
    bool foreground = path.contains("/send/") || path.contains("/upload")
            || path.contains("/joined_members") || path.contains("/keys/query")
            || path.contains("/keys/claim") || path.contains("/sendToDevice/m.room.encrypted/");
    reply->setProperty("interactive", foreground);

    if (isSync || m_activeCount < kMaxConcurrentTlsRequests - (foreground ? 0 : 1)) {
        ++m_activeCount;
        reply->startWorker();
    } else {
        int pos = 0;
        if (foreground) {
            while (pos < m_pending.size() && m_pending.at(pos) &&
                   m_pending.at(pos)->property("interactive").toBool()) ++pos;
            m_pending.insert(pos, reply);
        } else m_pending.append(reply);
        // General runtime instrumentation (see conversation): the cap only
        // ever bites when this fires, so seeing how deep the queue gets
        // during real usage is what tells us whether kMaxConcurrentTlsRequests
        // is actually a bottleneck (e.g. media-heavy rooms loading slowly)
        // or comfortably sized.
        bbportLog(QString("[BBport:tls] queued (cap reached) %1 pending=%2 active=%3")
                      .arg(request.url().toString()).arg(m_pending.size()).arg(m_activeCount));
    }
    return reply;
}

void TlsNetworkAccessManager::onManagedReplyFinished()
{
    TlsNetworkReply *reply = qobject_cast<TlsNetworkReply*>(sender());
    if (reply && m_pending.removeOne(reply)) {
        // Was aborted while still queued (never actually started, so never
        // held one of the active slots) -- nothing to free.
        return;
    }
    if (m_activeCount > 0) --m_activeCount;
    dispatchQueued();
}

void TlsNetworkAccessManager::dispatchQueued()
{
    while (!m_pending.isEmpty() && m_activeCount < kMaxConcurrentTlsRequests) {
        if (m_activeCount >= kMaxConcurrentTlsRequests - 1 && m_pending.first()
                && !m_pending.first()->property("interactive").toBool()) break;
        QPointer<TlsNetworkReply> next = m_pending.takeFirst();
        if (!next) continue; // destroyed while queued -- see m_pending's comment
        ++m_activeCount;
        next->startWorker();
    }
}

#endif /* BBPORT_HAVE_NATIVE_TLS */
