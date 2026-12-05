#ifndef VOICE_TRACE_H
#define VOICE_TRACE_H
#include <stdint.h>
#define TRACE_PCM_SAMPLES 24000u
#define TRACE_MAX_FRAMES 300u
typedef struct {
 uint32_t end;
 uint16_t mean,noise,hop_mean,floor;
 int16_t probs[6];
 float verify[4];
 int8_t candidate,active;
 uint8_t flags,profile;
 uint16_t age_ms,ready_samples;
} voice_trace_frame;
typedef char trace_frame_size_check[sizeof(voice_trace_frame)==48?1:-1];
/* Reuses the existing 64KB frozen-capture buffer. No second audio allocation. */
void voice_trace_arm(int16_t *storage,uint32_t origin,unsigned profile);
void voice_trace_cancel(void);
int voice_trace_recording(void);
int voice_trace_ready(void);
void voice_trace_push(int16_t sample);
void voice_trace_overflow(void);
void voice_trace_record(const voice_trace_frame *frame);
void voice_trace_dump(void);
#endif
