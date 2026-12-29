// Exercise the real demuxer and WAV writer. Only the ARM-only codec is stubbed.
#include "../src/matrix/oggopusdecoder.hpp"
#include <QTemporaryDir>
#include <QFile>
#include <QtCore/qendian.h>
#include <stdint.h>
#include <opus/opus.h>
#include <cassert>
#include <cstdio>
struct OpusDecoder { int channels; };
OpusDecoder *opus_decoder_create(opus_int32 rate,int channels,int *err) {
    assert(rate == 48000); *err = OPUS_OK; return new OpusDecoder{channels};
}
void opus_decoder_destroy(OpusDecoder *d) { delete d; }
int opus_decode(OpusDecoder *d, const unsigned char *, opus_int32 n, opus_int16 *out, int frame, int) {
    assert(n==258 && frame>=960);
    for(int i=0; i<960*d->channels; ++i) out[i]=i;
    return 960;
}
static QByteArray page(QByteArray laces, QByteArray body) {
    QByteArray h(27,0); h.replace(0,4,"OggS"); h[26]=char(laces.size()); return h+laces+body;
}
int main() {
    QTemporaryDir tmp;
    assert(tmp.isValid());
    for (int ch=1; ch<=2; ++ch) {
        QString path=tmp.filePath(QString::number(ch));
        QByteArray head(19,0); head.replace(0,8,"OpusHead"); head[9]=char(ch); head[10]=char(120);
        QByteArray audio=page(QByteArray::fromHex("1308ff"),head+"OpusTags"+QByteArray(255,1));
        audio+=page(QByteArray(1,3),QByteArray(3,2));
        for (int i=0;i<500;i++) audio+=page(QByteArray::fromHex("ff03"),QByteArray(258,1));
        assert(OggOpusDecoder::decodeToFile(audio,path));
        QFile f(path); assert(f.open(QIODevice::ReadOnly));
        QByteArray h=f.read(46);
        assert(h.startsWith("RIFF") && h.mid(36,4)=="data");
        const int expected=(501*960-120)*ch*2;
        assert(f.size()==expected+44);
        assert(qFromLittleEndian<quint32>((const uchar*)h.constData()+40)==unsigned(expected));
        assert(qFromLittleEndian<quint16>((const uchar*)h.constData()+44)==120*ch);
        f.close();
        audio.chop(1);
        assert(!OggOpusDecoder::decodeToFile(audio,path));
        assert(QFileInfo(path).size()==expected+44);
    }
    puts("PASS: mono/stereo, split packets, pre-skip, 501 frames, truncated input, atomic output (stub codec)");
}
