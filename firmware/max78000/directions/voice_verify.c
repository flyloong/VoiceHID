#include "voice_verify.h"
#include "voice_profile.h"
#include "verify_weights_int.h"
#include <string.h>
void voice_confuser_logits(const int8_t *packed,float out[4]);
int voice_confuser_selftest(int8_t *scratch);
static int confuser_enabled;
void voice_verify_use_confuser(int enabled){confuser_enabled=!!enabled;}
int voice_verify_is_confuser(void){return confuser_enabled;}
__attribute__((optimize("O3")))
void voice_verify_logits(const int8_t *packed,float out[4]) {
 if(confuser_enabled){voice_confuser_logits(packed,out);return;}
 int16_t pool[512],hidden[16];
 for(unsigned t=0;t<16;t++)for(unsigned b=0;b<32;b++){int sum=0;for(unsigned j=0;j<8;j++)sum+=packed[1024*(b/4)+8*(t*8+j)+b%4];pool[t*32+b]=sum;}
 for(unsigned i=0;i<16;i++){int32_t acc=ib1[i];for(unsigned j=0;j<512;j+=2){
#if defined(__arm__) || defined(__thumb__)
 uint32_t av,bv;memcpy(&av,iw1+i*512+j,4);memcpy(&bv,pool+j,4);
 __asm__("smlad %0,%1,%2,%0":"+r"(acc):"r"(av),"r"(bv));
#else
 acc+=(int32_t)iw1[i*512+j]*pool[j]+(int32_t)iw1[i*512+j+1]*pool[j+1];
#endif
 }float v=acc>0?acc*hscale[i]:0;hidden[i]=v>=32767?32767:(int16_t)(v+.5f);}
 for(unsigned i=0;i<4;i++){int32_t acc=ib2[i];for(unsigned j=0;j<16;j++)acc+=(int32_t)iw2[i*16+j]*hidden[j];out[i]=acc*oscale[i];}
}
int voice_verify_allow(const float logits[4],unsigned word){return word<4&&logits[word]>=voice_profile_get()->verify_logit[word];}

int voice_verify_selftest(int8_t *scratch){
 const float expected[4]={-2.98565269f,1.28809273f,-1.01481283f,-4.68111467f};
 uint32_t state=12345u;float out[4];for(unsigned i=0;i<16384;i++){state=state*1664525u+1013904223u;scratch[i]=(int8_t)(state>>24);}
 int previous=confuser_enabled;confuser_enabled=0;voice_verify_logits(scratch,out);confuser_enabled=previous;
 for(unsigned i=0;i<4;i++){float d=out[i]-expected[i];if(d>0.0001f||d<-.0001f)return 0;}return voice_confuser_selftest(scratch);
}
