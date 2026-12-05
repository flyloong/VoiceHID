#include "voice_verify.h"
#include "voice_profile.h"
#include "confuser_weights_int.h"
#include <string.h>
__attribute__((optimize("O3")))
void voice_confuser_logits(const int8_t *packed,float out[4]) {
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
 float raw[8];
 for(unsigned i=0;i<8;i++){int32_t acc=ib2[i];for(unsigned j=0;j<16;j++)acc+=(int32_t)iw2[i*16+j]*hidden[j];raw[i]=acc*oscale[i];}
 for(unsigned i=0;i<4;i++){float other=-1e30f;for(unsigned j=0;j<8;j++)if(j!=i && raw[j]>other)other=raw[j];out[i]=raw[i]-other;}
}

int voice_confuser_selftest(int8_t *scratch){
 const float expected[4]={-2.80019093f,0.323531985f,-2.00523376f,-5.7027173f};
 uint32_t state=12345u;float out[4];for(unsigned i=0;i<16384;i++){state=state*1664525u+1013904223u;scratch[i]=(int8_t)(state>>24);}
 voice_confuser_logits(scratch,out);for(unsigned i=0;i<4;i++){float d=out[i]-expected[i];if(d>0.0001f||d<-.0001f)return 0;}return 1;
}
