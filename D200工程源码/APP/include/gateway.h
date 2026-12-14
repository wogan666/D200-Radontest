/********************************** (C) COPYRIGHT *******************************
 * File Name          : gateway.h
 * Description        : 四端（USB / BLE / UART / DBG）可路由透传网关的数据面。
 *
 *  路由模型：
 *    每个数据源（USB/BLE/UART/DBG）收到数据后，调用 gw_dispatch() 分发。
 *    gw_dispatch 根据该源的路由表，把数据复制到对应目标的发送队列。
 *
 *    USB 收到  --[route[USB]]-->  gw_tx_ring[BLE] / gw_tx_ring[UART] / [DBG]
 *    BLE 收到  --[route[BLE]]-->  gw_tx_ring[USB] / gw_tx_ring[UART] / [DBG]
 *    UART 收到 --[route[UART]]--> gw_tx_ring[USB] / gw_tx_ring[BLE] / [DBG]
 *    DBG  收到 --[route[DBG]]-->  gw_tx_ring[USB] / gw_tx_ring[BLE] / [UART]
 *
 *  默认路由（协议模式，不做透传）：
 *    USB / BLE / DBG 收到 -> 上位机协议解析器（proto.c），不转发原始数据
 *    UART 收到           -> 氡气模组帧解析器（radon.c），不转发原始数据
 *    上行数据经 gw_send_host() 入 USB / BLE / DBG 发送队列
 *  调试需要透传时用 gw_set_route() 临时打开（见 gateway.c 注释）。
 *
 *  注意：UART 目标队列（GW_DST_UART）专属于氡气模组口，0x94 D0=2 的
 *  原始字节透传正在用它。调试串口用的是独立的 GW_DST_DBG，两者不能混用，
 *  否则调试口的数据会从模组口发出去。
 *
 *  环形缓冲区都是单生产者/单消费者模型，无需关中断保护。
 *******************************************************************************/

#ifndef __GATEWAY_H
#define __GATEWAY_H

#include <stdint.h>

#define GW_RING_SIZE        1024        /* 必须是 2 的幂。协议帧最长约 42B，
                                             * 1024 = 24 帧余量；RAM 98% 时的减法 */

/* ================================ 命名速查表 ================================
 *  跳到任何 gw_* 函数前先看这里，1 分钟找回所有名字的含义。
 *
 *  前缀        gw_ = gateway（三端透传网关模块）
 *
 *  方向词      SRC  = 源（Source）     数据从哪个口进来，枚举，一次一个
 *              DST  = 目标（Dest）     数据往哪个口出去，位掩码，可 | 组合
 *
 *  路由表      gw_route[源]  = 目标掩码，"某口的收到数据转发给谁"
 *                            默认全 GW_DST_NONE（协议模式不做原始透传，
 *                            运行期仅 0x94 D0=2 会临时置 UART->USB）
 *
 *  发送队列    gw_tx_ring[目标]  按"目标"分 4 条独立队列（USB/BLE/UART/DBG）
 *              head      写指针，只有生产者（中断/回调）推进
 *              tail      读指针，只有消费者（主循环）推进
 *              buf[GW_RING_SIZE] 数据格子（1024B）
 *              dropped   队列满被丢弃的字节计数
 *
 *  队列操作    ring_put   写入（生产者用，满则截断计数）
 *              ring_peek  只复制不取走（消费者预读，发送失败可原地重试）
 *              ring_drop  tail 前移（发送成功后真正"取走"）
 *              ring_used  当前积压字节数
 *
 *  对外接口    gw_dispatch(源, 数据, 长度)   唯一收数入口：查路由表入队
 *              gw_tx_peek/drop/used(目标索引) 消费者按目标取队列
 * ========================================================================== */

/* ------------------------------------------------------------------
 * 数据源 / 目标
 * ------------------------------------------------------------------ */
typedef enum
{
    GW_SRC_USB  = 0,
    GW_SRC_BLE  = 1,
    GW_SRC_UART = 2,                    /* 氡气模组内部串口（只跑模组协议） */
    GW_SRC_DBG  = 3,                    /* 调试串口 PB12/PB13（跑上位机协议） */
    GW_SRC_COUNT
} gw_src_t;

/* 目标位掩码，可组合 */
#define GW_DST_NONE         0x00
#define GW_DST_USB          0x01
#define GW_DST_BLE          0x02
#define GW_DST_UART         0x04        /* 氡气模组口（0x94 透传专用） */
#define GW_DST_DBG          0x08        /* 调试串口 */
#define GW_DST_ALL          0x0F        /* USB | BLE | UART | DBG */

/* 目标索引（与发送队列下标一一对应） */
#define GW_DST_IDX_USB      0
#define GW_DST_IDX_BLE      1
#define GW_DST_IDX_UART     2
#define GW_DST_IDX_DBG      3
#define GW_DST_IDX_COUNT    4

typedef struct
{
    volatile uint16_t head;             /* 生产者写指针 */
    volatile uint16_t tail;             /* 消费者读指针 */
    volatile uint32_t dropped;          /* 因缓冲满丢弃的字节数 */
    uint8_t           buf[GW_RING_SIZE];
} gw_ring_t;

typedef struct
{
    uint8_t  usb_configured;            /* USB 已完成 SET_CONFIGURATION */
    uint8_t  usb_dtr;                   /* 主机拉高 DTR */
    uint8_t  ble_connected;
    int8_t   ble_rssi;
    uint16_t ble_mtu;
} gw_status_t;

extern gw_status_t gw_status;

/* 各目标的发送队列 */
extern gw_ring_t gw_tx_ring[GW_DST_IDX_COUNT];

/* 统计量 */
extern volatile uint32_t gw_usb_rx_bytes;
extern volatile uint32_t gw_usb_rx_pkts;
extern volatile uint32_t gw_ble_rx_bytes;
extern volatile uint32_t gw_ble_rx_pkts;
extern volatile uint32_t gw_uart_rx_bytes;
extern volatile uint32_t gw_uart_rx_pkts;
extern volatile uint32_t gw_dbg_rx_bytes;
extern volatile uint32_t gw_dbg_rx_pkts;
extern volatile uint32_t gw_usb_tx_bytes;
extern volatile uint32_t gw_ble_tx_bytes;
extern volatile uint32_t gw_uart_tx_bytes;
extern volatile uint32_t gw_dbg_tx_bytes;

/* 网关初始化：清空四条发送队列、gw_status 与收发统计量，上电调用一次 */
void gw_init(void);

/* ---- 路由配置 ---- */
void     gw_set_route(gw_src_t src, uint8_t dst_mask);
uint8_t  gw_get_route(gw_src_t src);

/* ---- 数据源分发：根据路由表把数据送到目标队列 ---- */
void gw_dispatch(gw_src_t src, const uint8_t *data, uint16_t len);

/* ---- 本地产生数据的上行发送（协议应答等）----
 * dst_mask: GW_DST_USB / GW_DST_BLE / GW_DST_DBG 位组合（UART 口不在此用）
 * 数据复制进对应发送队列，调用方随后置发送事件唤醒主循环 */
void gw_send_host(uint8_t dst_mask, const uint8_t *data, uint16_t len);

/* ---- 目标发送队列通用操作 ---- */
uint16_t gw_tx_peek(uint8_t dst_idx, uint8_t *dst, uint16_t len);
void     gw_tx_drop(uint8_t dst_idx, uint16_t len);
uint16_t gw_tx_used(uint8_t dst_idx);

#endif /* __GATEWAY_H */
