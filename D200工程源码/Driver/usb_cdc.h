/********************************** (C) COPYRIGHT *******************************
 * File Name          : usb_cdc.h
 * Description        : CH592 USB 全速设备 + CDC-ACM 虚拟串口。
 *
 * 端点分配（CH592 共 5 组，本工程用 3 组，EP2/EP3 留作扩展）：
 *   EP0        控制端点 64B  —— 枚举、设波特率/DTR（两个接口的控制请求都走它）
 *   EP1 OUT    批量数据 64B  (0x01)  主机 -> MCU，接口 1 名下
 *   EP1 IN     批量数据 64B  (0x81)  MCU -> 主机，接口 1 名下
 *   EP4 IN     中断通知 8B   (0x84)  CDC SERIAL_STATE（空转，仅为满足规范）
 *
 * 数据流：
 *   收：PC 命令帧 -> 硬件 DMA 进 ep1_buf 前 64B -> 中断 -> proto_feed() 解析
 *   发：应答入 gw_tx_ring -> 主循环 usb_cdc_send() -> ep1_buf 后 64B -> 主机取走
 *   接口 0 的描述符只决定"装哪个驱动"（usbser.sys 出 COM 口），
 *   数据全走接口 1 的 EP1；两个接口的 67 字节描述符见 usb_cdc.c。
 *******************************************************************************/

#ifndef __USB_CDC_H
#define __USB_CDC_H

#include <stdint.h>

/* 上电初始化：挂 DMA 缓冲、配置端点寄存器、开中断。之后枚举全自动。 */
void usb_cdc_init(void);

/* 是否完成枚举（SET_CONFIGURATION 非 0）。1 = 驱动就绪，但不代表串口被打开。 */
uint8_t usb_cdc_configured(void);

/* 上位机是否拉高 DTR —— 串口被真实打开，可靠的"上位机在线"信号。 */
uint8_t usb_cdc_dtr(void);

/*
 * 发送一包数据（<=64 字节）：放进 EP1 IN 发件箱并挂"有货"牌。
 * 返回实际接收长度；0 表示未枚举或端点忙（上包未取走），调用方应延时重试，
 * 本函数不阻塞、不丢数据。真正搬运由主机下次 IN 令牌触发（硬件 DMA）。
 */
uint16_t usb_cdc_send(const uint8_t *data, uint16_t len);

/* 读回主机 SET_LINE_CODING 设的串口参数（虚拟串口波特率仅供记录）。 */
void usb_cdc_get_line_coding(uint32_t *baud, uint8_t *stop, uint8_t *parity, uint8_t *bits);

/* CDC SERIAL_STATE 通知（预留）：正式启用时经 EP4 IN 上报线路状态。 */
void usb_cdc_notify_serial_state(void);

#endif /* __USB_CDC_H */
