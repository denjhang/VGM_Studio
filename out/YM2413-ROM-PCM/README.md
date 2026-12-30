# YM2413 ROM PCM examples

These files are a small selection from the [ROM PCM experiment](../../experiments/ym2413-rom-pcm/README.md). Play the WAVs directly, or use libvgm with **emu2413** at 44,100 Hz from the beginning of each VGM. Other chip cores can sound substantially different.

| Listen | Register streams |
|---|---|
| [Nine voices, SF2 then YM2413](nine/balanced-ab.wav) | [Balanced](nine/adaptive.vgm) · [Dense](nine/dense.vgm) |
| [Clean guitar, P25 → Economy → Smooth](sgm-guitar/p25-eco-smooth.wav) | [P25](sgm-guitar/p25.vgm) · [Economy 8 kHz](sgm-guitar/eco8000.vgm) · [Smooth 8 kHz](sgm-guitar/smooth8000.vgm) |
| [Snare, Economy → Lite → Full](sgm-snare/drum-check.wav) | [Economy 6 kHz](sgm-snare/eco6000.vgm) · [Drum Lite](sgm-snare/drumLite.vgm) · [Drum Full](sgm-snare/drum.vgm) |
| [Closed hi-hat, Economy → Lite → Full](sgm-closedhat/drum-check.wav) | [Drum Lite](sgm-closedhat/drumLite.vgm) |
| Other isolated notes | [Piano](fluid-piano/eco6000.vgm) · [Bass](sgm-bass/adaptive.vgm) · [Kick](sgm-kick/drumLite6000.vgm) |

[File sizes and replay errors](metrics.csv) · [Frequency bands](treble.csv) · [Full verification](verification.json) · [Drum verification](verification-drums.json)

The reports cover the complete run. To regenerate the full listening page and its audio files, follow the [rebuild instructions](../../experiments/ym2413-rom-pcm/README.md#rebuild-in-powershell). The two SoundFont banks and external build dependencies are supplied locally.
