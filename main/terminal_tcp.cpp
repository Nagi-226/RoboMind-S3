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
[[maybe_unused]] void connection(bool connected){portENTER_CRITICAL(&link_mux);stats.connected=connected;portEXIT_CRITICAL(&link_mux);if(!connected)DeviceUI::GetInstance()->SetProject(false);}
}
TerminalLinkStats tcp_terminal_stats(){portENTER_CRITICAL(&link_mux);const auto value=stats;portEXIT_CRITICAL(&link_mux);return value;}

#if CONFIG_ROBOMIND_TCP_CLIENT_ENABLED
namespace {
void receive_frame(char* frame,size_t size,void*){
    terminal::Message message{};terminal::ProjectState project{};terminal::Navigation navigation{};
    const auto kind=terminal::decode(frame,size,&message,&project,&navigation);
    if(kind==terminal::Kind::Message)DeviceUI::GetInstance()->Receive(message);
    else if(kind==terminal::Kind::ProjectState)DeviceUI::GetInstance()->SetProject(project.lanchat);
    else if(kind==terminal::Kind::Navigation)DeviceUI::GetInstance()->Navigate(navigation);
    else{ESP_LOGW("terminal_tcp","invalid display frame dropped");return;}
    portENTER_CRITICAL(&link_mux);++stats.rx;stats.last_rx_ms=now();portEXIT_CRITICAL(&link_mux);
}
int connect_pc(){
    int sock=socket(AF_INET,SOCK_STREAM,IPPROTO_TCP);if(sock<0)return -1;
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
        bool alive=true;size_t size=terminal::encode_capabilities(tx,512,now()),offset=0;
        uint32_t last_generation=0;
        while(alive){
            uint8_t input[256];
            // Read first on every tick, even when PPM is disabled or produces no new frame.
            const int count=recv(sock,input,sizeof(input),0);
            if(count>0){if(!reader.feed(input,static_cast<size_t>(count),receive_frame,nullptr))alive=false;}
            else if(count==0)alive=false;
            else if(errno!=EWOULDBLOCK&&errno!=EAGAIN)alive=false;
            if(!alive)break;
            if(offset==size){
                char id[64],status[16],view[192];size=0;offset=0;
                if(DeviceUI::GetInstance()->TakeAck(id,sizeof(id),status,sizeof(status)))size=terminal::encode_ack(id,status,tx,512,now());
                else if(DeviceUI::GetInstance()->TakeView(view,sizeof(view)))size=terminal::encode_view(view,tx,512,now());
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
void tcp_client_start(){if(xTaskCreate(run,"terminal_tcp",4096,nullptr,3,nullptr)!=pdPASS)ESP_LOGE("terminal_tcp","task creation failed");}
#else
void tcp_client_start(){}
#endif
