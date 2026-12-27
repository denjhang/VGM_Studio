"""Reproduce the state-isolation test with a native libvgm build."""
import os
from search import ROOT, HERE, WORK, np, measure, subprocess

WORK.mkdir(parents=True, exist_ok=True)
lib = ROOT/'refs'/'libvgm'
exe = WORK/('state-probe.exe' if os.name == 'nt' else 'state-probe')
subprocess.run(['gcc', '-O2', '-I', lib, HERE/'state_probe.c', lib/'emu'/'panning.c',
                '-lm', '-o', exe], check=True)
raw = np.frombuffer(subprocess.check_output([exe]), dtype='<i2').reshape(7, 2205)
assert np.array_equal(raw[0], raw[6])
for label, row in zip(['Keep', '04 only', 'Clear feedback', 'Clear phase', 'Replace level',
                       'Key off/on', 'Key still on'], measure(raw)):
    print(f'{label:18}  flatness {row[1]:.4f}  peak autocorrelation {row[3]:.4f}')
