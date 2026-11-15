/* wav2vgm.c -- WAV -> OPL3 VGM in one process, one command.
 *
 *   wav2vgm.exe <in.wav> <out.vgm> [prec 15|20|30|60] [-j n] [--keep]
 *
 * The analysis half is wavesyn88.c (the M88 "A layer", the reverse-engineered
 * wave_MML_M88 WAV->.dat converter, byte-identical to the original exe). Its
 * `main` is renamed at build time; we call it directly and it drops a .dat.
 * The output half below turns that .dat into OPL3 register writes -- see the
 * comment block above `emit_frame`.
 *
 * Build (msys2 gcc; -ffp-contract=off is mandatory for wavesyn88 to stay
 * byte-identical):
 *
 *   gcc -O2 -ffp-contract=off -c wavesyn88.c -Dmain=wavesyn88_main -o wavesyn88.o
 *   gcc -O2 -ffp-contract=off -o wav2vgm.exe wav2vgm.c wavesyn88.o -lm -lpthread
 *
 * Why two OPL3 channels are enough for speech
 * -------------------------------------------
 * wavesyn88 extracts ONE sinusoid per group (four groups), not a partial
 * stack, and then the B layer snaps those four frequencies onto integer
 * harmonics of a single fundamental (field [9] of each .dat unit). So the
 * four resulting sines already form one harmonic series -- they read as one
 * timbre, not four voices. Two OPL3 channels in additive mode give exactly
 * four independent operators, i.e. four sines, with MULT carrying the
 * harmonic index and TL carrying the level.
 */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int wavesyn88_main(int argc, char **argv);

#define MAX_UNITS 40000
#define UNIT_BYTES 64

/* Total-level ramp resolution. The analysis updates once per frame, so a
 * straight TL jump at a frame boundary is an instantaneous level step --
 * up to 46 units (34 dB) in this material, heard as a click. Splitting the
 * frame into this many sub-steps caps each write at ~3 units. Higher costs
 * VGM bytes only (32 doubles the file vs 16 and measures no cleaner). */
#define SUBSTEPS 32

/* ---- constants lifted from makem88.c (the B layer's own numbers) -------- */
static const double C_LOGSTEP = 1.0901844923851001; /* 0x4209b0 */
static const double C_TLVOL   = 0.44;               /* 0x4209a8 */
static const double C_65535   = 65535.0;

/* OPL3 operator offsets for the two channels we use: channel 0 = ops 0x00 /
 * 0x03, channel 1 = ops 0x01 / 0x04. Register base + offset, same as always. */
static const int OP_OFF[4] = {0x00, 0x03, 0x01, 0x04};

/* harmonic index 1..15 -> MULT register field. The table has no 11/13/14, so
 * those snap to 10/12/14 (which is itself 12/12/15 -- see MULTTAB below). */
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
 * resolution, same rule the WAV2VGM side uses. */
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

static int w[MAX_UNITS][16];
static int units;

int main(int argc, char **argv)
{
    const char *wav, *vgm;
    char *tmpdat = NULL;
    int prec = 60, keep = 0, volpct = 100;
    long threads = 0;

    if (argc < 3) {
        fprintf(stderr,
                "usage: %s <in.wav> <out.vgm> [prec 15|20|30|60] [-j n]"
                " [-v vol%%] [--keep]\n", argv[0]);
        return 2;
    }
    wav = argv[1];
    vgm = argv[2];
    for (int i = 3; i < argc; i++) {
        if (!strcmp(argv[i], "-j") && i + 1 < argc) threads = atol(argv[++i]);
        else if (!strcmp(argv[i], "-v") && i + 1 < argc) volpct = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--keep")) keep = 1;
        else prec = atoi(argv[i]);
    }
    if (volpct < 20 || volpct > 200) {
        fprintf(stderr, "volume must be 20..200\n");
        return 2;
    }

    /* --- A layer: WAV -> .dat, through wavesyn88's own entry point ------- */
    {
        char precs[16], jbuf[24];
        char *av[10];
        int n = 0;
        /* The .dat always lands next to the output; it is only kept on --keep. */
        {
            size_t k = strlen(vgm) + 5;
            tmpdat = malloc(k);
            if (!tmpdat) { fprintf(stderr, "oom\n"); return 1; }
            snprintf(tmpdat, k, "%s.dat", vgm);
        }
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

    /* --- load the .dat --------------------------------------------------- */
    {
        FILE *f = fopen(tmpdat, "rb");
        if (!f) { perror(tmpdat); return 1; }
        units = (int)fread(w, UNIT_BYTES, MAX_UNITS, f);
        fclose(f);
    }
    if (!keep) remove(tmpdat);
    if (units <= 0) { fprintf(stderr, "empty .dat\n"); return 1; }

    /* max_vol normalises the volume words exactly as makem88 does. */
    int max_vol = 1;
    for (int u = 0; u < units; u++)
        for (int g = 0; g < 4; g++)
            if (w[u][2 * g] > max_vol) max_vol = w[u][2 * g];

    /* Each unit is 1/prec of a second. leads that many 44.1 kHz samples. */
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
    for (int c = 0; c < 2; c++)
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
    for (int c = 0; c < 2; c++) wr(0, 0xC0 + c, 0x31);

    /* --- register stream ------------------------------------------------- */
    int last_tl[4]  = {-1, -1, -1, -1};
    int last_mu[4]  = {-1, -1, -1, -1};
    int keyed_on    = -1;

    for (int u = 0; u < units; u++) {
        /* Fundamental. field [9] is what the B layer calls the fundamental
         * (0x403313 -> 0x4bc6ec); it is in 0.1 Hz units. Fall back to the
         * lowest non-zero group frequency if it is absent. */
        double fund = w[u][9] / 10.0;
        if (fund <= 0.0) {
            for (int g = 0; g < 4; g++) {
                double fg = w[u][2 * g + 1] / 10.0;
                if (fg > 0.0 && (fund <= 0.0 || fg < fund)) fund = fg;
            }
        }

        int tl[4], mu[4], voiced = 0;
        for (int g = 0; g < 4; g++) {
            double fg = w[u][2 * g + 1] / 10.0;

            /* harmonic index: nearest integer multiple of the fundamental */
            int h = 1;
            if (fund > 0.0) {
                double best = 1e30;
                for (int k = 1; k < 16; k++) {
                    double e = fabs(fg - (double)k * fund);
                    if (e < best) { best = e; h = k; }
                }
            }
            mu[g] = h;

            /* makem88's TL curve: 0x402789..0x40282e */
            double vol = (double)w[u][2 * g] * C_65535 / (double)max_vol;
            int v = (int)((double)volpct * vol / 100.0);
            if (v <= 0) v = 1;
            int x = (int)(log((double)v) / log(C_LOGSTEP) - C_TLVOL);
            if (x > 0x7f) x = 0x7f;
            if (x < 0x40) x = 0x40;
            tl[g] = 0x7f - x;         /* 0..63 attenuation */
            if (x > 0x40) voiced = 1;
        }

        if (!voiced) {
            /* Ramp every operator down to full attenuation across this frame,
             * then key off. Cutting TL straight to 63 at a frame boundary is
             * an instantaneous level step and reads as a click. */
            if (keyed_on == 1) {
                int from[4];
                for (int g = 0; g < 4; g++) from[g] = last_tl[g] < 0 ? 0x3F : last_tl[g];
                for (int s = 1; s <= SUBSTEPS; s++) {
                    for (int g = 0; g < 4; g++) {
                        int t = from[g] + (0x3F - from[g]) * s / SUBSTEPS;
                        if (t != last_tl[g]) { wr(0, 0x40 + OP_OFF[g], t); last_tl[g] = t; }
                    }
                    waitn(unit_samples / SUBSTEPS);
                }
                waitn(unit_samples - (unit_samples / SUBSTEPS) * SUBSTEPS);
                wr(0, 0xB0, 0x00);
                wr(0, 0xB1, 0x00);
                keyed_on = 0;
            } else {
                waitn(unit_samples);
            }
            continue;
        }

        int fn_, bl_;
        fnum_block(fund, &fn_, &bl_);

        /* Multipliers are phase-continuous, so they can switch in place. */
        for (int g = 0; g < 4; g++) {
            if (mu[g] != last_mu[g]) {
                wr(0, 0x20 + OP_OFF[g], 0x20 | mult_index(mu[g]));
                last_mu[g] = mu[g];
            }
        }
        /* ...then frequency + key-on. Writing this every frame keeps the two
         * channels phase-locked to the same fundamental. */
        for (int c = 0; c < 2; c++) {
            wr(0, 0xA0 + c, fn_ & 0xFF);
            wr(0, 0xB0 + c, 0x20 | ((bl_ & 7) << 2) | ((fn_ >> 8) & 3));
        }
        keyed_on = 1;

        /* Total level is ramped across the frame instead of jumping once.
         * The analysis runs at 60 Hz and a TL step of 20 costs ~15 dB, which
         * is heard as a click on every frame boundary; spreading the same
         * delta over SUBSTEPS register writes makes each one <= 3 units. */
        {
            int from[4];
            for (int g = 0; g < 4; g++) from[g] = last_tl[g] < 0 ? 0x3F : last_tl[g];
            for (int s = 1; s <= SUBSTEPS; s++) {
                for (int g = 0; g < 4; g++) {
                    int t = from[g] + (tl[g] - from[g]) * s / SUBSTEPS;
                    if (t != last_tl[g]) { wr(0, 0x40 + OP_OFF[g], t); last_tl[g] = t; }
                }
                waitn(unit_samples / SUBSTEPS);
            }
            waitn(unit_samples - (unit_samples / SUBSTEPS) * SUBSTEPS);
        }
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

    fprintf(stderr, "%s: %d units (1/%d s each), %.2f s, %zu bytes\n",
            vgm, units, prec, (double)units / prec, olen + sizeof(hdr));
    free(obuf);
    return 0;
}
