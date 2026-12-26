// Browser keyboard, built from Furnace's MIT-licensed emu2413 v1.5.9.
// Copyright (C) 2020 Mitsutaka Okazaki. See emu2413-LICENSE.txt.
#include "emu2413.c"

static OPLL chip;
static float samples[4096];

void *calloc(size_t n, size_t size) {
    if (n * size != sizeof(chip)) __builtin_trap();
    return memset(&chip, 0, sizeof(chip));
}
void *malloc(size_t size) { __builtin_trap(); }
void free(void *ptr) { }

__attribute__((export_name("reset"))) void reset(void) {
    OPLL_new(3579545, 49716);
}

__attribute__((export_name("write"))) void writeReg(int reg, int value) {
    OPLL_writeReg(&chip, reg, value);
}

__attribute__((export_name("render"))) float *render(int count) {
    if ((unsigned)count > 4096) __builtin_trap();
    for (int i = 0; i < count; ++i)
        samples[i] = OPLL_calc(&chip) / 4096.0f;
    return samples;
}
