#ifndef NEWBEEP_TAPES_HPP
#define NEWBEEP_TAPES_HPP
#include <QDir>
#include <QSettings>
namespace Tapes {
inline QString file() { return QDir::homePath() + "/newbeep-appearance.ini"; }
inline bool original(const QSettings &prefs)
{
    return prefs.value("originalTone", true).toBool();
}
inline QString sound(int id, bool original)
{
    static const char *names[] = {"Attention", "BubbleGum", "SuperShy", "Supernatural", "HypeBoy"};
    if (original || id < 0 || id >= 5) return "NewBeep.wav";
    return QString("NewBeep-%1.wav").arg(names[id]);
}
}
#endif
