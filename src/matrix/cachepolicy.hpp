#ifndef NEWBEEP_CACHEPOLICY_HPP
#define NEWBEEP_CACHEPOLICY_HPP
#include <QDateTime>
#include <QDirIterator>
#include <QFile>
#include <QHash>
#include <QVector>
#include <algorithm>

namespace CachePolicy {
inline bool digest(const QString &name, int start)
{
    if (name.size() < start + 32) return false;
    for (int i = start; i < start + 32; ++i) {
        const ushort c = name.at(i).unicode();
        if (!(c >= '0' && c <= '9') && !(c >= 'a' && c <= 'f')) return false;
    }
    return true;
}
// Only exact names written by MediaManager. Never recordings or upload inputs.
inline bool owned(const QString &name)
{
    if (!digest(name, 0)) return false;
    if (name.size() == 32 || name.mid(32)==".reel.mp4") return true;
    if (name.size() == 46 && name.endsWith(QLatin1String("_manifest.json"))) return true;
    if (name.mid(32, 4) != QLatin1String("_dl_")) return false;
    int pos = 36;
    while (pos < name.size() && name.at(pos) >= '0' && name.at(pos) <= '9') ++pos;
    if (pos < 38) return false;
    const QString ext = name.mid(pos);
    return ext == ".jpg" || ext == ".png" || ext == ".mp4" || ext == ".heic" || ext == ".dims";
}
inline bool scratch(const QString &name)
{
    if (name.endsWith(".part") && owned(name.left(name.size()-5))) return true;
    if (name.size() == 45 && digest(name, 0) && name.mid(32,7) == ".voice.") return true;
    return name.startsWith("tmp_") && digest(name, 4)
        && (name.mid(36) == "_in" || name.mid(36) == "_out");
}
struct Group {
    qint64 bytes, newest;
    QString id;
    bool drop;
    Group() : bytes(0), newest(0), drop(false) {}
    bool operator<(const Group &other) const {
        return newest == other.newest ? id < other.id : newest < other.newest;
    }
};
inline bool older(const Group *a, const Group *b) { return *a < *b; }
inline qint64 sweep(const QString &path, int mb, bool prune)
{
    if (path.isEmpty() || !QDir(path).isAbsolute() || QFileInfo(path).isSymLink()) return 0;
    const QDir::Filters filter = QDir::Files | QDir::NoSymLinks;
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    const qint64 day = 86400000;
    const qint64 limit = qint64(mb)*1048576;
    QHash<QString, Group> groups;
    qint64 total = 0;
    QDirIterator scan(path, filter);
    while (scan.hasNext()) {
        scan.next();
        const QString name = scan.fileName();
        if (!owned(name)) {
            if (prune && scratch(name) && scan.fileInfo().lastModified().toMSecsSinceEpoch() < now-day)
                QFile::remove(scan.filePath());
            continue;
        }
        const QFileInfo f = scan.fileInfo();
        const qint64 size = f.size();
        if (prune && (!size || !mb) && QFile::remove(f.absoluteFilePath())) continue;
        total += size;
        if (!prune || !mb) continue;
        const QString id = name.left(32);
        Group &group = groups[id];
        group.id = id;
        group.bytes += size;
        group.newest = qMax(group.newest, f.lastModified().toMSecsSinceEpoch());
    }
    if (!prune || !mb) return total;
    // Keep sidecars with their carousel. Sort pointers only when over budget.
    QVector<Group *> order;
    qint64 remaining = total;
    for (QHash<QString,Group>::iterator it=groups.begin(); it!=groups.end(); ++it) {
        if (it->newest < now-30*day) {
            it->drop = true;
            remaining -= it->bytes;
        }
    }
    if (remaining > limit) {
        order.reserve(groups.size());
        for (QHash<QString,Group>::iterator it=groups.begin(); it!=groups.end(); ++it)
            if (!it->drop) order.append(&it.value());
        std::sort(order.begin(), order.end(), older);
        for (int i=0; i<order.size() && remaining>limit; ++i) {
            order[i]->drop = true;
            remaining -= order[i]->bytes;
        }
    }
    if (remaining == total) return total;
    QDirIterator purge(path, filter);
    while (purge.hasNext()) {
        purge.next();
        const QString name = purge.fileName();
        if (!owned(name)) continue;
        const QHash<QString,Group>::const_iterator it = groups.constFind(name.left(32));
        if (it == groups.constEnd() || !it->drop) continue;
        const qint64 size = purge.fileInfo().size();
        if (QFile::remove(purge.filePath())) total -= size;
    }
    return total;
}
}
#endif
