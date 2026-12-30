"""Waveform diagnostics on a fixed time grid, independent of the interrupt rate."""
import numpy as np
from scipy.ndimage import maximum_filter1d

SR = 44100


def measure(x,y):
    """Report changes in relative log band levels and weak-bin power."""
    x=np.asarray(x,dtype=float)
    y=np.asarray(y[:len(x)],dtype=float)
    assert x.shape==y.shape
    z=np.stack([x,y])
    z-=z.mean(axis=1,keepdims=True)
    z/=np.maximum(1e-10,z.std(axis=1,keepdims=True))
    if len(x)<2205:
        return dict(flutter=None,leak=None,gap_db=None,gap_ac_db=None)
    a=np.lib.stride_tricks.sliding_window_view(z,1764,axis=1)[:,::441]
    p=abs(np.fft.rfft(a*np.hanning(1764),axis=-1))[:,:,3:241]**2
    total=p.sum(axis=2)
    active=total[0]>total[0].max()*.003
    # Band powers from 75 Hz to 6 kHz. Keep a floor relative to each
    # active frame so deep spectral nulls do not dominate the comparison.
    bands=np.add.reduceat(p,np.array([3,9,16,26,40,60,88,128,176])-3,axis=-1)
    rel=bands/np.maximum(total[:,:,None],1e-15)
    db=10*np.log10(rel+.001)
    diff=np.diff(db[1]-db[0],axis=0)
    moving=active[1:] & active[:-1]
    flutter=np.sqrt(np.mean(diff[moving]**2)) if moving.any() else None
    # Ignore targets near true peaks and count only energy in regions
    # more than 22 dB below the strongest local source line.
    weak=maximum_filter1d(p[0],size=5,axis=1)<p[0].max(axis=1,keepdims=True)*10**(-2.2)
    leak=(p[1]*weak)[active].sum()/max(1e-15,p[1,active].sum())
    silence=np.lib.stride_tricks.sliding_window_view(x,441)[::441]
    silence=np.ptp(silence,axis=1)<.0001
    gap=ac=None
    if silence.any():
        raw=np.lib.stride_tricks.sliding_window_view(y,441)[::441][silence]
        gap=20*np.log10(max(1e-8,np.sqrt(np.mean(raw**2))/max(y.std(),1e-12)))
        ac=20*np.log10(max(1e-8,np.sqrt(np.mean(np.var(raw,axis=1)))/max(y.std(),1e-12)))
    return dict(flutter=round(float(flutter),3) if flutter is not None else None,
                leak=round(float(leak)*100,3),gap_db=None if gap is None else round(float(gap),2),
                gap_ac_db=None if ac is None else round(float(ac),2))


def movement(y,spans):
    """Within-segment spectral motion on the same 16.67 ms grid at every rate."""
    flux=[]
    concentration=[]
    jumps=[]
    for a,b in spans:
        frames=[y[j:j+735] for j in range(a,b-734,735)]
        if not frames: continue
        mag=abs(np.fft.rfft(np.array(frames)*np.hanning(735),2048))[:,4:279]
        mag/=np.maximum(1e-12,np.linalg.norm(mag,axis=1)[:,None])
        flux.extend(1-(mag[:-1]*mag[1:]).sum(axis=1))
        power=mag**2
        high=10*np.log10(np.maximum(.001,power[:,62:].sum(axis=1)))
        jumps.extend(abs(np.diff(high)))
        concentration.extend(np.lib.stride_tricks.sliding_window_view(power,6,axis=1).sum(2).max(1))
    def avg(values):
        return round(float(np.mean(values)),4) if len(values) else None
    return dict(flux=avg(flux),high_band_step_db=avg(jumps),peak_share=avg(concentration))
