#include "../src/matrix/muterules.hpp"
#include <cassert>
#include <cstdio>

int main()
{
    const QString a = "!one:example.org", b = "!two:example.org";
    QVariantMap rule, global, condition;
    rule["rule_id"] = a;
    rule["actions"] = QVariantList();
    global["room"] = QVariantList() << rule;
    assert(MuteRules::rooms(global).contains(a));
    assert(!MuteRules::rooms(global).contains(b));
    rule["enabled"] = false;
    global["room"] = QVariantList() << rule;
    assert(MuteRules::rooms(global).isEmpty());
    rule["enabled"] = true;
    rule["actions"] = QVariantList() << "notify";
    global["room"] = QVariantList() << rule;
    assert(MuteRules::rooms(global).isEmpty());
    condition["kind"] = "event_match";
    condition["key"] = "room_id";
    condition["pattern"] = a;
    rule["conditions"] = QVariantList() << condition;
    rule["actions"] = QVariantList() << "dont_notify";
    global["override"] = QVariantList() << rule;
    assert(MuteRules::rooms(global).contains(a));
    rule["conditions"] = QVariantList() << condition << condition;
    global["override"] = QVariantList() << rule;
    assert(MuteRules::rooms(global).isEmpty());
    condition["kind"] = "event_property_is";
    condition["value"] = b;
    rule["conditions"] = QVariantList() << condition;
    global["override"] = QVariantList() << rule;
    assert(MuteRules::rooms(global).contains(b));
    assert(!MuteRules::rooms(global).contains(a));
    global.clear();
    assert(MuteRules::rooms(global).isEmpty());
    puts("PASS: empty actions, disabled, notify, overrides, scoped conditions, room isolation, unmute");
}
