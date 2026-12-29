#pragma once
#include <QFile>
#include <QtCore/qendian.h>
// Skip payloads using box sizes. Inspect only a bounded movie header.
inline bool mp4Video(const QString &path,bool wantAvc){
    QFile file(path);
    if(!file.open(QIODevice::ReadOnly)||file.size()<32)return false;
    bool movie=false,media=false;
    for(int count=0;count<128&&!file.atEnd();++count){
        qint64 pos=file.pos();
        QByteArray h=file.read(8);
        if(h.size()!=8)return false;
        qint64 n=qFromBigEndian<quint32>((const uchar*)h.constData());
        QByteArray tag=h.mid(4);
        if(!pos&&tag!="ftyp")return false;
        if(n==1){
            QByteArray wide=file.read(8);
            if(wide.size()!=8)return false;
            n=qFromBigEndian<quint64>((const uchar*)wide.constData());
        }else if(!n)n=file.size()-pos;
        if(n<file.pos()-pos||n>file.size()-pos)return false;
        if(tag=="mdat"&&n>16)media=true;
        if(tag=="moov"){
            QByteArray meta=file.read(qMin<qint64>(pos+n-file.pos(),524288));
            movie=meta.contains("vide")&&(!wantAvc||(meta.contains("avc1")&&meta.contains("avcC")&&
                (!meta.contains("soun")||meta.contains("mp4a"))));
        }
        if(movie&&media)return true;
        if(!file.seek(pos+n))return false;
    }
    return false;
}
