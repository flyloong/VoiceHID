#ifndef DEFENSE_GATE_H
#define DEFENSE_GATE_H
#include <stdint.h>

/* Translate eight CNN scores to the existing duration decoder's two active
 * slots. Every other class competes, but cannot turn into a HID action. */
static inline void defense_gate(const int16_t p[8], unsigned energy_reject,
                                int16_t action[6])
{
    int16_t reject=p[0];
    for(unsigned i=1;i<6;++i)if(p[i]>reject)reject=p[i];
    action[0]=p[6];action[1]=p[7];
    action[2]=action[3]=action[5]=0;action[4]=reject;
    if(energy_reject || (reject>=p[6] && reject>=p[7])){
        action[0]=action[1]=0;action[4]=32767;
    }
}
#endif
