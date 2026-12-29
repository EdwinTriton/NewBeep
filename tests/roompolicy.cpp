#include "roompolicy.hpp"
#include <cassert>
#include <cstdio>

int main()
{
    using namespace RoomPolicy;
    QVariantMap types, content, policy, meta, unread;
    assert(voiceType(types) == "audio/mp4");
    types["audio/ogg"] = 2;
    assert(voiceType(types) == "audio/ogg");
    types["audio/mp4"] = 2;
    assert(voiceType(types) == "audio/mp4");
    types["audio/mp4"] = -2;
    types["audio/ogg"] = -2;
    assert(voiceType(types).isEmpty());
    markRecording(content, 2450);
    assert(content.contains("org.matrix.msc3245.voice"));
    assert(!content.contains("org.matrix.msc3245.voice_message"));
    assert(content.value("org.matrix.msc1767.audio").toMap().value("duration").toInt() == 2450);
    assert(!expired(100, 99, 99, policy));
    assert(expired(100, 99, 100, policy));
    assert(expired(604800001, 1, 0, policy));
    policy["rotation_period_msgs"] = 2;
    policy["rotation_period_ms"] = 100;
    assert(!expired(99, 0, 1, policy));
    assert(expired(100, 0, 1, policy));
    assert(expired(99, 0, 2, policy));
    assert(expired(1, 2, 0, policy));
    QVariantMap failure;
    failure["message"] = "Your client used an outdated encryption session";
    failure["status"] = "FAIL_PERMANENT";
    assert(keyFailure(failure));
    failure["status"] = "SUCCESS";
    assert(!keyFailure(failure));
    preview(meta, 123, "self", "fair enough");
    preview(meta, 119, "friend", "old");
    assert(meta["lastBody"] == "fair enough");
    meta["latestEvent"] = "$reaction";
    unread["notification_count"] = 1;
    applyUnread(meta, unread);
    assert(!acknowledge(meta, "$fair-enough"));
    assert(meta["unreadCount"].toInt() == 1);
    assert(acknowledge(meta, "$reaction"));
    applyUnread(meta, unread);
    assert(meta["unreadCount"].toInt() == 0);
    meta["latestEvent"] = "$new";
    applyUnread(meta, unread);
    assert(!acknowledge(meta, "$reaction"));
    assert(meta["unreadCount"].toInt() == 1);
    QVariantMap users;
    users["@abc:example.org"] = "Friend";
    meta["senderNames"] = users;
    assert(aliases(meta).contains("abc") && aliases(meta).contains("Friend"));
    puts("PASS: voice formats and metadata, rotation limits, key rejection, recency, reaction receipts, aliases");
}
