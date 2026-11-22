# RoboMind-S3

**ESP32-S3 上的项目显示终端与 PPM 感知节点。** 当前固件使用 LVGL 五页界面，通过 VVOS 与 PC 双向通信，在小屏展示项目状态和 LanChat 下发的文字消息。

这是个人独立项目：在 MCU 上验证感知、互通、资源预算和运行状态的可行边界。当前板端交互以显示和收件箱为主。

> 当前状态：2026-11-21。中文终端初版已应用到 COM3 实板，功能提交为 `7ad1629`。完整构建、烧录校验、中文下行和页面控制通过；触摸交互和屏幕光学目检仍待完成。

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
| AI 对话 | 历史 chat_ui / chat_engine 源码保留；当前正常启动使用项目终端 |
| 其他模块 | 音频、TF 卡和旧本地命令保留历史实现；本轮未验收这些功能 |

`no_target=1400` 是无目标时的运行记录，证明采集 / 上报继续工作，不能作为识别或疲劳算法准确度验收。ZAO_MINI 当前未实际接入，界面如实显示未接入。

## 实板与资源配置

本轮验证硬件为 ESP32-S3（双核 240MHz、16MB Flash、8MB Octal PSRAM），ST7789 LCD 横屏 **320×240**，OV5640 摄像头。

- **Wi-Fi 仅支持 2.4GHz**。本机 5GHz 与板端 2.4GHz 在同一路由器局域网已验证互通。
- 摄像头先于 Wi-Fi 初始化；摄像头 DMA 配置上限 16KiB，实际缓冲 15,360 字节。
- 专用状态 UART1 默认 TX43 / RX44 / 115200。GPIO17 / 18 保留给摄像头 D6 / D7。
- COM3 为本轮 USB Serial/JTAG 烧录和日志口，独立于外接 UART 状态口。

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
- **页面操作**：LanChat 主窗口 **板端连接 → 板端页面**；无需另外打开 Console 窗口。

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

- ESP-IDF 5.2.7 为本轮验证版本。
- PPM 仓库需要与本仓库放在同一级目录；组件与配置文件直接引用其源码。本轮使用 PPM `625fbf4`。
- LVGL 8 与 esp32-camera 通过 [main/idf_component.yml](main/idf_component.yml) 声明。
- 正文 / UI 生成字库已提交，不需要为普通构建重新下载或生成字体。

```text
workspace/
├── PPM/
└── RoboMind-S3/
```

### 常规 ESP-IDF 终端

激活 ESP-IDF 环境后，在 RoboMind-S3 目录执行：

```bash
idf.py -B build_terminal set-target esp32s3
idf.py -B build_terminal menuconfig
idf.py -B build_terminal build
idf.py -B build_terminal -p <serial-port> flash monitor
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

脚本使用 `build_terminal/` 和本机 `D:\Espressif` 工具链路径；不同安装位置需要调整脚本或使用常规 ESP-IDF 环境。COM3 只代表本轮设备，其他机器使用实际端口。

## 中文字库

内置 Noto Sans CJK SC 字体，正文 16px、固定 UI 12px。最新覆盖检查：正文 **21,197** 个映射，UI **184** 个映射，两者固定 UI 缺字列表均为空。

```powershell
py tools/generate_terminal_fonts.py --check
```

修改固定 UI 中文后重生成 12px 子集并检查覆盖。字体来源、SHA256、lv_font_conv 版本和重生成步骤见 [main/fonts/README.md](main/fonts/README.md)；字体遵循 [SIL OFL 1.1](main/fonts/OFL.txt)。

## 验收与后续

### 本轮已验收（2026-11-21）

- 完整 ESP-IDF 构建成功，固件 2,699,568 字节；COM3 烧录各段校验通过。
- UTF-8 / 转义 / 尺寸 / 坏帧 / 拆包粘包 / ACK / 导航白名单的 host 检查通过。
- 实际 LanChat → Console → S3 中文消息 ID 4 / 5 的 `rendered`、五页、详情、滚动、本地已读和语言切换通过。
- 最终持续运行窗口记录 1,400+ 帧，未出现 abort / Guru Meditation / LCD DMA 内存错误。
- 同步验证 Console 上行 **6/6**、独立下行，以及 Qt **10/10**；正式客户端和 Console 部署 SHA256 对应构建产物。

完整判据、日志摘要与恢复路径：[docs/terminal_v1_acceptance.md](docs/terminal_v1_acceptance.md)。日志和旧全量固件备份保留本机，备份含设备配置。

### 尚未完成

- **异地 Tailscale 两机验收**：PC 本机安装 / 在线 / 虚拟地址接入已完成，S3 保持本地 2.4 GHz Wi-Fi → Console；第二台异地 PC 的连接与传输待验。
- **后续评估外部大模型 API**：为板端交互提供自然语言理解和自由对话。建议 PC / Console 管理模型调用与凭据，S3 提供真实状态、展示摘要；若直接调用 API，先验证 TLS、内存、超时和凭据保护。历史 chat_engine 未在正常终端启动中启用。
- 用户后续界面布局优化；当前初版已应用。
- 触摸芯片 / 接线 / 校准及交互实现。
- 物理屏幕字体观感、背光、颜色的照片 / 人眼目检。
- DiskPulse 通过 UART43/44 的实际 status 收帧与 hello→ack。
- 断开路由器后的完整离线开机验证、多板接入与 ZAO_MINI 实际集成。
- 日志出现过一次非致命摄像头 EV-EOF-OVF，随后继续采集；摄像头时序优化需后续验证。

**2026-11-22 查询验收**：协议 host test、完整构建与 COM3 同产物烧录通过；真实 LanChat 服务端 / Console / S3 验证四项私聊及一次群聊。TCP 栈扩为 6144 字节（新增运行期 2 KiB），实测查询余量 2352 字节；protocol/TCP 可写静态区仍为 24 字节。当前感知样本为未计算，通信通过不代表算法准确度通过。协议与边界：[查询协议](docs/status-query-protocol.md)。

当前进度及下一步：[跨仓实施清单](https://github.com/Nagi-226/LanChat-Next/blob/master/docs/next-steps-20261122.md)。四项查询已实施，后续为 Tailscale 异地双机验收和外部模型评估。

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
