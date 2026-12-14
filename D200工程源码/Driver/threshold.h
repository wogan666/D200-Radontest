/********************************** (C) COPYRIGHT *******************************
 * File Name          : threshold.h
 * Description        : 预警/报警阈值的存储与校验（0x89 写阈值命令用）。
 *
 *  数值来源：Data-Flash 0x73000 预留区（见 history.h 顶部布局）1 页。
 *  记录 16 字节：magic "THW1" + warn(2B) + alarm(2B) + chk + pad，4 字节对齐
 *  （EEPROM_WRITE 要求）。无有效记录（出厂/损坏）时回落默认 150 / 400 Bq/m³。
 *
 *  与蓝牙名（0x72000，ble_name.c）同模式：写命令上下文直接擦写 Flash，
 *  掉电保存，上电 init 自动恢复。
 *******************************************************************************/
#ifndef __THRESHOLD_H
#define __THRESHOLD_H

#include <stdint.h>

#define TH_WARN_DEF         150u    /* 预警阈值默认值（Bq/m³） */
#define TH_ALARM_DEF        400u    /* 报警阈值默认值（Bq/m³） */
#define TH_VALUE_MAX        60000u  /* 协议允许的单值上限（0x89 已先行校验） */

/* Flash 位置：0x73000 是 history.h 注释的"预留"区第二页，
 * 第一页 0x72000 已被蓝牙名占用（ble_name.c），独立一页互不影响 */
#define TH_FLASH_BASE       0x73000u

/* 上电调用一次：从 Flash 载入阈值，无效记录回落默认 150/400 */
void threshold_init(void);

/* 取当前阈值（RAM 缓存，单位 Bq/m³） */
float threshold_warn_get(void);
float threshold_alarm_get(void);

/* 设置阈值并落 Flash（掉电保存）。内部钳位：warn >= 0、alarm >= warn。
 * 返回 0 成功（RAM 与 Flash 均已更新）/ 1 数值越界（>TH_VALUE_MAX）不改动。 */
uint8_t threshold_set(float warn, float alarm);

#endif /* __THRESHOLD_H */
