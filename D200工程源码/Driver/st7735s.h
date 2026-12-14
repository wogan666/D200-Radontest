/********************************** (C) COPYRIGHT *******************************
 * File Name          : st7735s.h
 * Description        : ST7735S (SPI, 160x80) TFT panel driver for CH592.
 *
 * 接线：所有引脚宏集中在 pin_config.h 中管理（PIN_LCD_*），
 *      改接线只需修改 pin_config.h，无需改动本文件。
 *      ST7735S         CH592
 *      SCL/SCK   <-->  PA13   (SPI0 SCK)
 *      SDA/MOSI  <-->  PA14   (SPI0 MOSI)  ← 数据必须走这脚
 *      CS        <-->  PA12
 *      DC/RS     <-->  PA15
 *      RST/RES   <-->  见 pin_config.h（CH592F 无 PB5，默认用软复位）
 *      VCC/GND   <-->  3.3V / GND
 *
 * 注意：SPI 必须用三线制主机输出（SPI0_MasterDefInit），
 *      不能用 SPI_2WIRE_MasterOutputInit——后者的数据是从 MISO(PA15) 出来的。
 *
 * 说明：本驱动不做整屏显存，采用"设定窗口 + 直接推送像素"的方式绘制。
 *******************************************************************************/

#ifndef __ST7735S_H
#define __ST7735S_H

#include <stdint.h>
#include "CH59x_common.h"
#include "pin_config.h"

/* ------------------------------------------------------------------
 * 可配置项：引脚统一在 pin_config.h 中管理，此处仅做别名映射
 * ------------------------------------------------------------------ */
#define LCD_SPI_SCK_PIN     PIN_LCD_SCK     /* SPI0 SCK  (硬件固定) */
#define LCD_SPI_MOSI_PIN    PIN_LCD_MOSI    /* SPI0 MOSI (硬件固定) */
#define LCD_CS_PIN          PIN_LCD_CS
#define LCD_DC_PIN          PIN_LCD_DC
#define LCD_RST_PIN         PIN_LCD_RST     /* 置 0 表示不用硬件复位，走 SWRESET */
#define LCD_RST_PORT        PIN_LCD_RST_PORT/* 复位脚端口（GPIOA / GPIOB） */
#define LCD_BLK_PIN         PIN_LCD_BLK     /* 置 0 关闭背光控制 */
#define LCD_BLK_PORT        PIN_LCD_BLK_PORT/* 背光脚端口（GPIOA / GPIOB） */

/* SPI 时钟分频：SPI 时钟 = 60MHz / 该值
 *   4 → 15MHz（默认，ST7735S 的 SCL 写周期下限 66ns ≈ 15.1MHz，已到规格边缘）
 *   6 → 10MHz（杜邦线较长 / 排线质量一般 / 出现偶发花屏时改用这个）
 *   8 → 7.5MHz（最保守）
 * 注意：改这个只影响刷屏速度，不影响显示内容是否正确。 */
#define LCD_SPI_CLOCK_DIV   4

/* 分辨率（横屏 160x80） */
#define LCD_PANEL_WIDTH     160
#define LCD_PANEL_HEIGHT    80

/* 默认旋转：
 *   1 = 横屏 160x80，0°（MADCTL=0x68）
 *   3 = 横屏 160x80，180°（MADCTL=0xA8，厂商 USE_HORIZONTAL=3）
 * PCB 装配方向与开发板相反，屏幕需旋转 180°，故由 3 改为 1 */
#define LCD_DEFAULT_ROTATION 1

/* 横屏面板 RAM 起始偏移（旋转表内会按方向覆盖，这里只作默认值） */
#define LCD_COL_OFFSET      0            /* X 方向偏移：CASET */
#define LCD_LINE_OFFSET     24           /* Y 方向偏移：RASET */

/* RGB565 颜色 */
#define LCD_BLACK           0x0000
#define LCD_WHITE           0xFFFF
#define LCD_RED             0xF800
#define LCD_GREEN           0x07E0
#define LCD_BLUE            0x001F
#define LCD_YELLOW          0xFFE0
#define LCD_CYAN            0x7FFF
#define LCD_MAGENTA         0xF81F
#define LCD_GRAY            0x8410
#define LCD_DARKGRAY        0x4208
#define LCD_ORANGE          0xFD20
#define LCD_NAVY            0x0010
#define LCD_DARKGREEN       0x03E0

/* ------------------------------------------------------------------
 * API
 * ------------------------------------------------------------------ */

/* 初始化面板（复位 + 初始化序列 + 默认旋转） */
void ST7735S_Init(void);

/* 设置旋转方向，同时更新逻辑宽高与面板偏移
 *   rotation: 0/1/2/3 = 竖屏 80x160 / 横屏 160x80 / 竖屏 180° / 横屏 180° */
void ST7735S_SetRotation(uint8_t rotation);

/* 当前逻辑宽/高（受 rotation 影响） */
uint16_t ST7735S_Width(void);
uint16_t ST7735S_Height(void);

/* 把 8/16 位 RGB 合成 RGB565 */
uint16_t ST7735S_Rgb565(uint8_t r, uint8_t g, uint8_t b);

/* 清屏 / 填充矩形 */
void ST7735S_Fill(uint16_t color);
void ST7735S_FillRect(uint16_t x, uint16_t y, uint16_t w, uint16_t h, uint16_t color);

/* 画线、画框 */
void ST7735S_DrawHLine(uint16_t x, uint16_t y, uint16_t w, uint16_t color);
void ST7735S_DrawVLine(uint16_t x, uint16_t y, uint16_t h, uint16_t color);
void ST7735S_DrawFrame(uint16_t x, uint16_t y, uint16_t w, uint16_t h, uint16_t color);

/* 画 1bpp 位图，bit7 为最左侧像素；scale 为整数放大倍数 */
void ST7735S_DrawMonoBitmap(uint16_t x, uint16_t y, uint16_t w, uint16_t h,
                           const uint8_t *bmp, uint16_t fg, uint16_t bg, uint8_t scale);

/* 字符 / 字符串（使用内置 8x16 ASCII 字库） */
void ST7735S_DrawChar(uint16_t x, uint16_t y, char c, uint16_t fg, uint16_t bg, uint8_t scale);
void ST7735S_DrawString(uint16_t x, uint16_t y, const char *str, uint16_t fg, uint16_t bg, uint8_t scale);

#endif /* __ST7735S_H */
