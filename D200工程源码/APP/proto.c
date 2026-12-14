/********************************** (C) COPYRIGHT *******************************
 * File Name          : proto.c
 * Description        : 上位机通讯协议实现：下行帧解析 + 命令处理 + 应答分发。
 *
 *  数据流：
 *    上位机帧  USB EP1 OUT / BLE 写回调 / 调试串口 ---> proto_feed(port, ...)
 *                  状态机找 0xAA -> CMD -> STATUS -> LEN -> DATA -> 验校验
 *                       -> handle() 执行命令
 *                       -> proto_build_resp() 组应答
 *                       -> gw_send_host() 入对应口发送队列
 *                  （调用方随后置发送事件，主循环 peek/send/drop 发出）
 *
 *  本模块不直接发送、不碰硬件，只操作 gw_tx_ring 队列和本地数据仓库。
 *******************************************************************************/

#include <string.h>
#include "proto.h"
#include "gateway.h"
#include "radon.h"
#include "ui.h"
#include "history.h"
#include "soft_rtc.h"
#include "ble_name.h"
#include "threshold.h"
#include "peripheral.h"
#include "uart_port.h"

/* ------------------------------------------------------------------
 * 内部状态
 * ------------------------------------------------------------------ */

/* 下行帧解析状态机（每个喂入口各一份，互不干扰）
 *   USB / BLE / 调试串口可能同时在下发命令，共用一份状态机会把彼此的
 *   半个帧拼到一起，导致随机丢命令——所以按 port 分开存。
 * 帧结构: AA CMD STATUS LEN DATA(LEN 字节) CHK
 *   下行 STATUS 固定 0x00（固件忽略其值，但参与校验）。
 *   LEN=0 时无 DATA 区，直接进校验状态。 */
#define PS_HEAD     0       /* 找 0xAA */
#define PS_CMD      1       /* 收 CMD */
#define PS_STAT     2       /* 收 STATUS（忽略值） */
#define PS_LEN      3       /* 收 LEN，检查上限 */
#define PS_DATA     4       /* 收 LEN 字节 DATA */
#define PS_CHK      5       /* 收 CHK 并验证 */

static uint8_t  s_state[PROTO_PORT_COUNT];
static uint8_t  s_buf[PROTO_PORT_COUNT][PROTO_FRAME_MAX];
static uint8_t  s_idx[PROTO_PORT_COUNT];        /* 已收 DATA 字节数 */

static volatile uint32_t s_frames;
static volatile uint32_t s_bad;

/* 报警阈值存 Driver/threshold.c（Data-Flash 0x73000 掉电保存），
 * 本文件只经 proto_warn_get / proto_alarm_get / proto_threshold_set 访问 */

/* 流式导出会话（0x90）：一条命令启动，之后由 proto_export_pump()
 * 在发送队列排空时逐块投递，直到 s_exp_next 追上 s_exp_end。 */
static uint8_t  s_exp_active;       /* 1 = 导出进行中 */
static uint8_t  s_exp_port;         /* 发起来源口（数据只回这个口） */
static uint16_t s_exp_next;         /* 下一条要推的记录序号 */
static uint16_t s_exp_end;          /* 结束序号（不含） */
static uint16_t s_exp_sent;         /* 已推送条数 */

/* 队列里至少要留这么多空位才投递下一块，避免撑爆 gw_tx_ring。
 * 单块最大 37 字节（5 条），96 留了两块多的余量。 */
#define EXP_QUEUE_MARGIN    96

/* 震动上报双开关（0x96，RAM 易失）：两个方向独立，上电默认值不同。
 *   s_vib_to_mod : D0 = 1 允许向氡模组发作废帧（默认 1，保持产品既有行为）
 *   s_vib_to_host: D1 = 1 允许向工装三口发 0x83 事件（默认 0，二次开发按需开启） */
static uint8_t  s_vib_to_mod;
static uint8_t  s_vib_to_host;

/* ------------------------------------------------------------------
 * 工具
 * ------------------------------------------------------------------ */

/* 校验：字节 1..(total-2) 求和，取反加一（低字节）。
 * 规则统一："帧头之后、CHK 之前"的所有字节求和取反加一，
 * 即覆盖 CMD + STATUS + LEN + 全部 DATA。 */
static uint8_t chk_range(const uint8_t *f, uint16_t total)
{
    uint8_t sum = 0;
    uint16_t i;

    for(i = 1; i < (uint16_t)(total - 1); i++)
    {
        sum = (uint8_t)(sum + f[i]);
    }
    return (uint8_t)((uint8_t)(~sum) + 1u);
}

/* 组应答帧: AA CMD STATUS LEN DATA CHK，返回帧总字节数 */
uint16_t proto_build_resp(uint8_t cmd, uint8_t st,
                          const uint8_t *data, uint8_t len, uint8_t *out)
{
    uint16_t total = PROTO_FRAME_SIZE(len);

    out[0] = PROTO_FRAME_HEAD;
    out[1] = cmd;
    out[2] = st;
    out[3] = len;
    if(len && data != NULL)
    {
        memcpy(&out[4], data, len);
    }
    out[4 + len] = chk_range(out, total);

    return total;
}

/* ------------------------------------------------------------------
 * 阈值（存 Driver/threshold.c：DataFlash 0x73000，掉电保存）
 * ------------------------------------------------------------------ */
float proto_warn_get(void)
{
    return threshold_warn_get();
}

/* 返回报警阈值（单位 Bq/m3），UI 变色分级用它判 >= 报警（红）。
 * 上电由 threshold_init 从 Flash 恢复，无有效记录回落默认 400。 */
float proto_alarm_get(void)
{
    return threshold_alarm_get();
}

/* 设置预警/报警阈值（Bq/m3），供 0x89 写阈值命令调用；
 * 钳位与落 Flash 在 threshold_set 内部完成，掉电保存。 */
void proto_threshold_set(float warn, float alarm)
{
    (void)threshold_set(warn, alarm);
}

/* ------------------------------------------------------------------
 * 应答发送：入指定口的队列（调用方负责置发送事件）
 * ------------------------------------------------------------------ */

/* 十进制写入字符缓冲区（负数带 '-'），返回写入字节数。0x94 文本应答用 */
static uint8_t dbg_dec(char *p, int16_t v)
{
    uint8_t  n = 0;
    uint16_t u;
    char     tmp[6];
    uint8_t  t = 0;

    if(v < 0)
    {
        p[n++] = '-';
        u = (uint16_t)(-v);
    }
    else
    {
        u = (uint16_t)v;
    }

    do
    {
        tmp[t++] = (char)('0' + (u % 10));
        u /= 10;
    } while(u && t < sizeof(tmp));

    while(t) p[n++] = tmp[--t];

    return n;
}

/* 无符号 32 位十进制写入（0x94 D0=1 诊断计数用，字节数会超过 int16 范围） */
static uint8_t dbg_u32(char *p, uint32_t v)
{
    uint8_t n = 0;
    char    tmp[10];
    uint8_t t = 0;

    do
    {
        tmp[t++] = (char)('0' + (v % 10u));
        v /= 10u;
    } while(v && t < sizeof(tmp));

    while(t) p[n++] = tmp[--t];

    return n;
}

/* 端口 -> 发送目标（位掩码）/ 队列下标
 *   以前的写法是 (port == BLE) ? BLE : USB，加第三个口后会把调试口的
 *   应答错发到 USB，所以统一改成查表。 */
static uint8_t port_dst(uint8_t port)
{
    switch(port)
    {
        case PROTO_PORT_BLE: return GW_DST_BLE;
        case PROTO_PORT_DBG: return GW_DST_DBG;
        case PROTO_PORT_USB:
        default:             return GW_DST_USB;
    }
}

/* 端口 -> gw_tx_ring 发送队列下标（GW_DST_IDX_xxx），未知 port 默认回 USB 队列。
 * 与 port_dst（返回 GW_DST_xxx 位掩码）配套但别混用：本函数给队列操作/流控用，那个给 gw_send_host 用。 */
static uint8_t port_idx(uint8_t port)
{
    switch(port)
    {
        case PROTO_PORT_BLE: return GW_DST_IDX_BLE;
        case PROTO_PORT_DBG: return GW_DST_IDX_DBG;
        case PROTO_PORT_USB:
        default:             return GW_DST_IDX_USB;
    }
}

/* 应答发送：AA CMD STATUS LEN DATA CHK，入指定口的队列（调用方置发送事件） */
static void resp_frame(uint8_t port, uint8_t cmd, uint8_t st,
                       const uint8_t *data, uint8_t len)
{
    uint8_t  f[PROTO_FRAME_MAX];
    uint16_t n = proto_build_resp(cmd, st, data, len, f);

    gw_send_host(port_dst(port), f, n);
}

/* 推一块历史数据（0x90 数据帧，APP 新格式，不走 STATUS/LEN 通用骨架）：
 *   AA 90 | 包序(1B, 01 起) | 总条数(2B 大端) | 当前包条数(1B) | LEN(=7×条数) | 记录... | CHK
 * 包序供 APP 查漏包；总条数 = 本会话记录总数，与 0x82 完成事件一致。
 * 每条记录 7 字节：时间戳 4B + 浓度×10 2B + 采样时刻模组状态 1B（0/1/2/3，FF=未知）。
 * start = 起始序号，cnt = 1..PROTO_HIST_CHUNK_MAX */
static void hist_push_block(uint8_t port, uint16_t start, uint8_t cnt)
{
    uint8_t  f[PROTO_EXP_FRAME_MAX];
    uint8_t  i;
    uint16_t total = s_exp_end;
    uint8_t  pkg   = (uint8_t)(s_exp_sent / PROTO_HIST_CHUNK_MAX + 1u);

    f[0] = PROTO_FRAME_HEAD;
    f[1] = PROTO_CMD_EXPORT_HIST;
    f[2] = pkg;
    f[3] = (uint8_t)(total >> 8);
    f[4] = (uint8_t)(total & 0xFF);
    f[5] = cnt;
    f[6] = (uint8_t)(7u * cnt);             /* LEN = 记录区字节数 */
    for(i = 0; i < cnt; i++)
    {
        hist_rec_t rec;
        uint8_t *q = &f[7 + (uint16_t)i * 7u];

        (void)history_get((uint16_t)(start + i), &rec);
        q[0] = (uint8_t)(rec.ts >> 24);
        q[1] = (uint8_t)(rec.ts >> 16);
        q[2] = (uint8_t)(rec.ts >> 8);
        q[3] = (uint8_t)(rec.ts);
        q[4] = (uint8_t)(rec.val >> 8);
        q[5] = (uint8_t)(rec.val & 0xFF);
        q[6] = rec.st;
    }
    f[7 + (uint16_t)cnt * 7u] = chk_range(f, (uint16_t)(8u + 7u * cnt));

    gw_send_host(port_dst(port), f, (uint16_t)(8u + 7u * cnt));
}

/* ------------------------------------------------------------------
 * 流式导出（0x90）
 * ------------------------------------------------------------------ */
/* 当前导出会话的来源口；无导出会话时返回 0xFF。
 * 发送侧靠它判断"要不要由我这个口来续投下一块"。 */
uint8_t proto_export_port(void)
{
    return s_exp_active ? s_exp_port : 0xFF;
}

/* 中止 0x90 流式导出：清 active 并复位 next/end/sent，之后 pump 直接返回 0。
 * 调用时机：断线、0x8C 清历史、0x90 重复下发、proto_init；静默中止，不补发 0x82 完成事件。 */
void proto_export_abort(void)
{
    s_exp_active = 0;
    s_exp_next   = 0;
    s_exp_end    = 0;
    s_exp_sent   = 0;
}

/* 0x90 流式导出逐块投递：每块最多 PROTO_HIST_CHUNK_MAX(5) 条记录，按 0x90 数据帧格式发回来源口队列。
 * 返回 1 = 本次投了数据块或 0x82 完成事件（调用方应继续发包），0 = 无会话或来源口队列余量 < EXP_QUEUE_MARGIN(96)。
 * 全推完自动发 0x82 完成事件并结束会话；由发送链路在队列排空后反复调用，队列满即等待下一轮。 */
uint8_t proto_export_pump(void)
{    uint8_t  dst;
    uint16_t remain;
    uint16_t n;
    uint16_t used;

    if(!s_exp_active)
    {
        return 0;
    }

    dst  = port_idx(s_exp_port);
    used = gw_tx_used(dst);
    if((uint16_t)((uint16_t)GW_RING_SIZE - used) < EXP_QUEUE_MARGIN)
    {
        return 0;                           /* 队列还满，等下一轮 */
    }

    remain = (uint16_t)(s_exp_end - s_exp_next);
    if(remain == 0)                         /* 全部推完 -> 发完成事件 */
    {
        uint8_t  d[4];
        uint16_t total = history_count();

        s_exp_active = 0;
        d[0] = (uint8_t)(s_exp_sent >> 8);
        d[1] = (uint8_t)(s_exp_sent & 0xFF);
        d[2] = (uint8_t)(total >> 8);
        d[3] = (uint8_t)(total & 0xFF);
        resp_frame(s_exp_port, PROTO_EVT_EXPORT_DONE, PROTO_ST_OK, d, 4);
        return 1;
    }

    n = (remain > PROTO_HIST_CHUNK_MAX) ? (uint16_t)PROTO_HIST_CHUNK_MAX : remain;
    hist_push_block(s_exp_port, s_exp_next, (uint8_t)n);

    s_exp_next = (uint16_t)(s_exp_next + n);
    s_exp_sent = (uint16_t)(s_exp_sent + n);
    return 1;
}

/* ------------------------------------------------------------------
 * 命令处理：执行命令并组应答
 * ------------------------------------------------------------------ */
static void handle(uint8_t port, uint8_t cmd, const uint8_t *d, uint8_t len)
{
    uint8_t r[8] = {0, 0, 0, 0, 0, 0, 0, 0};    /* 应答 DATA 区（最大 0x92 用 6 字节） */
    float   bq;

    switch(cmd)
    {
        /* ---- 0x86 读氡气数据 ----
         * 任一路有效 -> STATUS=00 + LEN=6：dec / 4h / 24h / 模组工作状态；
         * 两路平均都无效 -> STATUS=FF + LEN=1：只回模组工作状态。
         * 模组故障时浓度往往正好无效，此时若回空帧上位机就看不到状态，
         * 所以 STATUS=FF 也带这 1 字节（本命令是对 "FF 一律 LEN=0" 的例外）。
         * 状态来自最近一帧 0x86 模组应答 [7]，只存 RAM，不写历史记录。 */
        case PROTO_CMD_READ_DATA:
        {
            uint16_t v4h = PROTO_VAL_INVALID;
            uint16_t v24 = PROTO_VAL_INVALID;
            uint8_t  dec = (uint8_t)radon_decimals();
            uint16_t div = 1;
            uint8_t  i;
            uint8_t  mod_st = radon_mod_status();
            uint8_t  ok4  = radon_range_valid(RADON_RANGE_4H);
            uint8_t  ok24 = radon_range_valid(RADON_RANGE_24H);

            /* 小数位 -> 放大系数：0/1/2 -> 1/10/100 */
            for(i = 0; i < dec && i < 2; i++)
            {
                div = (uint16_t)(div * 10);
            }

            if(ok4)
            {
                v4h = (uint16_t)(radon_range(RADON_RANGE_4H) * div + 0.5f);
            }
            if(ok24)
            {
                v24 = (uint16_t)(radon_range(RADON_RANGE_24H) * div + 0.5f);
            }

            if(!ok4 && !ok24)
            {
                r[0] = mod_st;              /* 无浓度也要让上位机看到模组状态 */
                resp_frame(port, cmd, PROTO_ST_NO_DATA, r, 1);
            }
            else
            {
                r[0] = dec;
                r[1] = (uint8_t)(v4h >> 8);
                r[2] = (uint8_t)(v4h & 0xFF);
                r[3] = (uint8_t)(v24 >> 8);
                r[4] = (uint8_t)(v24 & 0xFF);
                r[5] = mod_st;             /* D5：模组工作状态 0/1/2/3，0xFF=未知 */
                resp_frame(port, cmd, PROTO_ST_OK, r, 6);
            }
            break;
        }

        /* ---- 0x87 读工装状态 ---- */
        case PROTO_CMD_READ_STATUS:
        {
            /* 告警等级：优先用 4H 平均，没数据退回最新瞬时值 */
            bq = radon_range_valid(RADON_RANGE_4H)
                 ? radon_range(RADON_RANGE_4H) : radon_bq();

            r[0] = ui_get_radon_unit();
            r[1] = gw_status.ble_connected;
            r[2] = gw_status.usb_configured;
            r[3] = (bq >= threshold_alarm_get()) ? 2u
                 : ((bq >= threshold_warn_get()) ? 1u : 0u);
            r[4] = 0;
            resp_frame(port, cmd, PROTO_ST_OK, r, 5);
            break;
        }

        /* ---- 0x88 写显示单位：STATUS 携带结果，DATA 回显当前单位 ---- */
        case PROTO_CMD_WRITE_UNIT:
        {
            uint8_t st;

            if(d[0] > 1)
            {
                st = PROTO_ST_BAD_PARAM;
            }
            else
            {
                ui_set_radon_unit(d[0]);    /* UI 下个刷新周期自动重画单位 */
                st = PROTO_ST_OK;
            }
            r[0] = ui_get_radon_unit();
            resp_frame(port, cmd, st, r, 1);
            break;
        }

        /* ---- 0x89 写阈值：D0D1 = 预警, D2D3 = 报警；STATUS 携带结果 ---- */
        case PROTO_CMD_WRITE_TH:
        {
            uint16_t w = (uint16_t)(((uint16_t)d[0] << 8) | d[1]);
            uint16_t a = (uint16_t)(((uint16_t)d[2] << 8) | d[3]);
            uint8_t  st;

            if(w > 60000u || a > 60000u)
            {
                st = PROTO_ST_BAD_PARAM;
            }
            else
            {
                proto_threshold_set((float)w, (float)a);
                st = PROTO_ST_OK;
            }
            r[0] = d[0];
            r[1] = d[1];
            r[2] = d[2];
            r[3] = d[3];
            resp_frame(port, cmd, st, r, 4);
            break;
        }

        /* ---- 0x8A 读阈值 ---- */
        case PROTO_CMD_READ_TH:
            r[0] = (uint8_t)((uint16_t)threshold_warn_get() >> 8);
            r[1] = (uint8_t)(uint16_t)threshold_warn_get();
            r[2] = (uint8_t)((uint16_t)threshold_alarm_get() >> 8);
            r[3] = (uint8_t)(uint16_t)threshold_alarm_get();
            resp_frame(port, cmd, PROTO_ST_OK, r, 4);
            break;

        /* ---- 0x8B 读/写蓝牙名字 ----
         * LEN=0 读名字；DATA 为 1~18 字节可打印 ASCII 时写名字并落 Flash。
         * 名字确实变了才置"待生效"标志：peripheral.c 会在成功应答发出后
         * 约 0.5s 主动断开 BLE 连接并重开广播，新名字立即生效；写同名不断连。
         * 不像名字的 0x8B 帧（含旧版读历史的全 0 数据区）一律按"命令不支持"
         * 处理，避免误触发改名。 */
        case PROTO_CMD_BLE_NAME:
        {
            const uint8_t *nm;
            uint8_t         nl;
            uint8_t         i;
            uint8_t         printable = (len > 0);

            for(i = 0; i < len && printable; i++)
            {
                printable = (d[i] >= 0x20 && d[i] <= 0x7E);
            }

            if(len == 0)                            /* 读当前名字 */
            {
                (void)ble_name_get(&nm, &nl);
                resp_frame(port, cmd, PROTO_ST_OK, nm, nl);
            }
            else if(printable)                      /* 写新名字 */
            {
                const uint8_t *old_nm;
                uint8_t        old_nl;
                uint8_t        changed;
                uint8_t        st;

                (void)ble_name_get(&old_nm, &old_nl);
                changed = (uint8_t)((old_nl != len) || (memcmp(old_nm, d, len) != 0));

                st = ble_name_set(d, len) ? PROTO_ST_BAD_PARAM : PROTO_ST_OK;

                if(st == PROTO_ST_OK && changed)
                {
                    ble_name_request_restart();     /* 名字变了才需要重新广播 */
                }
                (void)ble_name_get(&nm, &nl);
                resp_frame(port, cmd, st, nm, nl);
            }
            else                                    /* 兼容旧语义：按不支持处理 */
            {
                resp_frame(port, cmd, PROTO_ST_UNSUPPORTED, NULL, 0);
            }
            break;
        }

        /* ---- 0x8C 清空历史 ---- */
        case PROTO_CMD_CLEAR_HIST:
            proto_export_abort();               /* 数据源没了，导出必须停 */
            history_clear();
            resp_frame(port, cmd, PROTO_ST_OK, NULL, 0);
            break;

        /* ---- 0x8D 校时：D0..D3 = Unix 秒（大端） ---- */
        case PROTO_CMD_SET_TIME:
        {
            uint32_t t = ((uint32_t)d[0] << 24) | ((uint32_t)d[1] << 16) |
                         ((uint32_t)d[2] << 8)  |  (uint32_t)d[3];
            uint8_t  st;

            if(t < 1000000000u)                 /* 2001-09 之前的时间视为非法 */
            {
                st = PROTO_ST_BAD_PARAM;
            }
            else
            {
                rtc_set(t);
                st = PROTO_ST_OK;
            }
            r[0] = d[0]; r[1] = d[1]; r[2] = d[2]; r[3] = d[3];
            resp_frame(port, cmd, st, r, 4);
            break;
        }

        /* ---- 0x8E 读时间：未校时 -> STATUS=FF 空帧 ---- */
        case PROTO_CMD_GET_TIME:
        {
            uint32_t t = rtc_get();

            if(rtc_valid())
            {
                r[0] = (uint8_t)(t >> 24);
                r[1] = (uint8_t)(t >> 16);
                r[2] = (uint8_t)(t >> 8);
                r[3] = (uint8_t)(t);
                resp_frame(port, cmd, PROTO_ST_OK, r, 4);
            }
            else
            {
                resp_frame(port, cmd, PROTO_ST_NO_DATA, NULL, 0);
            }
            break;
        }

        /* ---- 0x8F 立即采样一条（调试，跳过整小时等待） ---- */
        case PROTO_CMD_SAMPLE_NOW:
        {
            uint16_t cnt;

            r[0] = (uint8_t)(history_sample_now() ? PROTO_ST_OK
                                                  : PROTO_ST_BAD_PARAM);
            cnt  = history_count();
            r[1] = (uint8_t)(cnt >> 8);
            r[2] = (uint8_t)(cnt & 0xFF);
            resp_frame(port, cmd, r[0], &r[1], 2);
            break;
        }

        /* ---- 0x90 导出全部历史：一条命令，工装自动从最旧推到最新 ----
         * 下行统一 5 字节数据区（D0..D4 保留位，忽略；兼容旧版 LEN=0 空帧）。
         * 无确认帧：有记录时命令处理即投第 1 包数据帧（包序 01），随后自动推完全部。 */
        case PROTO_CMD_EXPORT_HIST:
        {
            uint16_t total = history_count();

            proto_export_abort();               /* 重复下发即重启导出 */

            if(total == 0)                      /* 一条记录都没有 -> FF 空帧 */
            {
                resp_frame(port, cmd, PROTO_ST_NO_DATA, NULL, 0);
                break;
            }

            s_exp_active = 1;
            s_exp_port   = port;
            s_exp_next   = 0;
            s_exp_end    = total;
            s_exp_sent   = 0;
            (void)proto_export_pump();          /* 立即投第 1 个数据包 */
            break;
        }

        /* ---- 0x92 读三轴姿态：有效 -> XYZ 毫g（int16 大端）；无效 -> FF 空帧 ---- */
        case PROTO_CMD_READ_ACCEL:
        {
            int16_t ax = 0, ay = 0, az = 0;

            if(ui_get_accel(&ax, &ay, &az))
            {
                r[0] = (uint8_t)((uint16_t)ax >> 8);
                r[1] = (uint8_t)(uint16_t)ax;
                r[2] = (uint8_t)((uint16_t)ay >> 8);
                r[3] = (uint8_t)(uint16_t)ay;
                r[4] = (uint8_t)((uint16_t)az >> 8);
                r[5] = (uint8_t)(uint16_t)az;
                resp_frame(port, cmd, PROTO_ST_OK, r, 6);
            }
            else
            {
                resp_frame(port, cmd, PROTO_ST_NO_DATA, NULL, 0);
            }
            break;
        }

        /* ---- 0x93 读温湿度：有效 -> 温/湿 ×10（int16 大端）；无效 -> FF 空帧 ---- */
        case PROTO_CMD_READ_WTH:
        {
            int16_t t10 = 0, h10 = 0;

            if(ui_get_th10(&t10, &h10))
            {
                r[0] = (uint8_t)((uint16_t)t10 >> 8);
                r[1] = (uint8_t)(uint16_t)t10;
                r[2] = (uint8_t)((uint16_t)h10 >> 8);
                r[3] = (uint8_t)(uint16_t)h10;
                resp_frame(port, cmd, PROTO_ST_OK, r, 4);
            }
            else
            {
                resp_frame(port, cmd, PROTO_ST_NO_DATA, NULL, 0);
            }
            break;
        }

        /* ---- 0x94 调试：子命令由 D0 选择，应答为纯文本行（无帧头/校验）----
         *   D0=0: "X a Y b Z c\r\n"        三轴毫 g（与 0x92 同缓存）
         *   D0=1: "RX n F m B k S s\r\n"   氡模组诊断：RX=收到的总字节数
         *                                       F=校验通过的帧数
         *                                       B=校验失败丢弃的帧数
         *                                       S=最近一帧 0x86 应答的模组工作状态
         *                                         (0 正常 / 1 电源干扰大 / 2 检测电路
         *                                          故障 / 3 检测电路诊断中 / 255 未知)
         *   D0=2: "RAW ON\r\n"/"RAW OFF\r\n"  模组原始字节透传到 USB 开关
         *         （打开后 HEX 模式串口助手可直接看模组发来的原始字节）
         *   D0=3: "H n L m\r\n"            RX 引脚电平采样（50ms × 500 次）：
         *                                   n=高电平次数，m=低电平次数
         *                                   空闲线 H≈500 L≈0；线上有数据 L 明显非 0；
         *                                   L=500 全低 = 线被拉死（短路/强下拉/对方钳位）
         *   D0=5: "T t M m W w\r\n"        震动门控观测（整定阈值用）
         *   D0=6: "VIB m a n b t c\r\n"    震动上报观测（原 0x83 的查询版）：
         *                                   a=最近一帧轴掩码，b=该帧拍数，
         *                                   c=上电以来发给模组的作废帧总数
         *   D0=7: 保留未用（原震动自动上报 USB 镜像开关已废弃，
         *         震动上报统一由 0x96 双字节开关控制，0x83 事件对外上报）
         * D0=1 判读：RX=0     → 模组数据没进来（查接线 TX/RX、模组供电、波特率）
         *            RX>0 F=0 → 有字节但没解出帧（协议帧格式/校验不符，开 RAW 看原始字节）
         *            RX>0 F>0 → 解析正常（此时屏幕应有数据） */
        case PROTO_CMD_DBG_ACCEL:
        {
            char    ln[56];     /* 4 个 u32 最长各 10 位 + 标签 + CRLF，48 太紧 */
            uint8_t n = 0;
            uint8_t dst = port_dst(port);

            if(d[0] == 1)
            {
                ln[n++] = 'R';  ln[n++] = 'X';  ln[n++] = ' ';
                n += dbg_u32(&ln[n], radon_rx_bytes());
                ln[n++] = ' ';  ln[n++] = 'F';  ln[n++] = ' ';
                n += dbg_u32(&ln[n], radon_frames());
                ln[n++] = ' ';  ln[n++] = 'B';  ln[n++] = ' ';
                n += dbg_u32(&ln[n], radon_bad_frames());
                ln[n++] = ' ';  ln[n++] = 'S';  ln[n++] = ' ';
                n += dbg_u32(&ln[n], radon_mod_status());
            }
            else if(d[0] == 2)
            {
                static uint8_t s_raw_on;

                s_raw_on = !s_raw_on;
                gw_set_route(GW_SRC_UART, s_raw_on ? GW_DST_USB : GW_DST_NONE);
                if(s_raw_on) { ln[n++]='R'; ln[n++]='A'; ln[n++]='W'; ln[n++]=' '; ln[n++]='O'; ln[n++]='N'; }
                else         { ln[n++]='R'; ln[n++]='A'; ln[n++]='W'; ln[n++]=' '; ln[n++]='O'; ln[n++]='F'; ln[n++]='F'; }
            }
            else if(d[0] == 3)
            {
                /* D0=3：采样 RX 引脚电平 50ms（每 100us 一次），返回高低次数。
                 *   空闲线 → H 接近 500、L 接近 0
                 *   线上有数据 → L 明显非 0（约 30%~50%）
                 *   L=500（全低） → 线被外部拉死：短路到地、外部强下拉、
                 *                    或对方把线一直压在低电平（如未供电器件钳位）
                 * 这条命令不需要万用表，直接从芯片看引脚真实状态。 */
                uint16_t lo = 0;
                uint16_t hi = uart_port_rx_sample(100, 500, &lo);

                ln[n++] = 'H';  ln[n++] = ' ';
                n += dbg_u32(&ln[n], hi);
                ln[n++] = ' ';  ln[n++] = 'L';  ln[n++] = ' ';
                n += dbg_u32(&ln[n], lo);
            }
            else if(d[0] == 5)
            {
                /* D0=5：震动姿态门控观测（整定 UI_VIB_NET_TH_MG 用）
                 *   T = 重力估计相对本窗起点的净位移（mg），窗长 1s
                 *       -> 振动时它很小（几十内），拿起/搬动时几百到上千，
                 *          超过 UI_VIB_NET_TH_MG(200) 判为移动而静默
                 *   M = 1 表示当前被门控（预热中 / 移动静默中）
                 *   W = 移动静默剩余拍数（50ms/拍），0 = 不在静默期 */
                ln[n++] = 'T';  ln[n++] = ' ';
                n += dbg_u32(&ln[n], ui_vib_tilt());
                ln[n++] = ' ';  ln[n++] = 'M';  ln[n++] = ' ';
                n += dbg_u32(&ln[n], ui_vib_gated());
                ln[n++] = ' ';  ln[n++] = 'W';  ln[n++] = ' ';
                n += dbg_u32(&ln[n], ui_vib_hold());
            }
            else if(d[0] == 6)
            {
                /* D0=6：震动上报观测（原 0x83 事件的查询版）。
                 * 产品只向模组发作废帧（FF 01 B1 00x5），帧内不携带窗口
                 * 内容；本命令查询的是固件内部记账的最近一次触发窗口与
                 * 累计帧数：
                 *   m = 最近窗口的轴掩码（bit0=X bit1=Y bit2=Z，十进制）
                 *   n = 该窗口的抖动拍数（×50ms）
                 *   t = 上电以来发给模组的作废帧总数（回绕 65535） */
                uint8_t  vm = 0;
                uint8_t  vc = 0;
                uint16_t vt = 0;

                radon_vib_last(&vm, &vc, &vt);

                ln[n++] = 'V';  ln[n++] = 'I';  ln[n++] = 'B';  ln[n++] = ' ';
                ln[n++] = 'm';  ln[n++] = ' ';
                n += dbg_u32(&ln[n], vm);
                ln[n++] = ' ';  ln[n++] = 'n';  ln[n++] = ' ';
                n += dbg_u32(&ln[n], vc);
                ln[n++] = ' ';  ln[n++] = 't';  ln[n++] = ' ';
                n += dbg_u32(&ln[n], vt);
            }
            else if(d[0] == 8)
            {
                /* D0=8：历史记录 Flash 健康观测（排查"掉电后历史丢失"用）。
                 *   c = 当前有效条数（与 0x82 完成事件的总数一致）
                 *   b = 当前写入 bank（0/1）   s = bank 内下一写入槽
                 *   w = 上电以来 Flash 写入失败次数（含返回值非 0 与读回比对不一致）
                 *   x = 最近一次写失败的 ROM 状态码（0xFF = 报成功但读回不一致）
                 *   e = 上电以来 Flash 擦除失败次数
                 * 判读：掉电重启后 c=0 但之前明明有记录 -> Flash 里根本没写
                 *       进去过（结合掉电前的 w/x 判断）；w/e 非 0 -> ROM 命令
                 *       失败，状态码看 x。 */
                uint16_t hc = 0, hw = 0, he = 0, hs = 0;
                uint8_t  hb = 0, hx = 0;

                history_dbg_info(&hc, &hb, &hs, &hw, &he, &hx);

                ln[n++] = 'H';  ln[n++] = 'S';  ln[n++] = 'T';  ln[n++] = ' ';
                ln[n++] = 'c';  ln[n++] = ' ';
                n += dbg_u32(&ln[n], hc);
                ln[n++] = ' ';  ln[n++] = 'b';  ln[n++] = ' ';
                n += dbg_u32(&ln[n], hb);
                ln[n++] = ' ';  ln[n++] = 's';  ln[n++] = ' ';
                n += dbg_u32(&ln[n], hs);
                ln[n++] = ' ';  ln[n++] = 'w';  ln[n++] = ' ';
                n += dbg_u32(&ln[n], hw);
                ln[n++] = ' ';  ln[n++] = 'x';  ln[n++] = ' ';
                n += dbg_u32(&ln[n], hx);
                ln[n++] = ' ';  ln[n++] = 'e';  ln[n++] = ' ';
                n += dbg_u32(&ln[n], he);
            }
            else
            {
                int16_t ax = 0, ay = 0, az = 0;

                (void)ui_get_accel(&ax, &ay, &az);

                ln[n++] = 'X';  ln[n++] = ' ';
                n += dbg_dec(&ln[n], ax);
                ln[n++] = ' ';  ln[n++] = 'Y';  ln[n++] = ' ';
                n += dbg_dec(&ln[n], ay);
                ln[n++] = ' ';  ln[n++] = 'Z';  ln[n++] = ' ';
                n += dbg_dec(&ln[n], az);
            }

            ln[n++] = '\r';
            ln[n++] = '\n';

            gw_send_host(dst, (const uint8_t *)ln, n);
            break;
        }

        /* ---- 0x95 蓝牙开关----
         * D0=0x00 关蓝牙 / D0=0x01 开蓝牙；LEN=0 空帧 = 切换（等效长按）。
         * 应答 DATA[0] = 执行后的状态（0 关 / 1 开），幂等：状态一致不动作。
         * 关蓝牙且有连接时，由 peripheral.c 的 SBP_BLE_SET_EVT 等应答发出
         * 后再断开停广播（BLE 口下发时通知必须先送达，不能立刻断）。 */
        case PROTO_CMD_BLE_SET:
        {
            uint8_t tgt;
            uint8_t cur = Peripheral_BleEnabled();

            if(len >= 1)
            {
                if(d[0] == 0x00)
                {
                    tgt = 0;
                }
                else if(d[0] == 0x01)
                {
                    tgt = 1;
                }
                else
                {
                    resp_frame(port, cmd, PROTO_ST_BAD_PARAM, NULL, 0);
                    break;
                }
            }
            else
            {
                tgt = cur ? 0 : 1;                  /* 空帧 = 切换 */
            }
            resp_frame(port, cmd, PROTO_ST_OK, &tgt, 1);
            if(tgt != cur)
            {
                Peripheral_RequestBleSet(tgt);
            }
            break;
        }

        /* ---- 0x96 震动上报双开关 ----
         * D0 = 1 允许向氡模组发作废帧，0 禁止（上电默认 1）
         * D1 = 1 允许向工装三口发 0x83 震动事件，0 禁止（上电默认 0）
         * 两字节独立；非 0/1 参数整体拒绝。应答回显两字节执行后状态。
         * RAM 易失，不写 Flash，上电恢复默认。 */
        case PROTO_CMD_VIB_CTRL:
        {
            uint8_t m, h;

            if(len < 2 || d[0] > 1 || d[1] > 1)
            {
                resp_frame(port, cmd, PROTO_ST_BAD_PARAM, NULL, 0);
                break;
            }
            m = d[0];
            h = d[1];
            s_vib_to_mod  = m;
            s_vib_to_host = h;
            {
                uint8_t echo[2];
                echo[0] = m;
                echo[1] = h;
                resp_frame(port, cmd, PROTO_ST_OK, echo, 2);
            }
            break;
        }

        /* ---- 未知命令 ---- */
        default:
            resp_frame(port, cmd, PROTO_ST_UNSUPPORTED, NULL, 0);
            break;
    }

    s_frames++;
}

/* ------------------------------------------------------------------
 * 对外接口
 * ------------------------------------------------------------------ */
void proto_init(void)
{
    uint8_t p;

    for(p = 0; p < PROTO_PORT_COUNT; p++)
    {
        s_state[p] = PS_HEAD;
        s_idx[p]   = 0;
    }
    s_frames  = 0;
    s_bad     = 0;
    threshold_init();                   /* 阈值从 DataFlash 恢复（无有效记录回落 150/400） */
    s_vib_to_mod  = 1;                  /* 默认向模组发作废帧（产品既有行为） */
    s_vib_to_host = 0;                  /* 默认不向工装外发 0x83 事件 */
    proto_export_abort();
}

/* 0x96 震动上报双开关状态（RAM 易失） */
uint8_t proto_vib_mod_on(void)
{
    return s_vib_to_mod;
}

uint8_t proto_vib_host_on(void)
{
    return s_vib_to_host;
}

/* 主动发送震动事件帧（0x83，DATA 空通知）到 USB/BLE/调试口三口。
 * 由 peripheral.c 在 proto_vib_host_on() 为真、且 radon_vib_poll 结算出
 * 一个震动窗口时调用；帧入各口队列后由调用方 Peripheral_KickTx() 唤醒。
 * 帧格式固定：AA 83 00 00 CHK（CHK = ~(83+00+00)+1 = 7D）。 */
void proto_event_vib(void)
{
    uint8_t f[PROTO_FRAME_MAX];
    uint16_t n;

    n = proto_build_resp(PROTO_EVT_VIB, PROTO_ST_OK, NULL, 0, f);
    gw_send_host(GW_DST_USB | GW_DST_BLE | GW_DST_DBG, f, n);
}

/* 主动发送"设备就绪"事件帧（0x81）。
 * E0=事件码, E1=触发口, E2E3=固件版本, E4=时间有效标志。
 * 调用方（peripheral.c）负责在入队后置发送事件。 */
void proto_event_ready(uint8_t port)
{
    uint8_t  d[5];
    uint8_t  f[PROTO_FRAME_MAX];
    uint16_t n;

    /* 调试口是纯被动读模型：不上报主动事件，主机连上后自己发 0x87 查状态 */
    if(port == PROTO_PORT_DBG)
    {
        return;
    }

    d[0] = PROTO_EVT_CODE_READY;
    d[1] = (port == PROTO_PORT_BLE) ? PROTO_PORT_EVT_BLE : PROTO_PORT_EVT_USB;
    d[2] = PROTO_FW_VER_HI;
    d[3] = PROTO_FW_VER_LO;
    d[4] = rtc_valid();                       /* 0 = 未校时，提示上位机先校时 */

    n = proto_build_resp(PROTO_EVT_READY, PROTO_ST_OK, d, 5, f);

    gw_send_host(port_dst(port), f, n);
}

/* 把某口收到的原始字节喂入该口独立的帧解析状态机（AA CMD STATUS LEN DATA CHK），逐字节推进、支持跨包拼帧。
 * 校验通过交 handle() 执行命令并组应答入队、s_frames++；LEN>32 或 CHK 错整帧丢弃、s_bad++；port 越界回落 USB 口。
 * 调用上下文：USB 中断、BLE 写回调直接调；调试口须先转 SBP_DBG_RX_EVT 事件——handle 会读写 Data-Flash 历史。 */
void proto_feed(uint8_t port, const uint8_t *data, uint16_t len)
{
    uint16_t i;
    uint8_t *buf;

    if(port >= PROTO_PORT_COUNT)
    {
        port = PROTO_PORT_USB;
    }
    buf = s_buf[port];

    for(i = 0; i < len; i++)
    {
        uint8_t b = data[i];

        switch(s_state[port])
        {
            case PS_HEAD:
                if(b == PROTO_FRAME_HEAD)
                {
                    buf[0] = b;
                    s_state[port] = PS_CMD;
                }
                break;

            case PS_CMD:
                buf[1] = b;
                s_state[port] = PS_STAT;
                break;

            case PS_STAT:                       /* 下行 STATUS 忽略其值 */
                buf[2] = b;
                s_state[port] = PS_LEN;
                break;

            case PS_LEN:
                if(b > PROTO_DATA_MAX)          /* 长度超限，格式错丢弃 */
                {
                    s_bad++;
                    s_state[port] = PS_HEAD;
                }
                else
                {
                    buf[3] = b;
                    s_idx[port]   = 0;
                    s_state[port] = b ? PS_DATA : PS_CHK;
                }
                break;

            case PS_DATA:
                buf[4 + s_idx[port]++] = b;
                if(s_idx[port] >= buf[3])
                {
                    s_state[port] = PS_CHK;
                }
                break;

            case PS_CHK:
            default:
            {
                /* 校验：CMD..DATA 求和后与 CHK 相加 ≡ 0 (mod 256) */
                uint8_t sum = 0;
                uint8_t L   = buf[3];
                uint8_t k;

                for(k = 1; k < (uint8_t)(4u + L); k++)
                {
                    sum = (uint8_t)(sum + buf[k]);
                }
                sum = (uint8_t)(sum + b);

                if(sum == 0)
                {
                    /* 完整 DATA 区传给 handle：0x8B 改名最长 18 字节，
                     * 不再像旧版只截取前 5 字节。缓冲清零保证 LEN<5 时
                     * d[4] 等读取到的仍是 0。 */
                    uint8_t d32[PROTO_DATA_MAX];
                    memset(d32, 0, sizeof(d32));
                    memcpy(d32, &buf[4], L);
                    handle(port, buf[1], d32, L);
                }
                else
                {
                    s_bad++;                    /* 校验错，整帧丢弃 */
                }
                s_state[port] = PS_HEAD;
                break;
            }
        }
    }
}

/* 返回上电以来校验通过并交 handle() 处理的下行帧总数（含未知命令、参数非法帧），proto_init 清零。
 * volatile 32 位计数、只增不减；诊断量，0x94 D0=1 用的是 radon_frames() 而非本值。 */
uint32_t proto_frames(void)
{
    return s_frames;
}

/* 返回上电以来被丢弃的坏帧数：仅统计 LEN>PROTO_DATA_MAX(32) 与 CHK 校验失败两类，proto_init 清零。
 * 帧头错（非 0xAA）只静默跳过、不计入此数；诊断量，与 radon_bad_frames()（模组口）区分。 */
uint32_t proto_bad_frames(void)
{
    return s_bad;
}
