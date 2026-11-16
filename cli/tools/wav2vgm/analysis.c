/* analysis.c -- the A layer: WAV -> .dat, and the .dat -> memory.
 *
 * wavesyn88.c is the reverse-engineered wave_MML_M88 analysis stage. Its `main`
 * is renamed at build time, so we call it as a library and it drops a .dat,
 * exactly as the original exe would. Nothing in it is rewritten.
 *
 * The group count is a build-time constant inside that source (`NGROUP`), so
 * the build produces one object per count, each with its own entry symbol:
 *
 *   wavesyn88_4   4 groups   16 int32 per unit   (the stock layout)
 *   wavesyn88_8   8 groups   22 int32 per unit   (patch_wavesyn_groups.py)
 *   wavesyn88_12 12 groups   30 int32 per unit
 *   wavesyn88_18 18 groups   42 int32 per unit
 *
 * More groups means more sinusoids fitted per frame, i.e. more operators the
 * B layer can drive. The unit layout stays self-describing (NGROUP at
 * stride-2, scale at stride-4) so the reader never guesses.
 *
 * `-ffp-contract=off` is mandatory on that compile: with FMA contraction the
 * analysis stops being byte-identical to the original exe.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "wav2vgm.h"

int wavesyn88_4(int argc, char **argv);
int wavesyn88_8(int argc, char **argv);
int wavesyn88_12(int argc, char **argv);
int wavesyn88_18(int argc, char **argv);

Analysis A;

static int32_t raw[MAX_UNITS * 42];

static int (*const ENTRY[4])(int, char **) = {
    wavesyn88_4, wavesyn88_8, wavesyn88_12, wavesyn88_18
};
static const int GROUPS[4] = { 4, 8, 12, 18 };

int analysis_run(const char *wav, int prec, long threads, int ngroups,
                 int keep_dat, const char *dat_path)
{
    int idx = -1;
    for (int i = 0; i < 4; i++) if (GROUPS[i] == ngroups) idx = i;
    if (idx < 0) {
        fprintf(stderr, "wav2vgm: group count must be 4/8/12/18, got %d\n", ngroups);
        return 1;
    }

    char precs[16], jbuf[24];
    char *av[10];
    int n = 0;
    snprintf(precs, sizeof(precs), "%d", prec);
    av[n++] = "wavesyn88";
    av[n++] = (char *)wav;
    av[n++] = precs;
    av[n++] = "-o";
    av[n++] = (char *)dat_path;
    if (threads > 0) {
        snprintf(jbuf, sizeof(jbuf), "%ld", threads);
        av[n++] = "-j";
        av[n++] = jbuf;
    }
    av[n] = NULL;
    if (ENTRY[idx](n, av) != 0) {
        fprintf(stderr, "wav2vgm: analysis (wavesyn88, %d groups) failed\n", ngroups);
        return 1;
    }

    FILE *f = fopen(dat_path, "rb");
    if (!f) { perror(dat_path); return 1; }
    size_t got = fread(raw, sizeof(int32_t), sizeof(raw) / sizeof(raw[0]), f);
    fclose(f);
    if (!keep_dat) remove(dat_path);
    if (got == 0) { fprintf(stderr, "empty .dat\n"); return 1; }

    int stride = (ngroups == 4) ? 16 : 2 * ngroups + 6;
    if (got % (size_t)stride) {
        fprintf(stderr, "wav2vgm: .dat size %zu is not a multiple of the %d-int "
                        "unit stride\n", got, stride);
        return 1;
    }
    long nu = (long)got / stride;
    if (nu < 1) { fprintf(stderr, "empty .dat\n"); return 1; }
    if (nu > MAX_UNITS) {
        fprintf(stderr, "wav2vgm: %ld frames exceeds MAX_UNITS (%d)\n", nu, MAX_UNITS);
        return 1;
    }

    /* The wide layouts are self-describing; check instead of trusting. */
    if (ngroups != 4) {
        const int32_t *t = raw + (nu - 1) * stride;
        if (t[stride - 2] != ngroups) {
            fprintf(stderr, "wav2vgm: .dat says %d groups, expected %d\n",
                    t[stride - 2], ngroups);
            return 1;
        }
    }

    A.units = (int)nu;
    A.ngroups = ngroups;
    int fbase = (ngroups == 4) ? 9 : 2 * ngroups + 1;
    for (long u = 0; u < nu; u++) {
        const int32_t *v = raw + u * stride;
        for (int g = 0; g < ngroups; g++) {
            A.amp[u][g] = v[2 * g];
            A.f10[u][g] = v[2 * g + 1];
        }
        A.fund10[u] = v[fbase];
    }
    return 0;
}
