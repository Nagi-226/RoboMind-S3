# RoboMind-S3

**ESP32-S3 上的项目显示终端与 PPM 感知节点。** 当前固件提供 LVGL 五页终端与鲸鱼娘、GPT 白龙娘、Claude 大小姐三套沉浸界面，通过 VVOS 与 PC 双向通信，显示项目状态、LanChat 消息和 AI 逐句字幕，并播放回答语音。

这是个人独立项目：在 MCU 上验证感知、互通、资源预算和运行状态的可行边界。当前板端交互以显示和收件箱为主。

> 当前状态：2026-11-29。三位 AI 各自私聊并共享实时状态。四人群可由 Nagi_226 的黑底静态圆形头像开场，DS 从自己的第一条回复开始出场。第 101 轮实板完成 13 页字幕与语音，9 次页间连续播放。SD 挂载默认关闭。

## 当前能力

| 能力 | 当前状态 |
|---|---|
| 五页项目终端 | 默认启动为总览 / 收件箱 / PPM / VVOS 链路 / 设备状态 |
| 只读查询反馈 | 经 VVOS 返回感知 / 链路 / 设备快照；Console 在 LanChat 原会话回复，帮助由 PC 处理 |
| 中文显示 | Noto CJK Flash 字库；固定 UI 缺字为 0，可切换英文并保存偏好 |
| 消息接收 | UTF-8 正文、有界收件箱、详情 / 滚动 / 本地已读、判重与显示回执 |
| 双向 VVOS | 一条 TCP 连接传输感知状态、显示消息和页面控制；接收不依赖 PPM 新帧 |
| 摄像头 / PPM 链路 | camera init=ESP_OK；最终运行记录 1,400+ 帧，run_fail / encode_fail / fb_null 为 0 |
| LCD 刷新 | 内部 5,120 字节 DMA 单缓冲，DMA 完成后释放 LVGL 刷新 |
| 状态 UART | board_status 已编译 / 烧录并启动；UART1 TX43 / RX44，避开摄像头引脚 |
| 触摸 | 当前读取仍为空实现，芯片 / 接线 / 校准尚待确认；页面从 PC 控制 |
| AI 状态问答 | PC / Console 调用外部模型，板端提供实时快照；历史 chat_ui / chat_engine 源码保留，当前启动使用项目终端 |
| 沉浸画面 | DS 大肥鱼深蓝、GPT 白龙娘银白、Claude 大小姐铜橙；各有启动图和表情，状态均用中文。群主 Nagi_226 的黑底静态头像只在读提问时切入。 |
| 扬声器输出 | ES8388 / I2S，16 kHz mono 16 位 PCM，64 KiB PSRAM 缓存；配套 Console 支持下一页提前入队，实板连续播放对照测试无欠载。见[群主画面与翻页复测](docs/claude-display.md#群主画面与翻页复测)。 |
| 其他模块 | TF 卡与旧 AudioIO / 本地命令仍为历史实现；麦克风未接入本轮语音链路 |

`no_target=1400` 是无目标时的运行记录，证明采集 / 上报继续工作，不能作为识别或疲劳算法准确度验收。ZAO_MINI 当前未实际接入，界面如实显示未接入。

## 实板与资源配置

本机开发环境已升级为 **ESP-IDF 6.0.1**，完整构建、COM3 烧录和真实查询通过。`tools/idf-terminal.ps1` 默认使用新 SDK 和独立 `build_terminal_idf6/`，原 5.2.7 环境保留；适配、路径、构建和恢复说明见 [SDK 升级记录](docs/esp-idf6-upgrade.md)。

在 LanChat 私聊 `RoboMind-S3_DS`、`RoboMind-S3_GPT` 或 `RoboMind-S3_Claude` 可自然询问感知、链路和设备状态，由 Console 查询实板并交给模型解释。完整回答留在原私聊；各角色账号登录时，发送消息会按账号切换板端角色。现有配置群仍可用 `/AI 问题` 向主账号提问。板端只提供实时快照、界面与声音；设定、操作和复现见[白龙娘显示说明](docs/gpt-dragon-display.md)和 [Claude 娘显示说明](docs/claude-display.md)。

配有讨论群的新版 Console 支持 `/讨论 问题`：板端先由鲸鱼娘代读群主提问，再按 DS → GPT → Claude 播放四人群的三条回复。三人群仍按 DS → GPT → DS 播放。配置和兼容要求见 [Console 四人讨论](https://github.com/Nagi-226/RoboMind_Console/blob/master/docs/ai-status-chat.md#claude-私聊与四人讨论)。

本轮验证硬件为 ESP32-S3（双核 240MHz、16MB Flash、8MB Octal PSRAM），ST7789 LCD 横屏 **320×240**，OV5640 摄像头。

播放中爆音 / 断续的定位、缓冲修改与固定音源结果见[音质优化记录](docs/audio-quality-20261124.md)。完整 PCM 与诊断不能作为听音验收。

- **Wi-Fi 仅支持 2.4GHz**。本机 5GHz 与板端 2.4GHz 在同一路由器局域网已验证互通。
- 摄像头先于 Wi-Fi 初始化；摄像头 DMA 配置上限 16KiB，实际缓冲 15,360 字节。
- 专用状态 UART1 默认 TX43 / RX44 / 115200。GPIO17 / 18 保留给摄像头 D6 / D7。
- 本轮用 CH340（COM5）仅刷应用分区，USB Serial/JTAG（COM3）用于采集启动日志。外接 UART1 状态口独立。端口编号随机器变化，刷写前须核对设备及生效配置。

首次终端烧录出现 LCD / 摄像头 DMA 内存不足与 UART 引脚冲突，已修复后重新烧录和验收。旧单向上报阶段的堆 / 最大连续块数据属于历史基线，不作为当前终端的资源余量。

## PC 与板端的关系

```mermaid
flowchart LR
    Camera[摄像头] --> PPM[PPM 感知]
    PPM --> S3[RoboMind-S3 终端]
    S3 <-->|VVOS 11 字段 / TCP 9000| Console[RoboMind-Console 后台桥]
    Console <--> Server[LanChat 服务端]
    Server <--> Client[LanChat Qt 主窗口]
```

网络上板端只承担 VVOS 协议。LanChat 登录、JSON、私聊 / 群告警和消息投递由 Console 桥承担；专用 UART 的 board_status JSON 是独立的 DiskPulse 状态通道。

- **上行**：摄像头 → PPM → Console → LanChat 私聊 / 群告警。
- **下行**：PC 文字消息 → LanChat 服务端 → Console → S3 收件箱 → 显示回执。
- **页面操作**：登录 LanChat 后 **左下角齿轮 → 设置 → 板端连接 → 板端页面**；无需另外打开 Console 窗口。
- **沉浸模式**：同一设置页的「板端角色 · 沉浸模式」可手动选角色、返回五页终端、测试短音及停止。角色、模式和 10–50% 音量保存在 NVS。立绘在本机生成，`LV_COLOR_16_SWAP` 必须与固件一致；未提供某个角色的私有立绘时，客户端会禁用对应主题的切换入口。

配套仓库：[RoboMind-Console](https://github.com/Nagi-226/RoboMind_Console)、[LanChat-Next](https://github.com/Nagi-226/LanChat-Next)、[Virtual-Vehicle-OS](https://github.com/Nagi-226/Virtual-Vehicle-OS)、[PPM](https://github.com/Nagi-226/PPM)。

## 五页与消息边界

| 页面 | 内容 |
|---|---|
| 总览 | 感知摘要、最新消息、链路与资源状态 |
| 收件箱 | 消息列表、详情、上一条 / 下一条、正文滚动、本地已读 |
| PPM | 感知结果、有效性和退化信息 |
| VVOS 链路 | PC 连接与收发状态 |
| 设备 | 内部堆 / PSRAM 和模块接入状态 |

- 正文最多 **384 字节 UTF-8**；板端最多 **8 条**消息。优先淘汰已读，全为未读时拒收。
- 同次开机的断线重连保留收件箱；设备重启后清空。
- `accepted` 为进入收件队列；`rendered` 为可见预览或详情经过 LVGL 刷新并完成 LCD DMA，不表示人已读或一次显示了全文。
- 中文基本汉字、常用标点可显示；emoji / 扩展汉字等缺字显示 `[?]`，原始消息字节保留。英文选项不会翻译消息正文。
- PC 图片、表情包和文件扩展采用独立附件通道，不向此有界收件箱传输附件。

PC 操作说明：[LanChat 板端面板](https://github.com/Nagi-226/LanChat-Next/blob/master/docs/board-panel.md)。

## 构建与烧录

### 依赖

- ESP-IDF 6.0.1 为当前版本，原 5.2.7 环境与构建保留。
- PPM 仓库需要与本仓库放在同一级目录；组件与配置文件直接引用其源码。本轮使用 PPM `625fbf4`。
- LVGL 8 与 esp32-camera 通过 [main/idf_component.yml](main/idf_component.yml) 声明。
- 正文 / UI 生成字库已提交，不需要为普通构建重新下载或生成字体。
- 相机 SCCB 使用 `CONFIG_SCCB_HARDWARE_I2C_DRIVER_LEGACY=y`，与当前 XL9555 / 相机总线匹配。5.4+ 的新默认驱动会产生启动冲突，defaults 和本机脚本已选择兼容项；不要关闭 SDK 冲突检查。

```text
workspace/
├── PPM/
└── RoboMind-S3/
```

### 常规 ESP-IDF 终端

激活 ESP-IDF 环境后，在 RoboMind-S3 目录执行：

```bash
idf.py -B build_terminal_idf6 set-target esp32s3
idf.py -B build_terminal_idf6 menuconfig
idf.py -B build_terminal_idf6 build
idf.py -B build_terminal_idf6 -p <serial-port> flash monitor
```

menuconfig 中配置本机 **2.4GHz Wi-Fi**、实际显示 / 摄像头引脚和 PC 地址。终端运行不需要 AI API Key。

| 配置 | 默认 | 用途 |
|---|---|---|
| `CONFIG_ROBOMIND_PPM_PRODUCER_ENABLED` | n | 启动感知生产任务 |
| `CONFIG_ROBOMIND_TCP_CLIENT_ENABLED` | n | 启动双向 VVOS 连接；PPM 关闭时仍可接收显示消息 |
| `CONFIG_ROBOMIND_TCP_CLIENT_HOST` | Kconfig 值 | 修改为运行 Console 的 PC IPv4 地址 |
| `CONFIG_ROBOMIND_TCP_CLIENT_PORT` | 9000 | Console 监听端口 |
| `CONFIG_ROBOMIND_BOARD_STATUS_ENABLED` | n | 独立 UART 的 DiskPulse 状态任务 |

两个网络 / 感知开关控制对应任务，默认界面仍为项目终端。`sdkconfig.defaults` 的 Wi-Fi / API 字符串为占位值；本机真实 `sdkconfig` 不入库。

### 本机 Windows 辅助脚本

```powershell
.\tools\idf-terminal.ps1 -Action build
.\tools\idf-terminal.ps1 -Action flash -Port COM3
.\tools\idf-terminal.ps1 -Action monitor -Port COM3
```

脚本默认使用 `build_terminal_idf6/` 与本机 EIM 登记的新 SDK / Python 路径，首次复制本地 sdkconfig，并固定兼容 I2C 选项。`-IdfVersion 5.2.7` 使用旧 `build_terminal/`；不同安装位置需要调整脚本 / EIM 登记或使用常规 ESP-IDF 环境。COM3 只代表本轮设备，其他机器使用实际端口。不要同时构建两个 SDK，以免组件锁文件冲突。

## 中文字库

内置 Noto Sans CJK SC 字体，正文 16px、固定 UI 12px。最新覆盖检查：正文 **21,197** 个映射，UI **184** 个映射，两者固定 UI 缺字列表均为空。

```powershell
py tools/generate_terminal_fonts.py --check
```

修改固定 UI 中文后重生成 12px 子集并检查覆盖。字体来源、SHA256、lv_font_conv 版本和重生成步骤见 [main/fonts/README.md](main/fonts/README.md)；字体遵循 [SIL OFL 1.1](main/fonts/OFL.txt)。

## 验收与后续

### 中文终端历史验收（2026-11-21）

- 完整 ESP-IDF 构建成功，固件 2,699,568 字节；COM3 烧录各段校验通过。
- UTF-8 / 转义 / 尺寸 / 坏帧 / 拆包粘包 / ACK / 导航白名单的 host 检查通过。
- 实际 LanChat → Console → S3 中文消息 ID 4 / 5 的 `rendered`、五页、详情、滚动、本地已读和语言切换通过。
- 最终持续运行窗口记录 1,400+ 帧，未出现 abort / Guru Meditation / LCD DMA 内存错误。
- 同步验证 Console 上行 **6/6**、独立下行，以及 Qt **10/10**；正式客户端和 Console 部署 SHA256 对应构建产物。

完整判据、日志摘要与恢复路径：[docs/terminal_v1_acceptance.md](docs/terminal_v1_acceptance.md)。日志和旧全量固件备份保留本机，备份含设备配置。

### 尚未完成

- **异地 Tailscale 两机验收**：PC 本机安装 / 在线 / 虚拟地址接入已完成，S3 保持本地 2.4 GHz Wi-Fi → Console；第二台异地 PC 的连接与传输待验。
- **语音与小智通用 AI**：文字模型问答已由 PC / Console 实施，后续验证 ES8388 录放音、ASR / TTS、小智激活与协议 / MCP、OV5640 相机适配。历史 chat_engine 仍未在正常终端启动中启用。
- 用户后续界面布局优化；当前初版已应用。
- 触摸芯片 / 接线 / 校准及交互实现。
- 物理屏幕字体观感、背光、颜色的照片 / 人眼目检。
- DiskPulse 通过 UART43/44 的实际 status 收帧与 hello→ack。
- 断开路由器后的完整离线开机验证、多板接入与 ZAO_MINI 实际集成。
- 日志出现过一次非致命摄像头 EV-EOF-OVF，随后继续采集；摄像头时序优化需后续验证。

**2026-11-22 查询验收**：协议 host test、完整构建与 COM3 同产物烧录通过；真实 LanChat 服务端 / Console / S3 验证四项私聊及一次群聊。TCP 栈扩为 6144 字节（新增运行期 2 KiB），实测查询余量 2352 字节；protocol/TCP 可写静态区仍为 24 字节。当前感知样本为未计算，通信通过不代表算法准确度通过。协议与边界：[查询协议](docs/status-query-protocol.md)。

**2026-11-23 文字 AI**：Console 每轮查询三类实板快照后调用模型，真实三次回答验证了状态解释、追问、群路由与单次持久化；数据未计算 / 模块未接入如实保留。两种接口模拟器、原查询回归、Qt 14/14 和配置 / 导航验证通过。模型测试先使用原 SDK 实板；新 SDK 的独立运行与查询验收见 [SDK 升级记录](docs/esp-idf6-upgrade.md)。

**2026-11-23 SDK 6.0.1 实板**：最终固件 2,724,832 字节，四段烧录校验通过；28 秒复位日志确认中文五页、相机、Wi-Fi 与 200 帧连续采集，无崩溃 / 内存错误。四项私聊加一次群聊的 5 条查询回复持久化且无重复，TCP 栈最小余量 3172 字节；首次升级的 I2C 驱动冲突已修复。

当前进度及下一步：[跨仓实施清单](https://github.com/Nagi-226/LanChat-Next/blob/master/docs/next-steps-20261122.md)。后续为 Tailscale 异地双机、语音与小智通用 AI。

## 目录与历史

```text
main/main.cpp          当前启动入口
main/device_ui.*        五页界面、收件箱与显示回执
main/terminal_tcp.cpp  双向 VVOS pump
main/terminal_protocol.* 显示消息、页面命令与回执协议
main/wire_codec.*      PPM 感知信封编码
main/display_driver.*  ST7789 / LVGL / DMA 刷新
main/board_status*     专用 UART 资源状态
main/fonts/            生成字库、来源与 OFL 许可
components/ppm/        旁边 PPM 仓库的 IDF 组件接入
tools/                 构建、协议验证、字体与串口日志工具
docs/                  实板验收、协议联动和历史规划
```

历史 AI / 音频 / 拍照规划保留在 [docs/version_roadmap.md](docs/version_roadmap.md)，跨仓协议联动见 [docs/PROJECTS.md](docs/PROJECTS.md)。当前正常启动和实际完成项以本 README 及终端验收文档为准。

MIT © 2026 Nagi-226。Noto 字体许可独立遵循 SIL OFL 1.1。
