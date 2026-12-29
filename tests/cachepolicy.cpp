#include "../src/matrix/tapes.hpp"
#include "../src/matrix/cachepolicy.hpp"
#include <QTemporaryDir>
#include <cassert>
#include <cstdio>

int main()
{
    QTemporaryDir tmp;
    assert(tmp.isValid());
    QDir dir(tmp.path());
    const QString a(32, 'a'), b(32, 'b'), c(32, 'c');
    assert(CachePolicy::owned(a+".reel.mp4"));
    assert(CachePolicy::scratch(a+".reel.mp4.part"));
    assert(!CachePolicy::owned("holiday.reel.mp4"));
    auto write = [&](const QString &name, int days, int bytes) {
        QFile f(dir.filePath(name));
        assert(f.open(QIODevice::WriteOnly));
        assert(f.write(QByteArray(bytes, 'x')) == bytes);
        f.flush();
        assert(f.setFileTime(QDateTime::currentDateTime().addDays(-days), QFileDevice::FileModificationTime));
    };
    QSettings prefs(dir.filePath("test.ini"),QSettings::IniFormat);
    assert(Tapes::original(prefs));
    for (int i=0;i<5;++i) assert(Tapes::sound(i,Tapes::original(prefs))=="NewBeep.wav");
    prefs.setValue("originalTone",false);
    assert(!Tapes::original(prefs) && Tapes::sound(4,false)=="NewBeep-HypeBoy.wav");
    write(a + "_dl_private", 100, 8);
    write("tmp_" + a + "_in", 3, 10);
    write("tmp_" + b + "_out", 0, 10);
    write(a + "_dl_01.png.part", 3, 10);
    write(a + ".voice.AbCd12", 4, 10);
    write(a, 35, 100);
    write(b + "_dl_01.png", 7, 600000);
    write(b + "_manifest.json", 7, 150);
    write(c, 1, 650000);
    write("recording_123_1.m4a", 100, 160);
    write("room_cache.json", 100, 80);
    write(a + ".private", 99, 120);
    assert(CachePolicy::sweep(tmp.path(), 1, false) == 1250250);
    assert(CachePolicy::sweep(tmp.path(), 2, true) == 1250150);
    assert(!dir.exists(a));
    assert(CachePolicy::sweep(tmp.path(), 1, true) == 650000);
    assert(!dir.exists(b + "_dl_01.png") && !dir.exists(b + "_manifest.json") && dir.exists(c));
    assert(CachePolicy::sweep(tmp.path(), 0, true) == 0);
    assert(dir.exists("recording_123_1.m4a") && dir.exists("room_cache.json") && dir.exists(a + ".private"));
    assert(dir.exists(a + "_dl_private") && !dir.exists("tmp_"+a+"_in"));
    assert(dir.exists("tmp_"+b+"_out") && !dir.exists(a+"_dl_01.png.part"));
    assert(!dir.exists(a + ".voice.AbCd12"));
    write(a + "_dl_02.jpg", 80, 90);
    write(a + "_manifest.json", 1, 10);
    assert(CachePolicy::sweep(tmp.path(), 1, true) == 100);
    assert(CachePolicy::sweep(tmp.path(), 0, true) == 0);
    puts("PASS: size, age, cap, groups, old scratch, recordings, private files, original tone and explicit choice");
}
