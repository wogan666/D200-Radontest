/********************************** (C) COPYRIGHT *******************************
 * File Name          : peripheral.h
 * Description        : BLE 从机应用任务（透传服务 + 事件调度）。
 *******************************************************************************/

#ifndef PERIPHERAL_H
#define PERIPHERAL_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Peripheral Task Events（事件位，每位对应主循环里的一件独立工作）
 * 命名：SBP_ 前缀是 WCH 例程遗留（Simple BLE Peripheral），沿用保持一致性。
 * EVT 名字统一说"做什么"，不说"因为什么被触发"。 */
#define SBP_START_DEVICE_EVT    0x0001  /* 启动 BLE 协议栈（只发生一次） */
#define SBP_PERIODIC_EVT        0x0002  /* 500ms 周期：刷 UI */
#define SBP_READ_RSSI_EVT       0x0004  /* 2s 周期：读信号强度 */
#define SBP_PARAM_UPDATE_EVT    0x0008  /* 连接后请求改连接参数 */
#define SBP_PHY_UPDATE_EVT      0x0010  /* 连接后请求切 2M PHY */
#define SBP_SEND_BLE_EVT        0x0020  /* 把 gw_tx_ring[BLE] 队列发给手机 */
#define SBP_SEND_USB_EVT        0x0040  /* 把 gw_tx_ring[USB/UART] 队列发给 USB 和 UART */
#define SBP_KEY_SCAN_EVT        0x0080  /* 20ms 周期：按键扫描 */
#define SBP_USB_READY_EVT       0x0100  /* USB 枚举完成：延迟 1s 发就绪帧 */
#define SBP_ACCEL_EVT           0x0200  /* 50ms 周期：三轴传感器 20Hz 读取+刷新 */
#define SBP_DBG_RX_EVT          0x0400  /* 调试串口收到字节：取出喂协议解析 */
#define SBP_DBG_TX_EVT          0x0800  /* 调试串口发送队列有应答待发 */
#define SBP_BLE_NAME_EVT        0x1000  /* 改名待生效：应答发出后断连，让新名字立即广播 */
#define SBP_BLE_SET_EVT        0x2000  /* 0x95 蓝牙开关请求：应答发出后执行关/开 */

typedef struct
{
    uint16_t connHandle;        /* Connection handle of current connection */
    uint16_t connInterval;
    uint16_t connSlaveLatency;
    uint16_t connTimeout;
} peripheralConnItem_t;

extern uint8_t Peripheral_TaskID;

/* Task Initialization for the BLE Application */
extern void Peripheral_Init(void);

/* Task Event Processor for the BLE Application */
extern uint16_t Peripheral_ProcessEvent(uint8_t task_id, uint16_t events);

/*
 * 由 USB / UART 中断调用：唤醒 BLE 任务处理各发送队列（gw_tx_ring[]）。
 * 只做 tmos_set_event，不在中断里搬数据。
 */
extern void Peripheral_KickTx(void);
/* 调试串口接收中断里调用：置事件，把环形缓冲里的字节交给协议解析器。
 * 中断里不能跑 proto_feed（它可能读 Flash 历史记录），所以必须转事件。 */
extern void Peripheral_KickDbgRx(void);

/* 断开当前 BLE 连接，协议栈会自动重新广播等待重连 */
extern void Peripheral_Disconnect(void);

/* 蓝牙总开关（长按按键切换）：
 * 关 = 断开连接 + 停止广播（断链后不自动重开），屏幕不显示蓝牙图标；
 * 开 = 重新开始广播，未连接闪烁、连接后图标常亮。
 * 上电默认开。 */
extern void    Peripheral_BleToggle(void);
extern uint8_t Peripheral_BleEnabled(void);

/* 0x95 蓝牙开关（协议命令下发）：置目标状态并触发事件。
 * 关蓝牙时若有连接，等成功应答真正发出（BLE 通知发完）后再断开并停广播；
 * 开蓝牙立即生效，重新开始广播。 */
extern void    Peripheral_RequestBleSet(uint8_t on);

#ifdef __cplusplus
}
#endif

#endif
