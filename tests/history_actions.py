"""Compile the production reply parser and navigation logic with a memory-only timeline."""
from pathlib import Path
import subprocess as sp
src=Path('src/matrix/messagelistmodel.cpp').read_text('utf8')
parser=src[src.index('static QString stripReplyFallback'):src.index('static bool parseReaction')]
jump=src[src.index('void MessageListModel::jumpCancel'):src.index('void MessageListModel::loadOlderMessages')]
stub="""
#include <QVariant>
#include <QStringList>
#include <cassert>
#include <cstdio>
#define emit
#undef SLOT
#define SLOT(x) ""
struct QTimer {static void singleShot(int,void*,const char*){}};
struct MessageListModel{
    QVariantList list;
    QVariantList *m_model=&list;
    QString m_jumpTarget, m_roomId="chat";
    int m_jumpBudget=0,loads=0,signalsSent=0;
    bool m_loadingHistory=false,m_historyExhausted=false;
    QVariantMap m_jumpResult;
    void loadOlderMessages(){++loads;m_loadingHistory=true;}
    void jumpResultChanged(){++signalsSent;}
    void jumpCancel();
    void jumpToOriginal(const QString&,const QString&);
    void resolveJump();
};
"""
checks=r"""
int main(){
 QVariantMap rel{{"m.relates_to",QVariantMap{{"m.in_reply_to",QVariantMap{{"event_id","id"}}}}}};
 QString body="> quoted\r\n> line\r\n\r\nfirst\nsecond";
 assert(stripReplyFallback(rel,&body)=="id" && body=="first\nsecond");
 body="> actual body\nnext";stripReplyFallback(rel,&body);assert(body=="> actual body\nnext");
 MessageListModel m;
 m.list<<QVariantMap{{"eventId","new"}};
 m.jumpToOriginal("wrong","id");m.resolveJump();assert(!m.loads);
 m.jumpToOriginal("chat","id");m.resolveJump();assert(m.loads==1);
 m.list<<QVariantMap{{"eventId","id"}};
 m.m_loadingHistory=false;m.resolveJump();
 assert(m.signalsSent==1&&m.m_jumpResult["index"].toInt()==1);
 m.jumpToOriginal("chat","gone");
 for(int n=0;n<10;++n){m.m_loadingHistory=false;m.resolveJump();}
 assert(m.loads==6 && m.m_jumpResult["index"].toInt()==-1);
 m.jumpToOriginal("chat","id");m.jumpCancel();m.resolveJump();assert(m.signalsSent==2);
 puts("PASS: text fallback preservation, history jump, wrong room, five-page limit and cancellation");
}
"""
Path("build/history_test.cpp").write_text(stub+parser+jump+checks,encoding="utf8")
qt="C:/Qt/6.10.1/mingw_64"
sp.check_call(["g++","-std=c++17","-I"+qt+"/include","-I"+qt+"/include/QtCore","build/history_test.cpp","-L"+qt+"/lib","-lQt6Core","-o","build/history_test.exe"])
sp.check_call(["build/history_test.exe"])
