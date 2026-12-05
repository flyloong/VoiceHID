#include "voice_trace.h"
#include "mxc.h"
#include "uart.h"
#include "board.h"
#include <stdio.h>
#include <string.h>
static int16_t *pcm;
static voice_trace_frame *frames;
static volatile unsigned count;
static unsigned frame_count,dropped,selected;
static uint32_t origin;
static volatile unsigned adc_overruns;
static volatile int armed;
void voice_trace_arm(int16_t *storage,uint32_t at,unsigned profile)
{
 pcm=storage;frames=(voice_trace_frame*)(storage+TRACE_PCM_SAMPLES);
 count=frame_count=dropped=adc_overruns=0;origin=at;selected=profile;__DMB();armed=1;
}
void voice_trace_cancel(void){armed=0;}
int voice_trace_recording(void){return armed && count<TRACE_PCM_SAMPLES;}
int voice_trace_ready(void){return armed && count==TRACE_PCM_SAMPLES;}
void voice_trace_overflow(void){if(voice_trace_recording())++adc_overruns;}
void voice_trace_push(int16_t sample)
{
 if(armed && count<TRACE_PCM_SAMPLES){pcm[count]=sample;__DMB();++count;}
}
void voice_trace_record(const voice_trace_frame *frame)
{
 uint32_t relative=frame->end-origin;
 if(!armed || !relative || relative>TRACE_PCM_SAMPLES)return;
 if(frame_count>=TRACE_MAX_FRAMES){++dropped;return;}
 frames[frame_count]=*frame;frames[frame_count].end=relative;++frame_count;
}
static void send_bytes(const uint8_t *data,unsigned length,uint32_t *hash)
{
 mxc_uart_regs_t *u=MXC_UART_GET_UART(CONSOLE_UART);
 for(unsigned i=0;i<length;i++){
  *hash=(*hash^data[i])*16777619u;
  while(MXC_UART_WriteCharacter(u,data[i])==E_OVERFLOW){}
 }
}
void voice_trace_dump(void)
{
 if(!voice_trace_ready()){printf("TRACE NOT_READY\n");return;}
 printf("TRACE DATA 1 %u %u %u %lu %u %u %u\n",count,frame_count,(unsigned)sizeof(voice_trace_frame),(unsigned long)origin,selected,dropped,adc_overruns);
 uint32_t hash=2166136261u;
 send_bytes((const uint8_t*)pcm,count*2u,&hash);
 send_bytes((const uint8_t*)frames,frame_count*sizeof(voice_trace_frame),&hash);
 printf("\nTRACE END %08lx\n",(unsigned long)hash);
}
