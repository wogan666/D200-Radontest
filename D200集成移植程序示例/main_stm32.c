/*******************************************************************************
 * main_stm32.c —— STM32 对接氡气工装参考示例（HAL 库·库函数版）
 *
 * 硬件连接（工装通讯串口）：
 *
 *   STM32                氡气工装
 *   PA9(USART1_TX) ────► PB12 (RXD1_)      注意 TX 接对方的 RX
 *   PA10(USART1_RX) ◄──── PB13 (TXD1_)
 *   GND ─────────────────── GND             必须共地
 *   波特率 9600-8N1，无流控
 *
 * CubeMX 配置：USART1 异步 9600-8N1，NVIC 使能 USART1 中断（逐字节接收即可，
 *              数据量大可换 DMA+空闲中断，收到一批调一次 rn_parse 效果相同）
 *
 * 全部用法就三句话：
 *   1. 串口收到的字节 → rn_parse() —— 解析结果自动落在 rn_ 开头的全局变量
 *   2. 要发命令      → rn_build_xxx() —— 把 rn_tx[] 前"返回值"字节写串口
 *   3. 事件看标志位  → rn_ready / rn_export_done / rn_vib（处理完自己清 0）
 *      注意：0x81 就绪事件仅 USB/BLE 通道发送，UART 通道无上电上报，
 *      探测链路直接发 0x87 并看 rn_rx_frames 是否增加；
 *      0x83 震动事件三通道都发（含 UART），但要先发 0x96 打开 D1（上电默认关）。
 *
 * 编译：把 rn_lib.c / rn_lib.h 加入工程，本文件放 main 同级做参考。
 * 按你的芯片系列改 include（f1xx/f4xx/l4xx/g0xx...）与外设句柄名。
 ******************************************************************************/
#include <stdio.h>
#include <string.h>
#include "stm32f1xx_hal.h"
#include "rn_lib.h"

extern UART_HandleTypeDef huart1;
extern void SystemClock_Config(void);   /* CubeMX 生成 */
extern void MX_GPIO_Init(void);
extern void MX_USART1_UART_Init(void);

/* ==========================================================
 * 串口收发参考实现（发送可按需改为 DMA / 中断方式）
 * ========================================================== */

/* 接收：开一次逐字节中断，收到 1 字节就喂解析器 */
static uint8_t s_rx_byte;

static void rx_start(void)
{
    HAL_UART_Receive_IT(&huart1, &s_rx_byte, 1);
}

/* HAL 回调（CubeMX 工程里如果已有此函数，把 rn_parse 一行抄进去即可） */
void HAL_UART_RxCpltCallback(UART_HandleTypeDef *huart)
{
    if (huart == &huart1) {
        rn_parse(&s_rx_byte, 1);        /* ← 就这一行：喂解析器 */
        HAL_UART_Receive_IT(&huart1, &s_rx_byte, 1);
    }
}

/* 发送：组帧 + 写串口，两行 */
static void send_cmd(uint8_t n)         /* n = rn_build_xxx() 的返回值 */
{
    HAL_UART_Transmit(&huart1, rn_tx, n, 100);
}

/* ---- printf 重定向（示例里用 printf 打印结果，移植时二选一）----
 * Keil AC5/AC6：加上面的 int fputc(int ch, FILE *f)，勾选 MicroLIB
 * 或不勾则重实现 int _write / __io_putchar 视工具链而定。
 * GCC(STM32CubeIDE)：printf 浮点(%f)默认被裁剪，链接选项需加
 *   -u _printf_float ；否则 %.1f 打不出数字。
 * 如果你的工程不打算用 printf，直接把示例里的 printf 换成自己的
 * 日志发送函数即可——rn_lib 本身不用 printf。 */
#include <stdio.h>
int fputc(int ch, FILE *f)
{
    (void)f;
    HAL_UART_Transmit(&huart1, (uint8_t *)&ch, 1, 100);
    return ch;
}

/* ==========================================================
 * 业务主流程（对应协议文档 5.2 推荐时序）
 * ========================================================== */
int main(void)
{
    uint16_t probe_base;                 /* 探测前的帧计数 */
    uint8_t  tries;
    uint32_t last_poll = 0;

    HAL_Init();
    SystemClock_Config();
    MX_GPIO_Init();
    MX_USART1_UART_Init();
    rx_start();

    /* ① 探测设备：UART 通道上电没有 0x81 上报，直接发 0x87 探测，
     *    收到任何合法应答 rn_rx_frames 会 +1，最多重试 3 次 */
    probe_base = rn_rx_frames;
    for (tries = 0; tries < 3 && rn_rx_frames == probe_base; tries++) {
        send_cmd(rn_build_read_status());
        HAL_Delay(200);
    }
    if (rn_rx_frames == probe_base) {
        /* 3 次无应答：检查接线/波特率/供电，也可继续往下跑 */
    }

    /* ② 校时（用 RTC/网络时间填 Unix 秒；这里用上电时刻示意） */
    send_cmd(rn_build_sync_time(1763606400u));      /* 2026-11-20 00:00:00 */

    /* ③ 回读设备时间验证 */
    HAL_Delay(100);
    send_cmd(rn_build_read_time());
    HAL_Delay(100);
    /* rn_dev_time / rn_time_valid 已更新 */

    /* ④ 写阈值示例：预警 150 / 报警 400 Bq/m³ */
    send_cmd(rn_build_set_threshold(150, 400));
    HAL_Delay(100);

    /* ⑤ 打开震动事件上报：D0=1 保留"向氡模组发作废帧"，
     *    D1=1 让工装外发 0x83 事件（上电默认 D1=0，不打开收不到震动）。
     *    两方向独立：只想给模组就 (1,0)，只想给自己就 (0,1)。
     *    注意 0x96 是 RAM 状态，掉电恢复默认 1/0，每次上电需重新下发。 */
    send_cmd(rn_build_vib_ctrl(1, 1));
    HAL_Delay(100);

    /* 蓝牙总开关示例（按需启用）：0=关 1=开，空帧 rn_build_ble_toggle() 等效长按。
     * 关蓝牙不影响本串口通讯，只是断开 BLE 并停广播。 */
    /* send_cmd(rn_build_ble_switch(0)); */

    /* ⑥ 主循环：每 5 秒拉一次浓度 + 温湿度 + 三轴姿态，直接读全局变量
     *    注意：0x90 历史导出期间（发出 0x90 到 rn_export_done=1 之间）
     *    不要插入巡检等其它命令，否则导出会被设备中止且不再发 0x82 */
    for (;;) {
        /* ---- 震动事件（0x83）：空通知，只表示"发生过一次" ---- */
        if (rn_vib) {
            rn_vib = 0;                 /* 标志自己清 0 */
            printf("检测到震动事件\r\n");
            /* 这里可以做：点亮 LED / 蜂鸣 / 记录日志 / 上报平台…… */
        }

        if (HAL_GetTick() - last_poll >= 5000) {
            last_poll = HAL_GetTick();

            send_cmd(rn_build_read_radon());
            HAL_Delay(100);
            send_cmd(rn_build_read_temp_hum());
            HAL_Delay(100);
            send_cmd(rn_build_read_accel());    /* 0x92 三轴姿态（毫 g） */
            HAL_Delay(100);

            /* ↓↓↓ 解析结果都在全局变量里，直接读取即可 ↓↓↓ */
            if (rn_radon_valid) {
                printf("4h=%.1f  24h=%.1f Bq/m3  模组状态=%u\r\n",
                       rn_radon_4h, rn_radon_24h, rn_mod_status);
            } else {
                printf("氡气数据无效，模组状态=%u\r\n", rn_mod_status);
            }
            if (rn_th_valid) {
                printf("温度=%.1f°C  湿度=%.1f%%RH\r\n", rn_temp, rn_humi);
            }
            /* 三轴姿态：水平静止约 X0 Y0 Z+1000（±2g 档，单位毫 g）。
             * 可用于倾角/翻转判断；震动细节也是靠这里读，0x83 只是"发生过"通知 */
            if (rn_acc_valid) {
                printf("X=%d  Y=%d  Z=%d mg\r\n", rn_acc_x, rn_acc_y, rn_acc_z);
            } else {
                printf("三轴姿态无效（传感器未读到）\r\n");
            }
        }

        /* ⑦ 历史导出（按需触发，例如每 10 分钟或按键）：
         *    发 0x90 后设备会连续回多包数据帧（rn_hist_xxx 逐包更新），
         *    全部发完后设备回 0x82 事件 → rn_export_done 置 1 */
        /* send_cmd(rn_build_export_history()); */
        if (rn_export_done) {
            rn_export_done = 0;         /* 标志自己清 0 */
            printf("历史导出完成：已发 %u / 共 %u 条\r\n",
                   rn_export_sent, rn_hist_total);
        }
    }
}
