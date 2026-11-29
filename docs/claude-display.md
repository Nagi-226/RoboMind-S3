# Claude 大小姐的板端沉浸界面

在 LanChat **设置 → 板端连接 → 连接与屏幕** 选择 **Claude 娘 · 铜橙**，或者向 RoboMind-S3_Claude 发送私聊。支持第三角色的固件在 ui/capabilities 广播 claude=1；Console 请求 immersion_claude，收到 persona=claude 的画面回执才播报。旧固件禁用第三个角色按钮。字幕和 16 kHz PCM 继续走原协议；角色切换会取消旧语音。开机恢复上次角色与音量。

320×240 屏幕左上角标题为「Claude 大小姐」，使用深橙至棕橙背景、铜橙高光和奶油色字幕区，区别于鲸鱼娘的蓝色和白龙娘的银白色。Claude 的语音由 PC 端的琴团长风格本地 VITS 合成；没有该声线时回退到 Windows 中文 TTS。

## 立绘来源

采用 [lmy414/ai-chan-sheets 第 11 套](https://github.com/lmy414/ai-chan-sheets/tree/220d256404e616158e9d1ef11fde759f08e31eec/设定图/11_Claude娘_Anthropic)。原角色形象与设定：ZipZipPipe；设定板整理：lmy414。遵循[上游版权说明](https://github.com/lmy414/ai-chan-sheets/blob/220d256404e616158e9d1ef11fde759f08e31eec/版权与授权.md)做本机非商业使用。原图、裁切头文件和带立绘的固件不随源码分发。

| 板端画面 | 上游素材 |
| --- | --- |
| 正在启动 | A01 正面 |
| 就绪 | B01 自然微笑 |
| 思考中 | B07 认真 |
| 播报中 | B06 闭眼轻笑 |
| 已离线／出错 | B02 平静 |

从固定提交下载「三视图」「表情」两张原图切片及「拼接布局与素材索引.json」，保存原目录层级：

    py -3.12 tools/generate_claude_assets.py "<第 11 套目录>" --preview build/claude-display/preview

转换脚本校验原文件哈希，输出私有头文件到 build/private-claude-assets。无该文件的构建不声明 Claude 显示能力。

## 2026-11-29 本机验证

- ESP-IDF 6.0.1 构建成功，应用 3,591,504 字节，4 MiB 分区余约 14%。含新标题的固件通过 COM5 仅刷应用分区并校验；COM3 确认 LCD、五页 UI、Wi-Fi 和 UART 状态上报启动，未挂载 SD。
- 三个 LanChat 账号连接同一块 S3。Claude 私聊通过微链取得真实回复，S3 确认 claude 界面和 5 段字幕、816,232 字节 PCM 全部完成。用户已现场确认本轮改名前的 Claude 界面和播报正常。
- 四人群实测中板端按鲸鱼娘代读提问、鲸鱼娘发言、白龙娘发言、Claude 娘总结的顺序完成 4 次播报，共 12 段字幕与 PCM，Claude 结尾 5 段用琴团长风格声线。
- 更新标题和 LanChat 头像后，在群 2002 发起断网提示讨论（#93）。三个回复依次入群历史；板端确认提问和三个回复的 13 段字幕全部渲染，13 段 PCM 全部播放，Claude 的 5 段仍使用琴团长风格声线。用户确认本轮验收通过。

## 群主画面与翻页复测

用 `py -3.12 tools/generate_nagi_asset.py "<本机头像目录>/6204.png"` 将 Nagi_226 的现用方形头像裁为带抗锯齿边缘的 128×128 圆形图。固件从 `build/private-nagi-assets/nagi_assets.h` 嵌入图像并通过 `nagi=1` 声明能力；Console 等待 `immersion_nagi` 的画面回执再播放提问。群主画面是黑底和静态圆形照片，不参与角色呼吸或表情切换，也不保存为开机主题。照片、生成的头文件及含照片的固件仅在本机使用。

ESP-IDF 6.0.1 构建并通过 COM5 仅刷应用分区，COM3 确认 LCD、中文五页、UART 和 Wi-Fi 启动正常，未挂载 SD。#97 板端依次确认 Nagi、DS、GPT、Claude 的 2 / 2 / 3 / 5 页字幕与对应音频。COM3 的 12 条播放记录均为字节数完整、欠载和 DMA 间隙计数为零；以相邻播放结束回执减去下一页 PCM 时长估算，页间约 0.70–0.84 秒，该估计不含音频中的标点停顿。

### 连续播放复测

连续页把下一页的开头放入同一个 PCM 缓冲区，并在上一页音频还留在 DMA 中时接着送入下一页；LCD 单独提交字幕区域，不再卡住续播。板端仍确认每页字幕实际刷新，最后一页仍等待 DMA 排空。

在同一块板上重播同一份四页 VITS 音频，旧版三个停顿估计为 712 / 749 / 788 毫秒。新版三次续页都在同一毫秒计时内开始送入 DMA，按日志估算的额外提交时间落在约 ±10 毫秒的波动内。四页字节数与 CRC 和基线一致，欠载、DMA 间隙均为零；三次字幕实际刷新为切页后 80–130 毫秒。此结果来自板端日志，未另行录制扬声器输出。基线与结果保存在 Console 的 `build/claude-fast-pages/continuous-baseline.json` 和 `continuous-final.json`。

最终 ESP-IDF 6.0.1 构建的应用为 3,642,352 字节，4 MiB 分区余约 13%；COM5 仅写应用分区并通过哈希校验。四人群 #101 在该固件完成 13 页字幕和语音，9 次连续翻页；Claude 的一处括号动作显示在 LCD 上，由 Console 从合成文本中跳过。用户确认验收通过。连续播放需要配套 Console；未提前缓冲时仍可逐页播放。
