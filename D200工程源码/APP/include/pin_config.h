/********************************** (C) COPYRIGHT *******************************
 * File Name          : pin_config.h
 * Description        : 项目引脚集中配置文件。
 *                      换板子/改接线时只需要修改本文件，无需改动驱动代码。
 *
 * 说明：
 *   - 所有引脚宏统一使用 GPIO_Pin_x（值为 1<<x），与 BV(x) 等价。
 *   - 复用引脚（如 SPI0 的 SCK/MOSI）由硬件外设固定，改了也无效，请勿改动。
 *   - 不用的引脚（如背光直连 3V3）把对应宏设为 0 即可关闭控制。
 *******************************************************************************/

#ifndef __PIN_CONFIG_H
#define __PIN_CONFIG_H

#include "CH59x_common.h"

/* ==================================================================
 *  端口标记常量
 *  CH59x 标准库只提供 GPIOA_xxx / GPIOB_xxx 函数与宏，并没有定义
 *  GPIOA / GPIOB 这两个标识符。而本文件用它们做“端口选择”标记，
 *  下面这两行必须存在，否则 key_drv.c / wth20.c 里的
 *      #if (KEY_PORT == GPIOA)
 *  会因为两个未定义标识符都按 0 处理而恒为真，导致端口判断永远选 A 口。
 * ================================================================== */
#define GPIOA               0
#define GPIOB               1

/* ==================================================================
 *  ST7735S TFT（SPI0 接口，160x80 横屏）
 *  SCK / MOSI 为 SPI0 硬件固定引脚，不可随意修改
 *  注意：驱动必须用三线制主机输出（SPI0_MasterDefInit），
 *        数据才是从 PA14(MOSI) 出去的。
 * ================================================================== */
#define PIN_LCD_SCK         GPIO_Pin_13     /* PA13, SPI0 SCK   (硬件固定) */
#define PIN_LCD_MOSI        GPIO_Pin_14     /* PA14, SPI0 MOSI  (硬件固定) */
#define PIN_LCD_CS          GPIO_Pin_12     /* PA12,  片选 */
#define PIN_LCD_DC          GPIO_Pin_15     /* PA15,  数据/命令选择 */
/* 复位脚：PCB 原理图确认 LCD RES 接 MCU 的 PA9（CH592F 第 7 脚，复用 TXD1/AIN3）。
 * 注意 PA9/PA8 是 UART1 的默认引脚，本项目串口已改用 UART3（PA4/PA5，GAS 模组），
 * UART1 空出，PA9 可以自由当 GPIO。
 * 必须由 MCU 推挽输出驱动：RES 若悬空/被拉低，屏会一直处于复位态 ——
 * 表现就是全黑、一条命令都不响应。 */
#define PIN_LCD_RST         GPIO_Pin_9      /* PA9,  硬件复位（低有效） */
#define PIN_LCD_RST_PORT    GPIOA           /* 复位脚所在端口 */

/* 背光：已确认本板没有背光控制（BLK 直连 3V3 常亮），这里保持 0。
 *   PA4 只作 UART3 RX（GAS 模组数据线），USB 侧不再占用/驱动它。 */
#define PIN_LCD_BLK         0
#define PIN_LCD_BLK_PORT    GPIOA

/* ==================================================================
 *  LED
 *  PCB 原理图上没有 LED；原开发板的 LED1(PB7) 现在接了 I2C SDA。
 *  置 0 使 LED 宏变成空操作，防止误把 I2C 数据线当 LED 翻转。
 * ================================================================== */
#define PIN_LED1            0               /* 新 PCB 无 LED，PB7 已改作 I2C SDA */

/* ==================================================================
 *  按键（单击 / 双击 / 长按）
 *   KEY_PORT:  GPIOA 或 GPIOB
 *   KEY_PIN:   按键引脚（GPIO_Pin_x）
 *   低电平按下（上拉输入），如需高电平按下改 KEY_ACTIVE_LOW 为 0
 *
 *  PCB 原理图：KEY1 接 PA8（第 6 脚，复用 RXD1/AIN2）。
 *  UART1 已让出 PA8/PA9（串口改用 UART3），PA8 空出可作按键。
 * ================================================================== */
#define KEY_PORT            GPIOA           /* 按键所在端口 */
#define KEY_PIN             GPIO_Pin_8      /* PA8, KEY1 */
#define KEY_ACTIVE_LOW      1               /* 1=低电平有效, 0=高电平有效 */

/* HAL/KEY.c（HAL.h 引入）编译期引用这两个宏，必须保留；
 * 运行时按键走 Driver/key_drv.c，不使用 HAL 的按键扫描。
 * PIN_KEY2 置 0：PB4 现在是 I2C SCL，不能再当按键用 */
#define PIN_KEY1            KEY_PIN
#define PIN_KEY2            0               /* PB4 已改作 I2C SCL */

/* ==================================================================
 *  UART（外部串口透传）
 *  CH592 有 UART0~UART3 共 4 路，通过 UART_PORT_USE 选择。
 *  引脚映射（RB_PIN_UARTx 控制）：
 *    UART0: 0=PB4/PB7,  1=PA15/PA14
 *    UART1: 0=PA8/PA9,   1=PB12/PB13
 *    UART2: 0=PA6/PA7,   1=PB22/PB23
 *    UART3: 0=PA4/PA5,   1=PB20/PB21
 *  注意选的引脚不要和 LCD/LED/KEY 冲突。
 *
 *  PCB 原理图：氡气模组 GAS-TX→PA4(RXD3)、GAS-RX→PA5(TXD3)，
 *  正好是 UART3 默认映射，故 UART_PORT_USE 改为 3。
 *  PB12/PB13（DBG_RX/DBG_TX）是 UART1 重映射脚，原理图预留为调试口，
 *  现在由 uart_dbg.c 单独驱动，与 UART3 同时工作（两路外设独立，互不影响）。
 * ================================================================== */
#define UART_PORT_USE       3           /* 使用 UART3（GAS 模组，PA4/PA5） */
#define UART_BAUDRATE       9600        /* 波特率 */
#define UART_PIN_REMAP      0           /* 0=默认引脚, 1=重映射引脚 */

/* ==================================================================
 *  调试串口（UART1 重映射 → PB12 = RXD1_ / PB13 = TXD1_）
 *  与模组口（UART3/PA4/PA5）同时工作，跑上位机命令协议，纯被动应答：
 *  主机发命令、工装回应答，不主动上报任何事件。
 *  波特率独立设置，改这里就行（上位机串口助手要一致）。
 * ================================================================== */
#define UART_DBG_BAUDRATE   9600        /* 调试口波特率（8N1），与模组口一致 */

/* ==================================================================
 *  SC7A26 三轴加速度传感器（软件 I2C，独立总线，与温湿度 I2C 分开）
 *
 *  PCB 原理图：3D_SCL→PB15（第 8 脚，复用 SWCLK）
 *              3D_SDA→PB14（第 9 脚，复用 SWDIO）
 *  注意：这两根线同时是 SWD 下载/调试脚，烧录固件时传感器会看到
 *  总线上的杂波，但 SC7A26 只认自己的地址和时序，不会受影响；
 *  程序运行后把这两脚配成普通推挽 GPIO 即可，不要开 HAL_SLEEP
 *  之外的功能去复用它们。
 * ================================================================== */
#define SC7A26_SCL_PORT     GPIOB           /* 3D 传感器 I2C 时钟端口 */
#define SC7A26_SCL_PIN      GPIO_Pin_15     /* PB15, 3D_SCL */
#define SC7A26_SDA_PORT     GPIOB           /* 3D 传感器 I2C 数据端口 */
#define SC7A26_SDA_PIN      GPIO_Pin_14     /* PB14, 3D_SDA */

/* ==================================================================
 *  WTH20 温湿度传感器（软件 I2C，引脚可替换）
 *   SCL / SDA 可任选 GPIO，改下面四个宏即可。
 *   注意：SCL/SDA 需外接上拉电阻（4.7kΩ）。
 *
 *  PCB 原理图：I2C_SCL→PB4（第 15 脚）、I2C_SDA→PB7（第 14 脚）。
 *  注意 PB7 是开发板原 LED1 的位置，新板已让给 I2C（PIN_LED1 已置 0）。
 *
 *  本板引脚占用全景（CH592F QFN28）：
 *     PA4/PA5  = UART3（氡气模组 GAS-TX/GAS-RX）
 *     PA8      = 按键 KEY1        PA9 = LCD RST
 *     PA10/PA11 = 外部 32.768K 晶振（X32K）
 *     PA12~PA15 = LCD SPI（CS/SCK/MOSI/DC）
 *     PB4/PB7   = I2C SCL/SDA（WTH20）
 *     PB10/PB11 = USB D-/D+        PB22 = BOOT 按键
 *     PB12/PB13 = DBG_RX/DBG_TX（UART1 重映射，调试预留）
 *     PB14/PB15 = SWD，PB23 = nRST
 * ================================================================== */
#define WTH20_SCL_PORT      GPIOB           /* I2C 时钟端口 */
#define WTH20_SCL_PIN       GPIO_Pin_4      /* PB4,  I2C SCL */
#define WTH20_SDA_PORT      GPIOB           /* I2C 数据端口 */
#define WTH20_SDA_PIN       GPIO_Pin_7      /* PB7,  I2C SDA */

#endif /* __PIN_CONFIG_H */
