/********************************** (C) COPYRIGHT *******************************
 * File Name          : radon.h
 * Description        : 氡气模组通讯驱动（二进制 9 字节帧协议，9600-8N1）。
 *
 *  模组协议（问答式/主动式两种帧，详见 radon.c 文件头）：
 *    主动上传：模组上电 20s 无命令后自动每 1s 发一帧
 *      FF 3B 18 [小数位] [c1h] [c1l] [c2h] [c2l] [校验]
 *    问答查询（radon_poll_frame 生成）：
 *      FF 01 86 00 00 00 00 00 79
 *        -> 应答 FF 86 [c1h][c1l][c2h][c2l][预留][工作状态][CHK]
 *    c1 = 4h 滚动平均，c2 = 24h 滚动平均，实际值 = 原始值 x 分辨率(小数位)
 *    某个窗口的原始值为 0xFFFF = 该窗口暂无数据（不是 6553.5 Bq/m3），
 *    此时 radon_range_valid() 返回 0，radon_range() 返回 0。
 *
 *    模组新协议：0x86 应答帧 [7] 由「预留」改为「工作状态」（帧长/校验不变），
 *    取值见下方 RADON_MOD_ST_*；主动上传 0x3B 帧不带状态位。
 *    状态只在 RAM 保存，由 0x86 上行应答 D5 与 0x94 D0=1 文本上报上位机。
 *
 *  用法：
 *    radon_init();                                  // 上电清状态
 *    radon_feed(buf, len);                          // UART 接收中断里调用
 *    if(radon_range_valid(RADON_RANGE_4H))
 *        bq = radon_range(RADON_RANGE_4H);
 *    uint8_t st = radon_mod_status();               // 模组工作状态
 *******************************************************************************/

#ifndef __RADON_H
#define __RADON_H

#include <stdint.h>

/* 统计窗口编号（与 UI 底部选择器顺序一致） */
#define RADON_RANGE_4H      0
#define RADON_RANGE_24H     1

/* 帧长度（查询帧/应答帧/主动帧统一 9 字节） */
#define RADON_FRAME_LEN     9

/* 模组工作状态（0x86 应答帧 [7]，模组侧协议定义；原为预留字节）。
 * 固件只做字面保存与原样透传，不把未知值强行解释成"正常"。 */
#define RADON_MOD_ST_NORMAL     0       /* 模组正常 */
#define RADON_MOD_ST_NOISE      1       /* 供电电源干扰大 */
#define RADON_MOD_ST_FAULT      2       /* 模块检测电路故障 */
#define RADON_MOD_ST_DIAG       3       /* 正在进行检测电路诊断 */
#define RADON_MOD_ST_UNKNOWN    0xFF    /* 上电后尚未收到过 0x86 应答帧 */

/* 清空解析状态（上电调用一次） */
void radon_init(void);

/* 喂入 UART 收到的原始字节，可在中断上下文调用。
 * 自动识别 0x86 应答帧和 0x3B 主动上传帧，校验通过的才更新数据。 */
void radon_feed(const uint8_t *data, uint16_t len);

/* 生成问答模式查询帧（FF 01 86 ... 79），需要主动查询时发出 */
void radon_poll_frame(uint8_t out[RADON_FRAME_LEN]);

/* ---- 震动异常上报（工装 -> 模组） ----
 * 用途：震动会使模组脉冲计数异常增大。模组侧约定——收到本帧就把
 *       当前这一秒的脉冲计数整段丢弃，不需要时间戳/变化量。
 * 数据来源：ui 层 20Hz 检测（ui_vib_event_take / ui_vib_mask）。
 * 流程（每 500ms 调一次 radon_vib_poll）：
 *     有事件 -> radon_vib_event(mask) 攒窗口（掩码或、拍数累加）
 *     radon_vib_poll(buf) 返回 1 -> uart_port_send(buf, RADON_FRAME_LEN)
 * 节奏：抖动持续期间每 1s 一帧（对齐模组 1s 计数周期），停止后不再发。
 * 帧格式：FF 01 B1 00 00 00 00 00 CHK（模组侧协议定稿，内容固定，
 *        CHK 恒为 0x4E；掩码/拍数不再进帧，仅固件内部记账供
 *        0x94 D0=6/D0=7 观测）
 * 工装->模组出帧（查询帧 + 本帧）的全部常量与组装集中在 radon.c 顶部
 * 宏区和 radon_poll_frame() / radon_vib_frame() 两个函数，改协议只动那里。 */
void    radon_vib_event(uint8_t mask);
void    radon_vib_frame(uint8_t out[RADON_FRAME_LEN]);
uint8_t radon_vib_poll(uint8_t out[RADON_FRAME_LEN]);
void    radon_vib_last(uint8_t *mask, uint8_t *cnt, uint16_t *total);
/* 取最近一帧发给模组的掩码/拍数 + 上电累计帧数（0x94 D0=6 观测用，指针可 NULL） */

/* 指定窗口的平均浓度，单位 Bq/m3；无数据返回 0 */
float radon_range(uint8_t range);

/* 指定窗口是否已有有效数据 */
uint8_t radon_range_valid(uint8_t range);

/* 是否任意一种数据可用 */
uint8_t radon_valid(void);

/* 最近一次的 4h 窗口浓度，单位 Bq/m3 */
float radon_bq(void);

/* 模组当前小数位设置（0=整数 / 1=0.1 / 2=0.01），上行协议用它还原真实值 */
uint8_t radon_decimals(void);

/* 最近一帧 0x86 应答里的模组工作状态（RADON_MOD_ST_*），仅 RAM 保存；
 * 未收到过 0x86 帧时返回 RADON_MOD_ST_UNKNOWN(0xFF)。 */
uint8_t radon_mod_status(void);

/* 诊断量：rx_bytes 在涨而 frames 不涨 = 波特率或协议不匹配；
 * bad_frames 持续增长 = 线路干扰或波特率漂移。 */
uint32_t radon_rx_bytes(void);
uint32_t radon_frames(void);
uint32_t radon_bad_frames(void);

#endif /* __RADON_H */
