#ifndef BBPORT_SESSIONCACHE_HPP
#define BBPORT_SESSIONCACHE_HPP

#include "matrixapi.hpp"
#include <QCryptographicHash>
#include <QDir>
#include <QTemporaryFile>
#include <cstdio>

// UI and headless share this private directory. No recovery key or access
// token is used as a pickle password. This protects against copying a single
// session file, not against an attacker with access to the whole sandbox.
namespace SessionCache {
inline QString digest(const QByteArray &v)
{
    return QString::fromLatin1(QCryptographicHash::hash(v, QCryptographicHash::Sha1).toHex());
}

inline QString directory(MatrixApi *api)
{
    QByteArray scope = api->homeserver().toUtf8() + '\0' + api->userId().toUtf8()
            + '\0' + api->deviceId().toUtf8();
    return QDir::homePath() + "/bbport_olm/" + digest(scope) + "/";
}

inline QByteArray read(const QString &path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly) || f.size() > 262144) return QByteArray();
    return f.readAll();
}

inline bool write(const QString &path, const QByteArray &bytes, bool replace = true)
{
    QTemporaryFile tmp(path + ".XXXXXX");
    if (bytes.isEmpty() || !tmp.open() || tmp.write(bytes) != bytes.size() || !tmp.flush()) return false;
    tmp.close();
    if (!replace) {
        if (!tmp.rename(path)) return false;
        tmp.setAutoRemove(false);
        return true;
    }
    return ::rename(QFile::encodeName(tmp.fileName()).constData(), QFile::encodeName(path).constData()) == 0;
}

inline QByteArray password(MatrixApi *api, const QString &name)
{
    if (!api->isLoggedIn() || api->userId().isEmpty()) return QByteArray();
    const QString dir = directory(api);
    const QString path = dir + "local.key";
    if (!QFile::exists(path)) {
        QFile random("/dev/urandom");
        if (!QDir().mkpath(dir) || !random.open(QIODevice::ReadOnly)) return QByteArray();
        QByteArray key = random.read(32);
        if (key.size() != 32) return QByteArray();
        write(path, key, false);
    }
    QByteArray key = read(path);
    return key.size() == 32 ? key + name.toUtf8() : QByteArray();
}
}
#endif
