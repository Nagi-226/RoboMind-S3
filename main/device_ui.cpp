#include "device_ui.h"
#include "whale_display.h"
#include "display_driver.h"
#include "ppm_producer.h"
#include "sdkconfig.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "nvs.h"
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <new>

extern "C" { LV_FONT_DECLARE(robomind_cjk_16); LV_FONT_DECLARE(robomind_ui_12); }
namespace {
portMUX_TYPE ui_mux=portMUX_INITIALIZER_UNLOCKED;
constexpr uint32_t bg=0x11191f,panel=0x1c2730,line=0x32414d,white=0xe6edf1,dim=0x90a1ad,green=0x93d7b1,red=0xff8b7a,accent=0xdcefa4;
uint32_t now_ms(){return static_cast<uint32_t>(esp_timer_get_time()/1000);}
const char* const zh_nav[]={"总览","消息","感知","链路","设备"};
const char* const en_nav[]={"Home","Inbox","PPM","Link","Device"};
const char* const symbols[]={LV_SYMBOL_HOME,LV_SYMBOL_ENVELOPE,LV_SYMBOL_EYE_OPEN,LV_SYMBOL_WIFI,LV_SYMBOL_SETTINGS};
void style(lv_obj_t* obj,uint32_t color){
    lv_obj_set_style_bg_color(obj,lv_color_hex(color),0);lv_obj_set_style_bg_opa(obj,LV_OPA_COVER,0);
    lv_obj_set_style_border_color(obj,lv_color_hex(line),0);lv_obj_set_style_border_width(obj,1,0);
    lv_obj_set_style_radius(obj,4,0);lv_obj_set_style_pad_all(obj,0,0);
    lv_obj_set_style_shadow_width(obj,0,0);lv_obj_clear_flag(obj,LV_OBJ_FLAG_SCROLLABLE);
}
}
struct DeviceUI::State {
    terminal::Message messages[terminal::kInboxMax];
    struct Ack {char id[64];char status[16];} acks[16];
    unsigned count=0,ack_head=0,ack_count=0;
    uint32_t revision=1;
    bool lanchat=false;
    char completed[32][64]{};
    unsigned completed_head=0;
    terminal::Navigation navigation{};
    bool navigation_pending=false,view_ready=false;
    char view[192]{};
};
struct DeviceUI::Cache {
    terminal::Message messages[terminal::kInboxMax];
    unsigned count=0,unread=0;
    bool lanchat=false;
    uint32_t revision=0;
    char display_text[terminal::kTextMax*3+1]{};
};
DeviceUI* DeviceUI::GetInstance(){static DeviceUI instance;return &instance;}
void DeviceUI::Label(lv_obj_t* parent,const char* text,int x,int y,int width,const lv_font_t* font,uint32_t color){
    auto* obj=lv_label_create(parent);lv_obj_set_pos(obj,x,y);lv_obj_set_width(obj,width);
    lv_label_set_text(obj,text);lv_obj_set_style_text_font(obj,font,0);lv_obj_set_style_text_color(obj,lv_color_hex(color),0);
    lv_obj_set_height(obj,font->line_height);
    lv_label_set_long_mode(obj,LV_LABEL_LONG_CLIP);
}
lv_obj_t* DeviceUI::Button(lv_obj_t* parent,const char* text,int x,int y,int width,int height,lv_event_cb_t callback,void* data){
    auto* obj=lv_btn_create(parent);lv_obj_set_pos(obj,x,y);lv_obj_set_size(obj,width,height);style(obj,panel);
    if(text){auto* label=lv_label_create(obj);lv_label_set_text(label,text);lv_obj_set_style_text_font(label,&robomind_ui_12,0);lv_obj_set_style_text_color(label,lv_color_hex(white),0);lv_obj_center(label);}
    if(callback)lv_obj_add_event_cb(obj,callback,LV_EVENT_CLICKED,data);
    return obj;
}
bool DeviceUI::Initialize(){
    state_=static_cast<State*>(heap_caps_malloc(sizeof(State),MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT));
    cache_=static_cast<Cache*>(heap_caps_malloc(sizeof(Cache),MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT));
    if(!state_||!cache_)return false;
    new(state_) State{};new(cache_) Cache{};
    nvs_handle_t settings;
    if(nvs_open("terminal",NVS_READONLY,&settings)==ESP_OK){uint8_t en=0;nvs_get_u8(settings,"english",&en);english_=en!=0;nvs_close(settings);}
    screen_=lv_scr_act();lv_obj_set_style_bg_color(screen_,lv_color_hex(bg),0);lv_obj_set_style_pad_all(screen_,0,0);
    lv_obj_clear_flag(screen_,LV_OBJ_FLAG_SCROLLABLE);
    Label(screen_,"RoboMind / S3",10,6,140,&lv_font_montserrat_12,white);
    header_=lv_label_create(screen_);lv_obj_set_pos(header_,171,6);lv_obj_set_width(header_,144);lv_obj_set_style_text_font(header_,&lv_font_montserrat_12,0);lv_obj_set_style_text_color(header_,lv_color_hex(dim),0);
    page_=lv_obj_create(screen_);lv_obj_set_pos(page_,0,26);lv_obj_set_size(page_,320,166);style(page_,bg);lv_obj_set_style_border_width(page_,0,0);
    for(unsigned i=0;i<5;++i){
        nav_[i]=Button(screen_,nullptr,static_cast<int>(i)*64,192,64,48,[](lv_event_t* e){GetInstance()->Open(static_cast<unsigned>(reinterpret_cast<uintptr_t>(lv_event_get_user_data(e))));},reinterpret_cast<void*>(static_cast<uintptr_t>(i)));
        auto* icon=lv_label_create(nav_[i]);lv_label_set_text(icon,symbols[i]);lv_obj_set_style_text_font(icon,&lv_font_montserrat_14,0);lv_obj_set_style_text_color(icon,lv_color_hex(dim),0);lv_obj_align(icon,LV_ALIGN_CENTER,0,-9);
        nav_label_[i]=lv_label_create(nav_[i]);lv_obj_set_style_text_font(nav_label_[i],&robomind_ui_12,0);lv_obj_align(nav_label_[i],LV_ALIGN_CENTER,0,10);
    }
    popup_=Button(screen_,nullptr,6,143,308,44,[](lv_event_t*){auto* ui=GetInstance();ui->Open(1,ui->cache_->count?ui->cache_->messages[0].id:nullptr);},nullptr);
    lv_obj_set_style_bg_color(popup_,lv_color_hex(0x29372c),0);lv_obj_set_style_border_color(popup_,lv_color_hex(0x7e9962),0);
    popup_text_=lv_label_create(popup_);lv_obj_set_pos(popup_text_,8,3);lv_obj_set_size(popup_text_,290,38);lv_obj_set_style_text_font(popup_text_,&robomind_cjk_16,0);lv_obj_set_style_text_color(popup_text_,lv_color_hex(white),0);lv_label_set_long_mode(popup_text_,LV_LABEL_LONG_CLIP);lv_obj_add_flag(popup_,LV_OBJ_FLAG_HIDDEN);
    whale_=new WhaleDisplay();if(!whale_->Initialize(screen_)){ESP_LOGE("terminal","whale initialization failed");delete whale_;whale_=nullptr;}
    timer_=lv_timer_create([](lv_timer_t*){GetInstance()->Tick();},100,nullptr);
    if(!timer_)return false;
    Tick();
    unsigned missing=0;
    const char* check="设备总览消息感知链路系统未连接已连接未计算疲劳堆内存收到详情检查板端";
    for(uint32_t i=0;check[i];){uint32_t cp=_lv_txt_encoded_next(check,&i);lv_font_glyph_dsc_t glyph{};if(!lv_font_get_glyph_dsc(&robomind_cjk_16,&glyph,cp,0))++missing;}
    ESP_LOGI("terminal","UI ready pages=5 language=%s glyph_missing=%u mailbox_psram=%u",english_?"en":"zh",missing,static_cast<unsigned>(sizeof(State)+sizeof(Cache)));
    if(missing){english_=true;BuildPage();}
    return true;
}
void DeviceUI::AckLocked(const char* id,const char* status){
    // Update an existing ACK instead of filling the ring with duplicate retries.
    for(unsigned i=0;i<state_->ack_count;++i){auto& ack=state_->acks[(state_->ack_head+i)%16];if(!std::strcmp(ack.id,id)){std::snprintf(ack.status,sizeof(ack.status),"%s",status);return;}}
    if(state_->ack_count==16){state_->ack_head=(state_->ack_head+1)%16;--state_->ack_count;}
    auto& ack=state_->acks[(state_->ack_head+state_->ack_count++)%16];std::snprintf(ack.id,sizeof(ack.id),"%s",id);std::snprintf(ack.status,sizeof(ack.status),"%s",status);
}
void DeviceUI::Receive(const terminal::Message& message){
    if(!state_)return;
    portENTER_CRITICAL(&ui_mux);
    for(const auto& completed:state_->completed)if(*completed&&!std::strcmp(completed,message.id)){AckLocked(message.id,"rendered");portEXIT_CRITICAL(&ui_mux);return;}
    for(unsigned i=0;i<state_->count;++i)if(!std::strcmp(state_->messages[i].id,message.id)){AckLocked(message.id,state_->messages[i].rendered?"rendered":"accepted");portEXIT_CRITICAL(&ui_mux);return;}
    if(state_->count==terminal::kInboxMax){
        int remove=-1;for(int i=static_cast<int>(state_->count)-1;i>=0;--i)if(state_->messages[i].read){remove=i;break;}
        if(remove<0){AckLocked(message.id,"rejected");portEXIT_CRITICAL(&ui_mux);return;}
        for(unsigned i=static_cast<unsigned>(remove);i+1<state_->count;++i)state_->messages[i]=state_->messages[i+1];
        --state_->count;
    }
    for(unsigned i=state_->count;i>0;--i)state_->messages[i]=state_->messages[i-1];
    state_->messages[0]=message;state_->messages[0].received_ms=now_ms();++state_->count;++state_->revision;
    AckLocked(message.id,"accepted");portEXIT_CRITICAL(&ui_mux);
    ESP_LOGI("terminal","message accepted id=%s bytes=%u",message.id,static_cast<unsigned>(std::strlen(message.text)));
}
void DeviceUI::SetProject(bool connected){if(!state_)return;portENTER_CRITICAL(&ui_mux);if(state_->lanchat!=connected){state_->lanchat=connected;++state_->revision;}portEXIT_CRITICAL(&ui_mux);}
void DeviceUI::Navigate(const terminal::Navigation& navigation){
    if(!state_)return;
    portENTER_CRITICAL(&ui_mux);state_->navigation=navigation;state_->navigation_pending=true;portEXIT_CRITICAL(&ui_mux);
}
bool DeviceUI::TakeView(char* payload,size_t capacity){
    if(!state_)return false;
    portENTER_CRITICAL(&ui_mux);const bool ready=state_->view_ready;
    if(ready){std::snprintf(payload,capacity,"%s",state_->view);state_->view_ready=false;}
    portEXIT_CRITICAL(&ui_mux);return ready;
}
void DeviceUI::ApplyNavigation(const terminal::Navigation& navigation){
    if(!std::strcmp(control_id_,navigation.id)){view_pending_=true;return;}
    std::snprintf(control_id_,sizeof(control_id_),"%s",navigation.id);
    const char* action=navigation.action;
    if(whale_){
        if(!std::strcmp(action,"immersion")||!std::strcmp(action,"immersion_dragon")){
            whale_->Enter(!std::strcmp(action,"immersion_dragon")?WhaleDisplay::Persona::Dragon:WhaleDisplay::Persona::Whale);
            view_pending_=true;return;
        }
        if(!std::strcmp(action,"immersion_claude")){whale_->Enter(WhaleDisplay::Persona::Claude);view_pending_=true;return;}
        if(!std::strcmp(action,"immersion_nagi")){whale_->Enter(WhaleDisplay::Persona::Nagi);view_pending_=true;return;}
        if(!std::strcmp(action,"terminal")){whale_->Enable(false);view_pending_=true;return;}
        if(!std::strcmp(action,"audio_test")){whale_->Tone();view_pending_=true;return;}
        if(!std::strcmp(action,"stop_speech")){whale_->Stop();view_pending_=true;return;}
        if(!std::strncmp(action,"volume_",7)){whale_->Volume(static_cast<unsigned>(std::atoi(action+7)));view_pending_=true;return;}
        whale_->Enable(false);
    }
    const char* pages[]={"home","inbox","ppm","link","device"};
    for(unsigned i=0;i<5;++i)if(!std::strcmp(action,pages[i])){Open(i);return;}
    if(!std::strcmp(action,"detail")){if(cache_->count)Open(1,cache_->messages[0].id);}
    else if(!std::strcmp(action,"next")||!std::strcmp(action,"previous")){
        for(unsigned i=0;i<cache_->count;++i)if(!std::strcmp(selected_,cache_->messages[i].id)){
            const int next=static_cast<int>(i)+(!std::strcmp(action,"next")?1:-1);
            if(next>=0&&next<static_cast<int>(cache_->count))Open(1,cache_->messages[next].id);
            break;
        }
    }else if(!std::strcmp(action,"read")){
        portENTER_CRITICAL(&ui_mux);
        for(unsigned i=0;i<state_->count;++i)if(!std::strcmp(selected_,state_->messages[i].id)){state_->messages[i].read=true;++state_->revision;}
        portEXIT_CRITICAL(&ui_mux);
    }else if(!std::strcmp(action,"scroll_down")||!std::strcmp(action,"scroll_up")){
        if(detail_scroll_)lv_obj_scroll_by(detail_scroll_,0,!std::strcmp(action,"scroll_down")?-55:55,LV_ANIM_OFF);
    }else if(!std::strcmp(action,"lang_zh")||!std::strcmp(action,"lang_en")){
        english_=!std::strcmp(action,"lang_en");nvs_handle_t settings;
        if(nvs_open("terminal",NVS_READWRITE,&settings)==ESP_OK){nvs_set_u8(settings,"english",english_?1:0);nvs_commit(settings);nvs_close(settings);}
        BuildPage();
    }
    view_pending_=true;
}
bool DeviceUI::TakeAck(char* id,size_t id_size,char* status,size_t status_size){
    if(!state_)return false;
    portENTER_CRITICAL(&ui_mux);
    if(!state_->ack_count){portEXIT_CRITICAL(&ui_mux);return false;}
    auto& ack=state_->acks[state_->ack_head];std::snprintf(id,id_size,"%s",ack.id);std::snprintf(status,status_size,"%s",ack.status);
    state_->ack_head=(state_->ack_head+1)%16;--state_->ack_count;portEXIT_CRITICAL(&ui_mux);return true;
}
void DeviceUI::Open(unsigned page,const char* id){
    page_index_=page;std::snprintf(selected_,sizeof(selected_),"%s",id?id:"");lv_obj_add_flag(popup_,LV_OBJ_FLAG_HIDDEN);popup_until_=0;BuildPage();
}
void DeviceUI::Sanitize(const char* input,char* output,size_t capacity){
    uint32_t index=0;size_t used=0;unsigned missing=0;
    while(input[index]){const uint32_t start=index,cp=_lv_txt_encoded_next(input,&index);lv_font_glyph_dsc_t glyph{};
        const bool supported=cp=='\n'||cp=='\r'||cp=='\t'||lv_font_get_glyph_dsc(&robomind_cjk_16,&glyph,cp,0);
        const size_t n=supported?index-start:3;if(used+n>=capacity)break;
        if(supported)std::memcpy(output+used,input+start,n);else{std::memcpy(output+used,"[?]",3);++missing;}used+=n;
    }
    output[used]=0;if(missing)ESP_LOGW("terminal","unsupported glyphs=%u (original message retained)",missing);
}
void DeviceUI::Tick(){
    const uint32_t now=now_ms();wifi_ap_record_t ap{};const bool wifi=esp_wifi_sta_get_ap_info(&ap)==ESP_OK;
    const auto link=tcp_terminal_stats();lv_label_set_text_fmt(header_,"Wi-Fi%s  PC%s",wifi?"+":"-",link.connected?"+":"-");
    portENTER_CRITICAL(&ui_mux);cache_->count=state_->count;cache_->revision=state_->revision;cache_->lanchat=state_->lanchat;
    for(unsigned i=0;i<state_->count;++i)cache_->messages[i]=state_->messages[i];
    portEXIT_CRITICAL(&ui_mux);
    cache_->unread=0;for(unsigned i=0;i<cache_->count;++i)if(!cache_->messages[i].read)++cache_->unread;
    terminal::Navigation navigation{};bool navigate=false;
    portENTER_CRITICAL(&ui_mux);navigate=state_->navigation_pending;if(navigate){navigation=state_->navigation;state_->navigation_pending=false;}portEXIT_CRITICAL(&ui_mux);
    if(navigate)ApplyNavigation(navigation);
    const bool changed=revision_!=cache_->revision;
    if(changed&&cache_->count&&!cache_->messages[0].rendered){
        ppm_producer_snapshot_t p{};const bool warning=ppm_producer_snapshot(&p)&&p.sem.drowsy_valid==PPM_SEM_VALID_OK&&p.sem.drowsy_level>=2;
        if(!warning){Preview(cache_->messages[0].text,cache_->display_text,sizeof(cache_->display_text));lv_label_set_text(popup_text_,cache_->display_text);lv_obj_clear_flag(popup_,LV_OBJ_FLAG_HIDDEN);popup_until_=now+5000;}
    }
    if(popup_until_&&static_cast<int32_t>(now-popup_until_)>=0){lv_obj_add_flag(popup_,LV_OBJ_FLAG_HIDDEN);popup_until_=0;}
    if(changed||(page_index_!=1&&now-last_update_>=1000)){revision_=cache_->revision;last_update_=now;BuildPage();}
}
void DeviceUI::BuildPage(){
    const int scroll=detail_scroll_?lv_obj_get_scroll_y(detail_scroll_):0;detail_scroll_=nullptr;lv_obj_clean(page_);visible_count_=0;
    for(unsigned i=0;i<5;++i){lv_label_set_text(nav_label_[i],english_?en_nav[i]:zh_nav[i]);lv_obj_set_style_text_color(nav_label_[i],lv_color_hex(i==page_index_?accent:dim),0);lv_obj_set_style_bg_color(nav_[i],lv_color_hex(i==page_index_?0x253128:0x141e26),0);}
    if(cache_->unread)lv_obj_set_style_text_color(nav_label_[1],lv_color_hex(0xf6c16a),0);
    ppm_producer_snapshot_t ppm{};const bool sample=ppm_producer_snapshot(&ppm);
    const bool valid=sample&&ppm.sem.drowsy_valid==PPM_SEM_VALID_OK;
    const bool warn=valid&&ppm.sem.drowsy_level>=2;
    const char* result=valid?(ppm.sem.drowsy_level?Text("疲劳告警","Fatigue alert"):Text("正常","Normal")):(sample&&ppm.sem.drowsy_valid==PPM_SEM_VALID_INVALID?Text("结果不可信","Unreliable"):Text("未计算","No result"));
    const uint32_t result_color=warn?red:valid?green:dim;
    if(warn)lv_obj_set_style_text_color(nav_label_[2],lv_color_hex(red),0);
    char buffer[128];
    auto title=[&](const char* text){Label(page_,text,10,7,300,&robomind_cjk_16,white);};
    auto row=[&](const char* text,int y){Label(page_,text,10,y,300,&robomind_ui_12,dim);};
    auto visible=[&](const char* id){
        for(unsigned i=0;i<cache_->count;++i)if(!std::strcmp(cache_->messages[i].id,id)&&cache_->messages[i].rendered)return;
        if(visible_count_<2)std::snprintf(visible_[visible_count_++],64,"%s",id);
    };
    if(page_index_==0){
        title(Text("设备总览","Device overview"));
        auto* p=Button(page_,nullptr,10,34,147,96,[](lv_event_t*){GetInstance()->Open(2);},nullptr);
        Label(p,"PPM",8,7,130,&robomind_ui_12,dim);Label(p,result,8,30,130,&robomind_cjk_16,result_color);
        Label(p,valid?Text("结果有效","Valid result"):Text("等待有效结果","Waiting for result"),8,69,130,&robomind_ui_12,dim);
        auto* m=Button(page_,nullptr,163,34,147,96,[](lv_event_t*){GetInstance()->Open(1);},nullptr);
        std::snprintf(buffer,sizeof(buffer),"LanChat / %u",cache_->unread);Label(m,buffer,8,7,130,&robomind_ui_12,dim);
        if(cache_->count){Preview(cache_->messages[0].text,cache_->display_text,sizeof(cache_->display_text));Label(m,cache_->display_text,8,29,130,&robomind_cjk_16,white);visible(cache_->messages[0].id);}
        else Label(m,Text("等待消息","No messages"),8,34,130,&robomind_cjk_16,dim);
        std::snprintf(buffer,sizeof(buffer),"Heap %.1f KB      %02lu:%02lu:%02lu",heap_caps_get_free_size(MALLOC_CAP_INTERNAL)/1024.0,
            static_cast<unsigned long>(now_ms()/3600000),static_cast<unsigned long>(now_ms()/60000%60),static_cast<unsigned long>(now_ms()/1000%60));row(buffer,144);
    }else if(page_index_==1){
        if(*selected_){
            unsigned selected=cache_->count;for(unsigned i=0;i<cache_->count;++i)if(!std::strcmp(selected_,cache_->messages[i].id))selected=i;
            if(selected==cache_->count){*selected_=0;BuildPage();return;}
            auto& m=cache_->messages[selected];std::snprintf(buffer,sizeof(buffer),"%s / %s / %s",m.sender,m.origin,m.time);
            Preview(buffer,cache_->display_text,sizeof(cache_->display_text));Label(page_,cache_->display_text,10,2,300,&robomind_cjk_16,dim);
            detail_scroll_=lv_obj_create(page_);lv_obj_set_pos(detail_scroll_,10,25);lv_obj_set_size(detail_scroll_,300,80);style(detail_scroll_,bg);lv_obj_add_flag(detail_scroll_,LV_OBJ_FLAG_SCROLLABLE);lv_obj_set_scroll_dir(detail_scroll_,LV_DIR_VER);lv_obj_set_style_border_width(detail_scroll_,0,0);
            Sanitize(m.text,cache_->display_text,sizeof(cache_->display_text));auto* text=lv_label_create(detail_scroll_);lv_obj_set_width(text,292);lv_obj_set_style_text_font(text,&robomind_cjk_16,0);lv_obj_set_style_text_color(text,lv_color_hex(white),0);lv_label_set_long_mode(text,LV_LABEL_LONG_WRAP);lv_label_set_text(text,cache_->display_text);lv_obj_scroll_to_y(detail_scroll_,scroll,LV_ANIM_OFF);visible(m.id);
            Button(page_,Text("返回","Back"),10,112,92,44,[](lv_event_t*){GetInstance()->Open(1);},nullptr);
            Button(page_,m.read?Text("本地已读","Read locally"):Text("标为已读","Mark read"),110,112,100,44,[](lv_event_t*){auto* ui=GetInstance();portENTER_CRITICAL(&ui_mux);for(unsigned i=0;i<ui->state_->count;++i)if(!std::strcmp(ui->state_->messages[i].id,ui->selected_)){ui->state_->messages[i].read=true;++ui->state_->revision;}portEXIT_CRITICAL(&ui_mux);},nullptr);
            auto* next=Button(page_,Text("下一条","Next"),218,112,92,44,[](lv_event_t*){auto* ui=GetInstance();for(unsigned i=0;i+1<ui->cache_->count;++i)if(!std::strcmp(ui->cache_->messages[i].id,ui->selected_)){char id[64];std::snprintf(id,sizeof(id),"%s",ui->cache_->messages[i+1].id);ui->Open(1,id);break;}},nullptr);
            if(selected+1==cache_->count)lv_obj_add_state(next,LV_STATE_DISABLED);
        }else{
            title(Text("收件箱","Inbox"));std::snprintf(buffer,sizeof(buffer),"%u %s",cache_->unread,Text("未读","unread"));Label(page_,buffer,220,10,90,&robomind_ui_12,dim);
            if(!cache_->count){row(cache_->lanchat?Text("暂无消息，等待本机下发","No messages / send from PC"):Text("LanChat 未接入","LanChat not connected"),70);}
            for(unsigned i=0;i<cache_->count&&i<2;++i){auto& m=cache_->messages[i];auto* item=Button(page_,nullptr,10,34+static_cast<int>(i)*54,300,50,[](lv_event_t* e){auto* ui=GetInstance();const auto idx=static_cast<unsigned>(reinterpret_cast<uintptr_t>(lv_event_get_user_data(e)));if(idx<ui->cache_->count)ui->Open(1,ui->cache_->messages[idx].id);},reinterpret_cast<void*>(static_cast<uintptr_t>(i)));
                std::snprintf(buffer,sizeof(buffer),"%s%s / %s",m.read?"":"* ",m.sender,m.time);
                Preview(buffer,cache_->display_text,sizeof(cache_->display_text));Label(item,cache_->display_text,7,3,285,&robomind_cjk_16,white);
                Preview(m.text,cache_->display_text,sizeof(cache_->display_text));Label(item,cache_->display_text,7,24,285,&robomind_cjk_16,dim);visible(m.id);
            }
            std::snprintf(buffer,sizeof(buffer),"%s %u / %s",Text("消息","Messages"),cache_->count,tcp_terminal_stats().connected?Text("在线","Online"):Text("离线保留","Offline / retained"));row(buffer,147);
        }
    }else if(page_index_==2){
        title(Text("PPM / 感知","PPM / perception"));auto* card=lv_obj_create(page_);lv_obj_set_pos(card,10,33);lv_obj_set_size(card,300,56);style(card,warn?0x352b2d:panel);
        Label(card,result,8,5,280,&robomind_cjk_16,result_color);Label(card,valid?Text("结果有效","Valid result"):Text("不据此判断疲劳","No valid fatigue decision"),8,34,280,&robomind_ui_12,dim);
        std::snprintf(buffer,sizeof(buffer),"%s: %s",Text("有效性","Validity"),valid?"OK":sample&&ppm.sem.drowsy_valid==PPM_SEM_VALID_INVALID?"INVALID":"NONE");row(buffer,100);
        const char* eye=sample&&ppm.sem.eye_valid==PPM_SEM_VALID_OK?(ppm.sem.eye_state==0?Text("睁眼","Open"):ppm.sem.eye_state==1?Text("闭眼","Closed"):Text("不确定","Uncertain")):Text("未计算","N/A");
        std::snprintf(buffer,sizeof(buffer),"%s: %s",Text("眼睛","Eyes"),eye);row(buffer,120);
        std::snprintf(buffer,sizeof(buffer),"%s: %s / 0x%02X",Text("降级","Degrade"),sample?"flags":"N/A",sample?ppm.sem.degrade:0);row(buffer,140);
    }else if(page_index_==3){
        const auto link=tcp_terminal_stats();title(Text("VVOS / 链路","VVOS / link"));
        std::snprintf(buffer,sizeof(buffer),"PC: %s",link.connected?Text("已连接","Connected"):Text("等待重连","Waiting to reconnect"));row(buffer,39);
#if CONFIG_ROBOMIND_TCP_CLIENT_ENABLED
        std::snprintf(buffer,sizeof(buffer),"%s:%d",CONFIG_ROBOMIND_TCP_CLIENT_HOST,CONFIG_ROBOMIND_TCP_CLIENT_PORT);row(buffer,62);
#else
        row(Text("PC 连接未配置","PC link disabled"),62);
#endif
        std::snprintf(buffer,sizeof(buffer),"TX %lu    RX %lu",static_cast<unsigned long>(link.tx),static_cast<unsigned long>(link.rx));row(buffer,85);
        std::snprintf(buffer,sizeof(buffer),"LanChat: %s",cache_->lanchat&&link.connected?Text("已接入","Connected"):Text("未接入","Not connected"));row(buffer,108);
        std::snprintf(buffer,sizeof(buffer),"IP / %s",Text("同一局域网","Same local network"));row(buffer,135);
    }else{
        title(Text("设备 / 系统","Device / system"));
        std::snprintf(buffer,sizeof(buffer),"Heap: %.1f KB / min %.1f",heap_caps_get_free_size(MALLOC_CAP_INTERNAL)/1024.0,heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL)/1024.0);row(buffer,38);
        std::snprintf(buffer,sizeof(buffer),"PSRAM: %.2f MB free",heap_caps_get_free_size(MALLOC_CAP_SPIRAM)/1048576.0);row(buffer,61);
        row(Text("ZAO_MINI: 未接入","ZAO_MINI: not integrated"),84);
        row("LVGL / PPM / TCP",118);
        Button(page_,english_?"中文":"English",210,108,100,44,[](lv_event_t*){auto* ui=GetInstance();ui->english_=!ui->english_;nvs_handle_t settings;if(nvs_open("terminal",NVS_READWRITE,&settings)==ESP_OK){nvs_set_u8(settings,"english",ui->english_?1:0);nvs_commit(settings);nvs_close(settings);}ui->BuildPage();},nullptr);
    }
    if(!lv_obj_has_flag(popup_,LV_OBJ_FLAG_HIDDEN)&&cache_->count&&visible_count_==0)visible(cache_->messages[0].id);
    frame_pending_=visible_count_>0;view_pending_=true;
}
void DeviceUI::AfterFrame(){
    if(whale_){whale_->Tick();whale_->AfterFrame();}
    if(!frame_pending_&&!view_pending_)return;
    if(!DisplayDriver::GetInstance()->WaitForFrame())return;
    frame_pending_=false;view_pending_=false;portENTER_CRITICAL(&ui_mux);
    // The character layer covers the terminal; hidden inbox rows are not rendered receipts.
    const unsigned visible=whale_&&whale_->Enabled()?0:visible_count_;
    for(unsigned k=0;k<visible;++k)for(unsigned i=0;i<state_->count;++i){auto& m=state_->messages[i];if(!std::strcmp(visible_[k],m.id)&&!m.rendered){m.rendered=true;AckLocked(m.id,"rendered");std::snprintf(state_->completed[state_->completed_head++%32],64,"%s",m.id);}}
    unsigned unread=0;for(unsigned i=0;i<state_->count;++i)if(!state_->messages[i].read)++unread;
    std::snprintf(state_->view,sizeof(state_->view),"page=%u;detail=%u;unread=%u;count=%u;language=%s;control=%s;immersion=%u;volume=%u;persona=%s",page_index_,*selected_?1:0,unread,state_->count,english_?"en":"zh",control_id_,whale_&&whale_->Enabled()?1:0,whale_?whale_->Volume():20,whale_?whale_->CharacterId():"whale");
    state_->view_ready=true;portEXIT_CRITICAL(&ui_mux);
    for(unsigned k=0;k<visible;++k)ESP_LOGI("terminal","message rendered id=%s",visible_[k]);
}
void DeviceUI::ReceiveAssistant(const terminal::Assistant& message){if(whale_)whale_->Receive(message);}
bool DeviceUI::TakeAudioStatus(char* payload,size_t capacity){return whale_&&whale_->TakeStatus(payload,capacity);}
bool DeviceUI::AudioReady()const{return whale_&&whale_->AudioReady();}
bool DeviceUI::DragonReady()const{return whale_&&whale_->DragonReady();}
bool DeviceUI::ClaudeReady()const{return whale_&&whale_->ClaudeReady();}
bool DeviceUI::NagiReady()const{return whale_&&whale_->NagiReady();}
void DeviceUI::SetAssistantLink(bool connected){if(whale_)whale_->Link(connected);}
void DeviceUI::Preview(const char* input,char* output,size_t capacity){
    Sanitize(input,output,capacity);
    for(char* p=output;*p;++p)if(*p=='\n'||*p=='\r'||*p=='\t')*p=' ';
}
