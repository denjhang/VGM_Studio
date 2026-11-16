/* bench.c -- objective metrics for a WAV-vs-approximation pair.
 *
 *   bench orig.wav approx.wav [-w 4096] [-v]
 *
 * Reports three independent things, because they are three different defects:
 *
 *   shape  per-frame, both magnitude spectra normalised to unit sum, then
 *          sum_k min(A'_k,B'_k).  1.0 = same timbre, level factored out.
 *   level  RMS in dBFS of each file plus the delta. A big negative delta means
 *          the converter is too quiet, not that the timbre is wrong.
 *   click  count of samples where |x[i]-x[i-1]| exceeds 20x the mean slope,
 *          plus the max slope. This is the frame-boundary TL jump signature.
 */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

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

static float *rd(const char *p, long *n, int *rate)
{
    FILE *f = fopen(p, "rb");
    if (!f) { perror(p); exit(1); }
    fseek(f, 0, SEEK_END); long sz = ftell(f); fseek(f, 0, SEEK_SET);
    unsigned char *b = malloc((size_t)sz);
    if (fread(b, 1, (size_t)sz, f) != (size_t)sz) { fprintf(stderr, "short read\n"); exit(1); }
    fclose(f);
    size_t i = 12; int ch = 1, bits = 16; long data = 0, ds = 0;
    *rate = 44100;
    while (i + 8 <= (size_t)sz) {
        char id[5] = {0};
        memcpy(id, b + i, 4);
        uint32_t s; memcpy(&s, b + i + 4, 4);
        if (!strcmp(id, "fmt ")) {
            memcpy(&ch, b + i + 10, 2);
            memcpy(rate, b + i + 12, 4);
            memcpy(&bits, b + i + 22, 2);
        }
        if (!strcmp(id, "data")) { data = (long)i + 8; ds = (long)s; break; }
        i += 8 + s + (s & 1);
    }
    int fr = ch * (bits / 8);
    if (fr <= 0) { fprintf(stderr, "%s: odd fmt\n", p); exit(1); }
    *n = ds / fr;
    float *o = malloc((size_t)(*n) * sizeof(float));
    for (long k = 0; k < *n; k++) {
        int16_t v; memcpy(&v, b + data + k * fr, 2);
        o[k] = v / 32768.f;
    }
    free(b);
    return o;
}

static double rms_db(const float *s, long n)
{
    double a = 0;
    for (long i = 0; i < n; i++) a += (double)s[i] * s[i];
    return 10.0 * log10(a / (double)(n ? n : 1) + 1e-20);
}

static int cmpd(const void *a, const void *b)
{
    double x = *(const double *)a, y = *(const double *)b;
    return x < y ? -1 : x > y;
}

static void clicks(const float *s, long n, const char *tag)
{
    double sumd = 0;
    for (long i = 1; i < n; i++) sumd += fabs((double)s[i] - s[i - 1]);
    double meand = sumd / (double)(n > 1 ? n - 1 : 1);
    long big = 0; double maxd = 0;
    for (long i = 1; i < n; i++) {
        double d = fabs((double)s[i] - s[i - 1]);
        if (d > maxd) maxd = d;
        if (d > 20.0 * meand) big++;
    }
    printf("  click %-8s meanSlope=%.5f maxSlope=%.4f spikes(>20x)=%ld\n",
           tag, meand, maxd, big);
}

int main(int argc, char **argv)
{
    if (argc < 3) { fprintf(stderr, "usage: %s orig.wav approx.wav [-w n] [-v]\n", argv[0]); return 2; }
    long n1, n2; int r1, r2;
    float *a = rd(argv[1], &n1, &r1);
    float *b = rd(argv[2], &n2, &r2);
    if (r1 != r2) printf("WARNING: rate %d vs %d\n", r1, r2);

    int N = 4096, verbose = 0;
    for (int i = 3; i < argc; i++) {
        if (!strcmp(argv[i], "-w") && i + 1 < argc) N = atoi(argv[++i]);
        else if (!strcmp(argv[i], "-v")) verbose = 1;
    }
    int half = N / 2;

    double *win = malloc((size_t)N * sizeof(double));
    for (int i = 0; i < N; i++) {
        double x = 2.0 * PI * (double)i / (double)(N - 1);
        win[i] = 0.42 - 0.5 * cos(x) + 0.08 * cos(2.0 * x);
    }

    double *re = malloc((size_t)N * sizeof(double));
    double *im = malloc((size_t)N * sizeof(double));
    double *ma = malloc((size_t)half * sizeof(double));
    double *mb = malloc((size_t)half * sizeof(double));

    long nmin = n1 < n2 ? n1 : n2;
    long cap = nmin / N + 2;
    double *hist = malloc(sizeof(double) * (size_t)(cap > 0 ? cap : 1));
    long frames = 0; double covSum = 0; long skipped = 0, drop = 0, inv = 0;
    double spurSum = 0, origSum2 = 0;

    for (long s = 0; s + N <= nmin; s += N) {
        for (int i = 0; i < N; i++) { re[i] = a[s + i] * win[i]; im[i] = 0.0; }
        fft(re, im, N);
        double sa = 0;
        for (int k = 1; k < half; k++) { ma[k] = hypot(re[k], im[k]); sa += ma[k]; }
        for (int i = 0; i < N; i++) { re[i] = b[s + i] * win[i]; im[i] = 0.0; }
        fft(re, im, N);
        double sb = 0;
        for (int k = 1; k < half; k++) { mb[k] = hypot(re[k], im[k]); sb += mb[k]; }

        /* Skip frames where either side is silent, and report the two kinds
         * separately. A frame silent in the SOURCE but audible in the model is
         * a real defect (invented sound); silent in the MODEL but audible in
         * the source is a dropout. Neither has a meaningful spectral shape, so
         * scoring them as 0 would just punish whichever side went quieter.
         * (Wilhelm's 1.3 s tail: the source is a -58 dBFS noise floor, the old
         * build left a -66 dB release residue and the new build is exactly 0 --
         * audibly identical, but worth 0.25 shape per frame to the old build.) */
        if (sa < 1e-4 || sb < 1e-4) {
            if (sa >= 1e-4) drop++;
            else if (sb >= 1e-4) inv++;
            skipped++;
            continue;
        }
        double mn = 0.0, sp = 0.0;
        if (sa >= 1e-9 && sb >= 1e-9) {
            double fa = 1.0 / sa, fb = 1.0 / sb;
            for (int k = 1; k < half; k++) {
                double x = ma[k] * fa, y = mb[k] * fb;
                mn += x < y ? x : y;
                if (y > x) sp += y - x;      /* energy the model invented */
            }
        }
        spurSum += sp; origSum2 += 1.0;
        covSum += mn;
        if (verbose) printf("    %6.2fs shape=%.3f\n", (double)s / r1, mn);
        if (frames < cap) hist[frames] = mn;
        frames++;
    }

    qsort(hist, (size_t)frames, sizeof(double), cmpd);
    double med = frames ? hist[frames / 2] : 0.0;
    double p10 = frames ? hist[(size_t)(0.1 * (double)(frames - 1))] : 0.0;
    double p90 = frames ? hist[(size_t)(0.9 * (double)(frames - 1))] : 0.0;
    double la = rms_db(a, n1), lb = rms_db(b, n2);

    printf("frames=%ld (skipped %ld: %ld model-silent, %ld source-silent)\n",
           frames, skipped, drop, inv);
    printf("  shape    mean=%.3f median=%.3f p10=%.3f p90=%.3f\n",
           frames ? covSum / (double)frames : 0.0, med, p10, p90);
    printf("  level    orig=%.1f dBFS approx=%.1f dBFS  delta=%+.1f dB\n", la, lb, lb - la);
    clicks(a, n1, "orig");
    clicks(b, n2, "approx");
    return 0;
}
