/********************************** (C) COPYRIGHT *******************************
 * File Name          : proto.h
 * Description        : 上位机通讯协议（BLE / USB / 调试串口统一使用本协议）。
 *
 *  ============ 帧格式（上下行同构，统一帧头 0xAA） ============
 *
 *    AA | CMD | STATUS | LEN | DATA(LEN 字节) | CHK
 *
 *    字节:    0      1       2      3    4..(3+LEN)    (4+LEN)
 *          +------+------+--------+-----+------------+------+
 *          | 0xAA | CMD  | STATUS | LEN | DATA...    | CHK  |
 *          +------+------+--------+-----+------------+------+
 *            帧头   命令   状态/有效  长度   数据区      校验
 *
 *    校验  CHK = (uint8_t)(~(CMD+STATUS+LEN+全部DATA 求和) + 1)
 *          —— 不含帧头 AA，覆盖帧头之后、CHK 之前的所有字节。
 *          即：CMD..DATA 与 CHK 相加（mod 256）= 0。
 *
 *    下行命令帧（上位机 -> 工装）:
 *        STATUS 固定填 0x00（固件忽略其值，但参与校验计算）
 *        常规命令 LEN = 5（DATA 区固定 D0..D4 五字节，用不到的填 0）
 *
 *    上行应答帧 STATUS:
 *        0x00 = 成功且数据有效
 *        0x01 = 参数非法 / 条件不满足
 *        0x02 = 命令不支持
 *        0xFF = 暂无有效数据（一般 LEN=0、不带 DATA 区；
 *               例外：0x86 无浓度时 LEN=1，仅带 1 字节模组工作状态）
 *
 *  ============ 命令集（上位机 -> 工装，查询/写入） ============
 *
 *   0x86  读氡气数据（LEN=5，参数忽略）
 *         两路平均都无效:  AA 86 FF 01 [模组状态] CHK
 *         任一路有效:      AA 86 00 06 [dec] [4h_H] [4h_L] [24h_H] [24h_L] [模组状态] CHK
 *               dec      小数位数（0/1/2，跟模组配置走），值 = 整数 / 10^dec
 *               4h/24h   两个滚动平均的原始整数，高字节在前；单路无效 = 0xFFFF
 *               模组状态 取自模组 0x86 应答帧 [7]（原预留字节），仅 RAM 保存：
 *                        0 = 模组正常        1 = 供电电源干扰大
 *                        2 = 模块检测电路故障 3 = 正在进行检测电路诊断
 *                        0xFF = 上电后尚未收到过模组 0x86 应答帧
 *               模组故障时浓度常常恰好无效，所以 STATUS=FF 也回这 1 字节，
 *               上位机仍能判断故障原因。旧版上位机按 LEN=5 解析时忽略 D5 即可。
 *   0x87  读工装状态（LEN=5，参数忽略）
 *         应答: AA 87 00 05 [unit] [ble] [usb] [alarm] [rsv] CHK
 *               unit     0 = Bq/m3, 1 = pCi/L（当前显示单位；pCi/L = Bq/m3 ÷ 37）
 *               ble/usb  0 = 未连接, 1 = 已连接
 *               alarm    0 = 正常, 1 = >= 预警阈值, 2 = >= 报警阈值
 *   0x88  写显示单位  D0 = 0(Bq/m3) / 1(pCi/L)
 *         应答: AA 88 [ST] 01 [unit] CHK     （ST=00 成功 / 01 参数非法；unit=当前值）
 *   0x89  写阈值  D0D1 = 预警阈值(Bq/m3, 高字节在前)
 *                D2D3 = 报警阈值(Bq/m3, 高字节在前)
 *         应答: AA 89 [ST] 04 [wH] [wL] [aH] [aL] CHK   （回显生效值）
 *         阈值写 Data-Flash 0x73000 掉电保存，上电自动恢复（无有效记录回落 150/400）
 *   0x8A  读阈值（LEN=5，参数忽略）
 *         应答: AA 8A 00 04 [wH] [wL] [aH] [aL] CHK
 *   0x8B  读/写蓝牙名字（原 0x8B 读历史已删除，导出统一走 0x90）
 *         读名字: 下行 LEN=0 空帧
 *                 应答: AA 8B 00 [LEN] [名字字节...] CHK
 *         写名字: 下行 DATA = 新名字，1~18 字节，全部可打印 ASCII(0x20~0x7E)
 *                 成功: AA 8B 00 [LEN] [回显新名字] CHK
 *                 非法: AA 8B 01 [LEN] [回显当前名字] CHK（超长等参数非法）
 *         写入成功后广播数据自动更新；改名在当前连接断开后重新广播时生效
 *         （APP 收到成功应答后主动断连、重扫即可看到新名字）。
 *         兼容保护：DATA 不像名字的 0x8B 帧（含不可打印字符，如旧版读
 *         历史的全 0 数据区）按"命令不支持"应答 AA 8B 02 00 CHK。
 *   0x8C  清空历史（LEN=5，参数忽略）
 *         应答: AA 8C 00 00 CHK
 *   0x8D  校时  D0..D3 = Unix 秒（大端），D4 = 0
 *         应答: AA 8D [ST] 04 [回显 t3 t2 t1 t0] CHK
 *         断电后工装时间丢失，上位机连接后应先发本命令；未校时
 *         期间历史记录不采样。
 *   0x8E  读时间（LEN=5，参数忽略）
 *         已校时:   AA 8E 00 04 [t3] [t2] [t1] [t0] CHK
 *         未校时:   AA 8E FF 00 CHK
 *   0x8F  立即采样一条（调试用，LEN=5，参数忽略）
 *         不等整小时，立刻用"当前时间 + 当前 4H 平均"写一条历史记录。
 *         应答: AA 8F [ST] 02 [总条数高] [总条数低] CHK
 *               ST 00 = 已写入；01 = 条件不满足（未校时 / 无氡气数据）
 *
 *   0x90  导出全部历史（历史记录唯一导出指令：一条命令推完全部）
 *         下行: AA 90 00 05 [D0..D4 保留位=0] CHK（数据区忽略；兼容旧版 LEN=0 空帧）
 *               标准命令帧: AA 90 00 05 00 00 00 00 00 6B
 *         没有记录: AA 90 FF 00 CHK（STATUS=FF 暂无数据）
 *         有记录:   不回确认帧，工装直接从最旧一条连续推送到最新一条，
 *                   收到命令后的第一帧就是包序 01 的数据帧。
 *         数据帧（APP 新格式，不走 STATUS/LEN 通用骨架）：
 *               AA 90 [包序] [总条数H] [总条数L] [当前包条数] [LEN] [记录0..N-1] CHK
 *               包序: 数据包从 01 开始每包 +1（APP 用于查漏包）
 *               总条数: 2 字节大端，本次导出的记录总数（= 0x82 事件里的总数）
 *               当前包条数: 1 字节，本包记录数 1~5
 *               LEN: 本帧记录区字节数 = 7 × 当前包条数
 *               每条记录 7 字节: [时间戳4B 大端] [浓度×10 2B 大端] [模组状态 1B]
 *               浓度单位 0.1 Bq/m³（实际值×10），无效 = FF FF
 *               模组状态: 0 正常 / 1 电源干扰 / 2 检测电路故障 / 3 诊断中
 *                         / FF 未知（含旧版无状态的历史记录），
 *                         取值同 0x86 应答 D5，是采样时刻的状态快照
 *               校验仍为"帧头之后、CHK 之前"全部字节求和取反加一
 *               帧总长 = 8 + 7×当前包条数（整帧 15~43 字节）
 *         全部推完后发 0x82"导出完成"事件帧：
 *               AA 82 00 04 [已发条数H] [已发条数L] [总数H] [总数L] CHK
 *         中止条件：断线 / 收到 0x8C / 收到新的 0x90。
 *         流控：固件按发送队列空余量逐块投递，队列满时自动等待，
 *         不会丢帧——但上位机必须持续取走数据，否则导出会停在半路。
 *
 *   其余命令码: 应答 AA CMD 02 00 CHK（STATUS=02 不支持）
 *   帧头错 / 长度超限 / 校验错的帧: 静默丢弃（proto_bad_frames 计数）
 *
 *   0x91  已移除（原三轴传感器平放校准）。固件现按"命令不支持"应答：
 *         AA 91 02 00 CHK。三轴校准功能仍保留在 sc7a26 驱动与 UI 中，
 *         但不再通过上位机命令触发；0x92 读姿态照常可用。
 *
 *   0x92  读三轴姿态（SC7A26，后台 20Hz 采样）
 *         有效:   AA 92 00 06 [XH][XL][YH][YL][ZH][ZL] CHK
 *                 X/Y/Z = 三轴加速度，int16 大端，单位毫 g
 *                 （按规格书灵敏度换算：±2g 档 So=0.061 mg/digit；
 *                   水平静止约 X0 Y0 Z+1000）
 *         无效:   AA 92 FF 00 CHK     （传感器未读到/初始化失败）
 *
 *   0x93  读温湿度（WHT20/AHT20，数据约 2s 一更）
 *         有效:   AA 93 00 04 [TH][TL][HH][HL] CHK
 *                 T = 温度 ×10，int16 大端（23.4°C -> 234，-5.2°C -> -52）
 *                 H = 湿度 ×10，int16 大端（45.6% -> 456）
 *         无效:   AA 93 FF 00 CHK
 *
 *   0x94  调试：子命令由 D0 选择（应答为纯文本行，不走帧格式）
 *         D0=0 三轴毫g "X a Y b Z c"（与 0x92 同缓存）
 *         D0=1 氡模组诊断 "RX n F m B k S s"（字节/好帧/坏帧计数；
 *              s = 最近一帧 0x86 应答的模组工作状态，取值同 0x86 D5，255 = 未知）
 *         D0=2 模组原始字节透传到 USB 开关（RAW ON/OFF）
 *         D0=3 RX 引脚电平采样 "H n L m"（50ms × 500 次）
 *         D0=5 震动门控观测 "T t M m W w"（净位移 mg / 是否门控 / 静默剩余拍）
 *         D0=6 震动上报观测 "VIB m a n b t c"（固件记账的最近触发窗口：
 *              a=轴掩码 b=拍数 c=上电累计发给模组的作废帧数；作废帧本身
 *              为固定内容 FF 01 B1 00x5，不携带窗口信息。产品不主动上报
 *              震动，需要对账时由上位机查询）
 *         D0=7 保留未用（原震动自动上报 USB 镜像开关已废弃，统一由 0x96 控制）
 *         D0=8 历史 Flash 健康观测 "HST c a b b s s w w e e"（a=有效条数
 *              b=写入 bank s=下一写入槽 w=写失败次数含读回比对不一致
 *              e=擦失败次数；掉电后历史丢失排查专用，见 history_dbg_info）
 *
 *   0x95  蓝牙开关（蓝牙总开关，
 *         串口/BLE 下发均可控制，与长按按键等效）
 *         下行: AA 95 00 01 D0 CHK   D0=0x00 关蓝牙 / D0=0x01 开蓝牙
 *               AA 95 00 00 CHK      空帧 = 切换（等效长按）
 *         应答: AA 95 00 01 S CHK    S = 执行后的状态 0x00 关 / 0x01 开
 *               非法参数(D0 非 0/1): AA 95 01 00 CHK（STATUS=01）
 *         关蓝牙时若有 BLE 连接，成功应答发出后再断开并停广播；
 *         幂等：请求状态与当前一致时只应答不动作。
 *
 *   0x96  震动上报开关（一条命令两个字节分别控制两个方向，RAM 易失，不落 Flash）
 *         下行: AA 96 00 02 D0 D1 CHK
 *               D0 = 1 允许向氡模组发作废帧（FF 01 B1 00x5），0 = 禁止；上电默认 1
 *               D1 = 1 允许向工装外发 0x83 震动事件帧，0 = 禁止；上电默认 0
 *               D0/D1 必须为 0 或 1，否则 STATUS=01
 *         应答: AA 96 00 02 D0 D1 CHK   （回显两个方向执行后的状态）
 *         两方向互相独立：可只发给模组、只发工装事件、都发或都不发；
 *         都不发时仍正常检测震动并记账（0x94 D0=6 可查），只是不外报。
 *
 *  ============ 事件上报帧（工装 -> 上位机，主动发送，非应答） ============
 *
 *   0x81  设备就绪事件。BLE: 手机写 CCCD 使能 notify 后发；
 *         USB: 枚举完成后延迟 1 秒发（等上位机打开串口）。
 *         连接期间不重复发；掉线重连会再发一次。调试串口不发本事件。
 *         帧: AA 81 00 05 [E0] [E1] [E2] [E3] [E4] CHK
 *             E0 = 事件码: 0x01 = 设备就绪
 *             E1 = 触发口: 0x01 = BLE, 0x02 = USB
 *             E2E3 = 固件版本（高.低，如 0x01 0x00 = v1.0）
 *             E4 = 时间有效标志: 0 = 未校时(需先发 0x8D), 1 = 已校时
 *         上位机收到后建议: 解析版本 -> 发 0x8D 校时 -> 进入巡检。
 *         老上位机不认识 0x81 忽略即可，不影响其他功能。
 *
 *   0x82  导出完成事件（0x90 推完最后一条后发）
 *         帧: AA 82 00 04 [已发H] [已发L] [总数H] [总数L] CHK
 *
 *   0x83  震动事件（回到 V2.1 之前的语义，作为产品级主动上报）
 *         触发：与向模组发作废帧同一节奏——radon_vib_poll 结算出一个
 *               震动窗口时发一帧；是否发由 0x96 D1 控制（上电默认关）。
 *         帧: AA 83 00 00 CHK（DATA 空通知，只表示"发生了一次震动"）
 *         通道：USB / BLE / 调试串口三口都发（广播，非应答）。
 *         详细轴掩码/拍数/累计帧数仍用 0x94 D0=6 查询，本事件不携带。
 *         老上位机不认识 0x83 直接忽略即可，不影响其他功能。
 *
 *  应答只发回"查询来源"的那个口（USB 查走 USB 回，BLE 查走 BLE 回，
 *  调试串口查走调试串口回）。
 *  应答入 gw_tx_ring 后由调用方置发送事件，与现有消费链路共用。
 *
 *  用法:
 *    proto_init();                       // 上电调用一次
 *    proto_feed(PROTO_PORT_USB, buf, n); // 各口收到数据时喂入
 *******************************************************************************/

#ifndef __PROTO_H
#define __PROTO_H

#include <stdint.h>

/* ---- 帧常量 ---- */
#define PROTO_FRAME_HEAD    0xAA        /* 统一帧头 */
#define PROTO_HDR_LEN       4           /* AA + CMD + STATUS + LEN */
#define PROTO_DATA_MAX      32          /* 单帧 DATA 区最大字节数（下行保护上限） */
#define PROTO_FRAME_MAX     (PROTO_HDR_LEN + PROTO_DATA_MAX + 1)   /* 37 */

/* 帧 = 帧头 + CMD + STATUS + LEN + DATA + CHK */
#define PROTO_FRAME_SIZE(len)   ((uint16_t)(PROTO_HDR_LEN + (uint16_t)(len) + 1u))

/* 命令码（上位机 -> 工装） */
#define PROTO_CMD_READ_DATA   0x86
#define PROTO_CMD_READ_STATUS 0x87
#define PROTO_CMD_WRITE_UNIT  0x88
#define PROTO_CMD_WRITE_TH    0x89
#define PROTO_CMD_READ_TH     0x8A
#define PROTO_CMD_BLE_NAME    0x8B   /* 读/写蓝牙名字（LEN=0 读；DATA=名字写，1~18B 可打印 ASCII） */
#define PROTO_CMD_CLEAR_HIST  0x8C
#define PROTO_CMD_SET_TIME    0x8D
#define PROTO_CMD_GET_TIME    0x8E
#define PROTO_CMD_SAMPLE_NOW  0x8F   /* 调试：立即采样一条历史记录 */
#define PROTO_CMD_EXPORT_HIST 0x90   /* 流式导出历史（一条命令推完全部） */
/* 0x91 已移除：原三轴平放校准命令，现按"不支持"应答（AA 91 02 00 CHK） */
#define PROTO_CMD_READ_ACCEL  0x92   /* 读三轴姿态（毫g） */
#define PROTO_CMD_READ_WTH    0x93   /* 读温湿度（×10） */
#define PROTO_CMD_DBG_ACCEL   0x94   /* 调试：D0 选子命令，应答为纯文本行（无帧头/校验） */
#define PROTO_CMD_BLE_SET     0x95   /* 蓝牙开关：D0=0 关 / D0=1 开 / 空帧切换 */
#define PROTO_CMD_VIB_CTRL    0x96   /* 震动上报开关：D0=向模组 / D1=向工装(0x83 事件) */

/* 事件上报帧（工装 -> 上位机，主动发送，非应答） */
#define PROTO_EVT_READY       0x81   /* 设备就绪事件命令码 */
#define PROTO_EVT_EXPORT_DONE 0x82   /* 导出完成事件命令码 */
#define PROTO_EVT_VIB         0x83   /* 震动事件（DATA 空通知，向工装三口广播） */
#define PROTO_EVT_CODE_READY  0x01   /* E0: 就绪 */
#define PROTO_PORT_EVT_BLE    0x01   /* E1: 触发口 = BLE */
#define PROTO_PORT_EVT_USB    0x02   /* E1: 触发口 = USB */
#define PROTO_FW_VER_HI       0x01   /* 固件版本高 */
#define PROTO_FW_VER_LO       0x00   /* 固件版本低 */

/* 0x90 数据帧每帧最多导出的记录条数（DATA ≤ 2+6*5=32 字节） */
#define PROTO_HIST_CHUNK_MAX  5

/* 0x90 数据帧总长上限（APP 新格式）：AA CMD 包序 总条数2B 条数 LEN + 记录35B + CHK = 8+35 */
#define PROTO_EXP_FRAME_MAX   (8u + 7u * PROTO_HIST_CHUNK_MAX)

/* 应答 STATUS 码 */
#define PROTO_ST_OK           0x00   /* 成功且数据有效 */
#define PROTO_ST_BAD_PARAM    0x01   /* 参数非法 / 条件不满足 */
#define PROTO_ST_UNSUPPORTED  0x02   /* 命令不支持 */
#define PROTO_ST_NO_DATA      0xFF   /* 暂无有效数据（约定 LEN=0） */

/* 数据无效时 4h/24h 单字段的填充值（0x86 部分有效场景） */
#define PROTO_VAL_INVALID     0xFFFF

/* 喂入端口（决定应答回哪个口）。
 * 每个端口有独立的帧解析状态机，多口并发发命令不会互相破坏。
 * 注意：0x81 就绪事件只会发到 USB / BLE（由调用方决定），
 *       调试口为纯被动读模型，不上报主动事件。 */
#define PROTO_PORT_USB        0
#define PROTO_PORT_BLE        1
#define PROTO_PORT_DBG        2       /* 调试串口 PB12/PB13 */
#define PROTO_PORT_COUNT      3

/* 上电清解析状态；阈值从 DataFlash 恢复（无有效记录回落默认 150 / 400 Bq/m3） */
void proto_init(void);

/* 喂入上位机发来的原始字节（USB / BLE 收数处调用，可在中断上下文） */
void proto_feed(uint8_t port, const uint8_t *data, uint16_t len);

/* 主动发送"设备就绪"事件帧（0x81）到指定口。
 * BLE: 在 CCCD 使能（手机订阅 notify）后调用；
 * USB: 枚举完成后延迟 1 秒调用（由 peripheral.c 的 SBP_USB_READY_EVT 控制）。
 * 帧入 gw_tx_ring 后需调用方置发送事件（Peripheral_KickTx）。 */
void proto_event_ready(uint8_t port);

/* ---- 震动上报开关（0x96）与事件 ----
 * proto_vib_mod_on()  : D0，1=允许向氡模组发作废帧（上电默认 1）
 * proto_vib_host_on() : D1，1=允许向工装外发 0x83 事件（上电默认 0）
 * peripheral.c 在 radon_vib_poll 结算出窗口后按这两个开关分别决定走向。 */
uint8_t proto_vib_mod_on(void);
uint8_t proto_vib_host_on(void);

/* 主动发送震动事件帧（0x83，DATA 空通知）到 USB/BLE/调试口三口。
 * 由 peripheral.c 在 proto_vib_host_on() 为真且结算出窗口时调用；
 * 帧入各口队列后需调用方置发送事件（Peripheral_KickTx）。 */
void proto_event_vib(void);

/* ---- 流式导出（0x90）----
 * proto_export_pump(): 由发送链路在"队列排空后"调用，投递下一块数据。
 *   返回 1 = 本次投递了内容（调用方应继续发包），0 = 无任务或队列仍满。
 * proto_export_abort(): 中止导出（断线 / 清空历史 / 新的查询时调用）。 */
uint8_t proto_export_pump(void);
void    proto_export_abort(void);
/* 当前导出会话的来源口（PROTO_PORT_xxx）；无会话时返回 0xFF。
 * 发送侧用它判断该由哪个口续投下一块数据。 */
uint8_t proto_export_port(void);

/* 诊断量 */
uint32_t proto_frames(void);        /* 正确处理的命令帧数 */
uint32_t proto_bad_frames(void);    /* 校验错/格式错丢弃的帧数 */

/* 阈值读写（Bq/m3）。UI 的变色分级直接读这两个值。
 * 写接口供协议层 0x89 使用，已在内部做 warn<=alarm 约束并落 DataFlash 掉电保存。 */
float    proto_warn_get(void);
float    proto_alarm_get(void);
void     proto_threshold_set(float warn, float alarm);

/* 应答帧构建（供单元测试与内部使用）
 *   cmd:  命令码（应答帧与命令帧同码）
 *   st:   STATUS 字节（PROTO_ST_xxx）
 *   data: DATA 区（可为 NULL，此时 len 必须为 0）
 *   len:  DATA 字节数（<= PROTO_DATA_MAX）
 *   out:  输出完整帧，容量至少 PROTO_FRAME_SIZE(len)
 *   返回: 帧总字节数 = PROTO_FRAME_SIZE(len) */
uint16_t proto_build_resp(uint8_t cmd, uint8_t st,
                          const uint8_t *data, uint8_t len, uint8_t *out);

#endif /* __PROTO_H */
