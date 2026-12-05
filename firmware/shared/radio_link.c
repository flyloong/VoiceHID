#include "CONFIG.h"
#include "voice_wire.h"
#include "radio_link.h"
uint8_t voice_rf_mode;
static uint8_t is_receiver,initialized,busy,waiting,desired,previous=255,attempts;
static uint8_t wire[VW_SIZE],ack_wire[VW_SIZE],last_flags,last_status=250,last_acked_key=255;
static volatile uint8_t event,have_packet,packet[VW_SIZE];
static uint16_t sequence,sent_seq;
static uint32_t sent_at,ack_at,last_send;
static vw_receiver lease;
static uint8_t usb_last=255,usb_ready_before,usb_generation,rx_seq_valid;
static uint16_t rx_seq;
static uint32_t rx_at;
#ifdef VOICE_RF_RX_DIAGNOSTICS
volatile radio_rx_diagnostics_t radio_rx_diagnostics;
#define RX_COUNT(field) (++radio_rx_diagnostics.field)
#else
#define RX_COUNT(field) ((void)0)
#endif
static uint32_t ticks(void){return TMOS_GetSystemClock();}
static uint32_t milliseconds(void){return (uint32_t)((uint64_t)ticks()*5u/8u);}
static void callback(uint8_t status,uint8_t crc,uint8_t *data)
{
 /* WCH forbids RF API calls here. Copy only; foreground changes direction. */
 if(status==RX_MODE_RX_DATA && !crc && data && data[1]==VW_SIZE){
  if(have_packet)RX_COUNT(rx_mailbox_overrun);
  for(unsigned i=0;i<VW_SIZE;i++)packet[i]=data[i+2];
  have_packet=1;
 }
 if(is_receiver && status==RX_MODE_RX_DATA && (crc || !data || data[1]!=VW_SIZE))RX_COUNT(rx_rejected);
 if(is_receiver && status==TX_MODE_TX_FINISH)RX_COUNT(ack_finished);
 if(is_receiver && status==TX_MODE_TX_FAIL)RX_COUNT(ack_failed);
 event=status;
}
static void listen(void)
{
 RF_Shut();busy=0;
 if(RF_Rx(ack_wire,0,0xff,0xff)!=SUCCESS){RX_COUNT(listen_failed);event=RX_MODE_TX_FAIL;}
}
uint8_t Radio_Init(uint8_t receiver)
{
 rfConfig_t config;memset(&config,0,sizeof(config));is_receiver=receiver;
 RF_RoleInit();
 config.accessAddress=VR_ADDRESS;config.CRCInit=0x555555;
 config.Frequency=VR_FREQUENCY;
 config.LLEMode=LLE_MODE_BASIC|LLE_MODE_EX_CHANNEL|LLE_MODE_PHY_2M;
 config.RxMaxlen=VW_SIZE;config.TxMaxlen=VW_SIZE;config.rfStatusCB=callback;
 uint8_t status=RF_Config(&config);initialized=(status==SUCCESS);
#ifdef VOICE_RF_RX_DIAGNOSTICS
 radio_rx_diagnostics.rf_init_status=status;
#endif
 if(initialized && is_receiver)listen();
 return status;
}
void Radio_Set(uint8_t key){desired=vw_key_valid(key)?key:0;}
uint8_t Radio_Flags(void)
{
 if(!initialized || (uint32_t)(ticks()-ack_at)>400u)return VW_RF_MODE;
 uint8_t flags=last_flags|VW_RF_MODE;
 if(waiting || last_acked_key!=desired)flags&=~VW_APPLIED;
 return flags;
}
uint8_t Radio_Status(void){return last_status;}
static uint8_t decode(vw_frame *frame)
{
 vw_parser p={0};uint8_t local[VW_SIZE];
 /* Temporarily mask RF IRQ via critical section while taking this one-slot mailbox. */
 uint32_t irq;SYS_DisableAllIrq(&irq);
 for(unsigned i=0;i<VW_SIZE;i++)local[i]=packet[i];
 have_packet=0;SYS_RecoverIrq(irq);
 int valid=0;for(unsigned i=0;i<VW_SIZE;i++)valid=vw_feed(&p,local[i],frame);
 return valid;
}
static void submit_usb(void)
{
 uint8_t ready=Radio_USBReady();
 uint8_t generation=Radio_USBGeneration();
 if(ready!=usb_ready_before || generation!=usb_generation){usb_generation=generation;memset(&lease,0,sizeof(lease));usb_last=255;usb_ready_before=ready;}
 vw_expire(&lease,milliseconds());
 if(ready && usb_last!=lease.desired && Radio_USBReport(lease.desired)==SUCCESS)usb_last=lease.desired;
}
void Radio_Poll(void)
{
 if(!initialized)return;
 uint8_t ev=event;event=0;
 if(is_receiver){
  submit_usb();
  if(have_packet){
   vw_frame f;
   if(decode(&f) && f.type==VW_STATE && !f.flags && f.lease>=50 && f.lease<=500){
    RX_COUNT(rx_valid);
    uint32_t now=milliseconds();
    /* Duplicate retries acknowledge but never refresh lease. A quiet gap permits peer reboot. */
    int fresh=!rx_seq_valid || (uint32_t)(now-rx_at)>500u || (int16_t)(f.seq-rx_seq)>0;
    int duplicate=rx_seq_valid && f.seq==rx_seq && now-rx_at<=500u;
    if(fresh){RX_COUNT(state_fresh);rx_seq=f.seq;rx_seq_valid=1;rx_at=now;vw_receive(&lease,&f,now);}
    if(!Radio_USBReady())lease.desired=0;
    submit_usb();
    if(fresh || duplicate){
     vw_frame ack={VW_ACK,lease.desired,VW_RF_MODE,f.seq,250};
     if(Radio_USBReady())ack.lease=usb_last==f.key?0:1;
     if(Radio_USBReady())ack.flags|=VW_READY|VW_CONNECTED|VW_SUBSCRIBED;
     if(Radio_USBReady() && usb_last==f.key)ack.flags|=VW_APPLIED;
     vw_encode(ack_wire,&ack);RF_Shut();
     busy=(RF_Tx(ack_wire,VW_SIZE,0xff,0xff)==SUCCESS);sent_at=ticks();
     if(busy)RX_COUNT(ack_queued);
     else {RX_COUNT(ack_failed);listen();}
     return;
    }
   }else RX_COUNT(rx_rejected);
   listen();
  } else if(ev==TX_MODE_TX_FINISH || ev==TX_MODE_TX_FAIL || ev==RX_MODE_RX_DATA ||
            ev==RX_MODE_TX_FAIL || (busy && ticks()-sent_at>=4u))listen();
 }else{
  if(have_packet){
   vw_frame f;
   if(decode(&f) && waiting && f.type==VW_ACK && f.seq==sent_seq){
    waiting=0;attempts=0;ack_at=ticks();last_flags=f.flags;last_status=f.lease;last_acked_key=f.key;
   }
   if(waiting)listen();
  }
  if(ev==TX_MODE_TX_FINISH || ev==TX_MODE_TX_FAIL){listen();}
  uint32_t now=ticks();
  int changed=desired!=previous;
  if(changed || (!waiting && now-last_send>=80u)){
   vw_frame f={VW_STATE,desired,0,sequence++,VW_LEASE_MS};
   sent_seq=f.seq;vw_encode(wire,&f);previous=desired;attempts=0;waiting=1;sent_at=now-3u;
  }
  /* Up to three attempts, 1.875ms apart, superseded immediately by newer state. */
  if(waiting && now-sent_at>=3u){
   if(attempts>=3){waiting=0;last_flags=0;last_status=251;}
   else {RF_Shut();uint8_t rc=RF_Tx(wire,VW_SIZE,0xff,0xff);++attempts;sent_at=now;last_send=now;
    busy=(rc==SUCCESS);if(!busy)last_status=rc;}
  }
 }
}
