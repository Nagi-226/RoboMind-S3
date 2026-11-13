/*
 * tcp_probe.cpp —— TCP client 可行性探针（**仅技术验证，不是产品代码**）
 *
 * 回答三个问题（数据给架构师做设计输入）：
 *   ① largest=7,680 B 时，xTaskCreate 能不能成功？各栈尺寸的边界在哪？
 *   ② 能不能真的连上 PC server 并发出一致的字节？connect 耗时多少？
 *   ③ 断连时行为：会不会阻塞别的任务、会不会刷屏、能不能自动重连？
 *
 * 设计约束：
 *   - 任务优先级 3（低于摄像头/LVGL），**不抢主链路的 CPU**
 *   - 所有日志**只在状态变化时打印**（限流），避免断连时刷屏
 *   - socket 设了收发超时，避免 connect/send 永久阻塞
 *   - 零静态缓冲：tx 缓冲在任务栈上
 */
#include "tcp_probe.h"

/*
 * 必须**显式**引入 sdkconfig.h：下面的 #if 在任何 ESP-IDF 头之前，
 * 那时 CONFIG_* 还没被定义，守卫会静默取假 ⇒ 整个 TU 变空 ⇒ 链接期
 * `undefined reference to tcp_probe_start()`。
 * （第一次构建就是这么失败的，记在这里免得下次再踩。）
 */
#include "sdkconfig.h"

/*
 * 整个实现体用开关包住：默认构建（探针关）时这个 TU 是空的，
 * 既不引入 socket 代码，也不引用两个探针专属的配置宏。
 */
#if CONFIG_ROBOMIND_TCP_PROBE

#include <cstdio>
#include <cerrno>
#include <cstring>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lwip/inet.h"
#include "lwip/sockets.h"

static const char *TAG_FMT = "[probe] ";

namespace {

constexpr int         kPort     = CONFIG_ROBOMIND_TCP_PROBE_PORT;
constexpr const char *kHost     = CONFIG_ROBOMIND_TCP_PROBE_HOST;
constexpr UBaseType_t kPriority = 3;      /* 低优先级，不抢摄像头/LVGL */
constexpr int         kSendPeriodMs = 1000;
constexpr int         kReconnDelayMs = 5000;  /* 断连后重试间隔：>=5s 避开 TIME_WAIT 污染内存数据 */
constexpr int         kSockTimeoutS  = 2;     /* connect/send 超时，避免永久阻塞 */

int64_t now_ms()
{
    return esp_timer_get_time() / 1000;
}

unsigned largest_internal()
{
    return static_cast<unsigned>(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL));
}

/* 试探用的空任务：只睡，不碰网络，避免试验时真的去连接 */
void dummy_task(void *)
{
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
}

void probe_task(void *)
{
    char     tx[64];
    uint32_t seq = 0;
    unsigned conn_idx = 0;   /* 第几次成功建连（泄漏测试用） */
    bool     was_connected = false;
    unsigned hwm_reported = 0;

    for (;;) {
        const int sock = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (sock < 0) {
            std::printf("%s socket() failed, retry in %d ms\n", TAG_FMT, kReconnDelayMs);
            std::fflush(stdout);
            vTaskDelay(pdMS_TO_TICKS(kReconnDelayMs));
            continue;
        }

        /* 收发超时：不设的话 connect/send 可能长时间阻塞（虽然只阻塞本任务） */
        struct timeval tv;
        tv.tv_sec = kSockTimeoutS;
        tv.tv_usec = 0;
        (void)setsockopt(sock, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
        (void)setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));

        struct sockaddr_in dest;
        std::memset(&dest, 0, sizeof(dest));
        dest.sin_family = AF_INET;
        dest.sin_port = htons(static_cast<uint16_t>(kPort));
        (void)inet_pton(AF_INET, kHost, &dest.sin_addr);

        const int64_t t0 = now_ms();
        const int rc = connect(sock, reinterpret_cast<struct sockaddr *>(&dest), sizeof(dest));
        const int64_t t1 = now_ms();

        if (rc != 0) {
            /*
             * 打印 errno —— 这个区分很关键：
             *   ECONNREFUSED  ⇒ 包到了，但没人监听（server 没起 / 端口不对）
             *   ETIMEDOUT     ⇒ 包被丢弃（防火墙 / 路由 / 不在同网段）
             * 只在 errno 变化时打印，避免刷屏。
             */
            static int logged_errno = 0;
            if (errno != logged_errno) {
                logged_errno = errno;
                std::printf("%s connect failed: errno=%d (%s)  target=%s:%d\n", TAG_FMT, errno,
                            strerror(errno), kHost, kPort);
                std::fflush(stdout);
            }
            /* 只在"从已连接变为断开"时打一次 */
            if (was_connected) {
                std::printf("%s disconnected (retry every %d ms)\n", TAG_FMT, kReconnDelayMs);
                std::fflush(stdout);
                was_connected = false;
            } else {
                /* 首次连不上也打一次，之后静默重试 */
                static bool logged_once = false;
                if (!logged_once) {
                    logged_once = true;
                    std::printf("%s connect to %s:%d failed (will keep retrying silently)\n",
                                TAG_FMT, kHost, kPort);
                    std::fflush(stdout);
                }
            }
            close(sock);
            vTaskDelay(pdMS_TO_TICKS(kReconnDelayMs));
            continue;
        }

        was_connected = true;
        ++conn_idx;

        /*
         * 泄漏测试采样点（架构师判据）：**连上后稳定 2 s 再采**，
         * 不在 connect 返回瞬间采 —— 那时 socket 结构可能还没完全建立。
         */
        const unsigned hwm = static_cast<unsigned>(uxTaskGetStackHighWaterMark(nullptr));
        const int64_t connect_ms = t1 - t0;
        vTaskDelay(pdMS_TO_TICKS(2000));
        std::printf("%s reconn#%u connect=%lldms free_internal=%u largest=%u hwm=%u\n",
                    TAG_FMT, static_cast<unsigned>(conn_idx),
                    static_cast<long long>(connect_ms),
                    static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL)),
                    largest_internal(), hwm);
        std::fflush(stdout);

        for (;;) {
            const int n = std::snprintf(tx, sizeof(tx), "probe seq=%u ts=%lld\n",
                                        static_cast<unsigned>(seq),
                                        static_cast<long long>(now_ms()));
            const int sent = send(sock, tx, static_cast<size_t>(n), 0);
            if (sent != n) {
                std::printf("%s send failed (%d/%d) -> reconnect\n", TAG_FMT, sent, n);
                std::fflush(stdout);
                break;
            }
            ++seq;

            /* 每 10 帧报一次栈水位（不是每帧，避免刷屏） */
            if ((seq % 10u) == 0u) {
                const unsigned h = static_cast<unsigned>(uxTaskGetStackHighWaterMark(nullptr));
                if (h != hwm_reported) {
                    hwm_reported = h;
                    std::printf("%s sent=%u  stack_hwm=%uB free\n", TAG_FMT,
                                static_cast<unsigned>(seq), h);
                    std::fflush(stdout);
                }
            }
            vTaskDelay(pdMS_TO_TICKS(kSendPeriodMs));
        }

        close(sock);
        was_connected = false;
        vTaskDelay(pdMS_TO_TICKS(kReconnDelayMs));
    }
}

}  // namespace

void tcp_probe_start(void)
{
    std::printf("%s ===== TCP client feasibility probe =====\n", TAG_FMT);
    std::printf("%s target=%s:%d  priority=%u\n", TAG_FMT, kHost, kPort,
                static_cast<unsigned>(kPriority));
    std::printf("%s largest_before=%u B\n", TAG_FMT, largest_internal());
    std::fflush(stdout);

    /*
     * ① 栈尺寸可行性扫描
     * 用空任务逐个试，创建成功立刻删除 —— 只为得到"哪些尺寸能建起来"这张表。
     * 注意：这会把堆来回切分，所以最终真实任务的 largest 要单独再测。
     */
    const unsigned candidates[] = {1536, 2048, 2560, 3072, 4096};
    for (const unsigned s : candidates) {
        TaskHandle_t h = nullptr;
        const BaseType_t ok = xTaskCreate(dummy_task, "probe_try", s, nullptr, kPriority, &h);
        std::printf("%s try stack=%u -> %s  largest_now=%u B\n", TAG_FMT, s,
                    (ok == pdPASS) ? "PASS" : "FAIL", largest_internal());
        std::fflush(stdout);
        if (ok == pdPASS) {
            vTaskDelete(h);
            vTaskDelay(pdMS_TO_TICKS(50));   /* 让删除完成，堆统计稳定 */
        }
    }

    /* ② 建真实探针任务（取 4096：扫描里通常能过，且留出余量测峰值） */
    constexpr unsigned kRealStack = 4096;   /* 决定性判据：producer 已运行的稳态下 4096 能否建成 */
    const unsigned before = largest_internal();
    const size_t free_before_int = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
    const size_t free_before_ps  = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
    TaskHandle_t real = nullptr;
    const BaseType_t ok = xTaskCreate(probe_task, "tcp_probe", kRealStack, nullptr, kPriority, &real);
    const unsigned after = largest_internal();
    const size_t free_after_int = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
    const size_t free_after_ps  = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);

    std::printf("%s real task stack=%u -> %s\n", TAG_FMT, kRealStack,
                (ok == pdPASS) ? "PASS" : "FAIL");
    std::printf("%s largest_before=%u  largest_after=%u  delta=%d B\n", TAG_FMT, before, after,
                static_cast<int>(after) - static_cast<int>(before));

    /*
     * 关键结论测量：栈到底从哪块内存来的？
     * largest（内部 DRAM 最大连续块）在创建前后不变，这暗示栈没落在内部 DRAM。
     * 用内部/PSRAM 的**空闲总量**差来判定，而不是靠推断。
     */
    std::printf("%s free_internal: %u -> %u (delta=%d)\n", TAG_FMT,
                static_cast<unsigned>(free_before_int), static_cast<unsigned>(free_after_int),
                static_cast<int>(free_after_int) - static_cast<int>(free_before_int));
    std::printf("%s free_spiram : %u -> %u (delta=%d)\n", TAG_FMT,
                static_cast<unsigned>(free_before_ps), static_cast<unsigned>(free_after_ps),
                static_cast<int>(free_after_ps) - static_cast<int>(free_before_ps));
    std::printf("%s ===== probe running =====\n", TAG_FMT);
    std::fflush(stdout);

    if (ok != pdPASS) {
        std::printf("%s task create FAILED —— 这就是结论：必须复用现有任务\n", TAG_FMT);
        std::fflush(stdout);
    }
}

#endif /* CONFIG_ROBOMIND_TCP_PROBE */
