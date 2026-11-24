# 鲸鱼娘语音播放缓冲优化（2026-11-24）

用户已确认少女声线变换，反馈主要在说话时出现爆音或断续，停止后没有明显持续底噪。本轮沿用相同模型、16kHz PCM 和 20% 音量，检查传输和播放连续性。

**验收与发布**：用户于 2026-11-24 明确确认“音效合格”，批准将音质优化合入主分支。S3 播放改动 `5182434` 与 Console TCP 改动 `3298086` 随本轮 `master` 发布，README、声线说明与综合交接同步更新。

## 定位依据

同一段本机试听 WAV 为 16kHz / 单声道 / PCM16，6.908 秒、221,054 PCM 字节。数字峰值约 0.630，削波样本为 0，DC 接近 0，首尾接近 0。

旧播放链路只有 4,096 字节预缓冲（128ms），DMA 为 4×128 帧（32ms）。默认 PC TCP 的基线采样两次出现 `received=played` 且尚未接收完整段。仅在 PC 开启 TCP_NODELAY 后，采样未再出现这种缓存耗空，串口累计欠载仍为 16、没有增加。旧计数未按段重置，不能把 16 解释为基线这一次播放的新增次数。

这些结果支持先消除小包等待和扩充播放余量。发送完整、CRC 一致或诊断计数为 0，都不能替代实际听音。

## 已实施

| 项目 | 调整 |
|---|---|
| TCP | Console 接受连接与 S3 创建连接时均启用 TCP_NODELAY；保留缓存背压 |
| PCM 缓存 | 仍为 64 KiB PSRAM；开始和欠载后等待 24 KiB（768ms），短段接收完整即可播放 |
| I2S DMA | 8×256 帧（128ms），增加约 6 KiB 内部 DMA 缓冲；无数据时输出零 |
| 播放任务 | 保留 6,144 字节栈，优先级从 3 改为 4；I2S 写入阻塞等待 |
| 边界处理 | 段首尾、缓存耗尽前的边界采用 10ms 渐变；音量变化平滑，不改变音高 |
| 段尾 | 补齐最后一个 DMA 帧并等待约 148ms 队列排空后报告 `done`，防止段尾还未输出就进入下一段 |
| 诊断 | 每段重置 `underruns`、`dma_gaps` 和接收 PCM 的 CRC32；重复块不重复计入 |

字幕仍在 LCD 完成后播放。保持 ES8388 16bit Philips I2S、MCLK256fs 与原输出增益。更大的预缓冲可能增加首句等待，但无需等待长段完全接收。

`played` 仍为成功写入 I2S 的单声道字节数。`underruns` 表示运行中 PCM 缓存耗空并进入重新缓冲的次数；`dma_gaps` 是活跃流期间的 I2S 发送缓冲队列溢出事件数，排除初始填充与正常段尾等待，作为调度断档线索。它不是爆音的声学测量值。

## 实板结果

| 测试 | PCM 字节 / CRC32 | 欠载 / DMA 事件 |
|---|---|---|
| 优化后固定少女声音 | 221,054 / 3,791,003,735 | 0 / 0 |
| 中途人为停止发送 300ms | 相同，完整恢复 | 0 / 0 |
| 中途人为停止发送 3,000ms | 相同，完整恢复 | 1 / 66；一次重新缓冲后继续 |

3 秒停顿用于确认诊断和恢复机制会触发，不能称为无断续。每次重新开始的计数为 0。固定音频播放任务最低栈余量 3,268 字节。

本机证据目录：`build/audio-quality-20261124/`；`baseline.json`、`nodelay-only.json`、`optimized.json`、`optimized-pause300.json`、`optimized-pause3000.json`。音源及原始串口只在本机保留，不随源码发布。

媒体回归 `media-regression.json` 通过短音、错序 / 非法块拒绝、重复 / 旧段不重播、取消和返回五页；返回后内部堆 45,120 字节、最大连续块 32,768 字节，感知采样继续运行。真实 LanChat 服务端 / Console / 本地 VITS / S3 联调再次完成三段、425,764 PCM 字节，停止 / 新问题替换 / 退出模式及 5 条回复单次持久化通过，证据 `RoboMind-Console/build/ai-validation/audio-quality-chat.json`。

本机最终烧录应用 3,103,152 字节，SHA-256 `d711cdbad39d001a5e478d9b873535fa358b7eb3ea84df830f7032b03fbda03a`，Flash Hash 核验通过。用户试听验收的是这一已部署版本；本次发布更新源码与文档，沿用该固件及后台桥产物。

## 重现

使用具有 pyserial 的 ESP-IDF Python，暂时退出生产 LanChat / Console，释放板端 TCP 9000 与日志 COM 口；测试只向实板发送固定音源，不调用模型。

```powershell
& 'C:/Espressif/python_env/idf6.0_py3.12_env/Scripts/python.exe' tools/test_whale_audio_quality.py `
  --wav '<本机16kHz单声道PCM16.wav>' --output build/audio-quality/fixed.json `
  --nodelay --require-no-gaps
# 检查短时抖动
# 添加 --pause-ms 300，保留 --require-no-gaps
# 检查长时断档恢复
# 添加 --pause-ms 3000 --expect-rebuffer，移除 --require-no-gaps
```

本轮在 20% 音量下的用户听音验收已通过。后续更换声线或音频硬件时，在相同文本下复核声音与诊断；数字计数仅用于定位传输或调度问题。
