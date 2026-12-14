/********************************** (C) COPYRIGHT *******************************
 * File Name          : ui.c
 * Description        : 氡气显示界面（ST7735S 160x80 横屏）——按设计稿实现。
 *
 *  版面（深灰底 0x2945，白字，160x80 横屏）：
 *
 *   ┌────────────────────────────────────────────┐ y=0
 *   │ RN   ᛒ   24H            Bq/m³ 或 PCi/L    │ 顶栏 22px：
 *   │  ↑    ↑    ↑                 ↑             │ RN 标 / 蓝牙 / 当前窗口 / 单位
 *   ├──────────────────────────────┬─────────────┤ y=22
 *   │                              │             │
 *   │        18989                 │  23℃       │ 温度（1 倍字号，与大数字垂直居中）
 *   │                              │  45%        │ 湿度
 *   │                              │             │
 *   └──────────────────────────────┴─────────────┘ y=79
 *      数值区 x0..127（5 字符 @3 倍字号）  右侧栏 x128..159
 *
 *  说明：
 *    - 主数值最多 5 个字符（3 倍字号 = 24px/字符，占 x8..127），不会压到
 *      右侧温湿度栏；超宽数值由下面的量程上限保证不会出现。
 *    - Bq/m³：整数、无小数位，量程 0..20000（超出按 20000 显示）。
 *    - pCi/L：Bq/m³ ÷ 37，保留 1 位小数，量程 0..540.5（对应 20000 Bq/m³），
 *      最长 "540.5" 正好 5 字符。
 *    - 数值颜色跟随浓度分级：正常白色、>=预警橙、>=报警红（阈值可由 0x89 下发）。
 *    - 温湿度显示在数值区右侧栏：温度在上（y32）、湿度在下（y50），
 *      与主数值垂直居中对齐，约 2s 更新；传感器未就绪时显示灰色 "--"。
 *    - 三轴后台照常 20Hz 采样（震动判定用），但不上屏，只经协议 0x92 提供。
 *      置 UI_SHOW_RADON=0 可切到三轴调试页（主数值区画三轴 + 温湿度）。
 *    - 字库为纯 ASCII：³、℃、蓝牙图标都是 1bpp/2bit 位图（本文件内定义）。
 *
 *  交互：
 *    单击 → 数据窗口 4H ↔ 24H
 *    双击 → 氡单位 Bq/m³ ↔ pCi/L
 *    长按 → 断开 BLE（在 peripheral_main.c 里注册，仍保留）
 *
 *  单位换算：1 pCi/L = 37 Bq/m³（1 Ci = 3.7e10 Bq，1 L = 1e-3 m³）
 *******************************************************************************/

#include "ui.h"
#include "gateway.h"
#include "peripheral.h"
#include "st7735s.h"
#include "font8x16.h"
#include "radon.h"
#include "proto.h"
#include "wth20.h"
#include "sc7a26.h"
#include <string.h>

/* 置 1 只画测试图案（红底 + "1234567890"），用于核对面板偏移和字符宽度；
 * 置 0 为正常界面。改这一行即可切换。 */
#define UI_TEST_PATTERN     0

/* 氡浓度主数值显示开关（1 = 产品正常形态；置 0 进入三轴调试页，
 * 主数值区让给三轴加速度显示，代码全部保留） */
#define UI_SHOW_RADON       1

/* 三轴 20Hz 十进制调试文本开关（主动推送模式）：读数后往 USB 虚拟串口推
 * "X -12 Y 34 Z 998\r\n"。默认 0 —— 改用协议命令 0x94 应答式获取（下发一条
 * 回一行文本，上位机定时发送 20Hz 轮询即可）；要恢复主动推送置 1。 */
#define UI_ACCEL_DBG_TXT    0

/* ------------------------------------------------------------------
 * 配色（按设计稿：深灰底、白字）
 * ------------------------------------------------------------------ */
#define UI_BG           0x2945      /* 深灰背景（约 #2B2B2B） */
#define UI_TEXT         0xFFFF      /* 白 */
#define UI_DIM          0x8C51      /* 灰（未连接 / 无数据，约 #888888） */
#define UI_BT_BLUE      0x3D5F      /* 蓝牙已连接（约 #3FA8FF） */
#define UI_WARN         0xFD20      /* 橙：浓度偏高 */
#define UI_ALARM        0xF800      /* 红：浓度超标 */

/* 氡浓度分级（单位 Bq/m3）。默认 150 / 400，可被上位机 0x89 命令修改，
 * 运行时从 proto 模块读取（参考：GB 50325 室内氡 ≤150 Bq/m3）。 */

/* ------------------------------------------------------------------
 * 版面常量
 * ------------------------------------------------------------------ */
#define UI_W            160
#define UI_HDR_H        22          /* 顶栏高度 */
#define UI_NUM_Y        22          /* 数值区顶部（到屏幕底 58px） */
#define UI_NUM_SCALE3_Y 26          /* 3 倍字号(高48)时的绘制 y */

/* 顶栏元素 x 坐标 */
#define UI_RN_X         1           /* RN 字母图标（22x22，无圆圈，占满顶栏高） */
#define UI_RN_Y         0
#define UI_BT_X         40          /* 蓝牙图标（16x20，2bit 抗锯齿位图） */
#define UI_BT_Y         1
#define UI_BT_W         16
#define UI_BT_H         20
#define UI_RANGE_X      80          /* "4H"/"24H" */
#define UI_RANGE_Y      3
#define UI_UNIT_X       118         /* "Bq/m"（4 字符）/"pCi/L"（5 字符），均右对齐到 158 */
#define UI_UNIT_Y       3
#define UI_SUP3_X       152         /* 上标 ³（6x10，右缘 x157 与 pCi/L 的 L 对齐） */
#define UI_SUP3_Y       3

/* 数值区右侧温湿度栏（x128..159，32px = 4 字符）。
 * 主数值 3 倍字号限 5 字符（x8..127），不会侵入本栏；
 * 两行整体与大数字（y26..73）近似垂直居中：
 * 温度在上（y32..47）、湿度在下（y50..65），互不重叠。 */
#define UI_TH_X         136         /* 参考值：3 字符（数字+单位）右对齐时的起点 */
#define UI_TH_T_Y       32
#define UI_TH_H_Y       50
#define UI_TH_CLEAR_W   32
#define UI_TH_CLEAR_H   48          /* 清屏高度：覆盖 y22..69 两行新位置 */

/* 显示量程与换算：Bq/m³ 整数 0..20000；pCi/L = Bq/m³ ÷ 37，1 位小数，
 * 上限 540.5（= 20000/37 截到 1 位），正好 5 字符。 */
#define UI_BQ_MAX           20000.0f
#define UI_PCI_MAX          540.5f
#define UI_BQ_PER_PCI       37.0f

/* ------------------------------------------------------------------
 * 自绘位图（1bpp，MSB 在前，与 ST7735S_DrawMonoBitmap 的解码一致）
 * ------------------------------------------------------------------ */

/* RN 图标 22x22，2bit 抗锯齿掩膜（4 级透明度：0/35%/65%/100%）。
 * 无圆圈，细长大写 RN 字母（字高 16px，1.5px 细笔画），严格落在图标
 * 第 3..18 行 —— 与顶栏 "4H"/"Bq/m³" 文字（8x16 字体 @ UI_RANGE_Y=3，
 * 字面 y3..18）同高同位，顶栏一行元素上下沿对齐。
 * 由 tools/gen_rn_icon.py 生成：8 倍超采样画真实几何（N 斜线/R 腿为真线段），
 * 8x8 面积平均降采样后量化（>=0.70 顶档），笔画主体实色、仅边缘灰阶过渡。
 * 每行 6 字节，MSB 在前，每字节 4 像素。与蓝牙图标同走 ui_draw_pic_aa。 */
static const uint8_t bmp_rn_logo[132] =
{
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x0F, 0xFF, 0xF0, 0xFC, 0x0F, 0x00,
    0x0F, 0xFF, 0xF0, 0xFC, 0x0F, 0x00, 0x0F, 0x00, 0xF0, 0xFF, 0x0F, 0x00,
    0x0F, 0x00, 0xF0, 0xFF, 0x0F, 0x00, 0x0F, 0xFF, 0xF0, 0xFF, 0x0F, 0x00,
    0x0F, 0xFF, 0xF0, 0xFF, 0xCF, 0x00, 0x0F, 0xFC, 0x00, 0xFF, 0xCF, 0x00,
    0x0F, 0x3F, 0x00, 0xF3, 0xCF, 0x00, 0x0F, 0x3F, 0x00, 0xF3, 0xFF, 0x00,
    0x0F, 0x0F, 0x00, 0xF3, 0xFF, 0x00, 0x0F, 0x0F, 0xC0, 0xF3, 0xFF, 0x00,
    0x0F, 0x0F, 0xC0, 0xF0, 0xFF, 0x00, 0x0F, 0x03, 0xF0, 0xF0, 0xFF, 0x00,
    0x0F, 0x03, 0xF0, 0xF0, 0xFF, 0x00, 0x0F, 0x00, 0xF0, 0xF0, 0x3F, 0x00,
    0x0F, 0x00, 0xFC, 0xF0, 0x3F, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00
};

/* 蓝牙图标 16x20，2bit 抗锯齿掩膜（4 级透明度：0/35%/65%/100%）。
 * 由 tools/gen_bt_icon.py 生成：标准蓝牙骨架（竖线 + 顶/底向右短斜线 +
 * 两条穿中心的长对角线，左端伸出成尖角），线宽 2px，8x 超采样后量化。
 * 每字节 4 像素，MSB 在前，每行 4 字节。颜色由 draw_bt() 运行时混合。 */
static const uint8_t bmp_bt_aa[80] =
{
    0x00,0x03,0xD0,0x00, 0x00,0x03,0xF4,0x00, 0x00,0x03,0xFE,0x00,
    0x00,0x03,0xCF,0x80, 0x0A,0x03,0xC3,0xE0, 0x0B,0xC3,0xC3,0xE0,
    0x02,0xF3,0xCF,0x80, 0x00,0xBF,0xFE,0x00, 0x00,0x1F,0xF4,0x00,
    0x00,0x0B,0xE0,0x00, 0x00,0x1F,0xF4,0x00, 0x00,0xBF,0xFE,0x00,
    0x02,0xF3,0xCF,0x80, 0x0B,0xC3,0xC3,0xE0, 0x0A,0x03,0xC3,0xE0,
    0x00,0x03,0xCF,0x80, 0x00,0x03,0xFE,0x00, 0x00,0x03,0xF4,0x00,
    0x00,0x03,0xD0,0x00, 0x00,0x00,0x00,0x00
};

/* 上标 "3" 6x10（方块 3：顶/中/底三横 + 右侧双竖，外角圆角过渡），
 * 只用于 Bq/m³。10px 高与 pCi/L 的 L（9px ink）视觉大小一致，
 * 顶边与字面顶部（y3）平齐、右缘 x157 与 pCi/L 对齐 */
static const uint8_t bmp_sup3[10] =
{
    0x78, 0xFC, 0x0C, 0x0C, 0xFC, 0xFC, 0x0C, 0x0C, 0xFC, 0x78
};

/* 度数符号 "℃" 8x16 自绘字形（字库纯 ASCII 没有 ℃）：
 * 顶部 2x2 小点 + 满高 C（2px 笔画、直角风格与字库一致）。
 * 与 % 同为 8px 宽、同满高 —— 温度行与湿度行逐字符完全对齐、大小一致。 */
static const uint8_t bmp_celsius[16] =
{
    0x60, 0x60, 0x00, 0x00, 0x7E, 0x7E, 0x66, 0x60,
    0x60, 0x60, 0x60, 0x60, 0x66, 0x66, 0x7E, 0x7E
};

/* ------------------------------------------------------------------
 * 极简字符串构造（不引入 printf，省 Flash）
 * ------------------------------------------------------------------ */
typedef struct
{
    char    s[20];
    uint8_t n;
} sb_t;

/* 复位字符串缓冲区 sb_t：长度 n 归零、写首字节 '\0' 清空内容。
 * 缓冲区固定 20 字节，实际最多存 19 个字符 + 结尾 '\0'。 */
static void sb_init(sb_t *b)
{
    b->n = 0;
    b->s[0] = 0;
}

/* 向 sb_t 追加一个字符并补结尾 '\0'；n 达到 sizeof(s)-1(19) 后静默丢弃，
 * 保证 20 字节缓冲永不越界、字符串始终以 NUL 结尾。 */
static void sb_ch(sb_t *b, char c)
{
    if(b->n < (uint8_t)(sizeof(b->s) - 1))
    {
        b->s[b->n++] = c;
        b->s[b->n] = 0;
    }
}

/* 向 sb_t 追加一个以 '\0' 结尾的字符串，逐字符复用 sb_ch 的边界保护；
 * 超长部分被截断，s 不允许为 NULL。 */
static void sb_str(sb_t *b, const char *s)
{
    while(*s) sb_ch(b, *s++);
}

/* 把 uint32_t 按十进制追加到 sb_t（无前导零，0 单独输出 '0'）。
 * 低位先压入 tmp[11]（uint32 最长 10 位）再逆序吐出，写入仍受 sb_ch 的 19 字符上限约束。 */
static void sb_u32(sb_t *b, uint32_t v)
{
    char    tmp[11];
    uint8_t i = 0;

    if(v == 0)
    {
        sb_ch(b, '0');
        return;
    }
    while(v && i < sizeof(tmp))
    {
        tmp[i++] = (char)('0' + (v % 10));
        v /= 10;
    }
    while(i) sb_ch(b, tmp[--i]);
}

/* 把 int32_t 按十进制追加到 sb_t：负数先写 '-' 再按绝对值的 u32 输出。
 * 注意 (uint32_t)(-v) 在 v=INT32_MIN 时有符号溢出，本工程仅用于毫 g/温度等小量值。 */
static void sb_i32(sb_t *b, int32_t v)
{
    if(v < 0)
    {
        sb_ch(b, '-');
        sb_u32(b, (uint32_t)(-v));
    }
    else
    {
        sb_u32(b, (uint32_t)v);
    }
}

/* 十进制写入字符缓冲区（负数带 '-'），返回写入字节数。
 * 调试文本输出用，与 sb_t 的 20 字节上限无关。 */
static uint8_t dbg_dec(char *p, int32_t v)
{
    uint8_t  n = 0;
    uint32_t u;
    char     tmp[11];
    uint8_t  t = 0;

    if(v < 0)
    {
        p[n++] = '-';
        u = (uint32_t)(-v);
    }
    else
    {
        u = (uint32_t)v;
    }

    do
    {
        tmp[t++] = (char)('0' + (u % 10));
        u /= 10;
    } while(u && t < sizeof(tmp));

    while(t) p[n++] = tmp[--t];

    return n;
}

/* 一位小数的定点数，如 25.4 / -5.2 */
static void sb_f1(sb_t *b, float v)
{
    int32_t x;

    if(v >= 0.0f) x = (int32_t)(v * 10.0f + 0.5f);
    else          x = (int32_t)(v * 10.0f - 0.5f);

    if(x < 0)
    {
        sb_ch(b, '-');
        x = -x;
    }
    sb_u32(b, (uint32_t)(x / 10));
    sb_ch(b, '.');
    sb_ch(b, (char)('0' + (x % 10)));
}

/* 浮点变化判断（0.05 的分辨率足够，避免末位抖动引起反复重绘） */
static uint8_t changed_f(float a, float b)
{
    float d = a - b;

    if(d < 0.0f) d = -d;
    return (d > 0.049f) ? 1 : 0;
}

/* ------------------------------------------------------------------
 * 状态缓存
 * ------------------------------------------------------------------ */
static uint8_t s_unit_radon;        /* 0 = Bq/m3, 1 = pCi/L */
static uint8_t s_range;             /* RADON_RANGE_4H / RADON_RANGE_24H */

static uint8_t s_prev_unit_radon;
static uint8_t s_prev_range;
static float   s_prev_bq;
static uint8_t s_prev_conn;
static uint8_t s_prev_ble_on = 1;    /* 蓝牙开关上一次绘制状态（关闭→开启时要触发图标重绘） */
static uint8_t s_bt_blink;           /* 蓝牙图标闪烁相位：未连接时每 500ms 翻转 */

/* 温湿度（数值区右侧栏）：trigger/fetch 隔 1s 分两拍，避免阻塞 BLE 定时事件 */
static uint8_t s_th_tick;            /* 500ms tick 计数 */
static uint8_t s_th_phase;           /* 0=待触发测量 1=已触发待读取 */
static uint8_t s_th_valid;           /* 已读到有效数据 */
static float   s_temp;
static float   s_humi;
static int16_t s_prev_t10 = -30001;  /* 上次绘制值*10（-30001 = 尚未绘制） */
static int16_t s_prev_h10 = -30001;

/* 三轴加速度（SC7A26，主数值区调试显示）：20Hz 读一次，毫 g 为单位 */
static uint8_t s_ac_tick;            /* 50ms tick 计数（降频任务分频用） */
static uint8_t s_ac_valid;           /* 已读到有效数据 */
static int16_t s_ax, s_ay, s_az;     /* 原始值（12bit） */
static uint8_t s_ac_id;              /* 最近一次读到的 WHO_AM_I */
static uint8_t s_ac_id_ok;           /* WHO_AM_I 是否应答成功 */
static uint8_t s_ac_stat;            /* 最近一次读到的 STATUS_REG（bit3 ZYXDA） */
static uint8_t s_ac_stat_ok;         /* STATUS 是否应答成功 */
static uint16_t s_ac_cnt;            /* 读操作计数（心跳，证明 UI 活着） */
static int32_t s_prev_ax = -30001;   /* 上次绘制的毫 g 值（-30001 = 尚未绘制） */
static int32_t s_prev_ay = -30001;
static int32_t s_prev_az = -30001;
static uint8_t s_cal_msg;            /* 0=无 1=校准完成 2=校准失败（短暂提示） */
static uint8_t s_cal_msg_tick;       /* 提示剩余显示拍数 */

/* ---- 震动异常检测：相邻两拍（50ms）任意一轴变化超过阈值记一次 ----
 * 判定在 ui_accel_tick（20Hz）里做；阈值 UI_VIB_DELTA_MG 见 ui.h。
 * 上报帧格式待定，先在这里积累：事件标志（读清）/ 累计计数 /
 * 实时状态 / 最近一次事件的三轴变化量。
 *
 * 方案 S：前面加一道姿态门控——用低通跟踪重力矢量 g，1 秒窗内 |Δg|
 * 累加超过阈值就判定"被拿起/搬动"，静默 2 秒不判定。这样"变化量判据"
 * 只在设备静止（姿态稳定）时才生效，拿起/放下/翻转不会误报。 */
static int32_t s_vib_lx, s_vib_ly, s_vib_lz;    /* 上拍毫 g 基准 */
static uint8_t s_vib_have;                      /* 基准有效（首拍/中断后不判） */
static uint8_t s_delta_run;                     /* 连续超限拍数（达 UI_VIB_RUN_TH 确认抖动） */
static volatile uint8_t  s_vib_flag;            /* 有抖动待上报（读取接口清零） */
static volatile uint8_t  s_vib_active;          /* 最近一拍是否正在抖动 */
static volatile uint32_t s_vib_events;          /* 累计抖动拍数 */
static volatile int16_t  s_vib_dx, s_vib_dy, s_vib_dz;  /* 窗口内各轴最大 |Δ| 的带符号值 */
static int32_t  s_vib_maxa[3];                  /* 窗口内各轴最大 |Δ|（上报取代表值用） */
static uint8_t  s_vib_mask;                     /* 窗口内触发过的轴：bit0=X bit1=Y bit2=Z */

/* 姿态门控状态（方案 S：净位移判据） */
static int32_t  s_gx, s_gy, s_gz;               /* 重力矢量估计（mg） */
static uint8_t  s_g_init;                       /* 重力估计已建立 */
static int32_t  s_wgx, s_wgy, s_wgz;            /* 统计窗起点的重力估计（算净位移用） */
static uint8_t  s_tilt_tick;                    /* 统计窗内已采拍数 */
static volatile uint16_t s_move_hold;           /* 移动静默剩余拍数 */
static uint16_t s_vib_warmup;                   /* 预热剩余拍数（上电/校准/恢复后） */

/* ------------------------------------------------------------------
 * 区域绘制
 * ------------------------------------------------------------------ */

/* 两个 RGB565 颜色按 alpha(0~255) 线性混合 */
static uint16_t blend565(uint16_t bg, uint16_t fg, uint8_t a)
{
    uint16_t r, g, b;
    uint16_t ia = (uint16_t)(255 - a);

    r = (uint16_t)((((bg >> 11) & 0x1F) * ia + ((fg >> 11) & 0x1F) * a) / 255);
    g = (uint16_t)((((bg >> 5)  & 0x3F) * ia + ((fg >> 5)  & 0x3F) * a) / 255);
    b = (uint16_t)((((bg)       & 0x1F) * ia + ((fg)       & 0x1F) * a) / 255);

    return (uint16_t)((r << 11) | (g << 5) | b);
}

/* 取 2bit 抗锯齿位图一个像素的透明度级别（0~3）。
 * 行距 = (w+3)/4 字节（w=16 时 4 字节/行，w=20 时 5 字节/行）。 */
static uint8_t aa_lvl(const uint8_t *mask, uint16_t w, uint16_t x, uint16_t y)
{
    uint16_t stride = (uint16_t)((w + 3) / 4);
    uint8_t v = mask[y * stride + (x >> 2)];

    return (uint8_t)((v >> (6 - (x & 3) * 2)) & 3);
}

/* ---- 预留图片显示接口（见 ui.h 说明） ----------------------------------
 * 单色版：1bpp，逐行式、高位在前，行距 (w+7)/8 字节 —— 取模软件直出 */
void ui_draw_pic(uint16_t x, uint16_t y, uint16_t w, uint16_t h,
                 const uint8_t *bmp, uint16_t fg, uint16_t bg)
{
    ST7735S_DrawMonoBitmap(x, y, w, h, bmp, fg, bg, 1);
}

/* 抗锯齿版：2bit 掩膜，4 级透明度与背景混合，边缘平滑；
 * 同级连续像素合并成一条横向矩形一次画出。 */
void ui_draw_pic_aa(uint16_t x, uint16_t y, uint16_t w, uint16_t h,
                    const uint8_t *mask, uint16_t fg)
{
    uint16_t col[4];
    uint16_t px, py;

    col[1] = blend565(UI_BG, fg, 89);       /* 35% */
    col[2] = blend565(UI_BG, fg, 166);      /* 65% */
    col[3] = fg;                            /* 100% */

    for(py = 0; py < h; py++)
    {
        px = 0;
        while(px < w)
        {
            uint8_t  lvl = aa_lvl(mask, w, px, py);
            uint16_t x0;

            if(lvl == 0) { px++; continue; }

            x0 = px;
            while(px < w && aa_lvl(mask, w, px, py) == lvl) px++;
            ST7735S_FillRect((uint16_t)(x + x0), (uint16_t)(y + py),
                             (uint16_t)(px - x0), 1, col[lvl]);
        }
    }
}

/* RN 圆标：当前用生成脚本版（UI_RN_CUSTOM_PIC=0）。
 *
 * 换成自己取模的图片（PCtoLCD2002 / 字模提取软件）：
 *   1. 取模设置：逐行式（横向取模）、高位在前(MSB)、阴码（亮点为1）、
 *      十六进制 C 数组格式；宽 22 时每行自动补齐为 3 字节
 *   2. 尺寸建议 22x22（正好占满顶栏高），最大别超 26x22
 *   3. 把取出的数组粘贴到下方 bmp_rn_custom，同步改 UI_RN_CUS_W/H
 *   4. UI_RN_CUSTOM_PIC 置 1，重编译即可，其余代码不用动
 *
 * 单色数组配 ui_draw_pic（1bpp，1=前景色）；如果自己算出了
 * 2bit 四级掩膜（00=透明 11=全实，MSB 在前），配 ui_draw_pic_aa
 * 可获得抗锯齿效果（颜色用 UI_TEXT 或 UI_BT_BLUE）。 */
#define UI_RN_CUSTOM_PIC     0

#if UI_RN_CUSTOM_PIC
#define UI_RN_CUS_W          22      /* 取模图片宽（像素） */
#define UI_RN_CUS_H          22      /* 取模图片高（像素） */
/* 取模数组字节数 = UI_RN_CUS_H * ((UI_RN_CUS_W + 7) / 8)，22x22 = 66 字节。
 * static const uint8_t bmp_rn_custom[66] =
 * {
 *     0x..,0x..,0x.., ...      <- 粘贴取模工具输出
 * }; */
#endif

/* 画顶栏左侧 (1,0) 的 22x22 RN 字母图标，静态元素仅在 ui_init 画一次。
 * 默认取 bmp_rn_logo：2bit 抗锯齿掩膜，逐行 MSB 在前、每行 6 字节(4 像素/字节)、
 * 4 级透明度与 UI_BG 混合；置 UI_RN_CUSTOM_PIC=1 改走 1bpp 的 ui_draw_pic。 */
static void draw_rn(void)
{
#if UI_RN_CUSTOM_PIC
    ui_draw_pic(UI_RN_X, UI_RN_Y, UI_RN_CUS_W, UI_RN_CUS_H,
                bmp_rn_custom, UI_TEXT, UI_BG);
    /* 抗锯齿 2bit 版用法：
     * ui_draw_pic_aa(UI_RN_X, UI_RN_Y, UI_RN_CUS_W, UI_RN_CUS_H,
     *                bmp_rn_custom, UI_TEXT); */
#else
    /* 2bit 抗锯齿版：与蓝牙图标同观感（掩膜由 gen_rn_icon.py 生成） */
    ui_draw_pic_aa(UI_RN_X, UI_RN_Y, 22, 22, bmp_rn_logo, UI_TEXT);
#endif
}

/* 蓝牙图标三态：
 *   关闭（长按切换）：整个图标不显示（区域清成背景色）；
 *   开启未连接：灰色闪烁（500ms 显示/隐藏交替）；
 *   开启已连接：白色常亮。
 * 闪烁相位 s_bt_blink 由 ui_refresh() 每 500ms 翻转一次。 */
static void draw_bt(void)
{
    uint8_t  conn;
    uint8_t  show;
    uint16_t fg;

    /* 无论何种状态先清图标区域：关闭蓝牙时由此实现"不显示图标" */
    ST7735S_FillRect(UI_BT_X - 2, 0, (uint16_t)(UI_BT_W + 4), UI_HDR_H, UI_BG);

    if(!Peripheral_BleEnabled())
    {
        return;                              /* 蓝牙关闭：不显示图标 */
    }

    conn = gw_status.ble_connected ? 1 : 0;
    show = conn || s_bt_blink;               /* 已连接常亮；未连接按相位闪 */
    fg   = conn ? UI_TEXT : UI_DIM;          /* 连接白色常亮；未连接灰色 */

    if(show)
    {
        ui_draw_pic_aa(UI_BT_X, UI_BT_Y, UI_BT_W, UI_BT_H, bmp_bt_aa, fg);
    }
}

/* 顶栏当前窗口 "4H" / "24H" */
static void draw_range_text(void)
{
    ST7735S_FillRect(UI_RANGE_X - 4, 0, 40, UI_HDR_H, UI_BG);
    ST7735S_DrawString(UI_RANGE_X, UI_RANGE_Y,
                       (s_range == RADON_RANGE_24H) ? "24H" : "4H",
                       UI_TEXT, UI_BG, 1);
}

/* 顶栏单位 "Bq/m³" / "PCi/L"（字母为方块风格，见 font8x16.c；
 * Bq 模式的 ³ 为 6x8 方块 3 位图，顶边与字面平齐；PCi/L 无上标，
 * 5 字符正好占 118..157）。p 显示为大写 P，与 C/i/L 的满高字面统一。 */
static void draw_unit_text(void)
{
    ST7735S_FillRect(UI_UNIT_X - 4, 0, 46, UI_HDR_H, UI_BG);
    if(s_unit_radon == 0)
    {
        ST7735S_DrawString(UI_UNIT_X, UI_UNIT_Y, "Bq/m", UI_TEXT, UI_BG, 1);
        ST7735S_DrawMonoBitmap(UI_SUP3_X, UI_SUP3_Y, 6, 10, bmp_sup3,
                               UI_TEXT, UI_BG, 1);
    }
    else
    {
        ST7735S_DrawString(UI_UNIT_X, UI_UNIT_Y, "PCi/L", UI_TEXT, UI_BG, 1);
    }
}

/* 数值区右侧温湿度栏：温度在上（23℃）、湿度在下（45%），1 倍字号。
 * ℃ 为自绘 8x16 字形，与 % 同宽同底，两行逐字符对齐。
 * 传感器未就绪/读取失败时显示灰色 "--℃" / "--%"。 */
static void draw_th(void)
{
    sb_t     b;
    int16_t  t10, h10;
    uint16_t color = UI_TEXT;
    uint16_t x;

    t10 = s_th_valid ? (int16_t)(s_temp >= 0 ? s_temp * 10.0f + 0.5f
                                             : s_temp * 10.0f - 0.5f) : -30001;
    h10 = s_th_valid ? (int16_t)(s_humi * 10.0f + 0.5f) : -30001;

    if(t10 == s_prev_t10 && h10 == s_prev_h10) return;   /* 无变化不重画 */
    s_prev_t10 = t10;
    s_prev_h10 = h10;

    ST7735S_FillRect(160 - UI_TH_CLEAR_W, UI_NUM_Y,
                     UI_TH_CLEAR_W, UI_TH_CLEAR_H, UI_BG);

    /* 温度行："23℃"（四舍五入取整；无效 "--℃"）。
     * 字库无 ℃，用自绘 8x16 位图 bmp_celsius（小点 + 小号 C），
     * 与 % 同宽同底 —— 温度行 = 数字 + 8px ℃，湿度行 = 数字 + 8px %，
     * 两行逐字符完全对齐（x = 160 - n*8 右对齐）。 */
    sb_init(&b);
    if(s_th_valid)
    {
        sb_i32(&b, (t10 >= 0) ? (t10 + 5) / 10 : (t10 - 5) / 10);
    }
    else
    {
        color = UI_DIM;
        sb_str(&b, "--");
    }
    x = (uint16_t)(160 - (b.n + 1) * 8);
    ST7735S_DrawString(x, UI_TH_T_Y, b.s, color, UI_BG, 1);
    ST7735S_DrawMonoBitmap((uint16_t)(x + b.n * 8), UI_TH_T_Y,
                           8, 16, bmp_celsius, color, UI_BG, 1);

    /* 湿度行："45%"（无效 "--%"） */
    sb_init(&b);
    if(s_th_valid)
    {
        sb_i32(&b, (h10 + 5) / 10);
    }
    else
    {
        sb_str(&b, "--");
    }
    sb_ch(&b, '%');
    x = (uint16_t)(160 - b.n * 8);                           /* 右对齐，与温度行等宽 */
    ST7735S_DrawString(x, UI_TH_H_Y, b.s, color, UI_BG, 1);
}

/* 主数值区（SC7A26 调试页）：三轴加速度，毫 g，三行 1 倍字号。
 *   X -123
 *   Y 45
 *   Z 998
 * 传感器异常时显示诊断信息：
 *   "ID 11"  = 总线通、芯片应答（SC7A20/26 家族 ID 应为 0x11）
 *   "ID 00"  = 假 ACK —— SDA 被钳低/器件实际不在（检查接线、焊接）
 *   "ID --"  = 总线完全无应答（检查 SCL/SDA 是否接对、有无上拉）
 * 同时三轴行显示 "--"。 */
static void sb_hex2(sb_t *b, uint8_t v)
{
    static const char hx[] = "0123456789ABCDEF";

    sb_ch(b, hx[v >> 4]);
    sb_ch(b, hx[v & 0x0F]);
}

/* 三轴调试页：在数值区左半(x0..127, y22..79)以 1 倍字号画三轴加速度(毫 g)及 ID/STATUS 诊断行。
 * 原始 12bit 经 SC7A26_TO_MG 换算(±2g 档约 0.976mg/LSB)，无效显示 "--"/心跳计数；
 * 与 s_prev_ax/ay/az 做脏值比较，无变化不重画，且只清左半、不碰右侧温湿度栏。
 * 校准中整区改为 "CAL n/16" 进度，校准结束短暂显示 "CAL OK/ERR"。 */
static void draw_accel(void)
{
    sb_t     b;
    int32_t  ax, ay, az;
    uint16_t color = UI_TEXT;

    /* 校准进行中：整区显示进度（底层校准状态机保留；0x91 命令已移除，
     * 现仅能由内部流程触发，正常产品形态下不会进入此分支） */
    if(sc7a26_calib_busy())
    {
        ST7735S_FillRect(0, UI_NUM_Y, 128, (uint16_t)(80 - UI_NUM_Y), UI_BG);
        sb_init(&b);
        sb_str(&b, "CAL ");
        sb_u32(&b, sc7a26_calib_progress());
        sb_str(&b, "/16");
        ST7735S_DrawString(8, (uint16_t)(UI_NUM_Y + 20), b.s, UI_DIM, UI_BG, 1);
        return;
    }

    /* 校准刚结束：短暂显示结果（约 8 秒） */
    if(s_cal_msg)
    {
        ST7735S_FillRect(0, UI_NUM_Y, 128, (uint16_t)(80 - UI_NUM_Y), UI_BG);
        sb_init(&b);
        sb_str(&b, (s_cal_msg == 1) ? "CAL OK" : "CAL ERR");
        ST7735S_DrawString(8, (uint16_t)(UI_NUM_Y + 20), b.s,
                           (s_cal_msg == 1) ? UI_BT_BLUE : UI_DIM, UI_BG, 1);
        return;
    }

    ax = s_ac_valid ? SC7A26_TO_MG(s_ax) : -30001;
    ay = s_ac_valid ? SC7A26_TO_MG(s_ay) : -30001;
    az = s_ac_valid ? SC7A26_TO_MG(s_az) : -30001;

    if(ax == s_prev_ax && ay == s_prev_ay && az == s_prev_az && s_ac_valid) return;
    s_prev_ax = ax;
    s_prev_ay = ay;
    s_prev_az = az;

    /* 只清数值区左半（x0..127）：右侧温湿度栏独立刷新，不在这里擦除 */
    ST7735S_FillRect(0, UI_NUM_Y, 128, (uint16_t)(80 - UI_NUM_Y), UI_BG);

    /* 诊断行 1（恒显示）：ID=芯片身份（SC7A26 复位值 0x18），S=DATA_STAT。
     *   ID 18          芯片真实在总线上
     *   ID 00          假 ACK（SDA 钳低/器件不在，所有字节读回 0）
     *   ID --          总线完全无应答
     *   S 的 bit0(DRDY)=1 表示三轴数据就绪；ID 18 且 DRDY 恒 0 = 没在转换 */
    sb_init(&b);
    color = UI_DIM;
    sb_str(&b, "ID ");
    if(s_ac_id_ok) sb_hex2(&b, s_ac_id);
    else           sb_str(&b, "--");
    sb_str(&b, " S ");
    if(s_ac_stat_ok) sb_hex2(&b, s_ac_stat);
    else             sb_str(&b, "--");
    ST7735S_DrawString(8, (uint16_t)(UI_NUM_Y + 2), b.s, color, UI_BG, 1);

    /* 行 2 / 行 3：有效时显示 X/Y/Z 毫 g；无效时行 2 显示秒计数心跳 */
    sb_init(&b);
    color = UI_TEXT;
    if(s_ac_valid)
    {
        sb_str(&b, "X ");
        sb_i32(&b, ax);
        sb_str(&b, " Y ");
        sb_i32(&b, ay);
    }
    else
    {
        color = UI_DIM;
        sb_str(&b, "T ");
        sb_u32(&b, s_ac_cnt);           /* 秒计数（每 1s 加 1） */
    }
    ST7735S_DrawString(8, (uint16_t)(UI_NUM_Y + 2 + 18), b.s, color, UI_BG, 1);

    sb_init(&b);
    color = UI_TEXT;
    if(!s_ac_valid)
    {
        color = UI_DIM;
        sb_str(&b, "--");
    }
    else
    {
        sb_str(&b, "Z ");
        sb_i32(&b, az);
    }
    ST7735S_DrawString(8, (uint16_t)(UI_NUM_Y + 2 + 36), b.s, color, UI_BG, 1);
}

#if (UI_SHOW_RADON)
/* 主数值区：3 倍字号左对齐，浓度分级配色 */
static void draw_radon(void)
{
    sb_t     num;
    float    bq    = radon_range(s_range);      /* 4H 或 24H 的平均值 */
    uint8_t  valid = radon_range_valid(s_range);
    uint16_t color = UI_TEXT;

    sb_init(&num);

    if(!valid)
    {
        sb_str(&num, "--");
        color = UI_DIM;
    }
    else if(s_unit_radon == 0)
    {
        /* Bq/m³：整数无小数，量程上限 20000（5 字符正好占满 x8..127） */
        float v = (bq > UI_BQ_MAX) ? UI_BQ_MAX : bq;

        sb_u32(&num, (uint32_t)(v + 0.5f));

        if(bq >= proto_alarm_get())     color = UI_ALARM;
        else if(bq >= proto_warn_get()) color = UI_WARN;
    }
    else
    {
        /* pCi/L = Bq/m³ ÷ 37，1 位小数；上限 540.5（"540.5" 5 字符） */
        float v = bq / UI_BQ_PER_PCI;

        if(v > UI_PCI_MAX) v = UI_PCI_MAX;
        sb_f1(&num, v);

        if(bq >= proto_alarm_get())     color = UI_ALARM;
        else if(bq >= proto_warn_get()) color = UI_WARN;
    }

    /* 只清数值区左半（x0..127）：右侧温湿度栏由 draw_th 独立维护 */
    ST7735S_FillRect(0, UI_NUM_Y, 128, (uint16_t)(80 - UI_NUM_Y), UI_BG);
    ST7735S_DrawString(8, UI_NUM_SCALE3_Y, num.s, color, UI_BG, 3);
}
#endif /* UI_SHOW_RADON */

/* ------------------------------------------------------------------
 * 对外接口
 * ------------------------------------------------------------------ */
void ui_init(void)
{
    /* 初始化里已按 LCD_DEFAULT_ROTATION 设好方向（PCB 装配为横屏 0°=1），
     * 不要再调 ST7735S_SetRotation(0)，否则会把 MADCTL 改成竖屏导致错位。 */
    ST7735S_Init();

#if (UI_TEST_PATTERN)
    /* 测试图案：红底 + 10 个数字 + 一行标识。
     * 第 1 个字符左边缘应在屏幕最左，第 10 个字符右边缘应在 x=80，
     * 用来核对行/列偏移是否正确。 */
    ST7735S_Fill(LCD_RED);
    ST7735S_DrawString(0, 0,  "1234567890", LCD_WHITE, LCD_RED, 1);
    ST7735S_DrawString(0, 40, "D200-BLE ", LCD_WHITE, LCD_RED, 1);
#else
    ST7735S_Fill(UI_BG);

    /* RN 圆标是静态元素，只在 init 画一次 */
    draw_rn();

    /* 首帧（未连接时闪烁从"显示"相位开始，避免开机图标先消失 500ms） */
    s_bt_blink = 1;
    draw_bt();
    draw_range_text();
    draw_unit_text();
#if (UI_SHOW_RADON)
    draw_radon();
#else
    draw_accel();           /* 调试页：主数值区显示三轴加速度 */
#endif
    draw_th();              /* 右侧栏温湿度：两种形态都显示 */

    s_prev_bq         = radon_range_valid(s_range) ? radon_range(s_range) : -1.0f;
    s_prev_conn       = gw_status.ble_connected ? 1 : 0;
    s_prev_unit_radon = s_unit_radon;
    s_prev_range      = s_range;
#endif
}

/* UI 周期刷新总入口，由 SBP_PERIODIC_EVT 每 500ms 调一次，按脏值只重画变化的区域。
 * 比对窗口/单位/浓度(changed_f 分辨率 0.05)/BLE 连接置脏标志，分别触发主数值、
 * 温湿度、蓝牙、窗口/单位文字重画；窗口或单位切换会连带重画浓度主数值
 * （Bq/m3 整数、pCi/L = Bq/m3 ÷ 37，换算在 draw_radon）。
 * 未连接蓝牙每 500ms 翻转闪烁；温湿度每 1s trigger/fetch 隔拍交替、约 2s 一更。 */
void ui_refresh(void)
{
#if (UI_TEST_PATTERN)
    return;
#else
    uint8_t redraw_num   = 0;
    uint8_t redraw_bt    = 0;
    uint8_t redraw_range = 0;
    uint8_t redraw_unit  = 0;
    float   bq   = radon_range_valid(s_range) ? radon_range(s_range) : -1.0f;
    uint8_t conn = gw_status.ble_connected ? 1 : 0;

    (void)redraw_num;   /* 浓度显示关闭（UI_SHOW_RADON=0）时避免告警 */

    /* ---- 脏值判断 ---- */
    if(s_range != s_prev_range)
    {
        redraw_range = 1;       /* 窗口切换：顶栏文字 + 主数值一起重画 */
        redraw_num   = 1;
    }
    else if(s_unit_radon != s_prev_unit_radon)
    {
        redraw_unit = 1;        /* 单位切换：顶栏单位 + 主数值一起重画 */
        redraw_num  = 1;
    }
    else if((bq < 0.0f) != (s_prev_bq < 0.0f))       redraw_num = 1;
    else if(bq >= 0.0f && changed_f(bq, s_prev_bq))  redraw_num = 1;

    if(conn != s_prev_conn)
    {
        redraw_bt  = 1;
        s_bt_blink = 1;     /* 状态切换后先回到"显示"相位 */
    }
    if(Peripheral_BleEnabled() != s_prev_ble_on)
    {
        redraw_bt  = 1;     /* 长按切换蓝牙开关：立即更新图标（关=消失，开=闪烁/常亮） */
        s_bt_blink = 1;
        s_prev_ble_on = Peripheral_BleEnabled();
    }
    if(!conn)               /* 未连接：每 500ms 翻转一次实现灰色闪烁 */
    {
        redraw_bt = 1;
    }

    /* ---- 温湿度：每 2 拍（1s）动作一次，trigger/fetch 交替，数据 2s 一更 ----
     * 触发与读取分在两个 500ms 周期完成，全程非阻塞，不影响 BLE 定时事件。
     * 数据既上屏（右侧栏，见 draw_th），也供协议 0x93 读取。 */
    if(++s_th_tick >= 2)
    {
        s_th_tick = 0;
        if(s_th_phase == 0)
        {
            /* 发测量命令（失败多半是传感器不在，下轮重试） */
            if(wth20_trigger() == 0) s_th_phase = 1;
        }
        else
        {
            s_th_phase = 0;
            if(wth20_fetch(&s_temp, &s_humi) == 0) s_th_valid = 1;
        }
    }

    /* ---- 重绘 ---- */
#if (UI_SHOW_RADON)
    if(redraw_num)
    {
        draw_radon();
        s_prev_bq         = bq;
        s_prev_unit_radon = s_unit_radon;
    }
#endif

    draw_th();              /* 内部做脏值比较，无变化时不重画 */

    if(redraw_bt)
    {
        if(!conn) s_bt_blink = !s_bt_blink;   /* 闪烁相位翻转（亮→灭→亮…） */
        draw_bt();
        s_prev_conn = conn;
    }

    if(redraw_range)
    {
        draw_range_text();
        s_prev_range = s_range;
    }

    if(redraw_unit)
    {
        draw_unit_text();
        s_prev_unit_radon = s_unit_radon;
    }
#endif
}

/* 三轴加速度 20Hz 节拍（peripheral.c 的 SBP_ACCEL_EVT，每 50ms 一次）。
 * 产品形态：三轴不上屏，只做后台读取更新缓存，供协议 0x92 实时上传。
 *   每 1 拍：读 SC7A26 三轴（约 1.5ms）
 *   每 10 拍（500ms）：校准状态机推进（底层保留，0x91 命令已移除，正常不触发）
 * 温湿度同理：ui_refresh 后台轮询更新缓存供 0x93，均不在屏幕显示。 */
void ui_accel_tick(void)
{
#if (!UI_TEST_PATTERN)
    s_ac_tick++;

    if(sc7a26_calib_busy())
    {
        /* 校准进行中：500ms 推一次状态机（内部会读传感器） */
        if(s_ac_tick % 10 == 0)
        {
            uint8_t rs = sc7a26_calib_poll();

            s_ac_valid = 0;
            if(rs == 1)
            {
                s_cal_msg = 1; s_cal_msg_tick = 8;
                s_g_init = 0;              /* 偏移变了，重力估计作废，重新建立并预热 */
            }
            else if(rs == 2) { s_cal_msg = 2; s_cal_msg_tick = 8; }
        }
        /* 校准期间采样序列断了：重置抖动基准与连续计数，恢复后首拍不误报 */
        s_vib_have   = 0;
        s_vib_active = 0;
        s_delta_run  = 0;
    }
    else
    {
        if(sc7a26_read(&s_ax, &s_ay, &s_az) == 0) s_ac_valid = 1;
        else                                      s_ac_valid = 0;

        /* ---- 震动异常判定：与上拍比较，任意一轴 |Δ| > 阈值记一次 ---- */
        if(s_ac_valid)
        {
            int32_t x  = SC7A26_TO_MG(s_ax);
            int32_t y  = SC7A26_TO_MG(s_ay);
            int32_t z  = SC7A26_TO_MG(s_az);
            uint8_t gated = 0;                  /* 1 = 本拍被姿态门控挡住 */

            /* ---- 门控第一步：维护重力矢量估计 + 1 秒窗姿态变化累计 ---- */
            if(!s_g_init)
            {
                /* 首次采样（上电 / 校准完成后 / 采样恢复）：直接取当前值作初值，
                 * 并静置一段时间，等 g 收敛、设备放稳后再开始判定 */
                s_gx = x;
                s_gy = y;
                s_gz = z;
                s_wgx = x;
                s_wgy = y;
                s_wgz = z;
                s_g_init    = 1;
                s_tilt_tick = 0;
                if(s_vib_warmup < UI_VIB_WARMUP) s_vib_warmup = UI_VIB_WARMUP;
            }
            else
            {
                /* 一阶低通：g += (raw - g) / TAU，高频振动被滤掉，
                 * 只有"重力方向真的变了"才会让 g 明显移动 */
                s_gx += (x - s_gx) / UI_VIB_G_TAU;
                s_gy += (y - s_gy) / UI_VIB_G_TAU;
                s_gz += (z - s_gz) / UI_VIB_G_TAU;

                /* 统计窗结束：看窗口起点到当前的重力"净位移"。
                 * 振动是往复运动，g 绕起点打转，净位移小，门保持打开；
                 * 拿起/翻转/搬动是重力方向单向变化，净位移大，门关闭。 */
                if(++s_tilt_tick >= UI_VIB_TILT_WIN)
                {
                    int32_t nx = s_gx - s_wgx, ny = s_gy - s_wgy, nz = s_gz - s_wgz;

                    if(nx < 0) nx = -nx;
                    if(ny < 0) ny = -ny;
                    if(nz < 0) nz = -nz;

                    if((uint32_t)(nx + ny + nz) > UI_VIB_NET_TH_MG)
                    {
                        s_move_hold = UI_VIB_MOVE_HOLD;   /* 静默 2 秒 */
                    }
                    s_wgx = s_gx;
                    s_wgy = s_gy;
                    s_wgz = s_gz;
                    s_tilt_tick = 0;
                }
            }

            /* ---- 门控第二步：预热 / 移动静默期间一律不判 ---- */
            if(s_vib_warmup)
            {
                s_vib_warmup--;
                gated = 1;
            }
            else if(s_move_hold)
            {
                s_move_hold--;
                gated = 1;
            }

            if(!gated && s_vib_have)
            {
                int32_t dx  = x - s_vib_lx, dy = y - s_vib_ly, dz = z - s_vib_lz;
                int32_t adx = dx < 0 ? -dx : dx;
                int32_t ady = dy < 0 ? -dy : dy;
                int32_t adz = dz < 0 ? -dz : dz;

                if(adx > UI_VIB_DELTA_MG || ady > UI_VIB_DELTA_MG ||
                   adz > UI_VIB_DELTA_MG)
                {
                    s_delta_run++;

                    /* 连续 UI_VIB_RUN_TH 拍超限才确认抖动：
                     * 单拍尖峰（手机轻放桌面等传导冲击）不记 */
                    if(s_delta_run >= UI_VIB_RUN_TH)
                    {
                        s_vib_flag   = 1;               /* 待上报事件（读清） */
                        s_vib_active = 1;               /* 最近一拍在抖 */
                        if(s_vib_events < 0xFFFFFFFFu) s_vib_events++;

                        /* 窗口内每轴保留 |Δ| 最大的一拍作为代表值，并记下触发轴 */
                        if(adx > UI_VIB_DELTA_MG)
                        {
                            s_vib_mask |= 0x01;
                            if(adx > s_vib_maxa[0]) { s_vib_maxa[0] = adx; s_vib_dx = (int16_t)dx; }
                        }
                        if(ady > UI_VIB_DELTA_MG)
                        {
                            s_vib_mask |= 0x02;
                            if(ady > s_vib_maxa[1]) { s_vib_maxa[1] = ady; s_vib_dy = (int16_t)dy; }
                        }
                        if(adz > UI_VIB_DELTA_MG)
                        {
                            s_vib_mask |= 0x04;
                            if(adz > s_vib_maxa[2]) { s_vib_maxa[2] = adz; s_vib_dz = (int16_t)dz; }
                        }
                    }
                }
                else
                {
                    s_delta_run = 0;                    /* 中断连续计数 */
                    s_vib_active = 0;
                }
            }
            else if(gated)
            {
                s_vib_active = 0;                   /* 门控期间不产生事件 */
                s_delta_run  = 0;                   /* 门控打断连续计数，退出后重新起算 */
            }

            s_vib_lx   = x;                         /* 更新基准 */
            s_vib_ly   = y;
            s_vib_lz   = z;
            /* 门控期间保持"无基准"：退出门控的第一拍只建基准不判定，
             * 避免把门控期前后的位移当成一次抖动 */
            s_vib_have = gated ? 0 : 1;
        }
        else
        {
            s_vib_have   = 0;                       /* 读失败：重置基准 */
            s_vib_active = 0;
            s_g_init     = 0;                       /* 重力估计作废，恢复后重建 + 预热 */
        }
    }

#if (UI_ACCEL_DBG_TXT)
    /* 调试文本：20Hz 往 USB 虚拟串口推一行十进制 "X a Y b Z c\r\n"（毫 g）。
     * 只看 USB 枚举状态（部分串口助手不发 DTR 置位请求，不能拿 DTR 做门控）；
     * 主机不收时队列自动丢字节，无副作用。 */
    if(s_ac_valid && gw_status.usb_configured)
    {
        char    ln[40];
        uint8_t n = 0;

        ln[n++] = 'X';
        ln[n++] = ' ';
        n += dbg_dec(&ln[n], SC7A26_TO_MG(s_ax));
        ln[n++] = ' ';
        ln[n++] = 'Y';
        ln[n++] = ' ';
        n += dbg_dec(&ln[n], SC7A26_TO_MG(s_ay));
        ln[n++] = ' ';
        ln[n++] = 'Z';
        ln[n++] = ' ';
        n += dbg_dec(&ln[n], SC7A26_TO_MG(s_az));
        ln[n++] = '\r';
        ln[n++] = '\n';

        gw_send_host(GW_DST_USB, (const uint8_t *)ln, n);
    }
#endif

#if (!UI_SHOW_RADON)
    /* 调试页才需要诊断行和屏幕刷新（产品形态下屏幕不显示三轴） */
    if(s_ac_tick % 20 == 0)
    {
        /* 诊断信息缓存（器件正常时 ID=0x18、DATA_STAT 的 DRDY=1） */
        s_ac_id_ok   = (sc7a26_read_id(&s_ac_id) == 0);
        s_ac_stat_ok = (sc7a26_read_status(&s_ac_stat) == 0);
        s_ac_cnt++;

        if(s_cal_msg_tick)
        {
            s_cal_msg_tick--;
            if(s_cal_msg_tick == 0) s_cal_msg = 0;
        }
    }

    draw_accel();
#endif
#endif
}

/* 单击：4H <-> 24H */
void ui_switch_range(void)
{
    s_range = (uint8_t)(s_range ^ 1);
}

/* 双击：氡单位 Bq/m³ <-> pCi/L */
void ui_cycle_unit(void)
{
    s_unit_radon = (uint8_t)(s_unit_radon ^ 1);
}

/* 当前氡气显示单位（协议层 0x87 状态应答用） */
uint8_t ui_get_radon_unit(void)
{
    return s_unit_radon;
}

/* 远程设置显示单位（协议层 0x88 下发用）。
 * 只改状态，下个 UI 刷新周期检测到与 s_prev_unit_radon 不一致
 * 会自动重画顶栏单位与大数字，无需在此直接碰屏。 */
void ui_set_radon_unit(uint8_t unit)
{
    if(unit <= 1)
    {
        s_unit_radon = unit;
    }
}

/* 读最近一次三轴姿态缓存（毫 g）。无效时输出置 0、返回 0。
 * 数据由 ui_accel_tick 以 20Hz（50ms）读取传感器更新，这里只读 RAM，不做 I2C 操作。 */
uint8_t ui_get_accel(int16_t *x, int16_t *y, int16_t *z)
{
    if((x == NULL) || (y == NULL) || (z == NULL)) return 0;

    if(!s_ac_valid)
    {
        *x = 0;
        *y = 0;
        *z = 0;
        return 0;
    }

    *x = (int16_t)SC7A26_TO_MG(s_ax);
    *y = (int16_t)SC7A26_TO_MG(s_ay);
    *z = (int16_t)SC7A26_TO_MG(s_az);
    return 1;
}

/* 读最近一次温湿度缓存（×10）。无效时输出置 0、返回 0。 */
uint8_t ui_get_th10(int16_t *t10, int16_t *h10)
{
    if((t10 == NULL) || (h10 == NULL)) return 0;

    if(!s_th_valid)
    {
        *t10 = 0;
        *h10 = 0;
        return 0;
    }

    *t10 = (int16_t)(s_temp >= 0 ? s_temp * 10.0f + 0.5f
                                 : s_temp * 10.0f - 0.5f);
    *h10 = (int16_t)(s_humi * 10.0f + 0.5f);
    return 1;
}

/* ------------------------------------------------------------------
 * 震动异常检测查询接口（判定在 ui_accel_tick，20Hz）
 * 上报帧格式待定：协议层届时用 ui_vib_event_take() 轮询取事件，
 * 取到后可再带 ui_vib_delta() 的变化量组帧。
 * ------------------------------------------------------------------ */

/* 自上次调用后发生过抖动返回 1，并把待上报标志与窗口统计一起清零（读清语义）。
 * 调用后应紧接着读 ui_vib_delta() / ui_vib_mask() 取本窗口的代表值。 */
uint8_t ui_vib_event_take(void)
{
    uint8_t f = s_vib_flag;

    s_vib_flag    = 0;
    s_vib_mask    = 0;
    s_vib_maxa[0] = 0;
    s_vib_maxa[1] = 0;
    s_vib_maxa[2] = 0;
    return f;
}

/* 自上次 take 以来触发过抖动的轴掩码：bit0=X bit1=Y bit2=Z */
uint8_t ui_vib_mask(void)
{
    return s_vib_mask;
}

/* 累计抖动拍数（20Hz 下 1 拍 = 50ms；断电清零） */
uint32_t ui_vib_count(void)
{
    return s_vib_events;
}

/* 最近一拍是否正在抖动（1 = 抖动中，0 = 平稳） */
uint8_t ui_vib_active(void)
{
    return s_vib_active;
}

/* 最近一次抖动事件的三轴变化量（mg，带符号）；从未抖过时全 0 */
void ui_vib_delta(int16_t *dx, int16_t *dy, int16_t *dz)
{
    if(dx) *dx = s_vib_dx;
    if(dy) *dy = s_vib_dy;
    if(dz) *dz = s_vib_dz;
}

/* 本统计窗内重力估计相对窗口起点的净位移（mg，L1）——整定 UI_VIB_NET_TH_MG 用。
 * 振动时它很小（g 绕起点打转），拿起/搬动时它很大（重力方向单向变化）。 */
uint16_t ui_vib_tilt(void)
{
    int32_t nx = s_gx - s_wgx, ny = s_gy - s_wgy, nz = s_gz - s_wgz;
    int32_t sum;

    if(nx < 0) nx = -nx;
    if(ny < 0) ny = -ny;
    if(nz < 0) nz = -nz;
    sum = nx + ny + nz;

    return (uint16_t)(sum > 0xFFFF ? 0xFFFF : sum);
}

/* 当前是否被姿态门控挡住（预热中 or 移动静默中） */
uint8_t ui_vib_gated(void)
{
    return (uint8_t)((s_vib_warmup || s_move_hold) ? 1 : 0);
}

/* 移动静默剩余拍数（50ms/拍）；0 = 不在静默期 */
uint16_t ui_vib_hold(void)
{
    return s_move_hold;
}

/******************************** endfile @ ui *******************************/
