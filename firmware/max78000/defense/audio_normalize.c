#include "audio_normalize.h"
static uint32_t isqrt32(uint32_t x)
{
    uint32_t result=0,bit=1u<<30;
    while(bit>x) bit>>=2;
    while(bit) {
        if(x>=result+bit) {x-=result+bit;result=(result>>1)+bit;}
        else result>>=1;
        bit>>=2;
    }
    return result;
}
audio_norm_t audio_normalize_measure(const int16_t *pcm, size_t n)
{
    audio_norm_t out={0,0,4096}; uint64_t squares=0;uint32_t absolute=0;
    if(!n) return out;
    for(size_t i=0;i<n;++i) {
        int32_t s=pcm[i];uint32_t a=s<0 ? -s:s;
        squares+=(uint64_t)a*a;absolute+=a;if(a>out.peak)out.peak=a;
    }
    out.rms=isqrt32((uint32_t)(squares/n));
    /* Do not boost below-gate noise. Gate itself is still original PCM >350. */
    if(absolute<=350u*n || !out.rms || !out.peak)return out;
    out.gain_q12=(4096u*4096u)/out.rms;
    if(out.gain_q12>4u*4096u)out.gain_q12=4u*4096u;
    uint32_t peak_gain=(28672u*4096u)/out.peak;
    if(out.gain_q12>peak_gain)out.gain_q12=peak_gain;
    return out;
}
int8_t audio_normalize_sample(int16_t sample, uint32_t gain_q12)
{
    int32_t q=((int32_t)sample*(int32_t)gain_q12)/(4096*256);
    return q>127 ? 127:q < -128 ? -128:q;
}
