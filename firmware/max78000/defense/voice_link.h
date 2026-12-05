#ifndef VOICE_LINK_H
#define VOICE_LINK_H
#include <stdint.h>
int voice_link_init(void);
void voice_link_word(int word);
void voice_link_poll(void);
void voice_link_tick_us(uint32_t elapsed);
#endif
