#ifndef VOICE_DECISION_H
#define VOICE_DECISION_H
#include <stdint.h>
#include "voice_actions.h"
typedef struct {
 int active, locked;
 uint32_t last_window,last_support,pressed_at;
 int candidate;
 uint32_t stable_since,candidate_at,total;
 unsigned next,count;
 uint16_t confidence[8];
} voice_decision_t;
typedef struct {
 unsigned reason, age_ms, mean;
} voice_vote_diag_t;
enum {
 VOTE_OTHER=1u, VOTE_LOW=2u, VOTE_MARGIN=4u, VOTE_HELD=8u,
 VOTE_TIME=16u, VOTE_MEAN=32u, VOTE_GAP=64u, VOTE_LOCK=128u,
 VOTE_PRESS=256u
};
void voice_decision_init(voice_decision_t *s);
enum { VOICE_VOTE_A, VOICE_VOTE_B, VOICE_VOTE_LOW, VOICE_VOTE_GAME, VOICE_VOTE_GAME_SHAN_EARLY };
int voice_decision_update(voice_decision_t *s,uint32_t now,const int16_t p[VOICE_SCORE_COUNT]);
int voice_decision_update_variant(voice_decision_t *s,uint32_t now,const int16_t p[VOICE_SCORE_COUNT],
                                  int variant,voice_vote_diag_t *diag);
int voice_decision_tick(voice_decision_t *s,uint32_t now);
#endif
