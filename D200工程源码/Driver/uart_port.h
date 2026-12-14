/********************************** (C) COPYRIGHT *******************************
 * File Name          : uart_port.h
 * Description        : 外部 UART 透传端口（引脚/端口可在 pin_config.h 配置）。
 *
 *  使用方法：
 *    1. 在 pin_config.h 中设置 UART_PORT_USE (0~3)、UART_BAUDRATE、UART_PIN_REMAP。
 *    2. 调用 uart_port_init() 初始化。
 *    3. UART 收到数据会自动通过 gw_dispatch(GW_SRC_UART, ...) 分发。
 *    4. 在主循环/TMOS 事件中调用 uart_port_poll()，把待发送数据从队列发出。
 *******************************************************************************/

#ifndef __UART_PORT_H
#define __UART_PORT_H

#include <stdint.h>

/* 初始化 UART（引脚、波特率、接收中断） */
void uart_port_init(void);

/* 轮询发送：从 gw_tx_ring[UART] 取数据并发出，返回本次发送字节数 */
uint16_t uart_port_poll(void);

/* 直接发送一段数据（不走路由队列，用于调试/命令回复） */
void uart_port_send(const uint8_t *data, uint16_t len);

/* RX 引脚当前电平（1=高/空闲，0=低）。读 GPIO 输入寄存器，不依赖 UART 状态 */
uint8_t uart_port_rx_level(void);

/* 忙采样 RX 引脚：每 us_per 微秒采一次共 cnt 次。
 * 返回高电平次数，*lows 回填低电平次数（0x94 D0=3 诊断用） */
uint16_t uart_port_rx_sample(uint16_t us_per, uint16_t cnt, uint16_t *lows);

#endif /* __UART_PORT_H */
