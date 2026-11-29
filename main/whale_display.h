#pragma once
#include "lvgl.h"
#include "terminal_protocol.h"

// Owned by DeviceUI. All LVGL calls stay on its task; PCM is consumed separately.
class WhaleDisplay {
public:
    enum class Persona : uint8_t { Whale, Dragon, Claude, Nagi };
    WhaleDisplay();
    bool Initialize(lv_obj_t* parent);
    void Tick();
    void Enable(bool enabled);
    void Enter(Persona persona);
    bool Enabled() const;
    Persona Character() const { return persona_; }
    bool DragonReady() const { return layer_ != nullptr; }
    bool ClaudeReady() const;
    bool NagiReady() const;
    const char* CharacterId() const;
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
    lv_obj_t* halo_=nullptr;
    lv_obj_t* title_=nullptr;
    lv_obj_t* status_=nullptr;
    lv_obj_t* bubble_=nullptr;
    lv_obj_t* subtitle_=nullptr;
    lv_obj_t* accents_[4]{};
    Persona persona_=Persona::Whale;
    bool image_active_=false;
    unsigned presented_epoch_=0;
    uint32_t last_portrait_update_=0;
    bool frame_pending_=false,caption_only_=false;
    static void Playback(void* context);
    bool Codec();
    void ApplyPalette();
    void SetMode(bool enabled,Persona persona);
};
