"""Generate speech references for analysis and A/B listening, outside the YM2413."""

import io
import subprocess
import wave
from pathlib import Path

import numpy as np
from scipy.signal import resample_poly


HERE = Path(__file__).resolve().parent
BUILD = HERE.parents[1] / "refs" / "espeak-ng" / "build"
RATE = 44100
CASES = (
    ("zh", "cmn", "\u4f60\u597d\u4e16\u754c", "ni35X'Au21_| s.'i.51_| tS;'iE51_|"),
    ("en", "en", "hello world", "h@l'oU w'3:ld"),
)


def synthesize(voice, phrase, expected):
    # Pass UTF-8 on stdin to avoid legacy Windows command-line encodings.
    exe = BUILD / "src" / "espeak-ng.exe"
    args = [str(exe), f"--path={BUILD}", "-D", "-s", "120", "-v", voice,
            "-a", "80", "-b", "1", "--stdin"]
    text = phrase.encode("utf-8")
    phones = subprocess.check_output(args + ["-q", "-x"], input=text).decode().strip()
    if phones != expected:
        raise ValueError(f"Unexpected {voice} pronunciation: {phones!r}")
    wav = subprocess.check_output(args + ["--stdout"], input=text)
    with wave.open(io.BytesIO(wav)) as stream:
        if stream.getnchannels() != 1 or stream.getsampwidth() != 2:
            raise ValueError("Expected mono 16-bit PCM from eSpeak NG")
        # Streaming RIFF headers have a placeholder frame count. Bound by payload size.
        data = np.frombuffer(stream.readframes(len(wav) // 2), dtype="<i2")
        if not data.size or data.min() <= -32768 or data.max() >= 32767:
            raise ValueError("Empty or clipped source")
        x = resample_poly(data.astype(np.float64) / 32768, RATE, stream.getframerate())
    active = np.flatnonzero(np.abs(x) > 0.001)
    if not active.size:
        raise ValueError("No speech detected")
    # Preserve the onset and 100 ms after the last sample above -60 dBFS.
    x = x[:active[-1] + 1 + RATE // 10]
    if np.max(np.abs(x)) >= 32767 / 32768:
        raise ValueError("Clipping after resampling")
    return np.rint(x * 32768).astype("<i2")


def build():
    audio = HERE / "audio"
    audio.mkdir(exist_ok=True)
    for language, voice, phrase, phones in CASES:
        samples = synthesize(voice, phrase, phones)
        path = audio / f"{language}-source.wav"
        with wave.open(str(path), "wb") as stream:
            stream.setparams((1, 2, RATE, 0, "NONE", "not compressed"))
            stream.writeframes(samples.tobytes())
        print(f"{path.name}  {len(samples) / RATE:.3f} s  {phones}")


if __name__ == "__main__":
    build()
