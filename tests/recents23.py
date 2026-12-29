from pathlib import Path
import subprocess
code=Path("src/matrix/messagelistmodel.cpp").read_text("utf8")
methods=code[code.index("void MessageListModel::rememberEmoji"):code.index("QString MessageListModel::roomId()")]
stub="""
#include <QSettings>
#include <QStringList>
#include <cassert>
namespace Tapes {QString file(){return "build/test-recent23.ini";}}
int writes=0;
struct QTimer {static void singleShot(int,void*,const char*){writes++;}};
struct MessageListModel {
 QStringList m_recentEmoji;
 bool m_recentsDirty=false;
 void rememberEmoji(const QString&);
 void saveRecents();
};
"""
test="""
int main(){
 MessageListModel m;
 for(int i=0;i<12;++i)m.rememberEmoji(QString::number(i));
 m.rememberEmoji("7");m.rememberEmoji("7");
 assert(m.m_recentEmoji.size()==8 && m.m_recentEmoji[0]=="7" && m.m_recentEmoji[1]=="11");
 QString symbol=QString::fromUtf8("🫶🏽");
 m.rememberEmoji(symbol);
 assert(writes==1);
 m.saveRecents();
 assert(QSettings(Tapes::file(),QSettings::IniFormat).value("chat/recents").toStringList()==m.m_recentEmoji);
 m.rememberEmoji(symbol);assert(!m.m_recentsDirty);
 puts("PASS eight recent, move-to-front, deduplication, delayed write and Unicode persistence");
}
"""
Path("build/recents23.cpp").write_text(stub+methods+test,encoding='utf8')
qt="C:/Qt/6.10.1/mingw_64"
subprocess.check_call(["g++","-std=c++17","-I"+qt+"/include","-I"+qt+"/include/QtCore","build/recents23.cpp","-L"+qt+"/lib","-lQt6Core","-o","build/recents23.exe"])
subprocess.check_call(["build/recents23.exe"])
