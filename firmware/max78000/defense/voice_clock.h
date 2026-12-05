#ifndef VOICE_CLOCK_H
#define VOICE_CLOCK_H
#include <stdint.h>
int voice_clock_init(void);
uint32_t voice_clock_ticks(void);
uint32_t voice_clock_delta_us(uint32_t ticks);
uint32_t voice_clock_elapsed_us(uint32_t start);
#endif
