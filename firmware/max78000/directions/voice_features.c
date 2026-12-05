#include "voice_features.h"
#include <string.h>
#include "voice_features_tables.h"
static float re[256],im[256],powers[129];
/* Independent 0/80 sample phases retain the original 160-sample STFT spacing. */
typedef struct {float logs[39][32];unsigned frames,base;uint32_t end;int valid;} phase_cache;
static phase_cache caches[2];
static uint8_t reverse[256],left_slot[128],right_slot[128];
static uint16_t packed_band[32];
static float mixes[128];static unsigned table_frames;static int initialized;
static void prepare(unsigned frames)
{
 if(!initialized){
  for(unsigned i=0;i<256;i++){unsigned x=i,r=0;for(unsigned j=0;j<8;j++){r=(r<<1)|(x&1);x>>=1;}reverse[i]=r;}
  for(unsigned b=0;b<32;b++)packed_band[b]=1024*(b/4)+b%4;
  initialized=1;
 }
 if(table_frames!=frames){
  for(unsigned t=0;t<128;t++){float position=t*(frames-1)/127.0f;unsigned l=(unsigned)position;
   left_slot[t]=l;right_slot[t]=l+1<frames?l+1:l;mixes[t]=position-l;}
  table_frames=frames;
 }
}
static float log2_approx(float x)
{
 union {float f;uint32_t u;} a={x};int exponent=(int)((a.u>>23)&255)-127;
 a.u=(a.u&0x7fffff)|0x3f800000u;
 float z=(a.f-1)/(a.f+1),z2=z*z;
 return exponent+2.88539008178f*z*(1+z2*(.333333333333f+z2*(.2f+z2*.142857142857f)));
}
#if defined(__GNUC__)
__attribute__((optimize("O3")))
#endif
static void compute(const int16_t *pcm,unsigned n,int8_t *out,int packed,int rolling,uint32_t end,
                    voice_feature_checkpoint_t checkpoint,void *context)
{
 memset(out,0,16384);if(n<256 || n>6400)return;
 unsigned frames=(n-256)/160+1,first=0;float maximum=-1e30f;
 prepare(frames);
 phase_cache *cache=&caches[(end%160u)>=80u];
 uint32_t delta=end-cache->end;
 if(rolling && cache->valid && cache->frames==frames && delta%160==0 && delta/160<frames){
  unsigned shift=delta/160;first=frames-shift;cache->base=(cache->base+shift)%frames;
 }else cache->base=0;
 for(unsigned frame=first;frame<frames;frame++) {
  for(unsigned i=0;i<256;i++){re[i]=pcm[frame*160+i]*hann[i];im[i]=0;}
  for(unsigned i=1;i<256;i++){
   unsigned j=reverse[i];if(i<j){float t=re[i];re[i]=re[j];re[j]=t;}
  }
  for(unsigned len=2;len<=256;len*=2) {
   unsigned half=len/2,step=256/len;
   for(unsigned base=0;base<256;base+=len)for(unsigned j=0;j<half;j++) {
    unsigned a=base+j,b=a+half,k=j*step;
    float tr=wr[k]*re[b]-wi[k]*im[b],ti=wr[k]*im[b]+wi[k]*re[b];
    float ar=re[a],ai=im[a];re[a]=ar+tr;im[a]=ai+ti;re[b]=ar-tr;im[b]=ai-ti;
   }
   if(checkpoint)checkpoint(context);
  }
  if(checkpoint)checkpoint(context);
  for(unsigned k=0;k<129;k++)powers[k]=re[k]*re[k]+im[k]*im[k];
  unsigned offset=0;
  for(unsigned band=0;band<32;band++) {
   float energy=0;
   for(unsigned j=0;j<mel_count[band];j++)energy+=powers[mel_start[band]+j]*mel_weights[offset++];
   float value=log2_approx(energy>1e-12f?energy:1e-12f);cache->logs[(cache->base+frame)%frames][band]=value;
  }
 }
 for(unsigned f=0;f<frames;f++)for(unsigned b=0;b<32;b++)
  if(cache->logs[f][b]>maximum)maximum=cache->logs[f][b];
 cache->valid=rolling;cache->frames=frames;cache->end=end;
 /* Spread the fixed-duration spectrogram over the network's 128 time slots. */
 for(unsigned frame=0;frame<128;frame++){
  const float *left=cache->logs[(cache->base+left_slot[frame])%frames];
  const float *right=cache->logs[(cache->base+right_slot[frame])%frames];
  float mix=mixes[frame];
  for(unsigned band=0;band<32;band++){
   float energy=left[band]*(1-mix)+right[band]*mix;
   float value=127+12.7937748157f*(energy-maximum);
   int q=maximum<-26.575424759f ? -128 : (int)(value>=0?value+.5f:value-.5f);
   if(q<-128)q=-128;
   if(q>127)q=127;
   out[packed?packed_band[band]+frame*8:frame*128+band]=(int8_t)q;
  }
  if(checkpoint && (frame&7u)==7u)checkpoint(context);
 }
}
void voice_features(const int16_t *pcm,unsigned n,int8_t *out,int packed)
{compute(pcm,n,out,packed,0,0,0,0);}
void voice_features_rolling(const int16_t *pcm,unsigned n,int8_t *out,int packed,uint32_t end)
{compute(pcm,n,out,packed,1,end,0,0);}
void voice_features_rolling_checkpoint(const int16_t *pcm,unsigned n,int8_t *out,int packed,
                                       uint32_t end,voice_feature_checkpoint_t checkpoint,void *context)
{compute(pcm,n,out,packed,1,end,checkpoint,context);}
