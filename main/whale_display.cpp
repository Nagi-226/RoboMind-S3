#include "whale_display.h"
#include "display_driver.h"
#include "ppm_producer.h"
#include "driver/i2c.h"
#include "driver/i2s_std.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_rom_crc.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "mbedtls/base64.h"
#include "nvs_flash.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <new>
#ifdef ROBOMIND_HAS_WHALE_ART
#include "whale_assets.h"
#endif
#ifdef ROBOMIND_HAS_DRAGON_ART
#include "dragon_assets.h"
#endif
#ifdef ROBOMIND_HAS_CLAUDE_ART
#include "claude_assets.h"
#endif
extern "C" { LV_FONT_DECLARE(robomind_cjk_16); }
namespace {
constexpr unsigned capacity=65536;
constexpr unsigned prebuffer=24576; // 768 ms of mono PCM, including after starvation.
constexpr unsigned dma_frames=256,dma_descriptors=8;
constexpr unsigned dma_drain_ms=dma_frames*dma_descriptors*1000/16000+20;
constexpr unsigned fade_samples=160; // 10 ms, independent of the selected voice.
struct Palette {
    uint32_t background, edge, halo, halo_border, title, status, caption, caption_border, text;
};
constexpr Palette whale_palette{0x0d2034,0x0d2034,0x173d57,0x275b72,0xdbeef4,0x97cad3,0x132c43,0x2c5669,0xe0eef3};
constexpr Palette dragon_palette{0xfdfcff,0xe1e1eb,0xffffff,0xc3b4df,0x30213f,0x493461,0xfffbff,0xb8aac9,0x302438};
constexpr Palette claude_palette{0x9b431f,0x5c2414,0xe49a59,0xe8aa6a,0xfff4df,0xffe2ab,0xffefd6,0xd69351,0x502114};
constexpr char claude_title[]="Claude 大小姐";
constexpr char dragon_title[]="GPT 白龙娘";
constexpr char idle_text[]="可以在 LanChat 里问我。";
constexpr char offline_text[]="连接已断开，等待 PC 重连。";
struct DmaDiagnostics {
    portMUX_TYPE mux=portMUX_INITIALIZER_UNLOCKED;
    bool active=false;
    unsigned gaps=0;
    void reset(){portENTER_CRITICAL(&mux);active=false;gaps=0;portEXIT_CRITICAL(&mux);}
    void monitor(bool enabled){portENTER_CRITICAL(&mux);active=enabled;portEXIT_CRITICAL(&mux);}
    unsigned count(){portENTER_CRITICAL(&mux);const auto value=gaps;portEXIT_CRITICAL(&mux);return value;}
};
bool IRAM_ATTR dma_gap(i2s_chan_handle_t,i2s_event_data_t*,void* context){
    auto& diagnostic=*static_cast<DmaDiagnostics*>(context);
    portENTER_CRITICAL_ISR(&diagnostic.mux);
    if(diagnostic.active)++diagnostic.gaps;
    portEXIT_CRITICAL_ISR(&diagnostic.mux);
    return false;
}
uint32_t clock_ms(){return static_cast<uint32_t>(esp_timer_get_time()/1000);}
bool reg(uint8_t address,uint8_t value){const uint8_t bytes[]={address,value};return i2c_master_write_to_device(I2C_NUM_0,0x10,bytes,2,pdMS_TO_TICKS(150))==ESP_OK;}
}
struct WhaleDisplay::State {
    SemaphoreHandle_t mutex=nullptr;
    i2s_chan_handle_t channel=nullptr;
    DmaDiagnostics dma;
    uint8_t* ring=nullptr;
    bool enabled=false,audio=false,dirty=true,done=false,started=false,rendered=false,starved=false,active=false,linked=false;
    unsigned used=0,read=0,write=0,total=0,received=0,played=0,next=0,segment=0,epoch=0,peak=0,volume=20,underruns=0;
    unsigned fade_in=0;
    uint32_t crc32=0;
    uint32_t last_data=0,last_status=0,boot_until=0;
    char id[64]{},mode[16]="idle",text[385]="可以在 LanChat 里问我。",error[24]{};
};
WhaleDisplay::WhaleDisplay()=default;
bool WhaleDisplay::Codec(){
    if(!DisplayDriver::GetInstance()->EnsureXl9555())return false;
    // ES8388 register configuration: slave, 16-bit Philips I2S, 256fs MCLK.
    const uint8_t settings[][2]={{0x19,0x04},{0x01,0x50},{0x02,0x00},{0x08,0x00},
        {0x04,0xc0},{0x00,0x12},{0x17,0x18},{0x18,0x02},{0x26,0x00},
        {0x27,0x90},{0x2a,0x90},{0x2b,0x80},{0x2d,0x00},
        {0x1a,0x00},{0x1b,0x00},{0x2e,0x18},{0x2f,0x18},{0x30,0x18},{0x31,0x18},{0x04,0x3c},{0x19,0x00}};
    for(const auto& pair:settings)if(!reg(pair[0],pair[1])){ESP_LOGE("whale_audio","ES8388 register failed reg=%u",pair[0]);return false;}
    uint8_t address=0x00,value=0;
    if(i2c_master_write_read_device(I2C_NUM_0,0x10,&address,1,&value,1,pdMS_TO_TICKS(150))!=ESP_OK||value!=0x12)return false;
    i2s_chan_config_t cfg=I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0,I2S_ROLE_MASTER);cfg.dma_desc_num=dma_descriptors;cfg.dma_frame_num=dma_frames;cfg.auto_clear_after_cb=true;
    if(i2s_new_channel(&cfg,&state_->channel,nullptr)!=ESP_OK)return false;
    i2s_std_config_t standard{};standard.clk_cfg=I2S_STD_CLK_DEFAULT_CONFIG(16000);
    standard.slot_cfg=I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT,I2S_SLOT_MODE_STEREO);
    standard.gpio_cfg.mclk=GPIO_NUM_3;standard.gpio_cfg.bclk=GPIO_NUM_46;standard.gpio_cfg.ws=GPIO_NUM_9;
    standard.gpio_cfg.dout=GPIO_NUM_10;standard.gpio_cfg.din=I2S_GPIO_UNUSED;
    i2s_event_callbacks_t callbacks{};callbacks.on_send_q_ovf=dma_gap;
    if(i2s_channel_init_std_mode(state_->channel,&standard)!=ESP_OK||
       i2s_channel_register_event_callback(state_->channel,&callbacks,&state_->dma)!=ESP_OK||
       i2s_channel_enable(state_->channel)!=ESP_OK)return false;
    ESP_LOGI("whale_audio","ES8388 ready readback=0x%02x pcm=16000 mono16 MCLK=3 WS=9 BCLK=46 DOUT=10",value);
    return true;
}
bool WhaleDisplay::Initialize(lv_obj_t* parent){
    auto* memory=heap_caps_calloc(1,sizeof(State),MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT);if(!memory)return false;
    state_=new(memory)State;state_->mutex=xSemaphoreCreateMutex();
    state_->ring=static_cast<uint8_t*>(heap_caps_malloc(capacity,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT));
    if(!state_->mutex||!state_->ring){if(state_->mutex)vSemaphoreDelete(state_->mutex);heap_caps_free(state_->ring);heap_caps_free(state_);state_=nullptr;return false;}
    nvs_handle_t prefs;if(nvs_open("terminal",NVS_READONLY,&prefs)==ESP_OK){uint8_t enabled=0,volume=20,persona=0;nvs_get_u8(prefs,"whale",&enabled);nvs_get_u8(prefs,"whale_volume",&volume);nvs_get_u8(prefs,"persona",&persona);state_->enabled=enabled;state_->volume=std::max(10u,std::min<unsigned>(50,volume));persona_=persona==2&&ClaudeReady()?Persona::Claude:persona==1?Persona::Dragon:Persona::Whale;nvs_close(prefs);}
    state_->audio=Codec();
    if(state_->audio&&xTaskCreate(Playback,"whale_pcm",6144,this,4,nullptr)!=pdPASS)state_->audio=false;
    layer_=lv_obj_create(parent);lv_obj_set_pos(layer_,0,0);lv_obj_set_size(layer_,320,240);
    lv_obj_set_style_pad_all(layer_,0,0);lv_obj_set_style_border_width(layer_,0,0);lv_obj_set_style_radius(layer_,0,0);
    lv_obj_clear_flag(layer_,LV_OBJ_FLAG_SCROLLABLE);
    halo_=lv_obj_create(layer_);lv_obj_set_style_radius(halo_,LV_RADIUS_CIRCLE,0);
    lv_obj_clear_flag(halo_,LV_OBJ_FLAG_SCROLLABLE);
    constexpr int accent_pos[][2]={{57,61},{75,119},{256,75},{239,136}};
    for(unsigned i=0;i<4;++i){
        auto* accent=lv_obj_create(layer_);accents_[i]=accent;lv_obj_remove_style_all(accent);
        lv_obj_clear_flag(accent,LV_OBJ_FLAG_SCROLLABLE|LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_size(accent,10,10);lv_obj_set_pos(accent,accent_pos[i][0],accent_pos[i][1]);
        lv_obj_set_style_bg_opa(accent,LV_OPA_COVER,0);lv_obj_set_style_bg_color(accent,lv_color_hex(i%2?0xd7cbe8:0xb2a0cc),0);
        lv_obj_set_style_transform_angle(accent,450,0);
    }
    title_=lv_label_create(layer_);lv_obj_set_pos(title_,10,5);lv_obj_set_style_text_font(title_,&robomind_cjk_16,0);
    status_=lv_label_create(layer_);lv_obj_set_pos(status_,210,9);lv_obj_set_width(status_,104);lv_obj_set_style_text_font(status_,&lv_font_montserrat_12,0);lv_obj_set_style_text_color(status_,lv_color_hex(0x97cad3),0);
    bubble_=lv_obj_create(layer_);lv_obj_set_pos(bubble_,8,174);lv_obj_set_size(bubble_,304,62);lv_obj_set_style_pad_all(bubble_,5,0);lv_obj_set_style_radius(bubble_,8,0);
    lv_obj_clear_flag(bubble_,LV_OBJ_FLAG_SCROLLABLE);
    subtitle_=lv_label_create(bubble_);lv_obj_set_width(subtitle_,292);lv_obj_set_style_text_font(subtitle_,&robomind_cjk_16,0);lv_label_set_long_mode(subtitle_,LV_LABEL_LONG_WRAP);
    ApplyPalette();
    if(persona_!=Persona::Whale){std::strcpy(state_->mode,"offline");std::strcpy(state_->text,offline_text);}
    state_->boot_until=clock_ms()+2200;Tick();
    ESP_LOGI("whale","initialized local_art=%d ring_psram=%u audio_ready=%d",bool(
#ifdef ROBOMIND_HAS_WHALE_ART
        true
#else
        false
#endif
    ),capacity,state_->audio);return true;
}
bool WhaleDisplay::Enabled()const{return state_&&state_->enabled;}
bool WhaleDisplay::ClaudeReady()const{
#ifdef ROBOMIND_HAS_CLAUDE_ART
    return state_!=nullptr;
#else
    return false;
#endif
}
const char* WhaleDisplay::CharacterId()const{
    return persona_==Persona::Claude?"claude":persona_==Persona::Dragon?"dragon":"whale";
}
bool WhaleDisplay::AudioReady()const{return state_&&state_->audio;}
void WhaleDisplay::Link(bool connected){if(!connected){Disconnect();return;}if(!state_)return;xSemaphoreTake(state_->mutex,portMAX_DELAY);state_->linked=true;if(!std::strcmp(state_->mode,"offline")){std::strcpy(state_->mode,"idle");std::strcpy(state_->text,idle_text);}xSemaphoreGive(state_->mutex);}
void WhaleDisplay::Enable(bool enabled){SetMode(enabled,persona_);}
void WhaleDisplay::Enter(Persona persona){if(persona!=Persona::Claude||ClaudeReady())SetMode(true,persona);}
void WhaleDisplay::SetMode(bool enabled,Persona persona){
    if(!state_||(state_->enabled==enabled&&persona_==persona&&!state_->boot_until))return;
    const bool changed=persona_!=persona;
    if(!enabled||changed)Stop();
    xSemaphoreTake(state_->mutex,portMAX_DELAY);
    state_->enabled=enabled;state_->boot_until=0;state_->dirty=true;
    if(changed){
        state_->id[0]=0;
        std::strcpy(state_->mode,state_->linked?"idle":"offline");
        std::strcpy(state_->text,state_->linked?idle_text:offline_text);
    }
    xSemaphoreGive(state_->mutex);
    persona_=persona;
    if(changed)ApplyPalette();
    nvs_handle_t prefs;if(nvs_open("terminal",NVS_READWRITE,&prefs)==ESP_OK){nvs_set_u8(prefs,"whale",enabled);nvs_set_u8(prefs,"persona",static_cast<uint8_t>(persona_));nvs_commit(prefs);nvs_close(prefs);}
    ESP_LOGI("whale","mode=%s persona=%s",enabled?"immersion":"terminal",CharacterId());Tick();
}
void WhaleDisplay::ApplyPalette(){
    const bool whale=persona_==Persona::Whale, claude=persona_==Persona::Claude;
    const auto& colors=claude?claude_palette:whale?whale_palette:dragon_palette;
    lv_obj_set_style_bg_color(layer_,lv_color_hex(colors.background),0);
    lv_obj_set_style_bg_grad_color(layer_,lv_color_hex(colors.edge),0);
    lv_obj_set_style_bg_grad_dir(layer_,whale?LV_GRAD_DIR_NONE:LV_GRAD_DIR_VER,0);
    lv_obj_set_size(halo_,whale?205:168,whale?170:146);
    lv_obj_set_pos(halo_,whale?57:76,whale?21:26);
    lv_obj_set_style_radius(halo_,whale?LV_RADIUS_CIRCLE:12,0);
    lv_obj_set_style_bg_color(halo_,lv_color_hex(colors.halo),0);
    lv_obj_set_style_border_color(halo_,lv_color_hex(colors.halo_border),0);
    for(unsigned i=0;i<4;++i){
        auto* accent=accents_[i];
        lv_obj_set_style_bg_color(accent,lv_color_hex(claude?(i%2?0xffd39d:0xd88845):(i%2?0xd7cbe8:0xb2a0cc)),0);
        if(!whale)lv_obj_clear_flag(accent,LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_flag(accent,LV_OBJ_FLAG_HIDDEN);
    }
    lv_label_set_text(title_,claude?claude_title:whale?"鲸鱼娘":dragon_title);
    lv_obj_set_style_text_color(title_,lv_color_hex(colors.title),0);
    lv_obj_set_style_text_color(status_,lv_color_hex(colors.status),0);
    lv_obj_set_y(status_,whale?9:5);
    lv_obj_set_style_text_font(status_,whale?&lv_font_montserrat_12:&robomind_cjk_16,0);
    lv_obj_set_style_text_align(status_,whale?LV_TEXT_ALIGN_LEFT:LV_TEXT_ALIGN_RIGHT,0);
    lv_obj_set_style_bg_color(bubble_,lv_color_hex(colors.caption),0);
    lv_obj_set_style_border_color(bubble_,lv_color_hex(colors.caption_border),0);
    lv_obj_set_style_text_color(subtitle_,lv_color_hex(colors.text),0);
    image_active_=false;
#ifdef ROBOMIND_HAS_WHALE_ART
    image_active_=whale;
#endif
#ifdef ROBOMIND_HAS_DRAGON_ART
    image_active_=image_active_||persona_==Persona::Dragon;
#endif
#ifdef ROBOMIND_HAS_CLAUDE_ART
    image_active_=image_active_||claude;
#endif
    if(portrait_)lv_obj_del(portrait_);
    portrait_=image_active_?lv_img_create(layer_):lv_label_create(layer_);
    lv_obj_move_to_index(portrait_,5); // Halo and accent shapes behind the portrait; keep labels and caption in front.
    if(!image_active_){
        lv_label_set_text(portrait_,whale?"DeepSeek":"WHITE DRAGON");
        lv_obj_set_style_text_color(portrait_,lv_color_hex(whale?0x63bddb:colors.status),0);
    }
}
void WhaleDisplay::Volume(unsigned value){if(!state_)return;xSemaphoreTake(state_->mutex,portMAX_DELAY);state_->volume=std::max(10u,std::min(50u,value));xSemaphoreGive(state_->mutex);nvs_handle_t prefs;if(nvs_open("terminal",NVS_READWRITE,&prefs)==ESP_OK){nvs_set_u8(prefs,"whale_volume",state_->volume);nvs_commit(prefs);nvs_close(prefs);}}
unsigned WhaleDisplay::Volume()const{return state_?state_->volume:20;}
void WhaleDisplay::Stop(){if(!state_)return;xSemaphoreTake(state_->mutex,portMAX_DELAY);state_->dma.monitor(false);++state_->epoch;state_->used=state_->read=state_->write=state_->total=0;state_->peak=0;state_->active=false;state_->started=false;state_->done=true;state_->dirty=true;std::strcpy(state_->mode,"idle");xSemaphoreGive(state_->mutex);}
void WhaleDisplay::Disconnect(){Stop();if(!state_)return;xSemaphoreTake(state_->mutex,portMAX_DELAY);state_->linked=false;std::strcpy(state_->mode,"offline");std::strcpy(state_->text,offline_text);state_->dirty=true;xSemaphoreGive(state_->mutex);}
void WhaleDisplay::Receive(const terminal::Assistant& message){
    if(!state_){return;}
    uint8_t decoded[768];size_t size=0;
    if(!std::strcmp(message.kind,"chunk")&&mbedtls_base64_decode(decoded,sizeof(decoded),&size,reinterpret_cast<const uint8_t*>(message.data),std::strlen(message.data))!=0)return;
    xSemaphoreTake(state_->mutex,portMAX_DELAY);
    auto& s=*state_;
    if(!std::strcmp(message.kind,"thinking")){
        s.dma.reset();s.underruns=s.crc32=0;++s.epoch;s.rendered=false;s.used=s.read=s.write=s.total=s.received=s.played=s.next=s.segment=0;s.started=s.done=false;s.active=true;s.error[0]=0;
        std::snprintf(s.id,sizeof(s.id),"%s",message.id);std::strcpy(s.mode,"thinking");std::strcpy(s.text,"正在整理回答，请稍等。");s.dirty=true;
    }else if(!std::strcmp(s.id,message.id)){
        if(!std::strcmp(message.kind,"cancel")){s.dma.monitor(false);++s.epoch;s.used=s.total=0;s.active=false;s.started=false;s.done=true;std::strcpy(s.mode,"idle");s.dirty=true;}
        else if(!std::strcmp(message.kind,"idle")||!std::strcmp(message.kind,"error")){std::snprintf(s.mode,sizeof(s.mode),"%s",message.kind);if(*message.text)std::snprintf(s.text,sizeof(s.text),"%s",message.text);s.dirty=true;}
        else if(!std::strcmp(message.kind,"start")){
            if(!s.active){xSemaphoreGive(state_->mutex);return;}
            if(s.total&&message.sequence==s.segment){s.dirty=true;xSemaphoreGive(state_->mutex);return;}
            if((!s.total&&message.sequence!=0)||(s.total&&(!s.done||*s.error||message.sequence!=s.segment+1))){std::strcpy(s.error,"invalid_segment");s.dirty=true;xSemaphoreGive(state_->mutex);return;}
            s.dma.reset();s.underruns=s.crc32=0;++s.epoch;s.rendered=false;s.used=s.read=s.write=s.received=s.played=s.next=0;s.total=message.bytes;s.segment=message.sequence;s.started=s.done=false;s.last_data=clock_ms();s.error[0]=0;
            std::snprintf(s.text,sizeof(s.text),"%s",message.text);std::strcpy(s.mode,"speaking");
            if(!s.enabled||!s.audio){s.total=0;s.done=true;std::strcpy(s.error,s.audio?"mode_off":"codec_unavailable");}s.dirty=true;
        }else if(!std::strcmp(message.kind,"chunk")){
            if(!s.active||message.segment<s.segment){xSemaphoreGive(state_->mutex);return;}
            if(message.segment==s.segment&&message.sequence<s.next){s.dirty=true;}
            else if(message.segment!=s.segment||s.done||s.total<s.received||message.sequence!=s.next||size%2||size==0||size>s.total-s.received||size>capacity-s.used){s.dma.monitor(false);++s.epoch;s.used=s.total=0;s.done=true;s.active=false;std::strcpy(s.error,"invalid_chunk");s.dirty=true;}
            else {s.crc32=esp_rom_crc32_le(s.crc32,decoded,size);for(size_t i=0;i<size;++i){s.ring[s.write]=decoded[i];s.write=(s.write+1)%capacity;}s.used+=size;s.received+=size;++s.next;s.last_data=clock_ms();s.dirty=true;}
        }
    }
    xSemaphoreGive(state_->mutex);
}
void WhaleDisplay::Tone(){
    if(!state_||!state_->audio){return;}
    Stop();xSemaphoreTake(state_->mutex,portMAX_DELAY);auto& s=*state_;
    std::snprintf(s.id,sizeof(s.id),"tone-%lu",static_cast<unsigned long>(clock_ms()));s.total=s.received=14400;s.played=s.next=0;s.segment=0;s.used=14400;s.write=14400;s.read=0;s.active=true;s.started=false;s.done=false;s.rendered=!s.enabled;s.error[0]=0;s.last_data=clock_ms();std::strcpy(s.mode,"speaking");std::strcpy(s.text,"扬声器短音测试。");
    for(unsigned i=0;i<7200;++i){const auto sample=static_cast<int16_t>(6000.0*std::sin(6.2831853*(i<3600?660.0:880.0)*i/16000.0));s.ring[i*2]=sample&255;s.ring[i*2+1]=static_cast<uint16_t>(sample)>>8;}s.dma.reset();s.underruns=0;s.crc32=esp_rom_crc32_le(0,s.ring,s.used);s.dirty=true;xSemaphoreGive(state_->mutex);
}
void WhaleDisplay::Playback(void* context){
    auto* self=static_cast<WhaleDisplay*>(context);auto& s=*self->state_;int16_t output[1024];
    int volume_q8=static_cast<int>(s.volume)*256;
    while(true){unsigned samples=0,epoch=0,level=0;bool final=false;xSemaphoreTake(s.mutex,portMAX_DELAY);
        if(s.total&&!s.done&&s.rendered&&(!s.started?(s.used>=prebuffer||s.received==s.total):s.used>=2)){
            if(!s.started)s.fade_in=0;
            s.started=true;s.starved=false;samples=std::min(512u,s.used/2);epoch=s.epoch;
            final=s.played+samples*2>=s.total;
            const bool buffer_end=s.received<s.total&&s.used==samples*2;
            // Ignore idle/startup and the expected final DMA drain in the queue diagnostic.
            s.dma.monitor(s.played>=dma_frames*dma_descriptors*2&&!final);
            for(unsigned i=0;i<samples;++i){const uint8_t low=s.ring[s.read];s.read=(s.read+1)%capacity;const uint8_t high=s.ring[s.read];s.read=(s.read+1)%capacity;
                const int16_t pcm=static_cast<int16_t>(low|(high<<8));
                volume_q8+=std::clamp(static_cast<int>(s.volume)*256-volume_q8,-64,64);
                unsigned fade=std::min(fade_samples,s.fade_in++);
                fade=std::min(fade,s.total/2-(s.played/2+i)-1);
                if(buffer_end)fade=std::min(fade,samples-i-1);
                const int16_t scaled=static_cast<int16_t>((static_cast<int>(pcm)*volume_q8/(100*256))*static_cast<int>(fade)/static_cast<int>(fade_samples));
                output[i*2]=output[i*2+1]=scaled;level+=std::abs(static_cast<int>(scaled));}s.used-=samples*2;
        }else if(s.total&&!s.done&&s.received<s.total){
            if(s.started&&!s.starved){++s.underruns;s.starved=true;s.started=false;s.peak=0;s.dirty=true;}
            if(clock_ms()-s.last_data>10000){s.dma.monitor(false);s.total=0;s.done=true;std::strcpy(s.error,"stream_timeout");s.dirty=true;}}
        xSemaphoreGive(s.mutex);
        if(!samples){vTaskDelay(pdMS_TO_TICKS(10));continue;}
        size_t written=0;auto result=i2s_channel_write(s.channel,output,samples*4,&written,1000);
        if(final&&result==ESP_OK&&written==samples*4){
            // Complete the partial DMA frame before it expires; then wait for the queued tail.
            const unsigned padding=(dma_frames-samples%dma_frames)%dma_frames;
            if(padding){std::memset(output,0,padding*4);size_t zeros=0;result=i2s_channel_write(s.channel,output,padding*4,&zeros,1000);if(zeros!=padding*4)result=ESP_FAIL;}
            if(result==ESP_OK)vTaskDelay(pdMS_TO_TICKS(dma_drain_ms));
        }
        xSemaphoreTake(s.mutex,portMAX_DELAY);
        if(epoch==s.epoch){s.played+=written/2;s.peak=level/samples;s.dirty=true;
            if(result!=ESP_OK||written!=samples*4){s.dma.monitor(false);s.done=true;s.total=0;std::strcpy(s.error,"i2s_write");}
            else if(s.played>=s.total){s.done=true;s.peak=0;std::strcpy(s.mode,"idle");ESP_LOGI("whale_audio","segment=%u played=%u expected=%u underruns=%u dma_gaps=%u crc32=%lu stack_free=%u",s.segment,s.played,s.total,s.underruns,s.dma.count(),static_cast<unsigned long>(s.crc32),static_cast<unsigned>(uxTaskGetStackHighWaterMark(nullptr)*sizeof(StackType_t)));}}
        xSemaphoreGive(s.mutex);
    }
}
bool WhaleDisplay::TakeStatus(char* output,size_t size){if(!state_)return false;auto& s=*state_;xSemaphoreTake(s.mutex,portMAX_DELAY);const auto now=clock_ms();const bool ready=*s.id&&s.dirty&&now-s.last_status>=100;
    bool emitted=false;
    if(ready){const int count=std::snprintf(output,size,"id=%s;segment=%u;received=%u;played=%u;free=%u;done=%u;error=%s;peak=%u;rendered=%u;cancelled=%u;underruns=%u;dma_gaps=%u;crc32=%lu",s.id,s.segment,s.received,s.played,capacity-s.used,s.done,s.error,s.peak,s.rendered,!s.active,s.underruns,s.dma.count(),static_cast<unsigned long>(s.crc32));emitted=count>=0&&static_cast<size_t>(count)<size;if(emitted){s.last_status=now;s.dirty=false;}}
    xSemaphoreGive(s.mutex);return emitted;}
void WhaleDisplay::AfterFrame(){
    if(!state_||!frame_pending_||!DisplayDriver::GetInstance()->WaitForFrame())return;
    frame_pending_=false;const int height=lv_obj_get_height(subtitle_),available=lv_obj_get_content_height(lv_obj_get_parent(subtitle_));
    xSemaphoreTake(state_->mutex,portMAX_DELAY);
    if(state_->epoch==presented_epoch_){state_->rendered=true;state_->dirty=true;
        if(height>available){state_->dma.monitor(false);++state_->epoch;state_->used=state_->total=0;state_->done=true;std::strcpy(state_->error,"subtitle_overflow");}
        ESP_LOGI("whale_ui","frame id=%s segment=%u lcd_complete=1 subtitle_h=%d available_h=%d",state_->id,state_->segment,height,available);
    }
    xSemaphoreGive(state_->mutex);
}
void WhaleDisplay::Tick(){
    if(!state_){return;}
    char text[385],mode[16];unsigned peak=0;bool shown=false,boot=false;
    xSemaphoreTake(state_->mutex,portMAX_DELAY);boot=state_->boot_until&&static_cast<int32_t>(state_->boot_until-clock_ms())>0;shown=state_->enabled||boot;peak=state_->peak;std::strcpy(text,state_->text);std::strcpy(mode,state_->mode);if(shown&&presented_epoch_!=state_->epoch){presented_epoch_=state_->epoch;frame_pending_=true;}xSemaphoreGive(state_->mutex);
    if(!shown){lv_obj_add_flag(layer_,LV_OBJ_FLAG_HIDDEN);return;}lv_obj_clear_flag(layer_,LV_OBJ_FLAG_HIDDEN);
    ppm_producer_snapshot_t p{};const bool alert=ppm_producer_snapshot(&p)&&p.sem.drowsy_valid==PPM_SEM_VALID_OK&&p.sem.drowsy_level>=2;
    const bool whale=persona_==Persona::Whale;
    const bool thinking=!std::strcmp(mode,"thinking");
    const bool disconnected=!std::strcmp(mode,"offline"),error=!std::strcmp(mode,"error");
    const bool speaking=!std::strcmp(mode,"speaking");
    lv_label_set_text(status_,!whale?
        (alert?"疲劳告警":boot?"正在启动":speaking?"播报中":thinking?"思考中":disconnected?"已离线":error?"出错":"就绪"):
        (alert?"ALERT":boot?"Starting":speaking?"Speaking":thinking?"Thinking":disconnected?"Offline":error?"Error":"Ready"));
    lv_label_set_text(subtitle_,boot?(persona_==Persona::Claude?"Claude 娘 / 正在启动":whale?"冬装小肥鱼 / 正在启动":"GPT 白龙娘 / 正在启动"):text);
    const bool offline=disconnected||error;
#ifdef ROBOMIND_HAS_WHALE_ART
    if(whale)lv_img_set_src(portrait_,boot?&whale_boot:thinking?&whale_thinking:offline?&whale_offline:peak>180?&whale_speaking:&whale_idle);
#endif
#ifdef ROBOMIND_HAS_DRAGON_ART
    if(persona_==Persona::Dragon)lv_img_set_src(portrait_,boot?&dragon_boot:thinking?&dragon_thinking:offline?&dragon_offline:peak>180?&dragon_speaking:&dragon_idle);
#endif
#ifdef ROBOMIND_HAS_CLAUDE_ART
    if(persona_==Persona::Claude)lv_img_set_src(portrait_,boot?&claude_boot:thinking?&claude_thinking:offline?&claude_offline:peak>180?&claude_speaking:&claude_idle);
#endif
#if !defined(ROBOMIND_HAS_WHALE_ART) && !defined(ROBOMIND_HAS_DRAGON_ART) && !defined(ROBOMIND_HAS_CLAUDE_ART)
    (void)thinking;(void)offline;(void)peak;
#endif
    const int sway=static_cast<int>(std::sin(clock_ms()/900.0)*2);
    lv_obj_align(portrait_,LV_ALIGN_TOP_MID,sway,image_active_?(whale&&boot?24:30+sway):92);
}
