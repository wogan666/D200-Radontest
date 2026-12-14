/********************************** (C) COPYRIGHT *******************************
 * File Name          : sc7a26.h
 * Description        : SC7A26 三轴加速度传感器驱动（软件 I2C，引脚可替换）。
 *
 *  器件：士兰微 SC7A26（寄存器映射与 LIS3DH 完全不同，见 sc7a26.c 文件头），量程 ±2g。
 *  总线：独立软件 I2C，引脚在 pin_config.h 的 SC7A26_SCL/SDA 配置。
 *  地址：7 位 0x18（SDO=低）或 0x19（SDO=高），init 自动探测。
 *
 *  使用：
 *    sc7a26_init();                            // 上电初始化（ACC_EN、100Hz、±2g）
 *    int16_t x, y, z;
 *    if(sc7a26_read(&x, &y, &z) == 0) {        // 读三轴原始值（12bit）
 *        int32_t xmg = SC7A26_TO_MG(x);        // 原始值 -> 毫 g
 *    }
 *  读取一次约 1.5ms（100kHz 总线 6 字节），可在 UI 轮询里直接调用。
 *******************************************************************************/

#ifndef __SC7A26_H
#define __SC7A26_H

#include <stdint.h>

/* 初始化 I2C 引脚 + 传感器（PWR_CTRL.ACC_EN -> ACC_CONF 100Hz -> ACC_RANGE ±2g）。
 * 返回 0 成功；非 0 失败：
 *   1 = 两个地址都无应答（器件不在/接线错误）
 *   2/3 = 配置寄存器写入失败（假 ACK）
 *   4 = WHO_AM_I 读回不是 0x18（假 ACK 或非本家族器件）
 *   5/6/7 = 配置回读校验失败（假 ACK） */
uint8_t sc7a26_init(void);

/* 读三轴原始值。数据为 12bit 有符号数，已右移对齐到低位。
 * 按规格书灵敏度（±2g 档 So=0.061 mg/digit，16bit 口径 1g=16384LSB），
 * 12bit 口径下 1 LSB = 0.976 mg。
 * 返回 0 成功，1=总线失败，2=数据全 0（判为假 ACK 无效数据） */
uint8_t sc7a26_read(int16_t *x, int16_t *y, int16_t *z);

/* 读 WHO_AM_I (0x01) 芯片 ID。SC7A26 复位值应为 0x18。
 * 返回 0 成功（*id 有效），非 0 总线无应答。
 * 总线诊断用：若"成功"但 id==0x00，多半是 SDA 被钳低造成假 ACK。 */
uint8_t sc7a26_read_id(uint8_t *id);

/* 读 DATA_STAT (0x0B)。bit0 DRDY_ACC=1 表示三轴新数据全部就绪。
 * 诊断用：ID 能读到但 DRDY 恒 0 = 芯片在总线上但没在转换（ACC_EN 没生效）。 */
uint8_t sc7a26_read_status(uint8_t *st);

/* ---------------- 平放校准（掉电保存） ----------------
 * 流程：设备平放静止 -> calib_start() -> 每 500ms 调 calib_poll()
 *       -> 约 4 秒后完成，偏移自动存 DataFlash 0x76000 页并立即生效。
 * 目标：平放静止时读数为 X=0, Y=0, Z=+1000mg（显示口径）。
 * 静止/平放姿态检查失败则返回失败，保留原偏移。
 * 上电时 init 内部自动从 DataFlash 恢复上次校准偏移。 */
uint8_t sc7a26_calib_start(void);     /* 0=启动成功 1=正在校准中 2=传感器未就绪 */
uint8_t sc7a26_calib_poll(void);      /* 0=进行中/空闲 1=校准完成 2=校准失败 */
uint8_t sc7a26_calib_busy(void);      /* 1=校准进行中 */
uint8_t sc7a26_calib_progress(void);  /* 已采样本数 0..16（屏幕显示进度用） */
uint8_t sc7a26_calibrated(void);      /* 1=已有校准偏移（生效中） */

/* 原始值(12bit) -> 毫 g（±2g 档，按规格书灵敏度换算）：
 * 规格书灵敏度表（16bits 输出）：FS=0(±2g) So = 0.061 mg/digit，
 * 即 1g = 16384 LSB（16bit）= 1024 LSB（12bit），1 LSB(12bit) = 0.061*16 = 0.976 mg */
#define SC7A26_TO_MG(raw)   ((int32_t)(raw) * 16 * 61 / 1000)

#endif /* __SC7A26_H */
