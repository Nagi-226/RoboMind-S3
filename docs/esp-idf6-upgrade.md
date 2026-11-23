# ESP-IDF 6.0.1 升级与兼容

2026-11-23：本机安装官方稳定版 `v6.0.1`，用于后续小智集成；文字 AI 在 PC / Console 调用模型，S3 继续提供真实状态与五页终端。

## 本机环境

| 项目 | 路径 |
|---|---|
| SDK | `D:/Espressif/idf-6.0.1/v6.0.1/esp-idf` |
| 工具链 | `C:/Espressif/tools` |
| Python | `C:/Espressif/python_env/idf6.0_py3.12_env/Scripts/python.exe` |
| 环境激活 | `D:/Espressif/Initialize-Idf6.ps1` |
| EIM 登记 | `D:/Espressif/idf-6.0.1/eim_idf.json` |
| 新固件构建 | `build_terminal_idf6/` |
| 原 SDK | `D:/Espressif/frameworks/esp-idf-v5.2.7` |

使用：

```powershell
powershell -ExecutionPolicy Bypass -File tools/idf-terminal.ps1 -Action build
powershell -ExecutionPolicy Bypass -File tools/idf-terminal.ps1 -Action flash -Port COM3
# 显式选择旧环境
powershell -ExecutionPolicy Bypass -File tools/idf-terminal.ps1 -Action build -IdfVersion 5.2.7
# 在交互终端激活新环境
. D:/Espressif/Initialize-Idf6.ps1
idf.py --version
```

脚本默认选择 6.0.1。新 SDK 使用独立构建目录及本地 sdkconfig 副本，首次从本机 sdkconfig 继承设备配置；原 5.2.7 环境、配置及构建产物保留。构建会按选择的 SDK 重新解析 `dependencies.lock`，不要并行运行两个 SDK 的组件解析 / 构建。

新机器需先安装 ESP-IDF 并按实际路径调整脚本 / EIM 登记；没有本机 sdkconfig 时按原项目说明生成配置。真实 Wi-Fi 配置与固件备份留在本机，不提交。

## 适配内容

- IDF 6 将驱动公共依赖拆分，显式声明 GPIO、I2C、SPI、UART、I2S、SDMMC、SDSPI 组件；旧 IDF 分支保留 `driver` / `json`。
- 内置 JSON 被移除，6.0+ 通过组件管理器使用 `espressif/cjson`。
- LCD SPI bus handle 从旧 `void*` 转为整数，GPIO 字段使用 `gpio_num_t`；按 SDK 版本兼容。
- I2S 旧端口类型移除，端口常量采用自动类型推导。**音频仍未启用或验收 ES8388**。
- 当前 XL9555 / 相机仍使用与现有驱动匹配的旧 I2C 接口，IDF 6 仍支持。esp32-camera 在 5.4+ 默认选择新 SCCB 驱动，与旧驱动链接会在 `app_main` 前触发 `CONFLICT! driver_ng` / abort。选择官方 `CONFIG_SCCB_HARDWARE_I2C_DRIVER_LEGACY=y`，defaults 与辅助脚本已固定兼容选项，错误手工配置会在编译期报错；保持 `CONFIG_I2C_SKIP_LEGACY_CONFLICT_CHECK` 关闭。小智音频集成时再统一总线和新驱动。

## 构建与恢复证据

- 官方 `idf.py --version` 输出 `ESP-IDF v6.0.1`，Python / 工具环境检查通过。
- 兼容修复后的完整构建通过，应用大小 `0x2993e0`（2,724,832 字节），4 MiB app 分区剩余约 35%。
- 构建日志：`build/idf6-build.log`、`build/idf6-build-final.log`。第一次编译因历史 `i2s_port_t` 移除失败，修正后重新构建通过。
- 安装最初遇到 GitHub 长时间下载及 Python 下载尾部缺失；改用官方镜像、curl 续传，并按 v6.0.1 的 `tools/tools.json` 校验 SHA-256，未跳过校验或更改工具包。
- 6.0.1 刷写前完整备份：`build/idf6-validation/backups/pre-idf6-flash.bin`，另存原 sdkconfig。备份包含设备私有配置，只留本机。
- 首次 6.0.1 实板启动发现 I2C 新旧驱动冲突，串口及 ELF 回溯定位到 IDF 启动检查；修复后构建记录在 `build/idf6-validation/build-i2c-fix.log`。首次失败固件记录为 `boot-serial.log`，不能作为可用性证据。
- 最终固件 COM3 四段写入 / 哈希校验通过，日志 `build/idf6-validation/flash-i2c-fix.log`。应用 SHA-256：`30580964b490eaf8734d284d65962638e915d395a6b18317d24a99ec19f99722`。
- 最终复位后的 28 秒串口记录 `build/idf6-validation/boot-i2c-fix-serial.log`：bootloader / app 均为 `v6.0.1`；ST7789 / LVGL 成功，`UI ready pages=5 language=zh glyph_missing=0`，camera init=ESP_OK，Wi-Fi ready=1。200 帧全部采集 / 编码成功，run_fail / encode_fail / fb_null 为 0；无 abort / Guru / Backtrace / 内存不足。无目标记录不能代表感知算法准确度通过，物理屏幕观感仍待人眼确认。
- 真实 LanChat 服务端 / Console / S3 新 SDK 查询验收：四项私聊、一次群聊共 5 条单次回复持久化；requested=5、replied=5、pending=0、timeouts=0、invalid=0。TCP 查询栈最小余量 **3172 字节**；设备快照内部堆 61.6 KiB、最大连续块 44.0 KiB、PSRAM 7.75 MiB。证据在 Console `build/ai-validation/idf6-real-queries.json`、`idf6-query-serial.log` 与 `idf6-queries-final.log`。首轮测试因通用 Python 缺 pyserial 未运行查询，改用新 IDF Python 后 exit=0。

如需恢复升级前完整 Flash，先停止 LanChat 板端连接 / USB 日志采集，再用已安装的新环境工具写回备份：

```powershell
& 'C:/Espressif/python_env/idf6.0_py3.12_env/Scripts/python.exe' -m esptool --chip esp32s3 -p COM3 write-flash 0x0 build/idf6-validation/backups/pre-idf6-flash.bin
```

备份恢复路径已保留，本轮未执行恢复；当前板子运行的是验证通过的 6.0.1 RoboMind 终端。

升级 SDK 和构建通过不等于小智已经接入。小智激活 / 服务端协议、音频、唤醒、OV5640 与上游默认相机差异仍需后续适配。
