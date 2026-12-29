# How fast struck and plucked notes die away: recording against synthesis, dB below the stroke
# after 0.25, 0.5, 1, 2 and 3 seconds.
import struct
from check_common import *
FILES={'piano':('Keys/Upright Nr1/*_f_RR1*',0,24,108),'harp':('Strings/Harp/*',46,24,104),'pizz':('Strings/Violin Section/Pizz/*v2_rr1*',45,55,96),'bpizz':('Strings/Solo Contrabass/Pizz/*',32,26,62)}
def fall(fs,x):
    n=fs//50;e=np.array([np.sqrt((x[i:i+n]**2).mean()) for i in range(0,len(x)-n,n)]);on=np.argmax(e>.2*e.max());e=20*np.log10(e/e[on:on+6].max()+1e-9)
    return [round(float(e[min(on+int(t*50),len(e)-4):][:4].mean())) for t in (.25,.5,1,2,3)]
for ins,(pat,pr,lo,hi) in FILES.items():
    R=[]
    for p in sorted(glob.glob(V+pat)):
        nm=name_pc(p)
        if nm is None or os.path.isdir(p): continue
        fs,x=read(p); x=x/np.abs(x).max(); on=np.argmax(np.abs(x)>.08); key,f=find_f0(fs,x[on+int(.03*fs):on+int(1.2*fs)],nm[0],lo,hi); R.append((round(key),fs,x))
    R.sort(key=lambda r:r[0])
    for key,fs,x in R[::max(1,len(R)//8)]:
        midi(T+'/k.mid',pr,key,4.5); render(4.4); f2,y=read(T+'/k.wav'); print(ins.ljust(6),key,'real',fall(fs,x),'synth',fall(f2,y))
