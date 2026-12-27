"""Offline YM2413 ROM noise search. Run with Python, NumPy and Node.js."""
import itertools, subprocess, time, sys
from pathlib import Path
import numpy as np

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
OUT = ROOT/'out'/'YM2413-Noise'
WORK = ROOT/'.work'/'noise'
RATE = 44100
UNIT = 3579545/(72*524288)


def pitch(midi):
    raw = np.floor(440*2**((np.asarray(midi, dtype=float)-69)/12)/UNIT)
    block = np.clip(np.floor(np.log2(np.maximum(raw, 1)))-8, 0, 7)
    return np.minimum(511, np.floor(raw/2**block)).astype(int) + (block.astype(int)<<9)


def regs(program, word, reset=0, level=2, on=1):
    return np.stack(np.broadcast_arrays(word & 255, (word>>8)+16*np.asarray(on),
                     np.asarray(program)*16+level, reset),axis=-1).astype(np.uint8)


def render(events, durations):
    events = np.ascontiguousarray(events,dtype=np.uint8)
    n,steps,_ = events.shape
    size = int(sum(durations))
    header = np.array([n,steps,size,*durations],dtype='<u4')
    raw = subprocess.run(['node',HERE/'render.mjs'],input=header.tobytes()+events.tobytes(),
                         stdout=subprocess.PIPE,check=True).stdout
    return np.frombuffer(raw,dtype='<f4').reshape(n,size)


def measure(signal):
    # Analyze unprocessed chip output. Equal gain cannot improve these scores.
    x = signal.astype(float)
    x -= x.mean(1,keepdims=True)
    rms = np.mean(x*x,axis=1)**.5
    x /= np.maximum(rms[:,None],1e-10)
    windows = np.lib.stride_tricks.sliding_window_view(x,256,axis=1)[:,::128]
    power = abs(np.fft.rfft(windows*np.hanning(256),axis=2)[:,:,2:89])**2+1e-12
    def flat(p):
        return np.exp(np.log(p).mean(-1))/p.mean(-1)
    mean = power.mean(1)
    broad = flat(mean)
    local = flat(power).mean(1)
    ac = np.fft.irfft(abs(np.fft.rfft(x,n=2*len(x[0]),axis=1))**2,axis=1)
    periodic = abs(ac[:,4:662]).max(1)/np.maximum(1e-10,ac[:,0])
    peak = mean.max(1)/mean.sum(1)
    sustain = np.minimum(1, np.sqrt(np.mean(x[:,-650:]**2,axis=1)))
    score = broad*.32+local*.48-periodic*.55-peak*.5+.08*sustain
    score[rms<.001] = -2
    return np.column_stack([score,broad,local,periodic,peak,rms,sustain])


def evaluate(events,durations):
    return np.vstack([measure(render(events[i:i+2304],durations)) for i in range(0,len(events),2304)])


def report(name,events,durations,params):
    start=time.time()
    metric=evaluate(events,durations)
    order=np.argsort(-metric[:,0])
    np.savez_compressed(WORK/(name+'.npz'),params=params[order],metrics=metric[order],
                        events=events[order[:500]],durations=durations)
    print(name,len(order),round(time.time()-start,1),'s',flush=True)
    print(np.column_stack([params[order[:6]],metric[order[:6]]]).round(4),flush=True)


def fixed():
    # Enumerate all ordered ROM pairs, alternating or holding the second
    # patch, with every combination of retriggers on ticks 1 and 2.
    params=np.array(list(itertools.product(range(1,16),range(1,16),range(40,116),range(2),range(4))))
    a,b,midi,aba,mask=params.T
    programs=np.array([a,b,np.where(aba,a,b)]).T
    resets=np.array([a*0,mask&1,mask>>1]).T
    report('fixed',regs(programs,pitch(midi[:,None]),resets),[735]*3,params)


def jumps():
    # Change the base note on individual ticks. Every offset is an integer
    # semitone and can be expressed in the standard arpeggio sequence.
    rng=np.random.default_rng(780)
    pairs=np.repeat(np.array(list(itertools.permutations(range(1,16),2))),180,axis=0)
    a,b=pairs.T
    midi=rng.integers(48,116,(len(a),3))
    programs=np.array([a,b,np.where(rng.integers(2,size=len(a)),a,b)]).T
    reset=rng.integers(2,size=midi.shape)
    reset[:,0]=0
    report('jumps',regs(programs,pitch(midi),reset),[735]*3,np.c_[programs,midi,reset])


def fast():
    # All randomness changes chip parameters. No noise is added to the signal.
    for length in (147,49,15):
        rng=np.random.default_rng(300+length)
        params=np.array(list(itertools.product(range(1,16),range(1,16),range(3),range(3),range(3))))
        a,b,mode,gate,trial=params.T[:,:,None]
        shape=(len(params),2205//length)
        j=np.arange(shape[1])[None,:]
        program=np.where(np.where(trial==0,j%2,rng.integers(2,size=shape))==0,a,b)
        program[:,0]=a[:,0]
        program[:,1]=b[:,0]
        block=7-np.floor(rng.random(shape)*(mode*2+1)).astype(int)
        word=rng.integers(256,512,shape)+512*block
        reset=(rng.random(shape)<np.choose(gate,[0.,.18,.65])).astype(int)
        reset[:,0]=0
        report('fast'+str(length),regs(program,word,reset),[length]*shape[1],params)


if __name__=='__main__':
    WORK.mkdir(parents=True,exist_ok=True)
    for name in sys.argv[1:] or ('fixed','jumps','fast'):
        {'fixed':fixed,'jumps':jumps,'fast':fast}[name]()
