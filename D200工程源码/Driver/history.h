/********************************** (C) COPYRIGHT *******************************
 * File Name          : history.h
 * Description        : 本地历史记录（7 天 × 1 条/小时 = 168 条，4H 平均浓度）。
 *
 *  存储介质：CH592 片内 Data-Flash（掉电保存）。
 *    区域：0x70000 起 2 页 × 4KB = 8KB，双 bank 轮换
 *          （0x76000 让给三轴传感器校准参数，见 sc7a26.c；
 *            0x77000 留给 BLE SNV，见 CONFIG.h 的 BLE_SNV_ADDR，
 *            0x78000 起是 Bootloader 区，绝对不能碰）
 *    记录：8 字节对齐（ts 4B + val 2B + 模组状态 1B + 填充 1B）
 *    每 bank 顺序写 168 条（1344 字节），写满后切到另一个 bank，
 *    先擦掉目标页（里面是上一轮那 168 条，已全部滑出 7 天窗口）再从头写。
 *    上电：两个 bank 各扫一遍，合并出"最近 168 条"到 RAM。
 *
 *  为什么是双 bank 而不是单 bank 追加：
 *    168 条只占 1344 字节，而 Flash 最小擦除单位是 4KB 一页。单 bank 顺序
 *    写到第 169 条就得擦整页——等于每 7 天把所有历史清空一次（掉电重启后
 *    只剩 1 条）。双 bank 轮换时被擦的永远是"上一轮那 168 条"，当前 bank
 *    的 168 条始终完好，掉电最多丢正在写的那一条。
 *
 *  记录内容：Unix 时间戳（上位机 0x8D 校时后才有）+ 4H 平均浓度
 *  原始值（0.1 Bq/m3 单位，即实际值 × 10；0xFFFF = 无效）+
 *  采样时刻的模组工作状态（0 正常 / 1 电源干扰 / 2 故障 / 3 诊断中 / FF 未知）。
 *  Flash 里状态按"真实值+1"存（1~4），0/FF = 未知——这样旧版记录
 *  （状态字节为 0）读出来是"未知"而不是误显示成"正常"。
 *
 *  采样判定（history_tick 每 60 秒检查一次）：
 *    1) 已校时（rtc_valid）
 *    2) 4H 平均有效（radon_range_valid，0xFFFF 无效标记会被排除）
 *    3) 距上一条记录已过 3600 秒（用绝对时间戳判，断电重启不影响）
 *    三条全满足才写一条；刚校时且没有任何历史时，第 3 条自动成立。
 *    手动 0x8F 触发的 history_sample_now() 只判 1)2)，不判间隔。
 *******************************************************************************/

#ifndef __HISTORY_H
#define __HISTORY_H

#include <stdint.h>

/* 保留条数：7 天 × 24 小时，一条不多（0x90 导出的也就是这些） */
#define HISTORY_MAX         168
#define HISTORY_PER_BANK    HISTORY_MAX     /* 每个 bank 正好一轮 7 天 */

/* Flash 布局（与 history.c 共用，测试也引用这些宏） */
#define HISTORY_FLASH_BASE  0x70000u        /* Data-Flash 起始（DATA_FLASH_ADDR） */
#define HISTORY_PAGE_SIZE   4096u           /* 擦除单位 */
#define HISTORY_BANKS       2u              /* 双 bank 轮换 */
#define HISTORY_FLASH_SIZE  (HISTORY_BANKS * HISTORY_PAGE_SIZE)   /* 8KB */
#define HISTORY_VAL_INVALID 0xFFFF

typedef struct
{
    uint32_t ts;                        /* Unix 秒 */
    uint16_t val;                       /* 浓度 ×10 (0.1 Bq/m3)，无效 = 0xFFFF */
    uint8_t  st;                        /* 模组工作状态 0/1/2/3，0xFF = 未知（含旧记录） */
} hist_rec_t;

/* 上电调用一次：扫描两个 bank 恢复最近 168 条（约毫秒级） */
void history_init(void);

/* 500ms 周期调用（peripheral.c 周期事件里）；每 60 秒检查一次采样条件 */
void history_tick(void);

/* 当前有效条数（0 ~ HISTORY_MAX） */
uint16_t history_count(void);

/* 按序号取记录：idx 0 = 最旧，count-1 = 最新；越界返回 0 */
uint8_t history_get(uint16_t idx, hist_rec_t *out);

/* 清空（两个 bank 一起擦，上位机 0x8C 命令） */
void history_clear(void);

/* 调试/测试用：立即采样一条（正常流程由 history_tick 每小时触发）。
 * 返回 1 = 已写入；0 = 条件不满足（未校时 / 氡气数据无效），未写入。 */
uint8_t history_sample_now(void);

/* 调试观测（0x94 D0=8）：当前写入位置与 Flash 读/写/擦失败计数。
 * 写失败意味着记录只存在 RAM、掉电即丢——掉电后历史丢失时先看这里。
 * wlast=最近一次写失败的 ROM 状态码（0xFF = 命令报成功但读回不一致）。 */
void history_dbg_info(uint16_t *count, uint8_t *bank, uint16_t *slot,
                      uint16_t *wfail, uint16_t *efail, uint8_t *wlast);

#endif /* __HISTORY_H */
