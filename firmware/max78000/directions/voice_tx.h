#ifndef VOICE_TX_H
#define VOICE_TX_H
#include "voice_wire.h"
/* One FIFO write per poll: retain a partial packet, never interleave frames.
 * Commit the state/heartbeat clock only after all bytes enter the UART FIFO.
 * A changed desired state follows the completed packet on the next poll. */
typedef struct {
 uint8_t bytes[VW_SIZE],offset,pending,committed_key;
 vw_frame frame;
 uint16_t next_sequence;
 uint32_t committed_at,deferrals,completed;
} voice_tx_t;
static inline void voice_tx_init(voice_tx_t *s)
{memset(s,0,sizeof(*s));s->committed_key=255;}
typedef unsigned (*voice_tx_write_fn)(uint8_t *bytes,unsigned count);
static inline int voice_tx_poll(voice_tx_t *s,uint8_t desired,uint32_t now,voice_tx_write_fn write)
{
 if(!s->pending){
  if(desired==s->committed_key && (uint32_t)(now-s->committed_at)<50u)return 0;
  s->frame=(vw_frame){VW_STATE,desired,0,s->next_sequence++,VW_LEASE_MS};
  vw_encode(s->bytes,&s->frame);s->offset=0;s->pending=1;
 }
 unsigned left=VW_SIZE-s->offset;
 unsigned n=write(s->bytes+s->offset,left);
 if(n>left)n=left; /* SDK contract bounds n; do not advance out of buffer. */
 s->offset+=(uint8_t)n;
 if(s->offset<VW_SIZE){++s->deferrals;return 0;}
 s->pending=0;s->committed_key=s->frame.key;s->committed_at=now;++s->completed;
 return 1;
}
#endif
