/********************************** (C) COPYRIGHT *******************************
 * File Name          : ui.h
 * Description        : TFT 状态界面（ST7735S 160x80 横屏）。
 *******************************************************************************/

#ifndef __UI_H
#define __UI_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* 初始化 TFT 并绘制静态界面，只在启动时调用一次 */
void ui_init(void);

/* 刷新动态字段（氡浓度 / 温湿度 / BLE 状态），每 500ms 调一次。
 * 内部做脏值比较，只重画变化的区域；温湿度 trigger/fetch 隔拍交替执行，
 * 数据 2s 更新一次，显示在数值区右侧栏。 */
void ui_refresh(void);
/* 三轴加速度 20Hz 节拍：每 50ms 调一次（peripheral.c 的 SBP_ACCEL_EVT）。
 * 读 SC7A26 并刷新主数值区（脏值比较，数据没动不重画）；
 * 诊断行（ID/STATUS）降频到 1s 一读，校准状态机保持 500ms 推进节奏。 */
void ui_accel_tick(void);

/* 按键回调
 *   单击 → 数据窗口 4H <-> 24H
 *   双击 → 切换氡气显示单位 Bq/m³ <-> pCi/L
 *   长按 → 断开蓝牙（在 peripheral_main.c 里注册，不由本模块提供） */
void ui_switch_range(void);
void ui_cycle_unit(void);

/* 氡气显示单位读写（0 = Bq/m³ 整数显示，1 = pCi/L 保留 1 位小数）。
 * 读：协议层 0x87 状态应答用；写：协议层 0x88 下发单位后调用，
 * 下个 UI 刷新周期（500ms）自动重画单位与大数字。 */
uint8_t ui_get_radon_unit(void);
void    ui_set_radon_unit(uint8_t unit);

/* ---- 传感器数据缓存读取（协议层 0x92 / 0x93 用） ----
 * 返回 1 = 缓存有效；0 = 无效（传感器未读到数据 / 校准进行中），
 * 无效时输出值全部置 0。数据来自 ui_refresh 的后台轮询缓存
 * （三轴约 1s 一更、温湿度约 2s 一更），读取本身不做任何 I2C 操作。 */
uint8_t ui_get_accel(int16_t *x, int16_t *y, int16_t *z);   /* 毫 g（±2g） */
uint8_t ui_get_th10(int16_t *t10, int16_t *h10);            /* ×10：23.4°C->234 */

/* ---- 震动异常检测（背景：震动会使氡模组脉冲计数异常增大，需检测上报；
 *       协议帧格式待定，先提供检测变量与查询接口） ----
 *
 * 判定分两段（方案 S = 姿态门控 + 变化量判据）：
 *
 *  1) 姿态门控：一阶低通跟踪重力矢量 g，每 1 秒窗看 g 相对窗口起点的
 *     "净位移"。拿起 / 放下 / 翻转 / 搬动时重力方向单向变化，净位移很快
 *     超过 UI_VIB_NET_TH_MG，判定为"正在移动"，静默 UI_VIB_MOVE_HOLD 拍；
 *     静默结束后重新建立基准，不会把移动过程当成震动。
 *     振动是往复运动，g 绕窗口起点打转，净位移很小，门保持打开——
 *     无论幅度多大、持续多久都不会误关门控（旧版按路径累计 Σ|Δg| 判，
 *     持续大幅振动会无限续期静默，导致"大幅振动反而检测不到"）。
 *
 *  2) 变化量判据：门控放行后，相邻两拍任一轴 |Δ| > UI_VIB_DELTA_MG，
 *     且**连续 UI_VIB_RUN_TH 拍超限**才确认抖动。加持续拍数条件滤单拍
 *     尖峰（实测：手机轻放桌面这类传导冲击常为单拍尖峰，20mg 阈值下
 *     也会触发；真实抖动是往复运动，连续多拍超限）。
 *
 * 采样中断（校准中/读失败）后重置基准，恢复首拍不误报；校准完成或
 * 重力估计重建后，先静置 UI_VIB_WARMUP 拍再开始判定。 */
#define UI_VIB_DELTA_MG     50    /* 抖动阈值（mg），任意一轴 |Δ| 超过即记 */
#define UI_VIB_RUN_TH       2     /* 确认抖动所需连续超限拍数（2 拍 = 100ms）。
                                   * 1 = 旧版行为（单拍即记）；加大可进一步
                                   * 压误触发，代价是漏掉更短促的真实抖动 */
#define UI_VIB_G_TAU        10    /* 重力低通系数：g += (raw-g)/10，τ≈0.5s @20Hz */
#define UI_VIB_TILT_WIN     20    /* 姿态变化统计窗（20 拍 = 1s） */
#define UI_VIB_NET_TH_MG    200   /* 窗末重力"净位移"超过此值 -> 判为移动（mg）。
                                   * 判净位移、不判路径累计：振动是往复运动，
                                   * g 绕窗口起点打转，净位移小（实测仿真：100mg@10Hz
                                   * ≈3、500mg@5Hz≈43、1000mg@3Hz≈101、1000mg@2Hz
                                   * ≈146、敲击≈72），门保持打开；拿起/翻转是重力
                                   * 方向单向变化（≈380~560），门关闭。若按旧的路径
                                   * 累计 Σ|Δg| 判，持续大幅振动每窗都超阈值，静默
                                   * 会被无限续期，导致"大幅振动反而检测不到" */
#define UI_VIB_MOVE_HOLD    40    /* 移动后静默拍数（40 拍 = 2s） */
#define UI_VIB_WARMUP       60    /* 上电/校准后预热拍数（60 拍 = 3s） */

uint8_t  ui_vib_event_take(void);   /* 自上次调用后发生过抖动 -> 1；调用即清窗口统计 */
uint8_t  ui_vib_mask(void);         /* 窗口触发轴：bit0=X bit1=Y bit2=Z（take 前读） */
uint32_t ui_vib_count(void);        /* 累计抖动拍数（20Hz 下 1 拍 = 50ms） */
uint8_t  ui_vib_active(void);       /* 最近一拍是否正在抖动 */
void     ui_vib_delta(int16_t *dx, int16_t *dy, int16_t *dz);
                                    /* 窗口各轴 |Δ| 最大那一拍的带符号值（mg，take 前读） */

/* 方案 S 的调试观测口（阈值整定用）：
 *   ui_vib_tilt()  -> 本统计窗内已累计的 Σ|Δg|（mg，窗末归零）
 *   ui_vib_gated() -> 1 = 当前被门控（预热中 or 移动静默中），此时不产生事件
 *   ui_vib_hold()  -> 移动静默剩余拍数（预热阶段不计入这里） */
uint16_t ui_vib_tilt(void);
uint8_t  ui_vib_gated(void);
uint16_t ui_vib_hold(void);

/* ---- 预留图片显示接口（供外部取模图片使用） ---------------------------
 *
 * 1) ui_draw_pic：单色位图（取模软件标准输出）
 *    取模设置：逐行式 / 横向取模、高位在前(MSB)、C 语言数组。
 *    数组大小 = h * (w+7)/8 字节，每行不足 8 位补齐到整字节。
 *
 * 2) ui_draw_pic_aa：2bit 抗锯齿掩膜（4 级透明度 0/35%/65%/100%）
 *    每像素 2bit，数组大小 = h * (w+3)/4 字节，高位在前。
 *    可用 tools/ 下的 gen_*.py 脚本生成。
 *
 * 任意时刻可调用（不限于 init），坐标为屏幕绝对坐标，颜色为 RGB565。 */
void ui_draw_pic(uint16_t x, uint16_t y, uint16_t w, uint16_t h,
                 const uint8_t *bmp, uint16_t fg, uint16_t bg);
void ui_draw_pic_aa(uint16_t x, uint16_t y, uint16_t w, uint16_t h,
                    const uint8_t *mask, uint16_t fg);

#ifdef __cplusplus
}
#endif

#endif /* __UI_H */
