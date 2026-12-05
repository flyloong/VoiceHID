/* Derived from WCH HID_CompliantDev. WCH MCU use only; original copyright (c) WCH 2021. */

#include "CONFIG.h"
#include "HAL.h"
#include "radio_link.h"
#include "voice_wire.h"
__attribute__((aligned(4))) uint32_t MEM_BUF[BLE_MEMHEAP_SIZE/4];
const uint8_t MacAddr[6]={0x84,0xc2,0xe4,3,2,3};

#define USB_INTERFACE_MAX_NUM       1

#define USB_INTERFACE_MAX_INDEX      0

#define DevEP0SIZE    0x40

#define DevEP1SIZE    0x40

const uint8_t MyDevDescr[] = {0x12,0x01,0x10,0x01,0x00,0x00,0x00,DevEP0SIZE,0x3d,0x41,0x07,0x21,0x00,0x00,0x01,0x02,0x00,0x01};

const uint8_t MyCfgDescr[] = {

    0x09,0x02,0x29,0x00,USB_INTERFACE_MAX_NUM,0x01,0x00,0x80,0x32,               
    0x09,0x04,0x00,0x00,0x02,0x03,0x01,0x01,0x00,               
    0x09,0x21,0x00,0x01,0x00,0x01,0x22,0x3f,0x00,               
    0x07,0x05,0x81,0x03,0x08,0x00,0x01,              
    0x07,0x05,0x01,0x03,DevEP1SIZE,0x00,0x01               
};

const uint8_t HIDDescr[] = {0x5,0x1,0x9,0x6,0xa1,0x1,0x5,0x7,0x19,0xe0,0x29,0xe7,0x15,0x0,0x25,0x1,0x75,0x1,0x95,0x8,0x81,0x2,0x95,0x1,0x75,0x8,0x81,0x1,0x95,0x5,0x75,0x1,0x5,0x8,0x19,0x1,0x29,0x5,0x91,0x2,0x95,0x1,0x75,0x3,0x91,0x1,0x95,0x6,0x75,0x8,0x15,0x0,0x25,0x65,0x5,0x7,0x19,0x0,0x29,0x65,0x81,0x0,0xc0};

const uint8_t MyLangDescr[] = {0x04, 0x03, 0x09, 0x04};

const uint8_t MyManuInfo[] = {0x0E, 0x03, 'w', 0, 'c', 0, 'h', 0, '.', 0, 'c', 0, 'n', 0};

const uint8_t MyProdInfo[] = {0x1e,0x3,0x56,0x0,0x6f,0x0,0x69,0x0,0x63,0x0,0x65,0x0,0x48,0x0,0x49,0x0,0x44,0x0,0x20,0x0,0x52,0x0,0x46,0x0,0x20,0x0,0x52,0x0,0x58,0x0};

#ifdef VOICE_RF_RX_DIAGNOSTICS
/* Unadvertised USB string descriptors preserve the keyboard interface and reports. */
static uint8_t diagnostic_string[58];
static const uint8_t *radio_counters_descriptor(unsigned index)
{
    uint32_t values[3];
    volatile radio_rx_diagnostics_t *d=&radio_rx_diagnostics;
    switch(index) {
        case 4: values[0]=d->rx_valid; values[1]=d->rx_rejected; values[2]=d->state_fresh; break;
        case 5: values[0]=d->ack_queued; values[1]=d->ack_finished; values[2]=d->ack_failed; break;
        case 6: values[0]=d->usb_queued; values[1]=d->usb_completed; values[2]=d->usb_busy; break;
        default: values[0]=d->listen_failed; values[1]=d->rx_mailbox_overrun; values[2]=d->rf_init_status; break;
    }
    static const char digits[]="0123456789abcdef";
    unsigned off=2;
    diagnostic_string[1]=USB_DESCR_TYP_STRING;
    diagnostic_string[off++]='R'; diagnostic_string[off++]=0;
    diagnostic_string[off++]='0'+index; diagnostic_string[off++]=0;
    for (unsigned v=0; v<3; ++v) {
        for (int shift=28; shift>=0; shift-=4) {
            diagnostic_string[off++]=digits[(values[v]>>shift)&15];
            diagnostic_string[off++]=0;
        }
    }
    diagnostic_string[0]=off;
    return diagnostic_string;
}
#endif
volatile uint8_t DevConfig, Ready = 0;
static volatile uint8_t usb_suspended,usb_epoch;

uint8_t        SetupReqCode;

uint16_t       SetupReqLen;

const uint8_t *pDescr;

uint8_t        Report_Value[USB_INTERFACE_MAX_INDEX+1] = {0x00};

uint8_t        Idle_Value[USB_INTERFACE_MAX_INDEX+1] = {0x00};

uint8_t        USB_SleepStatus = 0x00; 

uint8_t HID_Buf[8];

__attribute__((aligned(4))) uint8_t EP0_Databuf[64 + 64 + 64]; 
__attribute__((aligned(4))) uint8_t EP1_Databuf[64 + 64];      
__attribute__((aligned(4))) uint8_t EP2_Databuf[64 + 64];      
__attribute__((aligned(4))) uint8_t EP3_Databuf[64 + 64];      

void USB_DevTransProcess(void)  
{

    uint8_t len, chtype;        
    uint8_t intflag, errflag = 0;   

    intflag = R8_USB_INT_FG;        

    if(intflag & RB_UIF_TRANSFER)   
    {

        if((R8_USB_INT_ST & MASK_UIS_TOKEN) != MASK_UIS_TOKEN) 
        {

            switch(R8_USB_INT_ST & (MASK_UIS_TOKEN | MASK_UIS_ENDP))    
            
            {                           
                case UIS_TOKEN_IN:      
                {                       
                    switch(SetupReqCode)
                    {

                        case USB_GET_DESCRIPTOR:    
                            len = SetupReqLen >= DevEP0SIZE ? DevEP0SIZE : SetupReqLen; 
                            memcpy(pEP0_DataBuf, pDescr, len);
                            
                            SetupReqLen -= len;     
                            pDescr += len;          
                            R8_UEP0_T_LEN = len;    
                            R8_UEP0_CTRL ^= RB_UEP_T_TOG;   
                            break;                  
                        case USB_SET_ADDRESS:       
                            R8_USB_DEV_AD = (R8_USB_DEV_AD & RB_UDA_GP_BIT) | SetupReqLen;

                            R8_UEP0_CTRL = UEP_R_RES_ACK | UEP_T_RES_NAK;

                            break;                                                  

                        case USB_SET_FEATURE:       
                            break;

                        default:

                            R8_UEP0_T_LEN = 0;      
                            R8_UEP0_CTRL = UEP_R_RES_ACK | UEP_T_RES_NAK;

                            Ready = 1;

                            break;

                    }

                }

                break;

                case UIS_TOKEN_OUT:     
                {                       
                    len = R8_USB_RX_LEN;    
                }

                break;

                case UIS_TOKEN_OUT | 1: 
                {

                    if(R8_USB_INT_ST & RB_UIS_TOG_OK)   
                    { 
                        R8_UEP1_CTRL ^= RB_UEP_R_TOG;   
                        len = R8_USB_RX_LEN;        
                        DevEP1_OUT_Deal(len);       
                    }

                }

                break;

                case UIS_TOKEN_IN | 1: 
#ifdef VOICE_RF_RX_DIAGNOSTICS
                    ++radio_rx_diagnostics.usb_completed;
#endif
                    R8_UEP1_CTRL ^= RB_UEP_T_TOG;       
                    R8_UEP1_CTRL = (R8_UEP1_CTRL & ~MASK_UEP_T_RES) | UEP_T_RES_NAK;    
                    Ready = 1;

                    break;

            }

            R8_USB_INT_FG = RB_UIF_TRANSFER;    
        }

        if(R8_USB_INT_ST & RB_UIS_SETUP_ACT) 
        {

            R8_UEP0_CTRL = RB_UEP_R_TOG | RB_UEP_T_TOG | UEP_R_RES_ACK | UEP_T_RES_NAK;

            SetupReqLen = pSetupReqPak->wLength;    
            SetupReqCode = pSetupReqPak->bRequest;  
            chtype = pSetupReqPak->bRequestType;    

            len = 0;

            errflag = 0;

            if((pSetupReqPak->bRequestType & USB_REQ_TYP_MASK) != USB_REQ_TYP_STANDARD) 
            {

                if(pSetupReqPak->wIndex > USB_INTERFACE_MAX_INDEX){errflag=0xff;}
                else if(pSetupReqPak->bRequestType & 0x40)   
                {

                }

                else if(pSetupReqPak->bRequestType & 0x20)  
                {   
                    switch(SetupReqCode)
                    {

                        case 0x01:
                            memcpy(EP0_Databuf,HID_Buf,8);len=8;break;
                        case DEF_USB_SET_IDLE:          
                            Idle_Value[pSetupReqPak->wIndex] = (uint8_t)(pSetupReqPak->wValue>>8);

                            break; 

                        case DEF_USB_SET_REPORT:      
                            break;

                        case DEF_USB_SET_PROTOCOL:  
                            Report_Value[pSetupReqPak->wIndex] = (uint8_t)(pSetupReqPak->wValue);

                            break;

                        case DEF_USB_GET_IDLE:          
                            EP0_Databuf[0] = Idle_Value[pSetupReqPak->wIndex];

                            len = 1;

                            break;

                        case DEF_USB_GET_PROTOCOL:      
                            EP0_Databuf[0] = Report_Value[pSetupReqPak->wIndex];

                            len = 1;

                            break;

                        default:

                            errflag = 0xFF;

                    }

                }

            }

            else    
            {

                switch(SetupReqCode)    
                {

                    case USB_GET_DESCRIPTOR:    
                    {

                        switch(((pSetupReqPak->wValue) >> 8))   
                        {

                            case USB_DESCR_TYP_DEVICE:  
                            {

                                pDescr = MyDevDescr;    
                                len = MyDevDescr[0];    
                            }

                            break;

                            case USB_DESCR_TYP_CONFIG:  
                            {

                                pDescr = MyCfgDescr;    
                                len = MyCfgDescr[2];    
                            }

                            break;

                            case USB_DESCR_TYP_HID:     
                                switch((pSetupReqPak->wIndex) & 0xff)       
                                {

                                    case 0:

                                        pDescr = (uint8_t *)(&MyCfgDescr[18]);  
                                        len = 9;

                                        break;

                                    default:

                                        errflag = 0xff;

                                        break;

                                }

                                break;

                            case USB_DESCR_TYP_REPORT:  
                            {

                                if(((pSetupReqPak->wIndex) & 0xff) == 0) 
                                {

                                    pDescr = HIDDescr; 
                                    len = sizeof(HIDDescr);

                                }

                                else

                                    len = 0xff; 
                            }

                            break;

                            case USB_DESCR_TYP_STRING:  
                            {

                                switch((pSetupReqPak->wValue) & 0xff)   
                                {

                                    case 1:

                                        pDescr = MyManuInfo;

                                        len = MyManuInfo[0];

                                        break;

                                    case 2:

                                        pDescr = MyProdInfo;

                                        len = MyProdInfo[0];

                                        break;

                                    case 0:

                                        pDescr = MyLangDescr;

                                        len = MyLangDescr[0];

                                        break;

#ifdef VOICE_RF_RX_DIAGNOSTICS
                                    case 4: case 5: case 6: case 7:
                                        pDescr = radio_counters_descriptor(pSetupReqPak->wValue & 0xff);
                                        len = pDescr[0];
                                        break;
#endif
                                    default:

                                        errflag = 0xFF; 
                                        break;

                                }

                            }

                            break;

                            default:

                                errflag = 0xff;

                                break;

                        }

                        if(SetupReqLen > len)

                            SetupReqLen = len;      
                        len = (SetupReqLen >= DevEP0SIZE) ? DevEP0SIZE : SetupReqLen;   
                        memcpy(pEP0_DataBuf, pDescr, len);  
                        pDescr += len;

                    }

                    break;

                    case USB_SET_ADDRESS:       
                        SetupReqLen = (pSetupReqPak->wValue) & 0xff;    
                        break;                                          

                    case USB_GET_CONFIGURATION: 
                        pEP0_DataBuf[0] = DevConfig;    
                        if(SetupReqLen > 1)

                            SetupReqLen = 1;    
                        break;

                    case USB_SET_CONFIGURATION: 
                        ++usb_epoch;memset(HID_Buf,0,8);R8_UEP1_CTRL=(R8_UEP1_CTRL&~MASK_UEP_T_RES)|UEP_T_RES_NAK;DevConfig = (pSetupReqPak->wValue) & 0xff;  
                        break;

                    case USB_CLEAR_FEATURE:     
                    {

                        if((pSetupReqPak->bRequestType & USB_REQ_RECIP_MASK) == USB_REQ_RECIP_ENDP) 
                        {

                            switch((pSetupReqPak->wIndex) & 0xff)   
                            {       
                                case 0x81:      
                                    R8_UEP1_CTRL = (R8_UEP1_CTRL & ~(RB_UEP_T_TOG | MASK_UEP_T_RES)) | UEP_T_RES_NAK;

                                    break;

                                case 0x01:      
                                    R8_UEP1_CTRL = (R8_UEP1_CTRL & ~(RB_UEP_R_TOG | MASK_UEP_R_RES)) | UEP_R_RES_ACK;

                                    break;

                                default:

                                    errflag = 0xFF; 
                                    break;

                            }

                        }

                        else if((pSetupReqPak->bRequestType & USB_REQ_RECIP_MASK) == USB_REQ_RECIP_DEVICE)  
                        {

                            if(pSetupReqPak->wValue == 1)   
                            {

                                USB_SleepStatus &= ~0x01;   
                            }

                        }

                        else

                        {

                            errflag = 0xFF;

                        }

                    }

                    break;

                    case USB_SET_FEATURE:       
                        if((pSetupReqPak->bRequestType & USB_REQ_RECIP_MASK) == USB_REQ_RECIP_ENDP) 
                        {

                            switch(pSetupReqPak->wIndex)    
                            {       
                                case 0x81:      
                                    R8_UEP1_CTRL = (R8_UEP1_CTRL & ~(RB_UEP_T_TOG | MASK_UEP_T_RES)) | UEP_T_RES_STALL;

                                    break;

                                case 0x01:      
                                    R8_UEP1_CTRL = (R8_UEP1_CTRL & ~(RB_UEP_R_TOG | MASK_UEP_R_RES)) | UEP_R_RES_STALL;

                                    break;

                                default:

                                    errflag = 0xFF; 
                                    break;

                            }

                        }

                        else if((pSetupReqPak->bRequestType & USB_REQ_RECIP_MASK) == USB_REQ_RECIP_DEVICE)  
                        {

                            if(pSetupReqPak->wValue == 1)

                            {

                                USB_SleepStatus |= 0x01;    
                            }

                        }

                        else

                        {

                            errflag = 0xFF;

                        }

                        break;

                    case USB_GET_INTERFACE:     
                        pEP0_DataBuf[0] = 0x00;

                        if(SetupReqLen > 1)

                            SetupReqLen = 1;    
                        break;

                    case USB_SET_INTERFACE:     
                        break;

                    case USB_GET_STATUS:        
                        if((pSetupReqPak->bRequestType & USB_REQ_RECIP_MASK) == USB_REQ_RECIP_ENDP) 
                        {

                            pEP0_DataBuf[0] = 0x00;

                            switch(pSetupReqPak->wIndex)

                            {       
                                case 0x81:      
                                    if((R8_UEP1_CTRL & (RB_UEP_T_TOG | MASK_UEP_T_RES)) == UEP_T_RES_STALL)

                                    {

                                        pEP0_DataBuf[0] = 0x01; 
                                    }

                                    break;

                                case 0x01:      
                                    if((R8_UEP1_CTRL & (RB_UEP_R_TOG | MASK_UEP_R_RES)) == UEP_R_RES_STALL)

                                    {

                                        pEP0_DataBuf[0] = 0x01;

                                    }

                                    break;

                            }

                        }

                        else if((pSetupReqPak->bRequestType & USB_REQ_RECIP_MASK) == USB_REQ_RECIP_DEVICE)  
                        {

                            pEP0_DataBuf[0] = 0x00;

                            if(USB_SleepStatus)     
                            {

                                pEP0_DataBuf[0] = 0x02;     
                            }

                            else

                            {

                                pEP0_DataBuf[0] = 0x00;

                            }

                        }

                        pEP0_DataBuf[1] = 0;    
                        if(SetupReqLen >= 2)

                        {

                            SetupReqLen = 2;    
                        }

                        break;

                    default:

                        errflag = 0xff;

                        break;

                }

            }

            if(errflag == 0xff) 
            {

                R8_UEP0_CTRL = RB_UEP_R_TOG | RB_UEP_T_TOG | UEP_R_RES_STALL | UEP_T_RES_STALL; 
                Ready = 1;

            }

            else

            {

                if(chtype & 0x80)   
                {

                    len = (SetupReqLen > DevEP0SIZE) ? DevEP0SIZE : SetupReqLen;

                    SetupReqLen -= len;

                }

                else

                    len = 0;        
                R8_UEP0_T_LEN = len;

                R8_UEP0_CTRL = RB_UEP_R_TOG | RB_UEP_T_TOG | UEP_R_RES_ACK | UEP_T_RES_ACK;     
            }

            R8_USB_INT_FG = RB_UIF_TRANSFER;    
        }

    }

    else if(intflag & RB_UIF_BUS_RST)   
    {

        memset(HID_Buf,0,8);DevConfig=0;Ready=0;usb_suspended=0;++usb_epoch;
        R8_USB_DEV_AD = 0;      
        R8_UEP0_CTRL = UEP_R_RES_ACK | UEP_T_RES_NAK;   
        R8_UEP1_CTRL = UEP_R_RES_ACK | UEP_T_RES_NAK;

        R8_UEP2_CTRL = UEP_R_RES_ACK | UEP_T_RES_NAK;

        R8_UEP3_CTRL = UEP_R_RES_ACK | UEP_T_RES_NAK;

        R8_USB_INT_FG = RB_UIF_BUS_RST; 
    }

    else if(intflag & RB_UIF_SUSPEND)   
    {

        if(R8_USB_MIS_ST & RB_UMS_SUSPEND)  
        {

            Ready = 0;

        } 
        else    
        {

            Ready = 1;

        } 
        R8_USB_INT_FG = RB_UIF_SUSPEND; 
    }

    else

    {

        R8_USB_INT_FG = intflag;    
    }

}

uint8_t Radio_USBGeneration(void){return usb_epoch;}
uint8_t Radio_USBReady(void){return DevConfig && !usb_suspended;}
uint8_t Radio_USBReport(uint8_t key)
{
 uint32_t irq;SYS_DisableAllIrq(&irq);
 if(!Radio_USBReady() || (R8_UEP1_CTRL&MASK_UEP_T_RES)==UEP_T_RES_ACK){
#ifdef VOICE_RF_RX_DIAGNOSTICS
  ++radio_rx_diagnostics.usb_busy;
#endif
  SYS_RecoverIrq(irq);return 1;
 }
 vw_keyboard_report(HID_Buf,key);
 memcpy(pEP1_IN_DataBuf,HID_Buf,8);DevEP1_IN_Deal(8);
#ifdef VOICE_RF_RX_DIAGNOSTICS
 ++radio_rx_diagnostics.usb_queued;
#endif
 SYS_RecoverIrq(irq);return 0;
}
void DevWakeup(void)

{

    R16_PIN_ANALOG_IE &= ~(RB_PIN_USB_DP_PU);

    R8_UDEV_CTRL |= RB_UD_LOW_SPEED;

    mDelaymS(2);

    R8_UDEV_CTRL &= ~RB_UD_LOW_SPEED;

    R16_PIN_ANALOG_IE |= RB_PIN_USB_DP_PU;

}

void DebugInit(void)

{

    GPIOA_SetBits(GPIO_Pin_9);

    GPIOA_ModeCfg(GPIO_Pin_8, GPIO_ModeIN_PU);

    GPIOA_ModeCfg(GPIO_Pin_9, GPIO_ModeOut_PP_5mA);

    UART1_DefInit();

}

int main(void)
{
 SetSysClock(CLK_SOURCE_PLL_40MHz);
 PWR_DCDCCfg(ENABLE);
 CH58X_BLEInit();HAL_Init();
 pEP0_RAM_Addr=EP0_Databuf;pEP1_RAM_Addr=EP1_Databuf;
 USB_DeviceInit();
 R8_UEP4_1_MOD=RB_UEP1_RX_EN|RB_UEP1_TX_EN;R8_UEP2_3_MOD=0;
 PFIC_EnableIRQ(USB_IRQn);
 if(Radio_Init(1)!=SUCCESS)while(1){}
 while(1){TMOS_SystemProcess();Radio_Poll();}
}

void DevEP1_OUT_Deal(uint8_t len){(void)len; /* Keyboard LED output only. */}

__attribute__((interrupt("WCH-Interrupt-fast")))

__attribute__((section(".highcode")))

void USB_IRQHandler(void) 

{

    USB_DevTransProcess();

}

