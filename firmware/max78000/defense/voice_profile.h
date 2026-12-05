#ifndef VOICE_PROFILE_H
#define VOICE_PROFILE_H
#include <stdint.h>
typedef struct {
 const char *name;
 uint16_t stable_samples,switch_samples,release_samples;
 uint16_t minimum,margin,mean,switch_minimum,switch_margin,switch_mean;
 float verify_logit[4];
} voice_profile_t;
enum {VOICE_FAST,VOICE_BALANCED,VOICE_SENSITIVE,VOICE_STRICT,VOICE_PROFILE_COUNT};
const voice_profile_t *voice_profile_get(void);
unsigned voice_profile_id(void);
int voice_profile_set(unsigned id);
#endif
