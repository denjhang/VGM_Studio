# Isolated reference notes

Run `C:\Python315\python.exe experiments\ym2413-rom-pcm\sources.py` from the project root. The script requires NumPy, the repository's TinySoundFont header and the two local SoundFonts. Options `--sf2` and `--cxx` override the default bank folder and MinGW compiler. Compilation and scratch renders use a temporary subdirectory of the output folder.

Each row is played separately on both `Fluid R3 GM.sf2` and `SGM-V2.01.sf2`. Programs are zero-based. All clips start with 100 ms of silence.

| Case | Bank | Program | Key | Velocity | Held (s) | Fluid active samples | SGM active samples |
|---|---:|---:|---:|---:|---:|---|---|
| Grand piano | 0 | 0 | 60 | 108 | 0.80 | 1151, 1152 | 698, 697 |
| Soft grand piano | 0 | 0 | 60 | 52 | 0.80 | 1151, 1152 | 630, 629 |
| Clean electric guitar | 0 | 27 | 64 | 100 | 2.35 | 1127 twice | 244 |
| Fingered bass | 0 | 33 | 40 | 104 | 0.75 | 876 | 114 |
| Acoustic snare | 128 | 0 | 38 | 112 | 0.12 | 734, 735 | 137, 136 |

Run the same command again with `--extra` to add the following cases to both banks. The [extended manifest](../../out/YM2413-ROM-PCM/source/extra.json) uses the original gain and the same renderer and SF2 hashes. The 20 added references span 37.622 s in total and use 32 sample voices. Then run `build.py --extra` to encode only these additions, or `build.py` to include all notes and the original nine-voice test.

| Case | Bank | Program | Key | Velocity | Held (s) | Fluid active samples | SGM active samples |
|---|---:|---:|---:|---:|---:|---|---|
| Electric piano 1 | 0 | 4 | 64 | 108 | 1.00 | 800, 801 | 956, 957 |
| Vibraphone | 0 | 11 | 69 | 100 | 1.00 | 1184, 1185 | 1150, 1151 |
| Drawbar organ | 0 | 16 | 60 | 100 | 1.00 | 1121, 1122 | 755, 756 |
| Nylon guitar | 0 | 24 | 57 | 104 | 1.00 | 907 | 506 |
| Violin | 0 | 40 | 69 | 100 | 1.10 | 331, 332 | 23 |
| Cello | 0 | 42 | 48 | 100 | 1.10 | 369, 370 | 1335 |
| String ensemble | 0 | 48 | 60 | 104 | 1.20 | 533, 532 | 280, 279 |
| Trumpet | 0 | 56 | 65 | 96 | 0.90 | 571 | 377 |
| Alto sax | 0 | 65 | 62 | 100 | 1.00 | 22, 23 | 774 |
| Flute | 0 | 73 | 72 | 104 | 1.00 | 220, 221 | 438 |

The source is the dry mono output of the project's TinySoundFont 0.9 at 44,100 Hz. All layers selected by the actual bank, program, key and velocity are included. The synthesizer applies its own filter, pitch, gain, loop and envelope logic. It ignores SF2 modulators and send effects. These recordings therefore characterize this particular playback engine. Every note receives a real note-off, continues until all voices stop and ends with another 50 ms of silence. No artificial release, crossfade, noise reduction or per-note normalization is applied.

The two piano velocities select different SGM sample pairs. Fluid reuses one pair with distinct velocity zones and release parameters of 1.00 and 0.40 seconds. Both guitars reach their sample loops during sustain. The renderer logs source-position decreases at the synthesizer's 64-frame control boundaries and observes 90 per layer for Fluid and 22 for SGM before note-off. The shorter piano and bass probes end before reaching their loops. Both snare samples are one-shots whose sample ends limit their long nominal releases.

The base render in `out/YM2413-ROM-PCM/source` contains ten mono PCM16 WAV files and `manifest.json`. One shared factor of 0.5641578792 limits the strongest floating-point sample to 98% of full scale before rounding to signed PCM16. Each manifest records the source and WAV hashes, plus measured peak and RMS in units of full scale over each entire file. The release field is the recording window after note-off in seconds including the final pad. The tail RMS covers the same window. Frame indices start at zero.

The renderer verifies the runtime voice count, effective key and velocity ranges, sample offsets and rates against independent RIFF metadata read through the local [SoundFont table helpers](sf2_tables.py). Each zone includes its sample ID, name, absolute SF2 start and end, active loop interval relative to sample start with exclusive end, and the amplitude envelope used for that MIDI key. Times are seconds and sustain is linear gain. Export checks verify the WAV headers, PCM data, silent margins, nonzero hold and nonzero post-release signal. A repeat run produced identical bytes for all ten WAVs and the manifest on this checkout.
