#pragma once
#include <QFile>
#include <QDir>
#include <fcntl.h>
#include <errno.h>
#include <unistd.h>
// Process lifetime ownership. The kernel releases this on normal exit and crashes.
class SyncLease {
    int fd;
public:
    SyncLease():fd(-1){}
    ~SyncLease(){if(fd>=0)::close(fd);}
    bool take(bool foreground=false){
        if(fd<0)fd=::open(QFile::encodeName(QDir::homePath()+"/matrix-sync.lock").constData(),O_CREAT|O_RDWR,0600);
        if(fd<0)return foreground;
        struct flock lock={};
        lock.l_type=F_WRLCK;lock.l_whence=SEEK_SET;
        if(::fcntl(fd,F_SETLK,&lock)==0)return true;
        return foreground&&errno!=EAGAIN&&errno!=EACCES&&errno!=EINTR;
    }
};
