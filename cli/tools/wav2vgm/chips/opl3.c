/* chips/opl3.c -- YMF262. Additive 2-operator mode.
 *
 * OPL3 has nine channels of two operators, so a group (one sinusoid) maps to
 * exactly one operator slot, and two groups share a channel's fnum. Additive
 * mode is `0xC0` bit 0 = 1 (`CNT`), which routes both operators straight to the
 * output instead of doing FM. ★ The channel is silent unless bits 4/5 (L/R
 * enables) are also set, so the value must be 0x31, not 0x01.
 *
 * MULT has no 11/13/14, so harmonic 11 lands on 10, 12 on 12, 13 on 12, 14 on
 * 14 -- the closest the chip can do.
 */
#include <math.h>
#include <stdio.h>

#include "../wav2vgm.h"

/* Operator slot per channel. The numbering skips 0x06/0x07 and 0x0E/0x0F, and
 * a channel's two operators are "slot" and "slot+3" in the register map, which
 * is exactly the order a 2-group channel needs. */
static const int OP_OFF[18] = {
    0x00, 0x03, 0x01, 0x04, 0x02, 0x05,   /* channel 0..2 */
    0x08, 0x0B, 0x09, 0x0C, 0x0A, 0x0D,   /* channel 3..5 */
    0x10, 0x13, 0x11, 0x14, 0x12, 0x15    /* channel 6..8 */
};

static int g_nchan;

static void w(int reg, int val) { vgm_write(0x5E, reg, val); }

/* harmonic 1..15 -> MULT field. */
static int mult_field(int h)
{
    static const int map[16] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 10, 12, 12, 14, 15};
    if (h < 1) h = 1;
    if (h > 15) h = 15;
    return map[h];
}

static void opl3_init(int nchan)
{
    g_nchan = nchan;
    vgm_write(0x5F, 0x05, 0x01);   /* OPL3 "new" mode */
    w(0x01, 0x20);                 /* waveform-select enable */
    w(0xBD, 0x00);                 /* no tremolo/vibrato, no rhythm */
    for (int c = 0; c < nchan; c++)
        for (int k = 0; k < 2; k++) {
            int o = OP_OFF[c * 2 + k];
            w(0x20 + o, 0x21);     /* MULT=1, EGT=1 (hold at sustain) */
            w(0x40 + o, 0x3F);     /* silent until the first frame */
            w(0x60 + o, 0xF0);     /* AR=15, DR=0 */
            w(0x80 + o, 0x0F);     /* SL=0, RR=15 */
            w(0xE0 + o, 0x00);     /* sine */
        }
    for (int c = 0; c < nchan; c++) w(0xC0 + c, 0x31);
}

/* Pick the smallest block whose fnum still fits in 10 bits: best resolution.
 *   f = fnum * clock / (288 * 2^(20-blk)),  clock = 14318180 -> 49716 Hz unit */
static void opl3_pitch(int ch, double hz)
{
    int fn = 0, bl = 0;
    if (hz > 0.0) {
        for (int b = 0; b < 8; b++) {
            double f = hz * (double)(1 << (20 - b)) / 49716.033;
            if (f <= 1023.0) { fn = (int)(f + 0.5); bl = b; break; }
        }
    }
    w(0xA0 + ch, fn & 0xFF);
    /* Writing 0xB0 with bit 5 already set does not retrigger (the envelope
     * restarts on a 0->1 edge only), so key state is preserved. */
    w(0xB0 + ch, 0x20 | ((bl & 7) << 2) | ((fn >> 8) & 3));
}

/* OPL3 has no separate key-on register: bit 5 of 0xB0 IS the key, and
 * opl3_pitch already writes it set, so key-on here would only risk clobbering
 * the block/fnum high bits. Key-off needs its own write. */
static void opl3_key(int on, int nchan)
{
    if (!on) for (int c = 0; c < nchan; c++) w(0xB0 + c, 0x00);
}

static void opl3_mult(int slot, int h) { w(0x20 + OP_OFF[slot], 0x20 | mult_field(h)); }

/* Identity: the core's 0..63 attenuation IS OPL3's 6-bit TL field, both in
 * 0.75 dB steps, which is where that range came from in the first place. */
static void opl3_tl(int slot, int att)
{
    if (att > 0x3F) att = 0x3F;
    w(0x40 + OP_OFF[slot], att);
}

const Chip CHIP_OPL3 = {
    "OPL3 (YMF262)", 0x5E, 0x5C, 14318180,
    18, 2,
    opl3_init, opl3_pitch, opl3_key, opl3_mult, opl3_tl, mult_field,
    6, 0x3F, 8, 100
};
