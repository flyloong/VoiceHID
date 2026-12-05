#include "CONFIG.h"
#include "voice_bridge.h"
#include "voice_wire.h"
#include "radio_link.h"
extern uint8_t HidEmu_VoiceReport(uint8_t key);
extern uint8_t HidEmu_VoiceFlags(void);
extern uint16_t HidDev_VoiceInterval(void);
extern uint16_t HidDev_VoiceLatency(void);
static volatile uint8_t rx[256];
static volatile unsigned head,tail;
static volatile uint8_t fault;
static volatile uint32_t overruns,line_errors;
static uint8_t tx[64],tx_head,tx_tail;
static vw_parser parser;
static vw_receiver receiver;
static uint8_t connected,notify,suspended,need_zero=1,sent_key;
static uint8_t stack_flags,last_report_status=250;
static uint32_t report_tick;
static uint8_t retry_pending;
static uint32_t now_ms(void){return (uint32_t)((uint64_t)TMOS_GetSystemClock()*5u/8u);}

__HIGH_CODE __INTERRUPT void UART1_IRQHandler(void)
{
 (void)R8_UART1_IIR;
 uint8_t status=R8_UART1_LSR;
 if(status&(RB_LSR_OVER_ERR|RB_LSR_PAR_ERR|RB_LSR_FRAME_ERR|RB_LSR_BREAK_ERR)){++line_errors;fault=1;}
 while(R8_UART1_RFC) {
  uint8_t b=R8_UART1_RBR;unsigned next=(head+1)&255u;
  if(next==tail){++overruns;fault=1;}else{rx[head]=b;head=next;}
 }
}
void VoiceBridge_Init(void)
{
 /* The supplied CH582F board has an LED on PA8: remap UART1 to PB12/PB13. */
 GPIOB_SetBits(bTXD1_);
 GPIOB_ModeCfg(bTXD1_,GPIO_ModeOut_PP_5mA);
 GPIOB_ModeCfg(bRXD1_,GPIO_ModeIN_PU);
 R16_PIN_ALTERNATE|=RB_PIN_UART1;
 UART1_DefInit();UART1_BaudRateCfg(VW_BAUD);
 UART1_ByteTrigCfg(UART_1BYTE_TRIG);
 UART1_INTCfg(ENABLE,RB_IER_RECV_RDY|RB_IER_LINE_STAT);
 PFIC_EnableIRQ(UART1_IRQn);
}
void VoiceBridge_Connection(uint8_t value)
{
 retry_pending=0;connected=value;notify=0;suspended=0;need_zero=1;sent_key=0;
 memset(&receiver,0,sizeof(receiver));
}
void VoiceBridge_Notify(uint8_t value)
{
 retry_pending=0;notify=value;need_zero=1;
 memset(&receiver,0,sizeof(receiver)); /* No replay of commands received before subscription. */
}
void VoiceBridge_Suspend(uint8_t value)
{
 retry_pending=0;suspended=value;need_zero=1;memset(&receiver,0,sizeof(receiver));
}
static void ack(const vw_frame *input)
{
 unsigned used=(tx_head-tx_tail)&63u;if(63u-used<VW_SIZE)return;
 vw_frame f={VW_ACK,receiver.desired,0,input->seq,VW_LEASE_MS};
 f.flags=stack_flags;
 if(voice_rf_mode){f.flags=Radio_Flags();f.lease=Radio_Status();goto encoded;}
 if(suspended)f.flags|=VW_SUSPENDED;
 f.lease=last_report_status; /* ACK field: last HID API result; 250=not attempted. */
 if(connected && notify && (stack_flags&VW_SECURE) && !suspended)f.flags|=VW_READY;
 if(!need_zero && receiver.desired==sent_key)f.flags|=VW_APPLIED;
 encoded:;
 uint8_t data[VW_SIZE];vw_encode(data,&f);
 for(unsigned i=0;i<VW_SIZE;i++){tx[tx_head]=data[i];tx_head=(tx_head+1)&63u;}
 if(!voice_rf_mode && 63u-((tx_head-tx_tail)&63u)>=VW_SIZE){
  uint16_t latency=HidDev_VoiceLatency();
  vw_frame diag={VW_DIAG,0,(uint8_t)(latency>255?255:latency),input->seq,HidDev_VoiceInterval()};
  vw_encode(data,&diag);for(unsigned i=0;i<VW_SIZE;i++){tx[tx_head]=data[i];tx_head=(tx_head+1)&63u;}
 }
}
void VoiceBridge_Poll(void)
{
 uint32_t now=now_ms();
 /* Bond restoration can restore CCCD without an application write callback. */
 stack_flags=voice_rf_mode?0:HidEmu_VoiceFlags();
 uint8_t actual_connected=!!(stack_flags&VW_CONNECTED);
 if(actual_connected!=connected)VoiceBridge_Connection(actual_connected);
 uint8_t actual_notify=!!(stack_flags&VW_SUBSCRIBED);
 if(actual_notify!=notify)VoiceBridge_Notify(actual_notify);
 if(fault){PFIC_DisableIRQ(UART1_IRQn);tail=head;fault=0;parser.used=0;receiver.desired=0;Radio_Set(0);PFIC_EnableIRQ(UART1_IRQn);}
 for(unsigned n=0;n<256 && tail!=head;n++) {
  uint8_t b=rx[tail];tail=(tail+1)&255u;vw_frame f;
  if(vw_feed(&parser,b,&f) && f.type==VW_STATE && !f.flags && f.lease>=50 && f.lease<=500){
   vw_receive(&receiver,&f,now);
   if(voice_rf_mode)Radio_Set(receiver.desired);
   else if(!connected || !notify || !(stack_flags&VW_SECURE) || suspended)receiver.desired=0;
   ack(&f);
  }
 }
 vw_expire(&receiver,now);
 if(voice_rf_mode)Radio_Set(receiver.desired);
 /* Retry a rejected notification; only mark a report delivered on SUCCESS. */
 uint32_t tick=TMOS_GetSystemClock();
 if(!voice_rf_mode && connected && notify && (stack_flags&VW_SECURE) && !suspended && (!retry_pending || (uint32_t)(tick-report_tick)>=8u)) {
  report_tick=tick;
  if(need_zero){last_report_status=HidEmu_VoiceReport(0);if(last_report_status==SUCCESS){need_zero=0;sent_key=0;}}
  else if(receiver.desired!=sent_key){last_report_status=HidEmu_VoiceReport(receiver.desired);if(last_report_status==SUCCESS)sent_key=receiver.desired;}
  retry_pending=(last_report_status!=SUCCESS);
 }
 while(tx_tail!=tx_head && R8_UART1_TFC<8){R8_UART1_THR=tx[tx_tail];tx_tail=(tx_tail+1)&63u;}
}
