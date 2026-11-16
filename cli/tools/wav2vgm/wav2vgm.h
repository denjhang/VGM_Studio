/* wav2vgm.h -- shared interface for WAV -> VGM conversion, one backend per chip.
 *
 * The pipeline is one process, one command:
 *
 *   WAV --wavesyn88--> {N x (amplitude, frequency)} + fundamental --> VGM
 *
 * The analysis stage is chip-agnostic. wavesyn88 (refs/wavemml, the
 * reverse-engineered wave_MML_M88 A layer) fits N sinusoids per frame and
 * snaps every one of them onto an integer multiple of ONE shared fundamental.
 * The result is a harmonic series, i.e. one timbre, not N voices.
 *
 * That structure is what all three targets below can express natively, in
 * additive mode:
 *
 *   YMF262 (OPL3)  CNT bit 0 = additive; MULT 1..15 (no 11/13/14)
 *   YM2151 (OPM)   CON = 7  = all four operators are carriers; MUL 1..15
 *   YM2203 (OPN)   ALG = 7  = likewise; MUL 1..15
 *
 * So one B layer serves all three. Only these differ: the VGM command byte,
 * the header clock offset, the pitch encoding (fnum/block vs KC/KF), the init
 * sequence, and how many operators the chip has.
 *
 *   chip     carriers   operators per channel   channels
 *   OPL3     18         2 (additive)            9
 *   OPM      32         4                       8
 *   OPN      12         4                       3
 */
#ifndef WAV2VGM_H
#define WAV2VGM_H

#include <stdint.h>

#define MAX_UNITS 40000
#define NG_MAX    32

/* Total-level ramp resolution. The analysis updates once per frame (1/60 s),
 * so a straight TL jump is an instantaneous level step -- up to 34 dB in this
 * material, heard as a click on every frame boundary. Splitting the frame into
 * this many sub-steps caps each write at ~3 units (docs/WAV-TO-OPL.md §4). */
#ifndef SUBSTEPS
#define SUBSTEPS 32
#endif

/* TL ramp shape: zero slope at both ends, so consecutive frames join
 * tangentially. A straight line has a slope break at every boundary, i.e. a
 * 60 Hz kink in the summed level (HF energy at boundaries 1.70x the
 * intra-frame level; smoothstep 1.02x, source material 0.98x). */
#define RAMP(u) ((u) * (u) * (3.0 - 2.0 * (u)))

/* ---- analysis (analysis.c) --------------------------------------------- */

typedef struct {
    int units;
    int ngroups;
    int amp[MAX_UNITS][NG_MAX];   /* group amplitude, the analysis' own scale */
    int f10[MAX_UNITS][NG_MAX];   /* group frequency, 0.1 Hz units */
    int fund10[MAX_UNITS];        /* the shared fundamental, 0.1 Hz units */
} Analysis;

extern Analysis A;

/* Runs the A layer in-process and fills A. `ngroups` selects which build of
 * wavesyn88 to call (4/8/12/18 = how many sinusoids per frame).
 * `dat_path` receives the intermediate .dat; it is deleted unless keep_dat. */
int analysis_run(const char *wav, int prec, long threads, int ngroups,
                 int keep_dat, const char *dat_path);

/* ---- register stream (vgm.c) ------------------------------------------- */

void vgm_reset(void);
void vgm_write(int cmd, int reg, int val);
void vgm_wait(int samples);
int  vgm_save(const char *path, int clk_ofs, uint32_t clock, uint32_t total);

/* ---- chip backends ----------------------------------------------------- */

typedef struct Chip {
    const char *name;
    int cmd;            /* VGM register-write command byte */
    int clk_ofs;        /* VGM header offset of this chip's clock field */
    uint32_t clock;
    int cap;            /* carrier-capable operators (groups this chip can voice) */
    int ops_per_ch;     /* operators per channel */

    void (*init)(int nchan);
    void (*pitch)(int ch, double hz);   /* shared fundamental of this channel */
    void (*key)(int on, int nchan);
    void (*mult)(int slot, int h);      /* harmonic index -> MUL/MULT field */
    /* Attenuation, 0 = loudest, chip->silent = off, 0.75 dB per unit. The
     * curve itself is makem88's and yields 0..63 on every target; 63 is
     * "off" and maps to chip->silent. */
    void (*tl)(int slot, int att);
    int  (*mult_val)(int h);            /* for the "did it change" bookkeeping */
    int  tl_bits;       /* 6 on OPL3 (63 = 47 dB down), 7 on OPM/OPN */
    /* The register value that means "this operator is off": 63 on OPL3, 127 on
     * OPM/OPN. The core ramps to THIS value, in this chip's units. Keeping the
     * core at 0..63 and letting tl() translate 63 into 0x7F instead puts a
     * 49 dB cliff in the middle of every fade-out, because the ramp only has
     * one unit left to travel before the translation doubles it. */
    int  silent;
    /* Default --pmax (max TL rise per frame out of silence, 0.75 dB units).
     * The limiter protects OPL3's 2-operator channels, where one operator
     * popping is half the channel. A 4-operator channel dilutes it and has
     * twice the frames' worth of harmonics to mask it, and on speech the limit
     * costs 1.5-2 shape points, so OPM/OPN default to 0. */
    int  def_pmax;
    /* Default -v for this chip, as a percentage of amplitude. A 4-operator
     * channel sums four full-scale sines, so an OPM/OPN render comes out
     * ~12 dB hotter than a 2-operator OPL3 one at the same TL curve and
     * clips the 16-bit output. 25% = -12 dB. */
    int  def_vol;
} Chip;

extern const Chip CHIP_OPL3;
extern const Chip CHIP_OPM;
extern const Chip CHIP_OPN;

/* ---- frame loop (core.c) ----------------------------------------------- */

typedef struct {
    int prec;
    int volpct;
    int normpct;
    int smoothk;
    int spread;      /* -1 = auto */
    int fold;
    double gate_db;
    int tldead;
    int pmax;
    int hold;
} Opts;

/* nchan is derived from the group count; `groups` may be less than the chip
 * capacity, in which case the spare operators stay muted. */
int convert(const Chip *chip, int ngroups, const Opts *o, const char *out);

#endif
