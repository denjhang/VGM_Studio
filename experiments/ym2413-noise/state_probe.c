// Instrumentation only. This uses libvgm's internal emulator state.
// Build with the command in README.md. No register stream is modified.
#include <stdint.h>
#include <stdio.h>
#ifdef _WIN32
#include <io.h>
#include <fcntl.h>
#endif
#include "emu/cores/emu2413.c"

enum Trial { KEEP, DIRECT, FEEDBACK, PHASE, LEVEL, RETRIGGER, REPEAT_KEY, COUNT };

int main(void) {
#ifdef _WIN32
    _setmode(_fileno(stdout), _O_BINARY);
#endif
    int direct_level = 0;
    for (int trial = 0; trial < COUNT; ++trial) {
        EOPLL *p = EOPLL_new(3579545, 3579545 / 72);
        if (!p) return 1;
        EOPLL_setChipType(p, 0);
        EOPLL_reset(p);
        EOPLL_writeReg(p, 0x30, trial == DIRECT ? 0x42 : 0x62);
        EOPLL_writeReg(p, 0x10, 2);  // G3
        EOPLL_writeReg(p, 0x20, 23);
        for (int i = 0; i < 829; ++i) EOPLL_calc(p);
        EOPLL_writeReg(p, 0x30, 0x42);
        EOPLL_writeReg(p, 0x10, 204);  // F8, held to isolate the transition
        EOPLL_writeReg(p, 0x20, 31);
        switch (trial) {
        case DIRECT: direct_level = MOD(p, 0)->eg_out; break;
        case FEEDBACK: MOD(p, 0)->output[0] = MOD(p, 0)->output[1] = 0; break;
        case PHASE: MOD(p, 0)->pg_phase = CAR(p, 0)->pg_phase = 0; break;
        case LEVEL: MOD(p, 0)->eg_out = direct_level; break;
        case RETRIGGER:
            EOPLL_writeReg(p, 0x20, 15);
            EOPLL_writeReg(p, 0x20, 31);
            break;
        case REPEAT_KEY: EOPLL_writeReg(p, 0x20, 31); break;
        }
        fprintf(stderr, "Trial %d, modulator eg_out %d\n", trial, MOD(p, 0)->eg_out);
        for (int i = 0; i < 2205; ++i) {
            EOPLL_calc(p);
            int16_t sample = p->ch_out[0];
            if (fwrite(&sample, sizeof(sample), 1, stdout) != 1) return 2;
        }
        EOPLL_delete(p);
    }
    return 0;
}
