// RoboMind-S3 project terminal: local state + VVOS messages, one LVGL owner.
#include "display_driver.h"
#include "device_ui.h"
#include "wifi_manager.h"
#include "camera_budget.h"
#include "ppm_producer.h"
#include "tcp_client.h"
#include "board_status.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs_flash.h"
#include "sdkconfig.h"

static void* volatile g_ppm_keep=reinterpret_cast<void*>(&ppm_producer_start);
static void memory(const char* stage){
    ESP_LOGI("terminal","mem %s internal_free=%u largest=%u psram_free=%u",stage,
        static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL)),
        static_cast<unsigned>(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL)),
        static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_SPIRAM)));
}
extern "C" void app_main(){
    ESP_LOGI("terminal","RoboMind-S3 terminal boot version=2 build=whale-20261124");
    esp_err_t result=nvs_flash_init();
    if(result==ESP_ERR_NVS_NO_FREE_PAGES||result==ESP_ERR_NVS_NEW_VERSION_FOUND){ESP_ERROR_CHECK(nvs_flash_erase());result=nvs_flash_init();}
    ESP_ERROR_CHECK(result);
    if(!DisplayDriver::GetInstance()->Initialize()||!DeviceUI::GetInstance()->Initialize()){ESP_LOGE("terminal","display/UI initialization failed");esp_restart();}
    lv_timer_handler();memory("after_display");
    const esp_err_t camera=camera_budget_init();
    ESP_LOGI("terminal","camera init=%s",esp_err_to_name(camera));memory("after_camera");
    if(xTaskCreate([](void*){const bool ok=WifiManager::GetInstance()->Connect();ESP_LOGI("terminal","Wi-Fi ready=%d",ok?1:0);memory("after_wifi");vTaskDelete(nullptr);},"wifi_connect",4096,nullptr,3,nullptr)!=pdPASS){ESP_LOGE("terminal","Wi-Fi task creation failed");}
    if(g_ppm_keep==nullptr)ESP_LOGE("terminal","PPM anchor missing");
#if CONFIG_ROBOMIND_PPM_PRODUCER_ENABLED
    ppm_producer_start();
#endif
    memory("after_ppm");
#if CONFIG_ROBOMIND_TCP_CLIENT_ENABLED
    tcp_client_start();
#endif
#if CONFIG_ROBOMIND_BOARD_STATUS_ENABLED
    board_status_start();
#endif
    memory("after_tcp");
    ESP_LOGI("terminal","starting terminal display loop");
    DisplayDriver::GetInstance()->RunLvglLoop();
}
