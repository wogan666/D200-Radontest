# -*- coding: utf-8 -*-
"""生成《D200-BLE 氡气检测工装 产品技术文档》Word 文档（python-docx）。

用法：python tools/gen_spec_docx.py
输出：<工程根>/D200-BLE氡气检测工装产品技术文档_V1.1.docx

内容来源（全部为项目内权威资料，不臆造）：
  - ch592_gateway/docs/协议帧说明.md（协议帧、命令、事件、承载层）
  - 程序示例/README.md（对接参数、结果变量、推荐时序）
  - APP/include/pin_config.h、Profile/ble_usb_service.c、Driver/usb_cdc.c
  - 各驱动头文件 radon.h / sc7a26.h / wth20.h / history.h / ble_name.h
面向集成/二次开发客户，仅含对外接口与参数；不含产线调试与内部实现细节。
缺失的硬件指标（供电/尺寸/精度/环境等）统一标注"待确认"，不填臆测值。
排版复用 gen_proto_docx.py 的工具函数，风格与协议手册一致。
"""
import os
import sys

from docx.enum.section import WD_SECTION
from docx.enum.text import WD_BREAK, WD_ALIGN_PARAGRAPH
from docx.oxml import OxmlElement
from docx.oxml.ns import qn
from docx.shared import Cm, Pt, RGBColor

# 复用同目录排版工具（Doc / set_run_font / add_field / para_bottom_border / table_borders 等）
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import gen_proto_docx as G

Doc = G.Doc
set_run_font = G.set_run_font
add_field = G.add_field
para_bottom_border = G.para_bottom_border
table_borders = G.table_borders
cell_margins = G.cell_margins
shade = G.shade
keep_row_header = G.keep_row_header
CJK_BODY, CJK_HEAD, MONO = G.CJK_BODY, G.CJK_HEAD, G.MONO
C_PRIMARY, C_HEAD, C_TEXT, C_GRAY = G.C_PRIMARY, G.C_HEAD, G.C_TEXT, G.C_GRAY
TABLE_W = G.TABLE_W
WD_TABLE_ALIGNMENT = G.WD_TABLE_ALIGNMENT

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = os.path.join(os.path.dirname(ROOT), u'D200-BLE氡气检测工装产品技术文档_V1.1.docx')

# 客户版对外文档里，凡无权威来源的硬件指标统一用这个标记
TBD = u'**待确认**'


# ---------------------------------------------------------------- 前端（封面/目录）
def build_front(doc):
    d = doc.d
    for _ in range(3):
        d.add_paragraph().paragraph_format.space_after = Pt(0)

    p = d.add_paragraph()
    p.alignment = WD_ALIGN_PARAGRAPH.CENTER
    r = p.add_run(u'PRODUCT SPECIFICATION  ·  RADON DETECTION DONGLE')
    set_run_font(r, CJK_HEAD, 9.5, bold=True, color=C_PRIMARY)

    p = d.add_paragraph()
    p.alignment = WD_ALIGN_PARAGRAPH.CENTER
    p.paragraph_format.space_before = Pt(26)
    p.paragraph_format.space_after = Pt(6)
    r = p.add_run(u'D200-BLE 氡气检测工装')
    set_run_font(r, CJK_HEAD, 28, bold=True, color=C_HEAD)

    p = d.add_paragraph()
    p.alignment = WD_ALIGN_PARAGRAPH.CENTER
    p.paragraph_format.space_after = Pt(18)
    r = p.add_run(u'产品技术文档')
    set_run_font(r, CJK_HEAD, 34, bold=True, color=C_HEAD)

    p = d.add_paragraph()
    p.alignment = WD_ALIGN_PARAGRAPH.CENTER
    p.paragraph_format.space_after = Pt(4)
    r = p.add_run(u'CH592F 主控  ·  BLE / USB / 调试串口三通道统一协议')
    set_run_font(r, CJK_HEAD, 12, color=C_GRAY)

    p = d.add_paragraph()
    p.alignment = WD_ALIGN_PARAGRAPH.CENTER
    p.paragraph_format.space_after = Pt(30)
    r = p.add_run(u'面向集成与二次开发')
    set_run_font(r, CJK_HEAD, 10.5, color=C_GRAY)

    p = d.add_paragraph()
    p.alignment = WD_ALIGN_PARAGRAPH.CENTER
    para_bottom_border(p, '1A237E', 14)

    meta = [
        (u'产品型号', u'D200-BLE'),
        (u'文档版本', u'V1.1'),
        (u'默认名称', u'D200-BLE（可经 0x8B 改名，1~18 字节可打印 ASCII）'),
        (u'固件平台', u'CH592F（RISC-V，内置 BLE 5.x）  ·  固件版本 0x01 0x00'),
        (u'通讯协议', u'AA CMD STATUS LEN DATA CHK（三通道统一）'),
        (u'配套软件', u'氡气工装上位机（Windows）  ·  rn_lib 客户示例库（C99）'),
        (u'发布日期', u'2026 年 12 月 07 日'),
        (u'文档类别', u'产品技术文档'),
    ]
    t = d.add_table(rows=len(meta), cols=2)
    t.alignment = WD_TABLE_ALIGNMENT.CENTER
    t.autofit = False
    table_borders(t, 'FFFFFF', 0, only='none')
    for i, (k, v) in enumerate(meta):
        c0, c1 = t.cell(i, 0), t.cell(i, 1)
        c0.width = Cm(3.6)
        c1.width = Cm(9.4)
        p0 = c0.paragraphs[0]
        p0.alignment = WD_ALIGN_PARAGRAPH.RIGHT
        r = p0.add_run(k + u'：')
        set_run_font(r, CJK_HEAD, 9.5, bold=True, color=C_GRAY)
        p1 = c1.paragraphs[0]
        r = p1.add_run(v)
        set_run_font(r, CJK_BODY, 9.5, color=C_TEXT)

    # 目录
    d.add_paragraph().add_run().add_break(WD_BREAK.PAGE)
    p = d.add_paragraph()
    p.alignment = WD_ALIGN_PARAGRAPH.CENTER
    p.paragraph_format.space_after = Pt(14)
    r = p.add_run(u'目    录')
    set_run_font(r, CJK_HEAD, 18, bold=True, color=C_HEAD)

    p = d.add_paragraph()
    p.paragraph_format.space_after = Pt(6)
    add_field(p, r'TOC \o "1-2" \h \z \u',
              u'（目录域：请在 Word 中右键“更新域”生成目录）')

    settings = d.settings.element
    uf = OxmlElement('w:updateFields')
    uf.set(qn('w:val'), 'true')
    compat = settings.find(qn('w:compat'))
    if compat is not None:
        compat.addprevious(uf)
    else:
        settings.append(uf)


# ---------------------------------------------------------------- 第 1 章
def ch1(doc):
    doc.h1(u'1  产品概述')
    doc.h2(u'1.1  产品定位')
    doc.p(u'D200-BLE 是一款面向氡气检测场景的**数据采集与通讯网关工装**。它以 CH592F '
          u'RISC-V 无线 MCU 为主控，通过 UART 对接氡气检测模组，并集成温湿度、三轴加速度 '
          u'传感器与本地 TFT 显示；对外提供 BLE、USB 虚拟串口、调试串口三种物理通道，'
          u'三通道跑**同一套帧协议**，便于仪器厂商快速完成联调、标定与二次开发。')
    doc.p(u'工装本身负责模组轮询、浓度统计（4h / 24h 滚动平均）、历史记录落盘与上报，'
          u'客户侧只需按本协议收发命令，即可拿到换算好的浓度、温湿度、姿态与震动事件，'
          u'无需关心模组底层帧格式。')

    doc.h2(u'1.2  主要功能特性')
    doc.bullets([
        u'**氡气浓度**：读取 4h / 24h 滚动平均浓度，单位 Bq/m³（可切换 pCi/L 显示），原始数据分辨率 0.1 Bq/m³。',
        u'**模组状态监测**：随浓度应答回传模组工作状态（正常 / 电源干扰 / 检测电路故障 / 诊断中 / 未知）。',
        u'**温湿度测量**：板载 WTH20（AHT20/DHT20 兼容）传感器，约 2s 更新一次。',
        u'**三轴姿态**：SC7A26 三轴加速度计，±2g 量程，后台 20Hz 采样，输出单位 mg。',
        u'**震动事件**：检测到异常震动时通过 0x83 事件主动上报，可配置是否同时向氡模组发作废帧。',
        u'**历史记录**：本地保存 7 天 × 1 条/小时（共 168 条）历史浓度，掉电不丢失，支持一键导出。',
        u'**阈值报警**：可设预警 / 报警两级阈值（默认 150 / 400 Bq/m³），掉电保存，状态随应答回传。',
        u'**本地显示**：160×80 彩色 TFT，实时显示浓度、单位、时间、温湿度、蓝牙与报警状态。',
        u'**三通道通讯**：BLE（GATT 透传）、USB CDC 虚拟串口、调试串口（9600-8N1），协议完全一致。',
        u'**可定制**：蓝牙名可经命令改写（1~18 字节可打印 ASCII），掉电保存。',
    ])

    doc.h2(u'1.3  典型应用')
    doc.bullets([
        u'氡气检测仪器的前端采集与无线透传模块；',
        u'实验室 / 产线的氡浓度标定与数据比对工装；',
        u'客户 MCU（如 STM32）通过串口集成，快速获得浓度、温湿度、姿态与震动事件；',
        u'手机 / PC 通过 BLE 直连，进行实时监测与历史数据导出。',
    ])

    doc.note(u'本文档聚焦产品的功能、参数与接口。协议帧的完整字段定义与示例见随附的'
             u'《氡气检测工装通讯协议命令手册》。')


# ---------------------------------------------------------------- 第 2 章
def ch2(doc):
    doc.h1(u'2  系统组成与接口')
    doc.h2(u'2.1  系统组成')
    doc.p(u'工装以 CH592F 为核心，外设与接口关系如下：')
    doc.code(
        u'                    ┌─────────────────────────────┐\n'
        u'  氡气模组 ──UART3──► │                             │ ──BLE──► 手机 / PC\n'
        u'  (PA4/PA5, 9600)     │        CH592F 主控          │ ──USB──► 电脑(虚拟串口)\n'
        u'  WTH20 温湿度 ─I2C─► │                             │ ──串口─► 客户 MCU / 调试\n'
        u'  SC7A26 三轴 ──I2C─► │  TFT 160×80 · 按键 · DataFlash │   (PB12/PB13, 9600-8N1)\n'
        u'                    └─────────────────────────────┘', size=8.5)

    doc.h2(u'2.2  物理接口一览')
    doc.table(
        [u'接口', u'引脚 / 位置', u'参数', u'用途'],
        [
            [u'USB（Type-C）', u'USB D-/D+（PB10/PB11）', u'USB CDC 虚拟串口', u'连接电脑，枚举为串口；同时供电'],
            [u'调试串口', u'PB12=RXD1_(RX)，PB13=TXD1_(TX)', u'UART1 重映射，9600-8N1', u'连接客户 MCU 或串口助手，跑上位机协议'],
            [u'氡气模组口', u'PA4=RXD3，PA5=TXD3', u'UART3，9600-8N1', u'连接氡气检测模组'],
            [u'温湿度 I2C', u'PB4=SCL，PB7=SDA', u'软件 I2C，需 4.7kΩ 上拉', u'板载 WTH20 传感器'],
            [u'三轴 I2C', u'PB15=SCL，PB14=SDA', u'软件 I2C（独立总线）', u'板载 SC7A26 传感器'],
            [u'显示 SPI', u'PA12=CS，PA13=SCK，PA14=MOSI，PA15=DC，PA9=RST', u'SPI0 三线制', u'ST7735S 160×80 横屏，背光常亮'],
            [u'按键', u'PA8（KEY1），低电平有效', u'单击 / 双击 / 长按', u'人机操作（长按等效蓝牙开关）'],
        ],
        [2.4, 4.6, 3.6, 5.3], size=8.5, align_center=(0,))

    doc.h2(u'2.3  供电说明')
    doc.table(
        [u'项目', u'参数', u'备注'],
        [
            [u'供电方式', u'USB Type-C 供电' + TBD, u'是否支持电池/其它供电方式待确认'],
            [u'工作电压', TBD, u'待补充额定值与范围'],
            [u'工作电流 / 功耗', TBD, u'待补充典型值与峰值'],
        ],
        [3.2, 5.2, 7.5], size=9)

    doc.note(u'上表标注"待确认"的条目将按最终产品规格补充。'
             u'完整清单见第 9 章。', kind=u'说明')


# ---------------------------------------------------------------- 第 3 章
def ch3(doc):
    doc.h1(u'3  技术参数')
    doc.h2(u'3.1  氡气测量')
    doc.table(
        [u'参数', u'指标', u'说明'],
        [
            [u'浓度单位', u'Bq/m³（默认） / pCi/L', u'pCi/L = Bq/m³ ÷ 37；单位仅影响显示，上位机读数始终为 Bq/m³'],
            [u'显示量程', u'0 ~ 20000 Bq/m³；0 ~ 540.5 pCi/L', u'Bq 整数显示，pCi/L 1 位小数'],
            [u'数据分辨率', u'0.1 Bq/m³', u'模组原始值为实际值 ×10'],
            [u'统计窗口', u'4h 滚动平均 / 24h 滚动平均', u'两路独立，任一路有效即可上报'],
            [u'无效值', u'0xFFFF', u'该窗口暂无数据，客户程序须先判有效性，勿当数值使用'],
            [u'模组轮询周期', u'1s（固件自动问答）', u'模组稳定工作在问答模式'],
            [u'测量精度 / 误差', TBD, u'待以模组规格书补充'],
            [u'检测下限 / 响应时间', TBD, u'待以模组规格书补充'],
        ],
        [3.6, 5.4, 6.9], size=9)

    doc.h2(u'3.2  温湿度测量')
    doc.table(
        [u'参数', u'指标', u'说明'],
        [
            [u'传感器', u'WTH20（AHT20 / DHT20 兼容）', u'I2C 地址 0x38'],
            [u'更新周期', u'约 2s', u'测量与读取分两个 500ms 周期，非阻塞'],
            [u'传输精度', u'0.1°C / 0.1%RH', u'上行数据为实测值 ×10（int16）'],
            [u'温度显示范围', u'上位机支持 ℃ / ℉ 切换', u'℉ = ℃ × 9/5 + 32，纯上位机换算，固件不变'],
            [u'测量范围 / 精度', TBD, u'待以传感器规格书补充'],
        ],
        [3.6, 5.4, 6.9], size=9)

    doc.h2(u'3.3  三轴姿态')
    doc.table(
        [u'参数', u'指标', u'说明'],
        [
            [u'传感器', u'士兰微 SC7A26', u'寄存器映射与 LIS3DH 不同'],
            [u'量程', u'±2g', u'12bit 有效位，1 LSB ≈ 0.976 mg'],
            [u'采样率', u'后台 20Hz（每 50ms）', u'0x92 读最近一次缓存，实时性 ≤50ms'],
            [u'输出单位', u'mg（毫 g）', u'水平静止约 X=0 / Y=0 / Z=+1000'],
            [u'数据有效', u'0x92 STATUS=00', u'传感器未就绪时回 STATUS=FF'],
        ],
        [3.6, 5.4, 6.9], size=9)

    doc.h2(u'3.4  无线与存储')
    doc.table(
        [u'参数', u'指标', u'说明'],
        [
            [u'BLE', u'GATT 透传，MTU 默认 23', u'服务 UUID 0xFFF0；TX(notify) 0xFFF1，RX(write) 0xFFF2'],
            [u'广播 / 设备名', u'默认 D200-BLE', u'可经 0x8B 改为 1~18 字节可打印 ASCII；改后需重连生效'],
            [u'USB 标识', u'VID 0x1209 / PID 0x5920', u'标准 CDC-ACM，Win10+ / Linux 免驱'],
            [u'历史容量', u'168 条（7 天 × 1 条/小时）', u'Data-Flash 掉电保存，双 bank 轮换'],
            [u'历史记录内容', u'时间戳 + 4h 平均浓度 + 模组状态', u'时间戳需先校时；未校时期间不采样历史'],
            [u'阈值', u'预警 150 / 报警 400 Bq/m³（默认）', u'掉电保存，可经 0x89 改写'],
            [u'设备时间', u'软件 RTC（Unix 秒）', u'掉电丢失，每次上电需重新校时'],
        ],
        [3.6, 5.4, 6.9], size=9)

    doc.h2(u'3.5  机械与环境')
    doc.table(
        [u'项目', u'参数', u'备注'],
        [
            [u'外形尺寸', TBD, u'长 × 宽 × 高'],
            [u'重量', TBD, u'待补充'],
            [u'工作温度 / 湿度', TBD, u'待补充范围'],
            [u'存储温度', TBD, u'待补充范围'],
            [u'防护等级 / 认证', TBD, u'如 CE / FCC / RoHS 等，待确认'],
        ],
        [3.2, 5.2, 7.5], size=9)


# ---------------------------------------------------------------- 第 4 章
def ch4(doc):
    doc.h1(u'4  通讯接口与协议')
    doc.h2(u'4.1  通道总览')
    doc.p(u'三种物理通道的**命令与应答内容完全一致**，仅物理层不同；应答只回发起命令的那个口。')
    doc.table(
        [u'通道', u'物理参数', u'说明'],
        [
            [u'BLE', u'GATT 透传（notify 下行 / write 上行），MTU 23', u'手机 / PC 蓝牙连接，订阅 0xFFF1 notify'],
            [u'USB CDC', u'虚拟串口（波特率参数无意义）', u'Type-C 连电脑，VID 1209 / PID 5920'],
            [u'调试串口', u'UART1 重映射 PB12/PB13，9600-8N1', u'连接客户 MCU / 串口助手，被动应答'],
        ],
        [2.6, 6.4, 6.9], size=9, align_center=(0,))

    doc.h2(u'4.2  帧格式')
    doc.code(G.frame_bar(
        [u'AA', u'CMD', u'STATUS', u'LEN', u'DATA…', u'CHK'],
        [8, 8, 12, 8, 12, 8],
        [u'帧头', u'命令', u'状态', u'长度', u'数据', u'校验']), size=9)
    doc.p(u'下行命令帧 STATUS 固定填 00；上行应答帧 STATUS 携带执行结果。'
          u'LEN 为 DATA 区字节数，常规命令 LEN=5。变长帧按 LEN 推进解析，'
          u'**不要按固定字节数切帧**。')

    doc.h2(u'4.3  校验算法')
    doc.code(u'CHK = (0x100 - (CMD + STATUS + LEN + 全部 DATA 之和)) & 0xFF\n'
             u'判据：CMD..DATA 与 CHK 逐字节相加 (mod 256) = 0；不含帧头 AA。', size=9)
    doc.p(u'示例：查询帧 `AA 87 00 05 00 00 00 00 00 74`，'
          u'0x87+0x05=0x8C，0x100-0x8C=0x74。')

    doc.h2(u'4.4  STATUS 定义（应答帧）')
    doc.table(
        [u'值', u'含义'],
        [
            [u'00', u'成功且数据有效'],
            [u'01', u'参数非法 / 条件不满足'],
            [u'02', u'命令不支持'],
            [u'FF', u'暂无有效数据（一般 LEN=0；0x86 无浓度时例外，LEN=1 仅带模组状态）'],
        ],
        [2.4, 13.5], size=9, align_center=(0,))

    doc.h2(u'4.5  命令速查表')
    doc.table(
        [u'命令', u'功能', u'下行帧示例', u'应答要点'],
        [
            [u'0x86', u'读氡气数据', u'AA 86 00 05 00 00 00 00 00 75', u'4h/24h 浓度 + 模组状态；无数据 STATUS=FF'],
            [u'0x87', u'读工装状态', u'AA 87 00 05 00 00 00 00 00 74', u'单位 / 蓝牙 / USB / 报警等级'],
            [u'0x88', u'写显示单位', u'AA 88 00 05 01 00 00 00 00 72', u'0=Bq/m³，1=pCi/L'],
            [u'0x89', u'写阈值', u'AA 89 00 05 00 96 01 90 00 4B', u'预警150 / 报警400，掉电保存'],
            [u'0x8A', u'读阈值', u'AA 8A 00 05 00 00 00 00 00 71', u'回显当前预警 / 报警'],
            [u'0x8B', u'读/写蓝牙名', u'读 AA 8B 00 00 75', u'默认回 D200-BLE；写 1~18 字节 ASCII'],
            [u'0x8C', u'清空历史', u'AA 8C 00 05 00 00 00 00 00 6F', u'STATUS=00 成功'],
            [u'0x8D', u'校时', u'AA 8D 00 05 [Unix秒4B] 00 CHK', u'掉电丢失，每次上电须重发'],
            [u'0x8E', u'读时间', u'AA 8E 00 05 00 00 00 00 00 6D', u'未校时回 STATUS=FF'],
            [u'0x90', u'导出全部历史', u'AA 90 00 05 00 00 00 00 00 6B', u'连续数据帧 + 0x82 完成事件'],
            [u'0x92', u'读三轴姿态', u'AA 92 00 05 00 00 00 00 00 69', u'X/Y/Z 三轴 mg，20Hz 缓存'],
            [u'0x93', u'读温湿度', u'AA 93 00 05 00 00 00 00 00 68', u'温度/湿度 ×10，约 2s 更新'],
            [u'0x95', u'蓝牙开关', u'AA 95 00 01 01 69', u'0=关 / 1=开 / LEN=0 切换'],
            [u'0x96', u'震动上报双开关', u'AA 96 00 02 01 01 66', u'D0=发模组 / D1=发 0x83 事件'],
        ],
        [1.7, 2.9, 5.7, 5.6], size=8.3, align_center=(0,), mono_cols=(2,))

    doc.h2(u'4.6  主动上报事件')
    doc.table(
        [u'事件', u'触发时机', u'通道', u'要点'],
        [
            [u'0x81 就绪', u'BLE 订阅 / USB 枚举后', u'仅 BLE / USB', u'带上 firmware 版本与是否已校时'],
            [u'0x82 导出完成', u'0x90 历史推送结束', u'发起口', u'带已发条数 / 总条数'],
            [u'0x83 震动', u'检测到一次震动', u'三口都发', u'空通知，仅表示"震过一次"；由 0x96 D1 控制，默认关'],
        ],
        [2.6, 4.0, 2.8, 6.5], size=8.5, align_center=(0,))

    doc.note(u'完整的字段级说明、示例帧与解析状态机见随附《氡气检测工装通讯协议命令手册》。'
             u'特别注意：0x90 数据帧不走通用 STATUS/LEN 骨架，需单独分支解析。')


# ---------------------------------------------------------------- 第 5 章
def ch5(doc):
    doc.h1(u'5  数据处理与使用注意事项')
    doc.h2(u'5.1  浓度有效性与单位')
    doc.p(u'读到浓度后应**先判有效性再用值**。0x86 应答中，某窗口原始值为 `FF FF` 表示该窗口'
          u'暂无数据；库解析时不会用无效值覆盖旧数据，因此只看数值变量会误以为是最新数据。')
    doc.code(
        u'// 客户程序示例（rn_lib 库）\n'
        u'if (rn_radon_valid) {\n'
        u'    float bq4 = rn_radon_4h;    // Bq/m³，已换算好小数位\n'
        u'    float bq24 = rn_radon_24h;\n'
        u'}\n'
        u'// 模组状态 rn_mod_status 是枚举，不是位域：\n'
        u'// 0 正常 / 1 电源干扰 / 2 检测电路故障 / 3 诊断中 / 0xFF 未知', size=8.5)
    doc.p(u'浓度单位：Bq/m³ 与 pCi/L 换算关系为 **pCi/L = Bq/m³ ÷ 37**。'
          u'上位机拿到的 0x86 数据始终是 Bq/m³，单位设置只影响工装屏幕显示。')

    doc.h2(u'5.2  历史记录与时间校准')
    doc.bullets([
        u'历史共 168 条（7 天 × 1 条/小时），存于 Data-Flash，掉电不丢失；每包最多上传 5 条，记录含时间戳、浓度与模组状态。',
        u'**设备时间掉电即丢**（软件 RTC）。连接后必须先发 0x8D 校时，未校时期间不采样历史；建议长连接每 24h 重发一次校时。',
        u'导出历史期间不要插入其它命令；导出完成后以 0x82 事件为准。',
    ])

    doc.h2(u'5.3  阈值报警')
    doc.p(u'阈值默认预警 150 / 报警 400 Bq/m³，写入后掉电保存，上电自动恢复。'
          u'0x87 应答中的 alarm 字段：0 正常 / 1 达到预警 / 2 达到报警；'
          u'优先用 4h 平均判断，无 4h 数据时用瞬时值。')

    doc.h2(u'5.4  蓝牙名与蓝牙开关')
    doc.bullets([
        u'蓝牙名默认 D200-BLE，可经 0x8B 改写为 1~18 字节可打印 ASCII（0x20~0x7E）；写入后需断开重连才生效。',
        u'0x95 关蓝牙只停止广播并断开 BLE 连接，**不影响 USB 与调试串口通讯**。',
        u'USB 产品字符串固定为 D200-BLE，不随改名变化；设备 MAC 地址不变。',
    ])

    doc.h2(u'5.5  接入流程建议')
    doc.code(
        u'1. 连接建立（USB 打开虚拟串口 / BLE 连上并订阅 0xFFF1 notify）\n'
        u'2. 探测链路：发 0x87 读状态（UART 通道无 0x81 上电上报）\n'
        u'3. 发 0x8D 校时 → 0x8E 回读验证（误差应 ≤2s）\n'
        u'4. 需要震动事件则发 0x96 (1,1) 打开 0x83 上报\n'
        u'5. 循环巡检：每 5s 发 0x86 / 0x93，按需发 0x92\n'
        u'6. 按需发 0x90 导出历史，收到 0x82 表示完成\n'
        u'提示：每条命令发出后建议等 100ms 再发下一条；200ms 无应答可重发，最多 3 次。', size=8.5)


# ---------------------------------------------------------------- 第 6 章
def ch6(doc):
    doc.h1(u'6  震动检测功能')
    doc.h2(u'6.1  功能说明')
    doc.p(u'工装持续检测异常震动。当结算出一个震动窗口时：一方面按既有产品行为向氡模组发'
          u'固定的作废帧（让模组丢弃当秒异常脉冲计数）；另一方面可经 0x83 事件向主机上报。'
          u'两路互相独立，由 0x96 命令的两个字节分别控制。')

    doc.h2(u'6.2  双开关配置（0x96）')
    doc.table(
        [u'字节', u'控制方向', u'值', u'上电默认'],
        [
            [u'D0', u'向氡模组发作废帧', u'1=允许 / 0=禁止', u'1（开）'],
            [u'D1', u'向主机发 0x83 震动事件（三口广播）', u'1=允许 / 0=禁止', u'0（关）'],
        ],
        [2.4, 7.0, 3.3, 3.2], size=9, align_center=(0,))
    doc.note(u'该开关为 RAM 状态，**不写 Flash，每次上电恢复默认**（D0=1 / D1=0）。'
             u'要接收 0x83 事件，上电后必须重新下发 `AA 96 00 02 01 01 66`。', kind=u'重要')

    doc.h2(u'6.3  震动事件帧（0x83）')
    doc.code(u'AA 83 00 00 7D    // DATA 为空，仅表示"发生过一次震动"', size=9)
    doc.bullets([
        u'0x83 是**空通知**，不携带轴、强度或拍数；需要细节可用 0x92 读三轴姿态。',
        u'重复触发时若客户程序还没清标志，事件标志保持 1，不会累加计数——它表达的是"期间至少震过一次"。',
        u'客户库 rn_lib 中，收到 0x83 会置位全局变量 `rn_vib`；主循环读到 1 后处理，并**自行清 0**。',
    ])


# ---------------------------------------------------------------- 第 7 章
def ch7(doc):
    doc.h1(u'7  软件支持')
    doc.h2(u'7.1  上位机软件')
    doc.p(u'随产品提供 Windows 上位机（氡气工装上位机.exe），主要功能：')
    doc.bullets([
        u'串口 / BLE 连接，串口下拉框带设备描述（如 `COM7 · USB 串行设备`），便于区分 CDC、CH340、JLink 等设备；',
        u'数据查询区逐条命令支持**自动轮询与周期选择**：0x92 三轴可低至 0.1s，其余命令最低 1s；',
        u'运行日志可选择是否自动滚动，支持中 / 英双语；',
        u'温湿度支持 ℃ / ℉ 单位切换，浓度支持 Bq/m³ / pCi/L 切换（纯上位机换算）；',
        u'历史数据以平滑曲线呈现（单调三次插值 + 高斯降噪），支持悬停查看与平滑开关；',
        u'设备设置：蓝牙名读写、蓝牙开关、震动上报开关、阈值与单位设置。',
    ])

    doc.h2(u'7.2  客户示例库（rn_lib）')
    doc.p(u'提供纯 C99 示例库 `rn_lib.c` / `rn_lib.h` 与 STM32 参考主程序 `main_stm32.c`，'
          u'无动态内存、无平台依赖，可移植到任意 MCU。集成只需三个动作：')
    doc.code(
        u'// 1) 串口收到的字节喂给解析器（中断/DMA 均可，支持粘包拆包）\n'
        u'rn_parse(&rx_byte, 1);\n\n'
        u'// 2) 要发命令就组帧写出\n'
        u'uint8_t n = rn_build_read_radon();      // 帧在 rn_tx[]\n'
        u'uart_send(rn_tx, n);\n\n'
        u'// 3) 读全局变量拿结果（float 已换算好）\n'
        u'if (rn_radon_valid) { use(rn_radon_4h); }', size=8.5)
    doc.p(u'库内以"标志位 + 主循环轮询"方式工作，不依赖回调；RAM 占用约 130 字节，8 位机亦可运行。'
          u'完整接口表与移植说明见示例库 README.md。')



# ---------------------------------------------------------------- 第 8 章
def ch8(doc):
    doc.h1(u'8  交付清单')
    doc.table(
        [u'类别', u'内容', u'说明'],
        [
            [u'硬件', u'D200-BLE 工装主机', u'含 Type-C 线'],
            [u'固件', u'CH592F 固件（经源码编译生成）', u'出厂默认名 D200-BLE'],
            [u'上位机', u'氡气工装上位机.exe + 源码', u'Windows，免安装'],
            [u'协议文档', u'通讯协议命令手册 V1.1（docx）', u'字段级帧定义与示例'],
            [u'客户示例', u'rn_lib.c / rn_lib.h / main_stm32.c / README.md', u'STM32 参考实现，C99 可移植'],
            [u'本技术文档', u'D200-BLE 产品技术文档 V1.1', u'本文档'],
        ],
        [2.6, 6.6, 6.7], size=9, align_center=(0,))


# ---------------------------------------------------------------- 第 9 章
def ch9(doc):
    doc.h1(u'9  待确认参数清单')
    doc.p(u'以下参数将在最终版本中补充完善，当前以**待确认**标注：')
    doc.table(
        [u'序号', u'参数', u'所属章节', u'备注'],
        [
            [u'1', u'供电方式、工作电压', u'2.3', u'是否支持电池供电，额定值与范围'],
            [u'2', u'工作电流 / 功耗', u'2.3', u'典型值与峰值'],
            [u'3', u'外形尺寸、重量', u'3.5', u'结构件最终尺寸'],
            [u'4', u'工作 / 存储温湿度范围', u'3.5', u'环境适应性指标'],
            [u'5', u'防护等级与认证', u'3.5', u'IP 等级、CE/FCC/RoHS 等'],
            [u'6', u'氡气测量精度 / 误差', u'3.1', u'以模组规格书为准'],
            [u'7', u'氡气检测下限 / 响应时间', u'3.1', u'以模组规格书为准'],
            [u'8', u'温湿度测量范围 / 精度', u'3.2', u'以传感器规格书为准'],
        ],
        [1.6, 5.3, 2.4, 6.6], size=9, align_center=(0, 2))
    doc.note(u'除上表所列外，其余参数均已逐项核对。'
             u'本文档随产品升级同步更新版本号。')


# ---------------------------------------------------------------- main
def main():
    doc = Doc()
    build_front(doc)

    body = doc.d.add_section(WD_SECTION.NEW_PAGE)
    body.page_width = Cm(21.0)
    body.page_height = Cm(29.7)
    body.top_margin = Cm(2.4)
    body.bottom_margin = Cm(2.2)
    body.left_margin = Cm(2.55)
    body.right_margin = Cm(2.55)

    first = doc.d.sections[0]
    first.header.is_linked_to_previous = False
    first.footer.is_linked_to_previous = False
    first.header.paragraphs[0].text = ''
    first.footer.paragraphs[0].text = ''
    doc.header_footer(body, u'V1.1')

    ch1(doc)
    ch2(doc)
    ch3(doc)
    ch4(doc)
    ch5(doc)
    ch6(doc)
    ch7(doc)
    ch8(doc)
    ch9(doc)

    doc.save(OUT)
    print('saved:', OUT)
    print('size :', os.path.getsize(OUT), 'bytes')


if __name__ == '__main__':
    main()
