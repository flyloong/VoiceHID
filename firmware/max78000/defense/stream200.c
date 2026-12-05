/* 16kHz sample-clock scheduling: exact 3200-sample window, configurable hop.
 * Producer runs only in WUT ISR. Consumer owns a published snapshot until
 * it has packed the CNN input. UART output is nonblocking and rate limited. */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <stdarg.h>
#include "voice_decision.h"
#include "voice_segment.h"
#include "voice_link.h"
#include "mxc.h"
#include "uart.h"
#include "board.h"
#include "cnn.h"
#include "tmr.h"
#include "stream200.h"
#include "voice_features.h"
#include "voice_config.h"
#include "voice_clock.h"
#include "voice_verify.h"
#include "voice_profile.h"
#include "voice_trace.h"
#include "diag_crc.h"
_Static_assert(CNN_NUM_OUTPUTS==8,"expected V38 eight-output CNN");
#define WINDOW 3200
#define HOP VOICE_HOP_SAMPLES
extern volatile uint32_t cnn_time;
extern uint8_t pAI85Buffer[16384];
extern uint8_t cnn_load_data(uint8_t *);
extern void softmax_q17p14_q15(const int32_t *, uint16_t, int16_t *);
static int16_t ring[WINDOW], snapshot[WINDOW];
static uint32_t head, filled, hop, sum;
static volatile uint32_t samples, windows, gated, missed, overflow;
static volatile uint32_t pending, snapshot_mean, snapshot_end, snapshot_above_gate;
static uint32_t inferences, last_report, max_us;
static uint32_t max_work_samples,over_budget;
static uint32_t feature_max_us,load_max_us,post_max_us;
static uint32_t noise_floor=30,noise_q8=30u*256u,quiet_samples;
static uint32_t ready_max_samples,late_windows;
static uint32_t prefetch_count,prefetch_mean,prefetch_end,prefetch_run,prefetch_energy;
static int prefetched, prefetch_mode=STREAM_PREFETCH_SPLIT;
static volatile int timing_active;
static volatile uint32_t snapshot_tick, cnn_done_tick;
static uint32_t prefetch_tick, prefetch_feature_us;
static uint32_t stage_us(uint32_t start){return voice_clock_elapsed_us(start);}
static void update_max(uint32_t *maximum,uint32_t value){if(value>*maximum)*maximum=value;}
static uint32_t class_counts[CNN_NUM_OUTPUTS];
static char tx[4096];
static unsigned tx_head, tx_tail;
static uint32_t log_drops;
static voice_decision_t decision;
static voice_decision_t relaxed_decision;
/* In low comparison, decoder slot 0 runs L, slot 1 still runs B. */
static int relaxed_mode=0;
static int comparison=STREAM_COMPARE_GL;
static voice_segment_t segment;
static int safe_mode;
static uint32_t hop_abs_sum;
static volatile uint32_t snapshot_hop_sum;
static int active_word(void){return safe_mode?segment.active:(relaxed_mode?relaxed_decision.active:decision.active);}
static int decision_ready, published=-1;
static unsigned recognition_scope=VOICE_SCOPE_DEFENSE;
static const char *const action_names[VOICE_ACTION_COUNT]={"FANG","SHAN","SHANG","XIA","ZUO","YOU"};
static const char *const action_keys[VOICE_ACTION_COUNT]={"SPACE","LEFT_SHIFT","UP","DOWN","LEFT","RIGHT"};
static uint32_t log_sequence;
uint32_t stream200_sample_clock(void){return samples;}
static int diagnostic_candidate=-2,diagnostic_active=-2;
static int diagnostic_verbose;
static unsigned action_score;
#define DIAG_FRAME 26u
#define DIAG_BATCH 4u
static uint8_t diagnostic_batch[DIAG_FRAME*DIAG_BATCH];
static unsigned diagnostic_count;
static void emit(const char *fmt,...)
{
    char line[384];
    int prefix=snprintf(line,sizeof(line),"@%lu,",(unsigned long)log_sequence++);
    va_list ap;va_start(ap,fmt);
    int body=vsnprintf(line+prefix,sizeof(line)-prefix,fmt,ap);va_end(ap);
    if(body<0 || body>=(int)sizeof(line)-prefix-12){++log_drops;return;}
    int n=prefix+body;
    while(n>prefix && (line[n-1]=='\r' || line[n-1]=='\n'))--n;
    uint32_t crc=diag_crc32((const uint8_t*)line+1,n-1);
    n+=snprintf(line+n,sizeof(line)-n,"*%08lx\r\n",(unsigned long)crc);
    unsigned used=(tx_head-tx_tail)&4095;
    if((unsigned)n>4095-used){++log_drops;return;}
    for(int i=0;i<n;i++){tx[tx_head]=line[i];tx_head=(tx_head+1)&4095;}
}

enum { TIMING_FEATURE, TIMING_LOAD, TIMING_CNN, TIMING_WAIT,
       TIMING_POST, TIMING_WINDOW, TIMING_HID, TIMING_COUNT };
enum { TIMING_BIN_US=250, TIMING_BINS=80 };
static struct {
    uint32_t count, max, bins[TIMING_BINS+1];
    uint64_t sum;
} timing[TIMING_COUNT];
static uint32_t timing_start_sample, timing_missed, timing_overflow, timing_prefetch;

/* Wrap the generated ISR after boot checks have initialized the CNN and clock. */
extern void CNN_ISR(void);
static void timing_cnn_isr(void)
{
    if(timing_active)cnn_done_tick=voice_clock_ticks();
    CNN_ISR();
}
void stream200_init_timing(void)
{
    MXC_NVIC_SetVector(CNN_IRQn,timing_cnn_isr);
}
static void timing_add(unsigned metric,uint32_t us)
{
    unsigned bin=us/TIMING_BIN_US;
    ++timing[metric].bins[bin<TIMING_BINS?bin:TIMING_BINS];
    ++timing[metric].count;
    timing[metric].sum+=us;
    update_max(&timing[metric].max,us);
}
static uint32_t timing_percentile(unsigned metric,unsigned percent)
{
    uint32_t rank=(timing[metric].count*percent+99u)/100u;
    uint32_t count=0;
    for(unsigned i=0;i<TIMING_BINS;++i){
        count+=timing[metric].bins[i];
        if(count>=rank)return (i+1)*TIMING_BIN_US;
    }
    return timing[metric].max;
}
void stream200_set_prefetch(int mode)
{
    timing_active=0;
    prefetch_mode=mode;
    emit("SCHED,prefetch=%d",prefetch_mode);
}
void stream200_timing_start(void)
{
    memset(timing,0,sizeof(timing));
    timing_start_sample=samples;
    timing_missed=missed;
    timing_overflow=overflow;
    timing_prefetch=prefetch_count;
    timing_active=1;
    emit("SCHED,start,prefetch=%d,verbose=%d",prefetch_mode,diagnostic_verbose);
}
void stream200_timing_report(void)
{
    static const char *const names[TIMING_COUNT]={
        "feature","load","cnn_wall","irq_wait","post_vote","window_vote","window_hid_submit"
    };
    if(!timing_active)return;
    timing_active=0;
    emit("SCHED,report,prefetch=%d,samples=%lu,missed=%lu,overflow=%lu,prefetched=%lu",
         prefetch_mode,(unsigned long)(samples-timing_start_sample),
         (unsigned long)(missed-timing_missed),(unsigned long)(overflow-timing_overflow),
         (unsigned long)(prefetch_count-timing_prefetch));
    for(unsigned i=0;i<TIMING_COUNT;++i){
        uint32_t count=timing[i].count;
        emit("SCHED,%s,n=%lu,mean_us=%lu,p50_le_us=%lu,p95_le_us=%lu,max_us=%lu",
             names[i],(unsigned long)count,(unsigned long)(count?timing[i].sum/count:0),
             (unsigned long)(count?timing_percentile(i,50):0),
             (unsigned long)(count?timing_percentile(i,95):0),(unsigned long)timing[i].max);
    }
}
static void publish(uint32_t at,int measure,uint32_t window_tick)
{
    int next=active_word();
    voice_link_word(next);
    if(published==next)return;
    voice_link_poll(); /* Send the state before formatting debug messages. */
    if(measure && next>=0)timing_add(TIMING_HID,stage_us(window_tick));
    if(published>=0)emit("ACTION,%lu,%s,%s,UP",(unsigned long)at,action_names[published],action_keys[published]);
    published=next;
    if(published>=0)emit("ACTION,%lu,%s,%s,DOWN,q15=%u",(unsigned long)at,action_names[published],action_keys[published],action_score);
}
static void diag_put16(uint8_t **p,unsigned value)
{*(*p)++=(uint8_t)value;*(*p)++=(uint8_t)(value>>8);}
static void diag_flush_batch(void)
{
    static const char chars[]="ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    char encoded[((DIAG_FRAME*DIAG_BATCH+2)/3)*4+1];
    unsigned size=diagnostic_count*DIAG_FRAME,out=0;
    if(!size)return;
    for(unsigned i=0;i<size;i+=3){
        unsigned a=diagnostic_batch[i],b=i+1<size?diagnostic_batch[i+1]:0,c=i+2<size?diagnostic_batch[i+2]:0;
        encoded[out++]=chars[a>>2];encoded[out++]=chars[((a&3)<<4)|(b>>4)];
        encoded[out++]=i+1<size?chars[((b&15)<<2)|(c>>6)]:'=';
        encoded[out++]=i+2<size?chars[c&63]:'=';
    }
    encoded[out]=0;diagnostic_count=0;
    const char *tag=comparison==STREAM_COMPARE_GL?"D8":comparison==STREAM_COMPARE_LB?"D7":"D5";
    emit("%s,%s",tag,encoded);
}
static void diag_add(uint32_t end,unsigned mean,unsigned floor,unsigned best,
                     const int16_t p[8],const voice_vote_diag_t *a,const voice_vote_diag_t *b)
{
    uint8_t *dst=diagnostic_batch+diagnostic_count*DIAG_FRAME;
    diag_put16(&dst,end);diag_put16(&dst,end>>16);
    diag_put16(&dst,mean);diag_put16(&dst,floor);
    *dst++=(uint8_t)best;
    diag_put16(&dst,p[best]);diag_put16(&dst,p[6]);diag_put16(&dst,p[7]);
    diag_put16(&dst,a->reason);diag_put16(&dst,b->reason);
    *dst++=(uint8_t)(a->age_ms>255u?255u:a->age_ms);
    *dst++=(uint8_t)(b->age_ms>255u?255u:b->age_ms);
    diag_put16(&dst,a->mean);diag_put16(&dst,b->mean);
    /* D5/D7/D8 consumers only decode the two defense slots. */
    unsigned first=decision.active<VOICE_UP?decision.active+1:0;
    unsigned second=relaxed_decision.active<VOICE_UP?relaxed_decision.active+1:0;
    *dst++=(uint8_t)(first|(second<<2));
    if(++diagnostic_count==DIAG_BATCH)diag_flush_batch();
}
void stream200_message(const char *message){emit("%s",message);}
void stream200_set_verbose(int enabled)
{if(!enabled)diag_flush_batch();diagnostic_verbose=!!enabled;emit("LOG verbose=%u",diagnostic_verbose);}
static uint32_t magnitude(int16_t s) { return s<0 ? -(int32_t)s : s; }
void stream200_overflow(void) { ++overflow;voice_trace_overflow(); }
void stream200_push(int16_t s)
{
    hop_abs_sum+=magnitude(s);
    sum-=magnitude(ring[head]); ring[head]=s; sum+=magnitude(s);
    if (++head==WINDOW) head=0;
    if (filled<WINDOW) ++filled;
    ++samples;
    if (++hop<HOP) return;
    hop=0;
    if (filled>=WINDOW) ++windows;
    /* Strictly greater than 350, evaluated without integer-average rounding. */
    if (filled>=WINDOW && sum>350u*WINDOW) ++gated;
    uint32_t energy=hop_abs_sum;hop_abs_sum=0;
    if (pending) { ++missed; return; }
    snapshot_tick=voice_clock_ticks();
    memcpy(snapshot,ring+head,(WINDOW-head)*sizeof(int16_t));
    memcpy(snapshot+WINDOW-head,ring,head*sizeof(int16_t));
    snapshot_hop_sum=energy;
    snapshot_mean=sum/WINDOW; snapshot_end=samples;
    snapshot_above_gate=(sum>350u*WINDOW);
    __DMB(); pending=1;
}
static void drain(void)
{
    if(tx_tail==tx_head)return;
    unsigned n=tx_head>tx_tail ? tx_head-tx_tail:4096-tx_tail;
    tx_tail=(tx_tail+MXC_UART_WriteTXFIFO(MXC_UART_GET_UART(CONSOLE_UART),
                                      (unsigned char*)tx+tx_tail,n))&4095;
}
void stream200_flush(void){while(tx_tail!=tx_head)drain();}
void stream200_trace_begin(int16_t *storage)
{
 stream200_set_safe(0);
 stream200_message(voice_verify_is_confuser()?"VERIFIER,PHONETIC8":"VERIFIER,BASE4");stream200_flush();
 printf("TRACE START 1 24000 16000 48\n");
 uint32_t mask=__get_PRIMASK();__disable_irq();
 pending=0;prefetched=0;voice_decision_init(&decision);voice_segment_init(&segment);
 diagnostic_candidate=diagnostic_active=-2;
 voice_trace_arm(storage,samples,voice_profile_id());
 __set_PRIMASK(mask);
}
typedef struct {
    uint32_t end, mean, window_tick, work_start;
    uint32_t feature_us, load_us, cnn_start_tick, service_ticks;
    int completed;
} inference_work_t;

static void finish_inference(const inference_work_t *work)
{
    uint32_t end=work->end,mean=work->mean;
    uint32_t stage=voice_clock_ticks();
    int32_t logits[CNN_NUM_OUTPUTS]; int16_t probs[CNN_NUM_OUTPUTS];
    cnn_unload((uint32_t*)logits); cnn_stop();
    MXC_SYS_ClockDisable(MXC_SYS_PERIPH_CLOCK_CNN);
    uint32_t elapsed; mxc_tmr_unit_t unit;
    MXC_TMR_GetTime(MXC_TMR0,cnn_time,&elapsed,&unit);
    if(unit==TMR_UNIT_NANOSEC) elapsed/=1000;
    else if(unit==TMR_UNIT_MILLISEC) elapsed*=1000;
    else if(unit==TMR_UNIT_SEC) elapsed*=1000000;
    if(elapsed>max_us) max_us=elapsed;
    softmax_q17p14_q15(logits,CNN_NUM_OUTPUTS,probs);
    unsigned best=0;
    for(unsigned i=1;i<CNN_NUM_OUTPUTS;++i) if(probs[i]>probs[best]) best=i;
    ++inferences;
    ++class_counts[best];
    update_max(&post_max_us,stage_us(stage));
    uint32_t work_samples=samples-work->work_start;
    if(work_samples>=HOP)++over_budget;
    if(work_samples>max_work_samples)max_work_samples=work_samples;
    /* CNN runs every hop. Only action eligibility tracks the measured background.
     * Keep a low floor; do not reinstate the old fixed350 inference gate. */
    uint32_t action_floor=noise_floor*2u+40u;
    if(action_floor<80u)action_floor=80u;
    unsigned energy_reject=mean<=action_floor;
    int16_t decision_probs[VOICE_SCORE_COUNT];
    voice_action_scores(probs,recognition_scope,energy_reject,decision_probs);
    action_score=(unsigned)probs[best];
    voice_vote_diag_t da={0},db={0};
    if(safe_mode)voice_segment_update(&segment,end,decision_probs);
    else {
        int first=comparison==STREAM_COMPARE_GL?VOICE_VOTE_GAME_SHAN_EARLY:
                  comparison==STREAM_COMPARE_LB?VOICE_VOTE_LOW:VOICE_VOTE_A;
        int second=comparison==STREAM_COMPARE_GL?VOICE_VOTE_GAME:VOICE_VOTE_B;
        voice_decision_update_variant(&decision,end,decision_probs,first,&da);
        voice_decision_update_variant(&relaxed_decision,end,decision_probs,second,&db);
    }
    uint32_t vote_tick=timing_active?voice_clock_ticks():0;
    publish(end,timing_active,work->window_tick);
    if(timing_active){
        timing_add(TIMING_FEATURE,work->feature_us);
        timing_add(TIMING_LOAD,work->load_us);
        timing_add(TIMING_CNN,voice_clock_delta_us(cnn_done_tick-work->cnn_start_tick));
        timing_add(TIMING_WAIT,voice_clock_delta_us(stage-cnn_done_tick));
        timing_add(TIMING_POST,voice_clock_delta_us(vote_tick-stage));
        timing_add(TIMING_WINDOW,voice_clock_delta_us(vote_tick-work->window_tick));
    }
    if(diagnostic_verbose)diag_add(end,mean,action_floor,best,probs,&da,&db);
}

static void service_completed_inference(void *context)
{
    inference_work_t *work=context;
    if(work->completed || !cnn_time)return;
    uint32_t service_start=voice_clock_ticks();
    finish_inference(work);
    work->service_ticks=voice_clock_ticks()-service_start;
    work->completed=1;
}

void stream200_poll(int paused)
{
    drain();
    if(!decision_ready){voice_decision_init(&decision);voice_decision_init(&relaxed_decision);voice_segment_init(&segment);decision_ready=1;}
    if (paused) {
        pending=0;prefetched=0;voice_decision_init(&decision);voice_decision_init(&relaxed_decision);voice_segment_init(&segment);publish(samples,0,0);return;
    }
    if(!safe_mode){voice_decision_tick(&decision,samples);voice_decision_tick(&relaxed_decision,samples);publish(samples,0,0);}
    if (pending || prefetched) {
        __DMB();
        int prepared=prefetched;prefetched=0;
        uint32_t mean=prepared?prefetch_mean:snapshot_mean;
        uint32_t end=prepared?prefetch_end:snapshot_end;
        uint32_t window_tick=prepared?prefetch_tick:snapshot_tick;
        uint32_t feature_us=prepared?prefetch_feature_us:0;
        uint32_t run=1u; /* Frozen v27b: continuous CNN, no fixed350 gate. */
        uint32_t energy=prepared?prefetch_energy:snapshot_hop_sum;
        uint32_t work_start=samples;
        uint32_t stage=voice_clock_ticks();
        uint32_t hop_mean=energy/HOP;
        if(hop_mean<noise_floor*2u+40u){
            noise_q8+=(int32_t)((int32_t)(hop_mean*256u)-(int32_t)noise_q8)/64;
            noise_floor=(noise_q8+128u)/256u;
        }
        if(hop_mean<noise_floor*2u+40u){if(quiet_samples<VOICE_QUIET_RELEASE_SAMPLES)quiet_samples+=HOP;}
        else quiet_samples=0;
        /* Optional adaptive gate is opt-in until false-trigger recordings validate it. */
        if(VOICE_ADAPTIVE_GATE)run=(end>=WINDOW && hop_mean>noise_floor*3u+80u);
        if(safe_mode){voice_segment_energy(&segment,end,energy);publish(end,0,0);}
        if(!prepared){
            stage=voice_clock_ticks();
            voice_features_rolling(snapshot,WINDOW,(int8_t*)pAI85Buffer,1,end);
            feature_us=stage_us(stage);
            if(end>=WINDOW)update_max(&feature_max_us,feature_us);
            __DMB();pending=0;
        }
        if (end>=WINDOW && run) {
        MXC_SYS_ClockEnable(MXC_SYS_PERIPH_CLOCK_CNN);
        cnn_time=0;
        stage=voice_clock_ticks();
        if(!cnn_load_data(pAI85Buffer)) {printf("CNN LOAD ERROR\n");while(1){}}
        uint32_t load_us=stage_us(stage);
        update_max(&load_max_us,load_us);
        uint32_t cnn_start_tick=timing_active?voice_clock_ticks():0;
        inference_work_t work={
            .end=end,.mean=mean,.window_tick=window_tick,.work_start=work_start,
            .feature_us=feature_us,.load_us=load_us,.cnn_start_tick=cnn_start_tick
        };
        if(!cnn_start()) { printf("STREAM CNN ERROR\n"); while(1){} }
        drain();
        while(!cnn_time) {
            if(prefetch_mode && pending && !prefetched){
                /* CNN input has already been copied into accelerator SRAM.
                 * The CPU may prepare the next window in pAI85Buffer while
                 * that inference is running. Keep decoder updates in order. */
                __DMB();prefetch_mean=snapshot_mean;prefetch_end=snapshot_end;
                prefetch_tick=snapshot_tick;
                prefetch_run=snapshot_above_gate;prefetch_energy=snapshot_hop_sum;
                uint32_t feature_start=voice_clock_ticks();
                if(prefetch_mode==STREAM_PREFETCH_SPLIT){
                    voice_features_rolling_checkpoint(snapshot,WINDOW,(int8_t*)pAI85Buffer,1,
                                                      prefetch_end,service_completed_inference,&work);
                }else{
                    voice_features_rolling(snapshot,WINDOW,(int8_t*)pAI85Buffer,1,prefetch_end);
                }
                prefetch_feature_us=voice_clock_delta_us(voice_clock_ticks()-feature_start-work.service_ticks);
                if(prefetch_end>=WINDOW)update_max(&feature_max_us,prefetch_feature_us);
                __DMB();pending=0;prefetched=1;++prefetch_count;
                drain();
            }else { drain(); __WFI(); }
        }
        if(!work.completed)finish_inference(&work);
        }
        if(end>=WINDOW){
            uint32_t ready_samples=samples-end;
            update_max(&ready_max_samples,ready_samples);
            if(ready_samples>=HOP)++late_windows;
        }
    }
    if(samples-last_report>=16000) {
        last_report=samples;
        emit("STREAM n=%lu windows=%lu gate=%lu cnn=%lu missed=%lu ov=%lu cnn_max_us=%lu work_max_samples=%lu log_drops=%lu\r\n",
            (unsigned long)samples,(unsigned long)windows,(unsigned long)gated,
            (unsigned long)inferences,(unsigned long)missed,(unsigned long)overflow,
            (unsigned long)max_us,(unsigned long)max_work_samples,(unsigned long)log_drops);
        emit("PERF hop_ms=%u feature_max_us=%lu load_max_us=%lu post_max_us=%lu over_budget=%lu noise=%lu gate_adaptive=%u\r\n",
            HOP/16u,(unsigned long)feature_max_us,(unsigned long)load_max_us,(unsigned long)post_max_us,
            (unsigned long)over_budget,(unsigned long)noise_floor,VOICE_ADAPTIVE_GATE);
        emit("LATENCY ready_max_samples=%lu over5ms_windows=%lu prefetch=%lu\r\n",(unsigned long)ready_max_samples,(unsigned long)late_windows,(unsigned long)prefetch_count);
        emit("CLASS SHANG=%lu XIA=%lu ZUO=%lu YOU=%lu Unknown=%lu Blank=%lu FANG=%lu SHAN=%lu\r\n",
            (unsigned long)class_counts[0],(unsigned long)class_counts[1],
            (unsigned long)class_counts[2],(unsigned long)class_counts[3],
            (unsigned long)class_counts[4],(unsigned long)class_counts[5],
            (unsigned long)class_counts[6],(unsigned long)class_counts[7]);
    }
    drain();
}

int stream200_benchmark(void)
{
    uint32_t maximum=0,feature_max=0,load_max=0,post_max=0;
    memset(snapshot,0,sizeof(snapshot));
    for(unsigned pass=0;pass<10;pass++){
        uint32_t begin=voice_clock_ticks(),stage=begin;
        voice_features_rolling(snapshot,WINDOW,(int8_t*)pAI85Buffer,1,pass*HOP);
        uint32_t feature=stage_us(stage);
        MXC_SYS_ClockEnable(MXC_SYS_PERIPH_CLOCK_CNN);cnn_time=0;stage=voice_clock_ticks();
        if(!cnn_load_data(pAI85Buffer))return 0;
        uint32_t load=stage_us(stage);
        if(!cnn_start())return 0;
        while(!cnn_time)__WFI();
        stage=voice_clock_ticks();
        int32_t logits[CNN_NUM_OUTPUTS];int16_t probs[CNN_NUM_OUTPUTS];
        cnn_unload((uint32_t*)logits);cnn_stop();
        MXC_SYS_ClockDisable(MXC_SYS_PERIPH_CLOCK_CNN);
        softmax_q17p14_q15(logits,CNN_NUM_OUTPUTS,probs);
        uint32_t post=stage_us(stage),total=stage_us(begin);
        if(pass>=2){update_max(&maximum,total);update_max(&feature_max,feature);update_max(&load_max,load);update_max(&post_max,post);}
    }
    printf("[TEST] zero-input pipeline (no audio IRQ): warm_max_us=%lu feature=%lu load=%lu post=%lu budget_us=%u\n",
        (unsigned long)maximum,(unsigned long)feature_max,(unsigned long)load_max,(unsigned long)post_max,HOP*1000u/16u);
    /* Does not run the decoder or send any HID key; real audio IRQ load is additional. */
    memset(snapshot,0,sizeof(snapshot));
    voice_features_rolling(snapshot,WINDOW,(int8_t*)pAI85Buffer,1,0);
    return 1;
}
static void count_feature_checkpoint(void *context)
{
    ++*(unsigned *)context;
}
int stream200_feature_selftest(void)
{
    uint32_t state=12345u,hash=2166136261u,split_hash=2166136261u;
    unsigned checkpoints=0;
    for(unsigned i=0;i<WINDOW;i++) {
        state=state*1664525u+1013904223u;
        snapshot[i]=(int)((state>>16)&16383u)-8192;
    }
    voice_features(snapshot,WINDOW,(int8_t*)pAI85Buffer,1);
    for(unsigned i=0;i<16384;i++)hash=(hash^pAI85Buffer[i])*16777619u;
    voice_features_rolling_checkpoint(snapshot,WINDOW,(int8_t*)pAI85Buffer,1,WINDOW,
                                      count_feature_checkpoint,&checkpoints);
    for(unsigned i=0;i<16384;i++)split_hash=(split_hash^pAI85Buffer[i])*16777619u;
    printf("[%s] Log-mel frontend KAT hash=%08lx\n",
           hash==0x3ecbafb0u?"PASS":"FAIL",(unsigned long)hash);
    int split_ok=split_hash==hash && checkpoints>0;
    printf("[%s] Split log-mel hash=%08lx checkpoints=%u\n",
           split_ok?"PASS":"FAIL",(unsigned long)split_hash,checkpoints);
    memset(snapshot,0,sizeof(snapshot));
    voice_features_rolling(snapshot,WINDOW,(int8_t*)pAI85Buffer,1,0);
    return hash==0x3ecbafb0u && split_ok;
}

void stream200_set_safe(int enabled)
{
    voice_link_word(-1);voice_link_poll();
    if(published>=0)emit("E,%lu,U,%d\r\n",(unsigned long)samples,published);
    published=-1;safe_mode=enabled?1:0;
    voice_decision_init(&decision);voice_decision_init(&relaxed_decision);voice_segment_init(&segment);decision_ready=1;
    emit("MODE,%d,%s\r\n",safe_mode,safe_mode?"SEGMENT_LATCH":"STREAM_VOTE");
}
void stream200_report_mode(void)
{
 const voice_profile_t *p=voice_profile_get();
 emit("TEST2,FANG=SPACE,SHAN=LEFT_SHIFT,DIRECTIONS=%s",
      (recognition_scope&VOICE_SCOPE_DIRECTIONS)?"ON":"OFF");
 emit("MODEL,V38_200_SHORT_8A8AE967");
 static const char *const scope_names[]={"","DIRECTIONS","DEFENSE","ALL"};
 emit("SCOPE,%u,%s",recognition_scope,scope_names[recognition_scope]);
 if(comparison==STREAM_COMPARE_GL)emit("VOTE,%s,L=52/60,G=52/60,HOP_MS=5,SHAN_EARLY=75",relaxed_mode?"L":"G");
 else if(comparison==STREAM_COMPARE_LB)emit("VOTE,%s,B=84/85,L=80/81,HOP_MS=5",relaxed_mode?"B":"L");
 else emit("VOTE,%s,A=90/90,B=84/85,HOP_MS=5",relaxed_mode?"B":"A");
 emit("MODE,%d,%s",safe_mode,safe_mode?"SEGMENT_LATCH":"STREAM_VOTE");
 emit("PROFILE,%u,%s,confirm_ms=%u,switch_ms=%u,release_ms=%u,min_q15=%u,mean_q15=%u,margin_q15=%u",
 voice_profile_id(),p->name,p->stable_samples/16u,p->switch_samples/16u,p->release_samples/16u,p->minimum,p->mean,p->margin);
}
void stream200_set_scope(unsigned scope)
{
 if(scope<VOICE_SCOPE_DIRECTIONS || scope>VOICE_SCOPE_ALL)return;
 if(scope!=recognition_scope){
  diag_flush_batch();
  stream200_set_safe(safe_mode);
  recognition_scope=scope;
 }
 stream200_report_mode();
}
void stream200_set_vote(int output_second,int new_comparison)
{
 diag_flush_batch();
 stream200_set_safe(0);
 comparison=new_comparison;
 relaxed_mode=!!output_second;
 stream200_report_mode();
}
void stream200_set_profile(unsigned id)
{
 if(id>=VOICE_PROFILE_COUNT)return;
 /* Explicit release before clearing decoder state; also leave legacy latch. */
 stream200_set_safe(0);voice_profile_set(id);
 diagnostic_candidate=diagnostic_active=-2;
 stream200_report_mode();
}


/* Frozen capture replay: no decoder or HID update. Raw logits and packed input hash. */
void stream200_pair_replay(const int16_t *pcm,unsigned count)
{
 printf("PAIR START %u 80\n",count);
 for(unsigned end=WINDOW;end<=count;end+=80){
  voice_features(pcm+end-WINDOW,WINDOW,(int8_t*)pAI85Buffer,1);
  uint32_t h=2166136261u;
  for(unsigned i=0;i<16384;i++)h=(h^pAI85Buffer[i])*16777619u;
  MXC_SYS_ClockEnable(MXC_SYS_PERIPH_CLOCK_CNN);cnn_time=0;
  if(!cnn_load_data(pAI85Buffer)||!cnn_start()){printf("PAIR ERROR\n");return;}
  while(!cnn_time)__WFI();
  int32_t logits[8];int16_t probs[8];cnn_unload((uint32_t*)logits);cnn_stop();
  MXC_SYS_ClockDisable(MXC_SYS_PERIPH_CLOCK_CNN);
  softmax_q17p14_q15(logits,8,probs);
  printf("PAIR8,%u,%08lx",end,(unsigned long)h);
  for(unsigned i=0;i<8;++i)printf(",%ld",(long)logits[i]);
  for(unsigned i=0;i<8;++i)printf(",%d",probs[i]);
  printf("\n");
 }
 printf("PAIR END\n");
}
