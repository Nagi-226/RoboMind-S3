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
