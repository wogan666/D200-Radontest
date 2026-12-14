/* proto.c 主机侧单元测试（V1.0 协议：AA CMD STATUS LEN DATA CHK）
 *
 * 覆盖：帧构建/校验、0x86~0x96 全部命令的入参与应答、0x8B 废弃回 02、
 *       0x91 已移除回 02、0x81/0x82/0x83 事件、0x96 震动双字节开关、
 *       0x90 流式导出（数据帧 CMD=90）的分块投递与中止、三口独立解析状态机、
 *       坏校验/LEN 超限/拆包/粘包/未知命令。
 *
 * 不依赖硬件：gateway / history / radon / ui / soft_rtc / uart_port
 * 全部用本文件内的桩替代。
 *
 * 编译（-DTEST_UNIT_BUILD 把本文件关在固件构建之外，见 test_history.c 说明）：
 *   gcc -std=gnu99 -Wall -Wextra -DTEST_UNIT_BUILD -I ../APP/include -I ../Driver \
 *       -o ../build_cli/test_proto.exe test_proto.c ../APP/proto.c
 * 运行：
 *   ../build_cli/test_proto.exe
 */
#ifdef TEST_UNIT_BUILD

#include <stdio.h>
#include <string.h>

#include "proto.h"
#include "gateway.h"
#include "radon.h"
#include "ui.h"
#include "history.h"
#include "soft_rtc.h"
#include "ble_name.h"
#include "threshold.h"
#include "uart_port.h"

/* ==================================================================
 * 桩：gateway（抓取上行帧）
 * ================================================================== */
gw_status_t gw_status;

static uint8_t  s_last_dst;             /* 最近一帧的目标掩码 */
static uint8_t  s_last[80];             /* 最近一帧原始字节（文本行也走这里） */
static uint16_t s_last_len;
static int      s_resp_cnt;             /* 本轮"命令"产生的帧数 */
static uint8_t  s_dst_seen;             /* 本轮出现过的目标掩码并集 */
static uint8_t  s_route[GW_SRC_COUNT];  /* gw_set_route 记录 */
static int      s_route_calls;

void gw_send_host(uint8_t dst_mask, const uint8_t *data, uint16_t len)
{
    if(len > sizeof(s_last))
    {
        len = (uint16_t)sizeof(s_last);
    }
    s_last_dst = dst_mask;
    s_last_len = len;
    memcpy(s_last, data, len);
    s_resp_cnt++;
    s_dst_seen = (uint8_t)(s_dst_seen | dst_mask);
}

/* 0x90 流控用；测试里队列永远空 */
uint16_t gw_tx_used(uint8_t idx) { (void)idx; return 0; }

void gw_set_route(gw_src_t src, uint8_t dst_mask)
{
    if(src < GW_SRC_COUNT)
    {
        s_route[src] = dst_mask;
    }
    s_route_calls++;
}

uint8_t gw_get_route(gw_src_t src)
{
    return (src < GW_SRC_COUNT) ? s_route[src] : GW_DST_NONE;
}

/* ==================================================================
 * 桩：history（0x8C / 0x8F / 0x90）
 * ================================================================== */
#define HIST_FAKE_MAX   8

static hist_rec_t s_hist[HIST_FAKE_MAX];
static uint16_t   s_hist_n;
static uint8_t    s_sample_ok = 1;
static int        s_clear_cnt;

static void hist_fill(uint16_t n)
{
    uint16_t i;

    if(n > HIST_FAKE_MAX)
    {
        n = HIST_FAKE_MAX;
    }
    s_hist_n = n;
    for(i = 0; i < n; i++)
    {
        s_hist[i].ts  = 0x6AE43260u + (uint32_t)i * 3600u;
        s_hist[i].val = (uint16_t)(1234u + i);
        s_hist[i].st  = (uint8_t)(i % 4u);  /* 0~3 轮转，验证状态字节逐条透传 */
    }
}

uint16_t history_count(void)                      { return s_hist_n; }

uint8_t history_get(uint16_t idx, hist_rec_t *out)
{
    if(idx >= s_hist_n || out == NULL)
    {
        return 0;
    }
    *out = s_hist[idx];
    return 1;
}

void    history_clear(void)                       { s_hist_n = 0; s_clear_cnt++; }
uint8_t history_sample_now(void)                  { return s_sample_ok; }

/* 0x94 D0=8 诊断桩：回当前条数，其余健康计数填 0 */
void history_dbg_info(uint16_t *count, uint8_t *bank, uint16_t *slot,
                      uint16_t *wr_fail, uint16_t *er_fail, uint8_t *last_st)
{
    if(count)   *count   = s_hist_n;
    if(bank)    *bank    = 0;
    if(slot)    *slot    = 0;
    if(wr_fail) *wr_fail = 0;
    if(er_fail) *er_fail = 0;
    if(last_st) *last_st = 0;
}

/* ==================================================================
 * 桩：soft_rtc（0x8D / 0x8E / 0x81 的 E4）
 * ================================================================== */
static uint32_t s_now;
static uint8_t  s_rtc_ok;
static int      s_rtc_set_cnt;

void     rtc_set(uint32_t unix) { s_now = unix; s_rtc_ok = 1; s_rtc_set_cnt++; }
uint32_t rtc_get(void)          { return s_now; }
uint8_t  rtc_valid(void)        { return s_rtc_ok; }

/* ==================================================================
 * 桩：radon（0x86 / 0x87 / 0x94 D0=1）
 * ================================================================== */
static float   s_r4h, s_r24h, s_bq;
static uint8_t s_v4h, s_v24h, s_dec;
static uint8_t s_mod_st;                /* radon_mod_status 桩：模组工作状态 */
static uint32_t s_rx_bytes = 1008, s_frames = 112, s_bad_frames;

void        radon_init(void) {}
void        radon_feed(const uint8_t *d, uint16_t n) { (void)d; (void)n; }
float       radon_range(uint8_t r)       { return (r == RADON_RANGE_4H) ? s_r4h : s_r24h; }
uint8_t     radon_range_valid(uint8_t r) { return (r == RADON_RANGE_4H) ? s_v4h : s_v24h; }
uint8_t     radon_valid(void)            { return (uint8_t)(s_v4h || s_v24h); }
float       radon_bq(void)               { return s_bq; }
uint32_t    radon_rx_bytes(void)         { return s_rx_bytes; }
uint32_t    radon_frames(void)           { return s_frames; }
uint32_t    radon_bad_frames(void)       { return s_bad_frames; }
uint8_t     radon_decimals(void)         { return s_dec; }
uint8_t     radon_mod_status(void)       { return s_mod_st; }
void        radon_poll_frame(uint8_t out[RADON_FRAME_LEN]) { (void)out; }
static uint8_t  s_vib_m;                /* radon_vib_last 桩：最近一帧掩码 */
static uint8_t  s_vib_c;                /*                最近一帧拍数 */
static uint16_t s_vib_t;                /*                上电累计帧数 */
void        radon_vib_last(uint8_t *mask, uint8_t *cnt, uint16_t *total)
{
    if(mask  != NULL) *mask  = s_vib_m;
    if(cnt   != NULL) *cnt   = s_vib_c;
    if(total != NULL) *total = s_vib_t;
}

/* ==================================================================
 * 桩：ui（单位 / 三轴 / 温湿度 / 震动观测）
 * ================================================================== */
static uint8_t  s_unit;
static uint8_t  s_acc_ok;
static int16_t  s_ax, s_ay, s_az;
static uint8_t  s_th_ok;
static int16_t  s_t10, s_h10;
static uint16_t s_vib_tilt;
static uint8_t  s_vib_gated, s_vib_hold;

uint8_t ui_get_radon_unit(void)      { return s_unit; }
void    ui_set_radon_unit(uint8_t u) { s_unit = u; }

uint8_t ui_get_accel(int16_t *x, int16_t *y, int16_t *z)
{
    if(!s_acc_ok)
    {
        return 0;
    }
    *x = s_ax; *y = s_ay; *z = s_az;
    return 1;
}

uint8_t ui_get_th10(int16_t *t10, int16_t *h10)
{
    if(!s_th_ok)
    {
        return 0;
    }
    *t10 = s_t10; *h10 = s_h10;
    return 1;
}

uint16_t ui_vib_tilt(void)  { return s_vib_tilt; }
uint8_t  ui_vib_gated(void) { return s_vib_gated; }
uint16_t ui_vib_hold(void)  { return s_vib_hold; }

/* ==================================================================
 * 桩：uart_port（0x94 D0=3）
 * ================================================================== */
static uint16_t s_rx_hi = 498, s_rx_lo = 2;

uint16_t uart_port_rx_sample(uint16_t us_per, uint16_t cnt, uint16_t *lows)
{
    (void)us_per; (void)cnt;
    if(lows)
    {
        *lows = s_rx_lo;
    }
    return s_rx_hi;
}

/* ==================================================================
 * 桩：ble_name（0x8B）——RAM 版存储，无 Flash
 * ================================================================== */
static uint8_t s_name[BLE_NAME_MAX + 1];
static uint8_t s_name_len = BLE_NAME_DEF_LEN;
static int     s_name_restart_cnt;

void ble_name_init(void)
{
    memcpy(s_name, BLE_NAME_DEF, BLE_NAME_DEF_LEN);
    s_name_len     = BLE_NAME_DEF_LEN;
    s_name_restart_cnt = 0;
}

uint8_t ble_name_get(const uint8_t **name, uint8_t *len)
{
    if(name != NULL)
    {
        *name = s_name;
    }
    if(len != NULL)
    {
        *len = s_name_len;
    }
    return s_name_len;
}

uint8_t ble_name_set(const uint8_t *name, uint8_t len)
{
    uint8_t i;

    if(name == NULL || len == 0 || len > BLE_NAME_MAX)
    {
        return 1;
    }
    for(i = 0; i < len; i++)
    {
        if(name[i] < 0x20 || name[i] > 0x7E)
        {
            return 1;
        }
    }
    memcpy(s_name, name, len);
    s_name_len = len;
    return 0;
}

void    ble_name_request_restart(void) { s_name_restart_cnt++; }
uint8_t ble_name_take_restart(void)
{
    uint8_t v = (s_name_restart_cnt != 0) ? 1u : 0u;

    s_name_restart_cnt = 0;
    return v;
}

/* ==================================================================
 * 桩：threshold（0x89/0x8A 阈值）——RAM 版存储，无 Flash
 * ================================================================== */
static float s_twarn  = 150.0f;
static float s_talarm = 400.0f;

void threshold_init(void)
{
    s_twarn  = 150.0f;
    s_talarm = 400.0f;
}

float threshold_warn_get(void)  { return s_twarn; }
float threshold_alarm_get(void) { return s_talarm; }

uint8_t threshold_set(float warn, float alarm)
{
    if(warn < 0.0f)  warn = 0.0f;
    if(alarm < warn) alarm = warn;
    if(warn > 60000.0f || alarm > 60000.0f) { return 1; }
    s_twarn  = warn;
    s_talarm = alarm;
    return 0;
}

/* ==================================================================
 * 桩：peripheral（0x95 蓝牙开关请求）
 * ================================================================== */
static uint8_t s_ble_enabled = 1;       /* 蓝牙总开关（Peripheral_BleEnabled 返回值） */
static int     s_ble_set_cnt;          /* Peripheral_RequestBleSet 调用次数 */
static uint8_t s_ble_set_last = 0xFF;   /* 最近一次请求的目标状态 */

uint8_t Peripheral_BleEnabled(void) { return s_ble_enabled; }
void    Peripheral_RequestBleSet(uint8_t on)
{
    s_ble_set_cnt++;
    s_ble_set_last = on ? 1 : 0;
}

/* ==================================================================
 * 测试工具
 * ================================================================== */
static int s_pass, s_fail;

#define CHECK(cond, msg) do { \
    if(cond) { s_pass++; } \
    else { s_fail++; printf("FAIL: %s\n", msg); } \
} while(0)

/* 组一帧下行命令：AA CMD 00 LEN DATA CHK，返回总字节数 */
static uint16_t mk_frame(uint8_t cmd, const uint8_t *data, uint8_t len, uint8_t *out)
{
    uint8_t  sum = 0;
    uint16_t i;

    out[0] = PROTO_FRAME_HEAD;
    out[1] = cmd;
    out[2] = 0x00;
    out[3] = len;
    for(i = 0; i < len; i++)
    {
        out[4 + i] = data[i];
    }
    for(i = 1; i < (uint16_t)(4u + len); i++)
    {
        sum = (uint8_t)(sum + out[i]);
    }
    out[4 + len] = (uint8_t)((uint8_t)(~sum) + 1u);

    return (uint16_t)(4u + len + 1u);
}

/* 清计数后下发一帧 */
static void send_frame(uint8_t port, uint8_t cmd, const uint8_t *data, uint8_t len)
{
    uint8_t  f[80];
    uint16_t n = mk_frame(cmd, data, len, f);

    s_resp_cnt = 0;
    s_dst_seen = 0;
    proto_feed(port, f, n);
}

/* 常规命令：LEN 固定 5（D0..D4） */
static void cmd5(uint8_t port, uint8_t cmd,
                 uint8_t d0, uint8_t d1, uint8_t d2, uint8_t d3, uint8_t d4)
{
    uint8_t d[5];

    d[0] = d0; d[1] = d1; d[2] = d2; d[3] = d3; d[4] = d4;
    send_frame(port, cmd, d, 5);
}

/* 断言最近一帧应答的内容 */
static void expect(uint8_t cmd, uint8_t st, const uint8_t *data, uint8_t len, const char *msg)
{
    uint8_t  sum = 0;
    uint16_t i;
    int      ok;

    ok = (s_resp_cnt == 1) &&
         (s_last_len == (uint16_t)(len + 5u)) &&
         (s_last[0] == PROTO_FRAME_HEAD) &&
         (s_last[1] == cmd) &&
         (s_last[2] == st) &&
         (s_last[3] == len);

    if(ok && len)
    {
        ok = (memcmp(&s_last[4], data, len) == 0);
    }
    if(ok)
    {
        for(i = 1; i < s_last_len; i++)
        {
            sum = (uint8_t)(sum + s_last[i]);
        }
        ok = (sum == 0);                    /* CMD..CHK 求和 ≡ 0 */
    }

    CHECK(ok, msg);
    if(!ok)
    {
        printf("      got %d 帧, len=%u:", s_resp_cnt, (unsigned)s_last_len);
        for(i = 0; i < s_last_len && i < 16; i++)
        {
            printf(" %02X", s_last[i]);
        }
        printf("\n");
    }
}

/* 0x94 文本应答：整行逐字节比对 */
static void expect_text(const char *expected, const char *msg)
{
    size_t n = strlen(expected);
    int    ok = (s_resp_cnt == 1) && (s_last_len == (uint16_t)n) &&
                (memcmp(s_last, expected, n) == 0);

    CHECK(ok, msg);
    if(!ok)
    {
        printf("      got \"%.*s\"\n", (int)s_last_len, (const char *)s_last);
    }
}

/* 清计数后推一块导出数据（0x90 流式导出用） */
static uint8_t pump_once(void)
{
    s_resp_cnt = 0;
    s_dst_seen = 0;
    return proto_export_pump();
}

/* 按 history 桩的数据组 0x90 数据帧期望记录区：N×7 字节记录（ts4+val2+状态1） */
static uint8_t mk_hist_data(uint8_t *out, uint16_t start, uint8_t cnt)
{
    uint8_t i;

    for(i = 0; i < cnt; i++)
    {
        const hist_rec_t *r = &s_hist[start + i];
        uint8_t *q = &out[(uint16_t)i * 7u];

        q[0] = (uint8_t)(r->ts >> 24);
        q[1] = (uint8_t)(r->ts >> 16);
        q[2] = (uint8_t)(r->ts >> 8);
        q[3] = (uint8_t)(r->ts);
        q[4] = (uint8_t)(r->val >> 8);
        q[5] = (uint8_t)(r->val & 0xFF);
        q[6] = r->st;
    }
    return (uint8_t)(7u * cnt);
}

/* 断言最近一帧是 0x90 新格式数据帧：
 * AA 90 | 包序 | 总条数H | 总条数L | 当前包条数 | LEN | 记录(7B/条) | CHK */
static void expect_hist_frame(uint8_t pkg, uint16_t total, const uint8_t *recs,
                              uint8_t cnt, const char *msg)
{
    uint8_t  sum = 0;
    uint16_t i;
    int      ok = (s_resp_cnt == 1) &&
                  (s_last_len == (uint16_t)(8u + 7u * cnt)) &&
                  (s_last[0] == PROTO_FRAME_HEAD) &&
                  (s_last[1] == PROTO_CMD_EXPORT_HIST) &&
                  (s_last[2] == pkg) &&
                  (s_last[3] == (uint8_t)(total >> 8)) &&
                  (s_last[4] == (uint8_t)(total & 0xFF)) &&
                  (s_last[5] == cnt) &&
                  (s_last[6] == (uint8_t)(7u * cnt));

    if(ok && cnt)
    {
        ok = (memcmp(&s_last[7], recs, (uint16_t)7u * cnt) == 0);
    }
    if(ok)
    {
        for(i = 1; i < s_last_len; i++)
        {
            sum = (uint8_t)(sum + s_last[i]);
        }
        ok = (sum == 0);                    /* CMD..CHK 求和 ≡ 0 */
    }

    CHECK(ok, msg);
    if(!ok)
    {
        printf("      got %d 帧, len=%u:", s_resp_cnt, (unsigned)s_last_len);
        for(i = 0; i < s_last_len && i < 20; i++)
        {
            printf(" %02X", s_last[i]);
        }
        printf("\n");
    }
}

/* ==================================================================
 * 用例
 * ================================================================== */
/* proto 主单测：覆盖 0x86~0x94 应答、0x81/0x82 事件、0x90 流式导出分块与中止、三口独立解析及坏帧/拆包/粘包，返回失败数。 */
int main(void)
{
    const uint8_t USB = PROTO_PORT_USB, BLE = PROTO_PORT_BLE;
    uint8_t       f[80];
    uint8_t       two[20];
    uint16_t      n;

    printf("== proto unit test (V1.0 / AA 帧 / 0x90 统一导出) ==\n");

    /* ---- 1. 校验公式：文档里的 0x87 查询帧 ---- */
    {
        uint8_t doc[9] = {0xAA, 0x87, 0x00, 0x05, 0x00, 0x00, 0x00, 0x00, 0x00};

        n = mk_frame(0x87, &doc[4], 5, f);
        CHECK(n == 10 && f[9] == 0x74, "checksum: AA 87 00 05 00*5 -> 0x74");
        CHECK(proto_build_resp(0x87, PROTO_ST_OK, &doc[4], 5, f) == 10 && f[9] == 0x74,
              "proto_build_resp 与手算一致");
    }

    /* ---- 2. 0x86 读氡气：dec=1 / 4h=123.4 / 24h=130.2 / D5=模组状态 ---- */
    proto_init();
    s_r4h = 123.4f; s_r24h = 130.2f; s_v4h = s_v24h = 1; s_dec = 1; s_mod_st = 0;
    cmd5(USB, PROTO_CMD_READ_DATA, 0, 0, 0, 0, 0);
    {
        uint8_t d[6] = {0x01, 0x04, 0xD2, 0x05, 0x16, 0x00};
        expect(PROTO_CMD_READ_DATA, PROTO_ST_OK, d, 6, "0x86: dec=1 4h=1234 24h=1302 D5=0 正常");
    }
    CHECK(s_last_dst == GW_DST_USB, "0x86: 应答回 USB");
    CHECK(proto_frames() == 1, "0x86: 帧计数 +1");

    /* 模组异常状态（2=检测电路故障）随浓度一起回传 */
    s_mod_st = 2;
    cmd5(USB, PROTO_CMD_READ_DATA, 0, 0, 0, 0, 0);
    {
        uint8_t d[6] = {0x01, 0x04, 0xD2, 0x05, 0x16, 0x02};
        expect(PROTO_CMD_READ_DATA, PROTO_ST_OK, d, 6, "0x86: D5=2 检测电路故障随浓度回传");
    }

    /* 两路都无效 -> STATUS=FF + LEN=1，只带模组状态（不再是空帧） */
    proto_init();
    s_v4h = s_v24h = 0;
    cmd5(USB, PROTO_CMD_READ_DATA, 0, 0, 0, 0, 0);
    {
        uint8_t d[1] = {0x02};
        expect(PROTO_CMD_READ_DATA, PROTO_ST_NO_DATA, d, 1, "0x86: 两路无效 -> FF+LEN=1 仍带状态");
    }

    /* 只有 24h 有效 -> 4h 填 FF FF，状态仍占 D5 */
    s_v24h = 1; s_r24h = 50.0f; s_dec = 0;
    cmd5(USB, PROTO_CMD_READ_DATA, 0, 0, 0, 0, 0);
    {
        uint8_t d[6] = {0x00, 0xFF, 0xFF, 0x00, 0x32, 0x02};
        expect(PROTO_CMD_READ_DATA, PROTO_ST_OK, d, 6, "0x86: 单路无效填 FF FF + D5=2");
    }
    s_mod_st = 0;      /* 后面 0x94 D0=1 文本按"模组正常"比对 */

    /* ---- 3. 0x87 读状态 ---- */
    proto_init();
    s_unit = 1; gw_status.ble_connected = 1; gw_status.usb_configured = 0;
    s_r4h = 500.0f; s_v4h = 1;
    cmd5(USB, PROTO_CMD_READ_STATUS, 0, 0, 0, 0, 0);
    {
        uint8_t d[5] = {0x01, 0x01, 0x00, 0x02, 0x00};
        expect(PROTO_CMD_READ_STATUS, PROTO_ST_OK, d, 5, "0x87: unit=1 ble=1 usb=0 alarm=2");
    }

    /* 无 4h 数据时告警等级回退到瞬时值 */
    s_v4h = 0; s_bq = 200.0f;
    cmd5(USB, PROTO_CMD_READ_STATUS, 0, 0, 0, 0, 0);
    CHECK(s_last[7] == 1, "0x87: 无 4h 数据用瞬时值判告警(200 -> 1)");

    /* ---- 4. 0x88 写单位 ---- */
    proto_init();
    cmd5(USB, PROTO_CMD_WRITE_UNIT, 0, 0, 0, 0, 0);
    {
        uint8_t d[1] = {0x00};
        expect(PROTO_CMD_WRITE_UNIT, PROTO_ST_OK, d, 1, "0x88: 写 Bq 成功并回显");
    }
    CHECK(ui_get_radon_unit() == 0, "0x88: 单位已置 Bq");

    cmd5(USB, PROTO_CMD_WRITE_UNIT, 1, 0, 0, 0, 0);
    {
        uint8_t d[1] = {0x01};
        expect(PROTO_CMD_WRITE_UNIT, PROTO_ST_OK, d, 1, "0x88: 写 mg 成功并回显");
    }
    cmd5(USB, PROTO_CMD_WRITE_UNIT, 2, 0, 0, 0, 0);
    {
        uint8_t d[1] = {0x01};
        expect(PROTO_CMD_WRITE_UNIT, PROTO_ST_BAD_PARAM, d, 1, "0x88: unit=2 拒绝且保持原值");
    }

    /* ---- 5. 0x89 写阈值 / 0x8A 回读 ---- */
    proto_init();
    cmd5(USB, PROTO_CMD_WRITE_TH, 0x00, 200, 0x01, 0xF4, 0);
    {
        uint8_t d[4] = {0x00, 200, 0x01, 0xF4};
        expect(PROTO_CMD_WRITE_TH, PROTO_ST_OK, d, 4, "0x89: 写 200/500 回显");
    }
    CHECK(proto_warn_get() == 200.0f && proto_alarm_get() == 500.0f, "0x89: 阈值已生效");

    cmd5(USB, PROTO_CMD_READ_TH, 0, 0, 0, 0, 0);
    {
        uint8_t d[4] = {0x00, 200, 0x01, 0xF4};
        expect(PROTO_CMD_READ_TH, PROTO_ST_OK, d, 4, "0x8A: 回读 200/500");
    }

    /* 约束：报警 < 预警时抬到预警 */
    proto_init();
    cmd5(USB, PROTO_CMD_WRITE_TH, 0x01, 0x2C, 0x00, 50, 0);
    CHECK(proto_warn_get() == 300.0f && proto_alarm_get() == 300.0f, "0x89: alarm<warn 自动钳位");

    /* 超过上限（60000）拒绝，且不改动已有值 */
    cmd5(USB, PROTO_CMD_WRITE_TH, 0xFF, 0xFF, 0xFF, 0xFF, 0);
    expect(PROTO_CMD_WRITE_TH, PROTO_ST_BAD_PARAM, (const uint8_t *)"\xFF\xFF\xFF\xFF", 4,
           "0x89: 超上限拒绝");
    CHECK(proto_warn_get() == 300.0f && proto_alarm_get() == 300.0f, "0x89: 拒绝后原值不变");

    /* ---- 6. 0x8B 读/写蓝牙名字----
     * 不像名字的帧（全 0 数据区，即旧版读历史形态）按不支持处理 */
    proto_init();
    ble_name_init();
    hist_fill(3);

    cmd5(USB, 0x8B, 0, 0, 0, 0, 0);
    expect(0x8B, PROTO_ST_UNSUPPORTED, NULL, 0, "0x8B: 全 0 数据区 -> STATUS=02 不支持");
    CHECK(history_count() == 3, "0x8B: 不触发任何历史操作");

    /* LEN=0 读名字：默认 D200-BLE */
    send_frame(USB, 0x8B, NULL, 0);
    expect(0x8B, PROTO_ST_OK, (const uint8_t *)"D200-BLE", 8, "0x8B: LEN=0 读名字回默认值");

    /* 写新名字：回显 + 置重建广播标志 */
    send_frame(USB, 0x8B, (const uint8_t *)"RD-200A", 7);
    expect(0x8B, PROTO_ST_OK, (const uint8_t *)"RD-200A", 7, "0x8B: 写名字成功并回显");
    CHECK(ble_name_take_restart() == 1 && ble_name_take_restart() == 0,
          "0x8B: 写成功置一次重建标志（读清）");

    send_frame(USB, 0x8B, NULL, 0);
    expect(0x8B, PROTO_ST_OK, (const uint8_t *)"RD-200A", 7, "0x8B: 写后再读为新名字");

    /* 重复写同名：照常回显成功，但不置重建标志 —— 不白断一次连接 */
    send_frame(USB, 0x8B, (const uint8_t *)"RD-200A", 7);
    expect(0x8B, PROTO_ST_OK, (const uint8_t *)"RD-200A", 7, "0x8B: 写同名照常回显成功");
    CHECK(ble_name_take_restart() == 0, "0x8B: 写同名不触发重建广播（不断连）");

    /* 19 字节全可打印 -> 超长，STATUS=01 */
    {
        uint8_t long_name[19];
        uint8_t i;

        for(i = 0; i < 19; i++)
        {
            long_name[i] = (uint8_t)('A' + (i % 26));
        }
        send_frame(USB, 0x8B, long_name, 19);
        expect(0x8B, PROTO_ST_BAD_PARAM, (const uint8_t *)"RD-200A", 7,
               "0x8B: 19 字节超长 -> STATUS=01 + 回显现名");
    }

    /* 含 0x00 字节 -> 不像名字，按不支持处理（旧语义兼容） */
    {
        uint8_t dirty[6] = {'R', 'D', 0x00, '0', 'A', 'B'};

        send_frame(USB, 0x8B, dirty, 6);
        expect(0x8B, PROTO_ST_UNSUPPORTED, NULL, 0, "0x8B: 含不可打印字符 -> STATUS=02");
    }

    /* 读语义不受写失败影响：名字保持上一个成功值 */
    send_frame(USB, 0x8B, NULL, 0);
    expect(0x8B, PROTO_ST_OK, (const uint8_t *)"RD-200A", 7, "0x8B: 失败写不改现名");

    /* ---- 7. 0x8C 清空历史 ---- */
    s_clear_cnt = 0;
    cmd5(USB, PROTO_CMD_CLEAR_HIST, 0, 0, 0, 0, 0);
    expect(PROTO_CMD_CLEAR_HIST, PROTO_ST_OK, NULL, 0, "0x8C: 清空应答");
    CHECK(s_clear_cnt == 1 && history_count() == 0, "0x8C: 已调用 history_clear");

    /* ---- 8. 0x8D 校时 / 0x8E 读时间 ---- */
    proto_init();
    s_rtc_ok = 0; s_rtc_set_cnt = 0;
    cmd5(USB, PROTO_CMD_SET_TIME, 0x6A, 0xE4, 0x32, 0x60, 0);
    {
        uint8_t d[4] = {0x6A, 0xE4, 0x32, 0x60};
        expect(PROTO_CMD_SET_TIME, PROTO_ST_OK, d, 4, "0x8D: 校时成功并回显");
    }
    CHECK(s_rtc_set_cnt == 1 && rtc_get() == 0x6AE43260u && rtc_valid(), "0x8D: rtc_set 生效");

    cmd5(USB, PROTO_CMD_GET_TIME, 0, 0, 0, 0, 0);
    {
        uint8_t d[4] = {0x6A, 0xE4, 0x32, 0x60};
        expect(PROTO_CMD_GET_TIME, PROTO_ST_OK, d, 4, "0x8E: 读时间");
    }

    cmd5(USB, PROTO_CMD_SET_TIME, 0x00, 0x00, 0x00, 100, 0);  /* 2001 之前 */
    expect(PROTO_CMD_SET_TIME, PROTO_ST_BAD_PARAM, (const uint8_t *)"\x00\x00\x00\x64", 4,
           "0x8D: 非法时间拒绝");

    proto_init();
    s_rtc_ok = 0;
    cmd5(USB, PROTO_CMD_GET_TIME, 0, 0, 0, 0, 0);
    expect(PROTO_CMD_GET_TIME, PROTO_ST_NO_DATA, NULL, 0, "0x8E: 未校时 -> FF");

    /* ---- 9. 0x8F 立即采样 ---- */
    hist_fill(5);
    s_sample_ok = 1;
    cmd5(USB, PROTO_CMD_SAMPLE_NOW, 0, 0, 0, 0, 0);
    {
        uint8_t d[2] = {0x00, 0x05};
        expect(PROTO_CMD_SAMPLE_NOW, PROTO_ST_OK, d, 2, "0x8F: 采样成功回总条数");
    }

    s_sample_ok = 0;
    cmd5(USB, PROTO_CMD_SAMPLE_NOW, 0, 0, 0, 0, 0);
    {
        uint8_t d[2] = {0x00, 0x05};
        expect(PROTO_CMD_SAMPLE_NOW, PROTO_ST_BAD_PARAM, d, 2, "0x8F: 条件不满足 -> ST=01");
    }

    /* ---- 10. 0x90 流式导出（命令统一 5 字节数据区） ---- */
    proto_init();
    hist_fill(0);
    cmd5(USB, PROTO_CMD_EXPORT_HIST, 0, 0, 0, 0, 0);
    expect(PROTO_CMD_EXPORT_HIST, PROTO_ST_NO_DATA, NULL, 0, "0x90: 无记录 -> FF");
    CHECK(proto_export_port() == 0xFF, "0x90: 无记录不建立导出会话");

    hist_fill(7);
    cmd5(USB, PROTO_CMD_EXPORT_HIST, 0, 0, 0, 0, 0);
    {   /* 无确认帧：命令处理时直接投第 1 包 */
        uint8_t d[30];
        (void)mk_hist_data(d, 0, 5);
        expect_hist_frame(1, 7, d, 5, "0x90: 无确认帧，命令即回第 1 包（包序 1、总数 7）");
    }
    CHECK(proto_export_port() == PROTO_PORT_USB, "0x90: 会话绑定在 USB");

    CHECK(pump_once() == 1, "0x90: pump 投递第二块");
    {
        uint8_t d[12];
        uint8_t rl = mk_hist_data(d, 5, 2);
        expect_hist_frame(2, 7, d, 2, "0x90: 第 2 包尾块（包序 2、2 条）");
        (void)rl;
    }

    /* 导出中途收到已废弃的 0x8B：不影响会话、不中止导出 */
    cmd5(USB, 0x8B, 0, 0, 0, 0, 0);
    expect(0x8B, PROTO_ST_UNSUPPORTED, NULL, 0, "0x90 中途 0x8B: 回 02");
    CHECK(proto_export_port() == PROTO_PORT_USB, "0x90 中途 0x8B: 会话不被中止");

    CHECK(pump_once() == 1, "0x90: 推完发完成事件");
    {
        uint8_t d[4] = {0x00, 0x07, 0x00, 0x07};
        expect(PROTO_EVT_EXPORT_DONE, PROTO_ST_OK, d, 4, "0x82: 已发 7 / 共 7");
    }
    CHECK(proto_export_port() == 0xFF, "0x90: 结束后会话释放");
    CHECK(proto_export_pump() == 0, "0x90: 无会话时 pump 返回 0");

    /* 导出中途被 0x8C 中止 */
    hist_fill(7);
    cmd5(USB, PROTO_CMD_EXPORT_HIST, 0, 0, 0, 0, 0);
    (void)pump_once();
    cmd5(USB, PROTO_CMD_CLEAR_HIST, 0, 0, 0, 0, 0);
    CHECK(proto_export_port() == 0xFF, "0x90: 0x8C 中止导出");
    CHECK(proto_export_pump() == 0, "0x90: 中止后不再投递");

    /* ---- 11. 0x91 已移除：应回"命令不支持" ---- */
    proto_init();
    cmd5(USB, 0x91, 0, 0, 0, 0, 0);
    expect(0x91, PROTO_ST_UNSUPPORTED, NULL, 0, "0x91: 已移除 -> 02 不支持");
    cmd5(USB, 0x91, 1, 0, 0, 0, 0);
    expect(0x91, PROTO_ST_UNSUPPORTED, NULL, 0, "0x91: D0=1 同样不支持");

    /* ---- 12. 0x92 读三轴 ---- */
    s_acc_ok = 1; s_ax = 12; s_ay = -3; s_az = 999;
    cmd5(USB, PROTO_CMD_READ_ACCEL, 0, 0, 0, 0, 0);
    {
        uint8_t d[6] = {0x00, 0x0C, 0xFF, 0xFD, 0x03, 0xE7};
        expect(PROTO_CMD_READ_ACCEL, PROTO_ST_OK, d, 6, "0x92: X=12 Y=-3 Z=999 mg");
    }

    s_acc_ok = 0;
    cmd5(USB, PROTO_CMD_READ_ACCEL, 0, 0, 0, 0, 0);
    expect(PROTO_CMD_READ_ACCEL, PROTO_ST_NO_DATA, NULL, 0, "0x92: 传感器无效 -> FF");

    /* ---- 13. 0x93 读温湿度 ---- */
    s_th_ok = 1; s_t10 = 234; s_h10 = 456;
    cmd5(USB, PROTO_CMD_READ_WTH, 0, 0, 0, 0, 0);
    {
        uint8_t d[4] = {0x00, 0xEA, 0x01, 0xC8};
        expect(PROTO_CMD_READ_WTH, PROTO_ST_OK, d, 4, "0x93: 23.4C / 45.6%");
    }

    s_th_ok = 0;
    cmd5(USB, PROTO_CMD_READ_WTH, 0, 0, 0, 0, 0);
    expect(PROTO_CMD_READ_WTH, PROTO_ST_NO_DATA, NULL, 0, "0x93: 传感器无效 -> FF");

    /* ---- 14. 0x94 调试（纯文本应答） ---- */
    proto_init();

    s_acc_ok = 1; s_ax = 12; s_ay = -3; s_az = 999;
    cmd5(USB, PROTO_CMD_DBG_ACCEL, 0, 0, 0, 0, 0);
    expect_text("X 12 Y -3 Z 999\r\n", "0x94 D0=0: 三轴文本");
    s_rx_bytes = 1008; s_frames = 112; s_bad_frames = 0; s_mod_st = 0;
    cmd5(USB, PROTO_CMD_DBG_ACCEL, 1, 0, 0, 0, 0);
    expect_text("RX 1008 F 112 B 0 S 0\r\n", "0x94 D0=1: 模组诊断计数 + 工作状态 0");
    s_mod_st = 3;      /* 正在进行检测电路诊断 */
    cmd5(USB, PROTO_CMD_DBG_ACCEL, 1, 0, 0, 0, 0);
    expect_text("RX 1008 F 112 B 0 S 3\r\n", "0x94 D0=1: 状态 3 诊断中");
    s_mod_st = 0;

    s_route_calls = 0;
    cmd5(USB, PROTO_CMD_DBG_ACCEL, 2, 0, 0, 0, 0);
    expect_text("RAW ON\r\n", "0x94 D0=2: 打开原始透传");
    CHECK(gw_get_route(GW_SRC_UART) == GW_DST_USB, "0x94 D0=2: UART->USB 路由已打开");

    cmd5(USB, PROTO_CMD_DBG_ACCEL, 2, 0, 0, 0, 0);
    expect_text("RAW OFF\r\n", "0x94 D0=2: 再发一次关闭");
    CHECK(gw_get_route(GW_SRC_UART) == GW_DST_NONE, "0x94 D0=2: 路由已恢复 NONE");

    s_rx_hi = 498; s_rx_lo = 2;
    cmd5(USB, PROTO_CMD_DBG_ACCEL, 3, 0, 0, 0, 0);
    expect_text("H 498 L 2\r\n", "0x94 D0=3: RX 引脚电平采样");

    s_vib_tilt = 187; s_vib_gated = 0; s_vib_hold = 0;
    cmd5(USB, PROTO_CMD_DBG_ACCEL, 5, 0, 0, 0, 0);
    expect_text("T 187 M 0 W 0\r\n", "0x94 D0=5: 震动门控观测");

    s_vib_m = 5; s_vib_c = 12; s_vib_t = 348;
    cmd5(USB, PROTO_CMD_DBG_ACCEL, 6, 0, 0, 0, 0);
    expect_text("VIB m 5 n 12 t 348\r\n", "0x94 D0=6: 震动上报观测（原 0x83 查询版）");

    /* ---- 15. 0x81 设备就绪事件 ---- */
    proto_init();
    s_rtc_ok = 1;
    s_resp_cnt = 0;
    proto_event_ready(PROTO_PORT_USB);
    {
        uint8_t d[5] = {0x01, 0x02, PROTO_FW_VER_HI, PROTO_FW_VER_LO, 0x01};
        expect(PROTO_EVT_READY, PROTO_ST_OK, d, 5, "0x81: USB 就绪（端口=2, 已校时）");
    }
    CHECK(s_last_dst == GW_DST_USB, "0x81: 发到 USB");

    s_resp_cnt = 0;
    proto_event_ready(PROTO_PORT_BLE);
    CHECK(s_resp_cnt == 1 && s_last[5] == PROTO_PORT_EVT_BLE && s_last_dst == GW_DST_BLE,
          "0x81: BLE 就绪（端口=1）");

    s_resp_cnt = 0;
    proto_event_ready(PROTO_PORT_DBG);
    CHECK(s_resp_cnt == 0, "0x81: 调试口不发主动事件");

    /* 未校时 E4=0 */
    s_rtc_ok = 0;
    s_resp_cnt = 0;
    proto_event_ready(PROTO_PORT_USB);
    CHECK(s_resp_cnt == 1 && s_last[8] == 0x00, "0x81: 未校时 E4=0（提示上位机先校时）");

    /* ---- 15b. 0x96 震动上报双开关 + 0x83 震动事件 ---- */
    proto_init();                               /* 默认: D0=1 向模组 / D1=0 向工装 */
    CHECK(proto_vib_mod_on() == 1, "0x96: 上电默认 D0=1（向模组开）");
    CHECK(proto_vib_host_on() == 0, "0x96: 上电默认 D1=0（向工装关）");

    /* 正常：D0=1 D1=1，回显两字节 */
    cmd5(USB, PROTO_CMD_VIB_CTRL, 1, 1, 0, 0, 0);
    {
        uint8_t d[2] = {0x01, 0x01};
        expect(PROTO_CMD_VIB_CTRL, PROTO_ST_OK, d, 2, "0x96: D0=1 D1=1 回显两字节");
    }
    CHECK(proto_vib_mod_on() == 1 && proto_vib_host_on() == 1, "0x96: 两开关均已置位");
    CHECK(s_last_dst == GW_DST_USB, "0x96: 应答回发起口 USB");

    /* 只关模组：D0=0 D1=1 */
    cmd5(USB, PROTO_CMD_VIB_CTRL, 0, 1, 0, 0, 0);
    {
        uint8_t d[2] = {0x00, 0x01};
        expect(PROTO_CMD_VIB_CTRL, PROTO_ST_OK, d, 2, "0x96: D0=0 D1=1 回显");
    }
    CHECK(proto_vib_mod_on() == 0 && proto_vib_host_on() == 1, "0x96: 模组关/工装开");

    /* 只关工装：D0=1 D1=0 */
    cmd5(BLE, PROTO_CMD_VIB_CTRL, 1, 0, 0, 0, 0);
    {
        uint8_t d[2] = {0x01, 0x00};
        expect(PROTO_CMD_VIB_CTRL, PROTO_ST_OK, d, 2, "0x96: D0=1 D1=0 回显");
    }
    CHECK(proto_vib_mod_on() == 1 && proto_vib_host_on() == 0, "0x96: 模组开/工装关");
    CHECK(s_last_dst == GW_DST_BLE, "0x96: 应答回发起口 BLE");

    /* 参数非法：D0=2 或 D1=2，STATUS=01 且不改状态 */
    cmd5(USB, PROTO_CMD_VIB_CTRL, 2, 0, 0, 0, 0);
    expect(PROTO_CMD_VIB_CTRL, PROTO_ST_BAD_PARAM, NULL, 0, "0x96: D0=2 参数非法");
    cmd5(USB, PROTO_CMD_VIB_CTRL, 0, 9, 0, 0, 0);
    expect(PROTO_CMD_VIB_CTRL, PROTO_ST_BAD_PARAM, NULL, 0, "0x96: D1=9 参数非法");
    CHECK(proto_vib_mod_on() == 1 && proto_vib_host_on() == 0, "0x96: 非法参数不改状态");

    /* LEN 不足两字节：STATUS=01 */
    send_frame(USB, PROTO_CMD_VIB_CTRL, (const uint8_t *)"\x01", 1);
    expect(PROTO_CMD_VIB_CTRL, PROTO_ST_BAD_PARAM, NULL, 0, "0x96: LEN=1 参数非法");

    /* 0x83 事件帧：AA 83 00 00 7D，三口广播（USB|BLE|DBG） */
    proto_init();
    s_resp_cnt = 0; s_dst_seen = 0; s_last_dst = 0;
    proto_event_vib();
    CHECK(s_resp_cnt == 1, "0x83: 事件只发一帧（gw_send_host 一次带三口掩码）");
    CHECK(s_last_dst == (GW_DST_USB | GW_DST_BLE | GW_DST_DBG),
          "0x83: 目标掩码 = USB|BLE|DBG 三口广播");
    CHECK(s_last_len == 5 && s_last[0] == PROTO_FRAME_HEAD &&
          s_last[1] == PROTO_EVT_VIB && s_last[2] == 0x00 && s_last[3] == 0x00 &&
          s_last[4] == 0x7D,
          "0x83: 帧 = AA 83 00 00 7D（DATA 空通知）");

    /* ---- 16. 解析状态机 ---- */
    proto_init();
    s_v4h = 1; s_r4h = 10.0f; s_dec = 0;

    /* 坏校验：静默丢弃并计数 */
    n = mk_frame(PROTO_CMD_READ_DATA, (const uint8_t *)"\0\0\0\0\0", 5, f);
    f[n - 1] ^= 0x55;
    s_resp_cnt = 0;
    proto_feed(USB, f, n);
    CHECK(s_resp_cnt == 0 && proto_bad_frames() == 1, "校验错：丢弃且计入 bad_frames");

    /* 帧头错：不进状态机 */
    f[0] = 0xAB;
    s_resp_cnt = 0;
    proto_feed(USB, f, n);
    CHECK(s_resp_cnt == 0, "帧头错：丢弃");

    /* LEN > 32：格式错 */
    {
        uint8_t bad[5] = {PROTO_FRAME_HEAD, 0x86, 0x00, 33, 0x00};
        uint32_t before = proto_bad_frames();

        s_resp_cnt = 0;
        proto_feed(USB, bad, 5);
        CHECK(s_resp_cnt == 0 && proto_bad_frames() == before + 1, "LEN>32：丢弃并计数");
    }

    /* 拆包：前半帧不应答，后半帧到达后应答 */
    n = mk_frame(PROTO_CMD_READ_DATA, (const uint8_t *)"\0\0\0\0\0", 5, f);
    s_resp_cnt = 0;
    proto_feed(USB, f, 4);
    CHECK(s_resp_cnt == 0, "拆包：前半帧不应答");
    proto_feed(USB, f + 4, (uint16_t)(n - 4));
    CHECK(s_resp_cnt == 1, "拆包：后半帧到达后应答");

    /* 粘包：一次喂两帧 -> 两条应答 */
    {
        n = mk_frame(PROTO_CMD_READ_TH, NULL, 0, two);
        memcpy(two + n, two, n);
        s_resp_cnt = 0;
        proto_feed(USB, two, (uint16_t)(n * 2));
        CHECK(s_resp_cnt == 2, "粘包：两帧都处理");
    }

    /* LEN=0 的下行帧合法（0x86 不带数据区） */
    s_resp_cnt = 0;
    proto_feed(USB, two, n);
    CHECK(s_resp_cnt == 1 && s_last[2] == PROTO_ST_OK, "LEN=0 命令帧仍可执行");

    /* 三口独立：半帧喂 USB、另半帧喂 BLE，互不拼接 */
    n = mk_frame(PROTO_CMD_READ_DATA, (const uint8_t *)"\0\0\0\0\0", 5, f);
    s_resp_cnt = 0;
    proto_feed(USB, f, 5);
    proto_feed(BLE, f + 5, (uint16_t)(n - 5));
    CHECK(s_resp_cnt == 0, "三口独立：半帧跨口喂入不拼帧");

    proto_feed(USB, f + 5, (uint16_t)(n - 5));      /* 补完 USB 那半帧 */
    CHECK(s_resp_cnt == 1 && s_last_dst == GW_DST_USB, "三口独立：本口补完后正常应答");

    /* ---- 17. 0x95 蓝牙开关 ---- */
    {
        static const uint8_t d_off[1] = {0x00};
        static const uint8_t d_on[1]  = {0x01};
        static const uint8_t d_bad[1] = {0x02};

        s_ble_enabled = 1;                      /* 当前蓝牙开启 */
        s_ble_set_cnt = 0;
        send_frame(USB, 0x95, d_off, 1);        /* D0=0 关蓝牙 */
        expect(0x95, PROTO_ST_OK, d_off, 1, "0x95: 开->关 D0=00 -> 00 且 DATA[0]=00");
        CHECK(s_ble_set_cnt == 1 && s_ble_set_last == 0, "0x95: 置一次关蓝牙请求");

        s_ble_enabled = 0;                      /* 当前蓝牙关闭 */
        s_ble_set_cnt = 0;
        send_frame(USB, 0x95, d_on, 1);         /* D0=1 开蓝牙 */
        expect(0x95, PROTO_ST_OK, d_on, 1, "0x95: 关->开 D0=01 -> 00 且 DATA[0]=01");
        CHECK(s_ble_set_cnt == 1 && s_ble_set_last == 1, "0x95: 置一次开蓝牙请求");

        s_ble_enabled = 0;
        s_ble_set_cnt = 0;
        send_frame(USB, 0x95, d_off, 1);        /* 已关再求关：幂等不动作 */
        expect(0x95, PROTO_ST_OK, d_off, 1, "0x95: 已关再关 -> 00 且 DATA[0]=00");
        CHECK(s_ble_set_cnt == 0, "0x95: 幂等状态一致不发请求");

        s_ble_enabled = 1;
        s_ble_set_cnt = 0;
        send_frame(USB, 0x95, NULL, 0);         /* 空帧 = 切换：开 -> 关 */
        expect(0x95, PROTO_ST_OK, d_off, 1, "0x95: 空帧切换（开->关）");
        CHECK(s_ble_set_cnt == 1 && s_ble_set_last == 0, "0x95: 切换置请求");

        s_ble_set_cnt = 0;
        send_frame(USB, 0x95, d_bad, 1);        /* 非法参数 */
        expect(0x95, PROTO_ST_BAD_PARAM, NULL, 0, "0x95: D0=02 -> STATUS=01");
        CHECK(s_ble_set_cnt == 0, "0x95: 非法参数不发请求");
        send_frame(BLE, 0x95, d_off, 1);
        expect(0x95, PROTO_ST_OK, d_off, 1, "0x95: 应答回下发口");
        CHECK(s_last_dst == GW_DST_BLE, "0x95: BLE 下发应答回 BLE");
    }

    /* 未知命令 */
    cmd5(USB, 0x99, 0, 0, 0, 0, 0);
    expect(0x99, PROTO_ST_UNSUPPORTED, NULL, 0, "未知命令：STATUS=02");

    printf("== %d passed, %d failed ==\n", s_pass, s_fail);
    return s_fail ? 1 : 0;
}

#endif /* TEST_UNIT_BUILD */
