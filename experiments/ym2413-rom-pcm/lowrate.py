"""Band-limit and resample the encoder target. The player needs no filters."""
from functools import lru_cache
from math import gcd
import numpy as np
from scipy.signal import firwin, resample_poly
from codec import SR

RATES = (16000,11025,8000,6000)
# Grid profiles restrict *register timing* as well as the signal bandwidth.
# The other profiles can place updates on any VGM tick.
CONFIG = {
    f'grid{rate}':dict(sourceRate=rate,gridHz=rate,penalty=0,tilt=3.,pole=.25,width=6)
    for rate in RATES
}
CONFIG.update({
    f'smooth{rate}':dict(sourceRate=rate,gridHz=SR,penalty=(3,.1,24),tilt=10.,pole=.65,width=8)
    for rate in RATES
})
for rate,penalty in zip(RATES,[(4,.135,30),(6,.21,46),(8,.27,55),(11,.37,65)]):
    CONFIG[f'eco{rate}']=dict(sourceRate=rate,gridHz=SR,penalty=penalty,
                             tilt=8.,pole=.42,width=4,span=8)

# Drum profiles keep their own search and change cost at every input rate.
# The two unnumbered IDs remain the original, unfiltered 44.1 kHz targets.
DRUM_MODES={'drum':(9,1.8,.40),'drumLite':(6,1.,.35)}
for family,(width,tilt,pole) in DRUM_MODES.items():
    for rate in RATES:
        CONFIG[f'{family}{rate}']=dict(sourceRate=rate,gridHz=SR,penalty=family,
                                       tilt=tilt,pole=pole,width=width)

def lane_options(key, original):
    cfg=CONFIG[key].copy()
    # A high charge for a change can trap a slowly moving waveform on a
    # plateau. Use a smaller charge and a wider search on low-slope signals.
    energy=np.sum(original**2)
    if key.startswith('smooth') and np.sum(np.diff(original)**2) < .035**2*energy:
        cfg.update(penalty=(1,.035,12),tilt=5.,pole=.60,width=10)
    return cfg

@lru_cache(maxsize=None)
def kernel(rate):
    ratio=SR//gcd(SR,rate)
    # Symmetric FIR, cutoff at 41% of the low sampling rate. A guard band
    # on each side of Nyquist leaves room for the filter transition.
    return firwin(64*ratio+1,.82/ratio,window=('kaiser',9.0))

def target(signal, rate):
    if rate==SR: return signal
    d=gcd(SR,rate)
    a,b=rate//d,SR//d
    filt=kernel(rate)
    low=resample_poly(signal,a,b,window=filt)
    return resample_poly(low,b,a,window=filt)[:len(signal)]
