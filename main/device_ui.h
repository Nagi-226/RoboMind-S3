#pragma once
#include "terminal_protocol.h"
#include "lvgl.h"
#include <cstdint>

struct TerminalLinkStats { bool connected=false; uint32_t tx=0,rx=0,last_rx_ms=0; };
class WhaleDisplay;
TerminalLinkStats tcp_terminal_stats();

class DeviceUI {
public:
    static DeviceUI* GetInstance();
    bool Initialize();
    // Called by TCP task; never calls LVGL.
    void Receive(const terminal::Message& message);
    void SetProject(bool connected);
    void Navigate(const terminal::Navigation& navigation);
    bool TakeView(char* payload,size_t capacity);
    bool TakeAck(char* id,size_t id_size,char* status,size_t status_size);
    // Called by the one LVGL task, after its refresh pass.
    void AfterFrame();
    void ReceiveAssistant(const terminal::Assistant& message);
    bool TakeAudioStatus(char* payload,size_t capacity);
    bool AudioReady() const;
    bool DragonReady() const;
    bool ClaudeReady() const;
    bool NagiReady() const;
    void SetAssistantLink(bool connected);
private:
    struct State;
    struct Cache;
    DeviceUI()=default;
    const char* Text(const char* zh,const char* en)const{return english_?en:zh;}
    void Tick();
    void BuildPage();
    void Open(unsigned page,const char* id=nullptr);
    void ApplyNavigation(const terminal::Navigation& navigation);
    void Label(lv_obj_t* parent,const char* text,int x,int y,int width,const lv_font_t* font,uint32_t color);
    lv_obj_t* Button(lv_obj_t* parent,const char* text,int x,int y,int width,int height,lv_event_cb_t callback,void* data);
    void AckLocked(const char* id,const char* status);
    void Sanitize(const char* input,char* output,size_t capacity);
    void Preview(const char* input,char* output,size_t capacity);
    State* state_=nullptr;
    WhaleDisplay* whale_=nullptr;
    Cache* cache_=nullptr;
    lv_obj_t* screen_=nullptr;
    lv_obj_t* page_=nullptr;
    lv_obj_t* header_=nullptr;
    lv_obj_t* popup_=nullptr;
    lv_obj_t* popup_text_=nullptr;
    lv_obj_t* detail_scroll_=nullptr;
    lv_obj_t* nav_[5]{};
    lv_obj_t* nav_label_[5]{};
    lv_timer_t* timer_=nullptr;
    bool english_=false;
    unsigned page_index_=0;
    uint32_t revision_=0;
    uint32_t last_update_=0;
    uint32_t popup_until_=0;
    char selected_[64]{};
    char visible_[2][64]{};
    unsigned visible_count_=0;
    bool frame_pending_=false;
    bool view_pending_=false;
    char control_id_[64]{};
};
