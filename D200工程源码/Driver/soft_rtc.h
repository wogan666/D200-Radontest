/********************************** (C) COPYRIGHT *******************************
 * File Name          : soft_rtc.h
 * Description        : 软件日历时钟（Unix 秒），时基 = TMOS 系统时钟。
 *
 *  CH592 没有 RTC 电池，断电后时间丢失。上位机连接后应先发 0x8D 校时，
 *  校时之前 rtc_valid() 为 0，历史记录不会采样。
 *
 *  精度：跟随 TMOS 时基（625us/tick），晶振级精度，7 天累计漂移秒级，
 *  上位机可周期性重新校时消除。
 *******************************************************************************/

#ifndef __SOFT_RTC_H
#define __SOFT_RTC_H

#include <stdint.h>

/* 校时（Unix 秒，UTC 或本地时间戳由上位机约定，模块只负责保存与走秒） */
void rtc_set(uint32_t unix);

/* 是否已校时（上电后、校时前为 0） */
uint8_t rtc_valid(void);

/* 当前 Unix 秒；未校时时返回 0 */
uint32_t rtc_get(void);

#endif /* __SOFT_RTC_H */
