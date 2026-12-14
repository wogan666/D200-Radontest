/********************************** (C) COPYRIGHT *******************************
 * File Name          : history.c
 * Description        : 本地历史记录实现（Data-Flash 双 bank 轮换 + RAM 环形）。
 *
 *  Flash 布局（Data-Flash 区 0x70000 起 8KB，2 页各一个 bank）：
 *    bank b 的第 n 条：offset = b * 4096 + n * 8
 *    记录 8 字节：ts(4B) val(2B) 模组状态(1B,+1 编码) rsv(1B)，与 RAM 结构同布局直接映射
 *    每 bank 顺序写 0..167（168 条 = 1344 字节），写满后切到另一个 bank：
 *      擦除目标页 -> 从 0 开始写。目标页里是上一轮那 168 条（全部已滑出
 *      7 天窗口），所以擦它不会丢当前窗口内任何记录。
 *    擦除态 = 0xFF，扫描遇全 FF 的 ts（或 < 2001 年的脏值）即为该 bank 末尾。
 *
 *    地址边界（易错，务必遵守）：
 *      0x70000 ~ 0x71FFF  本模块历史日志（8KB，双 bank）
 *      0x72000 ~ 0x72FFF  蓝牙名（ble_name.c，"BNM1"）
 *      0x73000 ~ 0x73FFF  阈值配置（threshold.c，"THW1"）
 *      0x74000 ~ 0x75FFF  预留
 *      0x76000 ~ 0x76FFF  三轴传感器校准参数（sc7a26.c）
 *      0x77000 ~ 0x77FFF  BLE SNV（CONFIG.h: BLE_SNV_ADDR），不可擦
 *      0x78000 ~ 0x7DFFF  Bootloader（BOOT_LOAD_ADDR），绝对不可写
 *      0x7E000 / 0x7F000  Boot 配置 / 芯片配置（含 MAC），绝对不可写
 *
 *  RAM 侧保留最近 168 条（HISTORY_MAX = 7 天）供 0x90 导出，
 *  与 Flash 中当前窗口一致；Flash 只是它的掉电备份。
 *
 *  Flash 操作做了抽象层（hist_flash_read/write/erase），主机测试时
 *  用桩数组替换，不碰真实硬件。
 *******************************************************************************/

#include <string.h>
#include "history.h"
#include "soft_rtc.h"
#include "radon.h"

/* ------------------------------------------------------------------
 * Flash 抽象层
 * ------------------------------------------------------------------ */
#define HIST_FLASH_BASE     HISTORY_FLASH_BASE
#define HIST_FLASH_SIZE     HISTORY_FLASH_SIZE
#define HIST_PAGE_SIZE      HISTORY_PAGE_SIZE
#define PER_BANK            HISTORY_PER_BANK       /* 168 */
#define REC_SIZE            8u                     /* Flash 中每条占 8 字节 */

/* 有效记录的最低时间戳（2001-09-09）：低于它的都视为无效/擦除态。
 * 用途：Flash 若被写脏（全 0、半擦除等），仅靠 0xFFFFFFFF 判断会
 * 把垃圾当成成千上万条记录扫进来，上电后"凭空冒出 168 条"。 */
#define TS_MIN_VALID        1000000000u

/* 采样节奏。
 * 不用"运行满多少个 tick"来判定一小时——那样每次断电重启计数器归零，
 * 频繁重启（调试阶段常见）会永远攒不到 1 小时，一条记录都不产生。
 * 改为：每 60 秒检查一次，用绝对时间戳判断"距上一条是否已过 1 小时"，
 * 断电重启后立刻就能接着上一条继续判，不受运行时长影响。 */
#define TICK_MS             500u
#define CHECK_TICKS         (60000u / TICK_MS)      /* 120 = 60 秒检查一次 */
#define SAMPLE_INTERVAL     3600u                   /* 采样间隔 1 小时 */

#ifdef HISTORY_HOST_TEST
/* 主机测试：由测试文件提供这三个函数（操作桩数组）。
 * 写/擦返回 0=成功 非0=失败，与真机 ROM 命令返回值语义一致。 */
extern void hist_flash_read(uint32_t off, void *buf, uint32_t len);
extern uint8_t hist_flash_write(uint32_t off, const void *buf, uint32_t len);
extern uint8_t hist_flash_erase(uint32_t off, uint32_t len);
#else
#include "CH59x_common.h"       /* EEPROM_READ/WRITE/ERASE 在 ISP592.h，
                                   RV_STATIC_INLINE 等基础类型在 core_riscv.h，
                                   CH59x_common.h 一并包含 */

/* ⚠ 地址换算：EEPROM_READ/WRITE/ERASE 这些 ROM 命令要的是 DataFlash
 * 区内偏移（0 起），不是绝对地址！证据是 BLE 库自己的 SNV 配置：
 *   CONFIG.h: BLE_SNV_ADDR = 0x77000 - FLASH_ROM_MAX_SIZE   (= 0x7000)
 * 直接传绝对地址 0x70000 会超出 DataFlash 范围，ROM 返回 0xFE、
 * 写入静默失败——历史上"掉电后记录全丢"的根因就是它。
 * 布局注释里的 0x70000/0x76000/0x77000 都是绝对地址，仅作分区文档；
 * 进 ROM 命令前统一减去 FLASH_ROM_MAX_SIZE(0x70000, ISP592.h) 换成区内偏移。 */
static void hist_flash_read(uint32_t off, void *buf, uint32_t len)
{
    EEPROM_READ(HIST_FLASH_BASE - FLASH_ROM_MAX_SIZE + off, buf, len);
}

/* 关中断执行 ROM 命令：flash 操作期间被 BLE 射频/TMOS 中断打断是沁恒
 * 芯片上 ROM 命令失败的已知诱因。EEPROM_WRITE/ERASE 耗时 <1ms，
 * 关中断不会影响 BLE 时序（连接事件间隔 >=7.5ms）。 */
static uint8_t hist_flash_write(uint32_t off, const void *buf, uint32_t len)
{
    uint32_t irqv;
    uint8_t  st;

    SYS_DisableAllIrq(&irqv);
    st = (uint8_t)EEPROM_WRITE(HIST_FLASH_BASE - FLASH_ROM_MAX_SIZE + off, (void *)buf, len);
    SYS_RecoverIrq(irqv);
    return st;
}

/* 擦除历史 Data-Flash 一段（off=相对 0x70000 的区内偏移，len=字节数，通常整页 4096B）：
 * 进 ROM 前先减 FLASH_ROM_MAX_SIZE 换成 DataFlash 区内偏移，关中断执行 EEPROM_ERASE
 * 再恢复中断，返回 0=成功。ROM 只认区内偏移，传绝对地址会静默失败（掉电历史全丢根因）。 */
static uint8_t hist_flash_erase(uint32_t off, uint32_t len)
{
    uint32_t irqv;
    uint8_t  st;

    SYS_DisableAllIrq(&irqv);
    st = (uint8_t)EEPROM_ERASE(HIST_FLASH_BASE - FLASH_ROM_MAX_SIZE + off, len);
    SYS_RecoverIrq(irqv);
    return st;
}
#endif /* HISTORY_HOST_TEST */

/* ------------------------------------------------------------------
 * 内部状态
 * ------------------------------------------------------------------ */
typedef struct
{
    uint32_t ts;
    uint16_t val;
    uint8_t  st;                            /* 模组状态 +1 编码：0/FF=未知，1~4=真实值0~3 */
    uint8_t  rsv;
} rec_flash_t;                              /* 8 字节，uint32 打头保证 4 字节对齐 */

static hist_rec_t s_ring[HISTORY_MAX];      /* RAM 环形，idx0 = 最旧 */
static uint16_t   s_count;                  /* 有效条数 0..HISTORY_MAX */
static uint8_t    s_bank;                   /* 当前写入 bank：0 / 1 */
static uint16_t   s_slot;                   /* 当前 bank 内下一个写入槽 0..PER_BANK */
static uint16_t   s_tick;                   /* 500ms 计数，用于周期检查 */
static uint32_t   s_last_ts;                /* 上一条记录的绝对时间戳 */
static uint8_t    s_last_valid;             /* s_last_ts 是否有效 */

/* Flash 写入/擦除失败计数（0x94 D0=8 观测）。写失败时历史只存在
 * RAM、掉电即丢——这个计数就是定位这类问题的探针。真机 ROM 命令
 * 失败返回非 0；写完还会读回比对（防止"命令成功但数据没落盘"）。 */
static uint16_t   s_wr_fail;
static uint16_t   s_er_fail;
static uint8_t    s_wr_last;                /* 最近一次写失败时的 ROM 状态码（诊断用） */

/* ------------------------------------------------------------------
 * 地址换算
 * ------------------------------------------------------------------ */
static uint32_t slot_off(uint8_t bank, uint16_t slot)
{
    return (uint32_t)bank * HIST_PAGE_SIZE + (uint32_t)slot * REC_SIZE;
}

/* ------------------------------------------------------------------
 * RAM 环形操作
 * ------------------------------------------------------------------ */
static void ring_push(const hist_rec_t *rec)
{
    if(s_count < HISTORY_MAX)
    {
        s_ring[s_count] = *rec;
        s_count++;
    }
    else
    {
        memmove(&s_ring[0], &s_ring[1], sizeof(hist_rec_t) * (HISTORY_MAX - 1));
        s_ring[HISTORY_MAX - 1] = *rec;     /* 满了：挤掉最旧一条 */
    }
}

/* ------------------------------------------------------------------
 * Flash 记录 <-> RAM 记录 转换（小端直接映射，状态字节做 ±1 编码转换）。
 * Flash 存"真实值+1"（1~4），0/FF=未知；旧版记录（状态字节为 0）
 * 读出来是 0xFF 未知，不会被误当成"正常"。
 * ------------------------------------------------------------------ */
static void rec_from_flash(const rec_flash_t *f, hist_rec_t *out)
{
    out->ts  = f->ts;
    out->val = f->val;
    out->st  = (f->st >= 1u && f->st <= 4u) ? (uint8_t)(f->st - 1u) : 0xFFu;
}

/* RAM 记录转 Flash 8 字节布局：ts(4B)、val(2B) 原样小端映射；
 * 状态按 +1 编码（0xFF/越界 -> 0=未知），rsv 清零。
 * val 已是浓度×10（0.1 Bq/m³），不做换算。 */
static void rec_to_flash(const hist_rec_t *r, rec_flash_t *f)
{
    f->ts  = r->ts;
    f->val = r->val;
    f->st  = (r->st <= 3u) ? (uint8_t)(r->st + 1u) : 0u;
    f->rsv = 0;
}

/* 扫描一个 bank 里已写入多少条，*last_ts 回填最后一条的时间戳。
 * 顺序追加，碰到第一条无效 ts 就是末尾（后面都是擦除态）。 */
static uint16_t bank_scan(uint8_t bank, uint32_t *last_ts)
{
    rec_flash_t f;
    uint16_t    n    = 0;
    uint32_t    last = 0;

    while(n < PER_BANK)
    {
        hist_flash_read(slot_off(bank, n), &f, REC_SIZE);
        if(f.ts == 0xFFFFFFFFu || f.ts < TS_MIN_VALID)
        {
            break;
        }
        last = f.ts;
        n++;
    }

    *last_ts = last;
    return n;
}

/* 把某个 bank 的 [start, n) 区间读进 RAM 环形 */
static void bank_load(uint8_t bank, uint16_t start, uint16_t n)
{
    uint16_t i;

    for(i = start; i < n; i++)
    {
        rec_flash_t f;
        hist_rec_t  r;

        hist_flash_read(slot_off(bank, i), &f, REC_SIZE);
        rec_from_flash(&f, &r);
        ring_push(&r);
    }
}

/* ------------------------------------------------------------------
 * 对外接口
 * ------------------------------------------------------------------ */
void history_init(void)
{
    uint32_t ts0, ts1;
    uint16_t n0, n1;
    uint8_t  newb, oldb;

    s_count      = 0;
    s_bank       = 0;
    s_slot       = 0;
    s_tick       = 0;
    s_last_ts    = 0;
    s_last_valid = 0;
    s_wr_fail    = 0;
    s_er_fail    = 0;
    s_wr_last    = 0;
    memset(s_ring, 0, sizeof(s_ring));

    n0 = bank_scan(0, &ts0);
    n1 = bank_scan(1, &ts1);

    if(n0 == 0 && n1 == 0)
    {
        return;                             /* 从没写过：两个 bank 都空 */
    }

    /* 时间戳更大的 bank 是"当前正在写的那个"，另一个是上一轮。
     * 空 bank 直接让位给非空的那个（断电正好发生在切换瞬间的情况）。 */
    if(n0 == 0)        { newb = 1; oldb = 0; }
    else if(n1 == 0)   { newb = 0; oldb = 1; }
    else if(ts1 > ts0) { newb = 1; oldb = 0; }
    else               { newb = 0; oldb = 1; }

    {
        uint16_t nn = newb ? n1 : n0;
        uint16_t no = oldb ? n1 : n0;
        uint16_t take_old;

        /* 当前 bank 不够 168 条时，用上一轮的尾部补齐到 7 天 */
        take_old = (nn >= HISTORY_MAX) ? 0u : (uint16_t)(HISTORY_MAX - nn);
        if(take_old > no)
        {
            take_old = no;
        }

        bank_load(oldb, (uint16_t)(no - take_old), no);
        bank_load(newb, 0, nn);

        s_bank = newb;
        s_slot = nn;                        /* 接着写；已满则下次写入时切换 */
    }

    /* 记下最后一条的时间戳：重启后靠它判断"是否已过 1 小时"，
     * 不必从头再等一小时 */
    if(s_count > 0)
    {
        s_last_ts    = s_ring[s_count - 1].ts;
        s_last_valid = 1;
    }
}

/* 历史采样节拍：每 500ms 调一次，累计 120 次（60 秒）才检查一次；未校时直接返回，
 * 已有上一条且距它不足 3600s 则跳过（按绝对时间戳判，断电重启不受运行时长影响），
 * 否则调 history_sample_now()。手动 0x8F 采样会清 s_tick，避免刚采完又被周期补一条。 */
void history_tick(void)
{
    s_tick++;
    if(s_tick < CHECK_TICKS)                /* 每 60 秒才判一次，开销可忽略 */
    {
        return;
    }
    s_tick = 0;

    if(!rtc_valid())                        /* 没校时：不采样，也不用计时 */
    {
        return;
    }

    /* 已有上一条：距它不足 1 小时就跳过（断电重启也照样成立） */
    if(s_last_valid &&
       (uint32_t)(rtc_get() - s_last_ts) < SAMPLE_INTERVAL)
    {
        return;
    }

    (void)history_sample_now();             /* 条件不满足时函数内部自己返回 0 */
}

/* 立即写一条历史（0x8F 手动触发，跳过整点等待、不判 1 小时间隔）：条件仅
 * 已校时 + 4H 窗口有效，缺一返回 0 不写；满足则 ts=rtc_get()、val=4H 浓度×10
 * （0.1 Bq/m³），返回 1。写满 168 条先切 bank 擦目标页（擦的是已滑出 7 天窗口的
 * 上一轮），写完读回逐字节比对防"命令成功没落盘"，再推入 RAM 环形并更新 s_last_ts。 */
uint8_t history_sample_now(void)
{
    hist_rec_t  r;
    rec_flash_t f;
    uint8_t     st;

    /* 采样条件：已校时 + 4H 平均有效 */
    if(!rtc_valid() || !radon_range_valid(RADON_RANGE_4H))
    {
        return 0;                           /* 条件不满足，本次不写 */
    }

    r.ts  = rtc_get();
    r.val = (uint16_t)(radon_range(RADON_RANGE_4H) * 10.0f + 0.5f);
    r.st  = radon_mod_status();         /* 采样时刻的模组工作状态，随记录落盘 */

    /* 当前 bank 写满 168 条：切到另一个 bank。
     * 目标页里是上一轮那 168 条，已全部滑出 7 天窗口（RAM 里也只留当前
     * 这一轮的 168 条），所以先擦后写不会丢窗口内的数据。 */
    if(s_slot >= PER_BANK)
    {
        s_bank ^= 1u;
        if(hist_flash_erase((uint32_t)s_bank * HIST_PAGE_SIZE, HIST_PAGE_SIZE))
        {
            s_er_fail++;                        /* 擦除失败：计数，写入照试（失败会在下面读回比对暴露） */
        }
        s_slot = 0;
    }

    rec_to_flash(&r, &f);
    if((st = hist_flash_write(slot_off(s_bank, s_slot), &f, REC_SIZE)) != 0)
    {
        s_wr_fail++;
        s_wr_last = st;                     /* 留存 ROM 状态码供 D0=8 诊断 */
    }
    else
    {
        /* 读回验证：ROM 命令返回成功不代表数据真的落盘，
         * 尤其 BLE/TMOS 活跃时。不一致按写失败记账。 */
        rec_flash_t chk;
        uint8_t    *w = (uint8_t *)&f;
        uint8_t    *c = (uint8_t *)&chk;
        uint8_t     i;

        hist_flash_read(slot_off(s_bank, s_slot), &chk, REC_SIZE);
        for(i = 0; i < REC_SIZE; i++)
        {
            if(w[i] != c[i])
            {
                s_wr_fail++;
                s_wr_last = 0xFF;       /* 0xFF = ROM 报成功但读回不一致 */
                break;
            }
        }
    }
    s_slot++;

    ring_push(&r);

    /* 记住这条的时间戳：周期采样靠它判 1 小时间隔；
     * 手动 0x8F 采样后同样生效，避免刚手动采完又立刻被周期补一条。 */
    s_last_ts    = r.ts;
    s_last_valid = 1;
    s_tick       = 0;

    return 1;
}

/* 返回 RAM 环形当前有效条数（0~HISTORY_MAX=168），供 0x90 导出使用。 */
uint16_t history_count(void)
{
    return s_count;
}

/* 按序号取一条：idx 0=最旧、count-1=最新；越界或 out 为 NULL 返回 0，成功返回 1。
 * out->ts 为 Unix 秒，out->val 为浓度×10（0.1 Bq/m³），无效=0xFFFF；
 * out->st 为采样时刻的模组工作状态（0/1/2/3，0xFF=未知，旧记录也是 0xFF）。 */
uint8_t history_get(uint16_t idx, hist_rec_t *out)
{
    if(idx >= s_count || out == NULL)
    {
        return 0;
    }
    *out = s_ring[idx];
    return 1;
}

/* 清空全部历史（上位机 0x8C）：擦除整个 8KB 历史区（两个 bank 一起），并复位 RAM
 * 环形、bank/slot/tick 与上一条时间戳；只碰 0x70000~0x71FFF，不动校准/SNV/Boot。 */
void history_clear(void)
{
    hist_flash_erase(0, HIST_FLASH_SIZE);
    s_count     = 0;
    s_bank      = 0;
    s_slot      = 0;
    s_tick      = 0;
    s_last_ts   = 0;
    s_last_valid = 0;
    memset(s_ring, 0, sizeof(s_ring));
}

/* 调试观测：0x94 D0=8 用。count=有效条数，bank/slot=当前写入位置，
 * wfail/efail=上电以来写入/擦除失败次数（含读回比对不一致），
 * wlast=最近一次写失败的 ROM 状态码（0xFF 表示"命令报成功但读回不一致"）。 */
void history_dbg_info(uint16_t *count, uint8_t *bank, uint16_t *slot,
                      uint16_t *wfail, uint16_t *efail, uint8_t *wlast)
{
    if(count) *count = s_count;
    if(bank)  *bank  = s_bank;
    if(slot)  *slot  = s_slot;
    if(wfail) *wfail = s_wr_fail;
    if(efail) *efail = s_er_fail;
    if(wlast) *wlast = s_wr_last;
}
