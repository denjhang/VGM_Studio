/* wobble_probe.c -- how much 60 Hz amplitude modulation is there?
 *
 *   wobble_probe wav [wav...]
 *
 * The converter re-estimates every operator's level once per 1/60 s frame. Any
 * error that repeats at the frame rate shows up as an amplitude modulation at
 * 60 Hz (and its harmonics) on top of the signal. That modulation is what is
 * heard as a "water"/burbling texture: it is not a click (each step is small)
 * and not a spectral problem (the long-term spectrum is unchanged).
 *
 * Measured as: take the signal envelope (|x| smoothed over 1 ms), FFT it, and
 * report the magnitude at 60 Hz (+-3 Hz) relative to the DC term. A perfectly
 * steady tone scores 0. Source material scores low because it has no 60 Hz
 * periodicity.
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
    const int N = 1024;            /* 1.02 s window -> 0.98 Hz bins */
    const int SR = 44100;
    for (int a = 1; a < argc; a++) {
        long n; float *s = rd(argv[a], &n);
        /* 1 ms energy envelope, decimated by summing 44 samples */
        long ne = n / 44;
        double *env = malloc((size_t)ne * sizeof(double));
        for (long i = 0; i < ne; i++) {
            double e = 0;
            for (int k = 0; k < 44; k++) { double x = s[i * 44 + k]; e += x * x; }
            env[i] = sqrt(e / 44.0);
        }
        double *re = malloc((size_t)N * sizeof(double));
        double *im = malloc((size_t)N * sizeof(double));
        double dc = 0, m60 = 0, mall = 0;
        long frames = 0;
        for (long st = 0; st + N <= ne; st += N / 2) {
            double mean = 0;
            for (int i = 0; i < N; i++) mean += env[st + i];
            mean /= N;
            if (mean < 1e-5) continue;
            for (int i = 0; i < N; i++) {
                double x = 2.0 * PI * i / (N - 1);
                double w = 0.42 - 0.5 * cos(x) + 0.08 * cos(2.0 * x);
                re[i] = (env[st + i] - mean) * w;   /* remove DC */
                im[i] = 0.0;
            }
            fft(re, im, N);
            /* envelope sample rate is 44100/44 = 1002.3 Hz; bin width = 1002.3/N */
            double bw = (double)SR / 44.0 / (double)N;
            double best = 0, all = 0;
            for (int k = 1; k < N / 2; k++) {
                double f = k * bw;
                double m = hypot(re[k], im[k]);
                if (f >= 58.0 && f <= 62.0) all += m;
                if (fabs(f - 60.0) <= 2.0) { if (m > best) best = m; }
            }
            dc += mean; m60 += best; mall += all;
            frames++;
        }
        printf("%-46s 60Hz mod = %.1f dB re DC   (58-62 Hz total %.1f dB)\n",
               argv[a],
               20.0 * log10(m60 / (frames ? dc / frames : 1) + 1e-12),
               20.0 * log10(mall / (frames ? dc / frames : 1) + 1e-12));
        free(s); free(env); free(re); free(im);
    }
    return 0;
}
