/*******************************************************************************
 * rn_lib.h —— 氡气工装串口通讯协议解析库（库函数版）
 *
 * 适用协议：《氡气检测工装通讯协议（对外版·简明）V1.1（2026-12-03）》
 *   帧结构：AA | CMD | STATUS | LEN | DATA | CHK
 * 通道：UART（工装通讯串口 PB12/PB13，9600-8N1）或 USB 虚拟串口，帧格式一致
 *
 * 对外支持的命令（查询/设置类，均为正式功能命令）：
 *   0x86 读氡气   0x87 读工装状态   0x88 写显示单位   0x89 写阈值
 *   0x8A 读阈值   0x8B 读/写蓝牙名  0x8D 校时          0x8E 读设备时间
 *   0x90 导出历史 0x92 读三轴姿态 0x93 读温湿度 0x95 蓝牙总开关 0x96 震动上报开关
 * 事件（工装 -> 上位机，主动上报）：
 *   0x81 设备就绪（仅 USB/BLE；UART 无）  0x82 导出完成   0x83 震动（三通道都发）
 *
 * 用法只要三步：
 *   1. 串口每收到字节（一个或一批都行），调 rn_parse(buf, n) —— 解析结果
 *      自动更新到下面 rn_ 开头的全局变量里，没有回调，主循环直接读变量
 *   2. 要发命令：调 rn_build_xxx()，把 rn_tx[] 前"返回值"个字节写串口即可
 *   3. 事件用标志位：rn_ready / rn_export_done / rn_vib 置 1 后自己清 0
 *      （注意：0x81 就绪事件仅 USB/BLE 通道发送，UART 通道无上电上报）
 *
 * 纯 C99：无 malloc、无平台依赖，任意 MCU 可移植。
 * 版本：V1.1（2026-12-03）
 ******************************************************************************/
#ifndef RN_LIB_H
#define RN_LIB_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ============================ 结果变量 ====================================
 * 解析成功后自动更新；float 已换算好真实值，无需再管小数位/补码。 */

/* ---- 0x86 氡气浓度（Bq/m³）---- */
extern float    rn_radon_4h;      /* 4h 滚动平均浓度（已换算小数位）        */
extern float    rn_radon_24h;     /* 24h 滚动平均浓度                       */
extern uint8_t  rn_radon_valid;   /* 1=有效 0=无效（0xFF FF 或 STATUS=FF）  */
extern uint8_t  rn_mod_status;    /* 模组工作状态（枚举值，非位域）：
                                     0=正常 1=供电电源干扰大
                                     2=模块检测电路故障 3=正在检测电路诊断
                                     0xFF=上电后尚未收到模组应答           */

/* ---- 0x92 三轴姿态（SC7A26，后台 20Hz 采样，单位毫 g）---- */
extern int16_t  rn_acc_x;         /* X 轴毫克（水平静止约 0）               */
extern int16_t  rn_acc_y;         /* Y 轴毫克（水平静止约 0）               */
extern int16_t  rn_acc_z;         /* Z 轴毫克（水平静止约 +1000）           */
extern uint8_t  rn_acc_valid;     /* 1=有效 0=无效（STATUS=FF 传感器未读到） */

/* ---- 0x93 温湿度 ---- */
extern float    rn_temp;          /* 温度 °C（×10 换算已完成）              */
extern float    rn_humi;          /* 湿度 %RH                               */
extern uint8_t  rn_th_valid;      /* 1=有效                                 */

/* ---- 0x89/0x8A 预警/报警阈值（Bq/m³）---- */
extern uint16_t rn_warn;
extern uint16_t rn_alarm;

/* ---- 0x87 工装状态 ---- */
extern uint8_t  rn_gw_unit;       /* 0=Bq/m³ 1=pCi/L                        */
extern uint8_t  rn_gw_ble;        /* 0=BLE未连 1=已连                       */
extern uint8_t  rn_gw_usb;        /* 0=USB未连 1=已连                       */
extern uint8_t  rn_gw_alarm;      /* 0正常 1预警 2报警                      */

/* ---- 0x8E 设备时间 ---- */
extern uint32_t rn_dev_time;      /* Unix 秒（大端已拼好）                  */
extern uint8_t  rn_time_valid;    /* 0=设备未校时（STATUS=FF）              */

/* ---- 0x8B 蓝牙名字 ---- */
extern char     rn_ble_name[19];  /* 以 \0 结尾                             */

/* ---- 0x95 蓝牙总开关（应答回带执行后状态）---- */
extern uint8_t  rn_ble_on;        /* 0=蓝牙关 1=蓝牙开                      */
extern uint8_t  rn_ble_state_valid; /* 1=已收到过 0x95 应答                */

/* ---- 0x96 震动上报开关（两字节，RAM 易失：掉电恢复 向模组=1 / 0x83事件=0）---- */
extern uint8_t  rn_vib_to_mod;    /* 1=向氡模组发作废帧（上电默认 1）       */
extern uint8_t  rn_vib_to_host;   /* 1=向本机外发 0x83 震动事件（默认 0）   */
extern uint8_t  rn_vib_ctrl_valid;/* 1=已收到过 0x96 应答                  */

/* ---- 0x90 历史数据（每包最多 5 条，逐包更新）---- */
extern uint16_t rn_hist_total;    /* 全部历史总条数                         */
extern uint8_t  rn_hist_pkg;      /* 当前包序（1 起）                       */
extern uint8_t  rn_hist_cnt;      /* 本包条数 1~5                           */
extern uint32_t rn_hist_ts[5];    /* 各条 Unix 时间戳                       */
extern uint16_t rn_hist_val[5];   /* 各条浓度 ×10（Bq/m³）                  */
extern uint8_t  rn_hist_st[5];    /* 各条模组状态                           */

/* ---- 事件标志：解析到相应事件置 1，处理完后清 0 ---- */
extern uint8_t  rn_ready;         /* 0x81 设备就绪（仅 USB/BLE 通道发送，
                                     UART 通道无此上报，勿用它等上电）        */
extern uint8_t  rn_export_done;   /* 0x82 历史导出完成                      */
extern uint16_t rn_export_sent;   /* 0x82：实际已发条数                     */
extern uint8_t  rn_vib;           /* 0x83 检测到一次震动（空通知，不带数据）。
                                     三通道（USB/BLE/UART）都会发，但需先用
                                     rn_build_vib_ctrl() 打开 D1，上电默认关 */

/* ---- 诊断 ---- */
extern uint32_t rn_bad_frames;    /* 校验失败/格式错被丢弃的帧数            */
extern uint16_t rn_rx_frames;     /* 已正确解析的帧总数（探测链路/判断有无
                                     应答：发命令前后比对即可）             */

/* ============================ 接收解析 ==================================== */

/* 唯一的解析函数。串口每收到数据就调它——
 * 一次一个字节、一次一批、多帧粘一起，都能正确处理。 */
void rn_parse(const uint8_t *buf, uint16_t n);

/* ============================ 发送组帧 ====================================
 * 组好的帧放在 rn_tx[]，返回帧长度；把 rn_tx 前"返回值"个字节写串口即可。
 * 例：uint8_t n = rn_build_read_radon();
 *     HAL_UART_Transmit(&huart1, rn_tx, n, 100); */

extern uint8_t rn_tx[24];         /* 发送帧缓冲（最长帧：0x8B 写 18 字名 = 23 字节） */

uint8_t rn_build(uint8_t cmd, const uint8_t *data, uint8_t len); /* 通用组帧 */

/* 常用命令便捷函数（内部就是 rn_build） */
uint8_t rn_build_read_radon(void);                 /* 0x86 读氡气           */
uint8_t rn_build_read_status(void);                /* 0x87 读工装状态       */
uint8_t rn_build_set_unit(uint8_t unit);           /* 0x88 写显示单位 0=Bq 1=pCi */
uint8_t rn_build_read_threshold(void);             /* 0x8A 读阈值           */
uint8_t rn_build_set_threshold(uint16_t warn, uint16_t alarm); /* 0x89 写阈值 */
uint8_t rn_build_sync_time(uint32_t unix_sec);     /* 0x8D 校时             */
uint8_t rn_build_read_time(void);                  /* 0x8E 读设备时间       */
uint8_t rn_build_read_temp_hum(void);              /* 0x93 读温湿度         */
uint8_t rn_build_read_accel(void);                 /* 0x92 读三轴姿态（毫g）*/
uint8_t rn_build_export_history(void);             /* 0x90 导出全部历史     */
uint8_t rn_build_read_ble_name(void);              /* 0x8B 读蓝牙名         */
uint8_t rn_build_write_ble_name(const char *name); /* 0x8B 写蓝牙名，非法返回 0 */
uint8_t rn_build_ble_switch(uint8_t on);           /* 0x95 蓝牙开(1)/关(0)  */
uint8_t rn_build_ble_toggle(void);                 /* 0x95 空帧=切换（等效长按）*/
uint8_t rn_build_vib_ctrl(uint8_t to_mod,           /* 0x96 震动上报双开关：
                                                    D0 向模组 / D1 向本机 0x83 */
                          uint8_t to_host);

#ifdef __cplusplus
}
#endif
#endif /* RN_LIB_H */
