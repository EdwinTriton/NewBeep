#pragma once
#include <QString>
#include <QList>
#include <QByteArray>
namespace TripShare {
inline bool parse(QByteArray data,bool route,qint64 &arrival,QString &link){
    if(data.size()>100)return false;
    const QList<QByteArray> fields=data.split('|');
    if(fields.size()!=(route?6:1)||fields.first().size()!=10)return false;
    for(int i=0;i<10;++i)if(fields.first().at(i)<'0'||fields.first().at(i)>'9')return false;
    arrival=fields.first().toLongLong()*1000;link.clear();
    if(!route)return true;
    if(fields.at(1)!="walking"&&fields.at(1)!="transit")return false;
    QString coords[4];
    for(int i=0;i<4;++i){
        bool ok=false;
        double d=fields.at(i+2).toDouble(&ok),limit=i%2?180.:85.;
        if(!ok||!(d>=-limit&&d<=limit))return false;
        coords[i]=QString::number(d,'f',5);
    }
    link=QString("https://www.google.com/maps/dir/?api=1&origin=")+coords[0]+"%2C"+coords[1]+
         "&destination="+coords[2]+"%2C"+coords[3]+"&travelmode="+QString::fromLatin1(fields.at(1).constData());
    return true;
}
inline QString draft(qint64 arrival,qint64 now,const QString &link){
    if(arrival<=now)return QString();
    qint64 minutes=(arrival-now+59999)/60000;
    QString text="ETA ";
    if(minutes>=60)text+=QString::number(minutes/60)+" h";
    if(minutes%60)text+=(minutes>=60?QString(" "):QString())+QString::number(minutes%60)+" min";
    if(!link.isEmpty())text+="\n"+link;
    return text;
}
}
