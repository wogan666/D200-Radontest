/********************************** (C) COPYRIGHT *******************************
 * File Name          : usb_cdc.c
 * Description        : CDC-ACM 虚拟串口实现（EP0 控制 + EP1 批量收发 + EP4 通知）。
 *
 * 说明：参考 SDK EVT/EXAM/USB/Device/COM 与 EVT/EXAM/BLE/BLE_USB 的中断处理流程，
 *      但只保留单接口 CDC 需要的部分，并改为 bulk 端点 EP1 OUT/IN。
 *******************************************************************************/

#include "usb_cdc.h"
#include "CONFIG.h"
#include "gateway.h"
#include "proto.h"
#include "peripheral.h"
#include "pin_config.h"
#include "CH59x_common.h"
#include "CH59x_usbdev.h"
#include <string.h>

/* ------------------------------------------------------------------
 * USB 标准/类请求码
 * ------------------------------------------------------------------ */
#define USB_GET_DESCRIPTOR          0x06
#define USB_SET_ADDRESS             0x05
#define USB_GET_CONFIGURATION       0x08
#define USB_SET_CONFIGURATION       0x09
#define USB_CLEAR_FEATURE           0x01
#define USB_GET_INTERFACE           0x0A
#define USB_GET_STATUS              0x00

#define CDC_SET_LINE_CODING         0x20
#define CDC_GET_LINE_CODING         0x21
#define CDC_SET_CONTROL_LINE_STATE  0x22
#define CDC_SEND_BREAK              0x23

#define DEF_EP0_SIZE                64
#define CDC_BULK_SIZE               64

/* ------------------------------------------------------------------
 * 描述符
 * ------------------------------------------------------------------ */
/* VID 0x1209 / PID 0x5920：不属于任何厂商私有驱动，Win10+ 与 Linux
 * 会自动绑定系统自带的 CDC-ACM 驱动（usbser.sys / cdc_acm）。 */
static const uint8_t usb_dev_descr[] = {
    0x12, 0x01,             /* bLength, DEVICE                     */
    0x00, 0x02,             /* bcdUSB 2.00                         */
    0x02, 0x00, 0x00,       /* class CDC / subclass 0 / proto 0    */
    DEF_EP0_SIZE,           /* bMaxPacketSize0                     */
    0x09, 0x12,             /* idVendor  0x1209                    */
    0x20, 0x59,             /* idProduct 0x5920                    */
    0x00, 0x01,             /* bcdDevice 1.00                      */
    1, 2, 3,                /* iManufacturer/iProduct/iSerial      */
    0x01                    /* bNumConfigurations                  */
};

static const uint8_t usb_cfg_descr[] = {
    /* 配置描述符：总长 67 字节，2 个接口 */
    0x09, 0x02, 0x43, 0x00, 0x02, 0x01, 0x00, 0x80, 0x32,

    /* 接口 0：CDC 控制接口（ACM，1 个中断端点） */
    0x09, 0x04, 0x00, 0x00, 0x01, 0x02, 0x02, 0x01, 0x00,

    /* CDC 功能描述符 */
    0x05, 0x24, 0x00, 0x10, 0x01,               /* Header       */
    0x05, 0x24, 0x01, 0x00, 0x01,               /* Call Mgmt    */
    0x04, 0x24, 0x02, 0x02,                     /* ACM          */
    0x05, 0x24, 0x06, 0x00, 0x01,               /* Union        */

    /* EP4 IN 中断通知端点 */
    0x07, 0x05, 0x84, 0x03, 0x08, 0x00, 0x01,

    /* 接口 1：CDC 数据接口（2 个批量端点） */
    0x09, 0x04, 0x01, 0x00, 0x02, 0x0A, 0x00, 0x00, 0x00,

    /* EP1 OUT 批量 */
    0x07, 0x05, 0x01, 0x02, 0x40, 0x00, 0x00,
    /* EP1 IN 批量 */
    0x07, 0x05, 0x81, 0x02, 0x40, 0x00, 0x00,
};

#define USBD_MFG_STR    "TraeCode"
#define USBD_PROD_STR   "D200-BLE"
#define USBD_SER_STR    "GW592-0001"

#define USBD_MFG_BUF    40
#define USBD_PROD_BUF   48
#define USBD_SER_BUF    24

static uint8_t s_usb_mfg_str[USBD_MFG_BUF];
static uint8_t s_usb_prod_str[USBD_PROD_BUF];
static uint8_t s_usb_ser_str[USBD_SER_BUF];

/* 语言描述符 */
static const uint8_t usb_lang_descr[] = {0x04, 0x03, 0x09, 0x04};

/* ------------------------------------------------------------------
 * 端点缓冲区（64B 对齐，USB DMA 要求）
 * ------------------------------------------------------------------ */
__attribute__((aligned(4))) static uint8_t ep0_buf[64 + 64 + 64];   /* EP0 + EP4 OUT + EP4 IN */
__attribute__((aligned(4))) static uint8_t ep1_buf[64 + 64];        /* EP1 OUT + EP1 IN */
__attribute__((aligned(4))) static uint8_t ep2_buf[64 + 64];        /* 未使用，但 DMA 指针需合法 */
__attribute__((aligned(4))) static uint8_t ep3_buf[64 + 64];

/* ------------------------------------------------------------------
 * 状态
 * ------------------------------------------------------------------ */
static uint8_t  s_dev_config;                  /* USB 配置值 */
static uint8_t  s_ep0_req_code;                /* 当前请求码 */
static uint16_t s_ep0_req_len;                 /* 剩余待传长度 */
static const uint8_t *s_ep0_descr;             /* 描述符游标 */
static uint8_t  s_pending_addr;                /* SET_ADDRESS 暂存地址，IN 状态包发完后生效 */

static uint32_t s_line_baud;
static uint8_t  s_line_stop;
static uint8_t  s_line_parity;
static uint8_t  s_line_bits;

/* EP4 IN 通知（SERIAL_STATE） */
static uint8_t  s_serial_state[10];
static uint8_t  s_serial_state_pending;

#ifndef LO_UINT16                 /* CONFIG.h 链已定义则沿用，避免重定义告警 */
#define LO_UINT16(v)  ((uint8_t)((v) & 0xFF))
#endif
#ifndef HI_UINT16
#define HI_UINT16(v)  ((uint8_t)(((v) >> 8) & 0xFF))
#endif

/* ------------------------------------------------------------------
 * 字符串描述符
 * ------------------------------------------------------------------ */
/*********************************************************************
 * @fn      make_string_descr
 *
 * @brief   把 ASCII 字符串转成 USB 字符串描述符（UTF-16LE 编码）。
 *          格式：[0]=总长度(2+2n)，[1]=类型 0x03，之后每字符 2 字节。
 *          枚举时主机 GET_DESCRIPTOR(STRING, idx) 取走其中一段：
 *          idx 1=厂商名 / 2=产品名 / 3=序列号（对应设备描述符里的
 *          iManufacturer/iProduct/iSerialNumber）。
 *********************************************************************/
static void make_string_descr(uint8_t *dst, const char *ascii)
{
    uint8_t n = (uint8_t)strlen(ascii);
    uint8_t i;

    dst[0] = (uint8_t)(2 + 2 * n);
    dst[1] = 0x03;
    for(i = 0; i < n; i++)
    {
        dst[2 + 2 * i] = (uint8_t)ascii[i];
        dst[3 + 2 * i] = 0x00;
    }
}

/* ------------------------------------------------------------------
 * 底层端点操作
 * ------------------------------------------------------------------ */
/* 数据方向为 OUT(0x00) 或 IN(0x80) */
#define EP_ADDR(dir, num)       ((uint8_t)((dir) | (num)))

/* ------------------------------------------------------------------
 * USB 中断传输处理
 * ------------------------------------------------------------------ */
/*********************************************************************
 * @fn      USB_DevTransProcess
 *
 * @brief   USB 事件总处理，由 USB_IRQHandler 在每次 USB 中断时调用。
 *          整个设备端 USB 逻辑都围着这里的 switch 转："主机点到我了，
 *          点的是哪个信箱（端点）？我该不该给它？"
 *
 *          事件一：RB_UIF_TRANSFER —— 一次传输完成，按"令牌+端点号"分发：
 *            UIS_TOKEN_IN      EP0 发送阶段：描述符超 64B 时按游标
 *                              (s_ep0_descr/s_ep0_req_len) 分片续传；
 *                              SET_ADDRESS 的状态包发完才写新地址（延后生效）
 *            UIS_TOKEN_OUT     EP0 接收阶段：收 SET_LINE_CODING 的 7B 参数
 *            UIS_TOKEN_OUT|1   EP1 OUT：上位机命令帧到达硬件已 DMA 进
 *                              ep1_buf 前 64B -> proto_feed() 解析并组应答
 *            UIS_TOKEN_IN|1    EP1 IN：主机取走上包 -> T_RES=NAK 摘牌腾空
 *            UIS_TOKEN_IN|4    EP4 IN：通知包取走（预留，当前从不发送）
 *          随后若 RB_UIS_SETUP_ACT 置位，处理 EP0 的 8 字节 SETUP 信封：
 *            - 标准请求：读描述符 / 设地址 / 设配置（枚举 9 步都在这）
 *            - CDC 类请求：线路编码 / DTR（wIndex 指明发给接口 0）
 *            - 认不出的请求回 STALL（明确拒绝，主机不会重试）
 *
 *          事件二：RB_UIF_BUS_RST —— 主机复位总线：地址/配置清 0，
 *                  各端点回"收=ACK 发=NAK"的初始握手态，重新枚举。
 *          事件三：RB_UIF_SUSPEND —— 总线挂起（主机休眠），仅清标志。
 *********************************************************************/
void USB_DevTransProcess(void)
{
    uint8_t  intflag = R8_USB_INT_FG;
    uint8_t  token;

    if(intflag & RB_UIF_TRANSFER)
    {
        token = (uint8_t)(R8_USB_INT_ST & (MASK_UIS_TOKEN | MASK_UIS_ENDP));

        switch(token)
        {
            /* ---------------- EP0 控制端点 ---------------- */
            case UIS_TOKEN_IN:
                /* SET_ADDRESS 的 0 长度状态包已发送完成，现在更新设备地址 */
                if(s_ep0_req_code == USB_SET_ADDRESS)
                {
                    R8_USB_DEV_AD = (uint8_t)((R8_USB_DEV_AD & RB_UDA_GP_BIT) | s_pending_addr);
                }

                if(s_ep0_req_code == USB_GET_DESCRIPTOR && s_ep0_req_len > 0)
                {
                    uint8_t n = (uint8_t)((s_ep0_req_len > DEF_EP0_SIZE) ? DEF_EP0_SIZE : s_ep0_req_len);
                    memcpy(pEP0_DataBuf, s_ep0_descr, n);
                    s_ep0_req_len -= n;
                    s_ep0_descr   += n;
                    R8_UEP0_T_LEN = n;
                    R8_UEP0_CTRL ^= RB_UEP_T_TOG;
                }
                else
                {
                    /* 其余情况（含状态阶段）上传 0 长度 */
                    R8_UEP0_T_LEN = 0;
                    R8_UEP0_CTRL = UEP_R_RES_ACK | UEP_T_RES_NAK;
                }
                break;

            case UIS_TOKEN_OUT:
                /* 控制写的数据阶段：数据已在 EP0 缓冲区里，按需取走 */
                if(s_ep0_req_code == CDC_SET_LINE_CODING)
                {
                    memcpy(&s_line_baud, pEP0_DataBuf, 4);
                    s_line_stop   = pEP0_DataBuf[4];
                    s_line_parity = pEP0_DataBuf[5];
                    s_line_bits   = pEP0_DataBuf[6];
                }
                /* 准备状态阶段的 0 长度 IN 响应（DATA1） */
                R8_UEP0_T_LEN = 0;
                R8_UEP0_CTRL = RB_UEP_R_TOG | RB_UEP_T_TOG | UEP_R_RES_ACK | UEP_T_RES_ACK;
                break;

            /* ---------------- EP1 OUT：主机 -> MCU ---------------- */
            case (UIS_TOKEN_OUT | 1):
                if(R8_USB_INT_ST & RB_UIS_TOG_OK)
                {
                    uint8_t len = R8_USB_RX_LEN;
                    if(len)
                    {
                        /* 1) 喂协议解析器：上位机命令帧 -> 立即组应答入队 */
                        proto_feed(PROTO_PORT_USB, pEP1_OUT_DataBuf, len);
                        /* 2) 交给网关统计/备用路由（当前路由不透传） */
                        gw_dispatch(GW_SRC_USB, pEP1_OUT_DataBuf, len);
                        Peripheral_KickTx();
                    }
                }
                break;

            /* ---------------- EP1 IN：批量上传完成 ---------------- */
            case (UIS_TOKEN_IN | 1):
                R8_UEP1_CTRL = (uint8_t)((R8_UEP1_CTRL & ~MASK_UEP_T_RES) | UEP_T_RES_NAK);
                break;

            /* ---------------- EP4 IN：CDC 中断通知 ---------------- */
            case (UIS_TOKEN_IN | 4):
                R8_UEP4_CTRL = (uint8_t)((R8_UEP4_CTRL & ~MASK_UEP_T_RES) | UEP_T_RES_NAK);
                break;

            default:
                break;
        }

        R8_USB_INT_FG = RB_UIF_TRANSFER;

        /* -------------- SETUP 包 -------------- */
        if(R8_USB_INT_ST & RB_UIS_SETUP_ACT)
        {
            uint8_t  req_type = pSetupReqPak->bRequestType;
            uint8_t  req      = pSetupReqPak->bRequest;
            uint16_t req_len  = pSetupReqPak->wLength;
            uint8_t  err      = 0;

            R8_UEP0_CTRL = RB_UEP_R_TOG | RB_UEP_T_TOG | UEP_R_RES_ACK | UEP_T_RES_NAK;

            s_ep0_req_code = req;
            s_ep0_req_len  = req_len;

            if((req_type & USB_REQ_TYP_MASK) == USB_REQ_TYP_STANDARD)
            {
                switch(req)
                {
                    case USB_GET_DESCRIPTOR:
                    /* 主机"查户口"：wValue 高字节选类型 1=设备/2=配置/3=字符串。
                     * 记下描述符指针和总长，EP0 每 64B 分一包发（游标推进），
                     * 后续 IN 事务在 UIS_TOKEN_IN 分支续传。 */
                    {
                        uint8_t type = (uint8_t)(pSetupReqPak->wValue >> 8);
                        uint8_t idx  = (uint8_t)(pSetupReqPak->wValue & 0xFF);

                        switch(type)
                        {
                            case USB_DESCR_TYP_DEVICE:
                                s_ep0_descr = usb_dev_descr;
                                s_ep0_req_len = sizeof(usb_dev_descr);
                                break;
                            case USB_DESCR_TYP_CONFIG:
                                s_ep0_descr = usb_cfg_descr;
                                s_ep0_req_len = sizeof(usb_cfg_descr);
                                break;
                            case USB_DESCR_TYP_STRING:
                                switch(idx)
                                {
                                    case 0:
                                        s_ep0_descr = usb_lang_descr;
                                        s_ep0_req_len = usb_lang_descr[0];
                                        break;
                                    case 1:
                                        s_ep0_descr = s_usb_mfg_str;
                                        s_ep0_req_len = s_usb_mfg_str[0];
                                        break;
                                    case 2:
                                        s_ep0_descr = s_usb_prod_str;
                                        s_ep0_req_len = s_usb_prod_str[0];
                                        break;
                                    case 3:
                                        s_ep0_descr = s_usb_ser_str;
                                        s_ep0_req_len = s_usb_ser_str[0];
                                        break;
                                    default:
                                        err = 1;
                                        break;
                                }
                                break;
                            default:
                                err = 1;
                                break;
                        }

                        if(!err)
                        {
                            if(req_len > s_ep0_req_len) req_len = s_ep0_req_len;
                            s_ep0_req_len = req_len;
                            {
                                uint8_t n = (uint8_t)((req_len > DEF_EP0_SIZE) ? DEF_EP0_SIZE : req_len);
                                memcpy(pEP0_DataBuf, s_ep0_descr, n);
                                s_ep0_descr   += n;
                                s_ep0_req_len -= n;
                                R8_UEP0_T_LEN = n;
                                R8_UEP0_CTRL = RB_UEP_R_TOG | RB_UEP_T_TOG | UEP_R_RES_ACK | UEP_T_RES_ACK;
                            }
                            break;
                        }
                    }
                    break;

                    case USB_SET_ADDRESS:
                        /* 地址在 IN 状态包发送完成后才生效（见 UIS_TOKEN_IN 分支） */
                        s_pending_addr = (uint8_t)(pSetupReqPak->wValue & 0xFF);
                        R8_UEP0_T_LEN = 0;
                        R8_UEP0_CTRL  = RB_UEP_R_TOG | RB_UEP_T_TOG | UEP_R_RES_ACK | UEP_T_RES_ACK;
                        break;

                    case USB_GET_CONFIGURATION:
                        /* 主机回查当前配置号，正常返回 1（已配置）或 0 */
                        pEP0_DataBuf[0] = s_dev_config;
                        if(req_len > 1) req_len = 1;
                        R8_UEP0_T_LEN = (uint8_t)req_len;
                        R8_UEP0_CTRL  = RB_UEP_R_TOG | RB_UEP_T_TOG | UEP_R_RES_ACK | UEP_T_RES_ACK;
                        break;

                    case USB_SET_CONFIGURATION:
                        /* 枚举最后一步：非 0 = 端点正式生效，COM 口就绪。
                         * 置位 gw_status 并通知主循环发"USB 就绪"帧。 */
                        s_dev_config = (uint8_t)(pSetupReqPak->wValue & 0xFF);
                        gw_status.usb_configured = (s_dev_config != 0);
                        if(gw_status.usb_configured)
                        {
                            /* 枚举完成，通知主循环走"延迟 1s 发就绪帧"流程 */
                            tmos_set_event(Peripheral_TaskID, SBP_USB_READY_EVT);
                        }
                        R8_UEP0_T_LEN = 0;
                        R8_UEP0_CTRL  = RB_UEP_R_TOG | RB_UEP_T_TOG | UEP_R_RES_ACK | UEP_T_RES_ACK;
                        break;

                    case USB_GET_INTERFACE:
                        /* 备用设置查询：本工程无 alternate setting，恒回 0 */
                        pEP0_DataBuf[0] = 0;
                        R8_UEP0_T_LEN = 1;
                        R8_UEP0_CTRL  = RB_UEP_R_TOG | RB_UEP_T_TOG | UEP_R_RES_ACK | UEP_T_RES_ACK;
                        break;

                    case USB_GET_STATUS:
                        /* 自供电/远程唤醒能力：总线供电、不支持远程唤醒 -> 全 0 */
                        pEP0_DataBuf[0] = 0;
                        pEP0_DataBuf[1] = 0;
                        R8_UEP0_T_LEN = 2;
                        R8_UEP0_CTRL  = RB_UEP_R_TOG | RB_UEP_T_TOG | UEP_R_RES_ACK | UEP_T_RES_ACK;
                        break;

                    case USB_CLEAR_FEATURE:
                        /* 清特性（如端点 halt）：本工程无暂停逻辑，空应答即可 */
                        R8_UEP0_T_LEN = 0;
                        R8_UEP0_CTRL  = RB_UEP_R_TOG | RB_UEP_T_TOG | UEP_R_RES_ACK | UEP_T_RES_ACK;
                        break;

                    default:
                        err = 1;
                        break;
                }
            }
            else if((req_type & USB_REQ_TYP_MASK) == USB_REQ_TYP_CLASS)
            {
                switch(req)
                {
                    case CDC_GET_LINE_CODING:
                        memcpy(pEP0_DataBuf, &s_line_baud, 4);
                        pEP0_DataBuf[4] = s_line_stop;
                        pEP0_DataBuf[5] = s_line_parity;
                        pEP0_DataBuf[6] = s_line_bits;
                        R8_UEP0_T_LEN = 7;
                        R8_UEP0_CTRL  = RB_UEP_R_TOG | RB_UEP_T_TOG | UEP_R_RES_ACK | UEP_T_RES_ACK;
                        break;

                    case CDC_SET_LINE_CODING:
                        /* 数据在 OUT 数据阶段到达，见 UIS_TOKEN_OUT 分支 */
                        R8_UEP0_T_LEN = 0;
                        R8_UEP0_CTRL  = RB_UEP_R_TOG | RB_UEP_T_TOG | UEP_R_RES_ACK | UEP_T_RES_ACK;
                        break;

                    case CDC_SET_CONTROL_LINE_STATE:
                        gw_status.usb_dtr = (uint8_t)(pSetupReqPak->wValue & 0x01);
                        R8_UEP0_T_LEN = 0;
                        R8_UEP0_CTRL  = RB_UEP_R_TOG | RB_UEP_T_TOG | UEP_R_RES_ACK | UEP_T_RES_ACK;
                        break;

                    case CDC_SEND_BREAK:
                        R8_UEP0_T_LEN = 0;
                        R8_UEP0_CTRL  = RB_UEP_R_TOG | RB_UEP_T_TOG | UEP_R_RES_ACK | UEP_T_RES_ACK;
                        break;

                    default:
                        err = 1;
                        break;
                }
            }
            else
            {
                err = 1;
            }

            if(err)
            {
                /* STALL */
                R8_UEP0_CTRL = RB_UEP_R_TOG | RB_UEP_T_TOG | UEP_R_RES_STALL | UEP_T_RES_STALL;
            }

            R8_USB_INT_FG = RB_UIF_TRANSFER;
        }
    }
    else if(intflag & RB_UIF_BUS_RST)
    {
        R8_USB_DEV_AD = 0;
        s_dev_config   = 0;
        s_ep0_req_code = 0;
        s_ep0_req_len  = 0;
        s_pending_addr = 0;
        gw_status.usb_configured = 0;
        R8_UEP0_CTRL = UEP_R_RES_ACK | UEP_T_RES_NAK;
        R8_UEP1_CTRL = UEP_R_RES_ACK | UEP_T_RES_NAK | RB_UEP_AUTO_TOG;
        R8_UEP2_CTRL = UEP_R_RES_ACK | UEP_T_RES_NAK | RB_UEP_AUTO_TOG;
        R8_UEP3_CTRL = UEP_R_RES_ACK | UEP_T_RES_NAK | RB_UEP_AUTO_TOG;
        R8_UEP4_CTRL = UEP_R_RES_ACK | UEP_T_RES_NAK | RB_UEP_AUTO_TOG;
        R8_USB_INT_FG = RB_UIF_BUS_RST;
    }
    else if(intflag & RB_UIF_SUSPEND)
    {
        R8_USB_INT_FG = RB_UIF_SUSPEND;
    }
    else
    {
        R8_USB_INT_FG = intflag;
    }
}

/*********************************************************************
 * @fn      USB_IRQHandler
 *
 * @brief   USB 硬件中断向量入口。传输完成、总线复位、挂起都会触发，
 *          全部交给 USB_DevTransProcess 统一处理。
 *          注意：中断里只做"收下 + 记账 + 挂牌"，不做 Flash 操作、
 *          不阻塞等待 —— 业务处理全部推迟到主循环任务。
 *********************************************************************/
__INTERRUPT
__attribute__((section(".highcode")))
void USB_IRQHandler(void)
{
    USB_DevTransProcess();
}

/* ------------------------------------------------------------------
 * 对外接口
 * ------------------------------------------------------------------ */
/*********************************************************************
 * @fn      usb_cdc_init
 *
 * @brief   上电初始化 USB 设备栈（peripheral_main 里调用一次）。
 *          1) 生成三个字符串描述符（厂商/产品/序列号，UTF-16LE）
 *          2) 默认线路编码 115200-8-N-1 —— 虚拟串口没有真实 UART
 *             时钟，波特率对收发毫无影响，这里只是备查
 *          3) 把 ep0~ep3_buf 挂到端点 DMA 指针：之后硬件收发直接
 *             读写这几块 RAM，CPU 不碰 USB 线
 *          4) USB_DeviceInit() 使能 USB 外设并复位 EP0~EP4 寄存器
 *          5) 打开 NVIC 中断。之后插上电脑的枚举 9 步全部由
 *             USB_DevTransProcess 被动应答完成，设备端不会主动说话。
 *********************************************************************/
void usb_cdc_init(void)
{
    /* 生成字符串描述符 */
    make_string_descr(s_usb_mfg_str, USBD_MFG_STR);
    make_string_descr(s_usb_prod_str, USBD_PROD_STR);
    make_string_descr(s_usb_ser_str, USBD_SER_STR);

    s_line_baud   = 115200;
    s_line_stop   = 0;
    s_line_parity = 0;
    s_line_bits   = 8;

    pEP0_RAM_Addr = ep0_buf;
    pEP1_RAM_Addr = ep1_buf;
    pEP2_RAM_Addr = ep2_buf;
    pEP3_RAM_Addr = ep3_buf;

    USB_DeviceInit();
    PFIC_EnableIRQ(USB_IRQn);
}

/* 是否完成枚举（SET_CONFIGURATION 非 0 后为 1）。
 * 注意：返回 1 只代表"驱动已就绪"，不代表上位机打开了串口。 */
uint8_t usb_cdc_configured(void)
{
    return gw_status.usb_configured;
}

/* 上位机是否拉高 DTR —— 串口被真实打开的信号。
 * 可靠的"上位机在线"判断依据（枚举完成但没人打开串口时为 0）。 */
uint8_t usb_cdc_dtr(void)
{
    return gw_status.usb_dtr;
}

/*********************************************************************
 * @fn      usb_cdc_send
 *
 * @brief   把一包数据放进 EP1 IN 发件箱（<=64 字节），等主机来取。
 *          三步：检查可发 -> memcpy 到 ep1_buf 后 64B ->
 *          DevEP1_IN_Deal 置 T_LEN 并挂 T_RES=ACK"有货"牌。
 *          注意挂上牌子时一个字节都还没出去 —— 真正的搬运发生在
 *          主机下次发 IN 令牌(0x81)那一刻，由硬件 DMA 完成。
 *
 * @return  实际接收的长度；0 = 未枚举，或上一包还没被主机取走
 *          (T_RES 仍为 ACK，信箱未腾空)。本函数不阻塞，返回 0 时
 *          调用方不丢数据，由 peripheral.c 发送循环 5ms 后重试。
 *********************************************************************/
uint16_t usb_cdc_send(const uint8_t *data, uint16_t len)
{
    if(!gw_status.usb_configured) return 0;
    if(len > CDC_BULK_SIZE) len = CDC_BULK_SIZE;

    /* 上一个包还没被主机取走 */
    if((R8_UEP1_CTRL & MASK_UEP_T_RES) == UEP_T_RES_ACK) return 0;

    memcpy(pEP1_IN_DataBuf, data, len);
    DevEP1_IN_Deal((uint8_t)len);
    /* 字节统计由调用方（peripheral.c 发送循环）统一记账，这里不加，避免重复 */
    return len;
}

/* 读回主机当前设置的串口参数（接口 0 上 SET_LINE_CODING 收到的值）。
 * 参数可为 NULL 跳过。虚拟串口没有真实 UART，波特率仅供显示/记录。 */
void usb_cdc_get_line_coding(uint32_t *baud, uint8_t *stop, uint8_t *parity, uint8_t *bits)
{
    if(baud)   *baud   = s_line_baud;
    if(stop)   *stop   = s_line_stop;
    if(parity) *parity = s_line_parity;
    if(bits)   *bits   = s_line_bits;
}

/* CDC SERIAL_STATE 通知（预留接口，当前未被调用）。
 * 正式启用时把 DSR/DCD 等线路状态组成 2 字节，经 EP4 IN 以中断
 * 传输（每 1ms 轮询）上报主机。本工程 EP4 存在的意义只是满足
 * CDC 规范"控制接口必须带一个中断端点"，不发送任何数据。 */
void usb_cdc_notify_serial_state(void)
{
    (void)s_serial_state;
    s_serial_state_pending = 0;
}
