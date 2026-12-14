/* history + soft_rtc + proto 历史命令 主机侧单元测试。
 * 编译（必须带 -DTEST_UNIT_BUILD，否则整文件为空，见下方说明）：
 *   gcc -std=gnu99 -Wall -Wextra -DTEST_UNIT_BUILD -DHISTORY_HOST_TEST \
 *       -I ../APP/include -I ../Driver \
 *       -o test_history.exe test_history.c ../Driver/history.c ../Driver/soft_rtc.c ../APP/proto.c
 *
 * !!! 本文件只允许在电脑上编译运行，不许编进固件 !!!
 * MRS IDE 会自动扫描 tools/ 目录把这里的 .c 全部编进固件，
 * 其中 g_flash[32KB] 假 Flash 数组远超 CH592 的 26K RAM，会导致链接
 * "region RAM overflowed"。用 TEST_UNIT_BUILD 开关整体屏蔽：
 *   - 固件构建（未定义宏）→ 空翻译单元，不产生任何代码和数据
 *   - 电脑单测（-DTEST_UNIT_BUILD）→ 正常编译
 */
#ifdef TEST_UNIT_BUILD

#include <stdio.h>
#include <string.h>
#include <assert.h>
#include "../APP/include/proto.h"
#include "../APP/include/gateway.h"
#include "../Driver/history.h"
#include "../Driver/soft_rtc.h"
#include "../Driver/radon.h"

/* ---------------- Flash 桩：32KB 数组 ---------------- */
static uint8_t g_flash[0x8000];

void hist_flash_read(uint32_t off, void *buf, uint32_t len)
{
    memcpy(buf, g_flash + off, len);
}
uint8_t hist_flash_write(uint32_t off, const void *buf, uint32_t len)
{
    memcpy(g_flash + off, buf, len);
    return 0;
}
uint8_t hist_flash_erase(uint32_t off, uint32_t len)
{
    memset(g_flash + off, 0xFF, len);
    return 0;
}

/* ---------------- TMOS 时钟桩（625us/tick） ---------------- */
static uint32_t s_tmos_ticks;

uint32_t TMOS_GetSystemClock(void)
{
    return s_tmos_ticks;
}
void tmos_advance(uint32_t ms)          /* 测试用：快进时钟 */
{
    s_tmos_ticks += (uint32_t)(ms * 1.6);   /* 1ms = 1.6 tick */
}

/* ---------------- radon / ui / gateway 桩 ---------------- */
static float   s_r4h;
static uint8_t s_v4h;

float   radon_range(uint8_t r)        { (void)r; return s_r4h; }
uint8_t radon_range_valid(uint8_t r)  { (void)r; return s_v4h; }
void    radon_init(void) {}
void    radon_feed(const uint8_t *d, uint16_t n) { (void)d; (void)n; }
uint8_t radon_valid(void)             { return s_v4h; }
float   radon_bq(void)                { return s_r4h; }
uint32_t radon_rx_bytes(void)         { return 0; }
uint32_t radon_frames(void)           { return 0; }
uint32_t radon_bad_frames(void)       { return 0; }
uint8_t radon_decimals(void)          { return 1; }
uint8_t radon_mod_status(void)        { return 0; }   /* 本文件不测模组状态路径 */
void    radon_poll_frame(uint8_t o[9]) { (void)o; }
static uint8_t  s_vib_m;              /* radon_vib_last 桩：最近一帧掩码 */
static uint8_t  s_vib_c;              /*                最近一帧拍数 */
static uint16_t s_vib_t;              /*                上电累计帧数 */
void    radon_vib_last(uint8_t *mask, uint8_t *cnt, uint16_t *total)
{
    if(mask  != NULL) *mask  = s_vib_m;
    if(cnt   != NULL) *cnt   = s_vib_c;
    if(total != NULL) *total = s_vib_t;
}

static uint8_t s_unit;
uint8_t ui_get_radon_unit(void)      { return s_unit; }
void    ui_set_radon_unit(uint8_t u) { s_unit = u; }

/* 0x92/0x93/0x94 相关桩（本文件不测这些路径） */
uint8_t  ui_get_accel(int16_t *ax, int16_t *ay, int16_t *az)
{ *ax = 0; *ay = 0; *az = 1000; return 1; }
uint8_t  ui_get_th10(int16_t *t10, int16_t *h10)
{ *t10 = 234; *h10 = 456; return 1; }
uint16_t ui_vib_tilt(void)  { return 123; }   /* 0x94 D0=5 走到的门控观测口 */
uint8_t  ui_vib_gated(void) { return 1; }
uint16_t ui_vib_hold(void)  { return 40; }
void     gw_set_route(gw_src_t src, uint8_t dst_mask) { (void)src; (void)dst_mask; }
uint16_t uart_port_rx_sample(uint16_t us, uint16_t n, uint16_t *lo)
{ (void)us; (void)n; *lo = 0; return n; }

gw_status_t gw_status;
static uint8_t s_last_dst;
static uint8_t s_last[64];
static uint16_t s_last_len;
static int s_resp_cnt;

void gw_send_host(uint8_t dst_mask, const uint8_t *data, uint16_t len)
{
    s_last_dst = dst_mask;
    memcpy(s_last, data, len);
    s_last_len = len;
    s_resp_cnt++;
}

/* 流式导出用：测试里队列永远空，pump 不会因空间不足而停 */
uint16_t gw_tx_used(uint8_t idx) { (void)idx; return 0; }

/* proto.c 其他命令（0x88/0x89/0x8B/0x95）依赖的桩；本文件不测这些路径。
 * 缺少这些桩会导致链接 proto.c 时报 undefined reference（历史遗留，与本次改动无关）。 */
static float s_warn = 150.0f, s_alarm = 400.0f;
float   threshold_warn_get(void)  { return s_warn; }
float   threshold_alarm_get(void) { return s_alarm; }
uint8_t threshold_set(float w, float a) { s_warn = w; s_alarm = a; return 0; }
void    threshold_init(void) {}
uint8_t ble_name_get(const uint8_t **nm, uint8_t *nl)
{ static const uint8_t d[] = "D200-BLE"; if(nm) *nm = d; if(nl) *nl = 8; return 8; }
uint8_t ble_name_set(const uint8_t *nm, uint8_t n) { (void)nm; (void)n; return 0; }
void    ble_name_request_restart(void) {}
uint8_t Peripheral_BleEnabled(void) { return 1; }
void    Peripheral_RequestBleSet(uint8_t on) { (void)on; }

/* ---------------- 测试工具 ---------------- */
static int s_pass, s_fail;
#define CHECK(cond, msg) do { \
    if(cond) { s_pass++; } else { s_fail++; printf("FAIL: %s\n", msg); } \
} while(0)

static uint8_t chk_range(const uint8_t *f, uint16_t total)
{
    uint8_t sum = 0; uint16_t i;
    for(i = 1; i < total - 1; i++) sum = (uint8_t)(sum + f[i]);
    return (uint8_t)(~sum + 1);
}

/* V2 命令帧: AA CMD 00 05 D0..D4 CHK（带 5 字节数据区） */
static void mk_cmd(uint8_t cmd, uint8_t d0, uint8_t d1, uint8_t d2, uint8_t d3, uint8_t d4, uint8_t out[10])
{
    out[0] = 0xAA; out[1] = cmd; out[2] = 0x00; out[3] = 5;
    out[4] = d0; out[5] = d1; out[6] = d2; out[7] = d3; out[8] = d4;
    out[9] = chk_range(out, 10);
}

/* V2 无参数命令帧: AA CMD 00 00 CHK（兼容旧格式 0x90 下行，仅备用） */

/* 采样 n 条，每小时一条（时间戳递增 3600s），值 = i (0.1 Bq) */
static void sample_n(int n, uint32_t base_ts)
{
    int i;
    for(i = 0; i < n; i++)
    {
        s_r4h = (float)i;               /* val = i*10+0.5 -> i... 注意 ×10 */
        rtc_set(base_ts + (uint32_t)i * 3600u);
        history_sample_now();
    }
}

/* 主单测：覆盖采样与 ×10 换算、168 条环形与双 bank 轮换、断电恢复、脏 Flash、0x90 历史导出及周期采样，返回失败数。 */
int main(void)
{
    uint8_t f[10];
    hist_rec_t rec;

    printf("== history / soft_rtc / proto history cmds ==\n");

    /* ---- 1. 未校时不采样（必须在任何 rtc_set 之前） ---- */
    memset(g_flash, 0xFF, sizeof(g_flash));
    history_init();
    s_v4h = 1; s_r4h = 100.0f;
    history_sample_now();
    CHECK(history_count() == 0, "no sample before rtc_set");

    /* ---- 2. 软 RTC ---- */
    rtc_set(1700000000u);
    tmos_advance(5000);
    CHECK(rtc_get() == 1700000005u, "rtc +5s after advance");
    CHECK(rtc_valid() == 1, "rtc valid after set");

    /* ---- 3. 校时后采样、值 = ×10、模组状态随记录落盘 ---- */
    memset(g_flash, 0xFF, sizeof(g_flash));
    history_init();
    rtc_set(1700000000u);
    s_r4h = 123.4f;
    history_sample_now();
    CHECK(history_count() == 1, "sample after set");
    CHECK(history_get(0, &rec) && rec.ts == 1700000000u && rec.val == 1234,
          "record ts/val = 123.4 -> 1234");
    CHECK(history_get(0, &rec) && rec.st == 0, "record st = 0（桩固定回正常）");
    CHECK(g_flash[6] == 1 && g_flash[7] == 0,
          "flash 状态字节按 +1 编码（0->1），rsv=0");

    /* ---- 3b. 旧版记录兼容：状态字节为 0 的旧数据读出"未知" ---- */
    memset(g_flash, 0xFF, sizeof(g_flash));
    {
        uint8_t  oldrec[8];
        uint32_t ts = 1700000000u;
        uint16_t v  = 1234;

        oldrec[0] = (uint8_t)ts;            /* 旧固件布局：ts(4B) val(2B) pad(2B)=0 */
        oldrec[1] = (uint8_t)(ts >> 8);
        oldrec[2] = (uint8_t)(ts >> 16);
        oldrec[3] = (uint8_t)(ts >> 24);
        oldrec[4] = (uint8_t)v;
        oldrec[5] = (uint8_t)(v >> 8);
        oldrec[6] = 0x00;
        oldrec[7] = 0x00;
        memcpy(g_flash, oldrec, sizeof(oldrec));
        history_init();
        CHECK(history_count() == 1, "legacy record: scanned 1");
        CHECK(history_get(0, &rec) && rec.ts == ts && rec.val == 1234,
              "legacy record: ts/val intact");
        CHECK(rec.st == 0xFF, "legacy record: st = 0xFF unknown（不误显示正常）");
    }

    /* ---- 4. 4H 无效不采样 ---- */
    s_v4h = 0;
    history_sample_now();
    CHECK(history_count() == 1, "no sample when radon invalid");
    s_v4h = 1;

    /* ---- 5. 超过 168 条：环形挤掉最旧 ---- */
    memset(g_flash, 0xFF, sizeof(g_flash));
    history_init();
    sample_n(200, 1700000000u);         /* 值 0..199 */
    CHECK(history_count() == 168, "count capped at 168");
    CHECK(history_get(0, &rec) && rec.val == 32 * 10 + 0, "oldest kept = sample 32");
    CHECK(history_get(167, &rec) && rec.val == 199 * 10, "newest = sample 199");

    /* ---- 6. 断电重启恢复 ---- */
    history_init();                     /* 重新扫描 flash */
    CHECK(history_count() == 168, "restore 168 after reboot");
    CHECK(history_get(0, &rec) && rec.val == 32 * 10, "restored oldest matches");
    CHECK(history_get(167, &rec) && rec.ts == 1700000000u + 199u * 3600u,
          "restored newest ts matches");

    /* ---- 7. 清空 ---- */
    history_clear();
    CHECK(history_count() == 0, "clear -> 0");
    history_init();
    CHECK(history_count() == 0, "clear persists after reboot");

    /* ---- 7b. 脏 Flash（全 0x00）不应被当成记录（回归：曾凭空恢复 168 条） ---- */
    memset(g_flash, 0x00, sizeof(g_flash));
    history_init();
    CHECK(history_count() == 0, "dirty flash (all 0x00) -> 0 records");

    /* ---- 8. 双 bank 轮换（每 168 条 = 7 天切一次 bank） ---- */
    memset(g_flash, 0xFF, sizeof(g_flash));
    history_init();
    {
        int i;
        for(i = 0; i < 4200; i++)
        {
            s_r4h = (float)(i % 250);
            rtc_set(1700000000u + (uint32_t)i * 3600u);
            history_sample_now();
        }
    }
    CHECK(history_count() == 168, "wrap: count still 168");
    CHECK(history_get(167, &rec) && rec.ts == 1700000000u + 4199u * 3600u,
          "wrap: newest is last sample");
    history_init();
    CHECK(history_count() == HISTORY_MAX, "wrap: reboot restores 168 (616 post-erase)");
    CHECK(history_get(0, &rec) && rec.ts == 1700000000u + (4200u - HISTORY_MAX) * 3600u,
          "wrap: oldest after reboot = sample 4032");

    /* ---- 8b. bank 切换边界：正好 168 条 / 第 169 条都要完整恢复 ---- */
    memset(g_flash, 0xFF, sizeof(g_flash));
    history_init();
    sample_n(168, 1700000000u);             /* 当前 bank 刚好写满，未切换 */
    history_init();                         /* 重启：s_slot = 168，下一条要切 bank */
    CHECK(history_count() == 168, "168 exact: reboot restores full window");
    CHECK(history_get(0, &rec) && rec.val == 0, "168 exact: oldest = sample 0");

    s_r4h = 168.0f;
    rtc_set(1700000000u + 168u * 3600u);
    history_sample_now();                   /* 第 169 条：切 bank + 擦上一轮 */
    CHECK(history_count() == 168, "169: window still full");
    CHECK(history_get(0, &rec) && rec.val == 10, "169: oldest = sample 1");
    CHECK(history_get(167, &rec) && rec.val == 168 * 10, "169: newest = sample 168");

    history_init();
    CHECK(history_count() == 168, "169: reboot keeps full window");
    CHECK(history_get(0, &rec) && rec.val == 10, "169: reboot oldest = sample 1");
    CHECK(history_get(167, &rec) && rec.ts == 1700000000u + 168u * 3600u,
          "169: reboot newest ts");

    /* ---- 9. proto 0x8D 校时 / 0x8E 读时间 ---- */
    proto_init(); history_init();
    memset(g_flash, 0xFF, sizeof(g_flash));
    history_init();
    mk_cmd(PROTO_CMD_SET_TIME, 0x65, 0x53, 0xF1, 0x00, 0, f);   /* 1700000000 */
    s_resp_cnt = 0; proto_feed(0, f, 10);
    CHECK(s_resp_cnt == 1 && s_last[1] == PROTO_CMD_SET_TIME && s_last[2] == 0,
          "0x8D ack status 0");
    CHECK(rtc_get() == 1700000000u, "0x8D sets rtc");
    mk_cmd(PROTO_CMD_GET_TIME, 0, 0, 0, 0, 0, f);
    s_resp_cnt = 0; proto_feed(0, f, 10);
    CHECK(s_resp_cnt == 1 && s_last[2] == 0 && s_last[3] == 4 &&
          s_last[4] == 0x65 && s_last[5] == 0x53 && s_last[6] == 0xF1 && s_last[7] == 0x00,
          "0x8E returns ts (valid flag = STATUS)");
    {   /* 非法时间（< 2001-09-09）被拒 */
        mk_cmd(PROTO_CMD_SET_TIME, 0x00, 0x0F, 0x42, 0x40, 0, f);   /* 1000000 */
        s_resp_cnt = 0; proto_feed(0, f, 10);
        CHECK(s_last[2] == PROTO_ST_BAD_PARAM, "0x8D rejects absurd ts");
    }

    /* ---- 10. proto 0x8B 已废弃：统一走 0x90 导出 ---- */
    sample_n(7, 1700000000u);           /* 7 条，值 0,10,...,60 */
    mk_cmd(0x8B, 0, 0, 0, 0, 0, f);
    s_resp_cnt = 0; proto_feed(0, f, 10);
    CHECK(s_resp_cnt == 1 && s_last_len == 5 && s_last[0] == 0xAA &&
          s_last[1] == 0x8B && s_last[2] == PROTO_ST_UNSUPPORTED,
          "0x8B retired: STATUS=02 unsupported");
    CHECK(history_count() == 7, "0x8B retired: history untouched");

    /* ---- 11. proto 0x8C 清空 ---- */
    mk_cmd(PROTO_CMD_CLEAR_HIST, 0, 0, 0, 0, 0, f);
    s_resp_cnt = 0; proto_feed(0, f, 10);
    CHECK(s_resp_cnt == 1 && s_last[2] == 0 && history_count() == 0, "0x8C clear ok");

    /* ---- 12. 周期采样：每 60s 检查一次，距上一条满 1 小时才写 ---- */
    history_clear();
    rtc_set(1700000000u); s_v4h = 1; s_r4h = 50.0f;
    {
        int i;
        for(i = 0; i < 119; i++) history_tick();        /* 还没到 60s 检查点 */
        CHECK(history_count() == 0, "119 ticks: no check yet");

        history_tick();                                 /* 第 120 次 = 首次检查 */
        CHECK(history_count() == 1, "first check, empty history -> 1 sample");
        CHECK(history_get(0, &rec) && rec.val == 500, "first sample val=500");

        rtc_set(1700000000u + 1800u);                   /* 只过 30 分钟 */
        for(i = 0; i < 120; i++) history_tick();
        CHECK(history_count() == 1, "30min later: still 1 record");

        rtc_set(1700000000u + 3600u);                   /* 满 1 小时 */
        for(i = 0; i < 120; i++) history_tick();
        CHECK(history_count() == 2, "60min later: 2 records");
        CHECK(history_get(1, &rec) && rec.ts == 1700000000u + 3600u,
              "2nd record ts = base + 3600");
    }

    /* ---- 13. 断电重启：从 Flash 恢复后按时间戳判间隔，不重复采样 ---- */
    history_init();                                     /* 模拟重启 */
    CHECK(history_count() == 2, "reboot: restored 2 records");
    {
        int i;
        rtc_set(1700000000u + 3600u + 600u);            /* 重启后只过 10 分钟 */
        for(i = 0; i < 120; i++) history_tick();
        CHECK(history_count() == 2, "reboot + 10min: no extra sample");

        rtc_set(1700000000u + 7200u);                   /* 距上一条满 1 小时 */
        for(i = 0; i < 120; i++) history_tick();
        CHECK(history_count() == 3, "reboot + 60min: sampled again");
    }

    /* ---- 14. 手动 0x8F 之后，周期采样不应立刻补一条 ---- */
    history_clear();
    rtc_set(1700000000u); s_v4h = 1; s_r4h = 40.0f;
    {
        int i;
        for(i = 0; i < 119; i++) history_tick();
        mk_cmd(PROTO_CMD_SAMPLE_NOW, 0, 0, 0, 0, 0, f);
        s_resp_cnt = 0; proto_feed(0, f, 10);
        CHECK(history_count() == 1, "manual sample -> 1 record");

        for(i = 0; i < 120; i++) history_tick();
        CHECK(history_count() == 1, "tick right after manual: no duplicate");
    }

    /* ---- 15. proto 0x8F 立即采样（调试命令，不等整小时） ---- */
    history_clear();
    rtc_set(1700000100u); s_v4h = 1; s_r4h = 66.6f;
    mk_cmd(PROTO_CMD_SAMPLE_NOW, 0, 0, 0, 0, 0, f);
    s_resp_cnt = 0; proto_feed(0, f, 10);
    CHECK(s_resp_cnt == 1 && s_last[2] == PROTO_ST_OK && s_last[4] == 0 && s_last[5] == 1,
          "0x8F sample now -> status 0, count=1");
    CHECK(history_get(0, &rec) && rec.ts == 1700000100u && rec.val == 666,
          "0x8F record ts/val (66.6 -> 666)");
    s_v4h = 0;                          /* 无氡气数据时应拒绝写入 */
    mk_cmd(PROTO_CMD_SAMPLE_NOW, 0, 0, 0, 0, 0, f);
    s_resp_cnt = 0; proto_feed(0, f, 10);
    CHECK(s_last[2] == PROTO_ST_BAD_PARAM && history_count() == 1,
          "0x8F without radon data -> status 1, no write");
    s_v4h = 1;

    /* ---- 16. 0x90 导出全部历史：统一 5 字节数据区，一条命令推完全部 ---- */
    history_clear();

    /* 空记录 -> STATUS=FF 空帧，不启动导出 */
    mk_cmd(PROTO_CMD_EXPORT_HIST, 0, 0, 0, 0, 0, f);
    s_resp_cnt = 0; proto_feed(0, f, 10);
    CHECK(s_resp_cnt == 1 && s_last[1] == PROTO_CMD_EXPORT_HIST &&
          s_last[2] == PROTO_ST_NO_DATA && s_last[3] == 0,
          "0x90 empty history -> FF empty frame");
    CHECK(proto_export_pump() == 0, "0x90 empty: no export session");

    rtc_set(1700000000u); s_v4h = 1; s_r4h = 12.3f;
    {
        int i;
        for(i = 0; i < 12; i++)
        {
            rtc_set(1700000000u + (uint32_t)i * 3600u);
            history_sample_now();
        }
    }
    CHECK(history_count() == 12, "0x90 setup: 12 records");

    mk_cmd(PROTO_CMD_EXPORT_HIST, 0, 0, 0, 0, 0, f);     /* 5 字节保留位，导出全部 */
    s_resp_cnt = 0; proto_feed(0, f, 10);
    CHECK(s_resp_cnt == 1, "0x90: 无确认帧，命令直接回第 1 个数据包");

    /* 第 1 块（命令处理时已投出，新格式：AA 90 包序 总数2B 条数 LEN 记录(7B/条) CHK） */
    CHECK(s_last[1] == PROTO_CMD_EXPORT_HIST && s_last[2] == 1, "0x90 block#1: CMD=90 pkg=1");
    CHECK(s_last[3] == 0x00 && s_last[4] == 0x0C, "0x90 block#1: total=12");
    CHECK(s_last[5] == 5 && s_last[6] == 35, "0x90 block#1: cnt=5 LEN=35");
    CHECK(s_last_len == 43, "0x90 block#1: frame len 43");
    CHECK(s_last[13] == 0, "0x90 block#1: rec0 状态=0（桩固定回正常）");
    CHECK(s_last[s_last_len - 1] == chk_range(s_last, s_last_len), "0x90 block#1: chk ok");

    /* 第 2 块：序号 5 起 5 条 */
    CHECK(proto_export_pump() == 1, "0x90 pump#2 pushes block");
    CHECK(s_last[2] == 2, "0x90 block#2: pkg=2");
    CHECK(s_last[3] == 0x00 && s_last[4] == 0x0C && s_last[5] == 5,
          "0x90 block#2: total=12 cnt=5");

    /* 第 3 块：尾块 2 条 */
    CHECK(proto_export_pump() == 1, "0x90 pump#3 pushes tail block");
    CHECK(s_last[2] == 3 && s_last[5] == 2 && s_last[6] == 14,
          "0x90 tail: pkg=3 cnt=2 LEN=14");
    CHECK(s_last_len == 22, "0x90 tail: frame len 22");

    /* 第 4 次：完成事件 0x82 */
    CHECK(proto_export_pump() == 1, "0x90 pump#4 sends done event");
    CHECK(s_last[1] == PROTO_EVT_EXPORT_DONE &&
          s_last[2] == 0x00 && s_last[4] == 0x00 && s_last[5] == 0x0C,
          "0x82 done: sent 12");
    CHECK(proto_export_pump() == 0, "0x90 pump idle after done");

    /* 0x8C 清空应中止正在进行的导出 */
    mk_cmd(PROTO_CMD_EXPORT_HIST, 0, 0, 0, 0, 0, f);
    s_resp_cnt = 0; proto_feed(0, f, 10);
    (void)proto_export_pump();
    mk_cmd(PROTO_CMD_CLEAR_HIST, 0, 0, 0, 0, 0, f);
    proto_feed(0, f, 10);
    CHECK(proto_export_pump() == 0, "0x8C aborts running export");

    /* ---- 18. 0x94 D0=6 震动上报观测（原 0x83 事件已并入调试命令组） ---- */
    {
        const char exp[] = "VIB m 5 n 12 t 348\r\n";

        s_vib_m = 5; s_vib_c = 12; s_vib_t = 348;
        s_resp_cnt = 0;
        mk_cmd(PROTO_CMD_DBG_ACCEL, 6, 0, 0, 0, 0, f);
        proto_feed(0, f, 10);
        CHECK(s_resp_cnt == 1, "0x94 D0=6: 应答一条（查询口回，不广播）");
        CHECK(s_last_len == sizeof(exp) - 1 &&
              memcmp(s_last, exp, sizeof(exp) - 1) == 0,
              "0x94 D0=6: 文本 = VIB m 5 n 12 t 348");
    }

    printf("== %d passed, %d failed ==\n", s_pass, s_fail);
    return s_fail ? 1 : 0;
}

#endif /* TEST_UNIT_BUILD */
