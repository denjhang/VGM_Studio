/* main.c -- argument handling. One command, one process:
 *
 *   wav2vgm <in.wav> <out.vgm> [--chip opl3|opm|opn] [groups] [options]
 *
 * The analysis is the same for every chip; --chip only selects the backend in
 * chips/. `groups` is how many sinusoids per frame the analysis should fit,
 * which is also how many operators the output drives:
 *
 *   chip   ops/ch   groups 4        groups 8        groups 12
 *   opl3   2        ch 2 (2 ops)    ch 4 (8 ops)    ch 6 (12 ops)
 *   opm    4        ch 1 (4 ops)    ch 2 (8 ops)    ch 3 (12 ops)
 *   opn    4        ch 1 (4 ops)    ch 2 (8 ops)    ch 3 (12 ops)
 *
 * The defaults are what the listening tests chose (docs/WAV-TO-OPL.md §6.0):
 * solo/percussive material sounds better with fewer operators, polyphonic and
 * speech material with more, and 4 OPL3 channels specifically sound worse than
 * either 2 or 9 -- so OPL3 defaults to 2 and OPM/OPN default to 8 groups, i.e.
 * two channels, which is the same two-harmonic-voices-per-timbre structure that
 * won on OPL3 but with four operators per voice.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "wav2vgm.h"

static void usage(const char *a0)
{
    fprintf(stderr,
        "usage: %s <in.wav> <out.vgm> [options]\n"
        "\n"
        "  --chip opl3|opm|opn   target chip (default opl3)\n"
        "  --groups n            sinusoids per frame: 4, 8, 12 or 18\n"
        "  prec (15|20|30|60|120)  analysis frame rate, default 60\n"
        "  -j n                  analysis threads\n"
        "  -v pct                volume, 20..600, default 100\n"
        "  --norm peak|p99|p95|p90   loudness anchor, default p95\n"
        "  --smooth k            median filter the fundamental over +-k frames\n"
        "  --fold 0|1            one operator per harmonic, default 1\n"
        "  --gate db             silence operators below this, default 40\n"
        "  --tldead n            TL deadband in units, default 6\n"
        "  --pmax n              max TL rise per frame from silence, default 8\n"
        "  --hold n              frames a partial must persist, default 0\n"
        "  --spread 0|1          stagger switches inside the frame, auto\n"
        "  --keep                keep the intermediate .dat\n", a0);
}

int main(int argc, char **argv)
{
    if (argc < 3) { usage(argv[0]); return 2; }

    const char *wav = argv[1];
    const char *out = argv[2];
    const Chip *chip = &CHIP_OPL3;
    int chip_set = 0, groups = 0;
    long threads = 0;
    int keep = 0;

    Opts o;
    o.prec = 60; o.volpct = 0; o.normpct = 95; o.smoothk = 0;   /* 0 = chip default */
    o.spread = -1; o.fold = 1; o.gate_db = 40.0; o.tldead = 6;
    o.pmax = -1; o.hold = 0;   /* -1 = chip default */

    for (int i = 3; i < argc; i++) {
        const char *a = argv[i];
        if (!strcmp(a, "--chip") && i + 1 < argc) {
            const char *s = argv[++i];
            if (!strcmp(s, "opl3")) chip = &CHIP_OPL3;
            else if (!strcmp(s, "opm")) chip = &CHIP_OPM;
            else if (!strcmp(s, "opn")) chip = &CHIP_OPN;
            else { fprintf(stderr, "bad --chip %s\n", s); return 2; }
            chip_set = 1;
        }
        else if (!strcmp(a, "--groups") && i + 1 < argc) groups = atoi(argv[++i]);
        else if (!strcmp(a, "-j") && i + 1 < argc) threads = atol(argv[++i]);
        else if (!strcmp(a, "-v") && i + 1 < argc) o.volpct = atoi(argv[++i]);
        else if (!strcmp(a, "--norm") && i + 1 < argc) {
            const char *s = argv[++i];
            if (!strcmp(s, "peak")) o.normpct = 100;
            else if (!strcmp(s, "p99")) o.normpct = 99;
            else if (!strcmp(s, "p95")) o.normpct = 95;
            else if (!strcmp(s, "p90")) o.normpct = 90;
            else { fprintf(stderr, "bad --norm %s\n", s); return 2; }
        }
        else if (!strcmp(a, "--smooth") && i + 1 < argc) o.smoothk = atoi(argv[++i]);
        else if (!strcmp(a, "--fold") && i + 1 < argc) o.fold = atoi(argv[++i]);
        else if (!strcmp(a, "--gate") && i + 1 < argc) o.gate_db = atof(argv[++i]);
        else if (!strcmp(a, "--tldead") && i + 1 < argc) o.tldead = atoi(argv[++i]);
        else if (!strcmp(a, "--pmax") && i + 1 < argc) o.pmax = atoi(argv[++i]);
        else if (!strcmp(a, "--hold") && i + 1 < argc) o.hold = atoi(argv[++i]);
        else if (!strcmp(a, "--spread") && i + 1 < argc) o.spread = atoi(argv[++i]);
        else if (!strcmp(a, "--keep")) keep = 1;
        else o.prec = atoi(a);
    }
    if (o.volpct == 0) o.volpct = chip->def_vol;
    if (o.pmax < 0) o.pmax = chip->def_pmax;
    if (o.volpct < 20 || o.volpct > 600) {
        fprintf(stderr, "volume must be 20..600\n");
        return 2;
    }
    if (o.prec != 15 && o.prec != 20 && o.prec != 30
        && o.prec != 60 && o.prec != 120) {
        fprintf(stderr, "precision must be 15/20/30/60/120\n");
        return 2;
    }
    if (!chip_set) chip = &CHIP_OPL3;

    /* Default group count: the listening verdict for this chip family. */
    if (!groups) {
        if (chip == &CHIP_OPL3) groups = 4;        /* 2 channels */
        else groups = 8;                           /* 2 channels of 4 op */
    }
    if (groups != 4 && groups != 8 && groups != 12 && groups != 18) {
        fprintf(stderr, "--groups must be 4/8/12/18\n");
        return 2;
    }
    if (groups > chip->cap) {
        fprintf(stderr, "%s only has %d carrier operators; %d groups asked\n",
                chip->name, chip->cap, groups);
        return 2;
    }

    char dat[4096];
    snprintf(dat, sizeof(dat), "%s.dat", out);
    if (analysis_run(wav, o.prec, threads, groups, 0, dat) != 0) return 1;

    vgm_reset();
    if (convert(chip, groups, &o, out) != 0) return 1;

    if (keep) {
        /* The .dat was removed already; re-run the analysis to keep it.
         * Cheaper than threading a flag through, and only on request. */
        analysis_run(wav, o.prec, threads, groups, 1, dat);
    }
    return 0;
}
