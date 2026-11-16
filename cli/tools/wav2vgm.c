/* wav2vgm.c -- WAV -> OPL3 VGM in one process, one command.
 *
 *   wav2vgm.exe <in.wav> <out.vgm> [prec 15|20|30|60|120] [-j n] [-v vol%]
 *               [--norm peak|p99|p95|p90] [--smooth k] [--hyst r]
 *               [--spread 0|1] [--fold 0|1] [--gate db] [--tldead n]
 *               [--pmax n] [--hold n] [--keep]
 *
 * The analysis half is wavesyn88.c (the M88 "A layer", the reverse-engineered
 * wave_MML_M88 WAV->.dat converter). Its `main` is renamed at build time; we
 * call it directly and it drops a .dat. The output half below turns that .dat
 * into OPL3 register writes.
 *
 * Build (msys2 gcc; -ffp-contract=off is mandatory for wavesyn88 to stay
 * byte-identical to the original exe on the four factory precisions):
 *
 *   bash cli/tools/build_wav2vgm.sh
 *
 * Group count -> channels
 * -----------------------
 * The stock converter writes 4 groups (4 sine waves) per 64-byte unit. With
 * patch_wavesyn_groups.py the unit becomes self-describing and holds N groups
 * in (2N+6) int32, so the same binary reads 4, 8, 18 groups and drives 2, 4,
 * 9 OPL3 channels. Measured on five clips: 4 channels are worth about four
 * shape points over 2; 9 channels are not worth the extra registers (only 15
 * harmonics exist, and past ~8 groups the analysis just revisits the same
 * harmonic indices).
 *
 * Why snapping to one fundamental is the point
 * --------------------------------------------
 * wavesyn88 extracts ONE sinusoid per group and then snaps every group
 * frequency onto an integer multiple of a single fundamental (field
 * [9]/[17]). The result is a harmonic series, i.e. one timbre, not N voices.
 * MULT carries the harmonic index, TL carries the level, and OPL3 additive
 * mode (CNT bit 0) sums the operators so no FM modulation is applied.
 */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int wavesyn88_main(int argc, char **argv);

#define MAX_UNITS   40000
#define NG_MAX      18

/* Total-level ramp resolution. The analysis updates once per frame (1/60 s),
 * so a straight TL jump at a frame boundary is an instantaneous level step --
 * up to 46 units (34 dB) in this material, heard as a click. Splitting the
 * frame into this many sub-steps caps each write at ~3 units. */
#define SUBSTEPS 32

/* TL ramp shape. A straight line from last frame's value to this frame's has
 * a slope discontinuity at every frame boundary: the ramp arrives with slope a
 * and leaves with slope b, so the summed level of eight operators has a kink
 * 60 times a second. Smoothstep (3u^2-2u^3) arrives and leaves with zero
 * slope, so consecutive frames join tangentially. Measured HF energy at frame
 * boundaries relative to intra-frame substep boundaries on 4 channels:
 * linear 1.70x (source material: 0.98x), smoothstep 1.02x. */
#define RAMP(u) ((u) * (u) * (3.0 - 2.0 * (u)))

/* ---- constants lifted from makem88.c (the B layer's own numbers) -------- */
static const double C_LOGSTEP = 1.0901844923851001; /* 0x4209b0 */
static const double C_TLVOL   = 0.44;               /* 0x4209a8 */
static const double C_65535   = 65535.0;

/* OPL3 channel c (0..8) uses operator slots c and c+3, except that the slot
 * numbering skips 0x06/0x07 and 0x0E/0x0F:
 *   ch0 0x00/0x03  ch1 0x01/0x04  ch2 0x02/0x05
 *   ch3 0x08/0x0B  ch4 0x09/0x0C  ch5 0x0A/0x0D
 *   ch6 0x10/0x13  ch7 0x11/0x14  ch8 0x12/0x15
 * All nine live on register port 0, which is exactly 18 operators, so one
 * OPL3 bank covers every group count this tool emits. */
static const int OP_OFF[NG_MAX] = {
    0x00, 0x03, 0x01, 0x04, 0x02, 0x05,   /* channel 0..2 */
    0x08, 0x0B, 0x09, 0x0C, 0x0A, 0x0D,   /* channel 3..5 */
    0x10, 0x13, 0x11, 0x14, 0x12, 0x15    /* channel 6..8 */
};

/* harmonic index 1..15 -> MULT register field. The chip has no 11/13/14, so
 * those land on 10/12/15 (MULT 14 is available but is a worse fit than 12 for
 * 13 and than 15 for 14 only above ~1.07; keep the original's simple map). */
static int mult_index(int h)
{
    static const int map[16] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 10, 12, 12, 14, 15};
    if (h < 1) h = 1;
    if (h > 15) h = 15;
    return map[h];
}

/* ------------------------------------------------------------------ output */

static uint8_t *obuf;
static size_t olen, ocap;

static void put(uint8_t b)
{
    if (olen == ocap) {
        ocap = ocap ? ocap * 2 : 65536;
        obuf = realloc(obuf, ocap);
        if (!obuf) { fprintf(stderr, "oom\n"); exit(1); }
    }
    obuf[olen++] = b;
}

/* YMF262 register write: 0x5E = port 0, 0x5F = port 1 (bank 1). */
static void wr(int bank, int reg, int val)
{
    put(bank ? 0x5F : 0x5E);
    put((uint8_t)reg);
    put((uint8_t)val);
}

/* VGM wait, 44100 Hz-based samples, split into 0x61 chunks. */
static void waitn(int n)
{
    while (n > 0) {
        int k = n > 65535 ? 65535 : n;
        put(0x61);
        put((uint8_t)(k & 0xFF));
        put((uint8_t)(k >> 8));
        n -= k;
    }
}

/* Pick the smallest block whose fnum still fits in 10 bits -- best frequency
 * resolution. */
static void fnum_block(double hz, int *fn_out, int *bl_out)
{
    if (hz <= 0.0) { *fn_out = 0; *bl_out = 0; return; }
    for (int b = 0; b < 8; b++) {
        double f = hz * (double)(1 << (20 - b)) / 49716.033;
        if (f <= 1023.0) { *fn_out = (int)(f + 0.5); *bl_out = b; return; }
    }
    *fn_out = 1023;
    *bl_out = 7;
}

/* ------------------------------------------------------------------- main */

static int32_t raw[MAX_UNITS * 32];   /* the .dat as int32 */
static int units, ngroups, stride_ints;
static int amp_[MAX_UNITS][NG_MAX];
static int f10_[MAX_UNITS][NG_MAX];
static int fund10_[MAX_UNITS];
static double fund_s_[MAX_UNITS];     /* fundamental after --smooth */

/* Median filter the fundamental over +/-k frames, on a log scale.
 *
 * The analysis picks each frame's fundamental in isolation, and the partial
 * frequencies it starts from jitter by ~150 cents (median) between frames, so
 * the winner swings wildly: measured 840 cents median jump, and 3.4 MULT
 * changes per frame on speech. Every MULT change is a timbre change, and at
 * 60 Hz that is audible burbling. A median over log(f) removes the outliers
 * without smearing a genuine glide (pitch cannot move half an octave in
 * 16 ms and come back). */
static void smooth_fund(int k)
{
    for (int u = 0; u < units; u++) fund_s_[u] = fund10_[u] / 10.0;
    if (k <= 0) return;

    double *buf = malloc(sizeof(double) * (size_t)(2 * k + 1));
    if (!buf) { fprintf(stderr, "oom\n"); exit(1); }
    for (int u = 0; u < units; u++) {
        int n = 0;
        for (int d = -k; d <= k; d++) {
            int v = u + d;
            if (v < 0 || v >= units) continue;
            double f = fund10_[v] / 10.0;
            if (f > 0.0) buf[n++] = log(f);
        }
        if (n == 0) { fund_s_[u] = fund10_[u] / 10.0; continue; }
        for (int i = 1; i < n; i++) {          /* insertion sort, n <= 2k+1 */
            double x = buf[i];
            int j = i - 1;
            while (j >= 0 && buf[j] > x) { buf[j + 1] = buf[j]; j--; }
            buf[j + 1] = x;
        }
        fund_s_[u] = exp(buf[n / 2]);
    }
    free(buf);
}

/* Percentile of |amplitude| over the whole clip, used as the normalisation
 * anchor. The stock makem88 divides by the clip-wide PEAK, so one loud
 * transient crushes everything after it (measured: 11.6 dB low on a piano
 * clip whose attack is 10 dB above its body). A high percentile tracks
 * loudness the way a listener does. */
static int norm_peak(int pct)
{
    if (pct >= 100) {
        int mx = 1;
        for (int u = 0; u < units; u++)
            for (int g = 0; g < ngroups; g++)
                if (amp_[u][g] > mx) mx = amp_[u][g];
        return mx;
    }
    static int32_t hist[1 << 20];
    int n = 0;
    for (int u = 0; u < units; u++)
        for (int g = 0; g < ngroups; g++)
            if (amp_[u][g] > 0 && n < (int)(sizeof(hist) / sizeof(hist[0])))
                hist[n++] = amp_[u][g];
    if (n == 0) return 1;
    /* insertion-free: nth_element style via partial sort on a coarse count */
    int32_t hi = 0;
    for (int i = 0; i < n; i++) if (hist[i] > hi) hi = hist[i];
    static int32_t bucket[4097];
    memset(bucket, 0, sizeof(bucket));
    for (int i = 0; i < n; i++)
        bucket[(int)((double)hist[i] / ((double)hi + 1.0) * 4096.0)]++;
    long want = (long)n * pct / 100;
    long acc = 0;
    int b = 0;
    for (; b < 4096; b++) { acc += bucket[b]; if (acc >= want) break; }
    /* walk up to the exact value inside that bucket */
    int32_t thr = (int32_t)((double)b / 4096.0 * (double)hi);
    int32_t best = 1;
    for (int i = 0; i < n; i++)
        if (hist[i] <= thr && hist[i] > best) best = hist[i];
    return best;
}

int main(int argc, char **argv)
{
    const char *wav, *vgm;
    char *tmpdat = NULL;
    int prec = 60, keep = 0, volpct = 100, normpct = 95, smoothk = 0;
    int spread = -1;     /* -1 = auto: on when there are 4+ channels */
    int fold = 1;        /* one operator per harmonic */
    double gate_db = 40.0; /* silence operators below this (dB re norm) */
    int tldead = 6;      /* TL units of deadband against frame jitter */
    int pmax = 8;        /* max TL rise per frame when coming back from
                          * silence; 0 = unlimited */
    int hold = 0;        /* frames a partial must persist before sounding */
    double hyst = 0.0;   /* keep the old harmonic if it is within this many
                          * fundamentals of the best one; 0 = always nearest */
    long threads = 0;

    if (argc < 3) {
        fprintf(stderr,
                "usage: %s <in.wav> <out.vgm> [prec] [-j n] [-v vol%%]"
                " [--norm peak|p99|p95|p90] [--keep]\n", argv[0]);
        return 2;
    }
    wav = argv[1];
    vgm = argv[2];
    for (int i = 3; i < argc; i++) {
        if (!strcmp(argv[i], "-j") && i + 1 < argc) threads = atol(argv[++i]);
        else if (!strcmp(argv[i], "-v") && i + 1 < argc) volpct = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--norm") && i + 1 < argc) {
            const char *s = argv[++i];
            if (!strcmp(s, "peak")) normpct = 100;
            else if (!strcmp(s, "p99")) normpct = 99;
            else if (!strcmp(s, "p95")) normpct = 95;
            else if (!strcmp(s, "p90")) normpct = 90;
            else { fprintf(stderr, "bad --norm %s\n", s); return 2; }
        }
        else if (!strcmp(argv[i], "--smooth") && i + 1 < argc)
            smoothk = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--hyst") && i + 1 < argc)
            hyst = atof(argv[++i]);
        else if (!strcmp(argv[i], "--spread") && i + 1 < argc)
            spread = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--fold") && i + 1 < argc)
            fold = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--gate") && i + 1 < argc)
            gate_db = atof(argv[++i]);
        else if (!strcmp(argv[i], "--tldead") && i + 1 < argc)
            tldead = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--pmax") && i + 1 < argc)
            pmax = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--hold") && i + 1 < argc)
            hold = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--keep")) keep = 1;
        else prec = atoi(argv[i]);
    }
    if (volpct < 20 || volpct > 600) {
        fprintf(stderr, "volume must be 20..600\n");
        return 2;
    }

    /* --- A layer: WAV -> .dat, through wavesyn88's own entry point ------- */
    {
        char precs[16], jbuf[24];
        char *av[10];
        int n = 0;
        size_t k = strlen(vgm) + 5;
        tmpdat = malloc(k);
        if (!tmpdat) { fprintf(stderr, "oom\n"); return 1; }
        snprintf(tmpdat, k, "%s.dat", vgm);

        snprintf(precs, sizeof(precs), "%d", prec);
        av[n++] = "wavesyn88";
        av[n++] = (char *)wav;
        av[n++] = precs;
        av[n++] = "-o";
        av[n++] = tmpdat;
        if (threads > 0) {
            snprintf(jbuf, sizeof(jbuf), "%ld", threads);
            av[n++] = "-j";
            av[n++] = jbuf;
        }
        av[n] = NULL;
        if (wavesyn88_main(n, av) != 0) {
            fprintf(stderr, "wav2vgm: analysis (wavesyn88) failed\n");
            return 1;
        }
    }

    /* --- load the .dat, detecting the 4- or 8-group layout ---------------- */
    {
        FILE *f = fopen(tmpdat, "rb");
        if (!f) { perror(tmpdat); return 1; }
        size_t got = fread(raw, sizeof(int32_t), sizeof(raw) / sizeof(raw[0]), f);
        fclose(f);
        if (got == 0) { fprintf(stderr, "empty .dat\n"); return 1; }

        /* Unit layouts, both accepted:
         *   4 groups  16 ints (the original exe; scale at [13], prec at [15])
         *   N groups  2N+6 ints (this repo's patch; NGROUP at [2N+4],
         *             scale at [2N+2], fundamental at [2N+1])
         * The wide layout is self-describing, so try it first. */
        stride_ints = 0;
        for (int ng = 5; ng <= NG_MAX; ng++) {
            int st = 2 * ng + 6;
            long nu = (long)got / st;
            if (nu < 1 || (long)got % st) continue;
            const int32_t *t = raw + (nu - 1) * st;
            if (t[2 * ng + 4] == ng && t[2 * ng + 2] == 65536) {
                stride_ints = st; units = (int)nu; ngroups = ng;
                break;
            }
        }
        if (!stride_ints && got % 16 == 0) {
            long nu = (long)got / 16;
            if (raw[(nu - 1) * 16 + 13] == 65536) {
                stride_ints = 16; units = (int)nu; ngroups = 4;
            }
        }
        if (!stride_ints) {
            fprintf(stderr, "wav2vgm: cannot tell the .dat layout (%zu ints)\n", got);
            return 1;
        }
        int fbase = 2 * ngroups + 1;
        for (int u = 0; u < units; u++) {
            const int32_t *v = raw + (long)u * stride_ints;
            for (int g = 0; g < ngroups; g++) {
                amp_[u][g] = v[2 * g];
                f10_[u][g] = v[2 * g + 1];
            }
            fund10_[u] = v[fbase];       /* [9] for 4 groups, [17] for 8 */
        }
    }
    if (!keep) remove(tmpdat);
    if (units <= 0) { fprintf(stderr, "empty .dat\n"); return 1; }

    smooth_fund(smoothk);


    const int nchan = (ngroups + 1) / 2;      /* 4 groups -> 2, 8 groups -> 4 */
    /* Staggering MULT switches only helps when several of them land on the
     * same boundary. With 2 channels the boundary ratio is already 1.07x
     * against the source's 0.98x, and spreading just moves the breaks into
     * the frame; with 4 channels it is 1.64x and spreading brings it to 1.2x
     * while also improving shape. So: auto-on from 4 channels up. */
    if (spread < 0) spread = (nchan >= 4);
    const int max_vol = norm_peak(normpct);
    const int unit_samples = 44100 / prec;

    /* --- VGM header ------------------------------------------------------ */
    uint8_t hdr[0x100];
    memset(hdr, 0, sizeof(hdr));
    memcpy(hdr, "Vgm ", 4);
    {
        uint32_t ver = 0x171;      memcpy(hdr + 0x08, &ver, 4);
        uint32_t tot = (uint32_t)units * unit_samples;
        memcpy(hdr + 0x18, &tot, 4);
        uint32_t doff = 0x100 - 0x34;
        memcpy(hdr + 0x34, &doff, 4);
        uint32_t ymf = 14318180;   memcpy(hdr + 0x5C, &ymf, 4);
    }

    /* --- chip init ------------------------------------------------------- */
    wr(1, 0x05, 0x01);   /* OPL3 / "new" mode */
    wr(0, 0x01, 0x20);   /* waveform-select enable */
    wr(0, 0xBD, 0x00);   /* no tremolo/vibrato, no rhythm */
    for (int c = 0; c < nchan; c++)
        for (int k = 0; k < 2; k++) {
            int o = OP_OFF[c * 2 + k];
            wr(0, 0x20 + o, 0x21);   /* MULT=1, EGT=1 (hold at sustain) */
            wr(0, 0x40 + o, 0x3F);   /* TL=63 (silent until the first frame) */
            wr(0, 0x60 + o, 0xF0);   /* AR=15, DR=0 */
            wr(0, 0x80 + o, 0x0F);   /* SL=0, RR=15 */
            wr(0, 0xE0 + o, 0x00);   /* sine */
        }
    /* 0x31 = CNT(bit0, additive) | 0x30 = both output enables (bits 4,5).
     * Without 0x30 the channel is muted no matter what else is right. */
    for (int c = 0; c < nchan; c++) wr(0, 0xC0 + c, 0x31);

    /* --- register stream ------------------------------------------------- */
    int last_tl[NG_MAX], last_mu[NG_MAX], persist[NG_MAX];
    for (int g = 0; g < NG_MAX; g++) { last_tl[g] = -1; last_mu[g] = -1; persist[g] = 0; }
    int keyed_on = -1;

    for (int u = 0; u < units; u++) {
        /* Fundamental, field [9]/[17], in 0.1 Hz units. Fall back to the
         * lowest non-zero group frequency if it is absent. */
        double fund = fund_s_[u];
        if (fund <= 0.0) {
            for (int g = 0; g < ngroups; g++) {
                double fg = f10_[u][g] / 10.0;
                if (fg > 0.0 && (fund <= 0.0 || fg < fund)) fund = fg;
            }
        }

        int tl[NG_MAX], mu[NG_MAX], mu_claimed[NG_MAX], gate_low[NG_MAX];
        int held[NG_MAX];
        int voiced = 0;
        for (int g = 0; g < NG_MAX; g++) {
            mu_claimed[g] = 0; gate_low[g] = 0; held[g] = 0;
        }
        for (int g = 0; g < ngroups; g++) {
            double fg = f10_[u][g] / 10.0;

            /* harmonic index: nearest integer multiple of the fundamental.
             *
             * With --hyst r > 1 the previous frame's index is kept as long as
             * it is still within a factor r of being the best fit. Switching
             * MULT re-voices the operator, and the analysis flips 3.4 of them
             * per frame on speech (669 flips in 199 frames) purely from
             * estimation jitter -- audible as burbling, and it costs
             * spectral accuracy too because the new harmonic may be a worse
             * fit than the old one was. */
            int h = 1;
            if (fund > 0.0) {
                double best = 1e30;
                for (int k = 1; k < 16; k++) {
                    double e = fabs(fg - (double)k * fund);
                    if (e < best) { best = e; h = k; }
                }
                if (hyst > 0.0 && last_mu[g] > 0 && last_mu[g] != h) {
                    double eold = fabs(fg - (double)last_mu[g] * fund);
                    if (eold - best <= hyst * fund) h = last_mu[g];
                }
            }
            mu[g] = h;

            /* Fold duplicates.
             *
             * wavesyn88 computes each group's amplitude with a FRESH DFT of
             * the original window at the group's harmonic, so two groups that
             * land on the same harmonic get bit-identical amplitudes --
             * measured 664/664 and 2318/2318 pairs on the piano, exactly equal.
             * Driving both operators therefore doubles that harmonic, and
             * when one of the two groups wanders to another harmonic next
             * frame the level collapses again: a 6 dB step per duplicate
             * on/off, dozens of times per second. That is the "water" sound.
             *
             * So each harmonic is driven by exactly one operator. The chip
             * cannot do better anyway: two operators with the same MULT and
             * the same fnum are phase-locked, so they only ever sum coherently
             * and one operator with the summed level is identical.
             *
             * Groups past the first on a harmonic are parked at full
             * attenuation instead of being dropped, so `ngroups` stays the
             * same and the channel count does not change mid-clip. */
            if (fold) {
                int dup = 0;
                for (int k = 0; k < g; k++)
                    if (mu_claimed[k] == h && !gate_low[k] && !held[k]) {
                        dup = 1; break;
                    }
                if (dup) {
                    mu[g] = h;
                    tl[g] = 0x3F;
                    continue;
                }
                mu_claimed[g] = h;
            }

            /* makem88's TL curve: 0x402789..0x40282e */
            double rel = (double)amp_[u][g] / (double)max_vol;
            double vol = rel * C_65535;
            int v = (int)((double)volpct * vol / 100.0);
            if (v <= 0) v = 1;
            int x = (int)(log((double)v) / log(C_LOGSTEP) - C_TLVOL);
            if (x > 0x7f) x = 0x7f;
            if (x < 0x40) x = 0x40;
            tl[g] = 0x7f - x;         /* 0..63 attenuation */
            if (x > 0x40) voiced = 1;

            /* Silence gate.
             *
             * The chip's TL is 6 bits with 0.75 dB per step, so an operator
             * whose level is within ~40 dB of the clip's norm anchor keeps
             * crossing the audible threshold as the analysis re-estimates its
             * amplitude each frame. Every crossing is a 60 Hz on/off
             * modulation of that harmonic, which shows up as sidebands --
             * heard as "water". Counted on the piano: 38 floor crossings on
             * 2 channels, 152 on 4, 410 on 9, and the 9-channel version was
             * the one that sounded wrong.
             *
             * Holding near-floor partials at full attenuation costs nothing
             * audible (they are 40+ dB down) and removes the modulation
             * entirely. They are also excluded from harmonic claiming, so a
             * loud operator on the same harmonic still gets through. */
            if (gate_db > 0.0 && rel > 0.0
                && 20.0 * log10(rel) < -gate_db) {
                tl[g] = 0x3F;
                gate_low[g] = 1;
            }

            /* Bubble gate.
             *
             * On polyphonic or percussive material the extra groups are not
             * stable partials: measured on the piano, groups 5..8 sound for a
             * MEDIAN OF 1-2 FRAMES per appearance, 13/16 and 16/18 of their
             * runs lasting at most 2 frames. Each of those is a 40 dB jump
             * from silence to audible and back inside 33 ms -- a "pop".
             * Counted on the rendered VGM: 12 audible on/off transitions on
             * 2 channels, 57 on 4, 132 on 9.
             *
             * So a partial has to persist for `hold` consecutive frames
             * before it is allowed to sound, and it is muted again as soon as
             * it disappears. The first frame of the clip is exempt (that is
             * the real attack, and it must not be delayed).
             *
             * `pmax` separately caps how fast an operator may come back FROM
             * SILENCE, in TL units per frame (0.75 dB each). Only the
             * silence-to-audible edge is limited, so ordinary level changes
             * stay exact and note endings stay crisp; a 40 dB reappearance
             * becomes a 50 ms swell instead of a pop. */
            if (!gate_low[g]) persist[g]++;
            else persist[g] = 0;

            if (hold > 0 && keyed_on == 1 && persist[g] < hold) {
                tl[g] = 0x3F;
                held[g] = 1;
            }

            if (pmax > 0 && last_tl[g] >= 60 && keyed_on == 1
                && tl[g] < last_tl[g] - pmax) {
                tl[g] = last_tl[g] - pmax;
            }
        }

        if (!voiced) {
            /* Ramp every operator down to full attenuation across this frame,
             * then key off. Cutting TL straight to 63 at a frame boundary is
             * an instantaneous level step and reads as a click. */
            if (keyed_on == 1) {
                int from[NG_MAX];
                for (int g = 0; g < ngroups; g++)
                    from[g] = last_tl[g] < 0 ? 0x3F : last_tl[g];
                for (int s = 1; s <= SUBSTEPS; s++) {
                    for (int g = 0; g < ngroups; g++) {
                        int t = from[g] + (0x3F - from[g]) * s / SUBSTEPS;
                        if (t != last_tl[g]) {
                            wr(0, 0x40 + OP_OFF[g], t);
                            last_tl[g] = t;
                        }
                    }
                    waitn(unit_samples / SUBSTEPS);
                }
                waitn(unit_samples - (unit_samples / SUBSTEPS) * SUBSTEPS);
                for (int c = 0; c < nchan; c++) wr(0, 0xB0 + c, 0x00);
                keyed_on = 0;
            } else {
                waitn(unit_samples);
            }
            continue;
        }

        /* Frequency. Writing 0xB0 with bit 5 already set does not retrigger
         * (the envelope restarts on a 0->1 edge only), so this keeps every
         * operator on one shared fundamental without extra key-on events. */
        int fn_, bl_;
        fnum_block(fund, &fn_, &bl_);
        int fst_at[9];
        for (int c = 0; c < nchan; c++) {
            /* half-slot spacing across the whole frame: the frequency step is
             * inaudible for a few ms (it is a pitch change of the same
             * magnitude the analysis already makes every frame), so it can be
             * spread wider than the MULT switches. */
            if (keyed_on != 1 || nchan < 4) fst_at[c] = 1;
            else fst_at[c] = 1 + c * (SUBSTEPS / 2 - 1) / (nchan - 1);
        }
        if (keyed_on != 1)
            for (int c = 0; c < nchan; c++) {
                wr(0, 0xA0 + c, fn_ & 0xFF);
                wr(0, 0xB0 + c, 0x20 | ((bl_ & 7) << 2) | ((fn_ >> 8) & 3));
            }

        /* TL deadband.
         *
         * The analysis re-estimates each partial's amplitude from scratch every
         * frame, so the target TL jitters by a unit or two even on a steady
         * tone. Ramping to it every frame turns that jitter into a 60 Hz
         * amplitude modulation -- which is exactly the "water" texture: it is
         * too small to be a click and invisible to any long-term spectrum
         * metric, but the ear reads periodic level ripple as bubbling.
         *
         * Measured as the 60 Hz component of the 1 ms energy envelope,
         * relative to its DC term: source piano -3.3 dB, 2 ch 26.1 dB,
         * 4 ch 29.9 dB, 9 ch 37.3 dB. Holding the previous level while the
         * target is within `tldead` units removes the ripple; 0.75 dB per unit,
         * so a deadband of 2 is 1.5 dB, well below the level JND for a
         * partial that is itself 20+ dB down. */
        for (int g = 0; g < ngroups; g++) {
            if (last_tl[g] >= 0 && tl[g] > last_tl[g] - tldead
                                && tl[g] < last_tl[g] + tldead)
                tl[g] = last_tl[g];
        }

        /* Level + multiplier.
         *
         * TL is ramped across the frame instead of jumping once: the analysis
         * updates at 1/60 s and one TL step costs up to 34 dB, which is heard
         * as a click on every frame boundary. The ramp uses smoothstep so
         * consecutive frames join with zero slope.
         *
         * A MULT switch is a second, different discontinuity: an operator's
         * multiplier changes its frequency with the phase held continuous, so
         * there is no sample STEP, but the slope changes instantly. There are
         * 6.8 of them per frame on four channels (3.4 on two) and they all
         * land on the same sample, so the summed slope break is the loudest
         * thing at a frame boundary: HF energy there is 1.64x the intra-frame
         * level (source material is 0.98x, two channels 1.07x).
         *
         * The fix is to stagger them: the nth switching operator switches at
         * substep 1 + n*(SUBSTEPS/4-1)/(count-1), i.e. inside the first
         * quarter of the frame -- far enough from the boundary to matter, but
         * before the TL ramp gets steep. The frequency write is staggered the
         * same way across the first half of the frame, since a pitch step of
         * a few ms is inaudible. Each switch still breaks its own operator's
         * slope, but no sample carries more than one, and the boundary carries
         * none: the ratio goes 1.64x -> 0.86x on HAL 9000 and the shape metric
         * improves at the same time (0.665 -> 0.671). */
        {
            int sw_at[NG_MAX];
            int nsw = 0;
            for (int g = 0; g < ngroups; g++)
                if (mu[g] != last_mu[g] && last_mu[g] > 0 && keyed_on == 1) nsw++;

            int idx = 0;
            for (int g = 0; g < ngroups; g++) {
                int changed = (mu[g] != last_mu[g]);
                sw_at[g] = -1;
                if (changed && last_mu[g] > 0 && keyed_on == 1 && spread) {
                    /* spaced over the first quarter of the frame: away from
                     * the boundary, but before the TL ramp is steep */
                    sw_at[g] = 1 + (int)((double)idx * (double)(SUBSTEPS / 4 - 1)
                                          / (double)(nsw > 1 ? nsw - 1 : 1));
                    if (sw_at[g] < 1) sw_at[g] = 1;
                    if (sw_at[g] >= SUBSTEPS) sw_at[g] = SUBSTEPS - 1;
                    idx++;
                } else if (changed) {
                    wr(0, 0x20 + OP_OFF[g], 0x20 | mult_index(mu[g]));
                    last_mu[g] = mu[g];
                }
            }

            int from[NG_MAX];
            for (int g = 0; g < ngroups; g++)
                from[g] = last_tl[g] < 0 ? 0x3F : last_tl[g];

            for (int s = 1; s <= SUBSTEPS; s++) {
                for (int g = 0; g < ngroups; g++) {
                    int t = from[g] + (int)((double)(tl[g] - from[g])
                            * RAMP((double)s / (double)SUBSTEPS) + 0.5);
                    if (t != last_tl[g]) {
                        wr(0, 0x40 + OP_OFF[g], t);
                        last_tl[g] = t;
                    }
                    if (sw_at[g] == s) {
                        wr(0, 0x20 + OP_OFF[g], 0x20 | mult_index(mu[g]));
                        last_mu[g] = mu[g];
                    }
                }
                for (int c = 0; c < nchan; c++) {
                    if (fst_at[c] == s) {
                        wr(0, 0xA0 + c, fn_ & 0xFF);
                        wr(0, 0xB0 + c, 0x20 | ((bl_ & 7) << 2) | ((fn_ >> 8) & 3));
                    }
                }
                waitn(unit_samples / SUBSTEPS);
            }
            waitn(unit_samples - (unit_samples / SUBSTEPS) * SUBSTEPS);
        }
        keyed_on = 1;
    }

    put(0x66);   /* end of sound data */

    {
        uint32_t eof = (uint32_t)olen;
        memcpy(hdr + 0x04, &eof, 4);
    }

    {
        FILE *f = fopen(vgm, "wb");
        if (!f) { perror(vgm); return 1; }
        fwrite(hdr, 1, sizeof(hdr), f);
        fwrite(obuf, 1, olen, f);
        fclose(f);
    }

    fprintf(stderr, "%s: %d units (1/%d s each), %.2f s, %d groups, %d ch, "
                    "norm %d, %zu bytes\n",
            vgm, units, prec, (double)units / prec, ngroups, nchan,
            max_vol, olen + sizeof(hdr));
    free(obuf);
    return 0;
}
