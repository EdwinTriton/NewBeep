#ifndef NEWBEEP_MUTERULES_HPP
#define NEWBEEP_MUTERULES_HPP
#include <QSet>
#include <QVariantMap>

// Extract only unconditional room decisions, never message-specific rules.
namespace MuteRules {
inline QSet<QString> rooms(const QVariantMap &global)
{
    QSet<QString> muted, decided;
    for (int pass = 0; pass < 3; ++pass) {
        const QVariantList rules = global.value(pass == 0 ? "override" : pass == 1 ? "room" : "underride").toList();
        for (int i_entry=0; i_entry<rules.size(); ++i_entry) {
            const QVariant &entry = rules.at(i_entry);
            const QVariantMap rule = entry.toMap();
            if (!rule.value("enabled", true).toBool() || !rule.contains("actions")) continue;
            QString id;
            if (pass == 1) {
                id = rule.value("rule_id").toString();
            } else {
                const QVariantList conditions = rule.value("conditions").toList();
                if (conditions.size() != 1) continue;
                const QVariantMap c = conditions.first().toMap();
                if (c.value("key").toString() != "room_id") continue;
                if (c.value("kind").toString() == "event_match") id = c.value("pattern").toString();
                if (c.value("kind").toString() == "event_property_is") id = c.value("value").toString();
            }
            if (!id.startsWith("!") || decided.contains(id)) continue;
            const QVariantList actions = rule.value("actions").toList();
            if (actions.contains(QVariant("notify")) || actions.contains(QVariant("coalesce"))) {
                decided.insert(id);
            } else if (actions.isEmpty() || actions.contains(QVariant("dont_notify"))) {
                decided.insert(id);
                muted.insert(id);
            }
        }
    }
    return muted;
}
}
#endif
