/* click_probe.c -- did the converter leave a click?
 *
 *   click_probe wav [wav...]
 *
 * Two checks, because a click and a loud high-frequency tone are easy to
 * confuse:
 *
 *   step   an isolated amplitude jump: |x[i]-x[i-1]| more than 4x the largest
 *          slope within +-5 ms, excluding the 2 samples around i. This is a
 *          level discontinuity.
 *   slope  an isolated second-difference outlier (>6x its local maximum).
 *          A MULT switch keeps the phase continuous so there is no step, but
 *          the slope changes instantly; this catches that.
 *
 * Neither fires on the source material, so a non-zero count is converter-made.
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

int main(int argc, char **argv)
{
    const int R = 220;                 /* +-5 ms */
    for (int a = 1; a < argc; a++) {
        long n; float *s = rd(argv[a], &n);
        long steps = 0, slopes = 0;
        for (long i = 2 + R; i < n - R; i++) {
            double d = fabs(s[i] - s[i - 1]);
            if (d > 0.01) {
                double loc = 0;
                for (long k = i - R; k <= i + R; k++) {
                    if (k <= 0 || k >= n || (k > i - 3 && k < i + 3)) continue;
                    double e = fabs(s[k] - s[k - 1]);
                    if (e > loc) loc = e;
                }
                if (d > 4.0 * loc) steps++;
            }
            double c = fabs(s[i] - 2 * s[i - 1] + s[i - 2]);
            if (c > 0.002) {
                double loc = 0;
                for (long k = i - R; k <= i + R; k++) {
                    if (k < 2 || k >= n || (k > i - 3 && k < i + 3)) continue;
                    double e = fabs(s[k] - 2 * s[k - 1] + s[k - 2]);
                    if (e > loc) loc = e;
                }
                if (c > 6.0 * loc) slopes++;
            }
        }
        printf("%-52s level-steps=%3ld  slope-breaks=%3ld\n", argv[a], steps, slopes);
        free(s);
    }
    return 0;
}
