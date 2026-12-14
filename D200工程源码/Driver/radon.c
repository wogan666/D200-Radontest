/********************************** (C) COPYRIGHT *******************************
 * File Name          : radon.c
 * Description        : 氡气模组通讯驱动（二进制 9 字节帧协议，9600-8N1）。
 *
 *  模组协议（两种帧都是 9 字节，校验 = 字节1..7 求和取反加一）：
 *
 *  1) 主动上传帧（模组每 1s 发一帧，上电默认问答模式、20s 无命令后自动切本模式）：
 *     FF 3B 18 [小数位] [浓度1高] [浓度1低] [浓度2高] [浓度2低] [校验]
 *              │        └── 4h 滚动平均 ──┘  └── 24h 滚动平均 ──┘
 *              └ 0=1 / 1=0.1 / 2=0.01 的分辨率
 *     0x3B=氡气，0x18=Bq/m3
 *
 *  2) 问答帧 0x86 应答（本机发 FF 01 86 00x5 79 查询后模组回）：
 *     FF 86 [浓度1高] [浓度1低] [浓度2高] [浓度2低] [预留] [工作状态] [校验]
 *     [7] 工作状态：0 模组正常 / 1 供电电源干扰大 / 2 模块检测电路故障 /
 *                   3 正在进行检测电路诊断（模组新协议，原为预留字节）。
 *     帧长与校验（字节 1..7 求和取反加一）均未变，状态字节参与校验。
 *     （应答帧不带小数位，沿用最近一次主动帧里的小数位，默认 0）
 *
 *  解析器为逐字节状态机，可在 UART 中断上下文调用：
 *    找帧头 0xFF -> 认命令字节(0x86/0x3B) -> 收满 9 字节 -> 验校验 -> 更新数据
 *  校验失败的帧整帧丢弃，等待下一个 0xFF 重新同步（最坏损失 1 秒的一帧）。
 *
 *  接收策略：不发任何命令，模组上电 20s 后自动进主动上传模式（1s 一帧）。
 *  需要主动查询时（如多传感器轮询），用 radon_poll_frame() 生成查询帧发出，
 *  应答帧同样会被本解析器接收，无需区分处理。
 *  工作状态只在 0x86 应答帧里更新（0x3B 主动帧 9 字节全占满、无状态位）；
 *  固件每 1s 发一次查询帧，模组稳定工作在问答模式，状态因此持续刷新。
 *
 *  单位：浓度统一以 Bq/m3 保存；显示时 UI 按 1 pCi/L = 37 Bq/m3 换算。
 *
 *  用法：
 *    radon_init();                        // 上电清状态
 *    radon_feed(buf, len);                // UART 接收中断里调用
 *    radon_range(RADON_RANGE_4H);         // 取 4h / 24h 平均浓度 Bq/m3
 *    radon_mod_status();                  // 取最近一帧模组工作状态
 *******************************************************************************/

#include "radon.h"
#include <string.h>

#define RADON_FRAME_LEN         9       /* 帧固定长度 */
#define RADON_HEAD              0xFF    /* 起始字节 */
#define RADON_TYPE              0x01    /* 类别字节（工装->模组出帧固定 01） */
#define RADON_CMD_RESP          0x86    /* 问答模式应答 */
#define RADON_CMD_AUTO          0x3B    /* 主动上传帧的气体名称(氡气) */
#define RADON_MAX_DECIMALS      2       /* 协议最多 2 位小数 */
#define RADON_RAW_INVALID       0xFFFF  /* 协议规定的"该窗口暂无数据"标记 */

/* 工装 -> 模组出帧共两种，组装集中在下面 radon_poll_frame() 与
 * radon_vib_frame()。模组侧协议修改/统一时，只需改：
 *   1) 本宏区（RADON_HEAD / RADON_TYPE / RADON_CMD_VIB）
 *   2) radon_poll_frame() / radon_vib_frame() 两个组装函数
 *   3) radon.h 顶部的帧格式注释
 * 收帧方向（0x86/0x3B）不在本次统一范围内。 */

/* 解析状态机 */
static uint8_t  s_buf[RADON_FRAME_LEN];     /* 收帧缓冲 */
static uint8_t  s_idx;                      /* 已收字节数（0=在找帧头） */

/* 采集结果 */
static uint16_t s_raw4h;                    /* 4h 滚动平均原始值 */
static uint16_t s_raw24h;                   /* 24h 滚动平均原始值 */
static uint8_t  s_valid4h;                  /* 4h 窗口数据有效（未收到 0xFFFF 无效标记） */
static uint8_t  s_valid24h;                 /* 24h 窗口数据有效 */
static uint8_t  s_decimals;                 /* 分辨率：0=1 / 1=0.1 / 2=0.01 */
static uint8_t  s_have;                     /* 收到过有效帧 */

/* 模组工作状态：取自 0x86 应答帧 [7]，只在 RAM 保存、不写历史记录。
 * 上电后尚未收到 0x86 帧时为 RADON_MOD_ST_UNKNOWN(0xFF)；主动上传帧不改它。
 * 只做字面保存，不替模组判断状态合法性，异常值原样透传给上位机。 */
static uint8_t  s_mod_status = RADON_MOD_ST_UNKNOWN;

/* 诊断量 */
static volatile uint32_t s_rx_bytes;        /* 喂入的总字节数 */
static volatile uint32_t s_frames;          /* 校验通过的帧数 */
static volatile uint32_t s_bad_frames;      /* 校验失败被丢弃的帧数 */

/* 震动异常上报（工装 -> 模组，见 radon_vib_frame 注释） */
#define RADON_CMD_VIB       0xB1    /* 震动作废帧命令字（模组侧协议定稿） */
#define RADON_VIB_MIN_POLLS 2       /* 最小上报间隔：2 × 500ms = 1s（对齐模组 1s 计数周期） */

static uint8_t  s_vib_pend;                    /* 有抖动待上报 */
static uint8_t  s_vib_wait = RADON_VIB_MIN_POLLS;  /* 距上次上报的轮询拍数（满值=首帧可立即发） */
static uint8_t  s_vib_cnt;                     /* 窗口内抖动拍数（饱和 255） */
static uint8_t  s_vib_mask;                    /* 窗口内触发轴掩码 */
static uint8_t  s_vib_last_mask;               /* 最近一帧发出去的掩码（供 0x94 D0=6 观测） */
static uint8_t  s_vib_last_cnt;                /* 最近一帧发出去的拍数 */
static uint16_t s_vib_total;                   /* 上电以来发给模组的作废帧总数（回绕） */

/* ------------------------------------------------------------------
 * 校验：字节 1..7 求和，取反加一（等价于 0x100 - sum 的低字节）
 * ------------------------------------------------------------------ */
static uint8_t frame_checksum(const uint8_t *f)
{
    uint8_t sum = 0;
    uint8_t i;

    for(i = 1; i <= 7; i++)
    {
        sum = (uint8_t)(sum + f[i]);
    }
    return (uint8_t)((uint8_t)(~sum) + 1u);
}

/* 分辨率系数 */
static float radon_resolution(void)
{
    static const float res[3] = { 1.0f, 0.1f, 0.01f };

    return res[s_decimals];
}

/* ------------------------------------------------------------------
 * 一帧收满且校验通过：按命令字节分两种布局提取数值
 * ------------------------------------------------------------------ */
static void frame_apply(void)
{
    uint16_t raw4h, raw24h;

    if(s_buf[1] == RADON_CMD_AUTO)
    {
        /* FF 3B 18 [小数位] [c1h] [c1l] [c2h] [c2l] [chk]：
         * 主动帧无状态位，s_mod_status 保持最近一次 0x86 应答的值 */
        s_decimals = (s_buf[3] > RADON_MAX_DECIMALS) ? 0 : s_buf[3];
        raw4h  = (uint16_t)(((uint16_t)s_buf[4] << 8) | s_buf[5]);
        raw24h = (uint16_t)(((uint16_t)s_buf[6] << 8) | s_buf[7]);
    }
    else    /* RADON_CMD_RESP */
    {
        /* FF 86 [c1h] [c1l] [c2h] [c2l] [rsv] [工作状态] [chk]，不带小数位 */
        raw4h  = (uint16_t)(((uint16_t)s_buf[2] << 8) | s_buf[3]);
        raw24h = (uint16_t)(((uint16_t)s_buf[4] << 8) | s_buf[5]);
        s_mod_status = s_buf[7];           /* 模组工作状态，0/1/2/3；原预留字节 */
    }

    s_raw4h  = raw4h;
    s_raw24h = raw24h;
    /* 0xFFFF = 协议约定的"该窗口暂无有效值"标记，不是真实浓度。
     * 本驱动不猜模组为什么给这个值（窗口未填满 / 内部未就绪 / 自检中），
     * 只做字面判断：等于 0xFFFF 就置无效，否则 0xFFFF x 0.1 会变成
     * 6553.5 Bq/m3 显示出来并写进历史记录。 */
    s_valid4h  = (raw4h  != RADON_RAW_INVALID) ? 1 : 0;
    s_valid24h = (raw24h != RADON_RAW_INVALID) ? 1 : 0;
    s_have   = 1;
    s_frames++;
}

/* ------------------------------------------------------------------
 * 逐字节状态机（在 UART 接收中断里调用）
 * ------------------------------------------------------------------ */
void radon_feed(const uint8_t *data, uint16_t len)
{
    while(len--)
    {
        uint8_t b = *data++;
        s_rx_bytes++;

        if(s_idx == 0)                          /* 状态0：找帧头 */
        {
            if(b == RADON_HEAD)
            {
                s_buf[s_idx++] = b;
            }
        }
        else if(s_idx == 1)                     /* 状态1：认命令字节 */
        {
            if(b == RADON_CMD_RESP || b == RADON_CMD_AUTO)
            {
                s_buf[s_idx++] = b;
            }
            else if(b == RADON_HEAD)
            {
                /* 连续 0xFF：视为新帧头，停留等待命令字节 */
            }
            else
            {
                s_idx = 0;                      /* 假帧头，重新找 */
            }
        }
        else                                    /* 状态2：收数据直到满 9 字节 */
        {
            s_buf[s_idx++] = b;

            if(s_idx >= RADON_FRAME_LEN)
            {
                if(frame_checksum(s_buf) == s_buf[8])
                {
                    frame_apply();
                }
                else
                {
                    s_bad_frames++;             /* 校验不过，整帧丢弃 */
                }
                s_idx = 0;                      /* 回到找帧头状态 */
            }
        }
    }
}

/* ------------------------------------------------------------------
 * 对外接口
 * ------------------------------------------------------------------ */
void radon_init(void)
{
    s_idx = 0;
    s_raw4h = 0;
    s_raw24h = 0;
    s_valid4h = 0;
    s_valid24h = 0;
    s_decimals = 0;
    s_have = 0;
    s_mod_status = RADON_MOD_ST_UNKNOWN;
    s_rx_bytes = 0;
    s_frames = 0;
    s_bad_frames = 0;

    /* 震动上报窗口复位（首帧不受限速约束） */
    s_vib_pend = 0;
    s_vib_wait = RADON_VIB_MIN_POLLS;
    s_vib_cnt  = 0;
    s_vib_mask = 0;
}

/* 组装问答查询帧 FF 01 86 00 00 00 00 00 79（9 字节）写入 out：CHK 由
 * frame_checksum 对字节 1..7 求和取反加一现算。peripheral.c 每 1s 发一次，
 * 模组处于问答模式时靠它保底出数；应答 0x86 帧仍由 radon_feed 接收。 */
void radon_poll_frame(uint8_t out[RADON_FRAME_LEN])
{
    /* FF 01 86 00 00 00 00 00 79：问答模式读浓度查询帧 */
    out[0] = RADON_HEAD;
    out[1] = RADON_TYPE;
    out[2] = RADON_CMD_RESP;
    out[3] = 0x00;
    out[4] = 0x00;
    out[5] = 0x00;
    out[6] = 0x00;
    out[7] = 0x00;
    out[8] = frame_checksum(out);   /* 与模组协议同一套校验（当前 = 0x79） */
}

/* ------------------------------------------------------------------
 * 震动异常上报（工装 -> 模组，UART3，与 FF 01 86 查询帧同一条链路）
 *
 * 背景：震动会让模组脉冲计数异常增大。模组侧的用法很简单——收到本帧就
 *       把**当前这一秒的脉冲计数整段丢弃**，不需要时间戳、不需要变化量。
 *
 * 帧格式（9 字节定长，模组侧协议定稿，内容固定）：
 *   FF 01 B1 00 00 00 00 00 CHK
 *   [0] FF  帧头
 *   [1] 01  类别（与查询帧同位）
 *   [2] B1  命令字：模组收到 B1 帧即作废当前计数窗口
 *   [3..7] 00  固定填 0（协议不再携带标志/掩码/拍数）
 *   [8] CHK 字节 1..7 求和取反加一（本帧内容固定，恒为 0x4E）
 *
 * 上报节奏：抖动持续期间每 1 秒一帧（9600 下 9 字节约 9.4ms），与模组 1s
 *       的计数周期对齐；抖动停止后不再发。间隔内的多次抖动合并进窗口
 *       （掩码按位或、拍数累加）——窗口内容不再进帧，仅供 0x94 D0=6/D0=7
 *       观测对账；限速保证不会连发把模组口刷爆。
 * ------------------------------------------------------------------ */

/* 喂一个抖动事件（ui 层 20Hz 检测到后调用；mask bit0=X bit1=Y bit2=Z） */
void radon_vib_event(uint8_t mask)
{
    s_vib_mask |= mask;

    if(s_vib_cnt < 255) s_vib_cnt++;
    s_vib_pend = 1;
}

/* 按当前窗口组一帧（协议定稿：帧内容固定；窗口值只用于 0x94 观测记账） */
void radon_vib_frame(uint8_t out[RADON_FRAME_LEN])
{
    out[0] = RADON_HEAD;
    out[1] = RADON_TYPE;
    out[2] = RADON_CMD_VIB;
    out[3] = 0x00;                      /* [3..7] 协议固定填 0 */
    out[4] = 0x00;
    out[5] = 0x00;
    out[6] = 0x00;
    out[7] = 0x00;
    out[8] = frame_checksum(out);       /* 内容固定，恒为 0x4E */
}

/* 轮询：该发帧时把帧组进 out 并返回 1（每 500ms 调一次）。
 * 限速规则：距上次发帧不足 RADON_VIB_MIN_POLLS 拍的抖动继续累积在窗口里
 * （掩码或、拍数累加），间隔到了合成一帧发出，避免刷爆模组口。 */
uint8_t radon_vib_poll(uint8_t out[RADON_FRAME_LEN])
{
    /* 每拍先推进计时（饱和在阈值上），再判断是否可以发 */
    if(s_vib_wait < RADON_VIB_MIN_POLLS) s_vib_wait++;

    if(!s_vib_pend) return 0;                       /* 窗口空，无需发 */
    if(s_vib_wait < RADON_VIB_MIN_POLLS) return 0;  /* 冷却中：继续攒窗口 */

    radon_vib_frame(out);

    s_vib_last_mask = s_vib_mask;       /* 留存窗口内容，供 0x94 D0=6 查询观测 */
    s_vib_last_cnt  = s_vib_cnt;
    if(s_vib_total < 65535u) s_vib_total++;

    s_vib_pend = 0;                     /* 窗口清零，下一轮重新累积 */
    s_vib_wait = 0;
    s_vib_cnt  = 0;
    s_vib_mask = 0;
    return 1;
}

/* 取最近一帧发给模组的窗口值（掩码 / 拍数）和累计帧数。
 * 0x94 D0=6 调试查询用；任一指针可为 NULL 表示不取该项。 */
void radon_vib_last(uint8_t *mask, uint8_t *cnt, uint16_t *total)
{
    if(mask  != NULL) *mask  = s_vib_last_mask;
    if(cnt   != NULL) *cnt   = s_vib_last_cnt;
    if(total != NULL) *total = s_vib_total;
}

/* 原始值 x 分辨率 -> Bq/m3；该窗口无有效数据时返回 0 */
float radon_range(uint8_t range)
{
    uint16_t raw;

    if(range == RADON_RANGE_24H)
    {
        if(!s_valid24h)
        {
            return 0.0f;
        }
        raw = s_raw24h;
    }
    else
    {
        if(!s_valid4h)
        {
            return 0.0f;
        }
        raw = s_raw4h;
    }

    return (float)raw * radon_resolution();
}

/* 指定窗口是否有有效数据：既要有过帧，也要该窗口不是 0xFFFF 无效标记 */
uint8_t radon_range_valid(uint8_t range)
{
    if(!s_have)
    {
        return 0;
    }
    return (range == RADON_RANGE_24H) ? s_valid24h : s_valid4h;
}

/* 是否已收到有效帧且 4H / 24H 任一窗口有效（非 0xFFFF）：是返回 1，否则 0；
 * 与 radon_range_valid 判指定窗口不同，本函数是"任意一种数据可用"。 */
uint8_t radon_valid(void)
{
    return (uint8_t)(s_have && (s_valid4h || s_valid24h));
}

/* 取最近一帧 4H 窗口浓度（Bq/m³）= 原始值×分辨率（小数位 0/1/2→1/0.1/0.01）；
 * 窗口为 0xFFFF 无效或未收到帧时返回 0。 */
float radon_bq(void)
{
    return radon_range(RADON_RANGE_4H);
}

/* 当前分辨率（0/1/2 位小数），供上行协议还原真实值 */
uint8_t radon_decimals(void)
{
    return s_decimals;
}

/* 返回最近一帧 0x86 应答里的模组工作状态：0 正常 / 1 供电电源干扰大 /
 * 2 模块检测电路故障 / 3 正在进行检测电路诊断；上电后尚未收到 0x86 帧时
 * 返回 RADON_MOD_ST_UNKNOWN(0xFF)。只存 RAM，0x86 上行应答与 0x94 D0=1 取此值。 */
uint8_t radon_mod_status(void)
{
    return s_mod_status;
}

/* 返回喂入 radon_feed 的累计字节数（诊断量，UART 中断逐字节累加）：
 * 只涨字节不涨帧 = 波特率/协议不匹配。 */
uint32_t radon_rx_bytes(void)
{
    return s_rx_bytes;
}

/* 返回上电以来校验通过并采纳的帧数（9 字节收满且 CHK 正确才计），
 * 0x3B 主动帧与 0x86 应答帧都计入；诊断量。 */
uint32_t radon_frames(void)
{
    return s_frames;
}

/* 返回上电以来校验失败被整帧丢弃的帧数（诊断量）：丢帧后复位状态机等下一个
 * 0xFF 重新同步；持续增长 = 线路干扰或波特率漂移。 */
uint32_t radon_bad_frames(void)
{
    return s_bad_frames;
}
