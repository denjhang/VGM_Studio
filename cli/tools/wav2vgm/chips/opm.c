/* chips/opm.c -- YM2151 (OPM). Additive mode: CON = 7.
 *
 * OPM has eight channels of four operators. In connection 7 the four
 * operators do not modulate each other -- they are all carriers -- so the
 * channel simply sums them, which is exactly what the analysis produces: four
 * sinusoids sharing one fundamental, i.e. one harmonic series.
 *
 * Register map (libvgm/emu/cores/ym2151.c, `write()` switch):
 *   0x20 + ch         PAN(bits 7-6) | FB(bits 5-3) | CON(bits 2-0)
 *   0x28 + ch         KC   (octave bits 6-4, note index bits 3-0)
 *   0x30 + ch         KF   (bits 5-0 are the fraction, written as kf<<2)
 *   0x40 + op*8 + ch  DT1(bits 6-4) | MUL(bits 3-0)
 *   0x60 + op*8 + ch  TL, 7 bit
 *   0x80 + op*8 + ch  KS(bits 7-6) | AR(bits 4-0)
 *   0xA0 + op*8 + ch  AM(bits 7) | D1R(bits 4-0)
 *   0xC0 + op*8 + ch  DT2(bits 7-6) | D2R(bits 4-0)
 *   0xE0 + op*8 + ch  SL(bits 7-4) | RR(bits 3-0)
 *   0x08              key on/off: slot mask bits 6..3 (C2,M2,C1,M1), ch bits 2-0
 *
 * Pitch is KC+KF, not fnum/block. The chip's own phase-increment ROM
 * (phaseinc_rom[768] in libvgm, copied verbatim into opm_phaseinc.h) is the
 * ground truth:
 *
 *   semis = kc - (kc >> 2)                    0..95, one step = one semitone
 *   kf    = 0..63, one step = 1/64 semitone
 *   f     = MUL * ROM[(semis%12)*64 + kf] * clock / 2^26 * 2^(semis/12 - 2)
 *
 * Verified against vgm2wav by .work/opt/calib.py (see docs/WAV-TO-OPC.md).
 */
#include <math.h>
#include <stdio.h>

#include "../wav2vgm.h"
#include "opm_phaseinc.h"

static int g_nchan;

static void w(int reg, int val) { vgm_write(0x54, reg, val); }

static int mult_field(int h)
{
    if (h < 1) h = 1;
    if (h > 15) h = 15;
    return h;                  /* OPM MUL 1..15 is exact; 0 would mean 0.5x */
}

static void opm_init(int nchan)
{
    g_nchan = nchan;
    w(0x01, 0x02);         /* LFO reset */
    w(0x01, 0x00);
    w(0x0F, 0x00);         /* no noise */
    /* PAN both sides, CON=7 (four carriers), no feedback */
    for (int c = 0; c < nchan; c++) w(0x20 + c, 0xC0 | 0x07);
    for (int c = 0; c < nchan; c++)
        for (int op = 0; op < 4; op++) {
            int r = op * 8 + c;
            w(0x40 + r, 0x01);    /* MUL=1, no detune */
            w(0x60 + r, 0x7F);    /* silent until the first frame */
            w(0x80 + r, 0x1F);    /* AR=31, no key scaling */
            w(0xA0 + r, 0x00);    /* D1R=0 */
            w(0xC0 + r, 0x00);    /* D2R=0, no DT2 */
            w(0xE0 + r, 0x0F);    /* SL=0, RR=15 */
        }
}

/* KC/KF for hz.
 *
 * KC is not "octave<<4 | semitone": the low nibble has four unused codes, and
 * the chip's own semitone index is  n = kc - (kc >> 2)  (0..95). The phase
 * increment ROM is indexed by that same n, so the frequency is
 *
 *   f = ROM[(n % 12) * 64 + kf] * clock / 2^26 * 2^(n / 12 - 2)
 *
 * Enumerating all 128 KC values and 64 KF values is 8k candidates, which is
 * cheap next to one frame of analysis, and it keeps the mapping honest: the
 * ROM is the chip's real equal-temperament curve and is not exactly
 * 2^(n/12), so inverting it analytically would drift by a cent or two. */
#define OPM_OCT_BIAS 2

static double opm_hz(int kc, int kf)
{
    int n = kc - (kc >> 2);
    int oct = n / 12;
    double base = (double)OPM_PHASEINC_ROM[(n % 12) * 64 + kf];
    return base * (double)CHIP_OPM.clock / 67108864.0
           * pow(2.0, (double)(oct - OPM_OCT_BIAS));
}

static void opm_pitch(int ch, double hz)
{
    int kc = 0, kf = 0;
    if (hz > 0.0) {
        double best = 1e30;
        for (int c = 0; c < 128; c++) {
            if (opm_hz(c, 0) > hz * 1.03) break;   /* monotone in kc */
            for (int f = 0; f < 64; f++) {
                double e = fabs(opm_hz(c, f) - hz);
                if (e < best) { best = e; kc = c; kf = f; }
            }
        }
    }
    w(0x28 + ch, kc & 0x7F);
    w(0x30 + ch, (kf & 0x3F) << 2);
}

/* Keying a channel in OPM is one register per CHANNEL, with the four slots
 * enabled by bits 3..6. Bit 0..2 are the channel number. */
static void opm_key(int on, int nchan)
{
    for (int c = 0; c < nchan; c++) w(0x08, (on ? 0x78 : 0x00) | (c & 7));
}

static void opm_mult(int slot, int h)
{
    w(0x40 + (slot % 4) * 8 + slot / 4, 0x00 | mult_field(h));
}

/* 7-bit TL, 0.75 dB per step -- the same step OPL3 uses, so one attenuation
 * number means the same thing on both, and the 7-bit field reaches 95 dB. */
static void opm_tl(int slot, int att)
{
    /* Identity: the core speaks this chip's 0..127 range (Chip.silent), so the
     * ramp already lands on 0x7F by itself. Collapsing >=63 to 0x7F here would
     * make the top half of every fade invisible to the chip and then step the
     * last frame 65 units at once -- the click this is meant to remove. */
    if (att > 0x7F) att = 0x7F;
    w(0x60 + (slot % 4) * 8 + slot / 4, att);
}

const Chip CHIP_OPM = {
    "OPM (YM2151)", 0x54, 0x30, 3579545,
    32, 4,
    opm_init, opm_pitch, opm_key, opm_mult, opm_tl, mult_field,
    7, 0x7F, 0, 30
};
