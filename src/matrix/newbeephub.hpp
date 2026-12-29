#pragma once
#include <bb/pim/unified/unified_data_source.h>
#include <QDir>
#include <QSettings>
#include <QDateTime>
#include <QRegExp>
// The UI and the service serialize ownership via SyncLease. Each process
// uses the synchronous UDS API only on its own event thread.
class NewBeepHub {
    uds_context_t ctx;
    bool ready;
    enum { Account=0x4e424550 };
    static QString file(){return QDir::homePath()+"/newbeep-hub.ini";}
public:
    NewBeepHub():ctx(0),ready(false){}
    ~NewBeepHub(){if(ctx)uds_close(&ctx);}
    bool available()const{return ready;}
    static QString room(const QString &data){
        QRegExp id("nb_[a-f0-9]{40}");
        if(id.indexIn(data)<0)return QString();
        return QSettings(file(),QSettings::IniFormat).value("items/"+id.cap(0)).toString();
    }
    bool open(const QString &owner){
        if(ready)return true;
        if(!ctx&&uds_init(&ctx,false)!=0){ctx=0;return false;}
        QDir home(QDir::homePath());home.cdUp();
        QByteArray path=("/apps/"+home.dirName()+"/public/").toUtf8();
        if(uds_register_client(ctx,"newbeep_hub","",path.constData())!=0){
            uds_close(&ctx);ctx=0;return false;
        }
        QSettings prefs(file(),QSettings::IniFormat);
        if(prefs.value("owner").toString()!=owner||uds_get_service_status(ctx)==UDS_REGISTRATION_NEW){
            if(prefs.contains("owner"))uds_account_removed(ctx,Account);
            prefs.clear();
        }
        uds_account_data_t *a=uds_account_data_create();
        if(!a)return false;
        uds_account_data_set_id(a,Account);
        uds_account_data_set_name(a,"NewBeep");
        uds_account_data_set_description(a,"Beeper chats");
        uds_account_data_set_icon(a,"hub-account.png");
        uds_account_data_set_target_name(a,"it.bbport.client.notification");
        uds_account_data_set_supports_compose(a,false);
        uds_account_data_set_type(a,UDS_ACCOUNT_TYPE_IM);
        ready=uds_account_added(ctx,a)==0||uds_account_updated(ctx,a)==0;
        uds_account_data_destroy(a);
        if(ready)prefs.setValue("owner",owner);
        return ready;
    }
    void reset(){
        if(ready)uds_account_removed(ctx,Account);
        ready=false;
        if(ctx){uds_close(&ctx);ctx=0;}
        QSettings(file(),QSettings::IniFormat).clear();
    }
    void remove(const QString &digest){
        if(!ready)return;
        QByteArray id="nb_"+digest.toLatin1();
        QSettings prefs(file(),QSettings::IniFormat);
        QString key="items/"+QString::fromLatin1(id);
        if(prefs.contains(key)&&uds_item_removed(ctx,Account,id.data())==0)prefs.remove(key);
    }
    bool publish(const QString &digest,const QString &roomId,const QString &title,const QString &body){
        if(!ready)return false;
        QByteArray id="nb_"+digest.toLatin1(),name=title.toUtf8(),message=body.toUtf8();
        QSettings prefs(file(),QSettings::IniFormat);
        QString key="items/"+QString::fromLatin1(id);
        bool existing=prefs.contains(key);
        uds_inbox_item_data_t *item=uds_inbox_item_data_create();
        if(!item)return false;
        uds_inbox_item_data_set_account_id(item,Account);
        uds_inbox_item_data_set_source_id(item,id.data());
        uds_inbox_item_data_set_user_data(item,id.constData());
        uds_inbox_item_data_set_name(item,name.constData());
        uds_inbox_item_data_set_description(item,message.constData());
        uds_inbox_item_data_set_icon(item,"hub-unread.png");
        uds_inbox_item_data_set_mime_type(item,"application/vnd.newbeep.chat");
        uds_inbox_item_data_set_unread_count(item,1);
        uds_inbox_item_data_set_total_count(item,1);
        uds_inbox_item_data_set_timestamp(item,QDateTime::currentMSecsSinceEpoch());
        uds_inbox_item_data_set_context_state(item,1);
        // Notification::HubOff supplies one banner, the selected chirp and LED.
        uds_inbox_item_data_set_notification_state(item,false);
        int rc=existing?uds_item_updated(ctx,item):uds_item_added(ctx,item);
        if(rc)rc=existing?uds_item_added(ctx,item):uds_item_updated(ctx,item);
        uds_inbox_item_data_destroy(item);
        if(!rc)prefs.setValue(key,roomId);
        return rc==0;
    }
};
