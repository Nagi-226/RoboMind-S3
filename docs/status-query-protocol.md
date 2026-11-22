# S3 只读状态查询协议

2026-11-22，协议版本 1。沿用 VVOS 11 字段信封与现有双向 TCP 连接。

## 用户入口与职责

- LanChat 私聊专用板端账号：`感知`、`链路`、`设备`、`帮助`。
- 已配置的群：`/感知`、`/链路`、`/设备`、`/帮助`。普通群聊天中的关键词不触发。
- Console 支持有限同义词：感知状态、链路状态、网络、连接、设备状态，以及 perception / link / device / help；必须完整匹配。
- 原文字仍走现有收件箱 / 显示回执；查询回复由 Console 发到原聊天会话，正文含原服务端消息 ID。回复不会再次进入板端，图片 / 文件 / 附件引用仍被过滤。
- 帮助不依赖板端；板端离线时由 Console 回答不可用。链路查询综合 PC 与板端的状态。

## 请求、能力与响应

S3 的 `ui/capabilities` 增加 `query=1`，其他字段和显示协议版本不变。旧固件没有此能力时，Console 明确提示更新固件。

```text
topic=device/query
source=console target=robomind-s3 ttl_ms=5000
payload=id=<请求 ID>;kind=perception|link|device

topic=device/query_reply
source=robomind-s3 target=console
payload=id=<同一 ID>;kind=<同一 kind>;version=1;up=<开机毫秒>;...
```

请求 ID 为 1–63 个 ASCII 字母、数字或 `_.-`；Console 使用 UUID。S3 严格校验目标、来源、请求类型和重复的必需键，不能通过该接口重启、拍照或执行任意操作。

响应是 ASCII `key=value`，以分号分隔，payload 使用 384 字节固定缓冲区，完整帧复用 512 字节发送缓冲区。大小不足时不发送截断帧。

| kind | 字段 |
|---|---|
| perception | `sample=0/1`；有样本时 `sample_ms,dv,dl,ev,es,mv,ms,ab,dg` |
| link | `wifi,ip,rssi,tcp,tx,rx,last_rx_age` |
| device | `heap,largest,minimum,psram,ppm,zao` |

`up/sample_ms` 为板端开机毫秒；Console 计算样本年龄。感知有效性为 N=未计算、I=无效、O=有效；非 O 项的值为 `-`。`ab` 为 100 ms 单位的离开计时字段，`dg` 为退化位图。样本超过 3 秒标为过期，不用于判断当前状态。

内存字段为字节；`ppm` 表示启用，`zao` 表示是否接入，不能将模块启用解释为算法结果有效。Wi-Fi 信息来自 ESP-IDF 网络 API；不发送 SSID、密码或 API 密钥。

## 有界处理

- Console 最多 4 个活动查询，1 秒重试间隔、5 秒超时；判重表最多 256 条、保留最多 10 分钟。
- 每个发起者限流；繁忙、过频、离线、旧固件和超时有明确回复。重复响应只接受一次；来源、版本、ID、kind、数值范围与有效性均校验。
- S3 TCP task 使用单个待处理请求槽；后续被合并丢弃的请求由 Console 重试补发，响应读取最新快照。
- 网络任务继续每 20 ms 处理接收，不依赖 PPM 新帧，不从网络线程调用 LVGL。

## 验收与资源

- `tools/terminal_protocol_host_test.cpp`：请求/响应、来源、非法类型、重复 ID、边界及原显示协议回归。
- Console `tools/test_status_queries.py`：私聊/群、同义词、未计算/无效/过期、超时、并发上限/限流、重复请求/响应、普通聊天/机器人自身/附件过滤。
- Console `tools/test_real_status_queries.py`：隔离账号和数据库，真实 LanChat 服务端 + Console + COM3 实板；四项私聊及一次群聊，5 条单次回复已保存。最终查询统计 requested=5/replied=5/pending=0/invalid=0。
- 最终 TCP task 栈为 **6144 字节**，比原实现增加 2048 字节运行期分配。4096 字节首轮实测余量 304 字节，扩容后查询余量 **2352 字节**。现有 protocol/TCP 可写静态区仍为 24 字节，没有新增静态缓冲区。
- 真板样本为未计算，不能将此次通信验收当作人脸/疲劳算法准确度验收。外部模型 API 和自由对话尚未接入。

本机验收日志位于 `build/terminal-validation/query-*20261122.log`；完整参数与跨仓下一步见 [LanChat 实施清单](https://github.com/Nagi-226/LanChat-Next/blob/master/docs/next-steps-20261122.md)。
