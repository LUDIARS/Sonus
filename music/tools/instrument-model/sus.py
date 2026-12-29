import sys,json
from common import *
INS={
 'violin':('Strings/Solo Violin/Arco Vib/*',55,100,'solo'),
 'violins':('Strings/Violin Section/susVib/*',55,96,'sec'),
 'violas':('Strings/Viola Section/susvib/*',48,88,'sec'),
 'cellos':('Strings/Cello Section/susvib/*',36,80,'sec'),
 'bass':('Strings/Solo Contrabass/SusVib/*',26,62,'solo'),
 'flute':('Woodwinds/Flute/*vib/*',60,98,'solo'),
 'oboe':('Woodwinds/Oboe/Vib/*',58,92,'solo'),
 'clarinet':('Woodwinds/Clarinet/susLong/*',48,94,'solo'),
 'bassoon':('Woodwinds/Bassoon/vib/*',34,74,'solo'),
 'horn':('Brass/F Horn/sus/*',34,80,'solo'),
 'trumpet':('Brass/Trumpet/sus*/*',52,86,'solo'),
 'trombone':('Brass/Tenor Trombone/*/*',34,74,'solo')}
H=40
def track_f0(fs,x,f):
    """instantaneous f0 every 5 ms from the strongest of the first harmonics"""
    t=np.arange(len(x))/fs; hop=int(fs*.005); num=0; den=0
    bw=min(f*.45,90)
    lp=signal.firwin(int(fs/bw*2)|1,bw,fs=fs)
    for h in (1,2,3,4):
        if h*f>fs*.4: break
        z=signal.fftconvolve(x*np.exp(-2j*np.pi*h*f*t),lp,'same')[::hop]
        d=np.angle(z[1:]*np.conj(z[:-1]))/(2*np.pi*.005)/h
        w=(np.abs(z[1:])*np.abs(z[:-1]))*h
        num=num+d*w; den=den+w
    return f+num/(den+1e-12)
def ar2(e):
    e=e-e.mean(); r=[(e[k:]*e[:len(e)-k]).mean() for k in range(3)]
    if r[0]<=0: return 0,0,0
    a=np.linalg.solve([[r[0],r[1]],[r[1],r[0]]],[r[1],r[2]]); s=max(r[0]-a@np.array(r[1:]),0)**.5
    return a[0],a[1],s
out={}
for ins,(pat,lo,hi,kind) in INS.items():
    recs=[]
    for p in sorted(glob.glob(V+pat)):
        nm=name_pc(p)
        if nm is None: print('skip',p); continue
        fs,x=read(p); pk=np.abs(x).max(); x=x/pk
        e=zero_env(fs,x,.03); on=np.argmax(e>.1*e.max()); steady=e[on:]>.25*e.max(); off=on+len(steady)-np.argmax(steady[::-1])
        if off-on<fs*.8: continue
        a=on+int(.35*(off-on)) if off-on<fs*1.5 else on+int(.4*fs); b=min(off-int(.1*fs),a+4*fs)
        seg=x[a:b]
        if len(seg)<fs*.5: continue
        key,f=find_f0(fs,seg,nm[0],lo,hi)
        f0=track_f0(fs,seg,f); f0=signal.medfilt(f0,3); fm=np.median(f0)
        n=1<<16; F,Px=signal.welch(seg,fs,nperseg=min(1<<14,len(seg)),nfft=n)
        A=[];N=[]
        half=.035 if kind=='sec' else .028
        for h in range(1,H+1):
            fc=h*fm
            if fc*1.05>fs/2*.95: A.append(-99); continue
            bw=max(half*fc,14) if h*fm*half<fm*.4 else fm*.4
            i=(F>fc-bw)&(F<fc+bw); A.append(10*np.log10(Px[i].sum()+1e-20))
            g=(F>fc+fm*.42)&(F<fc+fm*.58); N.append((fc+fm*.5,10*np.log10(np.median(Px[g])+1e-20)))
        r=dict(file=os.path.basename(p),key=key,f=float(fm),A=A,N=N,peak=float(pk),rms=float(np.sqrt((seg**2).mean())))
        # onset: when each group of harmonics gets to -4 dB of its steady level; release times
        if kind=='solo' and len(f0)>150:
            c=1200*np.log2(np.clip(f0,fm*.9,fm*1.1)/fm)[10:-10]
            W=np.abs(np.fft.rfft((c-c.mean())*np.hanning(len(c)),4096)); fr=np.fft.rfftfreq(4096,.005); i=(fr>3.5)&(fr<8.5); vf=fr[i][W[i].argmax()]
            bp=signal.butter(2,[max(vf-1.5,.5),vf+1.5],'bandpass',fs=200,output='sos'); vib=signal.sosfiltfilt(bp,c); vd=np.abs(signal.hilbert(vib))
            rest=c-vib; r.update(vibHz=float(vf),vibCents=float(np.median(vd)),vibVar=float(vd.std()/(np.median(vd)+1e-9)),pitchAR=[float(v) for v in ar2(rest)],pitchSd=float(rest.std()))
        # loudness of 4 harmonic groups every 5 ms
        G=[]
        t=np.arange(len(seg))/fs; hop=int(fs*.005); track=np.interp(np.arange(len(seg)),np.arange(len(f0))*hop,f0); ph=2*np.pi*np.cumsum(track)/fs
        bw=min(fm*.4,60); lp=signal.firwin(int(fs/bw*2)|1,bw,fs=fs)
        for gr in ((1,2),(3,6),(7,14),(15,24)):
            s=0
            for h in range(gr[0],gr[1]+1):
                if h*fm>fs*.42: break
                s=s+np.abs(signal.fftconvolve(seg*np.exp(-1j*h*ph),lp,'same')[::hop])**2
            if np.ndim(s)==0: G.append(None); continue
            G.append(10*np.log10(s+1e-14)[15:-15])
        r['ampAR']=[]; r['ampSd']=[]
        for g in G:
            if g is None or len(g)<100: r['ampAR'].append(None); r['ampSd'].append(None); continue
            hp=signal.butter(1,.6,'highpass',fs=200,output='sos'); d=signal.sosfiltfilt(hp,g)
            r['ampAR'].append([float(v) for v in ar2(d)]); r['ampSd'].append(float(d.std()))
        # whole-note times
        env=20*np.log10(zero_env(fs,x,.012)+1e-6); lev=20*np.log10(r['rms']+1e-9)
        i6=on+np.argmax(env[on:]>lev-3); r['attack']=float((i6-np.argmax(env>lev-25))/fs)
        tail=env[off:]; 
        if len(tail)>fs*.15:
            m=tail[:int(.6*fs)]; tt=np.arange(len(m))/fs; ok=m>m[0]-30; s=np.polyfit(tt[ok],m[ok],1)[0]; r['rel60']=float(-60/s) if s<0 else None
        r['bloom']=float(20*np.log10(np.sqrt((x[on+int(.6*fs):on+int(1.*fs)]**2).mean()+1e-12)/np.sqrt((x[on+int(.1*fs):on+int(.25*fs)]**2).mean()+1e-12)))
        recs.append(r)
    out[ins]=recs
    md=lambda k:np.round(np.median([r[k] for r in recs if r.get(k) is not None]) if any(r.get(k) is not None for r in recs) else np.nan,3)
    print(ins,len(recs),'keys',sorted({r['key'] for r in recs}),'attack',md('attack'),'rel60',md('rel60'),'bloom',md('bloom'),'vib',md('vibHz'),md('vibCents'),md('vibVar'),'pSd',md('pitchSd'))
    print('   ampSd',[np.round(np.median([r['ampSd'][g] for r in recs if r['ampSd'][g] is not None] or [np.nan]),2) for g in range(4)],'AR',[np.round(np.median([r['ampAR'][g] for r in recs if r['ampAR'][g] is not None] or [[np.nan]*3],axis=0),3).tolist() for g in range(2)], flush=True)
json.dump(out,open('sus.json','w'))
