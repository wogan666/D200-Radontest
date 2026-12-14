/********************************** (C) COPYRIGHT *******************************
 * File Name          : wth20.h
 * Description        : WTH20 温湿度传感器驱动（软件 I2C，引脚可替换）。
 *
 *  协议：与 AHT20 / DHT20 兼容，I2C 地址 0x38。
 *  引脚：SCL / SDA 在 pin_config.h 中配置，可任选 GPIO。
 *
 *  使用：
 *    wth20_init();                  // 初始化引脚 + 传感器校准
 *    float t, h;
 *    if(wth20_read(&t, &h) == 0) {  // 触发测量并读取
 *        // t = 温度(°C), h = 湿度(%RH)
 *    }
 *******************************************************************************/

#ifndef __WTH20_H
#define __WTH20_H

#include <stdint.h>

/* 初始化 I2C 引脚 + 传感器（校准）。返回 0 成功，非 0 失败 */
uint8_t wth20_init(void);

/* 触发一次测量并读取温湿度。
 *   temp: 输出温度（°C），可为 NULL
 *   humi: 输出湿度（%RH），可为 NULL
 *   返回 0 成功，非 0 失败
 * 注意：内部阻塞等待测量完成（~80ms），BLE 主循环慎用；
 *       主循环请用下面的 trigger/fetch 分步接口。
 */
uint8_t wth20_read(float *temp, float *humi);

/* 分步接口（非阻塞）：先 trigger 发测量命令，稍后（>100ms）再 fetch 取结果。
 * fetch 在传感器仍在测量时返回 2，调用方可稍后重试。 */
uint8_t wth20_trigger(void);
uint8_t wth20_fetch(float *temp, float *humi);

#endif /* __WTH20_H */
