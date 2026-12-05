#ifndef VOICE_WIRE_H
#define VOICE_WIRE_H
#include <stdint.h>
#include <string.h>
#define VW_SIZE 12u
#define VW_STATE 1u
#define VW_ACK 2u
#define VW_DIAG 3u /* lease=actual BLE interval in 1.25ms units, flags=latency capped at255 */
#ifndef VW_BAUD
#define VW_BAUD 5000000u
#endif
#define VW_LEASE_MS 250u
#define VW_READY 1u
#define VW_APPLIED 2u
#define VW_CONNECTED 4u
#define VW_SECURE 8u
#define VW_SUBSCRIBED 16u
#define VW_SUSPENDED 32u
#define VW_RF_MODE 64u
#define VW_KEY_SPACE 0x2cu
#define VW_KEY_LEFT_SHIFT 0xe1u
typedef struct { uint8_t type,key,flags;uint16_t seq,lease; } vw_frame;
typedef struct { uint8_t data[VW_SIZE];unsigned used;uint32_t crc_errors; } vw_parser;
static inline uint16_t vw_crc(const uint8_t *p,unsigned n)
{
 uint16_t crc=0xffff;
 while(n--){crc^=(uint16_t)*p++<<8;for(unsigned k=0;k<8;k++)crc=(uint16_t)((crc<<1)^((crc&0x8000)?0x1021:0));}
 return crc;
}
static inline int vw_key_valid(uint8_t key)
{return key==0 || key==VW_KEY_SPACE || key==VW_KEY_LEFT_SHIFT || (key>=0x4f && key<=0x52);}
/* Both transport modes use the same 8-byte keyboard report. Modifiers go
 * in byte 0; putting usage E1 in the key array does not press Shift. */
static inline void vw_keyboard_report(uint8_t report[8],uint8_t key)
{
 memset(report,0,8);
 if(key==VW_KEY_LEFT_SHIFT)report[0]=0x02u;
 else if(vw_key_valid(key))report[2]=key;
}
static inline void vw_encode(uint8_t out[VW_SIZE],const vw_frame *f)
{
 out[0]=0xa5;out[1]=0x5a;out[2]=1;out[3]=f->type;
 out[4]=(uint8_t)f->seq;out[5]=(uint8_t)(f->seq>>8);out[6]=f->key;out[7]=f->flags;
 out[8]=(uint8_t)f->lease;out[9]=(uint8_t)(f->lease>>8);
 uint16_t crc=vw_crc(out+2,8);out[10]=(uint8_t)crc;out[11]=(uint8_t)(crc>>8);
}
/* Sliding parser recovers from dropped bytes, embedded sync bytes and corrupt frames. */
static inline int vw_feed(vw_parser *p,uint8_t byte,vw_frame *f)
{
 p->data[p->used++]=byte;
 if(p->used<VW_SIZE)return 0;
 uint8_t *b=p->data;
 if(b[0]==0xa5 && b[1]==0x5a && b[2]==1 && (b[3]==VW_STATE || b[3]==VW_ACK || b[3]==VW_DIAG) &&
    vw_key_valid(b[6]) && (uint16_t)(b[10]|((uint16_t)b[11]<<8))==vw_crc(b+2,8)) {
  f->type=b[3];f->seq=b[4]|((uint16_t)b[5]<<8);f->key=b[6];f->flags=b[7];f->lease=b[8]|((uint16_t)b[9]<<8);
  p->used=0;return 1;
 }
 if(b[0]==0xa5 && b[1]==0x5a)++p->crc_errors;
 memmove(b,b+1,VW_SIZE-1);p->used=VW_SIZE-1;return 0;
}
typedef struct {uint8_t desired,blocked;uint32_t last,pressed;uint16_t lease;} vw_receiver;
static inline void vw_receive(vw_receiver *r,const vw_frame *f,uint32_t now)
{
 if(f->type!=VW_STATE || f->flags || f->lease<50 || f->lease>500)return;
 r->last=now;r->lease=f->lease;
 if(!f->key){r->desired=0;r->blocked=0;return;}
 if(r->blocked)return;
 if(r->desired!=f->key)r->pressed=now;
 r->desired=f->key;
}
static inline void vw_expire(vw_receiver *r,uint32_t now)
{
 if(r->desired && (uint32_t)(now-r->last)>=r->lease)r->desired=0;
 if(r->desired && (uint32_t)(now-r->pressed)>=5000){r->desired=0;r->blocked=1;}
}
#endif
