/********************************** (C) COPYRIGHT *******************************
 * File Name          : key.c
 * Description        : 按键驱动实现：状态机检测单击 / 双击 / 长按。
 *
 *  时序参数（在 key_scan 调用周期为 20ms 时）：
 *    消抖   : 20ms
 *    长按   : 1000ms
 *    双击间隔: 300ms
 *  若 key_scan 周期改变，参数会按比例缩放。
 *******************************************************************************/

#include "key_drv.h"
#include "pin_config.h"
#include "CH59x_common.h"
#include "CH59x_gpio.h"

/* ------------------------------------------------------------------
 * 端口选择（编译期）
 * ------------------------------------------------------------------ */
#if (KEY_PORT == GPIOA)
  #define KEY_GPIO_ModeCfg    GPIOA_ModeCfg
  #define KEY_GPIO_Read       GPIOA_ReadPortPin
#elif (KEY_PORT == GPIOB)
  #define KEY_GPIO_ModeCfg    GPIOB_ModeCfg
  #define KEY_GPIO_Read       GPIOB_ReadPortPin
#else
  #error "KEY_PORT must be GPIOA or GPIOB"
#endif

/* ------------------------------------------------------------------
 * 时序参数（单位：key_scan 调用次数）
 *   key_scan 每 20ms 调用一次，所以：
 *     20ms / 20 = 1 次   → 消抖 1 次
 *     3000ms / 20 = 150  → 长按 150 次
 *     300ms / 20 = 15    → 双击间隔 15 次
 * ------------------------------------------------------------------ */
#define KEY_DEBOUNCE_CNT    1       /* 消抖 */
#define KEY_LONG_PRESS_CNT  150     /* 长按阈值 (3000ms) */
#define KEY_DOUBLE_GAP_CNT  15      /* 双击最大间隔 (300ms) */

/* 状态机 */
typedef enum
{
    KEY_IDLE = 0,       /* 空闲，等待按下 */
    KEY_DEBOUNCE,       /* 按下消抖 */
    KEY_PRESSED,        /* 已按下，计时判断长按 */
    KEY_WAIT_RELEASE,   /* 长按/双击触发后，等待释放 */
    KEY_WAIT_DOUBLE     /* 短按释放后，等待第二下 */
} key_state_t;

static key_state_t  key_state = KEY_IDLE;
static uint16_t     key_timer = 0;        /* 按下持续计数 */
static uint16_t     key_wait_timer = 0;   /* 双击等待计数 */
static uint8_t      key_click_cnt = 0;    /* 已短按次数 */

static key_event_cb_t cb_single = NULL;
static key_event_cb_t cb_double = NULL;
static key_event_cb_t cb_long   = NULL;

/* ------------------------------------------------------------------
 * 读取按键是否按下
 * ------------------------------------------------------------------ */
static uint8_t key_is_pressed(void)
{
#if (KEY_ACTIVE_LOW)
    return (KEY_GPIO_Read(KEY_PIN) == 0) ? 1 : 0;
#else
    return (KEY_GPIO_Read(KEY_PIN) != 0) ? 1 : 0;
#endif
}

/* ------------------------------------------------------------------
 * 初始化
 * ------------------------------------------------------------------ */
void key_init(void)
{
    KEY_GPIO_ModeCfg(KEY_PIN, GPIO_ModeIN_PU);
    key_state = KEY_IDLE;
    key_timer = 0;
    key_wait_timer = 0;
    key_click_cnt = 0;
}

/* ------------------------------------------------------------------
 * 注册回调
 * ------------------------------------------------------------------ */
void key_set_callback(key_event_cb_t single_click,
                      key_event_cb_t double_click,
                      key_event_cb_t long_press)
{
    cb_single = single_click;
    cb_double = double_click;
    cb_long   = long_press;
}

/* ------------------------------------------------------------------
 * 扫描（周期调用）
 * ------------------------------------------------------------------ */
void key_scan(void)
{
    uint8_t pressed = key_is_pressed();

    switch(key_state)
    {
        case KEY_IDLE:
            if(pressed)
            {
                key_state = KEY_DEBOUNCE;
                key_timer = 0;
            }
            break;

        case KEY_DEBOUNCE:
            key_timer++;
            if(key_timer >= KEY_DEBOUNCE_CNT)
            {
                if(pressed)
                {
                    if(key_click_cnt == 1)
                    {
                        /* 第二下确认 → 双击 */
                        if(cb_double) cb_double();
                        key_click_cnt = 0;
                        key_state = KEY_WAIT_RELEASE;
                    }
                    else
                    {
                        /* 第一下按下，进入计时 */
                        key_state = KEY_PRESSED;
                        key_timer = 0;
                    }
                }
                else
                {
                    /* 抖动，忽略 */
                    key_state = KEY_IDLE;
                    key_click_cnt = 0;
                }
            }
            break;

        case KEY_PRESSED:
            key_timer++;
            if(!pressed)
            {
                /* 短按释放，等待双击 */
                key_click_cnt = 1;
                key_state = KEY_WAIT_DOUBLE;
                key_wait_timer = 0;
            }
            else if(key_timer >= KEY_LONG_PRESS_CNT)
            {
                /* 长按触发 */
                if(cb_long) cb_long();
                key_state = KEY_WAIT_RELEASE;
            }
            break;

        case KEY_WAIT_RELEASE:
            if(!pressed)
            {
                key_state = KEY_IDLE;
                key_click_cnt = 0;
            }
            break;

        case KEY_WAIT_DOUBLE:
            key_wait_timer++;
            if(pressed)
            {
                /* 第二下按下 */
                key_state = KEY_DEBOUNCE;
                key_timer = 0;
            }
            else if(key_wait_timer >= KEY_DOUBLE_GAP_CNT)
            {
                /* 超时，确认单击 */
                if(cb_single) cb_single();
                key_click_cnt = 0;
                key_state = KEY_IDLE;
            }
            break;

        default:
            key_state = KEY_IDLE;
            break;
    }
}
