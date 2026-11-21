# RoboMind-S3 项目显示终端初版验收

日期：2026-11-21。用户确认初版原型后，已实施、部署并烧录当前 COM3 的 ESP32-S3。

## 改了什么

| 文件 / 模块 | 改动 |
|---|---|
| S3 `main/main.cpp`、`device_ui.*` | 替换正常启动的 AI 对话界面；总览、收件箱、PPM、VVOS、设备五页；消息详情、滚动、本地已读、中英文偏好 |
| S3 `main/fonts/`、`tools/generate_terminal_fonts.py` | OFL 中文字体，16px 正文完整基本汉字范围、12px 固定 UI 子集；检查实际生成的 cmap |
| S3 `terminal_protocol.*`、`terminal_tcp.cpp` | 有界 UTF-8 解码、百分号转义、11 字段 VVOS 信封、拆包粘包、双向 TCP、判重、收件队列和显示回执 |
| S3 `display_driver.cpp` | LCD DMA 完成后才释放 LVGL 刷新；内部 DMA 8 行单缓冲，避免 PSRAM 隐式复制需要的大连续块 |
| S3 `sdkconfig.defaults`、`main/Kconfig.projbuild` | 字体大表、FreeRTOS 任务快照；摄像头 DMA 分块改为 16KiB 上限；状态 UART1 改到 TX43/RX44，避开摄像头 D6/D7 的 GPIO17/18 |
| Console `src/lanchat_sink.*`、`display_bridge.*` | 真实 LanChat 登录后接收私聊 / 配置群消息，经 VVOS 转送；accepted/rendered/rejected/expired 投递状态、重发、队列上限、项目状态 |
| Console `src/main.cpp`、`mainwindow.*` | 原子状态文件、板端消息独立分派；本机页面控制请求；Windows 状态文件临时锁定时重试，持续写失败仍退出 |
| LanChat Qt `app/board_connection.*`、`ui/board_connection_panel.*` | 复用已有专用桥账号；主窗口嵌入面板，内容居中且最大宽度 960 逻辑像素；“发送到板端”；按服务端 echo 的真实 ID 关联显示回执；页面、详情、滚动、已读和语言控制；配置区域可滚动 |
| LanChat Qt `ui/main_window.cpp` | 自己发送消息的 echo 按接收者归档 / 匹配会话；统一由 echo 更新消息列表，修复私聊 / 群聊重复气泡；连续相同正文仍保留两条 |
| LanChat 启动、部署与图标 | 正式客户端和 Console 复制到本机部署目录；两处桌面快捷方式更新，圆滑图标角外白底已透明化 |

板端继续只讲 VVOS，链路为 **LanChat 客户端 → 现有服务端 → Console → VVOS → S3**。
本轮沿用现有 LanChat 服务端和 Virtual-Vehicle-OS 协议实现。提交范围包含固件直接依赖的板端状态源码及对应 host 测试；LanChat 服务端和旧客户端的既有改动继续留在工作区。

## 交互与边界

- 板端显示真实模块状态；ZAO_MINI 明确显示“未接入”。PPM 没有有效目标时显示未计算，不冒充疲劳判断结果。
- 当前触摸读取仍是原有空实现，实际芯片 / 接线 / 校准尚未确认。初版从本机“板端连接”面板控制页面、详情和已读。没有声称触摸可用。
- 消息正文最多 384 字节 UTF-8；板端最多 8 条，优先淘汰已读，全为未读则拒收。重连可保留同一次开机的收件箱，设备重启后清空。
- `accepted` 表示进入收件队列；`rendered` 表示可见消息预览或详情经过 LVGL 刷新并完成 LCD DMA。它不代表人读过消息。整段正文可通过详情滚动查看。
- 中文基本汉字和常用标点有字形；emoji、扩展汉字等范围外字符显示 `[?]`，原始正文仍保留。英文选项不会翻译消息。
- ESP32-S3 的无线硬件仅支持 2.4GHz；本机 5GHz 与板端 2.4GHz 在同一路由器局域网已验证互通。

## 判据与实际输出

| # | 命令 / 验证 | 实际关键输出 | 退出码 |
|---|---|---|---|
| 字体 | IDF Python `tools/generate_terminal_fonts.py` | UI CJK 89 个；UI12 184 个映射、CJK16 21197 个映射；两者 `missing_ui: []` | 0 |
| 固件构建 | `tools/idf-terminal.ps1 -Action build` | `Project build complete`；bin 2,699,568 字节，4MiB app 分区剩余约 36% | 0 |
| 固件协议 | MinGW 编译并运行 `terminal_protocol_host_test.exe` | `PASS terminal protocol: UTF-8, escaping, bounds, malformed frames, fragmentation, coalescing, ACK framing`；另覆盖导航白名单 | 0 |
| Console | `cmake --build build --target robomind-console deploy` | 正式产物 `build/dist/RoboMindConsole.exe` | 0 |
| 告警上行回归 | 前阶段保存的独立假服务端 6 个运行用例 | `PASS 6/6 runtime cases`，群、私聊、双发、去抖、无目标通过 | 0 |
| 下行桥 | `py tools/test_display_bridge.py` | `PASS display bridge: navigation/view receipt, receive-only login, Chinese/escaping, fragmented ACK, retry, dedup, recipient filter, size bound, reconnect` | 0 |
| Qt 构建 | `cmake --build build-qt -j 8` | 三个正式 / 相关测试目标完成链接；保留既有 demo narrowing 警告 | 0 |
| Qt 回归 | `ctest --test-dir build-qt --output-on-failure` | `100% tests passed, 0 tests failed out of 10`；包含主窗口嵌入和私聊 / 群聊 echo 回归 | 0 |
| Qt 新面板 | 真实 Session + 独立假网络回应 + 假 Console 子进程 | UTF-8 长度预禁用、发送、服务端分配 ID 关联、accepted/rendered 显示、导航请求 | 0 |
| 部署 | `scripts/deploy-qt.ps1 -SkipBuild -QtDir D:/Qt/6.10.3/mingw_64` | `[DONE] 已部署`，两处桌面快捷方式更新 | 0 |
| 烧录 | `tools/idf-terminal.ps1 -Action flash -Port COM3` | 各段 `Hash of data verified`、`Hard resetting via RTS pin`、`Done` | 0 |
| 实际中文消息 | Qt 新面板 → 本机真实 LanChat → 部署版 Console → COM3 实板 | `PASS live Qt panel -> LanChat -> Console -> ESP32-S3: Chinese rendered, details, read, project pages, language switch` | 0 |
| 重启后再次下行 | 相同真实链路，逐个核对导航请求 ID 的实际板端页面状态 | 服务端消息 **5**，`rendered`、pending=0、rejected=0、decode_failures=0；五页 / 详情 / 滚动 / 本地已读 / 双语言通过 | 0 |
| 部署一致性 | 构建版与部署版 SHA256 比较 | 客户端及 Console 分别完全相同 | 0 |
| 图标 / 快捷方式 | PNG alpha 与 .lnk 目标读取 | 四角 alpha 均为 0，内部 alpha=255；快捷方式目标均为正式部署 exe | 0 |
| 工作区 | 三仓 `git diff --check` | 无空白错误；仅既有 Windows 换行提示 | 0 |

### 实际重启日志

```text
terminal: RoboMind-S3 terminal boot version=1
terminal: UI ready pages=5 language=zh glyph_missing=0 mailbox_psram=13956
terminal: camera init=ESP_OK
terminal: mem after_camera internal_free=137696 largest=106496 psram_free=8205236
board_status: started uart=1 baud=115200 interval=1000ms
terminal: mem after_tcp internal_free=50624 largest=21504 psram_free=8134084
terminal: Wi-Fi ready=1
terminal: mem after_wifi internal_free=50244 largest=21504 psram_free=8133260
terminal_tcp: connected 192.168.101.4:9000
[producer] frames=1400 ok=1400 run_fail=0 encode_fail=0 fb_null=0 no_target=1400 with_target=0
[producer] stack high_water=2452B free of 6144B peak=3692B
```

这证明初始化与真实采集 / 上报运行正常；`no_target` 不能作为识别能力或疲劳算法准确度验收。
最终重启和后续运行窗口未出现 LCD `ESP_ERR_NO_MEM`、abort、Guru Meditation 或 Backtrace。
记录到一次非致命的摄像头 `EV-EOF-OVF`，后续采集仍继续且 `run_fail=0 / fb_null=0`；该摄像头时序问题留在感知链路后续优化。

## 实机发现及修复

第一次烧录的构建虽通过，实板发生 LCD 临时 DMA 分配不足和摄像头 30KiB 连续块不足。
原状态 UART 的 17/18 引脚也与摄像头重叠，噪声导致既有 RX 字符串增长并最终触发分配失败。
修复为内部 5,120 字节 LCD DMA strip、摄像头优先初始化、15,360 字节实际摄像头 DMA 缓冲、专用 UART43/44。
修复后重新构建、烧录、重启、真实下行和后续运行验收通过；没有将失败版本作为完成结果。

## 证据与恢复

- S3 `build/terminal-validation/`：font-coverage.json、idf-build-dma-fix.log、idf-flash-dma-fix.log、board-reboot-final.log、board-runtime-final.log。
- Console `build/lanchat-group-check/`：terminal-console-latest.log、terminal-display-latest.log、terminal-alert-regression.log。
- LanChat `build-qt/`：terminal-client-final.log、terminal-client-tests-final.log、terminal-deploy.log、terminal-live-result-final.json、terminal-live-panel-final.png。
- 旧固件完整备份：S3 `build/terminal-validation/backups/pre-terminal-flash.bin`，16,777,216 字节。
  备份包含本机设备配置，应留在本机。另保留 previous-local-app.bin、previous-sdkconfig。
- 字库源与生成器信息、OFL 许可见 `main/fonts/README.md`。之后修改固定 UI 中文时重新生成 UI12 并检查覆盖。

## 我没把握的地方

没有用照片或人眼目检物理板端屏幕，因此字体观感、背光与颜色效果仍需用户现场查看。
本轮确认了 UTF-8 解码、字形覆盖、LVGL / LCD DMA 完成回执和真实消息 ID 对应关系；PC 导出截图只证明本机面板。
没有新增触摸接线 / 校准、没有进行断开路由器的完整离线开机试验，也没有验证外接 UART 转 USB 的 DiskPulse 实际收帧。
状态 UART43/44 是专用外接接口，COM3 仍为 USB Serial/JTAG 日志口。
