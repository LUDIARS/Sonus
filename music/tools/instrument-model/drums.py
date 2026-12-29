import json
from common import *
F={'snare':'Snare2-HitSN_v9_rr1_Sum','snareSoft':'Snare2-HitSN_v7_rr1_Sum','crash':'cymbal-crash1_ff_rr1','ride':'susCymb1-hitstick_f_rr1','bell':'susCymb1-hit-bell_fff','tambourine':'Tamb1-Hit_v2_rr1_Sum','sleigh':'Sleighbells_Hit_v1_rr1_Mid','claves':'Claves1_Hit_v3_rr1_Sum','conga':'Conga-HitN_v3_rr1_Sum','tumba':'Tumba-HitN_v3_rr1_Sum','bassdrum':'BDrumNewhit_v7_rr1_Sum'}
ed=np.geomspace(60,16000,11); out={}
for n,f in F.items():
    fs,x=read(V+'Percussion/'+f+'.wav'); x/=np.abs(x).max(); on=max(np.argmax(np.abs(x)>.1)-int(.001*fs),0); y=x[on:on+5*fs]
    B=[]
    for a,b in zip(ed[:-1],ed[1:]):
        z=signal.sosfilt(signal.butter(2,[a,min(b,fs*.49)],'bandpass',fs=fs,output='sos'),y); e=20*np.log10(zero_env(fs,z,.012)[::int(.005*fs)]+1e-7)
        m=int(e[:20].argmax()); t=np.arange(len(e)-m)*.005; q=e[m:]; fl=np.median(q[-40:])+5; end=np.argmax(q<max(fl,q[0]-40)) or len(q); end=max(end,6)
        s=np.polyfit(t[:end],q[:end],1)[0]; B.append([round(float(q[0]),1),round(float(np.clip(-60/min(s,-4),.02,12)),2)])
    # tonal peaks standing out of the bands
    N=1<<17; S=20*np.log10(np.abs(np.fft.rfft(y[:int(1.0*fs)]*np.hanning(2*int(1.0*fs))[int(1.0*fs):][:len(y[:int(1.0*fs)])],N))+1e-9); df=fs/N
    bg=signal.medfilt(S[::8],151); bg=np.interp(np.arange(len(S)),np.arange(len(bg))*8,bg); d=S-bg; pk,_=signal.find_peaks(d[:int(6000/df)],height=11,distance=int(25/df)); pk=pk[np.argsort(-S[pk])][:5]
    P=[]
    t=np.arange(len(y))/fs
    for j in sorted(pk):
        lp=signal.firwin(int(fs/40*2)|1,40,fs=fs); e=20*np.log10(np.abs(signal.fftconvolve(y*np.exp(-2j*np.pi*j*df*t),lp,'same'))[::int(fs*.005)]*2+1e-7)
        m=int(e[:20].argmax()); q=e[m:]; end=np.argmax(q<max(q[0]-30,np.median(q[-40:])+6)) or len(q); end=max(end,6); s=np.polyfit(np.arange(end)*.005,q[:end],1)[0]
        P.append([round(j*df,1),round(float(e[m]),1),round(float(np.clip(-60/min(s,-4),.03,10)),2)])
    out[n]=dict(b=B,p=P); print(n,B,P)
json.dump(out,open('drums.json','w'))
