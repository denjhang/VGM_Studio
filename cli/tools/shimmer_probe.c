/* shimmer_probe.c -- how much of the sound is *not* a stable harmonic series?
 *
 *   shimmer_probe wav dat stride fbase ngroups [--hz f0]
 *
 * A magnitudes-only metric cannot see the defect that reads as "water": the
 * converter re-derives every operator's level once per 1/60 s, so each partial
 * gets an independent 60 Hz amplitude modulation. Sidebands land either side of
 * every harmonic at +-60 Hz, and a pile of them is heard as a watery shimmer.
 *
 * This measures it directly on the rendered audio. Over a 93 ms window (4000
 * samples) it sums the magnitude on the harmonic grid of the analysed
 * fundamental and reports what fraction of the total magnitude sits *off* that
 * grid. A clean harmonic tone scores near 0. Extra operators parked on the
 * same harmonic, each ramping its own TL, score much higher.
 *
 * The harmonic grid is the union of harmonics 1..15 across the window's frames,
 * widened by a few bins so ordinary pitch drift is not counted as shimmer.
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

#define PI 3.14159265358979323846

static void fft(double *re, double *im, int n)
{
    for (int i = 1, j = 0; i < n; i++) {
        int bit = n >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) {
            double t = re[i]; re[i] = re[j]; re[j] = t;
            t = im[i]; im[i] = im[j]; im[j] = t;
        }
    }
    for (int len = 2; len <= n; len <<= 1) {
        int h = len / 2;
        for (int i = 0; i < n; i += len) {
            for (int k = 0; k < h; k++) {
                double a = -2.0 * PI * (double)k / (double)len;
                double wr = cos(a), wi = sin(a);
                int u = i + k, v = i + k + h;
                double xr = re[v] * wr - im[v] * wi;
                double xi = re[v] * wi + im[v] * wr;
                re[v] = re[u] - xr; im[v] = im[u] - xi;
                re[u] += xr;        im[u] += xi;
            }
        }
    }
}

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
    if (argc < 6) {
        fprintf(stderr, "usage: %s wav dat stride fbase ngroups\n", argv[0]);
        return 2;
    }
    long n; float *s = rd(argv[1], &n);
    int stride = atoi(argv[3]), fbase = atoi(argv[4]);

    FILE *f = fopen(argv[2], "rb");
    if (!f) { perror(argv[2]); return 1; }
    fseek(f, 0, SEEK_END); long sz = ftell(f); fseek(f, 0, SEEK_SET);
    int32_t *d = malloc((size_t)sz);
    if (fread(d, 1, (size_t)sz, f) != (size_t)sz) return 1;
    fclose(f);
    long units = sz / (stride * 4);

    const int N = 4096;             /* 93 ms, 5.6 model frames; power of 2 */
    const int half = N / 2;
    int hop = 735;
    double *win = malloc((size_t)N * sizeof(double));
    for (int i = 0; i < N; i++) {
        double x = 2.0 * PI * (double)i / (double)(N - 1);
        win[i] = 0.42 - 0.5 * cos(x) + 0.08 * cos(2.0 * x);
    }
    double *re = malloc((size_t)N * sizeof(double));
    double *im = malloc((size_t)N * sizeof(double));
    double *mag = malloc((size_t)half * sizeof(double));
    char *on = malloc((size_t)half);

    double totSum = 0.0, onSum = 0.0;
    long frames = 0;

    for (long st = 0; st + N <= n; st += hop) {
        for (int i = 0; i < N; i++) { re[i] = s[st + i] * win[i]; im[i] = 0.0; }
        fft(re, im, N);
        double tot = 0;
        for (int k = 1; k < half; k++) { mag[k] = hypot(re[k], im[k]); tot += mag[k]; }
        if (tot < 1e-6) continue;

        memset(on, 0, (size_t)half);
        int any = 0;
        /* every frame whose fundamental is in the window contributes a grid */
        for (long u = st / hop - 1; u <= st / hop + N / hop + 1; u++) {
            if (u < 0 || u >= units) continue;
            double f0 = d[u * stride + fbase] / 10.0;
            if (f0 <= 0.0) continue;
            any = 1;
            for (int h = 1; h <= 15; h++) {
                double fh = f0 * h;
                int c = (int)(fh * (double)N / 44100.0 + 0.5);
                for (int k = c - 3; k <= c + 3; k++)          /* +-3 bins: drift, window leakage */
                    if (k > 0 && k < half) on[k] = 1;
            }
        }
        if (!any) continue;

        double onE = 0;
        for (int k = 1; k < half; k++) if (on[k]) onE += mag[k];
        totSum += tot; onSum += onE;
        frames++;
    }
    printf("%-46s frames=%ld  off-harmonic magnitude = %.1f%%\n",
           argv[1], frames, 100.0 * (1.0 - onSum / (totSum > 0 ? totSum : 1)));
    return 0;
}
