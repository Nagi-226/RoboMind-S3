# GPT 白龙娘沉浸模式

在 LanChat 打开 **设置 → 板端连接 → 连接与屏幕**，点击 **GPT 白龙娘 · 银白**。另一按钮为原来的 **鲸鱼娘 · 深蓝**。屏幕为 320×240：开机展示全身立绘，沉浸页显示半身表情、状态标签和逐句字幕。切换角色会停止旧播报；开机恢复上次角色、沉浸偏好和音量。选择 **返回五页终端** 可以退出。

两个 LanChat 账号同时登录时，向 **RoboMind-S3_DS** 发送私聊文字会打开鲸鱼娘界面；向 **RoboMind-S3_GPT** 发送私聊文字会打开白龙娘界面。只打开会话不会切换板端画面。普通提问的字幕和语音会等目标界面确认后呈现。切到另一个角色后，原角色迟到的回复仍会回到原私聊，但不会切回屏幕或继续播报。单账号模式仍可在设置里选角色。

在 **板端连接 → AI 状态问答** 分别配置 DeepSeek 和 GPT 的模型接口。白龙娘使用本地 VITS 的优菈风格音色，鲸鱼娘使用派蒙风格音色。选择 Windows 语音，或白龙娘音色未安装时，使用 Windows 中文 TTS。

新版固件在 `ui/capabilities` 中声明 `dragon=1`；旧固件的白龙娘按钮禁用。Console 使用 `immersion` / `immersion_dragon` 请求切换，板端通过 `ui/view_state` 的 `persona=whale` / `dragon` 报告当前角色。字幕与 PCM 继续走既有媒体协议。

Console 的[三人群讨论](https://github.com/Nagi-226/RoboMind_Console/blob/master/docs/ai-status-chat.md#三人测试群)也使用这套切换和播放能力：先由鲸鱼娘代读问题，随后播报鲸鱼娘、白龙娘、鲸鱼娘的三条回复。2026-11-28 实板确认 4 次发言、9 段字幕全部显示且音频全部播完，用户确认验收合格。

## 立绘与标签

设定采用 [lmy414/ai-chan-sheets 第 02 套「GPT 娘（白龙娘·成年）」](https://github.com/lmy414/ai-chan-sheets/tree/220d256404e616158e9d1ef11fde759f08e31eec/设定图/02_GPT娘_白龙娘)。原角色形象与设定：ZipZipPipe；设定板整理：lmy414。按[上游版权说明](https://github.com/lmy414/ai-chan-sheets/blob/220d256404e616158e9d1ef11fde759f08e31eec/版权与授权.md)作本机非商业使用。原始切片、生成资源和带立绘的固件留在本机。

| 画面 | 屏幕标签 | 上游索引 |
| --- | --- | --- |
| 启动 | 正在启动 | A01 正面 |
| 待机 | 就绪 | B01 自然微笑 |
| 等待模型 | 思考中 | B07 认真 |
| 语音播报 | 播报中 | B03 惊讶 |
| 断线或回答出错 | 已离线 / 出错 | B02 平静 |

有声段的音量超过阈值时，待机表情才换成播报表情。疲劳告警可覆盖右上角的状态标签。

### 复现

在上游固定提交中下载两张原图切片（三视图、表情）与 `拼接布局与素材索引.json`，保留原文件名和目录层级。转换会校验三个文件的 SHA-256，按索引坐标提取原图，排除设定板上的版头和印刷标签，再输出 RGB565 + alpha。预览附带各画面与源标签、裁切坐标的对应记录。

```powershell
py -3.12 tools/generate_dragon_assets.py '<上游目录>/02_GPT娘_白龙娘' --preview build/gpt-dragon/sheet02-preview
pwsh -NoProfile -File tools/idf-terminal.ps1 build
```

头文件默认写入 `build/private-dragon-assets/dragon_assets.h`。没有本机资源的构建仍可切换到银白主题，显示文字占位。模拟模型的实板测试可用新版 Console 的 `tools/test_whale_chat.py --persona dragon --voice local_vits`，需要提供独立 LanChat 服务端路径和报告路径。

## 本机验证（2026-11-27）

- ESP-IDF 6.0.1 构建通过；COM3 仅更新应用分区，刷写哈希校验通过。固件映射包含新版立绘，板端字库覆盖全部新标签。
- 使用真实 LanChat 服务端、Console 和 COM3 实板，文字模型使用本机模拟接口。白龙娘用本地优菈风格音色完整播报 3 段，共 372,266 字节 PCM；验证停止播报、新问题接管、播报中切换角色以及返回五页终端。记录：Console 的 `build/gpt-dragon/physical-chat.json`。
- LanChat Qt 的 16 项测试通过，包含旧固件能力门控、新角色按钮与标签。预览由脚本生成，实板屏幕效果和声音听感待人工验收。
- 双账号均连接同一块实板时，各发送一次 `/链路`，两条回复均完成，`ui/view` 先报告 `whale` 再报告 `dragon`。
