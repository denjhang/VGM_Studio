/* core.c -- the frame loop. Chip-agnostic: it decides WHAT to play each frame
 * (which harmonic, how loud), and the Chip backend decides HOW to write it.
 *
 * Everything here is the same reasoning that produced the OPL3 version, and
 * the measurements behind each guard are in docs/WAV-TO-OPL.md §4 / §6. In
 * short, the analysis is a per-frame snapshot taken 60 times a second, and
 * playing those snapshots literally produces four separate artefacts:
 *
 *   1. TL jumps          up to 34 dB at a frame boundary -> a click per frame
 *                        -> ramp TL across 32 sub-steps with smoothstep
 *   2. harmonic flips     3.4 MULT switches per frame from estimation jitter
 *                        -> all land on the same sample, a summed slope break
 *                        -> stagger them inside the frame
 *   3. duplicate harmonics two groups snapping to the same integer get
 *                        BIT-IDENTICAL amplitudes (independent DFTs of the
 *                        same window at the same frequency), so driving both
 *                        doubles that harmonic and collapses when one wanders
 *                        -> one operator per harmonic (--fold)
 *   4. floor chatter      partials hovering at the silence threshold switch
 *                        on/off 60 times a second -> --gate / --tldead
 *   5. one-frame partials  groups 5+ live a median of 1-2 frames and jump
 *                        40 dB each time -> --pmax caps the rise from silence
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "wav2vgm.h"

/* Levels are in TL units of 0.75 dB, which is the same unit on all three
 * chips, so gate / hold / deadband / pmax need no per-chip scaling. The only
 * per-chip thing is where "off" lives: makem88's curve stops at 63 (47 dB) and
 * that IS the bottom of OPL3's 6-bit field, while OPM/OPN's 7-bit field can
 * reach 127 (95 dB). Chip.silent carries the target's value and the ramp works
 * in that domain. */

/* ---- constants lifted from makem88.c (the M88 B layer's own numbers) ---- */
static const double C_LOGSTEP = 1.0901844923851001; /* 0x4209b0 */
static const double C_TLVOL   = 0.44;               /* 0x4209a8 */
static const double C_65535   = 65535.0;

static double fund_s_[MAX_UNITS];

/* Median filter the fundamental over +/-k frames, on a log scale.
 *
 * The analysis picks each frame's fundamental in isolation and the partial
 * frequencies it starts from jitter by ~150 cents between frames, so the
 * winner swings wildly: measured 840 cents median jump, 3.4 MULT changes per
 * frame on speech. Every MULT change is a timbre change, and at 60 Hz that is
 * audible burbling. A median over log(f) removes the outliers without
 * smearing a genuine glide. */
static void smooth_fund(int k)
{
    for (int u = 0; u < A.units; u++) fund_s_[u] = A.fund10[u] / 10.0;
    if (k <= 0) return;

    double *buf = malloc(sizeof(double) * (size_t)(2 * k + 1));
    if (!buf) { fprintf(stderr, "oom\n"); exit(1); }
    for (int u = 0; u < A.units; u++) {
        int n = 0;
        for (int d = -k; d <= k; d++) {
            int v = u + d;
            if (v < 0 || v >= A.units) continue;
            double f = A.fund10[v] / 10.0;
            if (f > 0.0) buf[n++] = log(f);
        }
        if (n == 0) { fund_s_[u] = A.fund10[u] / 10.0; continue; }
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

/* Percentile of |amplitude| over the whole clip, the normalisation anchor.
 * The stock makem88 divides by the clip-wide PEAK, so one loud transient
 * crushes everything after it (measured: 11.6 dB low on a piano clip whose
 * attack is 10 dB above its body). A high percentile tracks loudness the way
 * a listener does. */
static int norm_peak(int pct)
{
    int ng = A.ngroups;
    if (pct >= 100) {
        int mx = 1;
        for (int u = 0; u < A.units; u++)
            for (int g = 0; g < ng; g++)
                if (A.amp[u][g] > mx) mx = A.amp[u][g];
        return mx;
    }
    static int32_t hist[1 << 20];
    int n = 0;
    for (int u = 0; u < A.units; u++)
        for (int g = 0; g < ng; g++)
            if (A.amp[u][g] > 0 && n < (int)(sizeof(hist) / sizeof(hist[0])))
                hist[n++] = A.amp[u][g];
    if (n == 0) return 1;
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
    int32_t thr = (int32_t)((double)b / 4096.0 * (double)hi);
    int32_t best = 1;
    for (int i = 0; i < n; i++)
        if (hist[i] <= thr && hist[i] > best) best = hist[i];
    return best;
}

int convert(const Chip *chip, int ngroups, const Opts *o, const char *out)
{
    const int units = A.units;
    const int cap = chip->cap < NG_MAX ? chip->cap : NG_MAX;
    if (ngroups > cap) {
        fprintf(stderr, "wav2vgm: %s has %d carrier operators, %d groups asked\n",
                chip->name, cap, ngroups);
        return 1;
    }
    if (ngroups < 1) return 1;

    smooth_fund(o->smoothk);

    const int ops = chip->ops_per_ch;
    const int nchan = (ngroups + ops - 1) / ops;
    /* Staggering MULT switches only helps when several land on the same
     * boundary. With 2 channels the boundary ratio is already 1.07x against
     * the source's 0.98x, and spreading just moves the breaks into the frame;
     * with 4 channels it is 1.64x and spreading brings it to 0.86x while also
     * improving shape. So: auto-on from 4 channels up. */
    const int spread = (o->spread < 0) ? (nchan >= 4) : o->spread;
    const int max_vol = norm_peak(o->normpct);
    const int unit_samples = 44100 / o->prec;

    chip->init(nchan);

    /* "Off", in this chip's own register units. Converting here (once, before
     * the ramp) instead of inside tl() is what keeps fades continuous: the
     * ramp below interpolates between last_tl and the target in the domain the
     * writes land in, so no operator can jump more than sil/SUBSTEPS at a time.
     * Translating 63 -> 0x7F at write time would instead leave a 1-unit ramp
     * step hiding a 49 dB register jump -- measured on HAL 9000 as 392 writes
     * of >=20 units, 65 at a time, one per partial that drops out. */
    const int sil = chip->silent > 0x7F ? 0x7F : chip->silent;

    int last_tl[NG_MAX], last_field[NG_MAX], persist[NG_MAX];
    for (int g = 0; g < NG_MAX; g++) {
        last_tl[g] = -1; last_field[g] = -1; persist[g] = 0;
    }
    int keyed_on = -1;

    for (int u = 0; u < units; u++) {
        /* Fundamental, field [9]/[2N+1], in 0.1 Hz units. Fall back to the
         * lowest non-zero group frequency if it is absent. */
        double fund = fund_s_[u];
        if (fund <= 0.0) {
            for (int g = 0; g < ngroups; g++) {
                double fg = A.f10[u][g] / 10.0;
                if (fg > 0.0 && (fund <= 0.0 || fg < fund)) fund = fg;
            }
        }

        int tl[NG_MAX], h[NG_MAX], claimed[NG_MAX], gate_low[NG_MAX], held[NG_MAX];
        int voiced = 0;
        for (int g = 0; g < NG_MAX; g++) {
            claimed[g] = 0; gate_low[g] = 0; held[g] = 0;
        }
        for (int g = 0; g < ngroups; g++) {
            double fg = A.f10[u][g] / 10.0;

            /* harmonic index: nearest integer multiple of the fundamental */
            int hi = 1;
            if (fund > 0.0) {
                double best = 1e30;
                for (int k = 1; k < 16; k++) {
                    double e = fabs(fg - (double)k * fund);
                    if (e < best) { best = e; hi = k; }
                }
            }
            h[g] = hi;

            /* one operator per harmonic -- see the header, item 3 */
            if (o->fold) {
                int dup = 0;
                for (int k = 0; k < g; k++)
                    if (claimed[k] == hi && !gate_low[k] && !held[k]) { dup = 1; break; }
                if (dup) { h[g] = hi; tl[g] = sil; continue; }
                claimed[g] = hi;
            }

            /* makem88's TL curve: 0x402789..0x40282e */
            double rel = (double)A.amp[u][g] / (double)max_vol;
            double vol = rel * C_65535;
            int v = (int)((double)o->volpct * vol / 100.0);
            if (v <= 0) v = 1;
            /* makem88's TL curve (0x402789..0x40282e): x is the level in
             * 0.75 dB steps above the 47 dB floor, and the register's
             * attenuation is the complement of it. */
            int x = (int)(log((double)v) / log(C_LOGSTEP) - C_TLVOL);
            if (x > 0x7f) x = 0x7f;
            if (x < 0x40) x = 0x40;
            /* The curve's 0x7f - x is 0..63, and 63 is its floor: the level is
             * below 47 dB, i.e. this partial should not sound. On OPL3 63 is
             * already full attenuation; on the 7-bit chips it is only 47 dB
             * down, so hand the ramp the chip's real "off" instead. */
            int att = 0x7f - x;
            tl[g] = (att >= 0x3F) ? sil : att;
            if (x > 0x40) voiced = 1;

            /* silence gate: see the header, item 4. Holding near-floor partials
             * at full attenuation costs nothing audible (40+ dB down) and
             * removes the 60 Hz on/off modulation entirely. They are also
             * excluded from harmonic claiming, so a loud operator on the same
             * harmonic still gets through. */
            if (o->gate_db > 0.0 && rel > 0.0 && 20.0 * log10(rel) < -o->gate_db) {
                tl[g] = sil;
                gate_low[g] = 1;
            }

            if (!gate_low[g]) persist[g]++;
            else persist[g] = 0;

            if (o->hold > 0 && keyed_on == 1 && persist[g] < o->hold) {
                tl[g] = sil;
                held[g] = 1;
            }

            /* Bubble gate, part two: cap how fast an operator may come back
             * FROM SILENCE. Only rises are limited, so ordinary level changes
             * stay exact and note endings stay crisp.
             *
             * The limiter works in 0.75 dB units, so it only has to act where
             * a step can be heard. On OPL3 that is everywhere below 63, since
             * 63 IS the field's bottom (47 dB under full scale). On OPM/OPN
             * "off" is 127 (95 dB) and the bottom 48 dB of that range is
             * inaudible, so an operator at rest jumps straight to the audible
             * edge (63) in one write and only the remaining rise is ramped.
             * Rate-limiting the inaudible part too would push every attack out
             * by 8 frames (130 ms) -- measured as a 2.6 shape-point loss on
             * speech -- for a move nobody can hear. */
            if (o->pmax > 0 && keyed_on == 1) {
                if (sil > 63 && last_tl[g] >= sil - 3) {
                    int cap = 63 - o->pmax;
                    if (tl[g] < cap) tl[g] = cap;
                } else if (last_tl[g] >= sil - 3
                           && tl[g] < last_tl[g] - o->pmax) {
                    tl[g] = last_tl[g] - o->pmax;
                }
            }
        }

        if (!voiced) {
            /* Ramp every operator down to full attenuation across this frame,
             * then key off. Cutting level straight at a boundary is an
             * instantaneous step and reads as a click. */
            if (keyed_on == 1) {
                int from[NG_MAX];
                for (int g = 0; g < ngroups; g++)
                    from[g] = last_tl[g] < 0 ? sil : last_tl[g];
                for (int s = 1; s <= SUBSTEPS; s++) {
                    for (int g = 0; g < ngroups; g++) {
                        int t = from[g] + (sil - from[g]) * s / SUBSTEPS;
                        if (t != last_tl[g]) {
                            chip->tl(g, t);
                            last_tl[g] = t;
                        }
                    }
                    vgm_wait(unit_samples / SUBSTEPS);
                }
                vgm_wait(unit_samples - (unit_samples / SUBSTEPS) * SUBSTEPS);
                chip->key(0, nchan);
                keyed_on = 0;
            } else {
                vgm_wait(unit_samples);
            }
            continue;
        }

        /* TL deadband: the analysis re-estimates each partial's amplitude from
         * scratch every frame, so the target jitters by a unit or two even on
         * a steady tone, and ramping to it turns that jitter into a 60 Hz
         * amplitude modulation -- the "water" texture. 0.75 dB per unit, so a
         * deadband of 6 is 4.5 dB. */
        for (int g = 0; g < ngroups; g++) {
            if (last_tl[g] >= 0 && tl[g] > last_tl[g] - o->tldead
                                && tl[g] < last_tl[g] + o->tldead)
                tl[g] = last_tl[g];
        }

        /* Frequency, staggered across the first half of the frame on 4+
         * channels: the step is inaudible for a few ms (it is a pitch change
         * of the same magnitude the analysis already makes every frame). */
        int fst_at[NG_MAX];
        for (int c = 0; c < nchan; c++) {
            if (keyed_on != 1 || nchan < 4) fst_at[c] = 1;
            else fst_at[c] = 1 + c * (SUBSTEPS / 2 - 1) / (nchan - 1);
        }
        if (keyed_on != 1) {
            for (int c = 0; c < nchan; c++) chip->pitch(c, fund);
            chip->key(1, nchan);
        }

        /* MULT switches, staggered inside the first quarter of the frame:
         * far enough from the boundary to matter, before the TL ramp is
         * steep. Each switch still breaks its own operator's slope, but no
         * sample carries more than one. */
        int sw_at[NG_MAX];
        int nsw = 0;
        for (int g = 0; g < ngroups; g++)
            if (chip->mult_val(h[g]) != last_field[g] && last_field[g] > 0
                && keyed_on == 1) nsw++;

        int idx = 0;
        for (int g = 0; g < ngroups; g++) {
            int field = chip->mult_val(h[g]);
            int changed = (field != last_field[g]);
            sw_at[g] = -1;
            if (changed && last_field[g] > 0 && keyed_on == 1 && spread) {
                sw_at[g] = 1 + (int)((double)idx * (double)(SUBSTEPS / 4 - 1)
                                      / (double)(nsw > 1 ? nsw - 1 : 1));
                if (sw_at[g] < 1) sw_at[g] = 1;
                if (sw_at[g] >= SUBSTEPS) sw_at[g] = SUBSTEPS - 1;
                idx++;
            } else if (changed) {
                chip->mult(g, h[g]);
                last_field[g] = field;
            }
        }

        int from[NG_MAX];
        for (int g = 0; g < ngroups; g++)
            from[g] = last_tl[g] < 0 ? sil : last_tl[g];

        for (int s = 1; s <= SUBSTEPS; s++) {
            for (int g = 0; g < ngroups; g++) {
                int t = from[g] + (int)((double)(tl[g] - from[g])
                        * RAMP((double)s / (double)SUBSTEPS) + 0.5);
                if (t != last_tl[g]) {
                    chip->tl(g, t);
                    last_tl[g] = t;
                }
                if (sw_at[g] == s) {
                    chip->mult(g, h[g]);
                    last_field[g] = chip->mult_val(h[g]);
                }
            }
            for (int c = 0; c < nchan; c++)
                if (fst_at[c] == s) chip->pitch(c, fund);
            vgm_wait(unit_samples / SUBSTEPS);
        }
        vgm_wait(unit_samples - (unit_samples / SUBSTEPS) * SUBSTEPS);
        keyed_on = 1;
    }

    return vgm_save(out, chip->clk_ofs, chip->clock,
                    (uint32_t)units * unit_samples);
}
