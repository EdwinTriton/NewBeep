#include "../src/matrix/reelmp4.hpp"
#include <QTemporaryDir>
#include <cassert>
#include <cstdio>
static QByteArray box(QByteArray tag,QByteArray bytes){
    QByteArray header(4,0);qToBigEndian<quint32>(bytes.size()+8,(uchar*)header.data());
    return header+tag+bytes;
}
int main(){
    QTemporaryDir d;QFile f(d.filePath("test.mp4"));
    QByteArray h=box("ftyp","isom"),m=box("mdat",QByteArray(4096,1)),v=box("moov","vide avc1 avcC soun mp4a");
    auto write=[&](QByteArray a){assert(f.open(QIODevice::WriteOnly));f.write(a);f.close();};
    write(h+m+v);assert(mp4Video(f.fileName(),true));
    write(h+v+m);assert(mp4Video(f.fileName(),true));
    write(h+m+box("moov","vide hvc1"));assert(mp4Video(f.fileName(),false)&&!mp4Video(f.fileName(),true));
    write(h+v+m.left(80));assert(!mp4Video(f.fileName(),false));
    write(h+m+box("moov","soun mp4a"));assert(!mp4Video(f.fileName(),false));
    write(QByteArray(512,'x'));assert(!mp4Video(f.fileName(),false));
    puts("PASS: H264, HEVC, metadata at end, truncated, audio-only and invalid MP4");
}
