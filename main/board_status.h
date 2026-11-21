// board_status.h —— 板端状态上报（S3 → DiskPulse 串口）。
// 协议与 DiskPulse device 模块同构：[u32 大端长度]+JSON；消息 hello/status/ack。
// 板端周期发 status；收到 host hello 回 ack。字段名见 board_status_json.h。
#pragma once

// 由 main.cpp 在 app_init 调用；CONFIG_ROBOMIND_BOARD_STATUS_ENABLED=n 时为空操作。
void board_status_start();