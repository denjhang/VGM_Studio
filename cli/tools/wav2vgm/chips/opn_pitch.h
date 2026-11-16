/* opn_pitch.h -- YM2203 fnum scale, derived from libvgm's own tables.
 *
 * libvgm (emu/cores/fmopn.c) builds the phase increment as
 *
 *     fn_table[i] = i * 32 * freqbase * (1 << (FREQ_SH-10))
 *     Incr        = (fn_table[fn*2] >> (7-blk)) * mul
 *     freqbase    = clock / (rate * prescaler)
 *
 * with FREQ_SH = 16, prescaler = 72 at the reset default (opn_pres[2] = 6*12),
 * and the phase counter clocking a 1024-entry sine table through a 16.16
 * fraction, i.e. one cycle = 2^26 phase units. Substituting:
 *
 *     f = fn * 2^(5+blk) * freqbase * mul * rate / 2^26
 *       = fn * 2^blk * clock / (144 * 2^20)          [mul = 1]
 *
 * So:
 *
 *     fn = hz * 144 * 2^20 / (clock * 2^blk)
 *
 * Verified with .work/opt/calib.py against vgm2wav: fn=580 blk=5 gives
 * 440.0 Hz, and blocks 3..7 all agree to <0.01%. (An earlier reading of 220 Hz
 * came from measuring only the left channel of a stereo render at half rate --
 * vgm2wav writes stereo, and the deinterleave was missing. Calibrate against
 * the emulator, but always deinterleave first.)
 */
#ifndef OPN_PITCH_H
#define OPN_PITCH_H

#define OPN_CLOCK        3579545

/* fn = hz * OPN_FNUM_SCALE / 2^blk */
#define OPN_FNUM_SCALE   (144.0 * 1048576.0 / (double)OPN_CLOCK)

#endif
