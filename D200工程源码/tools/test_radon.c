/* radon.c 二进制帧解析器的主机侧单元测试（gcc 直接编译运行，不依赖 SDK）
 * 覆盖：主动帧解析 / 0x86 应答帧解析 / 帧间夹杂垃圾字节重新同步 /
 *       连续 0xFF / 校验错误整帧丢弃 / 帧被拆成多段喂入 /
 *       0xFFFF 无效标记（不能当成 6553.5 Bq/m3）/
 *       0x86 应答帧 [7] 模组工作状态（0/1/2/3、未知值、坏帧不污染）
 * 编译（-DTEST_UNIT_BUILD 用于把本文件关在固件构建之外，见 test_history.c 说明）：
 *   gcc -std=gnu99 -Wall -Wextra -DTEST_UNIT_BUILD -o test_radon.exe test_radon.c ../Driver/radon.c
 */
#ifdef TEST_UNIT_BUILD

#include <stdio.h>
#include <string.h>
#include <math.h>
#include "../Driver/radon.h"

static int g_fail = 0;

#define CHECK(cond, msg)  do { \
    if(!(cond)) { printf("FAIL: %s\n", msg); g_fail++; } \
    else        { printf("ok  : %s\n", msg); } \
} while(0)

static void feed_str(const char *s) { radon_feed((const uint8_t *)s, (uint16_t)strlen(s)); }
static void feed(const uint8_t *b, int n) { radon_feed(b, (uint16_t)n); }

/* 按协议生成校验字节：字节1..7 求和取反加一 */
static uint8_t chk(const uint8_t *f)
{
    uint8_t sum = 0;
    int i;
    for(i = 1; i <= 7; i++) sum = (uint8_t)(sum + f[i]);
    return (uint8_t)((uint8_t)(~sum) + 1u);
}

/* radon 帧解析单测：校验查询帧、主动帧/0x86 应答帧、垃圾重同步、坏校验、0xFFFF 无效标记与震动上报帧，返回失败数。 */
int main(void)
{
    uint8_t f[9];
    uint8_t poll[RADON_FRAME_LEN];

    /* ---- 1. 查询帧生成 ---- */
    radon_init();
    radon_poll_frame(poll);
    CHECK(poll[0]==0xFF && poll[1]==0x01 && poll[2]==0x86 && poll[8]==0x79,
          "poll frame = FF 01 86 ... 79");
    CHECK(poll[8] == chk(poll), "poll frame self-checksum");

    /* ---- 1.5 文档原始示例帧（表4/表5 EXP，逐字节照抄） ---- */
    radon_init();
    { uint8_t doc1[9] = {0xFF,0x3B,0x18,0x00,0x00,0x00,0x00,0x00,0xAD};
      feed(doc1, 9);
      CHECK(doc1[8]==chk(doc1), "doc EXP auto frame: checksum formula verified");
      CHECK(radon_frames()==1, "doc EXP auto frame accepted"); }
    { uint8_t doc2[9] = {0xFF,0x86,0x00,0x00,0x00,0x00,0x00,0x00,0x7A};
      feed(doc2, 9);
      CHECK(doc2[8]==chk(doc2), "doc EXP 0x86 resp frame: checksum formula verified");
      CHECK(radon_frames()==2, "doc EXP 0x86 resp frame accepted"); }

    /* ---- 2. 主动上传帧：小数位1，4h=123.4(0x04D2) 24h=130.2(0x0516) ---- */
    radon_init();
    f[0]=0xFF; f[1]=0x3B; f[2]=0x18; f[3]=0x01;
    f[4]=0x04; f[5]=0xD2; f[6]=0x05; f[7]=0x16; f[8]=chk(f);
    feed(f, 9);
    CHECK(radon_valid()==1, "auto frame accepted");
    CHECK(fabsf(radon_range(RADON_RANGE_4H) - 123.4f) < 0.001f, "4h = 123.4");
    CHECK(fabsf(radon_range(RADON_RANGE_24H) - 130.2f) < 0.001f, "24h = 130.2");
    CHECK(radon_decimals()==1, "decimals = 1");
    CHECK(radon_frames()==1, "frames = 1");

    /* ---- 3. 整数分辨率帧（小数位 0）：4h=999 ---- */
    f[3]=0x00; f[4]=0x03; f[5]=0xE7; f[6]=0x00; f[7]=0x00; f[8]=chk(f);
    feed(f, 9);
    CHECK(fabsf(radon_range(RADON_RANGE_4H) - 999.0f) < 0.001f, "integer resolution 999");
    CHECK(radon_decimals()==0, "decimals = 0");

    /* ---- 4. 0x86 应答帧：c1=0x04D2(1234), c2=0x0516(1302)，沿用小数位0 ---- */
    f[1]=0x86; f[2]=0x04; f[3]=0xD2; f[4]=0x05; f[5]=0x16; f[6]=0x00; f[7]=0x00;
    f[8]=chk(f);
    CHECK(f[8]==0x89, "0x86 resp frame checksum (computed)");
    feed(f, 9);
    CHECK(fabsf(radon_range(RADON_RANGE_4H) - 1234.0f) < 0.001f, "resp frame 4h = 1234");
    CHECK(fabsf(radon_range(RADON_RANGE_24H) - 1302.0f) < 0.001f, "resp frame 24h = 1302");

    /* ---- 5. 垃圾字节 + 拆段喂入 + 连续 0xFF：仍能同步 ---- */
    radon_init();
    {
        const char junk[] = "\x12\xAB\xFF\x00\x55\xFF\xFF";
        feed((const uint8_t *)junk, 7);                 /* 无效前导 */
        feed(f, 3);                                      /* FF 86 04 */
        feed_str("x");                                   /* 帧中间夹垃圾 */
        feed(f + 3, 6);                                  /* 剩余 6 字节 */
        CHECK(radon_frames()==0, "frame broken by junk -> dropped");
        feed((const uint8_t *)"\xFF\xFF", 2);            /* 连续 0xFF 噪声 */
        feed(f, 9);                                      /* 完整帧 */
        CHECK(radon_frames()==1, "resync after noise");
        CHECK(fabsf(radon_range(RADON_RANGE_4H) - 1234.0f) < 0.001f, "value ok after resync");
    }

    /* ---- 6. 校验错误整帧丢弃 ---- */
    radon_init();
    f[8] ^= 0x01;                       /* 破坏校验 */
    feed(f, 9);
    CHECK(radon_valid()==0 && radon_frames()==0, "bad checksum frame rejected");
    CHECK(radon_bad_frames()==1, "bad_frames counted");

    /* ---- 7. 两帧背靠背（模组 1s 一帧连发场景） ---- */
    radon_init();
    f[8] = chk(f);                      /* 恢复校验 */
    feed(f, 9);
    feed(f, 9);
    CHECK(radon_frames()==2, "two back-to-back frames");

    /* ---- 8. 0xFFFF = 该窗口无数据，不能当成 6553.5 Bq/m3 ---- */
    radon_init();
    f[0]=0xFF; f[1]=0x3B; f[2]=0x18; f[3]=0x01;         /* 小数位 1 */
    f[4]=0x03; f[5]=0xE8;                               /* 4h = 100.0 有效 */
    f[6]=0xFF; f[7]=0xFF;                               /* 24h = 无效标记 */
    f[8]=chk(f);
    feed(f, 9);
    CHECK(radon_range_valid(RADON_RANGE_4H)==1, "FF FF: 4h still valid");
    CHECK(radon_range_valid(RADON_RANGE_24H)==0, "FF FF: 24h marked invalid");
    CHECK(fabsf(radon_range(RADON_RANGE_4H) - 100.0f) < 0.001f, "FF FF: 4h = 100.0");
    CHECK(radon_range(RADON_RANGE_24H) == 0.0f, "FF FF: 24h returns 0 not 6553.5");
    CHECK(radon_valid()==1, "FF FF: overall valid (4h ok)");

    /* 两个窗口都无效：整体应判为无数据 */
    f[4]=0xFF; f[5]=0xFF; f[6]=0xFF; f[7]=0xFF; f[8]=chk(f);
    feed(f, 9);
    CHECK(radon_range_valid(RADON_RANGE_4H)==0 &&
          radon_range_valid(RADON_RANGE_24H)==0, "FF FF: both windows invalid");
    CHECK(radon_valid()==0, "FF FF: overall invalid");
    CHECK(radon_range(RADON_RANGE_4H) == 0.0f, "FF FF: 4h returns 0");

    /* 恢复真实值后重新有效 */
    f[4]=0x03; f[5]=0xE8; f[6]=0x03; f[7]=0xF2; f[8]=chk(f);
    feed(f, 9);
    CHECK(radon_range_valid(RADON_RANGE_4H)==1 &&
          radon_range_valid(RADON_RANGE_24H)==1, "after real frame: both valid");

    /* ---- 10. 震动异常上报帧：模组收到 B1 帧即作废，首帧立即发 / 1s 限速 ---- */
    {
        uint8_t  v[RADON_FRAME_LEN];
        uint8_t  vm = 0, vc = 0;
        uint16_t vt = 0;

        radon_init();
        CHECK(radon_vib_poll(v) == 0, "vib: idle -> no frame");

        /* 首个事件：立即可发 */
        radon_vib_event(0x01);
        CHECK(radon_vib_poll(v) == 1, "vib: first event sends immediately");
        CHECK(v[0] == 0xFF && v[1] == 0x01 && v[2] == 0xB1,
              "vib: frame header FF 01 B1");
        CHECK(v[3] == 0x00 && v[4] == 0x00 && v[5] == 0x00 &&
              v[6] == 0x00 && v[7] == 0x00,
              "vib: payload fixed zero (protocol finalized)");
        radon_vib_last(&vm, &vc, &vt);
        CHECK(vm == 0x01 && vc == 1, "vib: window bookkeeping = X, 1");
        CHECK(v[8] == chk(v), "vib: checksum valid");

        /* 冷却期（不足 2 拍 = 1s）不发，窗口继续累积 */
        radon_vib_event(0x02);
        CHECK(radon_vib_poll(v) == 0, "vib: rate limited within 1 poll (0.5s)");

        radon_vib_event(0x04);                  /* 冷却期内的新事件并进同一窗口 */
        CHECK(radon_vib_poll(v) == 1, "vib: 2nd poll sends after 1s cooldown");
        CHECK(v[3] == 0x00 && v[4] == 0x00 && v[5] == 0x00,
              "vib: frame content still fixed zero");
        radon_vib_last(&vm, &vc, &vt);
        CHECK(vm == 0x06, "vib: window mask = Y|Z (observation only)");
        CHECK(vc == 2, "vib: window count = 2 (observation only)");
        CHECK(v[8] == chk(v), "vib: merged checksum valid");

        /* 抖动停止后不再发 */
        {
            int i, sent = 0;
            for(i = 0; i < 6; i++) sent += radon_vib_poll(v);
            CHECK(sent == 0, "vib: quiet window -> no more frames");
        }

        /* 拍数饱和 255（长时间持续抖动，仅内部记账，不进帧） */
        {
            int i;
            for(i = 0; i < 300; i++) radon_vib_event(0x07);
            CHECK(radon_vib_poll(v) == 1, "vib: saturated window sends");
            radon_vib_last(&vm, &vc, &vt);
            CHECK(vc == 255, "vib: count saturates at 255 (bookkeeping)");
            CHECK(v[5] == 0x00, "vib: frame payload unchanged by saturation");
        }
    }

    /* ---- 11. 模组工作状态：0x86 应答帧 [7]（原预留字节） ---- */
    radon_init();
    CHECK(radon_mod_status() == RADON_MOD_ST_UNKNOWN,
          "mod status: 上电后未知 0xFF");

    /* 0x3B 主动帧 9 字节全占满、无状态位，c2l 不能被误读成状态 */
    {
        uint8_t g[9] = {0xFF, 0x3B, 0x18, 0x00, 0x00, 0x64, 0x00, 0xC8, 0x00};
        g[8] = chk(g);
        feed(g, 9);
        CHECK(radon_mod_status() == RADON_MOD_ST_UNKNOWN,
              "mod status: 主动帧不带状态，保持未知");
    }

    /* 0x86 应答 [7] = 0/1/2/3 逐个透传，校验按新字节重算 */
    {
        uint8_t g[9] = {0xFF, 0x86, 0x00, 0x64, 0x00, 0xC8, 0x00, 0x00, 0x00};
        uint8_t st;
        char    m[64];

        for(st = 0; st <= 3; st++)
        {
            g[7] = st;
            g[8] = chk(g);
            feed(g, 9);
            sprintf(m, "mod status: 0x86 应答状态 %u 正确透传", (unsigned)st);
            CHECK(radon_mod_status() == st, m);
        }
        /* 未知取值原样透传，不替模组强行解释成"正常" */
        g[7] = 0x5A; g[8] = chk(g);
        feed(g, 9);
        CHECK(radon_mod_status() == 0x5A, "mod status: 未知取值 0x5A 原样透传");

        /* 坏校验帧整帧丢弃，不得污染状态 */
        g[7] = 0x01; g[8] = (uint8_t)(chk(g) ^ 0x01);
        feed(g, 9);
        CHECK(radon_mod_status() == 0x5A, "mod status: 坏校验帧不更新状态");
    }

    /* 主动帧不改变已记录的状态（固件 1s 查询保证状态持续刷新） */
    {
        uint8_t g[9] = {0xFF, 0x3B, 0x18, 0x01, 0x00, 0x64, 0x00, 0xC8, 0x00};
        g[8] = chk(g);
        feed(g, 9);
        CHECK(radon_mod_status() == 0x5A, "mod status: 主动帧保留上次 0x86 状态");
    }

    radon_init();
    CHECK(radon_mod_status() == RADON_MOD_ST_UNKNOWN,
          "mod status: radon_init 复位为未知");

    printf("\n%s (%d failed)\n", g_fail ? "TEST FAILED" : "ALL TESTS PASSED", g_fail);
    return g_fail ? 1 : 0;
}

#endif /* TEST_UNIT_BUILD */
