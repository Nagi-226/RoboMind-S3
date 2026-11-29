// Full duplex VVOS pump. Large buffers live in PSRAM; partial writes are retained.
#include "tcp_client.h"
#include "device_ui.h"
#include "terminal_protocol.h"
#include "ppm_producer.h"
#include "wire_codec.h"
#include "wifi_manager.h"
#include "sdkconfig.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "esp_netif.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include "lwip/inet.h"
#include "lwip/sockets.h"

namespace {
portMUX_TYPE link_mux=portMUX_INITIALIZER_UNLOCKED;
TerminalLinkStats stats;
[[maybe_unused]] uint32_t now(){return static_cast<uint32_t>(esp_timer_get_time()/1000);}
[[maybe_unused]] void connection(bool connected){portENTER_CRITICAL(&link_mux);stats.connected=connected;portEXIT_CRITICAL(&link_mux);DeviceUI::GetInstance()->SetAssistantLink(connected);if(!connected)DeviceUI::GetInstance()->SetProject(false);}
}
TerminalLinkStats tcp_terminal_stats(){portENTER_CRITICAL(&link_mux);const auto value=stats;portEXIT_CRITICAL(&link_mux);return value;}

#if CONFIG_ROBOMIND_TCP_CLIENT_ENABLED
namespace {
struct QuerySlot { terminal::Query request{}; bool pending=false; };
void receive_frame(char* frame,size_t size,void* context){
    terminal::Message message{};terminal::ProjectState project{};terminal::Navigation navigation{};
    terminal::Query query{};terminal::Assistant assistant{};
    const auto kind=terminal::decode(frame,size,&message,&project,&navigation,&query,&assistant);
    if(kind==terminal::Kind::Message)DeviceUI::GetInstance()->Receive(message);
    else if(kind==terminal::Kind::ProjectState)DeviceUI::GetInstance()->SetProject(project.lanchat);
    else if(kind==terminal::Kind::Navigation)DeviceUI::GetInstance()->Navigate(navigation);
    else if(kind==terminal::Kind::Query){auto* slot=static_cast<QuerySlot*>(context);if(!slot->pending){slot->request=query;slot->pending=true;}}
    else if(kind==terminal::Kind::Assistant)DeviceUI::GetInstance()->ReceiveAssistant(assistant);
    else{ESP_LOGW("terminal_tcp","invalid display frame dropped");return;}
    portENTER_CRITICAL(&link_mux);++stats.rx;stats.last_rx_ms=now();portEXIT_CRITICAL(&link_mux);
}
size_t query_reply(const terminal::Query& query,char* tx,size_t capacity){
    char payload[384];
    ppm_producer_snapshot_t snapshot{};
    const bool sample=!std::strcmp(query.kind,"perception")&&ppm_producer_snapshot(&snapshot);
    const uint64_t uptime=static_cast<uint64_t>(esp_timer_get_time()/1000);
    int n=std::snprintf(payload,sizeof(payload),"id=%s;kind=%s;version=1;up=%llu",query.id,query.kind,static_cast<unsigned long long>(uptime));
    if(n<0||static_cast<size_t>(n)>=sizeof(payload))return 0;
    const size_t used=static_cast<size_t>(n);
    if(!std::strcmp(query.kind,"perception")){
        if(!sample)n=std::snprintf(payload+used,sizeof(payload)-used,";sample=0");
        else{
            const auto& s=snapshot.sem;
            const auto validity=[](uint8_t v){return v==PPM_SEM_VALID_OK?'O':v==PPM_SEM_VALID_INVALID?'I':'N';};
            char dl[8]="-",es[8]="-",ms[8]="-";
            if(s.drowsy_valid==PPM_SEM_VALID_OK)std::snprintf(dl,sizeof(dl),"%u",s.drowsy_level);
            if(s.eye_valid==PPM_SEM_VALID_OK)std::snprintf(es,sizeof(es),"%d",s.eye_state);
            if(s.mouth_valid==PPM_SEM_VALID_OK)std::snprintf(ms,sizeof(ms),"%d",s.mouth_state);
            n=std::snprintf(payload+used,sizeof(payload)-used,";sample=1;sample_ms=%llu;dv=%c;dl=%s;ev=%c;es=%s;mv=%c;ms=%s;ab=%u;dg=%u",
                static_cast<unsigned long long>(s.ts_ms),validity(s.drowsy_valid),dl,validity(s.eye_valid),es,validity(s.mouth_valid),ms,s.absent_100ms,s.degrade);
        }
    }else if(!std::strcmp(query.kind,"link")){
        wifi_ap_record_t ap{};const bool wifi=esp_wifi_sta_get_ap_info(&ap)==ESP_OK;
        esp_netif_ip_info_t info{};auto* netif=esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
        char ip[20]="unknown";
        if(netif&&esp_netif_get_ip_info(netif,&info)==ESP_OK)std::snprintf(ip,sizeof(ip),IPSTR,IP2STR(&info.ip));
        const auto link=tcp_terminal_stats();
        n=std::snprintf(payload+used,sizeof(payload)-used,";wifi=%u;ip=%s;rssi=%d;tcp=%u;tx=%lu;rx=%lu;last_rx_age=%lu",wifi?1u:0u,ip,wifi?ap.rssi:0,link.connected?1u:0u,
            static_cast<unsigned long>(link.tx),static_cast<unsigned long>(link.rx),static_cast<unsigned long>(now()-link.last_rx_ms));
    }else{
        multi_heap_info_t memory{};heap_caps_get_info(&memory,MALLOC_CAP_INTERNAL);
        n=std::snprintf(payload+used,sizeof(payload)-used,";heap=%u;largest=%u;minimum=%u;psram=%u;ppm=%u;zao=0",
            static_cast<unsigned>(memory.total_free_bytes),static_cast<unsigned>(memory.largest_free_block),
            static_cast<unsigned>(memory.minimum_free_bytes),static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_SPIRAM)),
#if CONFIG_ROBOMIND_PPM_PRODUCER_ENABLED
            1u);
#else
            0u);
#endif
    }
    if(n<0||static_cast<size_t>(n)>=sizeof(payload)-used)return 0;
    return terminal::encode_query_reply(payload,tx,capacity,now());
}
int connect_pc(){
    int sock=socket(AF_INET,SOCK_STREAM,IPPROTO_TCP);if(sock<0)return -1;
    // PCM blocks and their free-space replies must not wait for Nagle / delayed ACK.
    const int low_delay=1;
    if(setsockopt(sock,IPPROTO_TCP,TCP_NODELAY,&low_delay,sizeof(low_delay))<0){close(sock);return -1;}
    if(fcntl(sock,F_SETFL,fcntl(sock,F_GETFL,0)|O_NONBLOCK)<0){close(sock);return -1;}
    sockaddr_in peer{};peer.sin_family=AF_INET;peer.sin_port=htons(CONFIG_ROBOMIND_TCP_CLIENT_PORT);
    if(inet_pton(AF_INET,CONFIG_ROBOMIND_TCP_CLIENT_HOST,&peer.sin_addr)!=1){close(sock);return -1;}
    const int result=connect(sock,reinterpret_cast<sockaddr*>(&peer),sizeof(peer));
    if(result==0)return sock;
    if(errno!=EINPROGRESS){close(sock);return -1;}
    fd_set writable;FD_ZERO(&writable);FD_SET(sock,&writable);timeval timeout{5,0};
    int error=0;socklen_t length=sizeof(error);
    if(select(sock+1,nullptr,&writable,nullptr,&timeout)<=0||getsockopt(sock,SOL_SOCKET,SO_ERROR,&error,&length)<0||error){close(sock);return -1;}
    return sock;
}
void run(void*){
    char* rx=static_cast<char*>(heap_caps_malloc(terminal::kFrameMax+1,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT));
    char* tx=static_cast<char*>(heap_caps_malloc(512,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT));
    if(!rx||!tx){heap_caps_free(rx);heap_caps_free(tx);ESP_LOGE("terminal_tcp","PSRAM allocation failed");vTaskDelete(nullptr);return;}
    terminal::FrameReader reader(rx);unsigned backoff=0;
    constexpr unsigned delays[]={1000,2000,5000,10000,30000};
    while(true){
        if(WifiManager::GetInstance()->GetState()!=WifiState::kConnected){vTaskDelay(pdMS_TO_TICKS(250));continue;}
        const int sock=connect_pc();
        if(sock<0){vTaskDelay(pdMS_TO_TICKS(delays[backoff]));if(backoff<4)++backoff;continue;}
        connection(true);backoff=0;reader.reset();
        ESP_LOGI("terminal_tcp","connected %s:%d",CONFIG_ROBOMIND_TCP_CLIENT_HOST,CONFIG_ROBOMIND_TCP_CLIENT_PORT);
        bool alive=true;size_t size=terminal::encode_capabilities(tx,512,now(),DeviceUI::GetInstance()->AudioReady(),DeviceUI::GetInstance()->DragonReady(),DeviceUI::GetInstance()->ClaudeReady(),DeviceUI::GetInstance()->NagiReady()),offset=0;
        uint32_t last_generation=0;QuerySlot query;
        while(alive){
            uint8_t input[1024];
            // Read first on every tick, even when PPM is disabled or produces no new frame.
            int count=recv(sock,input,sizeof(input),0);
            if(count>0){if(!reader.feed(input,static_cast<size_t>(count),receive_frame,&query))alive=false;}
            else if(count==0)alive=false;
            else if(errno!=EWOULDBLOCK&&errno!=EAGAIN)alive=false;
            for(unsigned drain=0;alive&&count>0&&drain<7;++drain){count=recv(sock,input,sizeof(input),0);if(count>0){if(!reader.feed(input,static_cast<size_t>(count),receive_frame,&query))alive=false;}else if(count==0||(errno!=EWOULDBLOCK&&errno!=EAGAIN))alive=false;}
            if(!alive)break;
            if(offset==size){
                char id[64],status[16],view[384];size=0;offset=0;
                if(query.pending){size=query_reply(query.request,tx,512);ESP_LOGI("terminal_query","kind=%s bytes=%u stack_free=%u",query.request.kind,static_cast<unsigned>(size),static_cast<unsigned>(uxTaskGetStackHighWaterMark(nullptr)*sizeof(StackType_t)));query.pending=false;}
                else if(DeviceUI::GetInstance()->TakeAck(id,sizeof(id),status,sizeof(status)))size=terminal::encode_ack(id,status,tx,512,now());
                else if(DeviceUI::GetInstance()->TakeView(view,sizeof(view)))size=terminal::encode_view(view,tx,512,now());
                else if(DeviceUI::GetInstance()->TakeAudioStatus(view,sizeof(view)))size=terminal::encode_audio_status(view,tx,512,now());
                else{
                    ppm_producer_snapshot_t snapshot{};
                    if(ppm_producer_snapshot(&snapshot)&&snapshot.gen!=last_generation){
                        size=wire_encode(&snapshot.sem,snapshot.source,reinterpret_cast<uint8_t*>(tx),512);last_generation=snapshot.gen;
                    }
                }
            }
            if(offset<size){
                const int count=send(sock,tx+offset,size-offset,0);
                if(count>0){offset+=static_cast<size_t>(count);if(offset==size){portENTER_CRITICAL(&link_mux);++stats.tx;portEXIT_CRITICAL(&link_mux);}}
                else if(count==0||(errno!=EWOULDBLOCK&&errno!=EAGAIN))alive=false;
            }
            vTaskDelay(pdMS_TO_TICKS(20));
        }
        shutdown(sock,SHUT_RDWR);close(sock);connection(false);reader.reset();
        ESP_LOGW("terminal_tcp","disconnected; retaining inbox, retrying");vTaskDelay(pdMS_TO_TICKS(1000));
    }
}
}
// Query formatting and Wi-Fi APIs share this stack; physical tests require >1 KiB margin.
void tcp_client_start(){if(xTaskCreate(run,"terminal_tcp",8192,nullptr,3,nullptr)!=pdPASS)ESP_LOGE("terminal_tcp","task creation failed");}
#else
void tcp_client_start(){}
#endif
