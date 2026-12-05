#ifndef VOICE_ACTIONS_H
#define VOICE_ACTIONS_H
#include <stdint.h>

/* Keep FANG and SHAN in their original decoder slots. */
enum { VOICE_FANG, VOICE_SHAN, VOICE_UP, VOICE_DOWN, VOICE_LEFT, VOICE_RIGHT,
       VOICE_ACTION_COUNT, VOICE_REJECT=VOICE_ACTION_COUNT, VOICE_SCORE_COUNT };
enum { VOICE_SCOPE_DIRECTIONS=1, VOICE_SCOPE_DEFENSE=2, VOICE_SCOPE_ALL=3 };

/* A scope change is a complete :1, :2 or :3 line sent via the console. */
static inline int voice_scope_command(int *prefix,int byte,unsigned *scope)
{
    if(byte==':'){*prefix=-1;return 1;}
    if(!*prefix)return 0;
    if(*prefix==-1 && byte>='1' && byte<='3'){
        *prefix=byte-'0';
    }else{
        if(*prefix>0 && (byte=='\r' || byte=='\n'))*scope=(unsigned)*prefix;
        *prefix=0;
    }
    return 1;
}

static inline void voice_action_scores(const int16_t cnn[8], unsigned scope,
                                      unsigned reject_energy, int16_t scores[VOICE_SCORE_COUNT])
{
    static const unsigned cnn_index[VOICE_ACTION_COUNT]={6,7,0,1,2,3};
    int16_t reject=cnn[4]>cnn[5]?cnn[4]:cnn[5];
    int16_t best=0;
    for(unsigned i=0;i<VOICE_ACTION_COUNT;++i){
        unsigned group=i<VOICE_UP?VOICE_SCOPE_DEFENSE:VOICE_SCOPE_DIRECTIONS;
        int16_t score=cnn[cnn_index[i]];
        scores[i]=(scope&group)?score:0;
        if(!(scope&group) && score>reject)reject=score;
        if(scores[i]>best)best=scores[i];
    }
    /* Disabled classes still compete. Never promote the next-best enabled word. */
    if(reject_energy || reject>=best){
        for(unsigned i=0;i<VOICE_ACTION_COUNT;++i)scores[i]=0;
        reject=32767;
    }
    scores[VOICE_REJECT]=reject;
}

#endif
