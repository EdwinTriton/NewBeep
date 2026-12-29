#ifndef BBPORTLOG_HPP_
#define BBPORTLOG_HPP_
#include <QString>
#include <QDebug>
// Release builds must not export account or media diagnostics to shared storage.
inline void bbportLog(const QString &) {}
#endif
