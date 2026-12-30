# Export verification

After the full build, run `node experiments/ym2413-rom-pcm/verify.mjs` from the repository root. Node.js 24 is sufficient. The script stops at the first discrepancy. On success it writes [verification.json](../../out/YM2413-ROM-PCM/verification.json), including the nine per-channel counts for each of the 25 profiles.

| Source manifests | Isolated notes | Nine-voice mixes | VGM/VGZ pairs | Primary WAVs |
|---|---:|---:|---:|---:|
| `manifest.json` | 10 | 1 | 275 | 275 |
| `manifest.json` and `extra.json` | 30 | 1 | 775 | 775 |
| `manifest.json` and `drums.json` | 28 | 1 | 925 | 925 |
| All three manifests | 48 | 1 | 1,425 | 1,425 |
| `--drums-only` | 20 | 0 | 700 | 700 |

The full verifier includes `source/extra.json` and `source/drums.json` when present. It requires matching renderer settings, SF2 digests and gain across manifests. The extra set requires both libraries to provide exactly one note for each of the ten bank 0 programs (4, 11, 16, 24, 40, 42, 48, 56, 65 and 73). It checks the SHA-256 digest of every isolated reference. All cases must include the same 25 profiles, including Grid, Smooth and Economy at 16,000, 11,025, 8,000 and 6,000 Hz.

Run `node experiments/ym2413-rom-pcm/verify.mjs --drums-only` for a separate [drum report](../../out/YM2413-ROM-PCM/verification-drums.json). This requires `source/drums.json` and skips the non-drum references, alternate cores and nine-voice tests. It leaves the full report unchanged.

With the drum manifest, both verification paths require ten isolated hits from each library at SF2 bank 128, program 0. The added keys are 36, 37, 39, 42, 46, 45, 50, 49 and 51. The original snare on key 38 comes from `manifest.json`. Each active sample zone must cover the recorded key and velocity. Each hit still uses a single melodic YM2413 channel.

Every drum has 35 profiles. The report counts 25 shared profiles in `counts.profiles` and ten drum profiles in `counts.drumProfiles`. The two full-rate entries `drum` (Drum Full) and `drumLite` (Drum Lite) precede four more rates for each family. The verifier expects Drum Full first, then Drum Lite, each in descending order at 16,000, 11,025, 8,000 and 6,000 Hz. These eight entries retain the family penalty and use a 44,100 Hz register schedule. The checks require a null step, the input rate in the profile ID, a filter cutoff at 41% of that rate, a finite target SNR and no `fullBand` field.

Each VGM must equal the decompressed VGZ byte for byte. The [audit](live.mjs) accepts only the experiment's single-chip header, melodic ROM register writes, waits and end command. The verifier checks frame counts, frequency setup, low-rate grid positions, key-off times, byte sizes, write statistics, profile parameters, live checks and alternate-core metadata. It reconstructs the nine-voice source from the individual references at their recorded offsets and verifies the half-scale listening copy with ties rounded to even.

The verifier requires **zero rail samples** in all references, primary WAVs and 16 alternate-core WAVs. It recomputes SNR, RMS levels, RMSE and DC from PCM using the declared fixed gain. Dense and deduplicated WAVs must be byte-identical for every case. A fresh live-core replay must match each single-voice recording exactly. Across the 25 mixes, summing separately quantized lanes differed from libvgm's mono recording by at most 7 PCM counts. The 30 full isolation checks reproduced every individual lane exactly. See [replay details](REPLAY.md).

## Simultaneous voices

The interval from 0.600 s inclusive to 0.900 s exclusive spans frames 26,460 through 39,689. All nine voices have started. The two snares enter their release during the interval. Counts below separate the number of commands from changes to the previous instrument/volume byte and from nonzero PCM in each lane.

| Profile | Writes/s | Changed bytes/s | Ticks writing all nine | Ticks changing all nine | Ticks with nine nonzero outputs | Full bus demand |
|---|---:|---:|---:|---:|---:|---:|
| Dense | 396,900 | 355,633 | 13,230 | 4,884 | 11,946 | 10.64× |
| Dedup | 355,633 | 355,633 | 4,884 | 4,884 | 11,946 | 9.54× |
| Adaptive | 208,970 | 208,970 | 57 | 57 | 10,784 | 5.60× |
| Compact | 151,673 | 151,673 | 6 | 6 | 10,045 | 4.07× |
| 7,350 Hz | 58,057 | 58,057 | 565 | 565 | 9,800 | 1.56× |

Dense writes all nine registers on **100% of the 13,230 ticks**. Of the 119,070 writes, 106,690 changed the selected byte. Individual voices used 157–184 distinct bytes and produced 12,197–13,219 nonzero samples. All nine outputs were simultaneously nonzero for 90.29% of the interval. A waveform can pass through zero while the channel remains in use.

Full bus demand uses 96 master clocks per transaction at 3,579,545 Hz. The JSON also estimates demand with address reuse, charging 84 clocks per data write plus 12 per address change. Even with reuse, every nine-voice profile exceeds the available clocks in this window. The report counts files with same-timestamp commands including setup in `counts.sameTickFiles`. These results establish emulator behavior. No physical board was measured. See the [bus timing analysis](BUS.md).
