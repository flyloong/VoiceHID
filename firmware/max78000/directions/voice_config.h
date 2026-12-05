#ifndef VOICE_CONFIG_H
#define VOICE_CONFIG_H
#ifndef VOICE_HOP_SAMPLES
#define VOICE_HOP_SAMPLES 80u /* 16kHz: 5ms. STFT stride remains 160. */
#endif
#define VOICE_STABLE_SAMPLES 320u /* 20ms between first and last qualifying frame */
#define VOICE_SWITCH_STABLE_SAMPLES 480u /* 30ms for changing an active direction */
#define VOICE_SWITCH_MIN 27853u /* >=85% per frame */
#define VOICE_SWITCH_MARGIN 11469u /* >=35 percentage points */
#define VOICE_SWITCH_MEAN 31129u /* >=95% average */
#define VOICE_CONFIRM_MEAN 29492u
#define VOICE_RELEASE_SAMPLES 1280u /* 80ms without classifier support. */
#define VOICE_QUIET_RELEASE_SAMPLES 960u /* 60ms continuous low short-term energy. */
#ifndef VOICE_ADAPTIVE_GATE
#define VOICE_ADAPTIVE_GATE 0 /* retain verified 200ms mean_abs >350 by default */
#endif
#ifndef VOICE_FAST_CONFIRM
#define VOICE_FAST_CONFIRM 0
#endif
#if VOICE_FAST_CONFIRM
#error "Timed decoder requires full evidence duration; two-frame bypass is disabled"
#endif
#endif
