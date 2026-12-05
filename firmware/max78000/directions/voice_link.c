#include "voice_link.h"
#include "voice_wire.h"
#include "mxc.h"
#include "uart.h"
#include "stream200.h"
#include "voice_clock.h"
#include "voice_trace.h"
#include "voice_tx.h"
#include "voice_actions.h"
#include <stdio.h>
static vw_parser parser;
static uint8_t desired;
static voice_tx_t transmitter;
static uint16_t last_ack;
static volatile uint32_t ms;
static uint32_t remainder,ack_at,report_at,acks;
static uint8_t ble_flags;
static uint16_t hid_rc=250,ble_interval;
static uint8_t ble_latency;
static volatile uint8_t rx[128];
static volatile unsigned rx_head,rx_tail;
static volatile uint32_t rx_errors,rx_drops;
void UART2_IRQHandler(void)
{
 uint32_t flags=MXC_UART_GetFlags(MXC_UART2);
 if(flags&(MXC_F_UART_INT_FL_RX_FERR|MXC_F_UART_INT_FL_RX_PAR|MXC_F_UART_INT_FL_RX_OV))++rx_errors;
 MXC_UART_ClearFlags(MXC_UART2,flags);
 while(MXC_UART_GetRXFIFOAvailable(MXC_UART2)) {
  int b=MXC_UART_ReadCharacterRaw(MXC_UART2);if(b<0)break;
  unsigned next=(rx_head+1)&127u;
  if(next==rx_tail)++rx_drops;else{rx[rx_head]=(uint8_t)b;rx_head=next;}
 }
}
void voice_link_tick_us(uint32_t elapsed)
{
 /* Called by WUT ISR, also while the core sleeps waiting for the CNN. */
 remainder+=elapsed;ms+=remainder/1000u;remainder%=1000u;
}
int voice_link_init(void)
{
 voice_tx_init(&transmitter);
 if(SystemCoreClock!=100000000u)return -1;
 int err=MXC_UART_Init(MXC_UART2,VW_BAUD,MXC_UART_APB_CLK);if(err)return err;
 err=MXC_GPIO_SetVSSEL(MXC_GPIO1,MXC_GPIO_VSSEL_VDDIOH,MXC_GPIO_PIN_0|MXC_GPIO_PIN_1);if(err)return err;
 if(MXC_UART_GetFrequency(MXC_UART2)!=(int)VW_BAUD)return -2;
 MXC_UART_SetRXThreshold(MXC_UART2,1);
 MXC_UART_ClearFlags(MXC_UART2,0xffffffffu);
 MXC_UART_EnableInt(MXC_UART2,MXC_F_UART_INT_EN_RX_THD|MXC_F_UART_INT_EN_RX_FERR|MXC_F_UART_INT_EN_RX_PAR|MXC_F_UART_INT_EN_RX_OV);
 /* 2.5Mbps ACK bytes arrive every 4us. Let RX drain its small FIFO while
  * WUT copies the 3200-sample snapshot. RX ISR only queues bytes; foreground
  * parsing/logging never runs here. CNN completion remains priority zero. */
 NVIC_SetPriority(WUT_IRQn,1);
 NVIC_SetPriority(UART2_IRQn,0);NVIC_ClearPendingIRQ(UART2_IRQn);NVIC_EnableIRQ(UART2_IRQn);
 printf("[LINK] UART2 TX=P1.1 RX=P1.0 3.3V %lu baud; state heartbeat50ms lease250ms\n",(unsigned long)VW_BAUD);
 return 0;
}
void voice_link_word(int word)
{
 static const uint8_t keys[VOICE_ACTION_COUNT]={
  [VOICE_FANG]=VW_KEY_SPACE,[VOICE_SHAN]=VW_KEY_LEFT_SHIFT,
  [VOICE_UP]=0x52,[VOICE_DOWN]=0x51,[VOICE_LEFT]=0x50,[VOICE_RIGHT]=0x4f
 };
 desired=(word>=0 && word<VOICE_ACTION_COUNT)?keys[word]:0;
}
static unsigned write_packet(uint8_t *bytes,unsigned count)
{return MXC_UART_WriteTXFIFO(MXC_UART2,bytes,count);}
void voice_link_poll(void)
{
 uint32_t now=ms;
 for(unsigned n=0;n<64;n++) {
  if(rx_tail==rx_head)break;
  uint8_t c=rx[rx_tail];rx_tail=(rx_tail+1)&127u;
  vw_frame f;
  if(vw_feed(&parser,(uint8_t)c,&f)){
   if(f.type==VW_ACK){
    last_ack=f.seq;ble_flags=f.flags;hid_rc=f.lease;ack_at=now;++acks;
    if(voice_trace_recording()){
     char message[96];snprintf(message,sizeof(message),"L,%lu,ACK,%u,%u,%u,%u",
      (unsigned long)stream200_sample_clock(),f.seq,f.key,f.flags,f.lease);stream200_message(message);
    }
   }
   else if(f.type==VW_DIAG){ble_interval=f.lease;ble_latency=f.flags;}
  }
 }
 uint8_t previous=transmitter.committed_key;
 if(voice_tx_poll(&transmitter,desired,now,write_packet)) {
  vw_frame f=transmitter.frame;
  if(voice_trace_recording() && f.key!=previous){
   char message[96];snprintf(message,sizeof(message),"L,%lu,TX,%u,%u,%u",
    (unsigned long)stream200_sample_clock(),f.seq,f.key,(unsigned)VW_SIZE);stream200_message(message);
  }
 }
 if((uint32_t)(now-report_at)>=1000){report_at=now;
  char message[384];
  snprintf(message,sizeof(message),"HIDLINK baud=%lu key=0x%02x ack=%u age_ms=%lu link_ready=%u applied=%u rx_crc=%lu tx_error=0 frames=%lu rx_error=%lu rx_drop=%lu connected=%u secure=%u notify=%u suspended=%u hid_rc=%u mode=%s interval_us=%lu slave_latency=%u tx_defer=%lu tx_pending=%u",
   (unsigned long)VW_BAUD,desired,last_ack,(unsigned long)(acks?now-ack_at:0xffffffffu),!!(ble_flags&VW_READY),!!(ble_flags&VW_APPLIED),
   (unsigned long)parser.crc_errors,(unsigned long)acks,(unsigned long)rx_errors,(unsigned long)rx_drops,
   !!(ble_flags&VW_CONNECTED),!!(ble_flags&VW_SECURE),!!(ble_flags&VW_SUBSCRIBED),!!(ble_flags&VW_SUSPENDED),hid_rc,(ble_flags&VW_RF_MODE)?"RF24":"BLE",(unsigned long)((ble_flags&VW_RF_MODE)?0:ble_interval*1250u),ble_latency,(unsigned long)transmitter.deferrals,transmitter.pending);
  stream200_message(message);
 }
}
