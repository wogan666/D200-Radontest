/********************************** (C) COPYRIGHT *******************************
 * File Name          : ble_name.h
 * Description        : 蓝牙广播名 / GATT 设备名的存储与校验（0x8B 改名命令用）。
 *
 *  名字来源：Data-Flash 0x72000 预留区（见 history.h 顶部布局）1 页。
 *  记录 28 字节：magic "BNM1" + len + name[18] + chk + pad，4 字节对齐
 *  （EEPROM_WRITE 要求）。无有效记录（出厂/损坏）时回落默认 "D200-BLE"。
 *
 *  约束：名字 1~BLE_NAME_MAX(18) 字节，全部可打印 ASCII(0x20~0x7E)。
 *        18 的来历：scan response 31 字节里还要放连接间隔(6B)与 TxPower(4B)。
 *
 *  生效：ble_name_set() 只改 RAM 与 Flash；广播数据由 peripheral.c 在
 *        ble_name_take_restart() 返回 1 时重建（断开连接后重开广播生效）。
 *******************************************************************************/
#ifndef __BLE_NAME_H
#define __BLE_NAME_H

#include <stdint.h>

#define BLE_NAME_MAX        18      /* 名字最大字节数（受 scan response 31B 限制） */
#define BLE_NAME_DEF        "D200-BLE"
#define BLE_NAME_DEF_LEN    8       /* 必须等于上面字符串的字符数：改名时同步改（上限 18） */

/* Flash 位置：0x72000 是 history.h 注释的"预留"区首页，独立一页不与历史/校准混用 */
#define BLE_NAME_FLASH_BASE 0x72000u

/* 上电调用一次：从 Flash 载入名字，无效记录回落默认 */
void ble_name_init(void);

/* 取当前名字（RAM 缓存，不需要时 name/len 可传 NULL） */
uint8_t ble_name_get(const uint8_t **name, uint8_t *len);

/* 校验并写入新名字（同时落 Flash）。返回 0 成功 / 1 参数非法（长度越界或含
 * 不可打印字符），失败不改动现名。成功后请调 ble_name_request_restart()。 */
uint8_t ble_name_set(const uint8_t *name, uint8_t len);

/* 改名成功后置"待重建广播"标志 */
void ble_name_request_restart(void);

/* 读取并清除待重建标志（读清语义）：1 = 需要重建 scanRspData/GATT 名 */
uint8_t ble_name_take_restart(void);

#endif /* __BLE_NAME_H */
