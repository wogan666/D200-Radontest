/********************************** (C) COPYRIGHT *******************************
 * File Name          : st7735s.c
 * Description        : ST7735S SPI panel driver (no framebuffer, windowed writes).
 *
 *  【SPI 配置要点】
 *   必须使用三线制主机输出：SPI0_MasterDefInit()（MOSI_OE | SCK_OE），
 *   数据从 PA14(MOSI) 输出。切勿用 SPI_2WIRE_MasterOutputInit()——该函数只置
 *   RB_SPI_MISO_OE，双线主模式下数据实际从 PA15(MISO) 输出，而本板 PA15 是 DC 脚，
 *   会导致 SDA(PA14) 永远没有数据、屏一条命令都收不到。
 *
 *  【复位】
 *   LCD RES 接 MCU 的 PA9（见 pin_config.h 的 PIN_LCD_RST / PIN_LCD_RST_PORT）。
 *   驱动先做硬件复位（低 20ms → 高，等 120ms），再补一条 SWRESET(0x01) 双保险。
 *   若 RST 脚没驱动起来，屏会一直停在复位态，现象就是全黑、不响应任何命令。
 *******************************************************************************/

#include "st7735s.h"
#include "CH59x_gpio.h"
#include "CH59x_spi.h"
#include "font8x16.h"

/* ------------------------------------------------------------------
 * ST7735S 命令
 * ------------------------------------------------------------------ */
#define ST7735S_NOP          0x00
#define ST7735S_SWRESET      0x01
#define ST7735S_SLPIN        0x10
#define ST7735S_SLPOUT       0x11
#define ST7735S_NORON        0x13
#define ST7735S_INVOFF       0x20
#define ST7735S_INVON        0x21
#define ST7735S_DISPON       0x29
#define ST7735S_CASET        0x2A
#define ST7735S_RASET        0x2B
#define ST7735S_RAMWR        0x2C
#define ST7735S_MADCTL       0x36
#define ST7735S_COLMOD       0x3A
#define ST7735S_FRMCTR1      0xB1
#define ST7735S_FRMCTR2      0xB2
#define ST7735S_FRMCTR3      0xB3
#define ST7735S_INVCTR       0xB4
#define ST7735S_PWCTR1       0xC0
#define ST7735S_PWCTR2       0xC1
#define ST7735S_PWCTR3       0xC2
#define ST7735S_PWCTR4       0xC3
#define ST7735S_PWCTR5       0xC4
#define ST7735S_VMCTR1       0xC5
#define ST7735S_GMCTRP1      0xE0
#define ST7735S_GMCTRN1      0xE1

/* ------------------------------------------------------------------
 * 旋转表：MADCTL / 逻辑宽 / 逻辑高 / 列偏移 / 行偏移
 *   0 竖屏 80x160   1 横屏 160x80   2 竖屏 180°   3 横屏 180°（默认，厂商 USE_HORIZONTAL=3）
 *   颜色位保持 BGR(0x08)，与厂商例程一致
 * ------------------------------------------------------------------ */
typedef struct
{
    uint8_t  madctl;
    uint16_t width;
    uint16_t height;
    uint16_t col_off;
    uint16_t row_off;
} lcd_rot_t;

static const lcd_rot_t s_rot[4] = {
    {0x08, 80,  160, 24, 0 },   /* 0: 竖屏 */
    {0x68, 160, 80,  0,  24},   /* 1: 横屏 */
    {0xC8, 80,  160, 24, 0 },   /* 2: 竖屏 180° */
    {0xA8, 160, 80,  0,  24}    /* 3: 横屏 180°（默认） */
};

/* ------------------------------------------------------------------
 * 分块推送缓冲
 *   DMA 一次搬 128 像素（256 字节）。CH59x 的 SPI0 DMA 要求源地址
 *   字节对齐，这里显式按 4 字节对齐，避免非对齐访问降速甚至出错。
 *   s_fill_chunk 只给纯色填充用，颜色不变时不重填，省掉每次的 256 次写。
 * ------------------------------------------------------------------ */
#define LCD_CHUNK_PIXELS    128
#define LCD_CHUNK_BYTES     (LCD_CHUNK_PIXELS * 2)
#define LCD_DMA_MIN_BYTES   32      /* 小于这个长度不值得启动 DMA */

/* CH592 的 SRAM 范围（26KB）。SPI0 的 DMA 只能从 SRAM 取数，
 * 若把 Flash 里的 const 数组（如初始化用的 gamma 表）交给 DMA，
 * 发出去的是野数据。所以走 DMA 前必须确认真的是 RAM 地址。 */
#define LCD_RAM_BASE        0x20000000u
#define LCD_RAM_SIZE        0x00006800u

static uint8_t  s_chunk[LCD_CHUNK_BYTES]      __attribute__((aligned(4)));
static uint8_t  s_fill_chunk[LCD_CHUNK_BYTES] __attribute__((aligned(4)));
static uint16_t s_fill_color = 0;
static uint8_t  s_fill_valid = 0;

static uint16_t s_width   = LCD_PANEL_WIDTH;
static uint16_t s_height  = LCD_PANEL_HEIGHT;
static uint16_t s_col_off = LCD_COL_OFFSET;
static uint16_t s_row_off = LCD_LINE_OFFSET;

/* ------------------------------------------------------------------
 * 底层 SPI / 控制线
 *   CS / DC 在 PA 口；RST 若配置则在 PB 口
 * ------------------------------------------------------------------ */
/* 等 FIFO 与移位寄存器都空。DMA 结束后最后 1~2 个字节可能还在移位，
 * 直接拉高 CS 会把最后一个字节截断，所以关 CS 前统一等一次。
 * guard 保证即使异常也不会死循环。 */
static inline void lcd_spi_wait(void)
{
    uint16_t guard = 4000;
    while(!(R8_SPI0_INT_FLAG & RB_SPI_FREE) && --guard)
    {
    }
}

static inline void lcd_cs_low(void)  { GPIOA_ResetBits(LCD_CS_PIN); }
static inline void lcd_cs_high(void) { lcd_spi_wait(); GPIOA_SetBits(LCD_CS_PIN); }
static inline void lcd_dc_cmd(void)  { GPIOA_ResetBits(LCD_DC_PIN); }
static inline void lcd_dc_data(void) { GPIOA_SetBits(LCD_DC_PIN); }

#if (LCD_RST_PIN)
  #if (LCD_RST_PORT == GPIOA)
    static inline void lcd_rst_low(void)   { GPIOA_ResetBits(LCD_RST_PIN); }
    static inline void lcd_rst_high(void)  { GPIOA_SetBits(LCD_RST_PIN); }
    static inline void lcd_rst_out_pp(void) { GPIOA_ModeCfg(LCD_RST_PIN, GPIO_ModeOut_PP_5mA); }
  #elif (LCD_RST_PORT == GPIOB)
    static inline void lcd_rst_low(void)   { GPIOB_ResetBits(LCD_RST_PIN); }
    static inline void lcd_rst_high(void)  { GPIOB_SetBits(LCD_RST_PIN); }
    static inline void lcd_rst_out_pp(void) { GPIOB_ModeCfg(LCD_RST_PIN, GPIO_ModeOut_PP_5mA); }
  #else
    #error "LCD_RST_PORT must be GPIOA or GPIOB"
  #endif
#endif

/* SPI0 的 DMA 发送。
 * 不用库里的 SPI0_MasterDMATrans()，原因有两点：
 *   1) 它用 R16_ 视图写 DMA 地址，只写低 16 位，高半字保留复位值，
 *      能不能指到 0x2000_xxxx 全看运气；这里用 R32_ 视图写完整地址。
 *   2) R16_SPI0_TOTAL_CNT 只有低 12 位有效（最大 4095），这里显式限幅。 */
static void lcd_dma_send(const uint8_t *buf, uint16_t len)
{
    if(len > 4095) len = 4095;

    R8_SPI0_CTRL_MOD &= ~RB_SPI_FIFO_DIR;
    R32_SPI0_DMA_BEG = (uint32_t)buf;
    R32_SPI0_DMA_END = (uint32_t)(buf + len);
    R16_SPI0_TOTAL_CNT = len;
    R8_SPI0_INT_FLAG = RB_SPI_IF_CNT_END | RB_SPI_IF_DMA_END;
    R8_SPI0_CTRL_CFG |= RB_SPI_DMA_ENABLE;
    while(!(R8_SPI0_INT_FLAG & RB_SPI_IF_CNT_END))
    {
    }
    R8_SPI0_CTRL_CFG &= ~RB_SPI_DMA_ENABLE;
}

/* 连续发送，CS 由调用者保持低电平（一个完整事务只翻转一次 CS）。
 * 长包走 DMA：CPU 只负责启动，搬运由 SPI0 的 DMA 引擎完成，
 * 相比逐字节 SPI0_MasterSendByte（每字节都要等一次 FIFO FREE）快一个量级。
 * 短包（命令、CASET/RASET 的 4 字节参数、gamma 表）走原路径。 */
static void lcd_send(const uint8_t *buf, uint16_t len)
{
    uint16_t i;
    uint32_t addr = (uint32_t)buf;

    /* 只有「够长 + 确实落在 SRAM 里」才走 DMA */
    if(len >= LCD_DMA_MIN_BYTES &&
       addr >= LCD_RAM_BASE && (addr + len) <= (LCD_RAM_BASE + LCD_RAM_SIZE))
    {
        lcd_dma_send(buf, len);
    }
    else
    {
        for(i = 0; i < len; i++)
        {
            SPI0_MasterSendByte(buf[i]);
        }
    }
}

/* 命令 + 参数作为一个完整事务：CS 低 → 命令 → 参数 → CS 高 */
static void lcd_cmd_data(const uint8_t cmd, const uint8_t *buf, uint16_t len)
{
    lcd_cs_low();
    lcd_dc_cmd();
    SPI0_MasterSendByte(cmd);
    if(len && buf)
    {
        lcd_dc_data();
        lcd_send(buf, len);
    }
    lcd_cs_high();
}

/* 发送「1 字节命令 + 1 字节参数」：走 lcd_cmd_data 的单个 CS 事务
 * （DC 低发命令、DC 高发参数，结束时统一拉高 CS）。 */
static void lcd_cmd_u8(const uint8_t cmd, const uint8_t d)
{
    lcd_cmd_data(cmd, &d, 1);
}

/* ------------------------------------------------------------------
 * 开窗 + RAMWR：CS 拉低后保持，随后直接推像素，调用者最后关 CS
 * ------------------------------------------------------------------ */
static void lcd_window_begin(uint16_t x, uint16_t y, uint16_t w, uint16_t h)
{
    uint8_t  buf[4];
    uint16_t col0 = (uint16_t)(x + s_col_off);
    uint16_t col1 = (uint16_t)(col0 + w - 1);
    uint16_t row0 = (uint16_t)(y + s_row_off);
    uint16_t row1 = (uint16_t)(row0 + h - 1);

    lcd_cs_low();

    lcd_dc_cmd();
    SPI0_MasterSendByte(ST7735S_CASET);
    buf[0] = (uint8_t)(col0 >> 8);
    buf[1] = (uint8_t)(col0 & 0xFF);
    buf[2] = (uint8_t)(col1 >> 8);
    buf[3] = (uint8_t)(col1 & 0xFF);
    lcd_dc_data();
    lcd_send(buf, 4);

    lcd_dc_cmd();
    SPI0_MasterSendByte(ST7735S_RASET);
    buf[0] = (uint8_t)(row0 >> 8);
    buf[1] = (uint8_t)(row0 & 0xFF);
    buf[2] = (uint8_t)(row1 >> 8);
    buf[3] = (uint8_t)(row1 & 0xFF);
    lcd_dc_data();
    lcd_send(buf, 4);

    lcd_dc_cmd();
    SPI0_MasterSendByte(ST7735S_RAMWR);
    lcd_dc_data();          /* 之后所有字节都是像素数据，直到 lcd_cs_high() */
}

/* ------------------------------------------------------------------
 * 初始化
 * ------------------------------------------------------------------ */
static void lcd_gpio_init(void)
{
    /* CS / DC 先给高电平，再配成推挽输出 */
    GPIOA_SetBits(LCD_CS_PIN | LCD_DC_PIN);
    /* SCK / MOSI 用 20mA 档：15MHz 下的上升沿比 5mA 陡得多，
     * 边沿变缓会让屏在采样点读到错值（表现为偶发花屏、颜色错乱）。 */
    GPIOA_ModeCfg(LCD_SPI_SCK_PIN | LCD_SPI_MOSI_PIN, GPIO_ModeOut_PP_20mA);
    GPIOA_ModeCfg(LCD_CS_PIN | LCD_DC_PIN, GPIO_ModeOut_PP_5mA);

#if (LCD_RST_PIN)
    /* 先把输出锁存器置 0 再切成推挽输出，避免切换瞬间出现复位毛刺；
     * 真正的复位脉冲由 lcd_panel_init() 产生。 */
    lcd_rst_low();
    lcd_rst_out_pp();
#endif

#if (LCD_BLK_PIN)
  #if (LCD_BLK_PORT == GPIOA)
    GPIOA_SetBits(LCD_BLK_PIN);              /* 先置高锁存，再切成输出，避免闪一下 */
    GPIOA_ModeCfg(LCD_BLK_PIN, GPIO_ModeOut_PP_5mA);
  #elif (LCD_BLK_PORT == GPIOB)
    GPIOB_SetBits(LCD_BLK_PIN);
    GPIOB_ModeCfg(LCD_BLK_PIN, GPIO_ModeOut_PP_5mA);
  #endif
#endif

    /* 三线制主机输出：数据从 MOSI(PA14) 出，PA15 留给 DC 做普通 GPIO */
    SPI0_MasterDefInit();                    /* MOSI_OE | SCK_OE，自动清 IF_BYTE_END */
    SPI0_DataMode(Mode0_HighBitINFront);     /* CPOL=0, CPHA=0, MSB first */
    SPI0_CLKCfg(LCD_SPI_CLOCK_DIV);          /* 见 st7735s.h：默认 15MHz */
}

/* ST7735S 上电初始化：硬件复位(低 20ms→高、等 120ms) + SWRESET 双保险，
 * 再依次发 SLPOUT/INVOFF、帧率/电源/VCOM/伽马参数，最后 COLMOD=0x05(16bit RGB565)、DISPON；
 * 各段 120ms 延时为退出睡眠/复位释放后的规格等待，不可省。 */
static void lcd_panel_init(void)
{
    /* ---- 硬件复位：RES = PA5，低有效 ---- */
#if (LCD_RST_PIN)
    lcd_rst_high();
    DelayMs(5);
    lcd_rst_low();                           /* 拉低产生复位脉冲 */
    DelayMs(20);                             /* ST7735S 要求 >10us，给足 20ms */
    lcd_rst_high();
    DelayMs(120);                            /* 复位释放后必须等 120ms 才能发命令 */
#endif

    /* ---- 软复位：双保险，即使 RES 没接也能同步到已知状态 ---- */
    lcd_cmd_data(ST7735S_SWRESET, 0, 0);
    DelayMs(120);

    lcd_cmd_data(ST7735S_SLPOUT, 0, 0);      /* 退出睡眠 */
    DelayMs(120);

    lcd_cmd_data(ST7735S_INVOFF, 0, 0);      /* 关闭反显 */

    /* ---- 帧率控制 ---- */
    {
        const uint8_t d1[3] = {0x05, 0x3A, 0x3A};
        const uint8_t d3[6] = {0x05, 0x3A, 0x3A, 0x05, 0x3A, 0x3A};

        lcd_cmd_data(ST7735S_FRMCTR1, d1, 3);
        lcd_cmd_data(ST7735S_FRMCTR2, d1, 3);
        lcd_cmd_data(ST7735S_FRMCTR3, d3, 6);
    }
    lcd_cmd_u8(ST7735S_INVCTR, 0x03);        /* Dot inversion */

    /* ---- 电源控制 ---- */
    {
        const uint8_t p1[3] = {0x62, 0x02, 0x04};
        const uint8_t p3[2] = {0x0D, 0x00};
        const uint8_t p4[2] = {0x8D, 0x6A};
        const uint8_t p5[2] = {0x8D, 0xEE};

        lcd_cmd_data(ST7735S_PWCTR1, p1, 3);
        lcd_cmd_u8(ST7735S_PWCTR2, 0xC0);
        lcd_cmd_data(ST7735S_PWCTR3, p3, 2);
        lcd_cmd_data(ST7735S_PWCTR4, p4, 2);
        lcd_cmd_data(ST7735S_PWCTR5, p5, 2);
    }
    lcd_cmd_u8(ST7735S_VMCTR1, 0x0E);        /* VCOM */

    /* ---- 伽马校正 ---- */
    {
        const uint8_t gp[16] = {0x10, 0x0E, 0x02, 0x03, 0x0E, 0x07, 0x02, 0x07,
                                0x0A, 0x12, 0x27, 0x37, 0x00, 0x0D, 0x0E, 0x10};
        const uint8_t gn[16] = {0x10, 0x0E, 0x03, 0x03, 0x0F, 0x06, 0x02, 0x08,
                                0x0A, 0x13, 0x26, 0x36, 0x00, 0x0D, 0x0E, 0x10};

        lcd_cmd_data(ST7735S_GMCTRP1, gp, 16);
        lcd_cmd_data(ST7735S_GMCTRN1, gn, 16);
    }

    lcd_cmd_u8(ST7735S_COLMOD, 0x05);        /* 16bit/pixel RGB565 */
    lcd_cmd_data(ST7735S_DISPON, 0, 0);      /* 开显示 */
    DelayMs(20);
}

/* 初始化 LCD 驱动：配 GPIO/SPI0(三线制、15MHz、MSB 在前) → 发面板初始化序列 →
 * 套用 LCD_DEFAULT_ROTATION(默认 1 = 横屏 160x80，MADCTL=0x68)；仅上电调一次。 */
void ST7735S_Init(void)
{
    lcd_gpio_init();
    lcd_panel_init();
    ST7735S_SetRotation(LCD_DEFAULT_ROTATION);
}

/* 设置显示方向：rotation&3 查表发 MADCTL，并同步逻辑宽高与面板 RAM 偏移。
 * 0/2 = 竖屏 80x160(col_off=24,row_off=0)，1/3 = 横屏 160x80(col_off=0,row_off=24)；
 * 偏移随方向覆盖，之后所有开窗(CASET/RASET)坐标都基于 s_width/s_height/s_col_off/s_row_off。 */
void ST7735S_SetRotation(uint8_t rotation)
{
    const lcd_rot_t *r = &s_rot[rotation & 0x03];

    lcd_cmd_u8(ST7735S_MADCTL, r->madctl);

    s_width   = r->width;
    s_height  = r->height;
    s_col_off = r->col_off;
    s_row_off = r->row_off;
}

uint16_t ST7735S_Width(void)  { return s_width; }
uint16_t ST7735S_Height(void) { return s_height; }

/* 把 8 位 R/G/B 分量(各 0..255)合成 RGB565：R 取高 5 位、G 高 6 位、B 高 5 位，
 * 拼成 R[15:11]G[10:5]B[4:0]，低位直接截断（不四舍五入）。 */
uint16_t ST7735S_Rgb565(uint8_t r, uint8_t g, uint8_t b)
{
    return (uint16_t)(((uint16_t)(r & 0xF8) << 8) |
                      ((uint16_t)(g & 0xFC) << 3) |
                      ((uint16_t)b >> 3));
}

/* ------------------------------------------------------------------
 * 绘制
 * ------------------------------------------------------------------ */
void ST7735S_FillRect(uint16_t x, uint16_t y, uint16_t w, uint16_t h, uint16_t color)
{
    uint32_t total;
    uint16_t i, n;

    if(x >= s_width || y >= s_height) return;
    if((uint16_t)(x + w) > s_width)  w = (uint16_t)(s_width - x);
    if((uint16_t)(y + h) > s_height) h = (uint16_t)(s_height - y);
    if(!w || !h) return;

    /* 纯色块复用同一份缓存：颜色没变就不重填，
     * 清一行文字背景这类小矩形能省掉每次 128 次 16bit 写。 */
    if(!s_fill_valid || s_fill_color != color)
    {
        for(i = 0; i < LCD_CHUNK_PIXELS; i++)
        {
            s_fill_chunk[i * 2]     = (uint8_t)(color >> 8);
            s_fill_chunk[i * 2 + 1] = (uint8_t)(color & 0xFF);
        }
        s_fill_color = color;
        s_fill_valid = 1;
    }

    lcd_window_begin(x, y, w, h);

    total = (uint32_t)w * h;
    while(total)
    {
        n = (total > LCD_CHUNK_PIXELS) ? LCD_CHUNK_PIXELS : (uint16_t)total;
        lcd_send(s_fill_chunk, (uint16_t)(n * 2));
        total -= n;
    }

    lcd_cs_high();
}

/* 整屏填充为单一 RGB565 颜色：以当前逻辑宽高(受 rotation 影响)对 (0,0,s_width,s_height) 清屏。 */
void ST7735S_Fill(uint16_t color)
{
    ST7735S_FillRect(0, 0, s_width, s_height, color);
}

/* 画 1 像素高的水平线：等价 FillRect(x, y, w, 1, color)，w 为线长(像素)，color 为 RGB565。
 * 超出屏幕右/下边界的部分由 ST7735S_FillRect 自动裁剪。 */
void ST7735S_DrawHLine(uint16_t x, uint16_t y, uint16_t w, uint16_t color)
{
    ST7735S_FillRect(x, y, w, 1, color);
}

/* 画 1 像素宽的垂直线：等价 FillRect(x, y, 1, h, color)，h 为线长(像素)，color 为 RGB565。
 * 超出屏幕边界的部分由 ST7735S_FillRect 自动裁剪。 */
void ST7735S_DrawVLine(uint16_t x, uint16_t y, uint16_t h, uint16_t color)
{
    ST7735S_FillRect(x, y, 1, h, color);
}

/* 画空心矩形边框：上/下各一条水平线、左/右各一条垂直线(四角重叠)，内部不填充。
 * w、h 为含边框的外框宽高，右下边线落在 x+w-1 / y+h-1；w<2 或 h<2 直接返回。 */
void ST7735S_DrawFrame(uint16_t x, uint16_t y, uint16_t w, uint16_t h, uint16_t color)
{
    if(w < 2 || h < 2) return;
    ST7735S_DrawHLine(x, y, w, color);
    ST7735S_DrawHLine(x, (uint16_t)(y + h - 1), w, color);
    ST7735S_DrawVLine(x, y, h, color);
    ST7735S_DrawVLine((uint16_t)(x + w - 1), y, h, color);
}

void ST7735S_DrawMonoBitmap(uint16_t x, uint16_t y, uint16_t w, uint16_t h,
                           const uint8_t *bmp, uint16_t fg, uint16_t bg, uint8_t scale)
{
    const uint8_t *row_ptr;
    uint16_t col, sx, sy;
    uint16_t out_w, out_h;
    uint16_t stride;
    uint16_t n;
    uint8_t  sub;

    if(!scale) scale = 1;
    out_w = (uint16_t)(w * scale);
    out_h = (uint16_t)(h * scale);
    if(x >= s_width || y >= s_height) return;
    if((uint16_t)(x + out_w) > s_width)  out_w = (uint16_t)(s_width - x);
    if((uint16_t)(y + out_h) > s_height) out_h = (uint16_t)(s_height - y);
    if(!out_w || !out_h) return;

    stride = (uint16_t)((w + 7) >> 3);   /* 1bpp: 每行字节数，8像素宽=1字节 */

    lcd_window_begin(x, y, out_w, out_h);

    n = 0;
    for(sy = 0; sy < out_h; sy++)
    {
        /* 行指针只算一次，内层不再做 row*stride 乘法 */
        row_ptr = &bmp[(uint32_t)(sy / scale) * stride];
        col = 0;
        sub = 0;

        for(sx = 0; sx < out_w; sx++)
        {
            uint16_t color;

            /* 用累加器代替 sx/scale 与 col>>3 的除法：
             * scale 是运行时变量，编不成移位，每次除法要几十个周期。 */
            color = (row_ptr[col >> 3] & (0x80 >> (col & 7))) ? fg : bg;
            s_chunk[n * 2]     = (uint8_t)(color >> 8);
            s_chunk[n * 2 + 1] = (uint8_t)(color & 0xFF);
            n++;
            if(n == LCD_CHUNK_PIXELS)
            {
                lcd_send(s_chunk, LCD_CHUNK_BYTES);
                n = 0;
            }

            if(++sub == scale)
            {
                sub = 0;
                col++;
            }
        }
    }

    if(n) lcd_send(s_chunk, (uint16_t)(n * 2));
    lcd_cs_high();
}

/* 画单个 8x16 ASCII 字符：取 font8x16 字模走 ST7735S_DrawMonoBitmap，
 * 逐行式、每行 1 字节、bit7 为最左像素(MSB 在前)；fg/bg 为 RGB565 前/背景色(不透明)。
 * 仅支持 0x20..0x7E，越界字符一律替换为空格；scale 为整数放大倍数(0 按 1 处理)，越界自动裁剪。 */
void ST7735S_DrawChar(uint16_t x, uint16_t y, char c, uint16_t fg, uint16_t bg, uint8_t scale)
{
    uint8_t idx;

    if(c < FONT_FIRST_CHAR || c > FONT_LAST_CHAR)
    {
        c = ' ';
    }
    idx = (uint8_t)(c - FONT_FIRST_CHAR);
    ST7735S_DrawMonoBitmap(x, y, FONT_GLYPH_WIDTH, FONT_GLYPH_HEIGHT,
                          &font8x16[idx][0], fg, bg, scale);
}

/* 整串文字只开一次窗口。
 * 原实现每个字符都走一遍 CASET + RASET + RAMWR + CS 翻转（4 次命令 + 2 次 CS），
 * 20 个字符就是 80 条命令。现在整串一次开窗，中间只推像素，
 * 命令开销从 O(字符数) 降到 O(1)。 */
void ST7735S_DrawString(uint16_t x, uint16_t y, const char *str, uint16_t fg, uint16_t bg, uint8_t scale)
{
    const uint8_t *glyph;
    uint16_t len, i, w, h, row, drawn, n;
    uint16_t step;
    uint8_t  sub, mask;

    if(!str || !*str) return;
    if(!scale) scale = 1;

    len = 0;
    while(str[len]) len++;

    step = (uint16_t)(FONT_GLYPH_WIDTH * scale);
    w = (uint16_t)(len * step);
    h = (uint16_t)(FONT_GLYPH_HEIGHT * scale);

    if(x >= s_width || y >= s_height) return;
    if((uint16_t)(x + w) > s_width)  w = (uint16_t)(s_width - x);
    if((uint16_t)(y + h) > s_height) h = (uint16_t)(s_height - y);
    if(!w || !h) return;

    lcd_window_begin(x, y, w, h);

    n = 0;
    for(row = 0; row < h; row++)
    {
        uint16_t gy = (uint16_t)(row / scale);

        drawn = 0;
        for(i = 0; i < len && drawn < w; i++)
        {
            char c = str[i];
            uint16_t sx;

            if(c < FONT_FIRST_CHAR || c > FONT_LAST_CHAR) c = ' ';
            glyph = &font8x16[(uint8_t)(c - FONT_FIRST_CHAR)][0];

            mask = 0x80;
            sub  = 0;
            for(sx = 0; sx < step && drawn < w; sx++)
            {
                uint16_t color = (glyph[gy] & mask) ? fg : bg;

                s_chunk[n * 2]     = (uint8_t)(color >> 8);
                s_chunk[n * 2 + 1] = (uint8_t)(color & 0xFF);
                n++;
                drawn++;
                if(n == LCD_CHUNK_PIXELS)
                {
                    lcd_send(s_chunk, LCD_CHUNK_BYTES);
                    n = 0;
                }

                if(++sub == scale)
                {
                    sub = 0;
                    mask >>= 1;
                }
            }
        }
    }

    if(n) lcd_send(s_chunk, (uint16_t)(n * 2));
    lcd_cs_high();
}
