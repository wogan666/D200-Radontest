# 氡气工装对接示例程序（STM32 版·库函数）

> 适用协议：《氡气检测工装通讯协议（对外版·简明）V1.1（2026-12-03）》
> 通道：UART（工装通讯串口 PB12/PB13，**9600-8N1**）或 USB 虚拟串口，帧格式完全一致
> 纯 C99、无动态内存、无平台依赖，任意 MCU 可移植

---

## 1. 文件清单

| 文件 | 说明 |
|---|---|
| `rn_lib.h` | 对外只有：**结果变量**（rn_ 开头）+ **一个解析函数 rn_parse()** + 发送组帧函数 |
| `rn_lib.c` | 核心实现（收帧状态机封装在内部），直接加进工程编译 |
| `main_stm32.c` | STM32 HAL 参考主程序：接线、中断收发、完整业务流（校时→巡检→震动事件→导出） |

## 2. 硬件连接

```
STM32                    氡气工装
PA9 (USART1_TX) ───────► PB12 (RXD1_)      注意 TX 接对方 RX
PA10(USART1_RX) ◄─────── PB13 (TXD1_)
GND ───────────────────── GND               必须共地
波特率 9600-8N1，无流控
```

> 工装侧另有氡模组口 PA4/PA5（也是 9600），别接错——对接上位机用的是 **PB12/PB13 通讯口**。
> 若走 USB：工装 Type-C 连主机枚举为虚拟串口，帧格式相同。

## 3. 三步接入（就这么简单）

**第 1 步：串口收到的字节喂给解析器**

```c
/* 逐字节中断方式：收到 1 字节调一次 */
void HAL_UART_RxCpltCallback(UART_HandleTypeDef *huart) {
    rn_parse(&rx_byte, 1);
    HAL_UART_Receive_IT(&huart1, &rx_byte, 1);
}
/* DMA/批量方式同理：收到一批调一次 rn_parse(buf, n)，粘包/拆包都支持 */
```

**第 2 步：要发命令就组帧发出去**

```c
uint8_t n = rn_build_read_radon();          /* 组好的帧在 rn_tx[] */
HAL_UART_Transmit(&huart1, rn_tx, n, 100);  /* 写串口即可 */
```

**第 3 步：读全局变量拿结果（float 已换算好，无需再管小数位/补码）**

```c
if (rn_radon_valid) {
    /* rn_radon_4h / rn_radon_24h：氡气浓度 Bq/m³ */
}
if (rn_th_valid) {
    /* rn_temp 温度 °C / rn_humi 湿度 %RH */
}
if (rn_acc_valid) {                         /* 0x92 三轴姿态，单位毫 g */
    /* rn_acc_x / rn_acc_y / rn_acc_z，水平静止约 0 / 0 / +1000 */
}
if (rn_vib) {                               /* 震动事件（需先开 0x96 D1） */
    rn_vib = 0;                             /* 处理完自己清 0 */
}
```

## 4. 结果变量速查

| 变量 | 含义 | 更新命令 |
|---|---|---|
| `rn_radon_4h` / `rn_radon_24h` | 氡气浓度 Bq/m³（float，含小数位） | 0x86 |
| `rn_radon_valid` | 浓度是否有效 | 0x86 |
| `rn_mod_status` | 模组工作状态（枚举，非位域）：0 正常 / 1 供电电源干扰大 / 2 模块检测电路故障 / 3 正在检测电路诊断 / 0xFF 上电后未收到模组应答 | 0x86 |
| `rn_temp` / `rn_humi` / `rn_th_valid` | 温度 °C / 湿度 %RH | 0x93 |
| `rn_acc_x` / `rn_acc_y` / `rn_acc_z` / `rn_acc_valid` | 三轴姿态（毫 g，水平静止约 0/0/+1000） | 0x92 |
| `rn_warn` / `rn_alarm` | 预警/报警阈值 Bq/m³ | 0x8A / 0x89 |
| `rn_gw_unit` | 显示单位 0=Bq/m³ 1=pCi/L | 0x87 / 0x88 |
| `rn_gw_ble` / `rn_gw_usb` / `rn_gw_alarm` | BLE连接 / USB连接 / 报警等级（0正常 1预警 2报警） | 0x87 |
| `rn_dev_time` / `rn_time_valid` | 设备时间（Unix 秒）/ 是否已校时 | 0x8E |
| `rn_ble_name` | 蓝牙名字（\0 结尾字符串） | 0x8B |
| `rn_ble_on` / `rn_ble_state_valid` | 蓝牙总开关执行后状态 | 0x95 |
| `rn_vib_to_mod` / `rn_vib_to_host` / `rn_vib_ctrl_valid` | 震动上报两方向状态（默认 1 / 0） | 0x96 |
| `rn_hist_ts/val/st[5]`、`rn_hist_cnt/pkg/total` | 历史数据（每包最多 5 条） | 0x90 |
| `rn_ready` | 收到 0x81 就绪事件（**仅 USB/BLE 通道发送**，UART 无上电上报） | 0x81 |
| `rn_export_done` / `rn_export_sent` | 历史导出完成（自己清 0） | 0x82 |
| `rn_vib` | 收到 0x83 震动事件（空通知，自己清 0；**需先开 0x96 D1**） | 0x83 |
| `rn_bad_frames` | 坏帧计数（诊断用） | — |
| `rn_rx_frames` | 已正确解析的帧总数（发命令前后比对，判断有无应答） | 任意 |

## 5. 发送函数速查

| 函数 | 对应命令 |
|---|---|
| `rn_build_read_radon()` | 0x86 读氡气 |
| `rn_build_read_status()` | 0x87 读工装状态 |
| `rn_build_set_unit(0/1)` | 0x88 写显示单位（0=Bq/m³ 1=pCi/L） |
| `rn_build_set_threshold(warn, alarm)` | 0x89 写阈值 |
| `rn_build_read_threshold()` | 0x8A 读阈值 |
| `rn_build_read_ble_name()` / `rn_build_write_ble_name("RD-200A")` | 0x8B 读/写蓝牙名 |
| `rn_build_sync_time(unix_sec)` | 0x8D 校时（连接后建议先发） |
| `rn_build_read_time()` | 0x8E 读设备时间 |
| `rn_build_export_history()` | 0x90 导出全部历史 |
| `rn_build_read_temp_hum()` | 0x93 读温湿度 |
| `rn_build_read_accel()` | 0x92 读三轴姿态（毫 g，20Hz 后台采样缓存） |
| `rn_build_ble_switch(0/1)` / `rn_build_ble_toggle()` | 0x95 蓝牙总开关 / 切换 |
| `rn_build_vib_ctrl(to_mod, to_host)` | 0x96 震动上报双开关 |
| `rn_build(cmd, data, len)` | 通用组帧（自定义命令） |

返回值 = 帧长度，把 `rn_tx[]` 前返回值个字节写串口即可；参数非法时返回 0（不组帧）。

## 6. 推荐时序

1. 连接后发 `rn_build_read_status()`（0x87）探测链路：UART 通道**没有** 0x81 上电上报（0x81 仅 USB/BLE 通道发送），应答会使 `rn_rx_frames` +1，200ms 无应答重发、最多 3 次
2. 发 `rn_build_sync_time()` 校时 → `rn_build_read_time()` 回读验证 `rn_time_valid==1`；未校时设备不采样历史。时间掉电不保存（软件 RTC），**每次上电都要重新校时**，建议长连接每 24h 重发一次校时；阈值改动已写入 FLASH 掉电保存，无需每次上电重写
3. 需要震动提示时发 `rn_build_vib_ctrl(1,1)` 打开 0x83 事件（RAM 状态，**每次上电都要重发**；只想给模组就 (1,0)，只想给自己就 (0,1)）
4. 循环巡检：每 5s 发 0x86 / 0x93（需要姿态再发 0x92），读全局变量
5. 按需发 0x90 导出历史：设备连续回数据包（每包更新 `rn_hist_*`），收完自动 `rn_export_done=1`。**无记录时设备不推数据包也不发 0x82**，只回一帧 `AA 90 FF 00` 应答——库已处理，此时 `rn_export_done` 同样置 1。**导出期间不要插入其它命令**（发新 0x90、清历史或断线都会中止导出，中止后 0x82 不会来，需自行超时兜底）

**每条命令发出后建议等 100ms 再发下一条**；发完 200ms 没应答可重发（最多重试 3 次）。

## 7. 常见坑（务必读一遍）

1. **0x90 历史数据帧是特殊格式**（AA 90 [包序] [总条数高][总条数低] [本包条数] [LEN] [记录..] CHK，记录区每条 7 字节）：帧结构差异库内部已处理，调用方**按下面两种方式之一取数据即可**：

   - **只要导出完成的时机**：等 `rn_export_done` 置 1 即可（此时刻 `rn_hist_*` 里只剩最后一包）；
   - **要收全全部历史**：导出过程中逐包取——每解析完一包，本包的 `rn_hist_cnt` 条记录已在 `rn_hist_ts/val/st[]`，**须在下一包到达前抄走**（下一包会覆盖）。判断"新包到达"：比对 `rn_hist_pkg` 是否变化（1 起始，逐包 +1）。

2. **浓度无效别当 0 用**：先看 `rn_radon_valid`；`rn_mod_status` 是枚举值（0/1/2/3/0xFF），不是位域，别按位判断
3. **下行帧 STATUS 固定 00**：库的组帧函数已填好，不要自己再填
4. **写蓝牙名成功后设备会断开 BLE**（约 0.5s）：串口/USB 侧不受影响；名字限 1~18 个可打印 ASCII，`rn_build_write_ble_name()` 非法时返回 0 不组帧
5. **0x83 震动事件默认收不到**：上电默认只给氡模组发，不外报；必须先 `rn_build_vib_ctrl(1,1)`。0x83 是**空通知**（DATA 为空，只表示"发生过一次"），不含轴/拍数；需要细节用 0x92 读三轴姿态
6. **0x95 关蓝牙不影响串口**：只断 BLE 连接并停广播，PB12/PB13 与 USB 照常通讯；再开用 `rn_build_ble_switch(1)`

## 8. 移植到其他 MCU

- 库只有两个依赖：`stdint.h` 和 `string.h`（memcpy/strlen），任何能编 C99 的环境都行
- 唯一要做的就是"串口收到的字节调 `rn_parse`、把 `rn_tx` 写出去"，51/Arduino/ESP32 通用
- `rn_tx[24]` 和解析内部缓冲都是静态分配，RAM 占用约 130 字节，8 位机也能跑
