import numpy as np, re, glob, os
from scipy.io import wavfile
from scipy import signal
V=os.path.join(os.environ['VSCO2_DIR'],'')   # a checkout of VSCO 2 Community Edition
PC=dict(C=0,D=2,E=4,F=5,G=7,A=9,B=11)
def read(p):
    fs,x=wavfile.read(p)
    x=x.astype(np.float64)/(32768 if x.dtype==np.int16 else 2147483648. if x.dtype==np.int32 else 1)
    if x.ndim>1:
        x=x.mean(1)
    return fs,x
def name_pc(p):
    m=re.findall(r'_([A-G])([#b]?)(\d)(?=[_.])',os.path.basename(p))
    if not m: return None
    n,a,o=m[-1]; return (PC[n]+(a=='#')-(a=='b'))%12,int(o)
def find_f0(fs,x,pc,lo,hi):
    """octave from the harmonic comb, then refined"""
    n=1<<17; w=x[:n]*np.hanning(min(len(x),n)); S=np.abs(np.fft.rfft(w,n*2)); df=fs/(n*2)
    best=None
    for k in range(lo,hi+1):
        if k%12!=pc: continue
        f=440*2**((k-69)/12); s=0; miss=0
        amps=[]
        for h in range(1,13):
            a,b=int(h*f*.965/df),int(h*f*1.035/df)+1
            if b>=len(S): break
            amps.append(S[a:b].max())
        # energy between the harmonics speaks for a lower octave
        mid=[S[int((h+.5)*f*.98/df):int((h+.5)*f*1.02/df)+1].max() for h in range(0,8) if (h+.6)*f/df<len(S)]
        score=np.log(np.array(amps[:4])+1e-9).mean()-np.log(np.array(mid[:4])+1e-9).mean()
        # reject octaves below: odd harmonics absent
        odd=np.mean(amps[0::2][:4]); even=np.mean(amps[1::2][:4])
        if odd<.02*even: score-=5
        if best is None or score>best[0]+.0: best=(score,k,f)
    return best[1],best[2]
def zero_env(fs,x,win=.01):
    n=max(1,int(win*fs)); return np.sqrt(np.convolve(x*x,np.ones(n)/n,'same'))
