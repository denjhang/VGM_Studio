/* frame_probe.c -- is the converter leaving a discontinuity at 1/60 s?
 *
 *   frame_probe wav
 *
 * The analysis updates once per 1/60 s frame, so anything the converter does
 * at a frame boundary lands on the same sample every time. This measures the
 * HF energy (2nd difference, 1 ms window) right after each frame boundary and
 * compares it with the same measurement at the 31 intra-frame substep
 * boundaries. Both are computed from the same signal, so the ratio is
 * independent of the source's own brightness:
 *
 *   1.0  the boundary is indistinguishable from anywhere else in the frame
 *   >1   something is discontinuous there
 *
 * Source material scores 0.98-1.02. This metric is what showed that adding
 * channels (2 -> 4) made the boundary break 1.6x worse even with the TL ramp
 * in place, and it is how the MULT / frequency staggering was validated.
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

static float *rd(const char *p, long *n)
{
    FILE *f = fopen(p, "rb");
    if (!f) { perror(p); exit(1); }
    fseek(f, 0, SEEK_END); long sz = ftell(f); fseek(f, 0, SEEK_SET);
    unsigned char *b = malloc((size_t)sz);
    if (fread(b, 1, (size_t)sz, f) != (size_t)sz) exit(1);
    fclose(f);
    size_t i = 12; int ch = 1, bits = 16; long data = 0, ds = 0;
    while (i + 8 <= (size_t)sz) {
        char id[5] = {0}; memcpy(id, b + i, 4);
        uint32_t s; memcpy(&s, b + i + 4, 4);
        if (!strcmp(id, "fmt ")) { memcpy(&ch, b + i + 10, 2); memcpy(&bits, b + i + 22, 2); }
        if (!strcmp(id, "data")) { data = (long)i + 8; ds = (long)s; break; }
        i += 8 + s + (s & 1);
    }
    int fr = ch * (bits / 8);
    *n = ds / fr;
    float *o = malloc((size_t)(*n) * sizeof(float));
    for (long k = 0; k < *n; k++) { int16_t v; memcpy(&v, b + data + k * fr, 2); o[k] = v / 32768.f; }
    free(b);
    return o;
}

static double hf(const float *s, long i, int w)
{
    double e = 0;
    for (int k = 0; k < w; k++) {
        double d = s[i + k] - 2.0 * s[i + k - 1] + s[i + k - 2];
        e += d * d;
    }
    return e;
}

int main(int argc, char **argv)
{
    const int W = 44;              /* 1 ms */
    const int per = 735, nsub = 32, step = per / nsub;
    for (int a = 1; a < argc; a++) {
        long n; float *s = rd(argv[a], &n);
        double fr = 0.0, sb = 0.0;
        long nf = 0, ns = 0;
        for (long b = 1; (b + 1) * per + W < n; b++) {
            long st = b * per;
            if (st + W < n) { fr += hf(s, st, W); nf++; }
            for (int k = 1; k < nsub; k++) {
                long q = st + k * step;
                if (q + W < n) { sb += hf(s, q, W); ns++; }
            }
        }
        printf("%-52s boundary=%5.2fx   (frame-bnd %.2e vs substep %.2e)\n",
               argv[a], (fr / nf) / (sb / ns + 1e-30), fr / nf, sb / ns);
        free(s);
    }
    return 0;
}
