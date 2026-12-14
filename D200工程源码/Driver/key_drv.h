/********************************** (C) COPYRIGHT *******************************
 * File Name          : key.h
 * Description        : 按键驱动：单击 / 双击 / 长按检测。
 *
 *  使用方法：
 *    1. 在 pin_config.h 中设置 KEY_PORT / KEY_PIN / KEY_ACTIVE_LOW。
 *    2. 调用 key_init() 初始化引脚。
 *    3. 周期调用 key_scan()（建议每 10~20ms 一次）。
 *    4. 用 key_set_callback() 注册单击/双击/长按回调。
 *       长按回调已在 main 里注册为"断开蓝牙等待重连"。
 *       单击/双击回调由用户自行注册实现。
 *******************************************************************************/

#ifndef __KEY_DRV_H
#define __KEY_DRV_H

#include <stdint.h>

/* 按键事件回调 */
typedef void (*key_event_cb_t)(void);

/* 初始化按键引脚（上拉输入） */
void key_init(void);

/* 按键扫描，需周期调用（建议 10~20ms 一次） */
void key_scan(void);

/* 注册事件回调，不需要的传 NULL */
void key_set_callback(key_event_cb_t single_click,
                      key_event_cb_t double_click,
                      key_event_cb_t long_press);

#endif /* __KEY_DRV_H */
