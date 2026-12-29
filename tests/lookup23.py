# Compare the release 22 scan with the release 23 lookup, with the send stub identical.
from pathlib import Path
import subprocess as sp
old='void MessageListModel::reactTo(const QString &room,const QString &event,const QString &key)\r\n{\r\n    if(room.isEmpty() || room!=m_roomId || event.isEmpty() || key.isEmpty() || key.size()>32) return;\r\n    for(int i=0;i<m_model->size();++i){\r\n        const QVariantMap item=m_model->value(i).toMap();\r\n        if(item.value("eventId").toString()!=event) continue;\r\n        if(!item.value("isRedacted").toBool()) sendReaction(event,key);\r\n        return;\r\n    }\r\n}\r\n\r\n'
src=Path('src/matrix/messagelistmodel.cpp').read_text('utf8')
new=src[src.index('void MessageListModel::reactTo('):src.index('void MessageListModel::sendReaction(')]
code=r"""
#include <QHash>
#include <QVariant>
#include <QElapsedTimer>
#include <algorithm>
#include <cstdio>
#include <cassert>
struct MessageRowActions {bool redacted=false;};
struct MessageListModel {
 QHash<QString,MessageRowActions*> m_rowActions;
 QVariantList rows,*m_model=&rows;
 QString m_roomId="room";
 int sent=0;
 void sendReaction(const QString&,const QString&){++sent;}
 void reactTo(const QString&,const QString&,const QString&);
 void previous(const QString&,const QString&,const QString&);
};
"""+old.replace("::reactTo(","::previous(")+new+r"""
int main(){
 MessageListModel m;
 MessageRowActions action;
 QVector<QString> ids;
 for(int i=0;i<300;i++){
   QString id="$event-"+QString::number(i);
   QVariantMap row;row.insert("eventId",id);row.insert("body","Hello");
   m.rows.append(row);m.m_rowActions.insert(id,&action);ids.append(id);
 }
 QString room="room",key="ok";
 for(int index:{0,9,49,149,299}){
  int n=std::max(2000,100000/(index+1));
  double old[5],now[5];QElapsedTimer t;
  for(int r=0;r<5;r++){
   m.sent=0;
   for(int phase=0;phase<2;phase++){
     t.start();
     if((phase+r)%2==0){
       for(int i=0;i<n;++i)m.previous(room,ids.at(index),key);
       old[r]=double(t.nsecsElapsed())/n;
     }else{
       for(int i=0;i<n;++i)m.reactTo(room,ids.at(index),key);
       now[r]=double(t.nsecsElapsed())/n;
     }
   }
   assert(m.sent==2*n);
  }
  std::sort(old,old+5);std::sort(now,now+5);
  printf("row %d: %.1f ns -> %.1f ns, %.2fx\n",index+1,old[2],now[2],old[2]/now[2]);
 }
}
"""
Path('build/lookup23.cpp').write_text(code)
qt='C:/Qt/6.10.1/mingw_64'
sp.check_call(['g++','-O2','-std=c++17','-I'+qt+'/include','-I'+qt+'/include/QtCore','build/lookup23.cpp','-L'+qt+'/lib','-lQt6Core','-o','build/lookup23.exe'])
sp.check_call(['build/lookup23.exe'])
