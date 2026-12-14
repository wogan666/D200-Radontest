/*******************************************************************************
 * rn_lib.c —— 氡气工装串口通讯协议解析库（实现文件）
 *
 * 适用协议：《氡气检测工装通讯协议（对外版·简明）V1.1（2026-12-03）》
 * 帧结构：AA | CMD | STATUS | LEN | DATA... | CHK
 *         CHK = 0x100 - (CMD + STATUS + LEN + DATA...) 的低字节，
 *         即"从 CMD 累加到 CHK"结果必为 0。
 *
 * 本文件职责：
 *   1. 收到字节 → rn_parse() → 内部状态机拼帧、校验 → 解析结果写入全局变量
 *   2. 要发命令 → rn_build_xxx() → 组帧放 rn_tx[]，返回帧长度
 *   3. 事件（0x81/0x82/0x83）→ 置标志位，由调用方处理完自己清 0
 *
 * 特殊帧：0x90 历史数据帧的第 2 字节是"包序"而不是 STATUS、帧长算法也不同，
 *         状态机内单独用 H_xxx 一组状态分流处理，调用方无需感知。
 *
 * 纯 C99：不使用 malloc、不依赖任何平台 API，可移植到任意 MCU。
 * 版本：V1.1（2026-12-03）
 ******************************************************************************/
#include <string.h>
#include "rn_lib.h"

/* ============================================================================
 * 一、结果变量定义
 *     这些变量对外可见（在 rn_lib.h 中用 extern 声明），解析成功后自动更新。
 *     调用方在 rn_parse() 之后直接读即可，不需要任何回调。
 * ========================================================================== */

/* ---- 0x86 读氡气浓度 ---- */
float    rn_radon_4h;          /* 4h 滚动平均氡浓度，单位 Bq/m³（小数位已还原）  */
float    rn_radon_24h;         /* 24h 滚动平均氡浓度，单位 Bq/m³（小数位已还原） */
uint8_t  rn_radon_valid;       /* 浓度是否有效：1=有效；0=两路都无效（数据为 0xFFFF）*/
uint8_t  rn_mod_status = 0xFF; /* 氡模组工作状态（枚举值，别当位域用）：
                                *   0 = 正常
                                *   1 = 供电电源干扰大
                                *   2 = 模块检测电路故障
                                *   3 = 正在检测电路诊断
                                *   0xFF = 上电后尚未收到过模组应答（初值） */

/* ---- 0x92 三轴姿态（SC7A26，后台 20Hz 采样，读到的是最近一次缓存）---- */
int16_t  rn_acc_x;             /* X 轴加速度，单位毫 g（水平静止约 0）      */
int16_t  rn_acc_y;             /* Y 轴加速度，单位毫 g（水平静止约 0）      */
int16_t  rn_acc_z;             /* Z 轴加速度，单位毫 g（水平静止约 +1000）  */
uint8_t  rn_acc_valid;         /* 姿态是否有效：1=有效；0=传感器未读到（STATUS=FF）*/

/* ---- 0x93 读温湿度 ---- */
float    rn_temp;              /* 温度，单位 °C（设备给的是 ×10 整数，这里已除以 10）*/
float    rn_humi;              /* 相对湿度，单位 %RH（同样已除以 10）        */
uint8_t  rn_th_valid;          /* 温湿度是否有效：1=有效；0=设备回 STATUS=FF */

/* ---- 0x89 写阈值 / 0x8A 读阈值（设备掉电保存，无需每次上电重写）---- */
uint16_t rn_warn;              /* 预警阈值，单位 Bq/m³                       */
uint16_t rn_alarm;             /* 报警阈值，单位 Bq/m³（固件保证 ≥ 预警值）  */

/* ---- 0x87 读工装状态 ---- */
uint8_t  rn_gw_unit;           /* 工装屏幕显示单位：0=Bq/m³；1=pCi/L         */
uint8_t  rn_gw_ble;            /* BLE 连接状态：0=未连接；1=已连接           */
uint8_t  rn_gw_usb;            /* USB 连接状态：0=未连接；1=已连接（已配置） */
uint8_t  rn_gw_alarm;          /* 当前报警等级：0=正常；1=≥预警；2=≥报警     */

/* ---- 0x8E 读设备时间 ---- */
uint32_t rn_dev_time;          /* 设备当前时间，Unix 秒（大端 4 字节已拼好） */
uint8_t  rn_time_valid;        /* 设备是否已校时：1=已校时；0=未校时（STATUS=FF）*/

/* ---- 0x8B 蓝牙名字 ---- */
char     rn_ble_name[19];      /* 蓝牙名字字符串，以 '\0' 结尾，最长 18 字节  */

/* ---- 0x95 蓝牙总开关（应答回带"执行后"的状态）---- */
uint8_t  rn_ble_on;            /* 蓝牙当前状态：0=已关闭；1=已打开            */
uint8_t  rn_ble_state_valid;   /* 是否收到过 0x95 应答：1=上面的值可信       */

/* ---- 0x96 震动上报双开关（RAM 状态，掉电恢复默认 1 / 0）---- */
uint8_t  rn_vib_to_mod  = 1;   /* D0：1=向氡模组发作废帧（上电默认开）        */
uint8_t  rn_vib_to_host = 0;   /* D1：1=向外发 0x83 震动事件（上电默认关）    */
uint8_t  rn_vib_ctrl_valid;    /* 是否收到过 0x96 应答：1=上面两个值可信     */

/* ---- 0x90 历史数据（设备连续回多包，每包最多 5 条，逐包覆盖更新）---- */
uint16_t rn_hist_total;        /* 历史记录总条数（设备告知的总量，便于算进度）*/
uint8_t  rn_hist_pkg;          /* 当前包序号，从 1 开始逐包 +1（判断"来了新包"）*/
uint8_t  rn_hist_cnt;          /* 本包实际条数，1~5                          */
uint32_t rn_hist_ts[5];        /* 本包各条记录的采样时间，Unix 秒            */
uint16_t rn_hist_val[5];       /* 本包各条记录的浓度，单位 Bq/m³（×10 原始值）*/
uint8_t  rn_hist_st[5];        /* 本包各条记录采样时的模组工作状态（同 0x86 D5）*/

/* ---- 事件标志（解析到事件置 1，调用方处理完自己清 0）---- */
uint8_t  rn_ready;             /* 收到 0x81 设备就绪事件。注意：仅 USB/BLE 通道
                                * 会主动发，UART（PB12/PB13）通道没有上电上报，
                                * 所以不能用它判断工装是否已上电 */
uint8_t  rn_export_done;       /* 收到 0x82 历史导出完成事件（或无记录时的 0x90 FF）*/
uint16_t rn_export_sent;       /* 0x82 事件里带的"实际已发条数"              */
uint8_t  rn_vib;               /* 收到 0x83 震动事件（空通知，只表示"震了一次"，
                                * 不含轴和强度；需先用 rn_build_vib_ctrl() 打开 D1）*/

/* ---- 诊断计数 ---- */
uint32_t rn_bad_frames;        /* 校验失败 / 格式非法被丢弃的帧数（通信质量排查用）*/
uint16_t rn_rx_frames;         /* 累计正确解析的帧数：发命令前后比对即可判断"有无应答"*/

/* ---- 发送帧缓冲区 ---- */
uint8_t  rn_tx[24];            /* 组帧输出缓冲。最长帧是 0x8B 写 18 字节名 = 23 字节，
                                * 故 24 字节足够；调用方把前"返回值"个字节写串口 */

/* ============================================================================
 * 二、内部收帧状态机（对外不可见）
 *
 * 逐字节喂入，靠下标推算帧长，从而支持：粘包（一次收到多帧）、
 * 拆包（一帧分多次到达）、帧外垃圾字节（自动丢弃）。
 * ========================================================================== */

#define RN_BUF_MAX  48        /* 收帧缓冲区大小。最长合法帧为 0x90 数据帧
                               * （6 字节头 + 5×7 记录 + 1 校验 = 42），留余量 */
#define HIST_REC    7         /* 0x90 历史记录单条字节数：
                               * 4 字节时间戳 + 2 字节浓度 + 1 字节模组状态 */

static uint8_t s_buf[RN_BUF_MAX];   /* 收帧缓冲：按到达顺序暂存当前帧的字节 */
static uint8_t s_pos;               /* 当前帧已收字节数（同时是下一个写入下标）*/
static uint8_t s_total;             /* 当前帧总长度（收满即为一帧完整到达）  */
static uint8_t s_len;               /* 当前帧 DATA 区长度（= LEN 字段）      */

/* 状态机取值说明 */
#define ST_HEAD   0             /* 等帧头 0xAA，其它字节一律丢弃           */
#define ST_HDR    1             /* 已收 AA，正在收 CMD / STATUS / LEN     */
#define ST_DATA   2             /* 正在收 DATA 区与最后的 CHK             */
#define H_GT_L    10            /* 0x90：已收 包序+总条数高字节，收低字节  */
#define H_CNT     11            /* 0x90：正在收本包条数                    */
#define H_LEN     12            /* 0x90：正在收记录区字节数                */
#define H_DATA    13            /* 0x90：正在收记录区                      */
#define H_CHK     14            /* 0x90：正在收校验字节                    */

static uint8_t s_state = ST_HEAD;   /* 状态机当前所处状态（初值：等帧头）   */

/* ---------------------------------------------------------------------------
 * chk_ok —— 校验当前帧的检验和是否正确
 *   入参：无（直接读 s_buf / s_total）
 *   返回：1=校验通过；0=校验失败
 *   算法：从 CMD 一直加到 CHK（含），uint8 自然溢出，结果为 0 即正确
 * ------------------------------------------------------------------------- */
static uint8_t chk_ok(void)
{
    uint8_t sum = 0;
    uint8_t i;

    for (i = 1; i < s_total; i++) {     /* 从 CMD 加到 CHK（含） */
        sum = (uint8_t)(sum + s_buf[i]);
    }
    return (sum == 0);
}

/* ---------------------------------------------------------------------------
 * apply_frame —— 把"已收完整、已校验通过"的普通应答帧解析进结果变量
 *   入参：无（帧内容在 s_buf 里，长度 s_total）
 *   返回：无
 *   说明：按命令码分派；长度不足或 STATUS 非 0 时不更新，避免脏数据
 * ------------------------------------------------------------------------- */
static void apply_frame(void)
{
    uint8_t        cmd    = s_buf[1];   /* 命令码                       */
    uint8_t        status = s_buf[2];   /* 状态：0x00 成功 / 0xFF 无数据 / 其它错误 */
    uint8_t        len    = s_buf[3];   /* DATA 区字节数                */
    const uint8_t *d      = &s_buf[4];  /* DATA 区首地址                */

    switch (cmd) {

    case 0x86:                          /* 读氡气：dec + 4h + 24h + 模组状态 */
        if (status == 0x00 && len >= 5) {
            uint8_t  dec = d[0];        /* 小数位数：0/1/2 -> 放大 1/10/100 */
            uint16_t u16;               /* 临时存放原始值                */
            uint16_t div = 1;           /* 放大系数                      */

            while (dec--) { div = (uint16_t)(div * 10); }

            u16 = (uint16_t)((d[1] << 8) | d[2]);   /* 4h 原始值（大端）  */
            if (u16 != 0xFFFF) { rn_radon_4h = (float)u16 / div; }

            u16 = (uint16_t)((d[3] << 8) | d[4]);   /* 24h 原始值（大端） */
            if (u16 != 0xFFFF) { rn_radon_24h = (float)u16 / div; }

            rn_radon_valid = (uint8_t)(((d[1] << 8) | d[2]) != 0xFFFF ||
                                       ((d[3] << 8) | d[4]) != 0xFFFF);
            if (len >= 6) {
                rn_mod_status = d[5];   /* D5：模组工作状态（枚举）      */
            }
        } else if (status == 0xFF && len >= 1) {
            rn_radon_valid = 0;         /* 两路浓度无效，但带回模组状态   */
            rn_mod_status  = d[0];
        }
        break;

    case 0x87:                          /* 读工装状态：单位/BLE/USB/报警等级 */
        if (status == 0x00 && len >= 4) {
            rn_gw_unit  = d[0];
            rn_gw_ble   = d[1];
            rn_gw_usb   = d[2];
            rn_gw_alarm = d[3];
        }
        break;

    case 0x88:                          /* 写显示单位：应答 D0 = 生效后的单位 */
        if (status == 0x00 && len >= 1) {
            rn_gw_unit = d[0];
        }
        break;

    case 0x95:                          /* 蓝牙总开关：应答 D0 = 执行后状态 */
        if (status == 0x00 && len >= 1) {
            rn_ble_on          = d[0];
            rn_ble_state_valid = 1;
        }
        break;

    case 0x96:                          /* 震动上报开关：回显 D0=向模组 D1=向外 */
        if (status == 0x00 && len >= 2) {
            rn_vib_to_mod     = d[0];
            rn_vib_to_host    = d[1];
            rn_vib_ctrl_valid = 1;
        }
        break;

    case 0x92:                          /* 三轴姿态：XYZ 三个 int16 大端，单位毫 g */
        if (status == 0x00 && len >= 6) {
            rn_acc_x = (int16_t)((d[0] << 8) | d[1]);
            rn_acc_y = (int16_t)((d[2] << 8) | d[3]);
            rn_acc_z = (int16_t)((d[4] << 8) | d[5]);
            rn_acc_valid = 1;
        } else if (status == 0xFF) {
            rn_acc_valid = 0;           /* 传感器未读到 / 初始化失败      */
        }
        break;

    case 0x93:                          /* 温湿度：均 ×10 的 int16 大端 */
        if (status == 0x00 && len >= 4) {
            rn_temp      = (float)(int16_t)((d[0] << 8) | d[1]) / 10.0f;
            rn_humi      = (float)(int16_t)((d[2] << 8) | d[3]) / 10.0f;
            rn_th_valid  = 1;
        } else if (status == 0xFF) {
            rn_th_valid = 0;
        }
        break;

    case 0x89:                          /* 写阈值：应答回显生效的 4 字节 */
    case 0x8A:                          /* 读阈值：D0D1=预警 D2D3=报警，大端 */
        if (status == 0x00 && len >= 4) {
            rn_warn  = (uint16_t)((d[0] << 8) | d[1]);
            rn_alarm = (uint16_t)((d[2] << 8) | d[3]);
        }
        break;

    case 0x8B:                          /* 蓝牙名字：STATUS=00/01 时 DATA 即名字 */
        if (status == 0x00 && len > 0) {
            uint8_t i;
            if (len > 18) { len = 18; }  /* 超出就截断，保证不越界        */
            for (i = 0; i < len; i++) {
                rn_ble_name[i] = (char)d[i];
            }
            rn_ble_name[len] = '\0';
        }
        break;

    case 0x8E:                          /* 读设备时间：4 字节大端 Unix 秒 */
        if (status == 0x00 && len >= 4) {
            rn_dev_time   = ((uint32_t)d[0] << 24) | ((uint32_t)d[1] << 16)
                          | ((uint32_t)d[2] << 8)  |  (uint32_t)d[3];
            rn_time_valid = 1;
        } else if (status == 0xFF) {
            rn_time_valid = 0;          /* 设备未校时                    */
        }
        break;

    case 0x90:                          /* 无记录应答：AA 90 FF 00，等价"导出结束" */
        if (status == 0xFF) {
            rn_export_done = 1;         /* 0 条可导，设备不推数据也不发 0x82 */
        }
        break;

    default:                            /* 其余命令：本库不关心数据内容    */
        break;
    }
}

/* ---------------------------------------------------------------------------
 * apply_hist —— 解析一包 0x90 历史数据帧
 *   入参：无（帧在 s_buf 里）
 *   返回：无
 *   帧格式：AA 90 [包序] [总条数H] [总条数L] [本包条数] [LEN] [记录...] CHK
 *          注意第 2 字节是"包序"而不是 STATUS，这是 0x90 的特殊之处
 *   记录格式：每条 7 字节 = 4 字节时间戳 + 2 字节浓度 + 1 字节模组状态
 *   提醒：下一包到达会覆盖本包内容，要全量保存须在两次解析之间抄走
 * ------------------------------------------------------------------------- */
static void apply_hist(void)
{
    uint8_t k;                          /* 记录序号 0~4                 */
    uint8_t off = 7;                    /* 记录区起始下标（6 字节头 + LEN）*/

    rn_hist_pkg   = s_buf[2];                              /* 包序        */
    rn_hist_total = (uint16_t)((s_buf[3] << 8) | s_buf[4]); /* 总条数      */
    rn_hist_cnt   = s_buf[5];                              /* 本包条数    */

    for (k = 0; k < rn_hist_cnt; k++) {
        rn_hist_ts[k]  = ((uint32_t)s_buf[off]     << 24)
                       | ((uint32_t)s_buf[off + 1] << 16)
                       | ((uint32_t)s_buf[off + 2] << 8)
                       |  (uint32_t)s_buf[off + 3];
        rn_hist_val[k] = (uint16_t)((s_buf[off + 4] << 8) | s_buf[off + 5]);
        rn_hist_st[k]  = s_buf[off + 6];
        off = (uint8_t)(off + HIST_REC);
    }
}

/* ---------------------------------------------------------------------------
 * apply_event —— 解析事件帧（0x81 就绪 / 0x82 导出完成 / 0x83 震动）
 *   入参：无（帧在 s_buf 里）
 *   返回：无
 *   说明：事件只置标志位，不做业务动作，由调用方在主循环里处理并清零
 * ------------------------------------------------------------------------- */
static void apply_event(void)
{
    uint8_t        cmd = s_buf[1];      /* 事件命令码                  */
    const uint8_t *d   = &s_buf[4];     /* DATA 区首地址                */

    if (cmd == 0x81) {
        rn_ready = 1;                   /* 设备就绪（仅 USB/BLE 通道）  */

    } else if (cmd == 0x82 && s_buf[3] >= 4) {
        rn_export_sent = (uint16_t)((d[0] << 8) | d[1]);    /* 已发条数 */
        rn_hist_total  = (uint16_t)((d[2] << 8) | d[3]);    /* 总条数   */
        rn_export_done = 1;

    } else if (cmd == 0x83) {
        /* 空通知：只表示"检测到一次震动"，不带轴/拍数。
         * 需先用 rn_build_vib_ctrl() 把 D1 打开（上电默认关），
         * 且三通道都会发（含 UART）。重复触发时标志保持 1，不会丢计数。 */
        rn_vib = 1;
    }
}

/* ---------------------------------------------------------------------------
 * feed_one —— 喂入一个字节，推进状态机
 *   入参：b = 刚从串口收到的 1 个字节
 *   返回：无
 *   说明：这是整个库的核心。st_head 阶段丢弃帧外字节；拼满一帧后校验，
 *         通过则按"事件帧 / 0x90 数据帧 / 普通应答帧"分派解析
 * ------------------------------------------------------------------------- */
static void feed_one(uint8_t b)
{
    switch (s_state) {

    case ST_HEAD:
        if (b == 0xAA) {                /* 帧头命中，开始拼帧           */
            s_pos = 0;
            s_buf[s_pos++] = b;
            s_state = ST_HDR;
        }
        /* 帧外字节直接丢弃 */
        break;

    case ST_HDR:                        /* 连收 CMD、STATUS、LEN 三个字节 */
        s_buf[s_pos++] = b;
        if (s_pos < 4) {
            break;                      /* 还差 LEN                     */
        }
        /* ---- 0x90 数据帧分流：第 2 字节是包序（01 起）不是 STATUS，
         * 第 3 字节是总条数高字节（总条数 ≤168 只可能 00/01）---- */
        if (s_buf[1] == 0x90 &&
            s_buf[2] >= 0x01 && s_buf[2] <= 0x3F &&
            s_buf[3] <= 0x01) {
            s_state = H_GT_L;           /* 包序/总H 已收，接着收总条数低字节 */
        } else {
            s_len = s_buf[3];
            if (s_len > 32) {           /* 协议规定 DATA 最长 32 字节    */
                rn_bad_frames++;
                s_state = ST_HEAD;
            } else {
                s_total = (uint8_t)(5u + s_len);
                s_state = ST_DATA;
            }
        }
        break;

    case ST_DATA:                       /* 从 DATA 一直收到 CHK          */
        s_buf[s_pos++] = b;
        if (s_pos == s_total) {         /* CHK 收完，整帧到手            */
            if (chk_ok()) {
                rn_rx_frames++;
                if (s_buf[1] == 0x81 || s_buf[1] == 0x82 || s_buf[1] == 0x83) {
                    apply_event();
                } else {
                    apply_frame();
                }
            } else {
                rn_bad_frames++;
            }
            s_state = ST_HEAD;
        }
        break;

    /* ---- 0x90 数据帧专用：AA 90 pkg 总H 总L cnt LEN 记录.. CHK ---- */
    case H_GT_L:
        s_buf[s_pos++] = b;             /* 总条数低字节                 */
        s_state = H_CNT;
        break;

    case H_CNT:
        s_buf[s_pos++] = b;             /* 本包条数 1~5                 */
        if (b < 1 || b > 5) {
            rn_bad_frames++;
            s_state = ST_HEAD;
        } else {
            s_state = H_LEN;
        }
        break;

    case H_LEN:
        s_buf[s_pos++] = b;             /* 记录区字节数 = 7×条数        */
        if (b != (uint8_t)(HIST_REC * s_buf[5])) {
            rn_bad_frames++;
            s_state = ST_HEAD;
        } else {
            s_total = (uint8_t)(8u + b);    /* 6 头 + 记录区 + CHK      */
            s_state = (b > 0) ? H_DATA : H_CHK;
        }
        break;

    case H_DATA:
        s_buf[s_pos++] = b;
        if (s_pos == (uint8_t)(s_total - 1)) {  /* 记录区收完，还差 CHK */
            s_state = H_CHK;
        }
        break;

    case H_CHK:
        s_buf[s_pos++] = b;             /* 校验字节                     */
        if (chk_ok()) {
            rn_rx_frames++;
            apply_hist();
        } else {
            rn_bad_frames++;
        }
        s_state = ST_HEAD;
        break;

    default:                            /* 异常状态自愈，重新找帧头     */
        s_state = ST_HEAD;
        break;
    }
}

/* ============================================================================
 * 三、对外接口：接收解析
 * ========================================================================== */

/* ---------------------------------------------------------------------------
 * rn_parse —— 解析串口收到的数据（对外唯一的解析入口）
 *   入参：buf = 收到的字节缓冲区；n = 字节数（1~65535）
 *   返回：无。解析结果直接更新到 rn_ 开头的全局变量
 *   用法：逐字节中断里 rn_parse(&byte, 1)；DMA/批量里 rn_parse(buf, len)
 *   特点：粘包、拆包、夹杂垃圾字节都能正确处理，调用方无需自己拼帧
 * ------------------------------------------------------------------------- */
void rn_parse(const uint8_t *buf, uint16_t n)
{
    uint16_t i;

    if (!buf) {
        return;
    }
    for (i = 0; i < n; i++) {
        feed_one(buf[i]);
    }
}

/* ============================================================================
 * 四、对外接口：发送组帧
 * ========================================================================== */

/* ---------------------------------------------------------------------------
 * rn_build —— 通用组帧（所有 rn_build_xxx 的最终出口）
 *   入参：cmd  = 命令码（0x86~0x96）
 *         data = DATA 区内容，可为 NULL（此时 len 必须为 0）
 *         len  = DATA 字节数，0~32
 *   返回：帧总长度（5+len），调用方写 rn_tx[0..返回值-1] 即可；
 *         len > 32 时返回 0 表示不组帧
 *   组帧：AA | cmd | 00(STATUS 固定 0) | len | data... | CHK
 * ------------------------------------------------------------------------- */
uint8_t rn_build(uint8_t cmd, const uint8_t *data, uint8_t len)
{
    uint8_t i;
    uint8_t sum = 0;

    if (len > 32) {
        return 0;                       /* 超长直接拒绝                  */
    }
    rn_tx[0] = 0xAA;                    /* 帧头                          */
    rn_tx[1] = cmd;                     /* 命令码                        */
    rn_tx[2] = 0x00;                    /* 下行 STATUS 固定 00           */
    rn_tx[3] = len;                     /* DATA 长度                     */

    if (len > 0 && data) {
        memcpy(&rn_tx[4], data, len);
    }
    for (i = 1; i <= (uint8_t)(3u + len); i++) {    /* 从 CMD 累到 DATA 末字节 */
        sum = (uint8_t)(sum + rn_tx[i]);
    }
    rn_tx[4 + len] = (uint8_t)(0x100u - sum);       /* CHK                   */
    return (uint8_t)(5u + len);
}

/* ---------------------------------------------------------------------------
 * build5 —— 内部小工具：组"5 字节全 0 DATA"的查询帧
 *   入参：cmd = 查询命令码
 *   返回：帧长度（固定 10）
 *   说明：本库的查询类命令（0x86/0x87/0x8A/0x8E/0x92/0x93/0x90）沿用这种
 *         5 字节占位格式，固件不校验查询命令的 DATA，等效于空帧
 * ------------------------------------------------------------------------- */
static uint8_t build5(uint8_t cmd)
{
    const uint8_t z[5] = {0, 0, 0, 0, 0};
    return rn_build(cmd, z, 5);
}

/* ---- 查询类：均无参数，返回值 = 帧长度 ---- */

uint8_t rn_build_read_radon(void)     { return build5(0x86); }  /* 读氡气浓度   */
uint8_t rn_build_read_status(void)    { return build5(0x87); }  /* 读工装状态   */
uint8_t rn_build_read_threshold(void) { return build5(0x8A); }  /* 读预警/报警阈值 */
uint8_t rn_build_read_time(void)      { return build5(0x8E); }  /* 读设备时间   */
uint8_t rn_build_read_accel(void)     { return build5(0x92); }  /* 读三轴姿态   */
uint8_t rn_build_read_temp_hum(void)  { return build5(0x93); }  /* 读温湿度     */
uint8_t rn_build_export_history(void) { return build5(0x90); }  /* 导出全部历史 */

/* rn_build_read_ble_name —— 读蓝牙名（0x8B 空帧即读） */
uint8_t rn_build_read_ble_name(void)  { return rn_build(0x8B, 0, 0); }

/* ---------------------------------------------------------------------------
 * rn_build_set_threshold —— 0x89 写预警/报警阈值
 *   入参：warn  = 预警阈值 Bq/m³
 *         alarm = 报警阈值 Bq/m³（固件会保证不低于预警值）
 *   返回：帧长度；两值均须 ≤60000（超出固件回 01 参数非法）
 *   说明：阈值写入设备 Flash，掉电保存，不必每次上电重发
 * ------------------------------------------------------------------------- */
uint8_t rn_build_set_threshold(uint16_t warn, uint16_t alarm)
{
    uint8_t d[5];

    d[0] = (uint8_t)(warn >> 8);
    d[1] = (uint8_t)warn;
    d[2] = (uint8_t)(alarm >> 8);
    d[3] = (uint8_t)alarm;
    d[4] = 0x00;
    return rn_build(0x89, d, 5);
}

/* ---------------------------------------------------------------------------
 * rn_build_sync_time —— 0x8D 校时
 *   入参：unix_sec = 当前 Unix 时间戳（秒）
 *   返回：帧长度
 *   说明：设备时间为软件 RTC，掉电不保存，每次上电都要重新校时；
 *         未校时设备不累计历史记录
 * ------------------------------------------------------------------------- */
uint8_t rn_build_sync_time(uint32_t unix_sec)
{
    uint8_t d[5];

    d[0] = (uint8_t)(unix_sec >> 24);
    d[1] = (uint8_t)(unix_sec >> 16);
    d[2] = (uint8_t)(unix_sec >> 8);
    d[3] = (uint8_t)unix_sec;
    d[4] = 0x00;
    return rn_build(0x8D, d, 5);
}

/* ---------------------------------------------------------------------------
 * rn_build_write_ble_name —— 0x8B 写蓝牙名
 *   入参：name = 名字字符串
 *   返回：帧长度；参数非法时返回 0（不组帧）
 *   约束：1~18 字节、只能是可打印 ASCII（0x20~0x7E），中文不支持；
 *         DATA 就是名字本身，不带任何前缀标志
 *   说明：写成功后设备会断开 BLE 并重新广播（约 0.5s），串口/USB 不受影响
 * ------------------------------------------------------------------------- */
uint8_t rn_build_write_ble_name(const char *name)
{
    uint8_t n, i;

    if (!name) {
        return 0;
    }
    n = (uint8_t)strlen(name);
    if (n < 1 || n > 18) {
        return 0;                       /* 长度限 1~18                   */
    }
    for (i = 0; i < n; i++) {           /* 必须可打印 ASCII              */
        if (name[i] < 0x20 || name[i] > 0x7E) {
            return 0;
        }
    }
    return rn_build(0x8B, (const uint8_t *)name, n);
}

/* ---------------------------------------------------------------------------
 * rn_build_set_unit —— 0x88 写显示单位
 *   入参：unit = 0 -> Bq/m³；1 -> pCi/L
 *   返回：帧长度；unit 非 0/1 时返回 0
 *   说明：只影响工装屏幕显示单位，串口上报的数值单位始终是 Bq/m³
 * ------------------------------------------------------------------------- */
uint8_t rn_build_set_unit(uint8_t unit)
{
    uint8_t d[1];

    if (unit > 1) {
        return 0;
    }
    d[0] = unit;
    return rn_build(0x88, d, 1);
}

/* ---------------------------------------------------------------------------
 * rn_build_ble_switch —— 0x95 蓝牙总开关
 *   入参：on = 1 打开；0 关闭
 *   返回：帧长度；on 非 0/1 时返回 0
 *   说明：关闭只是断开 BLE 并停广播，串口/USB 通讯不受影响；
 *         应答会回带执行后的状态，解析后落在 rn_ble_on
 * ------------------------------------------------------------------------- */
uint8_t rn_build_ble_switch(uint8_t on)
{
    uint8_t d[1];

    if (on > 1) {
        return 0;
    }
    d[0] = on;
    return rn_build(0x95, d, 1);
}

/* ---------------------------------------------------------------------------
 * rn_build_ble_toggle —— 0x95 蓝牙切换（空帧，等效长按按键）
 *   入参：无
 *   返回：帧长度
 * ------------------------------------------------------------------------- */
uint8_t rn_build_ble_toggle(void)
{
    return rn_build(0x95, 0, 0);
}

/* ---------------------------------------------------------------------------
 * rn_build_vib_ctrl —— 0x96 震动上报双开关
 *   入参：to_mod  = D0：1=向氡模组发作废帧（让模组知道"刚才有震动"），默认开
 *         to_host = D1：1=向外部发 0x83 震动事件（本机要收事件必须置 1），默认关
 *   返回：帧长度；任一参数非 0/1 时返回 0
 *   说明：这是 RAM 状态，掉电恢复默认 1/0，**每次上电都要重新下发**；
 *         应答会回显两字节，解析后落在 rn_vib_to_mod / rn_vib_to_host
 * ------------------------------------------------------------------------- */
uint8_t rn_build_vib_ctrl(uint8_t to_mod, uint8_t to_host)
{
    uint8_t d[2];

    if (to_mod > 1 || to_host > 1) {
        return 0;                       /* 两字节只能是 0 或 1           */
    }
    d[0] = to_mod;
    d[1] = to_host;
    return rn_build(0x96, d, 2);
}
