"""Encode a short PCM WAV on one YM2413 ROM voice and save VGM and VGZ."""
import argparse
import gzip
from math import gcd
from pathlib import Path
import subprocess
import sys
import wave

import numpy as np
from scipy.io import wavfile
from scipy.signal import resample_poly

import bus_check
import codec
from lowrate import CONFIG, RATES, target

SR = codec.SR
ON = SR // 10


def read_input(path):
    with wave.open(str(path), 'rb') as stream:
        rate, channels = stream.getframerate(), stream.getnchannels()
        frames = stream.getnframes()
        if channels not in (1, 2) or stream.getsampwidth() not in (1, 2, 3, 4):
            raise ValueError('Use a mono or stereo 8/16/24/32-bit integer PCM WAV.')
        # encode.c keeps 11 fractional bits in a signed 32-bit native clock.
        if not 0 < frames <= 20 * rate:
            raise ValueError('The input must contain audio and be at most 20 seconds long.')
    _, raw = wavfile.read(path)
    if len(raw) != frames or raw.dtype.kind not in 'iu':
        raise ValueError('Incomplete or non-integer PCM data.')
    # SciPy returns 24-bit samples left-aligned in 32-bit signed integers.
    x = raw.astype(np.float64)
    if raw.dtype.kind == 'u':
        x -= 128
    x /= 2 ** (raw.dtype.itemsize * 8 - 1)
    if channels == 2:
        x = x.mean(axis=1)
    if rate != SR:
        common = gcd(rate, SR)
        x = resample_poly(x, SR // common, rate // common)
    return np.pad(x, (ON, SR // 20))


def convert(signal, mode, rate):
    pcm = target(signal, rate)
    pcm[:ON] = 0
    pcm[-SR // 20:] = 0
    if not np.any(pcm):
        raise ValueError('The input is silent after mono downmix and resampling.')
    if mode == 'fixed':
        cfg = CONFIG[f'grid{rate}']
        stop = len(pcm) - 1000
        codes = codec.encode(pcm, onset=ON, stop=stop, width=cfg['width'],
                             smooth=(rate, cfg['tilt'], cfg['pole']))
        raw, _ = codec.vgm(codes[:, None], [stop])
        events, frames = bus_check.parse(raw)
        raw = bus_check.serialize(raw, events, frames, rate, len(pcm) - SR // 20 - 1)
    else:
        sys.path.insert(0, str(codec.HERE / 'digifm'))
        import extra
        import run
        words, phase = extra.encode(pcm, rate, 'plus')
        raw, _ = run.stream(words, phase, len(pcm), block_model=extra.load_extra()[0])
    events, frames = bus_check.parse(raw)
    timing = bus_check.measure(events)
    if frames != len(pcm) or (mode == 'fixed' and timing['outsideSpec']):
        raise RuntimeError('Unexpected duration or fixed-grid timing violation.')
    return raw, timing


def main():
    cli = argparse.ArgumentParser(description=__doc__, epilog=(
        'Windows x64, NumPy, SciPy, MinGW-w64 and refs/libvgm are required. '
        'Adds 100 ms for phase setup and 50 ms for shutdown. '
        'Fixed serializes all writes. Plus targets emu2413 at 44.1 kHz.'))
    cli.add_argument('input', type=Path, help='Mono/stereo integer PCM WAV, up to 20 seconds')
    cli.add_argument('output', type=Path, help='New .vgm file. The matching .vgz must also be new.')
    cli.add_argument('--mode', choices=('fixed', 'plus'), default='fixed')
    cli.add_argument('--rate', type=int, choices=(*RATES, SR), default=16000,
                     help='PCM target rate (default 16000, 44100 requires plus)')
    args = cli.parse_args()
    if not __debug__:
        cli.error('Run Python without -O so the encoder checks are enabled.')
    if args.mode == 'fixed' and args.rate == SR:
        cli.error('44100 requires --mode plus.')
    if args.output.suffix.lower() != '.vgm':
        cli.error('Specify a .vgm destination.')
    zipped = args.output.with_suffix('.vgz')
    for path in (args.output, zipped):
        if path.exists():
            cli.error(f'Output already exists: {path}')
    created = []
    try:
        raw, timing = convert(read_input(args.input), args.mode, args.rate)
        packed = gzip.compress(raw, compresslevel=9, mtime=0)
        args.output.parent.mkdir(parents=True, exist_ok=True)
        for path, payload in ((args.output, raw), (zipped, packed)):
            with path.open('xb') as f:
                created.append(path)
                f.write(payload)
    except (OSError, ValueError, EOFError, wave.Error, RuntimeError, subprocess.CalledProcessError) as e:
        for path in created:
            path.unlink(missing_ok=True)
        cli.error(str(e))
    print(f"{args.mode} at {args.rate} Hz, {timing['writes']} writes, "
          f"{timing['outsideSpec']} intervals below the bus timing budget")
    print(f'{args.output} ({len(raw)} bytes)\n{zipped} ({len(packed)} bytes)')


if __name__ == '__main__':
    main()
