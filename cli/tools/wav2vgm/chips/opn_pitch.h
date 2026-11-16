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
 * Note the exponent: libvgm ends up one octave below the textbook
 * f = fn * clock / (144 * 2^(20-blk)) because the nat ive-rate path keeps the
 * prescaler at its reset default of 72 and folds it into freqbase. Measured
 * with .work/opt/calib.py against vgm2wav: fn=580, blk=5 gives 220.0 Hz, i.e.
 * exactly half the textbook value, so the scale below has 2^21 not 2^20.
 * This is the same octave trap documented in docs/PITCH-CONVERSION.md for
 * YM2151 -- always calibrate against the emulator, never against the formula.
 *
 *     fn = hz * 144 * 2^21 / (clock * 2^blk)
 */
#ifndef OPN_PITCH_H
#define OPN_PITCH_H

#define OPN_CLOCK        3579545

/* fn = hz * OPN_FNUM_SCALE / 2^blk */
#define OPN_FNUM_SCALE   (144.0 * 2097152.0 / (double)OPN_CLOCK)

#endif
