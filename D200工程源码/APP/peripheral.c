/********************************** (C) COPYRIGHT *******************************
 * File Name          : peripheral.c
 * Description        : BLE 从机应用：广播 / 连接管理 / 双向透传调度。
 *
 *   三端可路由透传：USB(CDC) / BLE / UART 任意一端收到的数据，
 *   按 gw_route[] 配置转发到其它端（通过 gw_tx_ring[] 队列）。
 *******************************************************************************/

#include "CONFIG.h"
#include "devinfoservice.h"
#include "peripheral.h"
#include "ble_usb_service.h"
#include "gateway.h"
#include "proto.h"
#include "history.h"
#include "usb_cdc.h"
#include "uart_port.h"
#include "uart_dbg.h"
#include "key_drv.h"
#include "ui.h"
#include "radon.h"
#include "ble_name.h"
#include <string.h>

/* How often to perform periodic event (UI refresh), TMOS time unit = 625us */
#define SBP_PERIODIC_EVT_PERIOD              800     /* 500 ms */

/* How often to poll the 3-axis sensor (SC7A26), TMOS time unit = 625us */
#define SBP_ACCEL_EVT_PERIOD                 80      /* 50 ms = 20Hz */

/* How often to perform read rssi event */
#define SBP_READ_RSSI_EVT_PERIOD             2000

/* Parameter update delay */
#define SBP_PARAM_UPDATE_DELAY               1000

/* PHY update delay */
#define SBP_PHY_UPDATE_DELAY                 1500

/* 0x8B 改名后延迟断连：等成功应答（尤其 BLE notification）真正发出后再断，
 * 500ms = 800 * 625us，远大于一个连接间隔，足够把应答投递完。 */
#define SBP_BLE_NAME_KICK_DELAY              800

/* What is the advertising interval when device is discoverable (units of 625us, 80=50ms) */
#define DEFAULT_ADVERTISING_INTERVAL         160

#define DEFAULT_DISCOVERABLE_MODE            GAP_ADTYPE_FLAGS_GENERAL

/* Minimum connection interval (units of 1.25ms, 6=7.5ms) */
#define DEFAULT_DESIRED_MIN_CONN_INTERVAL    6

/* Maximum connection interval (units of 1.25ms, 12=15ms) */
#define DEFAULT_DESIRED_MAX_CONN_INTERVAL    12

/* Slave latency to use parameter update */
#define DEFAULT_DESIRED_SLAVE_LATENCY        0

/* Supervision timeout value (units of 10ms, 600=6s) */
#define DEFAULT_DESIRED_CONN_TIMEOUT         600

#define GW_SERVICE_UUID                      0xFFF0

/* 单次 notification 的最大负载，受 BLE_BUFF_MAX_LEN 限制 */
#define GW_NOTIFY_BUF_SIZE                   64

uint8_t Peripheral_TaskID = INVALID_TASK_ID;

/* GAP - SCAN RSP data (max 31 bytes)
 * 名字段动态重建（0x8B 改名命令），其余字段固定；有效长度见 scanRspLen。
 * 名字上限 BLE_NAME_MAX(18)：18+2(名字AD) + 6(连接间隔) + 4(TxPower) = 30 ≤ 31。 */
static uint8_t scanRspData[31];
static uint8_t scanRspLen;              /* scan response 有效字节数 */

/* GAP - Advertisement data */
static uint8_t advertData[] = {
    0x02, // length of this data
    GAP_ADTYPE_FLAGS,
    DEFAULT_DISCOVERABLE_MODE | GAP_ADTYPE_FLAGS_BREDR_NOT_SUPPORTED,

    // service UUID
    0x03,                  // length of this data
    GAP_ADTYPE_16BIT_MORE, // some of the UUID's, but not all
    LO_UINT16(GW_SERVICE_UUID),
    HI_UINT16(GW_SERVICE_UUID)
};

static peripheralConnItem_t peripheralConnList;   /* 前置声明：ble_apply_name 判断广播状态用 */

static uint8_t attDeviceName[GAP_DEVICE_NAME_LEN] = "D200-BLE";

/* 重建 scan response：[名字 AD 结构][连接间隔范围][TxPower]。
 * 名字 AD 的长度字节 = 1(AD类型) + 名字字节数，必须随名字重算——写死会导致
 * 改名后手机显示截断或乱码。名字来自 ble_name 模块（Flash 配置/默认值）。 */
static void ble_rebuild_scan_rsp(void)
{
    const uint8_t *nm;
    uint8_t  nl = ble_name_get(&nm, NULL);
    uint8_t  i = 0;

    scanRspData[i++] = (uint8_t)(nl + 1u);
    scanRspData[i++] = GAP_ADTYPE_LOCAL_NAME_COMPLETE;
    memcpy(&scanRspData[i], nm, nl);
    i = (uint8_t)(i + nl);

    /* connection interval range */
    scanRspData[i++] = 0x05;
    scanRspData[i++] = GAP_ADTYPE_SLAVE_CONN_INTERVAL_RANGE;
    scanRspData[i++] = LO_UINT16(DEFAULT_DESIRED_MIN_CONN_INTERVAL);
    scanRspData[i++] = HI_UINT16(DEFAULT_DESIRED_MIN_CONN_INTERVAL);
    scanRspData[i++] = LO_UINT16(DEFAULT_DESIRED_MAX_CONN_INTERVAL);
    scanRspData[i++] = HI_UINT16(DEFAULT_DESIRED_MAX_CONN_INTERVAL);

    /* Tx power level */
    scanRspData[i++] = 0x02;
    scanRspData[i++] = GAP_ADTYPE_POWER_LEVEL;
    scanRspData[i++] = 0;               /* 0dBm */

    scanRspLen = i;
}

/* 把当前名字应用到 GATT 设备名（attDeviceName，GAP_DEVICE_NAME_LEN=21 上限，
 * 广播名上限 18 更紧，名字长度以 ble_name 模块约束为准） */
static void ble_apply_device_name(void)
{
    const uint8_t *nm;
    uint8_t nl = ble_name_get(&nm, NULL);

    memset(attDeviceName, 0, sizeof(attDeviceName));
    memcpy(attDeviceName, nm, nl);
    GGS_SetParameter(GGS_DEVICE_NAME_ATT, (uint8_t)(nl + 1u), attDeviceName);
}

/* 应用新名字到广播与 GATT（0x8B 改名后调用）：
 * 空闲（广播中）：停广播 -> 换 scan response -> 重开广播，重扫即见新名；
 * 连接中：广播本就暂停，直接更新参数，断开后重新广播时生效，不主动断连。 */
static void ble_apply_name(void)
{
    uint8_t advertising = (peripheralConnList.connHandle == GAP_CONNHANDLE_INIT);
    uint8_t adv_en;

    if(advertising)
    {
        adv_en = FALSE;
        GAPRole_SetParameter(GAPROLE_ADVERT_ENABLED, sizeof(uint8_t), &adv_en);
    }

    ble_rebuild_scan_rsp();
    GAPRole_SetParameter(GAPROLE_SCAN_RSP_DATA, scanRspLen, scanRspData);
    ble_apply_device_name();

    if(advertising)
    {
        adv_en = TRUE;
        GAPRole_SetParameter(GAPROLE_ADVERT_ENABLED, sizeof(uint8_t), &adv_en);
    }
}

static uint16_t peripheralMTU = ATT_MTU_SIZE;

static void Peripheral_ProcessTMOSMsg(tmos_event_hdr_t *pMsg);
static void peripheralStateNotificationCB(gapRole_States_t newState, gapRoleEvent_t *pEvent);
static void peripheralParamUpdateCB(uint16_t connHandle, uint16_t connInterval,
                                    uint16_t connSlaveLatency, uint16_t connTimeout);
static void peripheralInitConnItem(peripheralConnItem_t *peripheralConnList);
static void peripheralRssiCB(uint16_t connHandle, int8_t rssi);
static void ble_usb_ServiceEvt(uint16_t connection_handle, ble_usb_evt_t *p_evt);

/* GAP Role Callbacks */
static gapRolesCBs_t Peripheral_PeripheralCBs = {
    peripheralStateNotificationCB,
    peripheralRssiCB,
    peripheralParamUpdateCB
};

static gapBondCBs_t Peripheral_BondMgrCBs = {
    NULL,
    NULL
};

/*********************************************************************
 * @fn      Peripheral_Init
 *********************************************************************/
void Peripheral_Init(void)
{
    Peripheral_TaskID = TMOS_ProcessEventRegister(Peripheral_ProcessEvent);

    /* 0x8B 改名：先从 Flash 载入名字并重建 scan response，再进 GAP 初始化 */
    ble_name_init();
    ble_rebuild_scan_rsp();

    {
        uint8_t  initial_advertising_enable = TRUE;
        uint16_t desired_min_interval = DEFAULT_DESIRED_MIN_CONN_INTERVAL;
        uint16_t desired_max_interval = DEFAULT_DESIRED_MAX_CONN_INTERVAL;

        GAPRole_SetParameter(GAPROLE_ADVERT_ENABLED, sizeof(uint8_t), &initial_advertising_enable);
        GAPRole_SetParameter(GAPROLE_SCAN_RSP_DATA, scanRspLen, scanRspData);
        GAPRole_SetParameter(GAPROLE_ADVERT_DATA, sizeof(advertData), advertData);
        GAPRole_SetParameter(GAPROLE_MIN_CONN_INTERVAL, sizeof(uint16_t), &desired_min_interval);
        GAPRole_SetParameter(GAPROLE_MAX_CONN_INTERVAL, sizeof(uint16_t), &desired_max_interval);
    }

    {
        uint16_t advInt = DEFAULT_ADVERTISING_INTERVAL;

        GAP_SetParamValue(TGAP_DISC_ADV_INT_MIN, advInt);
        GAP_SetParamValue(TGAP_DISC_ADV_INT_MAX, advInt);
        GAP_SetParamValue(TGAP_ADV_SCAN_REQ_NOTIFY, ENABLE);
    }

    {
        uint32_t passkey = 0;
        uint8_t  pairMode = GAPBOND_PAIRING_MODE_NO_PAIRING;
        uint8_t  bonding = FALSE;
        GAPBondMgr_SetParameter(GAPBOND_PERI_DEFAULT_PASSCODE, sizeof(uint32_t), &passkey);
        GAPBondMgr_SetParameter(GAPBOND_PERI_PAIRING_MODE, sizeof(uint8_t), &pairMode);
        GAPBondMgr_SetParameter(GAPBOND_PERI_BONDING_ENABLED, sizeof(uint8_t), &bonding);
    }

    GGS_AddService(GATT_ALL_SERVICES);
    GATTServApp_AddService(GATT_ALL_SERVICES);
    DevInfo_AddService();
    ble_usb_add_service(ble_usb_ServiceEvt);

    GGS_SetParameter(GGS_DEVICE_NAME_ATT, sizeof(attDeviceName), attDeviceName);
    ble_apply_device_name();            /* 用 Flash 配置的名字覆盖编译期默认值 */

    peripheralInitConnItem(&peripheralConnList);

    tmos_set_event(Peripheral_TaskID, SBP_START_DEVICE_EVT);
    tmos_start_task(Peripheral_TaskID, SBP_PERIODIC_EVT, SBP_PERIODIC_EVT_PERIOD);
    /* 按键扫描：每 20ms（32 × 625us）一次 *SS
    tmos_start_task(Peripheral_TaskID, SBP_KEY_SCAN_EVT, 32);
    /* 三轴传感器：每 50ms（80 × 625us = 20Hz）读取并刷新主数值区 */
    tmos_start_task(Peripheral_TaskID, SBP_ACCEL_EVT, SBP_ACCEL_EVT_PERIOD);
}

/* 上电把连接项复位成"未连接"：connHandle 置 GAP_CONNHANDLE_INIT，连接间隔/延迟/超时清 0。
 * 只在 Peripheral_Init 调一次；断线后由 Peripheral_LinkTerminated 手动逐字段清零，不经过这里。 */
static void peripheralInitConnItem(peripheralConnItem_t *connList)
{
    connList->connHandle = GAP_CONNHANDLE_INIT;
    connList->connInterval = 0;
    connList->connSlaveLatency = 0;
    connList->connTimeout = 0;
}

/*********************************************************************
 * @fn      Peripheral_KickTx
 * @brief   USB / UART 中断里调用，唤醒 BLE 任务处理各发送队列。
 *********************************************************************/
void Peripheral_KickTx(void)
{
    if(Peripheral_TaskID != INVALID_TASK_ID)
    {
        /* 数据可能发往 BLE，也可能发往 UART/USB/调试口，各发送事件都触发 */
        tmos_set_event(Peripheral_TaskID, SBP_SEND_BLE_EVT);
        tmos_set_event(Peripheral_TaskID, SBP_SEND_USB_EVT);
        tmos_set_event(Peripheral_TaskID, SBP_DBG_TX_EVT);
    }
}

/*********************************************************************
 * @fn      Peripheral_KickDbgRx
 * @brief   调试串口接收中断里调用：置事件，把字节交给协议解析器。
 *          中断里不能直接跑 proto_feed —— handle() 会读 Flash 历史记录。
 *********************************************************************/
void Peripheral_KickDbgRx(void)
{
    if(Peripheral_TaskID != INVALID_TASK_ID)
    {
        tmos_set_event(Peripheral_TaskID, SBP_DBG_RX_EVT);
    }
}

static uint8_t bleEnabled = TRUE;    /* 蓝牙总开关：FALSE = 停广播、断连接，屏幕不显示图标 */

static volatile uint8_t s_ble_set_req = 0xFF;   /* 0x95 待执行目标状态：0 关 / 1 开 / 0xFF 无请求 */

/*********************************************************************
 * @fn      Peripheral_Disconnect
 * @brief   断开当前 BLE 连接，协议栈会自动重新广播等待重连。
 *          供改名生效等场景调用（重开广播见 LinkTerminated 回调，
 *          蓝牙总开关关闭时不重开）。
 *********************************************************************/
void Peripheral_Disconnect(void)
{
    if(peripheralConnList.connHandle != GAP_CONNHANDLE_INIT)
    {
        GAPRole_TerminateLink(peripheralConnList.connHandle);
    }
}

/*********************************************************************
 * @fn      Peripheral_BleToggle / Peripheral_BleEnabled
 * @brief   长按按键切换蓝牙总开关。关闭 = 断开连接 + 停止广播，
 *          且断链回调不再自动重开广播；开启 = 重新开始广播。
 *          上电默认开（开关状态不做掉电保存）。
 *********************************************************************/
void Peripheral_BleToggle(void)
{
    uint8_t adv;

    if(bleEnabled)
    {
        bleEnabled = FALSE;
        adv = FALSE;
        GAPRole_SetParameter(GAPROLE_ADVERT_ENABLED, sizeof(uint8_t), &adv);
        /* 若有连接则断开；断链回调检测到 bleEnabled=FALSE 不会重开广播 */
        Peripheral_Disconnect();
    }
    else
    {
        bleEnabled = TRUE;
        adv = TRUE;
        GAPRole_SetParameter(GAPROLE_ADVERT_ENABLED, sizeof(uint8_t), &adv);
    }
}

/* 查当前 BLE 广播/连接是否开启（1=开 0=关）。0x95 蓝牙开关命令用它回读状态。 */
uint8_t Peripheral_BleEnabled(void)
{
    return bleEnabled ? 1 : 0;
}

/*********************************************************************
 * @fn      Peripheral_RequestDisconnect
 * @brief   0x95 断开蓝牙连接（协议命令下发）。只置请求标志并触发事件：
 *          事件处理里等成功应答真正发出（BLE 通知发完）后才断开。
 *          与蓝牙总开关不同——断开后 LinkTerminated 回调照常重开广播，
 *          蓝牙保持可扫描、可重连。
 *********************************************************************/
void Peripheral_RequestBleSet(uint8_t on)
{
    s_ble_set_req = on ? 1 : 0;
    if(Peripheral_TaskID != INVALID_TASK_ID)
    {
        tmos_set_event(Peripheral_TaskID, SBP_BLE_SET_EVT);
    }
}

/*********************************************************************
 * @fn      gw_ble_notify
 * @brief   把一段数据通过透传 characteristic 发出去。
 *********************************************************************/
static uint8_t gw_ble_notify(uint8_t *buf, uint16_t len)
{
    static attHandleValueNoti_t noti;
    bStatus_t result;

    if(peripheralConnList.connHandle == GAP_CONNHANDLE_INIT)
    {
        return FAILURE;
    }
    if(len > (peripheralMTU - 3))
    {
        return FAILURE;
    }

    noti.len = len;
    noti.pValue = GATT_bm_alloc(peripheralConnList.connHandle, ATT_HANDLE_VALUE_NOTI, len, NULL, 0);
    if(noti.pValue == NULL)
    {
        return FAILURE;
    }
    tmos_memcpy(noti.pValue, buf, len);
    result = ble_usb_notify(peripheralConnList.connHandle, &noti, 0);
    if(result != SUCCESS)
    {
        GATT_bm_free((gattMsg_t *)&noti, ATT_HANDLE_VALUE_NOTI);
        return FAILURE;
    }
    return SUCCESS;
}

/*********************************************************************
 * @fn      Peripheral_ProcessEvent
 *********************************************************************/
uint16_t Peripheral_ProcessEvent(uint8_t task_id, uint16_t events)
{
    if(events & SYS_EVENT_MSG)
    {
        uint8_t *pMsg;

        if((pMsg = tmos_msg_receive(Peripheral_TaskID)) != NULL)
        {
            Peripheral_ProcessTMOSMsg((tmos_event_hdr_t *)pMsg);
            tmos_msg_deallocate(pMsg);
        }
        return (events ^ SYS_EVENT_MSG);
    }

    if(events & SBP_START_DEVICE_EVT)
    {
        GAPRole_PeripheralStartDevice(Peripheral_TaskID, &Peripheral_BondMgrCBs, &Peripheral_PeripheralCBs);
        return (events ^ SBP_START_DEVICE_EVT);
    }

    if(events & SBP_PERIODIC_EVT)
    {
        static uint8_t s_radon_poll_div;

        tmos_start_task(Peripheral_TaskID, SBP_PERIODIC_EVT, SBP_PERIODIC_EVT_PERIOD);
        ui_refresh();
        history_tick();         /* 历史记录：500ms 计时，满 1 小时采样一条 */

        /* 氡模组周期查询：每 1s 发一次问答帧 FF 01 86 00x5 79。
         * 模组若在主动上传模式，查询帧无害（多一帧数据而已）；
         * 若在问答模式（部分模组不会自动切主动上传），靠这条保底出数。 */
        if(++s_radon_poll_div >= 2)
        {
            uint8_t f[RADON_FRAME_LEN];

            s_radon_poll_div = 0;
            radon_poll_frame(f);
            uart_port_send(f, RADON_FRAME_LEN);
        }

        /* 震动异常上报：取 ui 层 20Hz 检测窗口的事件，攒成窗口后由 radon
         * 侧限速结算（每拍都调 poll，冷却期结束即使无新事件也要把攒着的
         * 窗口发出去）。注意顺序：先取掩码，再读清事件标志。
         *
         * 结算出一个窗口后，两个方向互相独立，各由 0x96 一个字节控制：
         *   D0=1 向氡模组发作废帧 FF 01 B1 00x5（上电默认开，产品行为）
         *   D1=1 向工装 USB/BLE/调试口三口广播 0x83 震动事件（上电默认关）
         * 两路都关时仍照常检测与记账（0x94 D0=6 可查），只是不外报。 */
        {
            uint8_t vmask = ui_vib_mask();
            uint8_t f[RADON_FRAME_LEN];

            if(ui_vib_event_take())
            {
                radon_vib_event(vmask);
            }
            if(radon_vib_poll(f))
            {
                if(proto_vib_mod_on())              /* 0x96 D0: 向模组发作废帧 */
                {
                    uart_port_send(f, RADON_FRAME_LEN);
                }
                if(proto_vib_host_on())             /* 0x96 D1: 向工装三口发 0x83 事件 */
                {
                    proto_event_vib();
                    Peripheral_KickTx();            /* 唤醒 USB/BLE/调试口发送队列 */
                }
            }
        }

        /* 兜底：流式导出若因队列短暂满/漏了唤醒而停在半路，这里续上 */
        if(proto_export_pump())
        {
            Peripheral_KickTx();
        }

        /* 0x8B 改名待生效：重建 scan response 与 GATT 名。
         * 空闲（广播中）：不能原地 stop->update->restart——停广播是异步操作，
         * 背靠背的换数据/重开广播会落在未完成窗口里被协议栈吞掉，导致广播
         * 停了不再恢复（实测复现）。所以这里先停广播，延迟到 SBP_BLE_NAME_EVT
         * 里（停广播已稳定完成）再换数据并重开；
         * 连接中：延迟 0.5s 等成功应答发完再主动断连，
         * 断开后 Peripheral_LinkTerminated 会自动重开广播，新名字立即生效。 */
        if(ble_name_take_restart())
        {
            if(peripheralConnList.connHandle == GAP_CONNHANDLE_INIT)
            {
                uint8_t adv_en = FALSE;
                GAPRole_SetParameter(GAPROLE_ADVERT_ENABLED, sizeof(uint8_t), &adv_en);
            }
            tmos_start_task(Peripheral_TaskID, SBP_BLE_NAME_EVT, SBP_BLE_NAME_KICK_DELAY);
        }
        return (events ^ SBP_PERIODIC_EVT);
    }

    if(events & SBP_BLE_NAME_EVT)
    {
        /* 改名生效事件。两种进入场景：
         * a) 空闲改名：周期事件里已先停广播，此时停广播已完成，
         *    在这里换 scan rsp / GATT 名并重开广播；
         * b) 连接中改名：先确认 BLE 队列发空（应答真正通知出去）再断连，
         *    最多再等约 1s；期间对端已自行断开则直接补上广播数据。 */
        static uint8_t s_name_wait;

        if(peripheralConnList.connHandle == GAP_CONNHANDLE_INIT)
        {
            s_name_wait = 0;
            ble_apply_name();   /* 此时广播已停（或从未开启），FALSE 为无害 no-op，
                                 * 换数据成功后 TRUE 正常重开广播 */
        }
        else if(gw_tx_used(GW_DST_IDX_BLE) > 0 && s_name_wait < 10)
        {
            s_name_wait++;
            tmos_start_task(Peripheral_TaskID, SBP_BLE_NAME_EVT, 160);   /* 再等 100ms */
        }
        else
        {
            s_name_wait = 0;
            ble_apply_name();           /* 新名字落到 scan rsp / GATT */
            Peripheral_Disconnect();    /* 断链回调里重开广播，新名字立即生效 */
        }
        return (events ^ SBP_BLE_NAME_EVT);
    }

    if(events & SBP_BLE_SET_EVT)
    {
        /* 0x95 蓝牙开关请求：成功应答已入队。关蓝牙且仍有 BLE 连接时，
         * 先确认 BLE 队列发空（应答真正通知出去）再执行，最多再等约 1s；
         * 开蓝牙、无连接或 USB / 调试口下发（BLE 队列本就为空）时首轮即执行。 */
        static uint8_t s_ble_set_wait;

        if(s_ble_set_req == 0xFF)
        {
            s_ble_set_wait = 0;
        }
        else if(s_ble_set_req == 0 && peripheralConnList.connHandle != GAP_CONNHANDLE_INIT &&
                gw_tx_used(GW_DST_IDX_BLE) > 0 && s_ble_set_wait < 10)
        {
            s_ble_set_wait++;
            tmos_start_task(Peripheral_TaskID, SBP_BLE_SET_EVT, 160);  /* 再等 100ms */
        }
        else
        {
            uint8_t tgt = s_ble_set_req;

            s_ble_set_req = 0xFF;
            s_ble_set_wait = 0;
            if((tgt ? 1u : 0u) != Peripheral_BleEnabled())
            {
                Peripheral_BleToggle();     /* 关：断连+停广播；开：重新广播 */
            }
        }
        return (events ^ SBP_BLE_SET_EVT);
    }

    if(events & SBP_USB_READY_EVT)
    {
        /* USB 枚举完成后触发。两段式：第一次先定 1s 闹钟（等上位机
         * 打开串口），1s 后真正发就绪帧。只发一次，不重试——丢了
         * 也没关系，上位机可主动发 0x87 兜底。 */
        static uint8_t s_usb_ready_armed;

        if(!s_usb_ready_armed)
        {
            s_usb_ready_armed = 1;
            tmos_start_task(Peripheral_TaskID, SBP_USB_READY_EVT, 1000);
        }
        else
        {
            s_usb_ready_armed = 0;
            proto_event_ready(PROTO_PORT_USB);
            tmos_set_event(Peripheral_TaskID, SBP_SEND_USB_EVT);
        }
        return (events ^ SBP_USB_READY_EVT);
    }

    if(events & SBP_ACCEL_EVT)
    {
        tmos_start_task(Peripheral_TaskID, SBP_ACCEL_EVT, SBP_ACCEL_EVT_PERIOD);
        ui_accel_tick();
        /* 三轴调试文本可能刚入了 USB 发送队列，这里唤醒发送任务 */
        Peripheral_KickTx();
        return (events ^ SBP_ACCEL_EVT);
    }

    if(events & SBP_DBG_RX_EVT)
    {
        uint8_t  buf[32];
        uint16_t n;

        /* 取出中断缓冲里的字节，喂给调试口自己的解析状态机。
         * 每口一份状态机，所以 USB/BLE 同时发命令也不会串帧。 */
        while((n = uart_dbg_read(buf, sizeof(buf))) > 0)
        {
            proto_feed(PROTO_PORT_DBG, buf, n);
        }

        /* 应答已经进 gw_tx_ring[DBG]，立刻发出去 */
        tmos_set_event(Peripheral_TaskID, SBP_DBG_TX_EVT);
        return (events ^ SBP_DBG_RX_EVT);
    }

    if(events & SBP_DBG_TX_EVT)
    {
        uart_dbg_poll();

        /* 0x90 流式导出如果是从调试口发起的，逐块续投。
         * 每次事件只投一块（最多 37 字节 ≈ 3.2ms @115200），
         * 投完让出 CPU，避免长阻塞把 BLE 定时事件饿死。 */
        if((proto_export_port() == PROTO_PORT_DBG) && proto_export_pump())
        {
            uart_dbg_poll();
            tmos_start_task(Peripheral_TaskID, SBP_DBG_TX_EVT, 5);
        }
        return (events ^ SBP_DBG_TX_EVT);
    }

    if(events & SBP_KEY_SCAN_EVT)
    {
        key_scan();
        tmos_start_task(Peripheral_TaskID, SBP_KEY_SCAN_EVT, 32);
        return (events ^ SBP_KEY_SCAN_EVT);
    }

    if(events & SBP_PARAM_UPDATE_EVT)
    {
        GAPRole_PeripheralConnParamUpdateReq(peripheralConnList.connHandle,
                                             DEFAULT_DESIRED_MIN_CONN_INTERVAL,
                                             DEFAULT_DESIRED_MAX_CONN_INTERVAL,
                                             DEFAULT_DESIRED_SLAVE_LATENCY,
                                             DEFAULT_DESIRED_CONN_TIMEOUT,
                                             Peripheral_TaskID);
        return (events ^ SBP_PARAM_UPDATE_EVT);
    }

    if(events & SBP_PHY_UPDATE_EVT)
    {
        GAPRole_UpdatePHY(peripheralConnList.connHandle, 0,
                          GAP_PHY_BIT_LE_2M, GAP_PHY_BIT_LE_2M, 0);
        return (events ^ SBP_PHY_UPDATE_EVT);
    }

    if(events & SBP_READ_RSSI_EVT)
    {
        GAPRole_ReadRssiCmd(peripheralConnList.connHandle);
        tmos_start_task(Peripheral_TaskID, SBP_READ_RSSI_EVT, SBP_READ_RSSI_EVT_PERIOD);
        return (events ^ SBP_READ_RSSI_EVT);
    }

    /* ---------------- 发送处理：BLE 队列 ---------------- */
    if(events & SBP_SEND_BLE_EVT)
    {
        uint8_t  buf[GW_NOTIFY_BUF_SIZE];
        uint16_t chunk;
        uint8_t  failed;

        /* 外层循环：把队列发空后，若正在流式导出（0x90）就补投下一块，
         * 直到导出结束或队列暂时满/发送失败为止。 */
        for(;;)
        {
            failed = 0;
            while(gw_tx_used(GW_DST_IDX_BLE))
            {
                chunk = (uint16_t)(peripheralMTU - 3);
                if(chunk > sizeof(buf))
                {
                    chunk = sizeof(buf);
                }
                chunk = gw_tx_peek(GW_DST_IDX_BLE, buf, chunk);
                if(chunk == 0)
                {
                    break;
                }
                if(gw_ble_notify(buf, chunk) != SUCCESS)
                {
                    /* 控制器缓冲满或未使能 notify，稍后重试 */
                    failed = 1;
                    tmos_start_task(Peripheral_TaskID, SBP_SEND_BLE_EVT, 20);
                    break;
                }
                gw_tx_drop(GW_DST_IDX_BLE, chunk);
                gw_ble_tx_bytes += chunk;
            }

            if(failed || proto_export_pump() == 0)
            {
                break;
            }
        }
        return (events ^ SBP_SEND_BLE_EVT);
    }

    /* ---------------- 发送处理：USB 队列 + UART 队列 ---------------- */
    if(events & SBP_SEND_USB_EVT)
    {
        uint8_t  buf[64];
        uint16_t n;
        uint16_t sent;
        uint8_t  failed;

        for(;;)
        {
            failed = 0;
            while(gw_tx_used(GW_DST_IDX_USB))
            {
                n = gw_tx_peek(GW_DST_IDX_USB, buf, sizeof(buf));
                sent = usb_cdc_send(buf, n);
                if(sent == 0)
                {
                    /* EP1 IN 忙（主机本轮未取走），5ms 后重试 */
                    failed = 1;
                    tmos_start_task(Peripheral_TaskID, SBP_SEND_USB_EVT, 5);
                    break;
                }
                gw_tx_drop(GW_DST_IDX_USB, sent);
                gw_usb_tx_bytes += sent;
            }

            /* 队列排空后补投下一块流式导出数据 */
            if(failed || proto_export_pump() == 0)
            {
                break;
            }
        }

        /* UART 发送也在此轮询 */
        while(uart_port_poll()) { }
        return (events ^ SBP_SEND_USB_EVT);
    }

    return 0;
}

/*********************************************************************
 * @fn      Peripheral_ProcessTMOSMsg
 *********************************************************************/
static void Peripheral_ProcessTMOSMsg(tmos_event_hdr_t *pMsg)
{
    switch(pMsg->event)
    {
        case GATT_MSG_EVENT:
        {
            gattMsgEvent_t *pMsgEvent = (gattMsgEvent_t *)pMsg;

            if(pMsgEvent->method == ATT_MTU_UPDATED_EVENT)
            {
                peripheralMTU = pMsgEvent->msg.exchangeMTUReq.clientRxMTU;
                gw_status.ble_mtu = peripheralMTU;
            }
            break;
        }

        default:
            break;
    }
}

/* GAP 建连回调：保存句柄与连接参数、MTU 复位为默认值，置 ble_connected=1，
 * 并延时启动连接参数更新、2M PHY 切换、周期读 RSSI 三个任务。
 * 只支持单连接：若已有有效连接则直接 TerminateLink 断开新链，迟到的重复建连事件不会覆盖旧连接。 */
static void Peripheral_LinkEstablished(gapRoleEvent_t *pEvent)
{
    gapEstLinkReqEvent_t *event = (gapEstLinkReqEvent_t *)pEvent;

    if(peripheralConnList.connHandle != GAP_CONNHANDLE_INIT)
    {
        GAPRole_TerminateLink(pEvent->linkCmpl.connectionHandle);
    }
    else
    {
        peripheralConnList.connHandle = event->connectionHandle;
        peripheralConnList.connInterval = event->connInterval;
        peripheralConnList.connSlaveLatency = event->connLatency;
        peripheralConnList.connTimeout = event->connTimeout;
        peripheralMTU = ATT_MTU_SIZE;

        gw_status.ble_connected = 1;
        gw_status.ble_mtu = peripheralMTU;

        tmos_start_task(Peripheral_TaskID, SBP_PARAM_UPDATE_EVT, SBP_PARAM_UPDATE_DELAY);
        tmos_start_task(Peripheral_TaskID, SBP_PHY_UPDATE_EVT, SBP_PHY_UPDATE_DELAY);
        tmos_start_task(Peripheral_TaskID, SBP_READ_RSSI_EVT, SBP_READ_RSSI_EVT_PERIOD);
    }
}

/* GAP 断连回调：仅当句柄等于当前连接才处理，清 ble_connected/rssi/MTU、停读 RSSI 任务，
 * 调用 proto_export_abort() 中止 0x90 导出，再重新开广播等待重连。
 * 句柄不匹配的迟到断连事件直接忽略，避免误清新建立的连接。 */
static void Peripheral_LinkTerminated(gapRoleEvent_t *pEvent)
{
    gapTerminateLinkEvent_t *event = (gapTerminateLinkEvent_t *)pEvent;

    if(event->connectionHandle == peripheralConnList.connHandle)
    {
        peripheralConnList.connHandle = GAP_CONNHANDLE_INIT;
        peripheralConnList.connInterval = 0;
        peripheralConnList.connSlaveLatency = 0;
        peripheralConnList.connTimeout = 0;

        gw_status.ble_connected = 0;
        gw_status.ble_rssi = 0;
        gw_status.ble_mtu = ATT_MTU_SIZE;
        peripheralMTU = ATT_MTU_SIZE;

        tmos_stop_task(Peripheral_TaskID, SBP_READ_RSSI_EVT);

        /* 断线时中止流式导出（0x90），避免对着已断的链路继续投递 */
        proto_export_abort();

        /* Restart advertising（蓝牙总开关关闭时不重开，保持不可发现） */
        if(bleEnabled)
        {
            uint8_t advertising_enable = TRUE;
            GAPRole_SetParameter(GAPROLE_ADVERT_ENABLED, sizeof(uint8_t), &advertising_enable);
        }
    }
}

/* 周期读 RSSI 的结果回调（SBP_READ_RSSI_EVT 触发）：句柄匹配时把信号强度（dBm，int8 有符号）写入 gw_status.ble_rssi。
 * 非当前连接的回调忽略；断线时该值由 Peripheral_LinkTerminated 清零。 */
static void peripheralRssiCB(uint16_t connHandle, int8_t rssi)
{
    if(connHandle == peripheralConnList.connHandle)
    {
        gw_status.ble_rssi = rssi;
    }
}

static void peripheralParamUpdateCB(uint16_t connHandle, uint16_t connInterval,
                                    uint16_t connSlaveLatency, uint16_t connTimeout)
{
    if(connHandle == peripheralConnList.connHandle)
    {
        peripheralConnList.connInterval = connInterval;
        peripheralConnList.connSlaveLatency = connSlaveLatency;
        peripheralConnList.connTimeout = connTimeout;
    }
}

/* GAP 角色状态总回调（注册在 Peripheral_PeripheralCBs）：按 newState 与 pEvent->gap.opcode 二级分发，
 * 建连事件转 Peripheral_LinkEstablished，广播/等待态的断连事件转 Peripheral_LinkTerminated，其余忽略。
 * 易错点：同一状态会对应多种事件，必须再看 opcode，只判 newState 会误处理。 */
static void peripheralStateNotificationCB(gapRole_States_t newState, gapRoleEvent_t *pEvent)
{
    switch(newState & GAPROLE_STATE_ADV_MASK)
    {
        case GAPROLE_STARTED:
            break;

        case GAPROLE_ADVERTISING:
            if(pEvent->gap.opcode == GAP_LINK_TERMINATED_EVENT)
            {
                Peripheral_LinkTerminated(pEvent);
            }
            break;

        case GAPROLE_CONNECTED:
            if(pEvent->gap.opcode == GAP_LINK_ESTABLISHED_EVENT)
            {
                Peripheral_LinkEstablished(pEvent);
            }
            break;

        case GAPROLE_WAITING:
            if(pEvent->gap.opcode == GAP_LINK_TERMINATED_EVENT)
            {
                Peripheral_LinkTerminated(pEvent);
            }
            break;

        default:
            break;
    }
}

/*********************************************************************
 * @fn      ble_usb_ServiceEvt
 * @brief   透传服务回调：手机写入的数据 -> gw_dispatch 分发
 *********************************************************************/
static void ble_usb_ServiceEvt(uint16_t connection_handle, ble_usb_evt_t *p_evt)
{
    switch(p_evt->type)
    {
        case BLE_USB_EVT_BLE_DATA_RECIEVED:
            /* 1) 喂协议解析器：上位机命令帧 -> 立即组应答入对应口队列 */
            proto_feed(PROTO_PORT_BLE, (const uint8_t *)p_evt->data.p_data, p_evt->data.length);
            /* 2) 交给网关统计/备用路由（当前路由不透传） */
            gw_dispatch(GW_SRC_BLE, (const uint8_t *)p_evt->data.p_data, p_evt->data.length);
            /* 唤醒发送任务（应答可能走 BLE，也可能走 USB） */
            Peripheral_KickTx();
            break;

        case BLE_USB_EVT_TX_NOTI_ENABLED:
            /* 手机已订阅 notify（写 CCCD），此刻发送才能保证送达。
             * 发"设备就绪"事件帧，上位机收到后即校时进入巡检。 */
            proto_event_ready(PROTO_PORT_BLE);
            tmos_set_event(Peripheral_TaskID, SBP_SEND_BLE_EVT);
            break;

        default:
            break;
    }
}

/******************************** endfile @ peripheral ************************/
