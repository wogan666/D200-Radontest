/********************************** (C) COPYRIGHT *******************************
 * File Name          : uart_port.c
 * Description        : 外部 UART 透传端口实现。
 *
 *  通过 UART_PORT_USE 选择 UART0~UART3，UART_PIN_REMAP 选择引脚映射。
 *  接收中断里把数据交给 gw_dispatch(GW_SRC_UART) 分发。
 *******************************************************************************/

#include "uart_port.h"
#include "gateway.h"
#include "pin_config.h"
#include "peripheral.h"
#include "radon.h"
#include "CH59x_common.h"
#include "CH59x_uart.h"

/* ------------------------------------------------------------------
 * 端口选择（编译期）
 * ------------------------------------------------------------------ */
#if (UART_PORT_USE == 0)
  #define UART_DefInit        UART0_DefInit
  #define UART_BaudRateCfg    UART0_BaudRateCfg
  #define UART_INTCfg         UART0_INTCfg
  #define UART_ByteTrigCfg    UART0_ByteTrigCfg
  #define UART_SendString     UART0_SendString
  #define UART_RecvByte       UART0_RecvByte
  #define UART_GetLinSTA      UART0_GetLinSTA
  #define UART_GetITFlag      UART0_GetITFlag
  #define UART_IRQn           UART0_IRQn
  #define UART_IRQHandler     UART0_IRQHandler
  #define RB_PIN_UART_X       RB_PIN_UART0
#elif (UART_PORT_USE == 1)
  #define UART_DefInit        UART1_DefInit
  #define UART_BaudRateCfg    UART1_BaudRateCfg
  #define UART_INTCfg         UART1_INTCfg
  #define UART_ByteTrigCfg    UART1_ByteTrigCfg
  #define UART_SendString     UART1_SendString
  #define UART_RecvByte       UART1_RecvByte
  #define UART_GetLinSTA      UART1_GetLinSTA
  #define UART_GetITFlag      UART1_GetITFlag
  #define UART_IRQn           UART1_IRQn
  #define UART_IRQHandler     UART1_IRQHandler
  #define RB_PIN_UART_X       RB_PIN_UART1
#elif (UART_PORT_USE == 2)
  #define UART_DefInit        UART2_DefInit
  #define UART_BaudRateCfg    UART2_BaudRateCfg
  #define UART_INTCfg         UART2_INTCfg
  #define UART_ByteTrigCfg    UART2_ByteTrigCfg
  #define UART_SendString     UART2_SendString
  #define UART_RecvByte       UART2_RecvByte
  #define UART_GetLinSTA      UART2_GetLinSTA
  #define UART_GetITFlag      UART2_GetITFlag
  #define UART_IRQn           UART2_IRQn
  #define UART_IRQHandler     UART2_IRQHandler
  #define RB_PIN_UART_X       RB_PIN_UART2
#elif (UART_PORT_USE == 3)
  /* 注意：MRS 工程的 StdPeriphDriver 构建列表里只加了 CH59x_uart1.c，
   * 没有编入 CH59x_uart3.c，直接映射到 UART3_xxx 库函数会在链接时报
   * undefined reference to `UART3_INTCfg' / `UART3_SendString' 等。
   * 因此 uart_port 用到的 5 个函数在下面按 CH59x_uart3.c 原逻辑本地实现
   * （static，不占全局符号，日后把 uart3.c 加进工程也不会冲突，届时删除本段即可）。
   * GetLinSTA / GetITFlag / RecvByte 等在头文件里是寄存器宏，无需实现。 */
  #define UART_DefInit        uart3_def_init
  #define UART_BaudRateCfg    uart3_baud_rate_cfg
  #define UART_INTCfg         uart3_int_cfg
  #define UART_ByteTrigCfg    uart3_byte_trig_cfg
  #define UART_SendString     uart3_send_string
  #define UART_RecvByte       UART3_RecvByte
  #define UART_GetLinSTA      UART3_GetLinSTA
  #define UART_GetITFlag      UART3_GetITFlag
  #define UART_IRQn           UART3_IRQn
  #define UART_IRQHandler     UART3_IRQHandler
  #define RB_PIN_UART_X       RB_PIN_UART3
#else
  #error "UART_PORT_USE must be 0~3"
#endif

/* 单次从 FIFO 读取的最大字节数 */
#define UART_RX_CHUNK   64

/* ------------------------------------------------------------------
 * RX 引脚电平读取位（诊断用，仅 UART3：本项目氡气模组固定走 PA4/PA5）
 *   R32_Px_PIN 是 GPIO 输入寄存器，读它拿到的是引脚真实电平，
 *   与 UART 外设是否收到数据无关——用来分清"线是死的"还是"UART 没在收"。
 * ------------------------------------------------------------------ */
#if (UART_PORT_USE == 3)
  #if (UART_PIN_REMAP == 0)
    #define UART_RX_LEVEL_BIT()   (R32_PA_PIN & GPIO_Pin_4)
  #else
    #define UART_RX_LEVEL_BIT()   (R32_PB_PIN & GPIO_Pin_20)
  #endif
#endif

#if (UART_PORT_USE == 3)
/* ------------------------------------------------------------------
 * UART3 库函数本地实现（逻辑与 StdPeriphDriver/CH59x_uart3.c 完全一致）
 * ------------------------------------------------------------------ */
static void uart3_baud_rate_cfg(uint32_t baudrate)
{
    uint32_t x;

    x = 10 * GetSysClock() / 8 / baudrate;
    x = (x + 5) / 10;
    R16_UART3_DL = (uint16_t)x;
}

/* UART3 默认初始化（工程未编 CH59x_uart3.c，本地替代库函数）：默认 115200、开 FIFO 并清收发、
 * 触发点 4 字节、8N1、使能 TXD 中断。仅 UART_PORT_USE==3 编译；波特率随后被 uart_port_init()
 * 按 UART_BAUDRATE(9600) 覆盖、触发点改 1 字节，排查串口时别以这里的 115200 为准。 */
static void uart3_def_init(void)
{
    uart3_baud_rate_cfg(115200);
    /* FIFO 打开，触发点 4 字节 */
    R8_UART3_FCR = (2 << 6) | RB_FCR_TX_FIFO_CLR | RB_FCR_RX_FIFO_CLR | RB_FCR_FIFO_EN;
    R8_UART3_LCR = RB_LCR_WORD_SZ;
    R8_UART3_IER = RB_IER_TXD_EN;
    R8_UART3_DIV = 1;
}

/* 设置 UART3 接收 FIFO 触发点：只改 FCR 的 RB_FCR_FIFO_TRIG 字段（b<<6），保留 FIFO_EN 等其余位。
 * b 为 UARTByteTRIGTypeDef；uart_port_init() 用它把默认 4 字节改为 1 字节触发（模组口 9600）。 */
static void uart3_byte_trig_cfg(UARTByteTRIGTypeDef b)
{
    R8_UART3_FCR = (R8_UART3_FCR & ~RB_FCR_FIFO_TRIG) | (b << 6);
}

/* 使能/禁止 UART3 中断：ENABLE 时按位或进 IER 并置 MCR 的 INT_OE 打开中断输出，
 * DISABLE 时只清 IER（不回清 INT_OE）。uart_port_init() 用它开 RECV_RDY|LINE_STAT 接收中断。 */
static void uart3_int_cfg(FunctionalState s, uint8_t i)
{
    if(s)
    {
        R8_UART3_IER |= i;
        R8_UART3_MCR |= RB_MCR_INT_OE;
    }
    else
    {
        R8_UART3_IER &= ~i;
    }
}

/* UART3 阻塞发送：逐字节忙等 TX FIFO 未满（TFC != UART_FIFO_SIZE）再写 THR，不丢字节。
 * 无超时，FIFO 长期不腾空会死等；只发模组查询/震动作废等短帧，勿在中断里调用。 */
static void uart3_send_string(uint8_t *buf, uint16_t l)
{
    uint16_t len = l;

    while(len)
    {
        if(R8_UART3_TFC != UART_FIFO_SIZE)
        {
            R8_UART3_THR = *buf++;
            len--;
        }
    }
}
#endif /* UART_PORT_USE == 3 */

/* ------------------------------------------------------------------
 * 引脚 GPIO 模式配置
 *   根据 UART_PORT_USE + UART_PIN_REMAP 配置 RX 为输入、TX 为推挽输出。
 * ------------------------------------------------------------------ */
static void uart_pin_cfg(void)
{
#if (UART_PORT_USE == 0)
  #if (UART_PIN_REMAP == 0)
    GPIOB_ModeCfg(GPIO_Pin_4, GPIO_ModeIN_PU);        /* UART0 RX */
    GPIOB_ModeCfg(GPIO_Pin_7, GPIO_ModeOut_PP_5mA);   /* UART0 TX */
  #else
    GPIOA_ModeCfg(GPIO_Pin_15, GPIO_ModeIN_PU);       /* UART0 RX */
    GPIOA_ModeCfg(GPIO_Pin_14, GPIO_ModeOut_PP_5mA);  /* UART0 TX */
  #endif
#elif (UART_PORT_USE == 1)
  #if (UART_PIN_REMAP == 0)
    GPIOA_ModeCfg(GPIO_Pin_8, GPIO_ModeIN_PU);        /* UART1 RX */
    GPIOA_ModeCfg(GPIO_Pin_9, GPIO_ModeOut_PP_5mA);   /* UART1 TX */
  #else
    GPIOB_ModeCfg(GPIO_Pin_12, GPIO_ModeIN_PU);       /* UART1 RX */
    GPIOB_ModeCfg(GPIO_Pin_13, GPIO_ModeOut_PP_5mA);  /* UART1 TX */
  #endif
#elif (UART_PORT_USE == 2)
  #if (UART_PIN_REMAP == 0)
    GPIOA_ModeCfg(GPIO_Pin_6, GPIO_ModeIN_PU);        /* UART2 RX */
    GPIOA_ModeCfg(GPIO_Pin_7, GPIO_ModeOut_PP_5mA);   /* UART2 TX */
  #else
    GPIOB_ModeCfg(GPIO_Pin_22, GPIO_ModeIN_PU);       /* UART2 RX */
    GPIOB_ModeCfg(GPIO_Pin_23, GPIO_ModeOut_PP_5mA);  /* UART2 TX */
  #endif
#elif (UART_PORT_USE == 3)
  #if (UART_PIN_REMAP == 0)
    GPIOA_ModeCfg(GPIO_Pin_4, GPIO_ModeIN_PU);        /* UART3 RX */
    GPIOA_ModeCfg(GPIO_Pin_5, GPIO_ModeOut_PP_5mA);   /* UART3 TX */
  #else
    GPIOB_ModeCfg(GPIO_Pin_20, GPIO_ModeIN_PU);       /* UART3 RX */
    GPIOB_ModeCfg(GPIO_Pin_21, GPIO_ModeOut_PP_5mA);  /* UART3 TX */
  #endif
#endif
}

/* ------------------------------------------------------------------
 * 初始化
 * ------------------------------------------------------------------ */
void uart_port_init(void)
{
    /* 引脚 GPIO 模式 */
    uart_pin_cfg();

    /* 引脚重映射选择 */
    if(UART_PIN_REMAP)
    {
        R16_PIN_ALTERNATE |= RB_PIN_UART_X;
    }
    else
    {
        R16_PIN_ALTERNATE &= ~RB_PIN_UART_X;
    }

    UART_DefInit();
    UART_BaudRateCfg(UART_BAUDRATE);
    UART_ByteTrigCfg(UART_1BYTE_TRIG);
    UART_INTCfg(ENABLE, RB_IER_RECV_RDY | RB_IER_LINE_STAT);

    /* RX 脚加固：UART 外设初始化之后再显式锁一次"上拉 + 输入 + 无下拉"。
     *   原因：RX 线一旦丢了内部上拉、又刚好有外部弱下拉（或悬空），静态电平
     *   会落到 0V 附近，UART 看到的是"永远低电平"，表现为一个字节都收不到，
     *   而用万用表量只会觉得"引脚是 0V，像坏了"。这里保证上拉位一定被置上，
     *   即使别的地方（其他驱动/引脚复用切换）先把它清掉，也会被这一步拉回来。 */
#if (UART_PORT_USE == 3)
  #if (UART_PIN_REMAP == 0)
    R32_PA_PU     |=  GPIO_Pin_4;        /* 上拉 */
    R32_PA_PD_DRV &= ~GPIO_Pin_4;        /* 无下拉（DIR=输入时该位是下拉使能） */
    R32_PA_DIR    &= ~GPIO_Pin_4;        /* 输入 */
  #else
    R32_PB_PU     |=  GPIO_Pin_20;
    R32_PB_PD_DRV &= ~GPIO_Pin_20;
    R32_PB_DIR    &= ~GPIO_Pin_20;
  #endif
#endif

    /* 使能中断 */
    PFIC_EnableIRQ(UART_IRQn);
}

/* ------------------------------------------------------------------
 * 接收中断：把收到的数据交给网关分发，并唤醒发送任务
 * ------------------------------------------------------------------ */
/* 模组口 UART3（PA4/PA5，9600）接收/线路状态中断；本宏在 UART_PORT_USE==3 时展开为 UART3_IRQHandler。
 * 读 LinSTA 清错误标志后读空 FIFO（最多 64 字节），直接 radon_feed() 逐字节解析氡气帧并 gw_dispatch 记账。
 * 标志靠读 LinSTA + 读空 FIFO 清除；解析纯内存、不 Kick 事件，结果缓存由 500ms 周期事件取用。
 * 与调试口不同：gw_dispatch(GW_SRC_UART) 默认路由 NONE，不透传、不发主动事件。 */
__INTERRUPT
__HIGH_CODE
void UART_IRQHandler(void)
{
    uint8_t  buf[UART_RX_CHUNK];
    uint16_t n = 0;

    /* 读线路状态，清错误标志 */
    (void)UART_GetLinSTA();

    /* 读取 FIFO 中所有可用字节 */
    while((UART_GetLinSTA() & STA_RECV_DATA) && (n < UART_RX_CHUNK))
    {
        buf[n++] = UART_RecvByte();
    }

    if(n)
    {
        /* 先喂给氡气解析器（纯内存操作，不阻塞中断）。
         * gw_dispatch 当前路由为 NONE，仅统计收发字节，不透传；
         * 调试传感器时可用 gw_set_route(GW_SRC_UART, GW_DST_USB|GW_DST_BLE) 临时打开。 */
        radon_feed(buf, n);

        gw_dispatch(GW_SRC_UART, buf, n);
    }
}

/* ------------------------------------------------------------------
 * 直接发送（不走路由队列）
 * ------------------------------------------------------------------ */
void uart_port_send(const uint8_t *data, uint16_t len)
{
    if(len && data)
    {
        UART_SendString((uint8_t *)data, len);
    }
}

/* ------------------------------------------------------------------
 * RX 引脚电平诊断
 *   直接读 GPIO 输入寄存器（不经过 UART 外设），用于判断线上到底是什么状态：
 *     1 = 高电平（串口空闲态，正常）
 *     0 = 低电平（线被外部拉死 / 对方正在发数据 / 有短路到地）
 * ------------------------------------------------------------------ */
uint8_t uart_port_rx_level(void)
{
#if (UART_PORT_USE == 3)
    return UART_RX_LEVEL_BIT() ? 1 : 0;
#else
    return 0;       /* 其他端口未做诊断支持（本项目只用 UART3） */
#endif
}

/* 忙采样 RX 脚：每隔 us_per 微秒采一次，共 cnt 次。
 * 返回高电平次数，*lows 回填低电平次数。
 * 典型用法 100us × 500 次 = 50ms 窗口：
 *   空闲线 → 高比例接近 100%；9600bps 连续数据 → 低比例约 30%~50%；
 *   线被拉死 → 低比例 100%。 */
uint16_t uart_port_rx_sample(uint16_t us_per, uint16_t cnt, uint16_t *lows)
{
    uint16_t hi = 0;
    uint16_t lo = 0;

    while(cnt--)
    {
        if(uart_port_rx_level()) hi++;
        else                     lo++;
        DelayUs(us_per);
    }

    if(lows)
    {
        *lows = lo;
    }
    return hi;
}

/* ------------------------------------------------------------------
 * 轮询发送：从 UART 目标队列取数据发出
 * ------------------------------------------------------------------ */
uint16_t uart_port_poll(void)
{
    uint8_t  buf[UART_RX_CHUNK];
    uint16_t n;

    n = gw_tx_peek(GW_DST_IDX_UART, buf, sizeof(buf));
    if(n)
    {
        UART_SendString(buf, n);
        gw_tx_drop(GW_DST_IDX_UART, n);
        gw_uart_tx_bytes += n;
    }
    return n;
}
