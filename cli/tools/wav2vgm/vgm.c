/* vgm.c -- the VGM container: register-write bytes, waits, header.
 *
 * Nothing chip-specific lives here. A backend picks the command byte (0x5E for
 * YMF262, 0x54 for YM2151, 0x55 for YM2203) and the header clock offset
 * (0x5C / 0x30 / 0x44); this file just appends bytes and stamps the header.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "wav2vgm.h"

static uint8_t *obuf;
static size_t olen, ocap;

void vgm_reset(void)
{
    olen = 0;
}

static void put(uint8_t b)
{
    if (olen == ocap) {
        ocap = ocap ? ocap * 2 : 65536;
        obuf = realloc(obuf, ocap);
        if (!obuf) { fprintf(stderr, "oom\n"); exit(1); }
    }
    obuf[olen++] = b;
}

void vgm_write(int cmd, int reg, int val)
{
    put((uint8_t)cmd);
    put((uint8_t)reg);
    put((uint8_t)val);
}

/* VGM wait, 44100 Hz-based samples, split into 0x61 chunks. */
void vgm_wait(int n)
{
    while (n > 0) {
        int k = n > 65535 ? 65535 : n;
        put(0x61);
        put((uint8_t)(k & 0xFF));
        put((uint8_t)(k >> 8));
        n -= k;
    }
}

int vgm_save(const char *path, int clk_ofs, uint32_t clock, uint32_t total)
{
    uint8_t hdr[0x100];
    memset(hdr, 0, sizeof(hdr));
    memcpy(hdr, "Vgm ", 4);

    uint32_t ver = 0x171;      memcpy(hdr + 0x08, &ver, 4);
    memcpy(hdr + 0x18, &total, 4);
    uint32_t doff = 0x100 - 0x34;
    memcpy(hdr + 0x34, &doff, 4);
    memcpy(hdr + clk_ofs, &clock, 4);

    put(0x66);  /* end of sound data */

    uint32_t eof = (uint32_t)(olen + sizeof(hdr));
    memcpy(hdr + 0x04, &eof, 4);

    FILE *f = fopen(path, "wb");
    if (!f) { perror(path); return 1; }
    fwrite(hdr, 1, sizeof(hdr), f);
    fwrite(obuf, 1, olen, f);
    fclose(f);
    return 0;
}
