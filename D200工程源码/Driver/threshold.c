/********************************** (C) COPYRIGHT *******************************
 * File Name          : threshold.c
 * Description        : 预警/报警阈值存储实现（Data-Flash 单页 + RAM 缓存）。
 *
 *  Flash 0x73000 页记录 16 字节（4 字节对齐，EEPROM_WRITE 要求）：
 *      magic "THW1"(4B LE) + warn(2B LE) + alarm(2B LE) + chk(1B) + pad(7B)
 *  chk = warn/alarm 四个字节累加和取反加一（低 8 位）。
 *  数值存 u16（0x89 协议本身按整数大端传输，单位 Bq/m³，≤60000）。
 *
 *  地址换算与 history.c / sc7a26.c / ble_name.c 相同：ROM 命令用区内偏移
 *  （绝对地址 - FLASH_ROM_MAX_SIZE，FLASH_ROM_MAX_SIZE = 0x70000）。
 *  EEPROM_ERASE/WRITE 耗时 <1ms，可在协议命令上下文直接调用。
 *******************************************************************************/
#include <string.h>
#include "threshold.h"
#include "CH59x_common.h"       /* EEPROM_READ/WRITE/ERASE、FLASH_ROM_MAX_SIZE */

/* "THW1" 小端 */
#define TH_MAGIC        0x31574854u

typedef struct __attribute__((aligned(4)))
{
    uint32_t magic;
    uint16_t warn;
    uint16_t alarm;
    uint8_t  chk;
    uint8_t  pad[7];
} th_rec_t;

static th_rec_t s_rec;                  /* 4 字节对齐缓冲（EEPROM_WRITE 要求） */

/* 计算校验：warn/alarm 四个字节求和取反加一 */
static uint8_t th_chk(const th_rec_t *r)
{
    const uint8_t *p = (const uint8_t *)&r->warn;
    uint8_t sum = 0;
    uint8_t i;

    for(i = 0; i < 4; i++)
    {
        sum = (uint8_t)(sum + p[i]);
    }
    return (uint8_t)((uint8_t)(~sum) + 1u);
}

/* 校验通过返回 1 */
static uint8_t rec_valid(void)
{
    if(s_rec.magic != TH_MAGIC ||
       s_rec.warn == 0 || s_rec.warn > TH_VALUE_MAX ||
       s_rec.alarm == 0 || s_rec.alarm > TH_VALUE_MAX)
    {
        return 0;
    }
    return (s_rec.chk == th_chk(&s_rec)) ? 1u : 0u;
}

/* 上电调用一次：从 Data-Flash 载入报警阈值；记录无效（出厂/损坏）时回落
 * 默认值（预警 150 / 报警 400 Bq/m³）。只填 RAM 不写 Flash，保留出厂态全 FF。 */
void threshold_init(void)
{
    memset(&s_rec, 0, sizeof(s_rec));
    EEPROM_READ(TH_FLASH_BASE - FLASH_ROM_MAX_SIZE, &s_rec, sizeof(s_rec));

    if(!rec_valid())
    {
        s_rec.magic = TH_MAGIC;
        s_rec.warn  = TH_WARN_DEF;
        s_rec.alarm = TH_ALARM_DEF;
        s_rec.chk   = th_chk(&s_rec);   /* 只填 RAM，不落 Flash：出厂态 Flash 保持全 FF */
    }
}

float threshold_warn_get(void)
{
    return (float)s_rec.warn;
}

/* 取报警阈值（Bq/m³）。与上电顺序无关：未初始化时 s_rec 为 0，返回 0。 */
float threshold_alarm_get(void)
{
    return (float)s_rec.alarm;
}

/* 写入新阈值并落 Flash（掉电保存）。约束：报警值自动抬到不低于预警值；
 * 超上限 TH_VALUE_MAX 返回 1 且不写；四舍五入到整数 Bq/m³。返回 0=成功。 */
uint8_t threshold_set(float warn, float alarm)
{
    if(warn < 0.0f)  warn = 0.0f;
    if(alarm < warn) alarm = warn;      /* 约束：报警阈值不低于预警阈值 */

    if(warn > (float)TH_VALUE_MAX || alarm > (float)TH_VALUE_MAX)
    {
        return 1;
    }

    s_rec.magic = TH_MAGIC;
    s_rec.warn  = (uint16_t)(warn + 0.5f);      /* 四舍五入到整数 Bq/m³ */
    s_rec.alarm = (uint16_t)(alarm + 0.5f);
    s_rec.chk   = th_chk(&s_rec);

    EEPROM_ERASE(TH_FLASH_BASE - FLASH_ROM_MAX_SIZE, 4096);
    (void)EEPROM_WRITE(TH_FLASH_BASE - FLASH_ROM_MAX_SIZE, &s_rec, sizeof(s_rec));
    /* RAM 已更新、本次上电必然生效；写失败（极少见）仅影响掉电保存 */
    return 0;
}
