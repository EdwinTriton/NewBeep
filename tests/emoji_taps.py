from pathlib import Path
import subprocess as sp
code=Path("src/matrix/messagelistmodel.cpp").read_text("utf8")
methods=code[code.index("void MessageListModel::setDefaultReaction"):code.index("void MessageListModel::sendReaction(")]
stub="""
#include <QSettings>
#include <QVariant>
#include <cassert>
namespace Tapes { QString file(){return "build/emoji-test.ini";} }
struct Timer {
 bool active=false;
 void stop(){active=false;}
 bool isActive()const{return active;}
 void start(int n){assert(n==310);active=true;}
};
struct MessageRowActions { bool redacted=false; };
struct MessageListModel {
 QHash<QString,MessageRowActions*> m_rowActions;
 QString m_roomId="r",m_defaultReaction="A",m_tapEvent,last;
 int m_mediaTapSerial=0,opened=-1,sends=0;
 QVariantList rows,*m_model=&rows;
 bool m_tapMedia=false;
 Timer t,*m_tapTimer=&t;
 void defaultReactionChanged(){}
 void mediaTapChanged(){opened=mediaTapRow("r");}
 void sendReaction(QString id,QString key){++sends;last=id+key;}
 void setDefaultReaction(const QString&);
 void bubbleTap(const QString&,const QString&,bool);
 void cancelBubbleTap();void finishBubbleTap();
 int mediaTapRow(const QString&)const;
 void reactTo(const QString&,const QString&,const QString&);
};
"""
check="""
int main(){
 MessageListModel m; MessageRowActions rowA,rowB; m.m_rowActions.insert("a",&rowA);m.m_rowActions.insert("b",&rowB);
 QVariantMap a,b;a["eventId"]="a";b["eventId"]="b";m.rows<<a<<b;
 m.bubbleTap("r","a",false);m.finishBubbleTap();assert(m.sends==0&&m.opened==-1);
 m.setDefaultReaction("B");assert(QSettings(Tapes::file(),QSettings::IniFormat).value("chat/defaultReaction").toString()=="B");
 m.bubbleTap("r","a",false);m.bubbleTap("r","a",false);assert(m.last=="aB"&&m.sends==1);
 m.bubbleTap("r","a",true);m.bubbleTap("r","a",true);m.finishBubbleTap();assert(m.sends==2&&m.opened==-1);
 m.bubbleTap("r","b",true);m.rows.prepend(a);m.finishBubbleTap();assert(m.opened==2);
 m.bubbleTap("r","a",false);m.bubbleTap("r","b",false);m.finishBubbleTap();assert(m.sends==2);
 m.bubbleTap("r","a",false);m.cancelBubbleTap();m.bubbleTap("r","a",false);
 m.reactTo("x","a","X");m.reactTo("r","missing","X");rowB.redacted=true;b["isRedacted"]=true;m.rows[2]=b;m.reactTo("r","b","X");
 assert(m.sends==2);puts("PASS compiled tap routing, saved setting, sync reordering, room isolation and cancelled actions");
}
"""
Path("build/emoji_test.cpp").write_text(stub+methods+check,encoding="utf8")
qt="C:/Qt/6.10.1/mingw_64"
sp.check_call(["g++","-std=c++17","-I"+qt+"/include","-I"+qt+"/include/QtCore","build/emoji_test.cpp","-L"+qt+"/lib","-lQt6Core","-o","build/emoji_test.exe"])
sp.check_call(["build/emoji_test.exe"])
