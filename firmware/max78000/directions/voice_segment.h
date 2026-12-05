#ifndef VOICE_SEGMENT_H
#define VOICE_SEGMENT_H
#include <stdint.h>
#include "voice_actions.h"
typedef struct {
 float noise,peak;
 unsigned hot,quiet,count,index;
 int speaking,active,latched,locked,candidate,permit;
 uint32_t onset,ended,deadline,pressed,last_frame,total;
 uint16_t scores[3];
} voice_segment_t;
void voice_segment_init(voice_segment_t *s);
int voice_segment_energy(voice_segment_t *s,uint32_t now,uint32_t hop_abs_sum);
int voice_segment_update(voice_segment_t *s,uint32_t now,const int16_t p[VOICE_SCORE_COUNT]);
#endif
