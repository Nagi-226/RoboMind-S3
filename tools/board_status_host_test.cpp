// board_status_host_test.cpp —— host 侧单测：board_status_json 产出的字段名
// 必须与 DiskPulse src-tauri/src/device/metrics.rs 的 wire 字段一一对应。
// 编译（host，不依赖 ESP）：
//   g++ -I main -I $IDF_PATH/components/json/cJSON \
//       tools/board_status_host_test.cpp main/board_status_json.cpp \
//       $IDF_PATH/components/json/cJSON/cJSON.c -o /tmp/bs_host_test
// 运行后由 python 交叉断言字段名（见 tools/check_board_status_fields.py）。
#include "board_status_json.h"

#include <cstdio>
#include <string>

int main()
{
    board_status::Metrics m;
    m.flash.push_back({"nvs", 0x9000, 0x6000, 0});
    m.flash.push_back({"lvgl_fs", 0x830000, 0x400000, 0});
    m.heap = {327680, 120000, 65536};
    m.has_psram = true;
    m.psram = {8388608, 4000000, 2097152};
    m.tasks.push_back({"ppm", 1024});
    m.tasks.push_back({"board_status", 2048});
    m.files.push_back({"/sdcard", 0, true});
    m.files.push_back({"/sdcard/a.txt", 512, false});

    std::printf("%s\n", board_status::build_status_json(m).c_str());
    std::printf("%s\n", board_status::build_ack_json(true).c_str());
    return 0;
}