/********************************** (C) COPYRIGHT *******************************
 * File Name          : ble_name.c
 * Description        : 蓝牙名字存储实现（Data-Flash 单页 + RAM 缓存）。
 *
 *  Flash 0x72000 页记录 28 字节（4 字节对齐，EEPROM_WRITE 要求）：
 *      magic "BNM1"(4B LE) + len(1B) + name(18B) + chk(1B) + pad(4B)
 *  chk = len 与 name 全部字节累加和取反加一（低 8 位）。
 *
 *  地址换算与 history.c / sc7a26.c 相同：ROM 命令用区内偏移
 *  （绝对地址 - FLASH_ROM_MAX_SIZE，FLASH_ROM_MAX_SIZE = 0x70000）。
 *  EEPROM_ERASE/WRITE 耗时 <1ms，可在协议命令上下文直接调用。
 *******************************************************************************/
#include <string.h>
#include "ble_name.h"
#include "CH59x_common.h"       /* EEPROM_READ/WRITE/ERASE、FLASH_ROM_MAX_SIZE */

/* "BNM1" 小端 */
#define NAME_MAGIC      0x314D4E42u

typedef struct __attribute__((aligned(4)))
{
    uint32_t magic;
    uint8_t  len;
    char     name[BLE_NAME_MAX];
    uint8_t  chk;
    uint8_t  pad[4];
} name_rec_t;

static name_rec_t s_rec;                /* 4 字节对齐缓冲（EEPROM_WRITE 要求） */
static uint8_t    s_restart_req;        /* 待重建广播标志 */

/* 计算校验：len + name 全部字节求和取反加一 */
static uint8_t name_chk(const name_rec_t *r)
{
    const uint8_t *p = (const uint8_t *)&r->len;
    uint8_t sum = 0;
    uint8_t i;

    for(i = 0; i < (uint8_t)(1u + BLE_NAME_MAX); i++)
    {
        sum = (uint8_t)(sum + p[i]);
    }
    return (uint8_t)((uint8_t)(~sum) + 1u);
}

/* 校验通过返回 1，并把名字收尾清零（保证可当字符串用） */
static uint8_t rec_valid(void)
{
    if(s_rec.magic != NAME_MAGIC || s_rec.len == 0 || s_rec.len > BLE_NAME_MAX)
    {
        return 0;
    }
    if(s_rec.chk != name_chk(&s_rec))
    {
        return 0;
    }
    s_rec.name[s_rec.len] = '\0';
    return 1;
}

/* 上电调用一次：从 Data-Flash 载入已保存的名字；记录无效（出厂/损坏）时
 * 回落默认值 BLE_NAME_DEF。只填 RAM 不写 Flash——出厂态保持 Flash 全 FF。 */
void ble_name_init(void)
{
    memset(&s_rec, 0, sizeof(s_rec));
    EEPROM_READ(BLE_NAME_FLASH_BASE - FLASH_ROM_MAX_SIZE, &s_rec, sizeof(s_rec));

    if(!rec_valid())
    {
        memset(&s_rec, 0, sizeof(s_rec));
        s_rec.magic = NAME_MAGIC;
        s_rec.len   = BLE_NAME_DEF_LEN;
        memcpy(s_rec.name, BLE_NAME_DEF, BLE_NAME_DEF_LEN);
        s_rec.chk = name_chk(&s_rec);   /* 只填 RAM，不落 Flash：出厂态 Flash 保持全 FF */
    }
    s_restart_req = 0;
}

uint8_t ble_name_get(const uint8_t **name, uint8_t *len)
{
    (void)rec_valid();

    if(name != NULL)
    {
        *name = (const uint8_t *)s_rec.name;
    }
    if(len != NULL)
    {
        *len = s_rec.len;
    }
    return s_rec.len;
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
        if(name[i] < 0x20 || name[i] > 0x7E)    /* 只收可打印 ASCII */
        {
            return 1;
        }
    }

    memset(&s_rec, 0, sizeof(s_rec));
    s_rec.magic = NAME_MAGIC;
    s_rec.len   = len;
    memcpy(s_rec.name, name, len);
    s_rec.chk = name_chk(&s_rec);

    EEPROM_ERASE(BLE_NAME_FLASH_BASE - FLASH_ROM_MAX_SIZE, 4096);
    (void)EEPROM_WRITE(BLE_NAME_FLASH_BASE - FLASH_ROM_MAX_SIZE, &s_rec, sizeof(s_rec));
    /* RAM 已更新、本次上电必然生效；写失败（极少见）仅影响掉电保存 */
    return 0;
}

void ble_name_request_restart(void)
{
    s_restart_req = 1;
}

/* 取走并清除"待重建广播"标志：返回 1 表示该广播名字已改、需重建 scan response；
 * 调用方（peripheral）据此先停广播→换数据→重开。标志是电平式，取一次即清 0。 */
uint8_t ble_name_take_restart(void)
{
    uint8_t v = s_restart_req;

    s_restart_req = 0;
    return v;
}
