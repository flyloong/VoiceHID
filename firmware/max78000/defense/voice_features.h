#ifndef VOICE_FEATURES_H
#define VOICE_FEATURES_H
#include <stdint.h>
/* N=3200/4800/6400 at16kHz. 32 Mel bands,256point FFT,160sample hop.
 * out has16384 bytes. packed selects the CNN SRAM loading order. */
void voice_features(const int16_t *pcm,unsigned n,int8_t *out,int packed);
/* Rolling calls use sample-clock end; seed with a zero window/end=0 before I2S. */
void voice_features_rolling(const int16_t *pcm,unsigned n,int8_t *out,int packed,uint32_t end);
typedef void (*voice_feature_checkpoint_t)(void *context);
/* The checkpoint must not call the feature extractor or change its input/output. */
void voice_features_rolling_checkpoint(const int16_t *pcm,unsigned n,int8_t *out,int packed,
                                       uint32_t end,voice_feature_checkpoint_t checkpoint,void *context);
#endif
