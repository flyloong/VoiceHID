#include "voice_clock.h"
#include "mxc.h"
#include "tmr.h"
int voice_clock_init(void)
{
 mxc_tmr_cfg_t cfg={0};
 if(SystemCoreClock!=100000000u)return -1;
 cfg.pres=TMR_PRES_16;cfg.mode=TMR_MODE_CONTINUOUS;
 cfg.bitMode=TMR_BIT_MODE_32;cfg.clock=MXC_TMR_APB_CLK;cfg.cmp_cnt=0xffffffffu;
 int rc=MXC_TMR_Init(MXC_TMR1,&cfg,false);if(rc)return rc;
 MXC_TMR_Start(MXC_TMR1);return 0;
}
uint32_t voice_clock_ticks(void){return MXC_TMR_GetCount(MXC_TMR1);}
uint32_t voice_clock_delta_us(uint32_t ticks)
{
 /* 100MHz CPU / 2 APB / 16 prescaler = 3.125MHz. Unsigned wrap safe. */
 return (uint32_t)((uint64_t)ticks*8u/25u);
}
uint32_t voice_clock_elapsed_us(uint32_t start)
{return voice_clock_delta_us(voice_clock_ticks()-start);}
