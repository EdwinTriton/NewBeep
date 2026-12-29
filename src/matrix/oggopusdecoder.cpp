#include "oggopusdecoder.hpp"

// Included before opus.h so opus_types.h's own stdint-detection macro (it
// checks whether <stdint.h> was already processed) takes the exact-width
// typedef path -- matching the C99 build used for the vendored static lib
// (third_party/opus) rather than falling back to its generic "int"/"short"
// guess, which this being a C++ (not C99) translation unit would otherwise
// trigger.
#include <stdint.h>
#include <opus/opus.h>

#include <QVector>
#include <QtCore/qendian.h>

#include <QTemporaryFile>
#include <QFileInfo>
#include <cstring>

namespace {
struct Decoder {
    OpusDecoder *handle;
    Decoder() : handle(0) {}
    ~Decoder() { if (handle) opus_decoder_destroy(handle); }
};
void appendWavHeader(QByteArray *out, int dataSize, int sampleRate, int channels)
{
    int byteRate = sampleRate * channels * 2;
    int blockAlign = channels * 2;
    int riffSize = 36 + dataSize;

    QByteArray header;
    header.reserve(44);
    header.append("RIFF", 4);
    quint32 le;
    le = qToLittleEndian<quint32>(riffSize); header.append((const char*)&le, 4);
    header.append("WAVE", 4);
    header.append("fmt ", 4);
    le = qToLittleEndian<quint32>(16); header.append((const char*)&le, 4);
    quint16 le16;
    le16 = qToLittleEndian<quint16>(1); header.append((const char*)&le16, 2); // PCM
    le16 = qToLittleEndian<quint16>(channels); header.append((const char*)&le16, 2);
    le = qToLittleEndian<quint32>(sampleRate); header.append((const char*)&le, 4);
    le = qToLittleEndian<quint32>(byteRate); header.append((const char*)&le, 4);
    le16 = qToLittleEndian<quint16>(blockAlign); header.append((const char*)&le16, 2);
    le16 = qToLittleEndian<quint16>(16); header.append((const char*)&le16, 2); // bits/sample
    header.append("data", 4);
    le = qToLittleEndian<quint32>(dataSize); header.append((const char*)&le, 4);

    out->prepend(header);
}


}

bool OggOpusDecoder::decodeToFile(const QByteArray &ogg, const QString &path)
{
    if (!ogg.startsWith("OggS")) return false;
    QTemporaryFile out(path + ".voice.XXXXXX");
    if (!out.open() || out.write(QByteArray(44, 0)) != 44) return false;
    const int rate = 48000, frame = 5760;
    Decoder decoder;
    QVector<opus_int16> pcm;
    QByteArray packet;
    int pos = 0, index = 0, skip = 0, channels = 0;
    quint32 serial = 0;
    qint64 written = 0;
    while (pos < ogg.size()) {
        const uchar *page = reinterpret_cast<const uchar *>(ogg.constData() + pos);
        if (ogg.size() - pos < 27 || memcmp(page, "OggS", 4) || page[4] != 0) return false;
        const quint32 id = qFromLittleEndian<quint32>(page + 14);
        if (!pos) serial = id;
        const int entries = page[26];
        pos += 27;
        if (ogg.size() - pos < entries) return false;
        pos += entries;
        for (int i=0; i<entries; ++i) {
            const int len = page[27+i];
            if (ogg.size() - pos < len) return false;
            const char *part = ogg.constData() + pos;
            pos += len;
            if (id != serial) continue;
            // OpusTags may contain album art. Skip its segments without buffering.
            if (index != 1) {
                if (packet.size() > 65536-len) return false;
                packet.append(part, len);
            }
            if (len == 255) continue;
            if (index == 0) {
                if (packet.size()<19 || !packet.startsWith("OpusHead")) return false;
                const uchar *h = reinterpret_cast<const uchar *>(packet.constData());
                channels = h[9];
                if (channels < 1 || channels > 2 || h[18] != 0) return false;
                skip = qFromLittleEndian<quint16>(h + 10);
                int err = 0;
                decoder.handle = opus_decoder_create(rate, channels, &err);
                if (!decoder.handle || err != OPUS_OK) return false;
                pcm.resize(frame * channels);
            } else if (index > 1 && !packet.isEmpty()) {
                const int n = opus_decode(decoder.handle,
                    reinterpret_cast<const unsigned char *>(packet.constData()), packet.size(), pcm.data(), frame, 0);
                if (n > 0) {
                    const int start = qMin(skip, n);
                    skip -= start;
                    const int bytes = (n-start)*channels*2;
                    written += bytes;
                    if (written > 0x7fffffff - 44 || (bytes && out.write(
                            reinterpret_cast<const char *>(pcm.constData()+start*channels), bytes) != bytes)) return false;
                }
            }
            packet.resize(0);
            ++index;
        }
    }
    if (!written || !packet.isEmpty()) return false;
    QByteArray header;
    appendWavHeader(&header, int(written), rate, channels);
    if (!out.seek(0) || out.write(header) != 44 || !out.flush()) return false;
    out.close();
    // QTemporaryFile can retain a native handle after close(). Let Qt
    // release that handle when moving the completed file into place.
    if (QFileInfo(path).exists() && !QFileInfo(path).size()) QFile::remove(path);
    if (!out.rename(path)) return false;
    out.setAutoRemove(false);
    return true;
}
