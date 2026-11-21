// board_status_json.h —— 板端 status 帧的纯 JSON 构建（无 ESP 依赖，host 可单测）。
// 字段名与 DiskPulse src/client-qt? 不——与 DiskPulse src-tauri/src/device/metrics.rs 一一对应：
//   flash[].name/offset/size/used · heap/psram.total/free/largest_free_block
//   tasks[].name/high_water_mark · files[].path/size/type("dir"/"file")
// 帧外层 [u32 大端长度]+JSON 由 board_status.cpp 负责（传输层），本文件只产 JSON。
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace board_status {

struct FlashPart {
    std::string name;
    uint64_t offset = 0;
    uint64_t size = 0;
    uint64_t used = 0; // 非文件系统分区无 used 概念，填 0（UNKNOWN，见报告）
};

struct MemStats {
    uint64_t total = 0;
    uint64_t free = 0;
    uint64_t largest_free_block = 0;
};

struct TaskStat {
    std::string name;
    uint64_t high_water_mark = 0; // 字节
};

struct FileNode {
    std::string path;
    uint64_t size = 0;
    bool is_dir = false;
};

struct Metrics {
    std::vector<FlashPart> flash;
    MemStats heap;
    bool has_psram = false;
    MemStats psram;
    std::vector<TaskStat> tasks;
    std::vector<FileNode> files;
};

// 产 status 消息 JSON 字符串（含 "type":"status"）
std::string build_status_json(const Metrics& m);
// 产 ack 消息 JSON 字符串（回应 host hello）
std::string build_ack_json(bool ok);

} // namespace board_status