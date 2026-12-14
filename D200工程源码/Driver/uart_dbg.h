/********************************** (C) COPYRIGHT *******************************
 * File Name          : uart_dbg.h
 * Description        : 调试串口（UART1 → PB12/PB13）驱动接口。
 *
 *  这一路和 GP 模组口（uart_port.c，UART3 → PA4/PA5）是**完全独立的两套**：
 *    - 模组口：只跑氡气模组协议帧（radon.c），不接上位机命令
 *    - 调试口：跑上位机命令协议（proto.c），被动应答，不主动上报
 *
 *  接收走中断 + 环形缓冲（中断里只搬字节），协议解析在主循环/事件里做，
 *  因为 proto.c 的 handle() 会读 Flash 历史记录，不能放在中断上下文。
 *******************************************************************************/

#ifndef __UART_DBG_H
#define __UART_DBG_H

#include <stdint.h>

/* 初始化（引脚、重映射、波特率、中断）。必须在 proto_init() 之后调用 */
void uart_dbg_init(void);

/* 从接收环形缓冲取数据（主循环/事件上下文调用）。
 * 返回实际取到的字节数，0 表示没有新数据。 */
uint16_t uart_dbg_read(uint8_t *buf, uint16_t len);

/* 阻塞发送一段数据（调试口数据量小，直接用库的忙等发送） */
void uart_dbg_send(const uint8_t *data, uint16_t len);

/* 把 gw_tx_ring[GW_DST_IDX_DBG] 里的应答发出去。
 * 返回本次发出的字节数，0 表示队列空。 */
uint16_t uart_dbg_poll(void);

#endif /* __UART_DBG_H */
