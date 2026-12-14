/********************************** (C) COPYRIGHT *******************************
 * File Name          : wth20.c
 * Description        : WTH20 温湿度传感器驱动实现。
 *
 *  软件 I2C 时序，引脚由 pin_config.h 的 WTH20_SCL/SDA 宏配置。
 *  协议（AHT20 兼容）：
 *    设备地址 0x38（写 0x70 / 读 0x71）
 *    初始化：若状态字 bit3 为 0，发 0xBE 0x08 0x00 校准
 *    测量：  发 0xAC 0x33 0x00，等待 ~75ms，读 6 字节
 *    数据：  status, H[19:12], H[11:4], H[3:0]|T[19:16], T[15:8], T[7:0]
 *    换算：  H = raw / 2^20 * 100
 *            T = raw / 2^20 * 200 - 50
 *******************************************************************************/

#include "wth20.h"
#include "pin_config.h"
#include "CH59x_common.h"
#include "CH59x_gpio.h"

/* ------------------------------------------------------------------
 * 软件 I2C 引脚操作宏（根据 pin_config.h 自动选择 GPIOA/GPIOB）
 * ------------------------------------------------------------------ */
#if (WTH20_SCL_PORT == GPIOA)
  #define SCL_Set()       GPIOA_SetBits(WTH20_SCL_PIN)
  #define SCL_Clr()       GPIOA_ResetBits(WTH20_SCL_PIN)
  #define SCL_ModeOut()   GPIOA_ModeCfg(WTH20_SCL_PIN, GPIO_ModeOut_PP_5mA)
#elif (WTH20_SCL_PORT == GPIOB)
  #define SCL_Set()       GPIOB_SetBits(WTH20_SCL_PIN)
  #define SCL_Clr()       GPIOB_ResetBits(WTH20_SCL_PIN)
  #define SCL_ModeOut()   GPIOB_ModeCfg(WTH20_SCL_PIN, GPIO_ModeOut_PP_5mA)
#else
  #error "WTH20_SCL_PORT must be GPIOA or GPIOB"
#endif

#if (WTH20_SDA_PORT == GPIOA)
  #define SDA_Set()       GPIOA_SetBits(WTH20_SDA_PIN)
  #define SDA_Clr()       GPIOA_ResetBits(WTH20_SDA_PIN)
  #define SDA_ModeOut()   GPIOA_ModeCfg(WTH20_SDA_PIN, GPIO_ModeOut_PP_5mA)
  #define SDA_ModeIn()    GPIOA_ModeCfg(WTH20_SDA_PIN, GPIO_ModeIN_PU)
  #define SDA_Read()      (GPIOA_ReadPortPin(WTH20_SDA_PIN) ? 1 : 0)
#elif (WTH20_SDA_PORT == GPIOB)
  #define SDA_Set()       GPIOB_SetBits(WTH20_SDA_PIN)
  #define SDA_Clr()       GPIOB_ResetBits(WTH20_SDA_PIN)
  #define SDA_ModeOut()   GPIOB_ModeCfg(WTH20_SDA_PIN, GPIO_ModeOut_PP_5mA)
  #define SDA_ModeIn()    GPIOB_ModeCfg(WTH20_SDA_PIN, GPIO_ModeIN_PU)
  #define SDA_Read()      (GPIOB_ReadPortPin(WTH20_SDA_PIN) ? 1 : 0)
#else
  #error "WTH20_SDA_PORT must be GPIOA or GPIOB"
#endif

/* I2C 设备地址 */
#define WTH20_ADDR_W     0x70    /* 0x38 << 1 | 0 */
#define WTH20_ADDR_R     0x71    /* 0x38 << 1 | 1 */

/* I2C 半周期延时（决定时钟频率，约 100kHz） */
#define I2C_DELAY()      DelayUs(5)

/* ------------------------------------------------------------------
 * 软件 I2C 底层时序
 * ------------------------------------------------------------------ */
static void i2c_start(void)
{
    SDA_Set();
    SCL_Set();
    I2C_DELAY();
    SDA_Clr();          /* SCL 高时 SDA 下降沿 = START */
    I2C_DELAY();
    SCL_Clr();
}

/* 发出软件 I2C STOP 条件（WHT20 的 SCL/SDA 总线）：SCL 高时拉高 SDA 形成上升沿回到空闲态。
 * 与 i2c_start 成对，收发结束必须调用；与 SC7A26 的 SCL3/SDA3 是两条独立总线，宏不可混用。 */
static void i2c_stop(void)
{
    SDA_Clr();
    SCL_Set();
    I2C_DELAY();
    SDA_Set();          /* SCL 高时 SDA 上升沿 = STOP */
    I2C_DELAY();
}

/* 写一个字节，返回 ACK 状态（0=收到 ACK，1=NACK） */
static uint8_t i2c_write_byte(uint8_t dat)
{
    uint8_t i;

    for(i = 0; i < 8; i++)
    {
        if(dat & 0x80) SDA_Set();
        else           SDA_Clr();
        dat <<= 1;
        I2C_DELAY();
        SCL_Set();
        I2C_DELAY();
        SCL_Clr();
    }

    /* 第 9 个时钟读 ACK */
    SDA_ModeIn();
    I2C_DELAY();
    SCL_Set();
    I2C_DELAY();
    i = SDA_Read();     /* 0 = ACK */
    SCL_Clr();
    SDA_ModeOut();
    return i;
}

/* 读一个字节，ack=1 时回 ACK 继续读，ack=0 时回 NACK 结束 */
static uint8_t i2c_read_byte(uint8_t ack)
{
    uint8_t i, dat = 0;

    SDA_ModeIn();
    for(i = 0; i < 8; i++)
    {
        dat <<= 1;
        SCL_Set();
        I2C_DELAY();
        if(SDA_Read()) dat |= 0x01;
        SCL_Clr();
        I2C_DELAY();
    }

    /* 主机回 ACK / NACK */
    SDA_ModeOut();
    if(ack) SDA_Clr();
    else    SDA_Set();
    I2C_DELAY();
    SCL_Set();
    I2C_DELAY();
    SCL_Clr();
    SDA_Set();          /* 释放 SDA */
    return dat;
}

/* ------------------------------------------------------------------
 * WTH20 寄存器操作
 * ------------------------------------------------------------------ */

/* 发送命令（地址字 + 若干参数字节） */
static uint8_t wth20_send_cmd(const uint8_t *cmd, uint8_t len)
{
    uint8_t i;

    i2c_start();
    if(i2c_write_byte(WTH20_ADDR_W) != 0) { i2c_stop(); return 1; }
    for(i = 0; i < len; i++)
    {
        if(i2c_write_byte(cmd[i]) != 0) { i2c_stop(); return 1; }
    }
    i2c_stop();
    return 0;
}

/* 读取 N 个字节到 buf */
static uint8_t wth20_read_bytes(uint8_t *buf, uint8_t len)
{
    uint8_t i;

    i2c_start();
    if(i2c_write_byte(WTH20_ADDR_R) != 0) { i2c_stop(); return 1; }
    for(i = 0; i < len; i++)
    {
        buf[i] = i2c_read_byte((i < (len - 1)) ? 1 : 0);
    }
    i2c_stop();
    return 0;
}

/* 读状态字 */
static uint8_t wth20_read_status(uint8_t *status)
{
    uint8_t b;
    i2c_start();
    if(i2c_write_byte(WTH20_ADDR_R) != 0) { i2c_stop(); return 1; }
    b = i2c_read_byte(0);
    i2c_stop();
    *status = b;
    return 0;
}

/* ------------------------------------------------------------------
 * 初始化
 * ------------------------------------------------------------------ */
uint8_t wth20_init(void)
{
    uint8_t status;
    uint8_t cmd[3];

    /* 配置引脚：SCL 推挽输出，SDA 推挽输出（开始时拉高） */
    SCL_ModeOut();
    SDA_ModeOut();
    SCL_Set();
    SDA_Set();

    DelayMs(100);          /* 上电等待 */

    /* 读状态，检查校准使能位 bit3 */
    if(wth20_read_status(&status) != 0) return 1;

    if((status & 0x08) == 0)
    {
        /* 未校准，发送校准命令 0xBE 0x08 0x00 */
        cmd[0] = 0xBE;
        cmd[1] = 0x08;
        cmd[2] = 0x00;
        if(wth20_send_cmd(cmd, 3) != 0) return 2;
        DelayMs(10);
    }

    return 0;
}

/* ------------------------------------------------------------------
 * 读取温湿度
 * ------------------------------------------------------------------ */

/* 触发一次测量（只发命令，不等待完成，非阻塞）。
 * 典型测量耗时 ~80ms，调用方稍后用 wth20_fetch() 取结果。 */
uint8_t wth20_trigger(void)
{
    uint8_t cmd[3];

    cmd[0] = 0xAC;
    cmd[1] = 0x33;
    cmd[2] = 0x00;
    return wth20_send_cmd(cmd, 3);
}

/* 读取测量结果（配合 wth20_trigger 使用，非阻塞快速返回）。
 * 传感器仍在测量时返回 2，调用方可稍后重试。 */
uint8_t wth20_fetch(float *temp, float *humi)
{
    uint8_t buf[6];
    uint8_t status;
    uint32_t h_raw, t_raw;

    if(wth20_read_status(&status) != 0) return 1;
    if(status & 0x80) return 2;                    /* Busy，尚未测完 */

    if(wth20_read_bytes(buf, 6) != 0) return 4;

    /* 解析：
     *   buf[0]          = status
     *   buf[1]          = H[19:12]
     *   buf[2]          = H[11:4]
     *   buf[3] 高4位     = H[3:0]
     *   buf[3] 低4位     = T[19:16]
     *   buf[4]          = T[15:8]
     *   buf[5]          = T[7:0]
     */
    h_raw = ((uint32_t)buf[1] << 12) | ((uint32_t)buf[2] << 4) | ((uint32_t)buf[3] >> 4);
    t_raw = (((uint32_t)buf[3] & 0x0F) << 16) | ((uint32_t)buf[4] << 8) | (uint32_t)buf[5];

    if(humi) *humi = (float)h_raw * 100.0f / 1048576.0f;          /* / 2^20 * 100 */
    if(temp) *temp = (float)t_raw * 200.0f / 1048576.0f - 50.0f;  /* / 2^20 * 200 - 50 */

    return 0;
}

/* 触发测量并阻塞等待结果（trigger + 轮询 + fetch 的便捷组合） */
uint8_t wth20_read(float *temp, float *humi)
{
    uint8_t status;
    uint16_t retry;

    if(wth20_trigger() != 0) return 1;

    /* 等待测量完成：状态字 bit7(Busy) 清零，最多等 100ms */
    retry = 100;
    do
    {
        DelayMs(1);
        if(wth20_read_status(&status) != 0) return 2;
        if(--retry == 0) return 3;
    } while(status & 0x80);

    return wth20_fetch(temp, humi);
}
