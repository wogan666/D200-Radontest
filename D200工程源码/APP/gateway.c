/********************************** (C) COPYRIGHT *******************************
 * File Name          : gateway.c
 * Description        : 三端可路由透传网关的数据面实现。
 *******************************************************************************/

#include "gateway.h"
#include <string.h>

gw_status_t gw_status;

/* 目标发送队列：gw_tx_ring[GW_DST_IDX_USB/BLE/UART/DBG] */
gw_ring_t gw_tx_ring[GW_DST_IDX_COUNT];

/* 每个数据源的路由表。
 * 协议模式下不做透传：USB/BLE/DBG 收到的是上位机协议帧（交给 proto.c 解析），
 * UART 收到的是传感器帧（交给 radon.c 解析），都不转发原始数据。
 * 上行数据由 proto.c 处理后经 gw_send_host() 入队。
 * 调试用透传可用 gw_set_route() 临时打开，例如：
 *   gw_set_route(GW_SRC_UART, GW_DST_USB | GW_DST_BLE); */
static uint8_t gw_route[GW_SRC_COUNT] = {
    GW_DST_NONE,                /* USB 收到 -> 协议解析（不转发） */
    GW_DST_NONE,                /* BLE 收到 -> 协议解析（不转发） */
    GW_DST_NONE,                /* UART 收到 -> 传感器解析（不透传） */
    GW_DST_NONE                 /* DBG 收到 -> 协议解析（不转发） */
};

volatile uint32_t gw_usb_rx_bytes;
volatile uint32_t gw_usb_rx_pkts;
volatile uint32_t gw_ble_rx_bytes;
volatile uint32_t gw_ble_rx_pkts;
volatile uint32_t gw_uart_rx_bytes;
volatile uint32_t gw_uart_rx_pkts;
volatile uint32_t gw_dbg_rx_bytes;
volatile uint32_t gw_dbg_rx_pkts;
volatile uint32_t gw_usb_tx_bytes;
volatile uint32_t gw_ble_tx_bytes;
volatile uint32_t gw_uart_tx_bytes;
volatile uint32_t gw_dbg_tx_bytes;

/* ------------------------------------------------------------------
 * 环形缓冲区通用实现（一份代码服务 3 条队列，操作哪条由调用者传地址决定）
 * ------------------------------------------------------------------ */

/* 队列里积压了多少字节（head 落后/超前 tail 都要考虑回卷） */
static uint16_t ring_used(const gw_ring_t *ring)
{
    uint16_t head = ring->head;
    uint16_t tail = ring->tail;
    if(head >= tail)
    {
        return (uint16_t)(head - tail);
    }
    return (uint16_t)(GW_RING_SIZE - tail + head);
}

/* 还剩多少空位（留 1 格用于区分"空"和"满"） */
static uint16_t ring_free(const gw_ring_t *ring)
{
    return (uint16_t)(GW_RING_SIZE - 1 - ring_used(ring));
}

/* 生产者：写入 len 字节。满了只写放得下的，塞不进的记进 dropped，不报错 */
static uint16_t ring_put(gw_ring_t *ring, const uint8_t *data, uint16_t len)
{
    uint16_t free_len = ring_free(ring);
    uint16_t i;

    if(len > free_len)
    {
        ring->dropped += (uint32_t)(len - free_len);
        len = free_len;
    }

    for(i = 0; i < len; i++)
    {
        ring->buf[ring->head] = data[i];
        ring->head = (uint16_t)((ring->head + 1) & (GW_RING_SIZE - 1));
    }
    return len;
}

/* 消费者第 1 步：把数据复制到 dst，但 tail 不动 —— 队列内容原样保留，
 * 万一后面发送失败，下次 ring_peek 还能拿到同样的数据重试 */
static uint16_t ring_peek(const gw_ring_t *ring, uint8_t *dst, uint16_t len)
{
    uint16_t used = ring_used(ring);
    uint16_t i, idx;

    if(len > used) len = used;
    idx = ring->tail;
    for(i = 0; i < len; i++)
    {
        dst[i] = ring->buf[idx];
        idx = (uint16_t)((idx + 1) & (GW_RING_SIZE - 1));
    }
    return len;
}

/* 消费者第 2 步：发送成功后调用，tail 前移 = 真正取走，空间还给生产者 */
static void ring_drop(gw_ring_t *ring, uint16_t len)
{
    uint16_t used = ring_used(ring);

    if(len > used) len = used;
    ring->tail = (uint16_t)((ring->tail + len) & (GW_RING_SIZE - 1));
}

/* ------------------------------------------------------------------
 * 初始化
 * ------------------------------------------------------------------ */
void gw_init(void)
{
    uint8_t i;

    memset(&gw_status, 0, sizeof(gw_status));
    gw_status.ble_mtu = 23;

    for(i = 0; i < GW_DST_IDX_COUNT; i++)
    {
        memset(&gw_tx_ring[i], 0, sizeof(gw_ring_t));
    }

    gw_usb_rx_bytes = 0;  gw_usb_rx_pkts = 0;
    gw_ble_rx_bytes = 0;  gw_ble_rx_pkts = 0;
    gw_uart_rx_bytes = 0; gw_uart_rx_pkts = 0;
    gw_dbg_rx_bytes = 0;  gw_dbg_rx_pkts = 0;
    gw_usb_tx_bytes = 0;
    gw_ble_tx_bytes = 0;
    gw_uart_tx_bytes = 0;
    gw_dbg_tx_bytes = 0;
}

/* ------------------------------------------------------------------
 * 路由配置
 * ------------------------------------------------------------------ */
void gw_set_route(gw_src_t src, uint8_t dst_mask)
{
    if(src < GW_SRC_COUNT)
    {
        gw_route[src] = dst_mask;
    }
}

/* 读指定数据源的转发目标掩码（GW_DST_xxx 位组合，由 gw_set_route 设置），src 越界返回 GW_DST_NONE。
 * 协议模式下各源默认均为 NONE：只交协议/传感器解析，不转发原始字节。 */
uint8_t gw_get_route(gw_src_t src)
{
    if(src < GW_SRC_COUNT)
    {
        return gw_route[src];
    }
    return GW_DST_NONE;
}

/* ------------------------------------------------------------------
 * 数据源分发
 *   根据路由表把数据复制到对应目标的发送队列。
 *   不会回环：源不会发给自己。
 * ------------------------------------------------------------------ */
void gw_dispatch(gw_src_t src, const uint8_t *data, uint16_t len)
{
    uint8_t mask;

    if(src >= GW_SRC_COUNT || len == 0)
    {
        return;
    }

    mask = gw_route[src];

    if(mask & GW_DST_USB)
    {
        ring_put(&gw_tx_ring[GW_DST_IDX_USB], data, len);
    }
    if(mask & GW_DST_BLE)
    {
        ring_put(&gw_tx_ring[GW_DST_IDX_BLE], data, len);
    }
    if(mask & GW_DST_UART)
    {
        ring_put(&gw_tx_ring[GW_DST_IDX_UART], data, len);
    }
    if(mask & GW_DST_DBG)
    {
        ring_put(&gw_tx_ring[GW_DST_IDX_DBG], data, len);
    }

    /* 统计接收字节 */
    switch(src)
    {
        case GW_SRC_USB:
            gw_usb_rx_bytes += len;
            gw_usb_rx_pkts++;
            break;
        case GW_SRC_BLE:
            gw_ble_rx_bytes += len;
            gw_ble_rx_pkts++;
            break;
        case GW_SRC_UART:
            gw_uart_rx_bytes += len;
            gw_uart_rx_pkts++;
            break;
        case GW_SRC_DBG:
            gw_dbg_rx_bytes += len;
            gw_dbg_rx_pkts++;
            break;
        default:
            break;
    }
}

/* ------------------------------------------------------------------
 * 本地产生数据的上行发送（协议应答等）
 *   把数据复制进 USB / BLE 发送队列，由主循环的发送事件取走发出。
 * ------------------------------------------------------------------ */
void gw_send_host(uint8_t dst_mask, const uint8_t *data, uint16_t len)
{
    if(dst_mask & GW_DST_USB)
    {
        ring_put(&gw_tx_ring[GW_DST_IDX_USB], data, len);
    }
    if(dst_mask & GW_DST_BLE)
    {
        ring_put(&gw_tx_ring[GW_DST_IDX_BLE], data, len);
    }
    if(dst_mask & GW_DST_DBG)
    {
        ring_put(&gw_tx_ring[GW_DST_IDX_DBG], data, len);
    }
}

/* ------------------------------------------------------------------
 * 目标发送队列通用操作
 * ------------------------------------------------------------------ */
uint16_t gw_tx_peek(uint8_t dst_idx, uint8_t *dst, uint16_t len)
{
    if(dst_idx >= GW_DST_IDX_COUNT)
    {
        return 0;
    }
    return ring_peek(&gw_tx_ring[dst_idx], dst, len);
}

/* 消费确认：目标口发送成功后前移 tail，取走 gw_tx_peek 预读的 len 字节（发送失败可原地重试）。
 * len 超过积压量按实际积压截断，dst_idx 非法静默忽略。 */
void gw_tx_drop(uint8_t dst_idx, uint16_t len)
{
    if(dst_idx < GW_DST_IDX_COUNT)
    {
        ring_drop(&gw_tx_ring[dst_idx], len);
    }
}

/* 查目标发送队列积压字节数（head/tail 回卷都算对），主循环据此判断队列是否发空。
 * dst_idx 越界返回 0；0x90 流式导出也用它算剩余空位做流控。 */
uint16_t gw_tx_used(uint8_t dst_idx)
{
    if(dst_idx >= GW_DST_IDX_COUNT)
    {
        return 0;
    }
    return ring_used(&gw_tx_ring[dst_idx]);
}
