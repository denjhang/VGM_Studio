// YM2151 source player. Share one oscillator clock, noise generator and
// feedback state across all eight stereo outputs, even when muted.
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "emu/cores/ym2151.c"
#include "emu/Resampler.c"

#define API(name) __attribute__((export_name(name)))
#define BLOCK 1024
static struct {
    YM2151 chip;
    RESMPL_STATE lane[8];
} state;
static int32_t scratch[2*65536];
static int32_t voices[8][2*BLOCK];
static float audio[16][BLOCK];
static WAVE_32BS stereo[BLOCK];

void *calloc(size_t n, size_t size) {
    if (n!=1 || size!=sizeof(YM2151)) __builtin_trap();
    return memset(&state.chip,0,sizeof(YM2151));
}
void *malloc(size_t size) {
    if (size>sizeof(scratch)) __builtin_trap();
    return scratch;
}
void free(void *p) {}
void abort(void) { __builtin_trap(); }

static void channels(void *ptr, UINT32 count, DEV_SMPL **out) {
    unsigned lane=(unsigned)(uintptr_t)ptr;
    if (count>BLOCK*2) __builtin_trap();
    YM2151 *p=&state.chip;
    DEV_SMPL left,right;
    DEV_SMPL *mix[2]={&left,&right};
    for (unsigned i=0;i<count;i++) {
        if (!lane) {
            ym2151_update_one(p,1,mix);
            for (unsigned j=0;j<8;j++) voices[j][i]=p->chanout[j];
        }
        int sample=voices[lane][i];
        out[0][i]=sample & p->pan[lane*2];
        out[1][i]=sample & p->pan[lane*2+1];
    }
}
API("init") void init(unsigned clock, int volume) {
    if (clock<3200000 || clock>4000000 || volume<1 || volume>32767) __builtin_trap();
    memset(&state,0,sizeof(state));
    YM2151 *p=ym2151_init(clock,clock/64);
    ym2151_reset_chip(p);
    for (unsigned j=0;j<8;j++) {
        RESMPL_STATE *r=&state.lane[j];
        Resmpl_SetVals(r,RSMODE_LINEAR,volume,44100);
        r->smpRateSrc=clock/64;
        r->StreamUpdate=channels;
        r->su_DataPtr=(void *)(uintptr_t)j;
        Resmpl_Init(r);
    }
}
API("statePtr") void *statePtr(void) { return &state; }
API("stateSize") unsigned stateSize(void) { return sizeof(state); }
API("output") float *output(void) { return audio[0]; }
API("write") void writeReg(unsigned word) {
    ym2151_write_reg(&state.chip,word>>8,word&255);
}
static float pcm(int x) {
    x >>= 8;
    return (x>32767 ? 32767 : x < -32768 ? -32768 : x)/32768.0f;
}
static void advanceLanes(unsigned start, unsigned count, int skip) {
    if (start>BLOCK || count>BLOCK-start) __builtin_trap();
    for (unsigned j=0;j<8;j++) {
        memset(stereo,0,count*sizeof(*stereo));
        Resmpl_Execute(&state.lane[j],count,stereo);
        if (!skip) for (unsigned i=0;i<count;i++) {
            audio[j*2][start+i]=pcm(stereo[i].L);
            audio[j*2+1][start+i]=pcm(stereo[i].R);
        }
    }
}
API("skip") void skip(unsigned count) {
    while (count) {
        unsigned n=count>BLOCK ? BLOCK : count;
        advanceLanes(0,n,1);
        count-=n;
    }
}
API("render") void render(unsigned start, unsigned count) {
    advanceLanes(start,count,0);
}
