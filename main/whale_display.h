#pragma once
#include "lvgl.h"
#include "terminal_protocol.h"

// Owned by DeviceUI. All LVGL calls stay on its task; PCM is consumed separately.
class WhaleDisplay {
public:
    WhaleDisplay();
    bool Initialize(lv_obj_t* parent);
    void Tick();
    void Enable(bool enabled);
    bool Enabled() const;
    bool AudioReady() const;
    void Link(bool connected);
    void AfterFrame();
    void Receive(const terminal::Assistant& message);
    void Disconnect();
    void Tone();
    void Stop();
    void Volume(unsigned value);
    unsigned Volume() const;
    bool TakeStatus(char* output,size_t capacity);
private:
    struct State;
    State* state_=nullptr;
    lv_obj_t* layer_=nullptr;
    lv_obj_t* portrait_=nullptr;
    lv_obj_t* status_=nullptr;
    lv_obj_t* subtitle_=nullptr;
    unsigned presented_epoch_=0;
    bool frame_pending_=false;
    static void Playback(void* context);
    bool Codec();
};
