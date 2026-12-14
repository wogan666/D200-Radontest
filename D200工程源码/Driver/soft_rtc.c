/********************************** (C) COPYRIGHT *******************************
 * File Name          : soft_rtc.c
 * Description        : 软件日历时钟实现。
 *
 *  原理：rtc_set() 记下"Unix 秒基点 + 当时 TMOS 时钟读数"，之后
 *  rtc_get() = 基点 + (TMOS 时钟 - 基点时钟) / 1600。
 *  TMOS 时钟 625us/tick，1600 tick = 1s，无累计误差（除法即时计算）。
 *******************************************************************************/

#include "soft_rtc.h"

extern uint32_t TMOS_GetSystemClock(void);      /* TMOS 时钟，625us/tick */

#define RTC_TICKS_PER_SEC   1600u

static uint32_t s_base_unix;                    /* 校时那一刻的 Unix 秒 */
static uint32_t s_base_tick;                    /* 校时那一刻的 TMOS 时钟 */
static uint8_t  s_valid;

/* 校时（0x8D，D0..D3 大端 Unix 秒）：记下该秒与当时 TMOS 时钟作基点并置 s_valid=1。
 * 软件 RTC 断电丢时间、需重校；UTC/本地由上位机约定，<2001-09 的非法值由 proto.c 拦。 */
void rtc_set(uint32_t unix)
{
    s_base_unix = unix;
    s_base_tick = TMOS_GetSystemClock();
    s_valid     = 1;
}

/* 是否已校时：rtc_set 后置 1，上电未校时为 0；历史采样与 0x8E 读时间都依赖它。 */
uint8_t rtc_valid(void)
{
    return s_valid;
}

/* 取当前 Unix 秒 = 基点 + (当前 TMOS 时钟 - 基点时钟)/1600（625us/tick，1600=1s，
 * 即时除法无累计误差）；未校时返回 0，精度随 TMOS 晶振。 */
uint32_t rtc_get(void)
{
    if(!s_valid)
    {
        return 0;
    }
    return (uint32_t)(s_base_unix + (TMOS_GetSystemClock() - s_base_tick) / RTC_TICKS_PER_SEC);
}
