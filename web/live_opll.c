// libvgm's emu2413 and linear resampler, built without a C runtime.
// One chip advances all nine operator pairs, including muted voices.
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "emu/cores/emu2413.c"
#include "emu/Resampler.c"

#define API(name) __attribute__((export_name(name)))
#define BLOCK 1024
static struct {
    EOPLL chip;
    RESMPL_STATE pair[5];
} state;
static int32_t scratch[2*56000];
static int16_t tones[9][BLOCK*2];
static float audio[9][BLOCK];
static WAVE_32BS stereo[BLOCK];

void *calloc(size_t n, size_t size) {
    if (n != 1 || size != sizeof(EOPLL)) __builtin_trap();
    return memset(&state.chip, 0, sizeof(EOPLL));
}
// Resamplers share one temporary buffer. They run serially and retain
// interpolation history inside RESMPL_STATE, never in the scratch buffer.
void *malloc(size_t size) {
    if (size > sizeof(scratch)) __builtin_trap();
    return scratch;
}
void free(void *p) {}
void abort(void) { __builtin_trap(); }

static void channels(void *ptr, UINT32 count, DEV_SMPL **out) {
    unsigned ch=(unsigned)(uintptr_t)ptr;
    if (count > BLOCK*2) __builtin_trap();
    if (!ch) {
        for (unsigned i=0; i<count; i++) {
            EOPLL_calc(&state.chip);
            for (unsigned j=0; j<9; j++) tones[j][i]=state.chip.ch_out[j];
        }
    }
    for (unsigned i=0; i<count; i++) {
        out[0][i]=tones[ch][i];
        out[1][i]=ch==8 ? 0 : tones[ch+1][i];
    }
}
API("init") void init(unsigned clock, int volume) {
    if (clock<3200000 || clock>4000000 || volume<1 || volume>32767) __builtin_trap();
    memset(&state,0,sizeof(state));
    EOPLL *p=EOPLL_new(clock,clock/72);
    EOPLL_setChipType(p,0);
    EOPLL_reset(p);
    for (unsigned j=0; j<5; j++) {
        RESMPL_STATE *r=&state.pair[j];
        Resmpl_SetVals(r,RSMODE_LINEAR,volume,44100);
        r->smpRateSrc=clock/72;
        r->StreamUpdate=channels;
        r->su_DataPtr=(void *)(uintptr_t)(2*j);
        Resmpl_Init(r);
    }
}
API("statePtr") void *statePtr(void) { return &state; }
API("stateSize") unsigned stateSize(void) { return sizeof(state); }
API("output") float *output(void) { return audio[0]; }
API("write") void writeReg(unsigned word) {
    EOPLL_writeReg(&state.chip, word>>8, word&255);
}
// Warm a seek checkpoint without calculating PCM that nobody will hear.
// Match Resmpl_Exec_LinearDown's phase and final fractional input sample.
API("skip") void skip(unsigned count) {
    if (count > 44100) __builtin_trap();
    RESMPL_STATE *first=&state.pair[0];
    unsigned pos=first->smpP+count, rate=first->smpRateSrc;
    unsigned next=fp2i_ceil((uint64_t)pos*rate*FIXPNT_FACT/44100);
    for (unsigned i=first->smpLast; i<next; i++) EOPLL_calc(&state.chip);
    if (next>=rate) { next-=rate; pos-=44100; }
    for (unsigned j=0; j<5; j++) {
        RESMPL_STATE *r=&state.pair[j];
        r->smpP=pos;
        r->smpLast=r->smpNext=next;
        r->lSmpl.L=state.chip.ch_out[2*j];
        r->lSmpl.R=state.chip.ch_out[2*j+1];
    }
}
static float pcm(int x) {
    x >>= 8;
    return (x>32767 ? 32767 : x < -32768 ? -32768 : x) / 32768.0f;
}
API("render") void render(unsigned start, unsigned count) {
    if (start>BLOCK || count>BLOCK-start) __builtin_trap();
    for (unsigned j=0; j<5; j++) {
        memset(stereo,0,count*sizeof(*stereo));
        Resmpl_Execute(&state.pair[j],count,stereo);
        for (unsigned i=0; i<count; i++) {
            audio[2*j][start+i]=pcm(stereo[i].L);
            if (j<4) audio[2*j+1][start+i]=pcm(stereo[i].R);
        }
    }
}
