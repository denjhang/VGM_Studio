# Single-ROM volume control

Run `node experiments/ym2413-rom-pcm/probe.mjs` after rendering the source notes. The experiment writes `out/YM2413-ROM-PCM/probe.json`. All amplitudes below are signed PCM16 counts in the project's live renderer at volume 1024. The values depend on the core, sign convention and gain.

## Phase and envelope test

The script uses `web/live_opll.wasm` at 3,579,545 Hz and 44,100 output frames/s. The test uses decimal ROM numbers 1 through 15. Each trial uses one melodic channel, and nine independent trials run side by side. At frame 0 the test sets attenuation 0, FNUM 0 and key-on at block 7 with the sustain bit clear. At frame 8 it sets an FNUM from 72 evenly spaced integer seeds over 0 to 255. At frame 40 it returns FNUM to zero and leaves the key down for two seconds. This freezes the phase accumulators while envelopes and feedback can continue to change. Without the burst, the absolute mean from 100 ms to the end stayed below 38 counts for every ROM.

A useful constant level must have absolute mean at least 512 counts and peak-to-peak motion at most four counts from the indicated time through the end. The last column spans the means over the final 100 ms for **all** 72 trials, including unstable trials. A range containing both polarities reflects different phase seeds. One fixed phase still gives one polarity across the volume settings.

| ROM | Stable from 100 ms | Stable from 500 ms | Final means, rounded |
|---:|---:|---:|---:|
| 01 | 23 | 23 | −5744 to 0 |
| 02 | 0 | 0 | −156 to 160 |
| 03 | 0 | 0 | −156 to 160 |
| 04 | 0 | 62 | −4084 to 4088 |
| 05 | 61 | 61 | −4072 to 4088 |
| 06 | 0 | 0 | −5776 to 5764 |
| 07 | 0 | 52 | −8168 to 8084 |
| 08 | 35 | 35 | −8124 to 0 |
| 09 | 0 | 47 | −5776 to 5764 |
| 10 | 0 | 0 | −8168 to 0 |
| 11 | 0 | 0 | 0 |
| 12 | 0 | 0 | −765 to 769 |
| 13 | 0 | 0 | 0 |
| 14 | 0 | 0 | −1344 to 1348 |
| 15 | 0 | 0 | −188 to 192 |

At the strongest stable seeds of ROMs 01, 05 and 08, the first nonzero sample occurred at frame 55 (1.25 ms). All three reached half their early peak at frame 398 (9.02 ms). They settled within 1% of their final means at 21.22, 64.35 and 15.46 ms respectively. The attack can overshoot. ROM 05 at seed 61 peaked at 8172 and settled at 4088.

The following readings use these same seeds with attenuation 15 during setup. Starting at two seconds, each attenuation is held for 256 frames and measured over the final 240 frames.

| Attenuation | 01, seed 230 | 05, seed 61 | 08, seed 147 |
|---:|---:|---:|---:|
| 0 | −5744 | 4088 | −8124 |
| 1 | −4060 | 2892 | −5744 |
| 2 | −2872 | 2044 | −4060 |
| 3 | −2028 | 1448 | −2872 |
| 4 | −1436 | 1024 | −2028 |
| 5 | −1012 | 724 | −1436 |
| 6 | −716 | 512 | −1012 |
| 7 | −504 | 364 | −716 |
| 8 | −356 | 256 | −504 |
| 9 | −252 | 184 | −356 |
| 10 | −176 | 128 | −252 |
| 11 | −124 | 92 | −176 |
| 12 | −88 | 64 | −124 |
| 13 | −60 | 48 | −88 |
| 14 | −44 | 36 | −60 |
| 15 | −32 | 36 | −44 |

## Piano control

ROM 08 at seed 147 has the widest measured span of the three. The encoder uses each interior level as a possible silence bias, then tries 49 gain factors from 0.5 to 8 times the largest gain that avoids saturation at that bias. It picks the lowest sample MSE in source units using nearest-level quantization. The search uses the entire Fluid piano recording. The selected mapping is 0.315186 times input PCM16 plus −2028 counts, with 1208 targets outside the available range. No frequency or instrument changes follow the initial phase setting.

The actual in-memory run makes 44,100 decisions/s on one channel. Skipping unchanged codes leaves 8146 attenuation writes and five setup writes over 86,055 frames, averaging 4177 writes/s including setup and 4400 writes/s over the note and tail alone. Replaying the same events through `Chip.render` in 1024-frame blocks matched every sample from the direct register calls. The measurements from note-on at frame 4410 through the end use zero time shift and the encoder's fixed gain.

| Comparison | Error RMS | Signal-to-error ratio |
|---|---:|---:|
| Predicted nearest levels after subtracting bias | 184.08 | 14.02 dB |
| Live renderer including DC | 2024.78 | −6.81 dB |
| Live renderer with known bias subtracted in analysis | 178.66 | 14.28 dB |
| Live renderer and reference individually centered in analysis | 178.32 | 14.30 dB |

The scaled signal RMS was 924.77 counts. The raw output averaged −2016.88 counts. Attenuation 15 still produced a 44-count peak before note-on. Switching to the bias moved the output from −44 to −1148 on the first frame. After the reference fell silent, the chip held −2028. In a separate one-second key-off test, the last nonzero frame was 8014, about 182 ms after the write. These onset and release offsets can produce clicks. The coarse level spacing also limits low-level detail even when the DC component is ignored for scoring.

This is a simulation control with simultaneous register setup, a finite phase grid and a two-second hold. It makes no claim about hardware bus timing, indefinite sustain or physical output voltages.
