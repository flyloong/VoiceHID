#include "voice_segment.h"
#include "voice_config.h"
#include <string.h>
static float maximum(float a,float b){return a>b?a:b;}
static void clear_votes(voice_segment_t*s){s->candidate=-1;s->count=s->index=s->total=0;}
void voice_segment_init(voice_segment_t*s)
{memset(s,0,sizeof(*s));s->noise=100;s->active=s->candidate=-1;}
int voice_segment_energy(voice_segment_t*s,uint32_t now,uint32_t sum)
{
 float amp=sum/(float)VOICE_HOP_SAMPLES;
 if(!s->speaking){
  if(amp>maximum(350,s->noise*3))++s->hot;
  else {s->hot=0;if(amp<s->noise*2)s->noise=(31*s->noise+amp)/32;}
  if(s->hot>=320u/VOICE_HOP_SAMPLES){
   s->speaking=1;s->onset=now>=960?now-960:0;s->peak=amp;
   s->quiet=s->hot=0;s->latched=0;s->permit=1;s->deadline=s->onset+4480;clear_votes(s);
  }
 }else{
  s->peak=maximum(amp,s->peak*.995f);
  s->quiet=amp<maximum(s->noise*1.4f,s->peak*.4f)?s->quiet+1:0;
  if(s->quiet>=320u/VOICE_HOP_SAMPLES){s->speaking=0;s->hot=0;s->ended=now;
   if((int32_t)((now+640)-s->deadline)<0)s->deadline=now+640;
  }
 }
 if(s->active>=0 && now-s->pressed>=80000){s->active=-1;s->locked=1;s->permit=0;}
 if(!s->speaking && now-s->ended>=3200){s->active=-1;s->locked=0;s->permit=0;clear_votes(s);}
 return s->active;
}
int voice_segment_update(voice_segment_t*s,uint32_t now,const int16_t p[VOICE_SCORE_COUNT])
{
 if(!s->permit || s->locked || s->latched || now-s->onset<1920 || (int32_t)(now-s->deadline)>0)return s->active;
 if(now-s->last_frame!=VOICE_HOP_SAMPLES)clear_votes(s);
 s->last_frame=now;
 unsigned best=0,second=0;for(unsigned i=1;i<VOICE_SCORE_COUNT;i++)if(p[i]>p[best])best=i;
 for(unsigned i=0;i<VOICE_SCORE_COUNT;i++)if(i!=best && (unsigned)p[i]>second)second=p[i];
 if(best==VOICE_REJECT || (int)best==s->active || p[best]<19661 || (unsigned)p[best]-second<6554){clear_votes(s);return s->active;}
 if(s->candidate!=(int)best){clear_votes(s);s->candidate=best;}
 if(s->count==3)s->total-=s->scores[s->index];else ++s->count;
 s->scores[s->index]=p[best];s->index=(s->index+1)%3;s->total+=p[best];
 if(s->count>=3 && s->total>=3*29492u){s->active=best;s->pressed=now;s->latched=1;}
 return s->active;
}
