/********************************** (C) COPYRIGHT *******************************
 * File Name          : uart_dbg.c
 * Description        : 调试串口驱动（UART1 重映射到 PB12 RXD1_ / PB13 TXD1_）。
 *
 *  为什么单独一份而不是复用 uart_port.c：
 *    uart_port.c 用 UART_PORT_USE 宏在编译期锁定一路 UART，并且和模组口
 *    的雷达协议解析、0x94 原始透传路由绑在一起。调试口需要和模组口**同时**
 *    工作（一个跑模组帧、一个跑上位机命令），所以必须单独一份。
 *
 *  引脚：PB12 = RXD1_（输入上拉）、PB13 = TXD1_（推挽输出）
 *        R16_PIN_ALTERNATE 的 RB_PIN_UART1(0x20) 置 1 才走这两个脚，
 *        与模组口的 RB_PIN_UART3(0x80) 是两个独立位，互不影响。
 *
 *  数据流：
 *    PB12 中断 → 环形缓冲 → Peripheral 事件取出 → proto_feed(PROTO_PORT_DBG)
 *    proto 应答 → gw_tx_ring[DBG] → uart_dbg_poll() → PB13
 *******************************************************************************/

#include "uart_dbg.h"
#include "gateway.h"
#include "pin_config.h"
#include "peripheral.h"
#include "CH59x_common.h"
#include "CH59x_uart.h"

/* 接收环形缓冲（256 字节，9 字节帧可存 28 帧，命令都是短帧，够用） */
#define DBG_RX_RING_SIZE    256u

static volatile uint16_t s_rx_head;                 /* 中断写 */
static volatile uint16_t s_rx_tail;                 /* 事件读 */
static uint8_t           s_rx_buf[DBG_RX_RING_SIZE];

/* 单次从 FIFO 读取的最大字节数 */
#define DBG_RX_CHUNK        32
/* 单次发送块大小 */
#define DBG_TX_CHUNK        64

/* ------------------------------------------------------------------
 * 接收环形缓冲（单生产者=中断，单消费者=事件，无需关中断）
 * ------------------------------------------------------------------ */
static void dbg_rx_push(const uint8_t *data, uint16_t len)
{
    uint16_t i;
    uint16_t next;

    for(i = 0; i < len; i++)
    {
        next = (uint16_t)((s_rx_head + 1u) % DBG_RX_RING_SIZE);
        if(next == s_rx_tail)
        {
            break;                                  /* 满，丢弃新字节 */
        }
        s_rx_buf[s_rx_head] = data[i];
        s_rx_head = next;
    }
}

/* 从调试口接收环形缓冲最多取 len 字节（推进 tail），返回实际取到的字节数，0 表示无新数据。
 * 只在 SBP_DBG_RX_EVT 事件里调用：中断是唯一生产者、事件是唯一消费者，故无需关中断。 */
uint16_t uart_dbg_read(uint8_t *buf, uint16_t len)
{
    uint16_t n = 0;

    while((n < len) && (s_rx_tail != s_rx_head))
    {
        buf[n++] = s_rx_buf[s_rx_tail];
        s_rx_tail = (uint16_t)((s_rx_tail + 1u) % DBG_RX_RING_SIZE);
    }
    return n;
}

/* ------------------------------------------------------------------
 * 初始化
 * ------------------------------------------------------------------ */
void uart_dbg_init(void)
{
    s_rx_head = 0;
    s_rx_tail = 0;

    /* 引脚：PB12 输入上拉（RX），PB13 推挽输出（TX） */
    GPIOB_ModeCfg(GPIO_Pin_12, GPIO_ModeIN_PU);
    GPIOB_ModeCfg(GPIO_Pin_13, GPIO_ModeOut_PP_5mA);

    /* 走 UART1 重映射脚（PB12/PB13） */
    R16_PIN_ALTERNATE |= RB_PIN_UART1;

    UART1_DefInit();
    UART1_BaudRateCfg(UART_DBG_BAUDRATE);
    UART1_ByteTrigCfg(UART_1BYTE_TRIG);
    UART1_INTCfg(ENABLE, RB_IER_RECV_RDY | RB_IER_LINE_STAT);

    /* RX 脚加固（同模组口的处理）：上拉 + 输入 + 无下拉。
     * 调试线经常是临时插的排线，悬空时若上拉丢了会满屏乱码。 */
    R32_PB_PU     |=  GPIO_Pin_12;
    R32_PB_PD_DRV &= ~GPIO_Pin_12;
    R32_PB_DIR    &= ~GPIO_Pin_12;

    PFIC_EnableIRQ(UART1_IRQn);
}

/* ------------------------------------------------------------------
 * 接收中断：只把字节搬进环形缓冲，然后唤醒处理事件
 * ------------------------------------------------------------------ */
/* UART1 调试口（PB12/PB13，9600）接收/线路状态中断：读 LinSTA 清错误标志后把 FIFO 最多 32 字节
 * 搬进环形缓冲，gw_dispatch 仅记账（默认路由 NONE 不透传），再置 SBP_DBG_RX_EVT 唤醒解析。
 * 标志靠读 LinSTA + 读空 FIFO 清除；协议解析必须留在事件里（proto 会读 Flash，不能进中断）。
 * 回调链：本中断 -> uart_dbg_read -> proto_feed(PROTO_PORT_DBG) -> 应答入队 -> uart_dbg_poll 发出。 */
__INTERRUPT
__HIGH_CODE
void UART1_IRQHandler(void)
{
    uint8_t  buf[DBG_RX_CHUNK];
    uint16_t n = 0;

    (void)UART1_GetLinSTA();                        /* 清错误标志 */

    while((UART1_GetLinSTA() & STA_RECV_DATA) && (n < DBG_RX_CHUNK))
    {
        buf[n++] = UART1_RecvByte();
    }

    if(n)
    {
        dbg_rx_push(buf, n);
        gw_dispatch(GW_SRC_DBG, buf, n);            /* 只统计，默认路由 NONE */
        Peripheral_KickDbgRx();                     /* 置事件，事件里跑 proto_feed */
    }
}

/* ------------------------------------------------------------------
 * 发送
 * ------------------------------------------------------------------ */
void uart_dbg_send(const uint8_t *data, uint16_t len)
{
    if(len && data)
    {
        UART1_SendString((uint8_t *)data, len);
    }
}

/* 把 gw_tx_ring[GW_DST_IDX_DBG] 里的应答取最多 64 字节经 UART1 阻塞发出，成功后出队并记账。
 * 返回本次发送字节数、0 表示队列空；由 SBP_DBG_TX_EVT 调用，0x90 导出时每拍只投一块以免长阻塞。 */
uint16_t uart_dbg_poll(void)
{
    uint8_t  buf[DBG_TX_CHUNK];
    uint16_t n;

    n = gw_tx_peek(GW_DST_IDX_DBG, buf, sizeof(buf));
    if(n)
    {
        UART1_SendString(buf, n);
        gw_tx_drop(GW_DST_IDX_DBG, n);
        gw_dbg_tx_bytes += n;
    }
    return n;
}
