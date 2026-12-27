# VGM Studio

VGM Studio turns a chip register log into an editable music project. Open a YM2151 track, follow its notes in the piano roll, and compare the original with a YM2413 arrangement at the same point in the song.

[Windows preview](https://github.com/denjhang/VGM_Studio/releases/latest) · [Zoom Up v37 VGM](https://github.com/denjhang/VGM_Studio/releases/download/v0.4.0/Zoom-Up-v37.vgm) · [Editable project](https://github.com/denjhang/VGM_Studio/releases/download/v0.4.0/Zoom-Up-v37.vgms.zip) · [YM2413 arranging guide](docs/YM2413-ARRANGING.md)

![Zoom Up v37 with FM5, FM6 and FM7 in one piano roll, vibrato and stepped volume decay](docs/images/vgm-studio-zoom-up-v37.jpg)

**New in v0.4.0** — Press Space, open an instrument and audition a patch while the song plays. Apply the edit to hear the new voice at the current playhead. The previous audio continues while the replacement is prepared. The YM2413 worklet also follows tempo changes.

## Explore Zoom Up

Open **02 Zoom Up** in the Windows package and select **B · YM2413**. Click FM5 near 00:30 in the arrangement, then **Ctrl + click FM6 and FM7** in the track list. Follow the three colors through the octave, the lower fifth and the change to electric guitar. Click a note or a colored number above the roll to edit its channel. The other parts stay visible. Click a single track in the list to return to one channel.

The Windows preview includes **02 Zoom Up** with its version history. The working version is **v37**. Its arrangement and exported VGM match v32. [01 Arsys Logo is available in v0.1.0](https://github.com/denjhang/VGM_Studio/releases/tag/v0.1.0).

Compare **v30** and **v31** near 00:30 to hear how FM8 returns to echo duty on ordinary brass. The fifth returns only when the original YM2151 uses the Brass Fifth patch. At 01:16.59, select FM5 to see the sustained guitar's vibrato and slow fade together.

The editor reopens the last song in this browser. It follows new saves to the working version and remembers a specific older version when you are comparing takes.

At 00:58, select FM6 and FM9 together. The short snare on FM6 triggers a second patch on FM9 at the same sample. Compare v23 and v24 in the numbered version selector to hear what the high layer adds.

| In either pane | Action |
| --- | --- |
| Wheel | Pan the time axis without moving playback. Zoom in first if the whole song fits. |
| Playback follow | Each pane remembers its own mode. **Smooth** scrolls with the playhead at 75% of the view. **Page** advances at 75% and keeps the previous eighth of the view visible. **Off** leaves scrolling to you. |
| Ctrl + wheel | Zoom time around the pointer. |
| Alt + wheel | Change the track or pitch row height. |
| ↔ and ↕ buttons | Zoom each axis independently. |
| Bottom and right scrollbars | Move through time and tracks or pitches. |

**Mixing.** Instrument gain follows a patch slot across tracks. Track gain affects every slot played on that channel. Note volume stays editable separately. The compiler combines these values when writing YM2413 attenuation. The original YM2151 log stays intact.

## Try the first track

![VGM Studio showing Arsys Logo, the FM channel arrangement, piano roll, vibrato lane and YM2413 brass patch](docs/images/vgm-studio-arsys-logo.jpg)

1. Install **Python 3.11 or later** on Windows x64. Make sure `python` or `py` is available in a terminal.
2. Download the **Windows x64** ZIP from [Releases](https://github.com/denjhang/VGM_Studio/releases/latest), extract it to a writable folder and double-click **VGM Studio.cmd**. Keep the console open. The editor runs at [127.0.0.1:8732](http://127.0.0.1:8732/).
3. Press **Space** to play *Arsys Logo* from *Spindizzy II* on the Sharp X68000. Press **A** for the original YM2151 or **B** for the YM2413 conversion. Use **M** and **S** on a track to mute or solo it.
4. Double-click FM1. In the YM2413 panel, inspect **00 Custom**. The lead, echo and coda share a mellow brass patch. FM4 uses **07 Trumpet** for the octave layer.
5. Select the long note near the end of FM1. Its vibrato appears as a wave in the roll and a pitch curve in **Pitch FX**. Drag the note and its expression moves with it.

The Windows package opens the finished arrangement. To restore the separate example archive, click the song title, choose **Open VGM / Project**, select the intact `.vgms.zip` file and choose **Restore snapshot**. Restoring creates a local edit that you can undo. Version numbers belong to the local edit history.

## What you can edit

| Workspace | Workflow |
| --- | --- |
| **Convert** | Import a single-chip YM2151 VGM or VGZ, edit notes and pitch effects, adjust tempo and quantization, map instruments and export a YM2413 VGM. |
| **Compose** | Write step sequences with the headless Furnace engine. Choose a chip, edit instruments, macros, wavetables or samples, then render WAV, VGM or FUR where supported. |
| **Event Editor** | Inspect register writes and loops in other supported VGM logs. Select and arrange audio clips. Note reconstruction is currently specific to YM2151. |
| **Tools** | Inspect headers, check round trips, extract Furnace instruments, render audio or run the speech and sample converters. |

**Timing.** The original register stream uses a 44,100 Hz sample timeline. Tempo detection proposes a grid. Moving the grid leaves the source untouched. Quantization is an explicit edit. Vibrato, bends and slides are inferred from the register history and can require review.

**Playback.** A reuses the original eight YM2151 channel streams across edits. **B · WASM** runs libvgm's YM2413 core and resampler in an AudioWorklet at 44.1 kHz. One chip drives nine independent mixer outputs. A worker prepares seek checkpoints and can reuse the unchanged prefix of an earlier version. During compatible version switches, the old target continues playing until the new target can join the same sample clock. First-time seeks late in a song may still wait for chip state.

**B · PCM** uses native libvgm streams for rhythm mode, audio archives and unsupported browsers or builds. Both playback paths use Web Audio gains for mute, solo and equal-tempo A/B comparisons. Exports use native libvgm.

**Looping** is on by default. The intro plays once, then playback returns to the VGM loop point. Files without a valid loop point repeat from the beginning. Drag a range across the arrangement to repeat just that passage. Clear it to restore the song loop, or press **L** to toggle looping.

**Volume FX** shows the active YM2413 channel's note levels below Pitch FX when it has volume automation. Amber marks in the arrangement identify affected notes. Choose **Volume FX** in the Note inspector to locate the first curve. Select a step to edit the note's envelope in the inspector.

**Event Editor** streams stereo preview blocks from a separate libvgm WebAssembly worker. The bundle registers all 49 libvgm device IDs, with 66 core entries including a shared ES5505/ES5506 adapter. Device registration and support for a particular VGM command stream are separate. Native rendering remains available as a fallback and for WAV export.

**Instruments.** The FM editor follows Furnace's operator layout and envelope display. It reads and writes FUI files. The YM2413 has one writable patch shared by all nine melodic channels. Voices can use the same custom patch together or load different patches at different times. The compiler reports incompatible simultaneous writes with the sample position and channel numbers.

**Versions.** Use the numbered selector next to A/B to compare saved arrangements. A check mark identifies the working version. Older versions open read-only. Drag a panel divider to resize it or double-click to reset it.

## Project files

The editable state is JSON. VGM Studio keeps the captured register stream separate from the decisions you make while arranging.

| File | Contents |
| --- | --- |
| `*.vgms.zip` | Portable snapshot. This is the file to open in the editor. |
| `project.json` | Inside the snapshot. Contains the `vgm-studio/project-1` schema identifier, source and mapping hashes, tempo, channel gains, optional per-slot instrument gains, voice overrides and note edits. |
| `source.vgm`, `target.vgm` | Original input and playable output inside the snapshot. |
| `basis.json` or `basis.fur` | Instrument mapping used for conversion. Restore checks the local mapping against the snapshot. |
| `out/studio/<id>/edits.json.gz` | Compressed local working state and undo history. |
| `*.song.json.gz` | Rebuildable source analysis. It is separate from the editable project. |

The release includes the JSON from the example as a separate download for scripts. The JSON alone does not contain the source audio commands. Use the ZIP for a complete project.

## Local scripting and AI collaboration

The browser and scripts use the same local service. With the editor running, inspect the selection and project before proposing an edit.

```powershell
python web/control.py selection
python web/control.py summary
python web/control.py notes --channel 1
python web/control.py voices --slot ch1ins1
```

The selection reports the active `channel` and all visible `channels`. Use `{"op":"instrumentGain","slot":"ch5ins5","steps":2}` for one instrument. Both gain operations take absolute integer offsets from −15 to +15. Set an offset to zero to clear it.

To preview a one-step gain change on FM1, read the current revision immediately before submitting the proposal.

```powershell
$project = python web/control.py summary | ConvertFrom-Json
'[{"op":"gain","channel":1,"steps":1}]' | python web/control.py propose --revision $project.revision --label "Compare lead level"
```

Open **AI Collaboration** to audition, accept or discard it. The editor checks the revision before applying changes. A script can use `--id 01 --version 3` to read a specific version if it exists locally. The service runs on loopback and does not require a hosted AI provider.

### Ensoniq playback and export

Open ES5505 or ES5506 logs in the **Event Editor**. VGM Studio connects libvgm to Furnace's [vgsound_emu fork](https://github.com/tildearrow/furnace/tree/d74e7a01a491877f7119693cbb06d51b38b71ce6/extern/vgsound_emu-modified). The [VGM specification](https://vgmrips.theclassicgamer.net/VGM_Specification) assigns both variants one clock field. The player selects the hardware from its most significant bit. The editor displays the model and clock separately.

**Compose** also exposes Furnace's Ensoniq ES5506 system. Use a 16-bit PCM sample and export a VGM 1.71 file. ES5505 support covers log playback and rendering. Neither variant has automatic piano-roll reconstruction.

## Build from source

The release ZIP includes the native tools. For development, use a Windows MSYS2 MinGW64 shell with GCC, CMake, Ninja, Python, zlib, libiconv and nlohmann/json. Extract the matching [dependency sources](https://github.com/denjhang/VGM_Studio/releases/download/v0.1.0/VGM-Studio-v0.1.0-dependency-sources.zip) into the repository root so the upstream directories are under `refs/`.

```bash
cmake -S refs/libvgm -B refs/libvgm/build -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_PROJECT_libvgmMain_INCLUDE="$PWD/cli/ensoniq/libvgm.cmake" -DREALLY_NEED_CXX14=ON \
  -DBUILD_LIBAUDIO=OFF -DBUILD_PLAYER=OFF -DBUILD_VGM2WAV=ON -DUSE_SANITIZERS=OFF
cmake --build refs/libvgm/build
cmake -S refs/espeak-ng -B refs/espeak-ng/build -G Ninja -DCMAKE_BUILD_TYPE=Release -DBUILD_SHARED_LIBS=OFF
cmake --build refs/espeak-ng/build
cmake -S cli -B cli/build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build cli/build
cmake --build cli/build --target test_ensoniq
./cli/build/test_ensoniq.exe
bash cli/tools/build_wav2vgm.sh
```

Build the Furnace host in PowerShell. Substitute your MinGW64 binary directory if needed. Keep it on PATH for source builds.

The CLI build includes `live_trace`. To rebuild the bundled live YM2413 core, put Clang and wasm-ld on PATH and run `python web/build_live.py` against the same libvgm checkout. On MSYS2 the UCRT64 toolchain provides both tools. Run `node --test web/test_live.mjs web/test_audio.mjs` to check chip state, looping and transport handoffs.

Rebuild the Event Editor player with `powershell -File web/build_libvgm.ps1 -MsysRoot D:\msys64` using MSYS2 UCRT64 Emscripten, CMake, Ninja and Node.js. The first build prepares the Emscripten zlib port and system libraries. Run `node --test web/test_libvgm.mjs` to check the compiled registry and stereo output.

```powershell
.\furnace-host\build.ps1 -Toolchain 'D:\msys64\mingw64\bin'
python web/server.py --open
```

Tested upstream revisions are [libvgm c5c03a2](https://github.com/ValleyBell/libvgm/tree/c5c03a2c2514d38d2ab7b7e8dbd021af0b8292cb), [Furnace d74e7a0](https://github.com/tildearrow/furnace/tree/d74e7a01a491877f7119693cbb06d51b38b71ce6) and [eSpeak NG 688cb60](https://github.com/espeak-ng/espeak-ng/tree/688cb60368d6e0998f3632af8d1c3c2ad4191fc2). The host uses Furnace's `extern/adpcm`, `extern/YM2414-LLE` and `extern/fmt` submodules.

### Command-line conversion

The CLI can also run independently. This example writes intermediate JSON and MIDI files so you can compare the two chips outside the editor.

```bash
B=cli/build
V="vgm/Spindizzy_II_(Sharp_X68000)/01 Arsys Logo.vgm"
mkdir -p out/example
"$B/vgm2json.exe" "$V" -o out/example/source.json --fui
"$B/opm2opll.exe" out/example/source.json -o out/example/target.json --fui --vgm=out/example/target.vgm
"$B/json2mid.exe" out/example/source.json -o out/example/source.mid --report
"$B/json2mid.exe" out/example/target.json -o out/example/target.mid --report
```

Use `--use-edited-fui` on the conversion step to reuse edited patches. Set the macro tick rate to match the Furnace project. The FUI file stores tick counts, while the song supplies the tick frequency. Raw round trips and edited conversions have different goals. Use `vgmroundtrip` to check byte preservation of the source.

### Tests

Run from the repository root with Python and Node.js 24.

```powershell
python -B -m unittest discover -s web -p "test_*.py"
node --test web/test*.mjs
python -B cli/tests/studio_test.py
```

## Code and credits

- [Web editor and local API](web/) · [C++ conversion tools](cli/) · [Furnace host](furnace-host/) · [Technical notes](docs/README.md)
- [Furnace](https://github.com/tildearrow/furnace) provides the chip engine and instrument format. [FamiStudio](https://github.com/BleuBleu/FamiStudio) inspired the arrangement and piano-roll workflow. [libvgm](https://github.com/ValleyBell/libvgm) provides VGM playback and register access.
- See the [project license](LICENSE) and [Furnace component notices](cli/third_party/furnace/README.md). Third-party components and musical material retain their respective licenses and ownership. The release includes source dependencies separately from the Windows runtime.
