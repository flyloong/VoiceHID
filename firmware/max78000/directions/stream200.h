#ifndef STREAM200_H
#define STREAM200_H
#include <stdint.h>
void stream200_push(int16_t sample);
void stream200_poll(int paused);
void stream200_overflow(void);
void stream200_set_safe(int enabled);
void stream200_set_profile(unsigned id);
void stream200_report_mode(void);
void stream200_set_scope(unsigned scope);
void stream200_trace_begin(int16_t *storage);
void stream200_flush(void);
uint32_t stream200_sample_clock(void);
void stream200_message(const char *message);
void stream200_set_verbose(int enabled);
void stream200_init_timing(void);
enum { STREAM_PREFETCH_OFF, STREAM_PREFETCH_BLOCK, STREAM_PREFETCH_SPLIT };
void stream200_set_prefetch(int mode);
void stream200_timing_start(void);
void stream200_timing_report(void);
enum { STREAM_COMPARE_AB, STREAM_COMPARE_LB, STREAM_COMPARE_GL };
void stream200_set_vote(int output_second,int comparison);
int stream200_benchmark(void);
void stream200_pair_replay(const int16_t *pcm,unsigned count);
#endif
