#ifndef VOICE_VERIFY_H
#define VOICE_VERIFY_H
#include <stdint.h>
void voice_verify_logits(const int8_t *packed,float out[4]);
int voice_verify_allow(const float logits[4],unsigned word);
int voice_verify_selftest(int8_t *scratch);
void voice_verify_use_confuser(int enabled);
int voice_verify_is_confuser(void);
#endif
