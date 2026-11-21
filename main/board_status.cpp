// board_status.cpp —— 板端状态采集 + 专用 UART 上报（S3 → DiskPulse）。
//
// 为什么用专用 UART 而不是 USB-Serial-JTAG console：console 混有日志文本，
// 会破坏 [u32BE]+JSON 的二进制切帧；专用 UART 只跑帧，干净。
// 采集源：esp_partition（flash 分区）/ heap_caps（heap+PSRAM）/
//         uxTaskGetSystemState（任务栈水位）/ VFS 遍历（已挂载文件系统，默认 /sdcard）。
// 非文件系统分区的 used 无来源，填 0（UNKNOWN，报告披露）；lvgl_fs 未 VFS 挂载故不遍历。
#include "board_status.h"
#include "board_status_json.h"

#include "sdkconfig.h"

#if CONFIG_ROBOMIND_BOARD_STATUS_ENABLED

#include "cJSON.h"
#include "driver/uart.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_partition.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include <dirent.h>
#include <string.h>
#include <sys/stat.h>

namespace {

const char* TAG = "board_status";

// UART 编号必须在编译期转成 IDF 的枚举类型 uart_port_t：
// C++ 不允许把 int 隐式转成枚举，不转的话 uart_* 全家编译报错
constexpr uart_port_t kUart = static_cast<uart_port_t>(CONFIG_ROBOMIND_BOARD_STATUS_UART_NUM);
constexpr int kTx = CONFIG_ROBOMIND_BOARD_STATUS_TX_GPIO;
constexpr int kRx = CONFIG_ROBOMIND_BOARD_STATUS_RX_GPIO;
constexpr int kBaud = CONFIG_ROBOMIND_BOARD_STATUS_BAUD;
constexpr int kIntervalMs = CONFIG_ROBOMIND_BOARD_STATUS_INTERVAL_MS;
constexpr int kMaxFiles = CONFIG_ROBOMIND_BOARD_STATUS_MAX_FILES;
constexpr const char* kFsRoot = "/sdcard"; // 已挂载 FAT；lvgl_fs 未 VFS 挂载不遍历
constexpr uint32_t kMaxFrame = 1u << 20;

void write_frame(const std::string& json)
{
    const uint32_t n = static_cast<uint32_t>(json.size());
    uint8_t hdr[4] = {
        static_cast<uint8_t>((n >> 24) & 0xff), static_cast<uint8_t>((n >> 16) & 0xff),
        static_cast<uint8_t>((n >> 8) & 0xff), static_cast<uint8_t>(n & 0xff)};
    uart_write_bytes(kUart, reinterpret_cast<const char*>(hdr), 4);
    uart_write_bytes(kUart, json.data(), json.size());
}

void collect_flash(board_status::Metrics& m)
{
    esp_partition_iterator_t it =
        esp_partition_find(ESP_PARTITION_TYPE_ANY, ESP_PARTITION_SUBTYPE_ANY, nullptr);
    for (; it; it = esp_partition_next(it)) {
        const esp_partition_t* p = esp_partition_get(it);
        board_status::FlashPart fp;
        fp.name = p->label;
        fp.offset = p->address;
        fp.size = p->size;
        fp.used = 0; // 分区表不记录 used；非 fs 分区无 used 概念（UNKNOWN）
        m.flash.push_back(fp);
    }
    // 循环走到 it==null 才退出，IDF 此时已自动释放迭代器，无需手动 release
}

void collect_mem(board_status::Metrics& m)
{
    m.heap.total = heap_caps_get_total_size(MALLOC_CAP_INTERNAL);
    m.heap.free = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
    m.heap.largest_free_block = heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL);
    const size_t ps_total = heap_caps_get_total_size(MALLOC_CAP_SPIRAM);
    m.has_psram = ps_total > 0;
    if (m.has_psram) {
        m.psram.total = ps_total;
        m.psram.free = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
        m.psram.largest_free_block = heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM);
    }
}

void collect_tasks(board_status::Metrics& m)
{
    const UBaseType_t n = uxTaskGetNumberOfTasks();
    std::vector<TaskStatus_t> buf(n + 4);
    const UBaseType_t got = uxTaskGetSystemState(buf.data(), buf.size(), nullptr);
    for (UBaseType_t i = 0; i < got; ++i) {
        board_status::TaskStat t;
        t.name = buf[i].pcTaskName;
        t.high_water_mark = static_cast<uint64_t>(buf[i].usStackHighWaterMark) * sizeof(StackType_t);
        m.tasks.push_back(t);
    }
}

void walk_dir(const std::string& path, int depth, board_status::Metrics& m)
{
    if (depth > 4 || static_cast<int>(m.files.size()) >= kMaxFiles) return;
    DIR* d = opendir(path.c_str());
    if (!d) return;
    while (struct dirent* e = readdir(d)) {
        if (strcmp(e->d_name, ".") == 0 || strcmp(e->d_name, "..") == 0) continue;
        if (static_cast<int>(m.files.size()) >= kMaxFiles) break;
        const std::string full = path + "/" + e->d_name;
        struct stat st{};
        board_status::FileNode f;
        f.path = full;
        if (stat(full.c_str(), &st) == 0) {
            f.is_dir = S_ISDIR(st.st_mode);
            f.size = f.is_dir ? 0 : static_cast<uint64_t>(st.st_size);
        }
        m.files.push_back(f);
        if (f.is_dir) walk_dir(full, depth + 1, m);
    }
    closedir(d);
}

void collect_files(board_status::Metrics& m)
{
    struct stat st{};
    if (stat(kFsRoot, &st) == 0 && S_ISDIR(st.st_mode)) {
        walk_dir(kFsRoot, 0, m);
    }
}

// 读 host hello：非阻塞累积 [u32BE]+JSON，收到 hello 回 ack
void poll_hello(std::string& rx)
{
    uint8_t buf[256];
    const int n = uart_read_bytes(kUart, buf, sizeof(buf), 0);
    if (n > 0) rx.append(reinterpret_cast<const char*>(buf), n);
    while (rx.size() >= 4) {
        const uint32_t len = (uint8_t(rx[0]) << 24) | (uint8_t(rx[1]) << 16) |
                             (uint8_t(rx[2]) << 8) | uint8_t(rx[3]);
        if (len == 0 || len > kMaxFrame) { rx.clear(); return; }
        if (rx.size() < 4 + len) return;
        const std::string payload = rx.substr(4, len);
        rx.erase(0, 4 + len);
        cJSON* root = cJSON_Parse(payload.c_str());
        if (root) {
            cJSON* type = cJSON_GetObjectItem(root, "type");
            if (cJSON_IsString(type) && strcmp(type->valuestring, "hello") == 0) {
                write_frame(board_status::build_ack_json(true));
            }
            cJSON_Delete(root);
        }
    }
}

void task(void*)
{
    std::string rx;
    for (;;) {
        poll_hello(rx);
        board_status::Metrics m;
        collect_flash(m);
        collect_mem(m);
        collect_tasks(m);
        collect_files(m);
        write_frame(board_status::build_status_json(m));
        vTaskDelay(pdMS_TO_TICKS(kIntervalMs));
    }
}

} // namespace

void board_status_start()
{
    const uart_config_t cfg = {
        .baud_rate = kBaud,
        .data_bits = UART_DATA_8_BITS,
        .parity = UART_PARITY_DISABLE,
        .stop_bits = UART_STOP_BITS_1,
        .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
        .rx_flow_ctrl_thresh = 0, // 不用硬件流控，阈值填 0（结构体要求每个字段都有值）
        .source_clk = UART_SCLK_DEFAULT,
        .flags = {}, // 睡眠前不备份寄存器，默认省电行为
    };
    if (uart_driver_install(kUart, 2048, 2048, 0, nullptr, 0) != ESP_OK) {
        ESP_LOGE(TAG, "uart_driver_install failed");
        return;
    }
    uart_param_config(kUart, &cfg);
    uart_set_pin(kUart, kTx, kRx, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE);
    if (xTaskCreate(task, "board_status", 4096, nullptr, 5, nullptr) != pdPASS) {
        ESP_LOGE(TAG, "xTaskCreate failed");
        return;
    }
    ESP_LOGI(TAG, "started uart=%d baud=%d interval=%dms", kUart, kBaud, kIntervalMs);
}

#else // !CONFIG_ROBOMIND_BOARD_STATUS_ENABLED

void board_status_start() {} // 关闭时为空操作，默认固件行为不变

#endif