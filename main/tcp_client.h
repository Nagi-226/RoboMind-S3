/*
 * tcp_client.h —— 板端 TCP 数据上报（产品代码）
 *
 * 职责：在一条 VVOS 连接上发送感知快照、接收显示消息及发送显示回执。
 *
 * 开关：CONFIG_ROBOMIND_TCP_CLIENT_ENABLED（默认 n）
 *   关闭时本文件不产生任何代码，任务不创建、栈不分配、静态段零增量。
 */
#ifndef TCP_CLIENT_H
#define TCP_CLIENT_H

/* 启动双向通信任务；producer 关闭时仍可接收板端显示消息。 */
void tcp_client_start(void);

#endif /* TCP_CLIENT_H */
