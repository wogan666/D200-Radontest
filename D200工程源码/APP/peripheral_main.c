/********************************** (C) COPYRIGHT *******************************
 * File Name          : peripheral_main.c
 * Description        : 工程入口：时钟 / BLE 协议栈 / USB CDC / TFT 初始化。
 *******************************************************************************/

#include "CONFIG.h"
#include "HAL.h"
#include "peripheral.h"
#include "usb_cdc.h"
#include "uart_port.h"
#include "uart_dbg.h"
#include "gateway.h"
#include "proto.h"
#include "history.h"
#include "key_drv.h"
#include "ui.h"
#include "radon.h"
#include "wth20.h"
#include "sc7a26.h"

__attribute__((aligned(4))) uint32_t MEM_BUF[BLE_MEMHEAP_SIZE / 4];

#if(defined(BLE_MAC)) && (BLE_MAC == TRUE)
const uint8_t MacAddr[6] = {0x84, 0xC2, 0xE4, 0x03, 0x02, 0x02};
#endif

/*********************************************************************
 * @fn      Main_Circulation
 * @brief   主循环：只跑 TMOS，数据转发全部在事件里完成。
 *********************************************************************/
__HIGH_CODE
__attribute__((noinline))
void Main_Circulation(void)
{
    while(1)
    {
        TMOS_SystemProcess();
    }
}

/*********************************************************************
 * @fn      main
 *********************************************************************/
int main(void)
{
#if(defined(DCDC_ENABLE)) && (DCDC_ENABLE == TRUE)
    PWR_DCDCCfg(ENABLE);
#endif
    SetSysClock(CLK_SOURCE_PLL_60MHz);
#if(defined(HAL_SLEEP)) && (HAL_SLEEP == TRUE)
    GPIOA_ModeCfg(GPIO_Pin_All, GPIO_ModeIN_PU);
    GPIOB_ModeCfg(GPIO_Pin_All, GPIO_ModeIN_PU);
#endif

    /* 氡气解析器先清零，UI 首帧会读它判断是否已有数据 */
    radon_init();

    /* 上位机协议层：解析状态机 + 阈值默认值（150 / 400 Bq/m3） */
    proto_init();

    /* 历史记录：扫描 Data-Flash 恢复掉电前的最近 7 天数据（毫秒级） */
    history_init();

    /* TFT 放在最前面：只依赖系统时钟，不依赖 BLE / USB / UART。
     * 这样即使后面协议栈初始化有问题，也能先看到界面，
     * 用来区分"屏幕驱动问题"和"程序死在后面"。 */
    ui_init();

    gw_init();

    /* 外部 UART 先初始化，接收中断立即可用 */
    uart_port_init();

    /* 调试串口（UART1 → PB12/PB13，独立于模组口）：被动应答上位机命令。
     * 与模组口同时工作，两路互不影响。 */
    uart_dbg_init();

    /* USB CDC 先初始化，使能 D+ 上拉让主机尽早开始枚举 */
    usb_cdc_init();

    /* 温湿度传感器（软件 I2C，引脚见 pin_config.h 的 WTH20_*）。
     * 内部有 100ms 上电等待，失败不影响其它功能，界面显示 "--.-" */
    (void)wth20_init();

    /* 三轴加速度传感器 SC7A26（独立软件 I2C，PB14/PB15，见 pin_config.h 的 SC7A26_*）。
     * 失败不影响其它功能，界面加速度显示 "--" */
    (void)sc7a26_init();

    CH59x_BLEInit();
    HAL_Init();
    GAPRole_PeripheralInit();
    Peripheral_Init();

    /* 按键初始化 + 回调注册
     *   单击：数据窗口 4H <-> 24H（主数值切到探头上报的对应平均值）
     *   双击：切换氡气显示单位 Bq/m3 <-> pCi/L
     *   长按：切换蓝牙总开关（关 = 断连接 + 停广播 + 图标消失；
     *         开 = 重新广播，未连接闪烁、连接白色常亮）
     */
    key_init();
    key_set_callback(ui_switch_range, ui_cycle_unit, Peripheral_BleToggle);

    Main_Circulation();
}

/******************************** endfile @ main ******************************/
