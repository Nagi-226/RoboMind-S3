/*
 * tcp_probe.h —— TCP client 可行性探针（**仅技术验证，不是产品代码**）
 *
 * 目的：回答"板子 largest 只有 7,680 B 时，能不能再起一个 TCP client 任务"。
 * 由 CONFIG_ROBOMIND_TCP_PROBE 控制，默认 n；验证完应删除本文件与 main.cpp 的调用块。
 */
#ifndef TCP_PROBE_H
#define TCP_PROBE_H

void tcp_probe_start(void);

#endif /* TCP_PROBE_H */
