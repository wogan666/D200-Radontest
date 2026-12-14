/********************************** (C) COPYRIGHT *******************************
 * File Name          : sc7a26.c
 * Description        : SC7A26 三轴加速度传感器驱动实现。
 *
 *  软件 I2C 时序，引脚由 pin_config.h 的 SC7A26_SCL/SDA 宏配置
 *  （本板：SCL=PB15、SDA=PB14，与温湿度 WTH20 的 PB4/PB7 是两条独立总线）。
 *
 *  协议（依据《SC7A26 说明书》V1.2 —— 注意：寄存器映射与 LIS3DH 完全不同！）：
 *    设备地址 7 位 0x18（SDO=低）或 0x19（SDO=高），写=地址<<1，读=地址<<1|1
 *    WHO_AM_I  (0x01)          = 0x18（复位值）
 *    PWR_CTRL  (0x7D) = 0x04   ACC_EN=1（默认 0 加速度计禁止！须最先配置，等 10ms）
 *    ACC_CONF  (0x40) = 0xA8   LP=1 高性能模式，BWP=010(NORM_AVG4)，ODR=1000(100Hz)
 *                              （0xA8 恰为复位默认值，写一次确保状态）
 *    ACC_RANGE (0x41) = 0x00   FS=00 -> ±2g（默认 FS=10 即 ±8g）
 *    DATA_STAT (0x0B)          bit0 DRDY_ACC=1 表示三轴新数据全部就绪
 *    测量结果：OUT_X_H(0x0C) 起连续 6 字节，顺序 H,L,H,L,H,L（高位在前！）：
 *              X_H(0x0C) X_L(0x0D) Y_H(0x0E) Y_L(0x0F) Z_H(0x10) Z_L(0x11)
 *              I2C 子地址 bit7 无特殊含义（地址自增由 COM_CFG.Addr_Auto 控制，
 *              复位默认已开启），所以发寄存器地址时不要置 0x80。
 *    数据格式：16bit 拼接后算术右移 4 位取 12bit 有符号数（说明书 16.10~16.12 示例）。
 *              换算按规格书灵敏度表（16bits 输出）：±2g 档 So=0.061 mg/digit，
 *              即 1g = 16384 LSB(16bit) = 1024 LSB(12bit)，12bit 下 1 LSB = 0.976 mg
 *    读取时序：START -> SAD+W -> SUB -> 重复START -> SAD+R -> data... -> STOP
 *******************************************************************************/

#include "sc7a26.h"
#include "pin_config.h"
#include "CH59x_common.h"
#include "CH59x_gpio.h"

/* ------------------------------------------------------------------
 * 软件 I2C 引脚操作宏（根据 pin_config.h 自动选择 GPIOA/GPIOB）
 * ------------------------------------------------------------------ */
#if (SC7A26_SCL_PORT == GPIOA)
  #define SCL3_Set()      GPIOA_SetBits(SC7A26_SCL_PIN)
  #define SCL3_Clr()      GPIOA_ResetBits(SC7A26_SCL_PIN)
  #define SCL3_ModeOut()  GPIOA_ModeCfg(SC7A26_SCL_PIN, GPIO_ModeOut_PP_5mA)
#elif (SC7A26_SCL_PORT == GPIOB)
  #define SCL3_Set()      GPIOB_SetBits(SC7A26_SCL_PIN)
  #define SCL3_Clr()      GPIOB_ResetBits(SC7A26_SCL_PIN)
  #define SCL3_ModeOut()  GPIOB_ModeCfg(SC7A26_SCL_PIN, GPIO_ModeOut_PP_5mA)
#else
  #error "SC7A26_SCL_PORT must be GPIOA or GPIOB"
#endif

#if (SC7A26_SDA_PORT == GPIOA)
  #define SDA3_Set()      GPIOA_SetBits(SC7A26_SDA_PIN)
  #define SDA3_Clr()      GPIOA_ResetBits(SC7A26_SDA_PIN)
  #define SDA3_ModeOut()  GPIOA_ModeCfg(SC7A26_SDA_PIN, GPIO_ModeOut_PP_5mA)
  #define SDA3_ModeIn()   GPIOA_ModeCfg(SC7A26_SDA_PIN, GPIO_ModeIN_PU)
  #define SDA3_Read()     (GPIOA_ReadPortPin(SC7A26_SDA_PIN) ? 1 : 0)
#elif (SC7A26_SDA_PORT == GPIOB)
  #define SDA3_Set()      GPIOB_SetBits(SC7A26_SDA_PIN)
  #define SDA3_Clr()      GPIOB_ResetBits(SC7A26_SDA_PIN)
  #define SDA3_ModeOut()  GPIOB_ModeCfg(SC7A26_SDA_PIN, GPIO_ModeOut_PP_5mA)
  #define SDA3_ModeIn()   GPIOB_ModeCfg(SC7A26_SDA_PIN, GPIO_ModeIN_PU)
  #define SDA3_Read()     (GPIOB_ReadPortPin(SC7A26_SDA_PIN) ? 1 : 0)
#else
  #error "SC7A26_SDA_PORT must be GPIOA or GPIOB"
#endif

/* I2C 设备地址：7 位 0x18（SDO=低）或 0x19（SDO=高），
 * init 时自动探测（SC7A26 模块两种接法都有） */
#define SC7A26_ADDR_W     0x30    /* 0x18 << 1 | 0 */
#define SC7A26_ADDR_R     0x31    /* 0x18 << 1 | 1 */
#define SC7A26_ADDR_W_ALT 0x32    /* 0x19 << 1 | 0 */
#define SC7A26_ADDR_R_ALT 0x33    /* 0x19 << 1 | 1 */

static uint8_t s_addr_w = SC7A26_ADDR_W;   /* 实际使用的设备地址 */
static uint8_t s_addr_r = SC7A26_ADDR_R;

static uint8_t s_ready;                    /* init 成功后置 1 */

/* 校准偏移：修正公式 corrected = measured - offset。
 * 平放校准目标（显示口径）：X=0, Y=0, Z=+1000mg。
 * 注意 Z 目标在原始 LSB 口径是 1024（1g = 16384 LSB/16bit = 1024 LSB/12bit，
 * 规格书灵敏度 So=0.061 mg/digit）。 */
static int16_t s_offx, s_offy, s_offz;

/* I2C 半周期延时（约 100kHz；PB 口走线短，5us 足够稳妥） */
#define I2C3_DELAY()      DelayUs(5)

/* ------------------------------------------------------------------
 * SC7A26 寄存器地址（依据说明书 V1.2 第 15/16 章，与 LIS3DH 无关！）
 * ------------------------------------------------------------------ */
#define REG_WHO_AM_I      0x01    /* 复位值 0x18 */
#define REG_DATA_STAT     0x0B    /* bit0 DRDY_ACC：三轴新数据全部就绪 */
#define REG_OUT_X_H       0x0C    /* 0x0C..0x11：X_H X_L Y_H Y_L Z_H Z_L */
#define REG_ACC_CONF      0x40    /* LP|BWP[2:0]|ODR[3:0]，0xA8=高性能100Hz */
#define REG_ACC_RANGE     0x41    /* FS[1:0]：00=±2g 01=±4g 10=±8g 11=±16g */
#define REG_SOFT_RST      0x4A    /* 连写 2 次 0xA5 复位整个电路 */
#define REG_PWR_CTRL      0x7D    /* bit2 ACC_EN：默认 0 禁止！ */

#define WHO_AM_I_VAL      0x18

/* ------------------------------------------------------------------
 * 软件 I2C 底层时序
 * ------------------------------------------------------------------ */
static void i2c3_start(void)
{
    SDA3_Set();
    SCL3_Set();
    I2C3_DELAY();
    SDA3_Clr();          /* SCL 高时 SDA 下降沿 = START */
    I2C3_DELAY();
    SCL3_Clr();
}

/* 发出软件 I2C STOP 条件（SC7A26 的 SCL3/SDA3 总线）：SCL 高时拉高 SDA 形成上升沿回到空闲态。
 * 与 i2c3_start 成对；寄存器读写结束、i2c3_bus_recover() 收尾都要调用以释放总线。 */
static void i2c3_stop(void)
{
    SDA3_Clr();
    SCL3_Set();
    I2C3_DELAY();
    SDA3_Set();          /* SCL 高时 SDA 上升沿 = STOP */
    I2C3_DELAY();
}

/* 写一个字节，返回 ACK 状态（0=收到 ACK，1=NACK） */
static uint8_t i2c3_write_byte(uint8_t dat)
{
    uint8_t i;

    for(i = 0; i < 8; i++)
    {
        if(dat & 0x80) SDA3_Set();
        else           SDA3_Clr();
        dat <<= 1;
        I2C3_DELAY();
        SCL3_Set();
        I2C3_DELAY();
        SCL3_Clr();
    }

    /* 第 9 个时钟读 ACK */
    SDA3_ModeIn();
    I2C3_DELAY();
    SCL3_Set();
    I2C3_DELAY();
    i = SDA3_Read();     /* 0 = ACK */
    SCL3_Clr();
    SDA3_ModeOut();
    return i;
}

/* 读一个字节，ack=1 时回 ACK 继续读，ack=0 时回 NACK 结束 */
static uint8_t i2c3_read_byte(uint8_t ack)
{
    uint8_t i, dat = 0;

    SDA3_ModeIn();
    for(i = 0; i < 8; i++)
    {
        dat <<= 1;
        SCL3_Set();
        I2C3_DELAY();
        if(SDA3_Read()) dat |= 0x01;
        SCL3_Clr();
        I2C3_DELAY();
    }

    /* 主机回 ACK / NACK */
    SDA3_ModeOut();
    if(ack) SDA3_Clr();
    else    SDA3_Set();
    I2C3_DELAY();
    SCL3_Set();
    I2C3_DELAY();
    SCL3_Clr();
    SDA3_Set();          /* 释放 SDA */
    return dat;
}

/* ------------------------------------------------------------------
 * SC7A26 寄存器操作
 * ------------------------------------------------------------------ */

/* 写单个寄存器 */
static uint8_t sc7a26_write_reg(uint8_t reg, uint8_t val)
{
    i2c3_start();
    if(i2c3_write_byte(s_addr_w) != 0)      { i2c3_stop(); return 1; }
    if(i2c3_write_byte(reg) != 0)           { i2c3_stop(); return 1; }
    if(i2c3_write_byte(val) != 0)           { i2c3_stop(); return 1; }
    i2c3_stop();
    return 0;
}

/* 从 reg 起连续读 len 个字节（COM_CFG.Addr_Auto 复位默认=1，地址自动递增） */
static uint8_t sc7a26_read_regs(uint8_t reg, uint8_t *buf, uint8_t len)
{
    uint8_t i;

    i2c3_start();
    if(i2c3_write_byte(s_addr_w) != 0)      { i2c3_stop(); return 1; }
    if(i2c3_write_byte(reg) != 0)           { i2c3_stop(); return 1; }

    i2c3_start();                            /* repeated start */
    if(i2c3_write_byte(s_addr_r) != 0)      { i2c3_stop(); return 1; }
    for(i = 0; i < len; i++)
    {
        buf[i] = i2c3_read_byte((i < (len - 1)) ? 1 : 0);
    }
    i2c3_stop();
    return 0;
}

/* 总线卡死恢复：SDA 被从机钳低时，手动补 9 个 SCL 时钟 + STOP 释放总线 */
static void i2c3_bus_recover(void)
{
    uint8_t i;

    SDA3_ModeOut();
    SDA3_Set();                      /* 释放 SDA */
    for(i = 0; i < 9; i++)
    {
        SCL3_Set();
        I2C3_DELAY();
        SCL3_Clr();
        I2C3_DELAY();
    }
    i2c3_stop();
}

/* 读单个寄存器 */
static uint8_t sc7a26_read_reg(uint8_t reg, uint8_t *val)
{
    return sc7a26_read_regs(reg, val, 1);
}

/* 读 WHO_AM_I(0x01) 芯片 ID，正常应为 0x18。返回 0 成功、非 0 总线无应答；
 * 仅供上电校验/诊断：读回 0x00 多半是 SDA 被钳低造成的假 ACK，不是器件损坏。 */
uint8_t sc7a26_read_id(uint8_t *id)
{
    return sc7a26_read_reg(REG_WHO_AM_I, id);
}

/* 读 DATA_STAT(0x0B) 状态字，bit0 DRDY_ACC=1 表示三轴新数据已就绪。
 * 仅供诊断：ID 能读到而 DRDY 恒 0，通常是 PWR_CTRL 的 ACC_EN 未生效、芯片没在转换。 */
uint8_t sc7a26_read_status(uint8_t *st)
{
    return sc7a26_read_reg(REG_DATA_STAT, st);
}

static void calib_load(void);
static uint8_t sc7a26_read_raw(int16_t *x, int16_t *y, int16_t *z);

/* ------------------------------------------------------------------
 * 初始化（严格按说明书顺序）
 * ------------------------------------------------------------------ */
uint8_t sc7a26_init(void)
{
    uint8_t val;

    /* 配置引脚：SCL/SDA 推挽输出（开始时拉高，总线空闲态） */
    SCL3_ModeOut();
    SDA3_ModeOut();
    SCL3_Set();
    SDA3_Set();

    DelayMs(10);         /* 上电等待 */
    i2c3_bus_recover();  /* 防止烧录/复位期间总线被从机钳死 */

    /* 地址探测：先试 0x18（写 0x30），NACK 再试 0x19（写 0x32）。
     * 探测方式 = 往 PWR_CTRL 写 ACC_EN，能 ACK 就说明地址对。 */
    s_addr_w = SC7A26_ADDR_W;
    s_addr_r = SC7A26_ADDR_R;
    if(sc7a26_write_reg(REG_PWR_CTRL, 0x04) != 0)
    {
        s_addr_w = SC7A26_ADDR_W_ALT;
        s_addr_r = SC7A26_ADDR_R_ALT;
        if(sc7a26_write_reg(REG_PWR_CTRL, 0x04) != 0) return 1;
    }

    DelayMs(10);         /* 说明书：PWR_CTRL 配置后延时 10ms 再做其它配置 */

    /* ACC_CONF：0xA8 = LP=1 高性能 + BWP=010(NORM_AVG4) + ODR=1000(100Hz)
     * （也是复位默认值，写一次确保状态正确） */
    if(sc7a26_write_reg(REG_ACC_CONF, 0xA8) != 0) return 2;

    /* ACC_RANGE：FS=00 -> ±2g（默认 FS=10 是 ±8g） */
    if(sc7a26_write_reg(REG_ACC_RANGE, 0x00) != 0) return 3;

    DelayMs(2);          /* 说明书：配置完寄存器建议延时 1ms 再读 */

    /* 写入校验：回读关键寄存器，读不回来说明是假 ACK（总线钳低/器件不在） */
    if(sc7a26_read_id(&val) != 0 || val != WHO_AM_I_VAL) return 4;
    if(sc7a26_read_reg(REG_PWR_CTRL, &val) != 0 || val != 0x04) return 5;
    if(sc7a26_read_reg(REG_ACC_CONF, &val) != 0 || val != 0xA8) return 6;
    if(sc7a26_read_reg(REG_ACC_RANGE, &val) != 0 || val != 0x00) return 7;

    calib_load();        /* 从 DataFlash 恢复上次校准偏移（无有效记录则清零） */
    s_ready = 1;
    return 0;
}

/* ------------------------------------------------------------------
 * 读三轴数据
 * ------------------------------------------------------------------ */
/* 原始读取（不带校准偏移）。返回 0 成功，1=总线失败，2=全 0 假数据 */
static uint8_t sc7a26_read_raw(int16_t *x, int16_t *y, int16_t *z)
{
    uint8_t buf[6];

    /* 从 OUT_X_H(0x0C) 连读 6 字节，顺序 H,L,H,L,H,L（高位在前）。
     * 注意：I2C 子地址 bit7 无特殊含义，不要像 LIS3DH 那样 |0x80 */
    if(sc7a26_read_regs(REG_OUT_X_H, buf, 6) != 0) return 1;

    if(x) *x = (int16_t)(((uint16_t)buf[0] << 8) | buf[1]) >> 4;
    if(y) *y = (int16_t)(((uint16_t)buf[2] << 8) | buf[3]) >> 4;
    if(z) *z = (int16_t)(((uint16_t)buf[4] << 8) | buf[5]) >> 4;

    /* 全 0 数据判为无效：静止时也有 1g 重力（Z≈1024），三轴同时为 0
     * 只可能是总线假 ACK（SDA 钳低/器件不在）——不能当有效数据显示 */
    if((buf[0] | buf[1] | buf[2] | buf[3] | buf[4] | buf[5]) == 0) return 2;

    return 0;
}

/* 对外读取：原始值减去校准偏移。
 * 12bit 原始 ±2047，偏移绝对值 < 700，相减不会溢出 int16。 */
uint8_t sc7a26_read(int16_t *x, int16_t *y, int16_t *z)
{
    if(sc7a26_read_raw(x, y, z) != 0) return 1;

    if(x) *x = (int16_t)(*x - s_offx);
    if(y) *y = (int16_t)(*y - s_offy);
    if(z) *z = (int16_t)(*z - s_offz);
    return 0;
}

/* ------------------------------------------------------------------
 * 平放校准（非阻塞状态机；原上位机 0x91 命令已移除，底层代码保留备用）
 *
 * 目标：平放静止时显示 X=0, Y=0, Z=+1000mg。
 *   Z 的显示口径 = raw * 0.976 mg（规格书 So=0.061mg/digit@16bit），raw 目标 = 1024（1g）。
 * 过程：每 500ms（调用方节拍）采 2 个原始样本，共 16 个 ≈ 4 秒；
 *   静止检查（每轴 max-min <= 150 LSB）+ 平放检查（|mean_x|,|mean_y|<=400、
 *   mean_z 在 400~1600）；通过则 off = mean - (0,0,1024) 存入 DataFlash。
 *
 * DataFlash 0x76000 页（历史区让出的末页，见 history.h）记录 16 字节：
 *   magic "CAL1"(4B) + ox oy oz(LE int16) + chk(字节0..9累加和低16位) + pad(2B)
 * ------------------------------------------------------------------ */
#define CAL_FLASH_BASE    0x76000u          /* 绝对地址，仅作分区文档；
                                             EEPROM ROM 命令实际用区内偏移
                                             (0x76000-FLASH_ROM_MAX_SIZE=0x6000)，
                                             见 history.c 顶部地址换算说明 */
#define CAL_MAGIC         0x314C4143u       /* "CAL1" 小端 */
#define CAL_SAMPLES       16
#define CAL_STATIC_MAX    150               /* 静止判定：单轴 max-min（LSB） */
#define CAL_Z_TARGET      1024              /* 1g 对应的原始 LSB 数 */

typedef struct __attribute__((aligned(4)))
{
    uint32_t magic;
    int16_t  ox;
    int16_t  oy;
    int16_t  oz;
    uint16_t chk;
    uint16_t pad;
} cal_rec_t;

static cal_rec_t s_cal_rec;               /* 4 字节对齐缓冲（EEPROM_WRITE 要求） */

static uint8_t  s_cal_state;              /* 0=空闲 1=采集中 */
static uint8_t  s_cal_idx;                /* 已采样本数 */
static int32_t  s_cal_sx, s_cal_sy, s_cal_sz;
static int16_t  s_cal_minx, s_cal_maxx;
static int16_t  s_cal_miny, s_cal_maxy;
static int16_t  s_cal_minz, s_cal_maxz;

/* 算校准记录校验和：逐字节累加 cal_rec_t 前 10 字节（magic + ox/oy/oz），返回低 16 位和。
 * 供 0x76000 页写入前填 chk、上电 calib_load() 校验用；长度 10 与结构体布局绑定，勿随意改。 */
static uint16_t calib_chk(const cal_rec_t *r)
{
    const uint8_t *p = (const uint8_t *)r;
    uint16_t sum = 0;
    uint8_t  i;

    for(i = 0; i < 10; i++)
    {
        sum = (uint16_t)(sum + p[i]);
    }
    return sum;
}

/* 上电恢复偏移：magic/校验不对（未校准过或数据损坏）则偏移清零 */
static void calib_load(void)
{
    EEPROM_READ(CAL_FLASH_BASE - FLASH_ROM_MAX_SIZE, &s_cal_rec, sizeof(s_cal_rec));

    if(s_cal_rec.magic != CAL_MAGIC || s_cal_rec.chk != calib_chk(&s_cal_rec))
    {
        s_offx = 0;
        s_offy = 0;
        s_offz = 0;
        return;
    }

    s_offx = s_cal_rec.ox;
    s_offy = s_cal_rec.oy;
    s_offz = s_cal_rec.oz;
}

/* 启动三轴平放校准（非阻塞）：只复位采样计数/累加器并置采集中标志，
 * 真正采样由每 500ms 的 sc7a26_calib_poll() 驱动，约 4 秒后把偏移写入 0x76000 页。
 * 0=启动成功，1=已在校准中（不会重启），2=传感器未就绪。
 * 原由上位机 0x91 D0=0 触发，该命令已移除；函数保留供内部/后续使用。 */
uint8_t sc7a26_calib_start(void)
{
    if(s_cal_state != 0) return 1;      /* 正在校准中 */
    if(s_ready == 0)     return 2;      /* 传感器未初始化成功 */

    s_cal_state = 1;
    s_cal_idx   = 0;
    s_cal_sx = 0;
    s_cal_sy = 0;
    s_cal_sz = 0;
    s_cal_minx = s_cal_maxx = 0;
    s_cal_miny = s_cal_maxy = 0;
    s_cal_minz = s_cal_maxz = 0;
    return 0;
}

uint8_t sc7a26_calib_busy(void)      { return s_cal_state; }
uint8_t sc7a26_calib_progress(void)  { return s_cal_idx; }
uint8_t sc7a26_calibrated(void)      { return (s_offx | s_offy | s_offz) ? 1u : 0u; }

/* 每 500ms 调一次（ui_refresh 节拍）。返回 0=进行中/空闲 1=完成 2=失败 */
uint8_t sc7a26_calib_poll(void)
{
    int16_t rx, ry, rz;
    int32_t mx, my, mz;
    uint8_t n;

    if(s_cal_state == 0) return 0;

    /* 本拍采 2 个样本（间隔 30ms），16 个样本共约 4 秒 */
    for(n = 0; n < 2; n++)
    {
        if(sc7a26_read_raw(&rx, &ry, &rz) != 0)
        {
            s_cal_state = 0;            /* 总线故障/假数据，放弃本次校准 */
            return 2;
        }

        if(s_cal_idx == 0)
        {
            s_cal_minx = s_cal_maxx = rx;
            s_cal_miny = s_cal_maxy = ry;
            s_cal_minz = s_cal_maxz = rz;
        }
        else
        {
            if(rx < s_cal_minx) s_cal_minx = rx;
            if(rx > s_cal_maxx) s_cal_maxx = rx;
            if(ry < s_cal_miny) s_cal_miny = ry;
            if(ry > s_cal_maxy) s_cal_maxy = ry;
            if(rz < s_cal_minz) s_cal_minz = rz;
            if(rz > s_cal_maxz) s_cal_maxz = rz;
        }

        s_cal_sx += rx;
        s_cal_sy += ry;
        s_cal_sz += rz;
        s_cal_idx++;

        if(n == 0) DelayMs(30);         /* 两样本间隔 */
    }

    if(s_cal_idx < CAL_SAMPLES) return 0;

    /* 采满：均值与检查（单位 = 原始 LSB） */
    mx = s_cal_sx / CAL_SAMPLES;
    my = s_cal_sy / CAL_SAMPLES;
    mz = s_cal_sz / CAL_SAMPLES;

    if((s_cal_maxx - s_cal_minx) > CAL_STATIC_MAX ||
       (s_cal_maxy - s_cal_miny) > CAL_STATIC_MAX ||
       (s_cal_maxz - s_cal_minz) > CAL_STATIC_MAX)
    {
        s_cal_state = 0;                /* 静止检查不过：采样期间有晃动 */
        return 2;
    }

    if(mx > 400 || mx < -400 || my > 400 || my < -400 ||
       mz < 400 || mz > 1600)
    {
        s_cal_state = 0;                /* 平放姿态检查不过 */
        return 2;
    }

    s_offx = (int16_t)mx;
    s_offy = (int16_t)my;
    s_offz = (int16_t)(mz - CAL_Z_TARGET);

    /* 写 DataFlash（掉电保存），下次上电 init 自动恢复 */
    s_cal_rec.magic = CAL_MAGIC;
    s_cal_rec.ox    = s_offx;
    s_cal_rec.oy    = s_offy;
    s_cal_rec.oz    = s_offz;
    s_cal_rec.chk   = calib_chk(&s_cal_rec);
    s_cal_rec.pad   = 0xFFFF;
    (void)EEPROM_ERASE(CAL_FLASH_BASE - FLASH_ROM_MAX_SIZE, 4096);
    if(EEPROM_WRITE(CAL_FLASH_BASE - FLASH_ROM_MAX_SIZE, &s_cal_rec, sizeof(s_cal_rec)))
    {
        /* ROM 命令报失败：偏移只留在 RAM（本次上电仍有效），断电后丢失 */
        return 1;
    }

    s_cal_state = 0;
    return 1;
}
