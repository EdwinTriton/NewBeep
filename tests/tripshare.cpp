#include "tripshare.hpp"
#include <cassert>
#include <cstdio>
int main(){
    QString link;
    qint64 t=0;
    assert(TripShare::parse("1800000000|transit|43.85900|18.43100|43.85600|18.39800",true,t,link));
    assert(t==1800000000000LL);
    assert(link=="https://www.google.com/maps/dir/?api=1&origin=43.85900%2C18.43100&destination=43.85600%2C18.39800&travelmode=transit");
    assert(TripShare::draft(t,t-870000,link)=="ETA 15 min\n"+link);
    assert(TripShare::draft(t,t,link).isEmpty());
    assert(TripShare::parse("1800000000|walking|50.1|14.3|50.2|14.5",true,t,link)&&link.endsWith("walking"));
    assert(!TripShare::parse("1800000000|walking|91|14.3|50.2|14.5",true,t,link));
    assert(!TripShare::parse("1800000000|https://example.com|50|14|50|14",true,t,link));
    assert(TripShare::parse("1800000000",false,t,link)&&link.isEmpty());
    assert(TripShare::draft(t,t-3600000,link)=="ETA 1 h");
    assert(TripShare::draft(t,t-3610000,link)=="ETA 1 h 1 min");
    puts("PASS: ETA duration, expiry, endpoint order, modes, no-link and invalid input");
}
