import sys,json,subprocess
from check_common import *
D=json.load(open('sus.json'))
def bands(fs,x):
    F,P=signal.welch(x,fs,nperseg=8192); ed=np.geomspace(150,12000,19); return np.array([10*np.log10(P[(F>=a)&(F<b)].sum()+1e-14) for a,b in zip(ed[:-1],ed[1:])])
def shape(fs,x):
    e=zero_env(fs,x,.03); on=np.argmax(e>.1*e.max()); a=on+int(.5*fs); seg=x[a:a+int(1.8*fs)]
    rms=lambda u,v:20*np.log10(np.sqrt((x[on+int(u*fs):on+int(v*fs)]**2).mean()+1e-12))
    b=signal.butter(2,[150,8000],'bandpass',fs=fs,output='sos'); env=20*np.log10(zero_env(fs,seg,.02)[::int(.005*fs)]+1e-6); env=signal.sosfiltfilt(signal.butter(1,.6,'highpass',fs=200,output='sos'),env)[20:-20]
    return bands(fs,seg),rms(.6,1.)-rms(.1,.25),env.std()
from sus_files import FILES
BIAS={}
for ins,(pat,pr,keys) in FILES.items():
    d=[];bl=[];sd=[]
    for r in D[ins]:
        if not keys[0]<=r['key']<=keys[1]: continue
        p=(glob.glob(V+pat.rsplit('/',1)[0]+'/'+glob.escape(r['file'])) or [None])[0]
        if p is None: continue
        fs,x=read(p); A,ba,sa=shape(fs,x)
        midi(T+'/k.mid',pr,r['key'])
        render(4)
        fs,y=read(T+'/k.wav');B,bb,sb=shape(fs,y)
        f0=440*2**((r['key']-69)/12); ed=np.geomspace(150,12000,19); w=(A>A.max()-45)&np.array([np.floor(b/f0*1.01)>np.floor(a/f0*.99) for a,b in zip(ed[:-1],ed[1:])]); A=A-10*np.log10((10**(A/10)).sum()); B=B-10*np.log10((10**(B/10)).sum()); d.append(np.where(w,B-A,np.nan)); bl.append((ba,bb)); sd.append((sa,sb))
    d=np.array(d); BIAS[ins]=np.nan_to_num(np.nanmean(d,0)).tolist(); print(ins.ljust(9),'spectrum |err| %.1f dB'%np.nanmean(np.abs(d)),'bias',np.nan_to_num(np.nanmean(d,0)).round(0).astype(int).tolist(),'bloom real/synth',np.median(bl,0).round(1),'wander',np.median(sd,0).round(1))

if '--fit' in sys.argv:   # hand the average error back to the harmonics
    import os
    adj=json.load(open('adj.json')) if os.path.exists('adj.json') else {}
    c=np.sqrt(np.geomspace(150,12000,19)[:-1]*np.geomspace(150,12000,19)[1:])
    for k,b in BIAS.items():
        a=adj.get(k,[[float(x) for x in c],[0]*18]); a[1]=[float(np.clip(o-.7*x,-9,9)) for o,x in zip(a[1],b)]; adj[k]=a
    json.dump(adj,open('adj.json','w'))
