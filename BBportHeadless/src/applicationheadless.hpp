#ifndef APPLICATIONHEADLESS_HPP_
#define APPLICATIONHEADLESS_HPP_

#include <QObject>

namespace bb {
namespace system {
class InvokeManager;
class InvokeRequest;
}
}

class MatrixApi;
class KeyBackupManager;
class OlmCryptoManager;
class SyncEngine;
class NotificationManager;

#include "synclease.hpp"
#include <QTimer>
// A standby service never loads account state while the foreground owns sync.
class ApplicationHeadless : public QObject
{
    Q_OBJECT
public:
    ApplicationHeadless();
    virtual ~ApplicationHeadless() {}

private slots:
    void checkOwner();
    void onInvoked(const bb::system::InvokeRequest &request);
    void onLoginSucceeded();
    void onLoginFailed(const QString &error);
    void onSingleSyncFinished(bool ok);

private:
    QTimer monitor;
    SyncLease lease;
    bool saver;
    bb::system::InvokeManager *m_invokeManager;
    MatrixApi *m_matrixApi;
    KeyBackupManager *m_keyBackupManager;
    OlmCryptoManager *m_olmCryptoManager;
    SyncEngine *m_syncEngine;
    NotificationManager *m_notificationManager;
};

#endif /* APPLICATIONHEADLESS_HPP_ */
