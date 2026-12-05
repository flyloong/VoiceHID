#include "voice_profile.h"
/* Q15 classifier thresholds are engineering scores, not calibrated accuracy.
 * Every mode retains the v30 adaptive energy gate and direction verifier.
 * Durations are sample-clock intervals, not a count of independent votes. */
static const voice_profile_t profiles[VOICE_PROFILE_COUNT]={
 {"FAST",160,240,960,19661,6554,27853,26214,9830,29492,
  {.4054651081f,1.3862943611f,1.3862943611f,1.3862943611f}},
 {"BALANCED",320,480,1280,19661,6554,29492,27853,11469,31129,
  {.4054651081f,1.3862943611f,1.3862943611f,1.3862943611f}},
 {"SENSITIVE",240,320,1280,18022,4915,26214,24575,8192,27853,
  {-.4054651081f,.4054651081f,.4054651081f,.4054651081f}},
 {"STRICT",560,640,960,24575,9830,31129,29492,13107,31784,
  {1.3862943611f,2.1972245773f,2.1972245773f,2.1972245773f}}
};
static unsigned selected=VOICE_BALANCED;
const voice_profile_t *voice_profile_get(void){return &profiles[selected];}
unsigned voice_profile_id(void){return selected;}
int voice_profile_set(unsigned id){if(id>=VOICE_PROFILE_COUNT)return 0;selected=id;return 1;}
