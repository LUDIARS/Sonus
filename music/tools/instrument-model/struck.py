import json
from common import *
INS={
 'piano':('Keys/Upright Nr1/*_f_RR1*',24,108,None,16),
 'harp':('Strings/Harp/*',24,104,None,12),
 'pizz':('Strings/Violin Section/Pizz/*v2_rr1*',55,96,None,12),
 'cpizz':('Strings/Cello Section/pizzT/*',36,80,None,12),
 'bpizz':('Strings/Solo Contrabass/Pizz/*',26,62,None,12),
 'glock':('Percussion/Glock/*',72,110,[1,2.71,5.2,8.4],4),
 'marimba':('Percussion/Marimba/*',36,98,[1,3.95,9.6],3),
 'xylo':('Percussion/Xylo/*',60,110,[1,3,6.1],3),
 'timpani':('Percussion/Timpani/*v4_rr1*',36,60,[1,1.5,1.98,2.44,2.9],5)}
out={}
for ins,(pat,lo,hi,ratios,NP) in INS.items():
    seen={}
    for p in sorted(glob.glob(V+pat)):
        if os.path.isdir(p): continue
        fs,x=read(p); pk=np.abs(x).max(); x=x/pk
        on=np.argmax(np.abs(x)>.08); y=x[on:on+int(6*fs)]
        nm=name_pc(p); seg=y[int(.03*fs):int(1.2*fs)]
        n=1<<18; S=np.abs(np.fft.rfft(seg*np.hanning(len(seg)),n)); df=fs/n
        if ratios is None:
            if nm is None: continue
            key,f=find_f0(fs,seg,nm[0],lo,hi)
            i=np.arange(int(f*.965/df),int(f*1.035/df)); f=i[S[i].argmax()]*df if S[i].max()>.02*S.max() else f
        else:
            a,b=int(440*2**((lo-69)/12)/df),int(440*2**((hi-69)/12)/df)
            f=(a+S[a:b].argmax())*df; key=69+12*np.log2(f/440)
        B=0; P=[]
        ks=range(1,NP+1)
        for k in ks:
            r=ratios[k-1] if ratios else k*np.sqrt(1+B*k*k)
            w=.06 if ratios else max(.012,.35/k/8)
            i=np.arange(int(f*r*(1-w)/df),int(f*r*(1+w)/df)+2)
            if f*r*(1+w)>fs*.45 or len(i)==0: break
            j=i[S[i].argmax()]; fk=j*df
            if ratios is None and k>=3: # stiffness follows the partials found so far
                b=max(((fk/(k*f))**2-1)/(k*k),0); B=.7*B+.3*min(b,2e-3)
            # its decay
            t=np.arange(len(y))/fs; bw=min(max(f*.3,12),60); lp=signal.firwin(int(fs/bw*2)|1,bw,fs=fs)
            e=20*np.log10(np.abs(signal.fftconvolve(y*np.exp(-2j*np.pi*fk*t),lp,'same'))[::int(fs*.01)]+1e-7)
            m=int(e[:12].argmax()); top=e[m]; z=e[m:]; tt=np.arange(len(z))*.01; floor=np.median(z[-30:])+6
            end=np.argmax(z<max(floor,top-45)) or len(z); end=max(end,8)
            q=min(end,max(8,int(end*.35))); s1=np.polyfit(tt[:q],z[:q],1)[0]; s2=np.polyfit(tt[q//2:end],z[q//2:end],1)[0] if end-q//2>8 else s1
            T1=float(np.clip(-60/min(s1,-1.5),.03,40)); T2=float(np.clip(-60/min(s2,-1.5),.03,40))
            P.append([fk/f,float(top+6),T1,max(T2,T1)])
        if not P: continue
        mx=max(q[1] for q in P); P=[[round(a,4),round(b-mx,1),round(c,2),round(d,2)] for a,b,c,d in P]
        # the noise of the stroke: energy in the first 30 ms that the partials do not explain
        head=y[:int(.03*fs)]; 
        k=round(float(key),1)
        if k in seen and ins!='timpani': continue
        seen[k]=dict(key=k,B=B,p=P)
    out[ins]=[seen[k] for k in sorted(seen)]
    print(ins,len(out[ins]),'keys',[r['key'] for r in out[ins]]); 
    for r in out[ins][::max(1,len(out[ins])//3)]: print('   ',r['key'],'B %.5f'%r['B'],[(q[0],q[1],q[2],q[3]) for q in r['p'][:6]])
json.dump(out,open('struck.json','w'))
