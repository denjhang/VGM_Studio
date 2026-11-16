/* chips/opn.c -- YM2203 (OPN). Additive mode: ALG = 7.
 *
 * Three channels of four operators. Algorithm 7 (register 0xB0 + ch, bits 2-0)
 * connects all four operators straight to the channel output, so like OPM the
 * channel just sums them -- a harmonic series with one shared pitch, which is
 * exactly what the analysis emits.
 *
 * Register map (libvgm/emu/cores/fmopn.c, OPNWriteReg / OPNWriteMode; `c` is
 * the channel, `s` the operator slot 0..3, address = 0xNN + s*4 + c):
 *   0x28          key on/off: bits 7..4 = slot 4..1, bits 1-0 = channel
 *   0x30 + s*4 + c   DT(bits 6-4) | MUL(bits 3-0)
 *   0x40 + s*4 + c   TL, 7 bit
 *   0x50 + s*4 + c   KS(bits 7-6) | AR(bits 4-0)
 *   0x60 + s*4 + c   AM enable(bit 7) | DR(bits 4-0)
 *   0x70 + s*4 + c   SR(bits 4-0)
 *   0x80 + s*4 + c   SL(bits 7-4) | RR(bits 3-0)
 *   0xA4 + c         block(bits 5-3) | fnum high(bits 2-0)
 *   0xA0 + c         fnum low
 *   0xB0 + c         FB(bits 5-3) | ALG(bits 2-0)
 *
 * Pitch is fnum/block with 10-bit fnum:
 *   f = fnum * clock / (144 * 2^(20-block))   with clock = the 144*fs master
 *
 * The 0x22 register only exists on the LFO-equipped OPNs (2608/2610/2612), so
 * the YM2203 gets its prescaler from 0x2D..0x2F. Leaving all three untouched
 * keeps the reset default (÷6 ÷2, i.e. FM at clock/12 ... see the calibration
 * note in chips/opn_pitch.h) which is what every YM2203 VGM in the wild uses.
 */
#include <math.h>
#include <stdio.h>

#include "../wav2vgm.h"
#include "opn_pitch.h"

static int g_nchan;

static void w(int reg, int val) { vgm_write(0x55, reg, val); }

/* OPN MUL: register field n means 2n (field 0 = 0.5), and the phase increment
 * applies `>>1`, so the effective multiplier is n. Harmonic n -> field n. */
static int mult_field(int h)
{
    if (h < 1) h = 1;
    if (h > 15) h = 15;
    return h;
}

static void opn_init(int nchan)
{
    g_nchan = nchan;
    /* Silence both ports: data 0 then address 0 is the idle state every driver
     * starts from. */
    w(0x27, 0x00);         /* timers off, mode 0 */
    w(0x07, 0x00);
    for (int c = 0; c < nchan; c++) {
        w(0xB0 + c, 0x07);     /* FB=0, ALG=7 (all carriers) */
        w(0xA4 + c, 0x00);
        w(0xA0 + c, 0x00);
        for (int s = 0; s < 4; s++) {
            int r = s * 4 + c;
            w(0x30 + r, 0x01);    /* MUL=1, no detune */
            w(0x40 + r, 0x7F);    /* silent until the first frame */
            w(0x50 + r, 0x1F);    /* AR=31, no key scaling */
            w(0x60 + r, 0x00);    /* DR=0 */
            w(0x70 + r, 0x00);    /* SR=0 */
            w(0x80 + r, 0x0F);    /* SL=0, RR=15 */
            w(0x90 + r, 0x00);    /* no SSG-EG */
        }
    }
}

static void opn_pitch(int ch, double hz)
{
    int fn = 0, bl = 0;
    if (hz > 0.0) {
        for (int b = 0; b < 8; b++) {
            double f = hz * OPN_FNUM_SCALE / (double)(1 << b);
            if (f <= 1023.0) { fn = (int)(f + 0.5); bl = b; break; }
        }
    }
    /* Block byte FIRST. libvgm's 0xA0 handler rebuilds the fnum from
     * OPN->ST.fn_h, a latch only 0xA4 updates, so writing A0 before A4
     * composes the new low byte with the PREVIOUS block -- the first frame
     * happens to be right and every later one is wrong. */
    w(0xA4 + ch, ((bl & 7) << 3) | ((fn >> 8) & 7));
    w(0xA0 + ch, fn & 0xFF);
}

static void opn_key(int on, int nchan)
{
    for (int c = 0; c < nchan; c++) w(0x28, (on ? 0xF0 : 0x00) | (c & 3));
}

static void opn_mult(int slot, int h)
{
    w(0x30 + (slot % 4) * 4 + slot / 4, mult_field(h));
}

/* 7-bit TL, 0.75 dB per step -- same step as OPL3's field, so one attenuation
 * number means the same thing on every target here. */
static void opn_tl(int slot, int att)
{
    /* Identity: the core speaks this chip's 0..127 range (Chip.silent), so the
     * ramp already lands on 0x7F by itself. Collapsing >=63 to 0x7F here would
     * make the top half of every fade invisible to the chip and then step the
     * last frame 65 units at once -- the click this is meant to remove. */
    if (att > 0x7F) att = 0x7F;
    w(0x40 + (slot % 4) * 4 + slot / 4, att);
}

const Chip CHIP_OPN = {
    "OPN (YM2203)", 0x55, 0x44, 3579545,
    12, 4,
    opn_init, opn_pitch, opn_key, opn_mult, opn_tl, mult_field,
    7, 0x7F, 0, 30
};
