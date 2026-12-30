# YM2413 ROM PCM v1 · WAV converter

Encode a short PCM WAV as one YM2413 melodic voice. The converter writes VGM and gzip-compressed VGZ together. No SoundFont is required. For playback without a development environment, download the [offline listening ZIP](https://github.com/denjhang/VGM_Studio/releases/download/ym2413-rom-pcm-v1/YM2413-ROM-PCM-v1-offline.zip) instead.

## Windows x64 setup

Extract the converter ZIP and open PowerShell in its root. These commands also work in a full VGM Studio checkout. Install Git, 64-bit Python with NumPy and SciPy, and a MinGW-w64 GCC toolchain. The test build used Python 3.15. The compiler directory must contain gcc.exe. Adjust the example path to your installation.

```powershell
$env:MINGW_BIN = 'C:\msys64\mingw64\bin'
python -m pip install numpy scipy
git clone https://github.com/ValleyBell/libvgm.git refs/libvgm
git -C refs/libvgm checkout --detach c5c03a2c2514d38d2ab7b7e8dbd021af0b8292cb
```

Skip the two Git commands if that version of libvgm is already present. Verify that `refs/libvgm/emu/cores/emu2413.c` exists. The first conversion builds the search DLLs under `out/YM2413-ROM-PCM/tools`. Subsequent conversions can run offline. The ZIP contains project source, a short test WAV and instructions. It excludes third-party source, native binaries and compiler tools.

## Encode

Use the supplied example.wav from the converter ZIP or substitute your own file. Input must be mono or stereo integer PCM WAV, 8/16/24/32 bits, up to 20 seconds. Stereo is averaged to mono. Leave enough headroom for resampling.

```powershell
$tool = 'experiments/ym2413-rom-pcm/convert.py'
python $tool example.wav fixed.vgm
python $tool example.wav plus.vgm --mode plus --rate 8000
```

- **fixed** defaults to 16,000 Hz. Other rates are 11,025, 8,000 and 6,000 Hz. Only the instrument and level register changes during the note. The setup and stop commands are separated to meet the timing model. A real board still needs testing.
- **plus** uses the Joint Plus search over ROMs, blocks, pitch and level. It accepts the same rates and 44,100 Hz. Several writes can occur together. Use the emu2413 core at 44.1 kHz and play from the beginning.
- The selected rate sets the PCM bandwidth. The output time grid remains 44,100 ticks per second. Both modes reserve 100 ms for setup and 50 ms for shutdown. ROM instrument 00 remains available.
- Choose a fresh output name ending in .vgm. The converter refuses to overwrite either output. It reports byte counts and writes that fall below the modeled minimum spacing.

The converter ZIP includes the modules needed for WAV conversion only. See the [complete project](https://github.com/denjhang/VGM_Studio/tree/ym2413-rom-pcm-v1/experiments/ym2413-rom-pcm) for the SoundFont renderer, listening pages, bus audit and full reproduction workflow.
