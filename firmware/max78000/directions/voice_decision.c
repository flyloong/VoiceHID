#include "voice_decision.h"
#include "voice_config.h"
#include "voice_profile.h"
#include <string.h>
/* 5 ms first press, 10 ms switch, 80 ms release. Scores use Q15. */
static const voice_profile_t game_profile={
 "GAME",80,160,1280,14090,2621,17039,14090,2621,19660,{0}
};
static void clear_candidate(voice_decision_t *s)
{s->candidate=-1;s->count=s->next=s->total=0;}
void voice_decision_init(voice_decision_t *s)
{
 memset(s,0,sizeof(*s));s->active=-1;clear_candidate(s);
}
int voice_decision_tick(voice_decision_t *s,uint32_t now)
{
 if(s->locked && now-s->last_window>=3200)s->locked=0;
 if(s->active>=0) {
  if(now-s->pressed_at>=80000){s->active=-1;s->locked=1;clear_candidate(s);}
  else if(now-s->last_support>=voice_profile_get()->release_samples)s->active=-1;
 }
 return s->active;
}
int voice_decision_update_variant(voice_decision_t *s,uint32_t now,const int16_t p[VOICE_SCORE_COUNT],
                                  int variant,voice_vote_diag_t *diag)
{
 voice_vote_diag_t local={0};if(!diag)diag=&local;else *diag=local;
 voice_decision_tick(s,now);s->last_window=now;
 if(s->locked){diag->reason=VOTE_LOCK;clear_candidate(s);return s->active;}
 unsigned best=0,second=0;
 for(unsigned i=1;i<VOICE_SCORE_COUNT;i++)if(p[i]>p[best])best=i;
 for(unsigned i=0;i<VOICE_SCORE_COUNT;i++)if(i!=best && (unsigned)p[i]>second)second=p[i];
 if(s->active==(int)best && p[best]>=16384)s->last_support=now;
 int switching=s->active>=0 && s->active!=(int)best;
 const voice_profile_t *profile=(variant==VOICE_VOTE_GAME || variant==VOICE_VOTE_GAME_SHAN_EARLY)?&game_profile:voice_profile_get();
 unsigned minimum=switching?profile->switch_minimum:profile->minimum;
 unsigned margin=switching?profile->switch_margin:profile->margin;
 if(best==VOICE_REJECT)diag->reason|=VOTE_OTHER;
 if(p[best]<(int)minimum)diag->reason|=VOTE_LOW;
 if((unsigned)p[best]-second<margin)diag->reason|=VOTE_MARGIN;
 if(s->active==(int)best)diag->reason|=VOTE_HELD;
 if(diag->reason){
  clear_candidate(s);return s->active;
 }
 /* Missing/ambiguous frames and another winner break continuity. The evidence
  * duration stays fixed when the inference hop changes. */
 if(s->candidate>=0 && (uint32_t)(now-s->candidate_at)!=VOICE_HOP_SAMPLES)diag->reason|=VOTE_GAP;
 if(s->candidate!=(int)best || (uint32_t)(now-s->candidate_at)!=VOICE_HOP_SAMPLES){
  clear_candidate(s);s->candidate=best;s->stable_since=now;
 }
 s->candidate_at=now;
 if(s->count==8)s->total-=s->confidence[s->next];else ++s->count;
 s->confidence[s->next]=p[best];s->total+=p[best];s->next=(s->next+1)%8;
 unsigned duration=switching?profile->switch_samples:profile->stable_samples;
 unsigned mean=switching?profile->switch_mean:profile->mean;
 /* Compare first-press means at identical durations and switching rules. */
 if(!switching && best<VOICE_UP){
  if(variant==VOICE_VOTE_B)mean=best==0?27525u:27853u;
  if(variant==VOICE_VOTE_LOW)mean=best==0?26214u:26542u;
 }
 diag->age_ms=(now-s->stable_since)/16u;
 diag->mean=s->total/s->count;
 if(variant==VOICE_VOTE_GAME_SHAN_EARLY && s->active<0 && best==VOICE_SHAN
    && (unsigned)p[best]*100u>=75u*32767u)duration=0;
 /* At 16 kHz, 240 samples is 15 ms. Only apply to a new Up press. */
 if(s->active<0 && best==VOICE_UP && variant==VOICE_VOTE_A &&
    voice_profile_id()==VOICE_BALANCED){
  duration=240;
  mean=27853u; /* 85% in Q15 */
 }
 if((uint32_t)(now-s->stable_since)<duration)diag->reason|=VOTE_TIME;
 if(s->total<s->count*mean)diag->reason|=VOTE_MEAN;
 if(!(diag->reason&(VOTE_TIME|VOTE_MEAN))){
  diag->reason|=VOTE_PRESS;
  s->active=best;s->pressed_at=s->last_support=now;clear_candidate(s);
 }
 return s->active;
}
int voice_decision_update(voice_decision_t *s,uint32_t now,const int16_t p[VOICE_SCORE_COUNT])
{return voice_decision_update_variant(s,now,p,0,0);}
