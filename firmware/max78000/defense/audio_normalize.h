#ifndef AUDIO_NORMALIZE_H
#define AUDIO_NORMALIZE_H
#include <stdint.h>
#include <stddef.h>
/* Fixed-point policy shared with training/zh_normalized/normalize.py. */
typedef struct { uint32_t rms, peak, gain_q12; } audio_norm_t;
audio_norm_t audio_normalize_measure(const int16_t *pcm, size_t n);
int8_t audio_normalize_sample(int16_t sample, uint32_t gain_q12);
#endif
