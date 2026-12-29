import json,numpy as np
from scipy.optimize import least_squares
D=json.load(open('sus.json')); FS=48000
def peak_db(f,f0,q,g):
    # RBJ peaking section, magnitude in dB at 48 kHz
    A=10**(g/40); w0=2*np.pi*f0/FS; al=np.sin(w0)/(2*q); w=2*np.pi*f/FS; z=np.exp(-1j*w)
    b=(1+al*A)-2*np.cos(w0)*z+(1-al*A)*z*z; a=(1+al/A)-2*np.cos(w0)*z+(1-al/A)*z*z
    return 20*np.log10(np.abs(b/a))
def ar_from(r):
    a=np.linalg.solve([[1,r[1]],[r[1],1]],[r[1],r[2]]); return a
M={}
for ins,R in D.items():
    H=32; rows=[]
    for n,r in enumerate(R):
        top=max(r['A'][:12])
        for h in range(1,H+1):
            a=r['A'][h-1]
            if a>top-70 and h*r['f']<13000: rows.append((n,h,r['key'],h*r['f'],a))
    n,h,k,f,a=map(np.array,zip(*rows)); h=h.astype(int);n=n.astype(int)
    fb=np.geomspace(60,14000,95); nb=len(fb); bi=np.interp(np.log(f),np.log(fb),np.arange(nb)); lo=np.minimum(bi.astype(int),nb-2); w=bi-lo
    nr=len(R); K0=np.median(k); kk=(k-K0)/12
    # unknowns: gain per record, S0(h), S1(h), B(f)
    P=nr+H+H+nb; X=np.zeros((len(a),P)); i=np.arange(len(a))
    X[i,n]=1; X[i,nr+h-1]=1; X[i,nr+H+h-1]=kk; X[i,nr+2*H+lo]=1-w; X[i,nr+2*H+lo+1]=w
    reg=[]
    for j in range(H-2): v=np.zeros(P); v[nr+j:nr+j+3]=[1.2,-2.4,1.2]; v[nr]*=1; reg.append(v*(0 if j<3 else 1))
    for j in range(H-1): v=np.zeros(P); v[nr+H+j]=-2;v[nr+H+j+1]=2; reg.append(v)
    for j in range(H): v=np.zeros(P); v[nr+H+j]=.6; reg.append(v)
    for j in range(nb-2): v=np.zeros(P); v[nr+2*H+j:nr+2*H+j+3]=[.8,-1.6,.8]; reg.append(v)
    for j in range(nb): v=np.zeros(P); v[nr+2*H+j]=.25; reg.append(v)
    v=np.zeros(P); v[nr]=10; reg.append(v)
    Y=np.concatenate([a,np.zeros(len(reg))]); Z=np.vstack([X,np.array(reg)])
    # robust: two reweighted passes
    wgt=np.ones(len(Y))
    for _ in range(4):
        s=np.linalg.lstsq(Z*wgt[:,None],Y*wgt,rcond=None)[0]; res=Y[:len(a)]-X@s; wgt[:len(a)]=1/np.sqrt(1+(res/5)**2)
    S0=s[nr:nr+H]; S1=s[nr+H:nr+2*H]; B=s[nr+2*H:]; B=B-np.average(B,weights=np.interp(fb,np.unique(f),np.ones(len(np.unique(f))),left=0,right=0)+1e-3)
    lofi=min(r['f'] for r in R)*.95
    use=(fb>max(lofi,70))&(fb<12000)
    # body: up to 10 peaking sections, greedy then polished
    cur=np.zeros(use.sum()); par=[]; x=fb[use]; y=B[use]-np.median(B[use])
    off=np.median(B[use])
    for _ in range(10):
        e=y-cur; j=np.abs(e).argmax()
        par+= [np.log(x[j]),np.log(4.),float(np.clip(e[j],-12,12))]
        fun=lambda p: sum(peak_db(x,np.exp(p[c]),np.exp(p[c+1]),p[c+2]) for c in range(0,len(p),3))-y
        lb=[np.log(60),np.log(.6),-15]*(len(par)//3); ub=[np.log(13000),np.log(12),15]*(len(par)//3)
        par=list(least_squares(fun,np.clip(par,np.array(lb)+1e-6,np.array(ub)-1e-6),bounds=(lb,ub),max_nfev=60).x); cur=fun(par)+y
    # dynamics
    G=[(1,2),(3,6),(7,14),(15,24)]; by={}
    for r in R: by.setdefault(r['key'],[]).append(r)
    dif=[]
    for rs in by.values():
        lv=lambda r,g:10*np.log10(sum(10**(v/10) for v in r['A'][g[0]-1:g[1]])+1e-20)
        rs=sorted(rs,key=lambda r:lv(r,(5,20))-lv(r,(1,3)))
        if len(rs)>1: dif.append([lv(rs[-1],g)-lv(rs[0],g)-(lv(rs[-1],(1,24))-lv(rs[0],(1,24))) for g in G])
    dyn=np.clip(np.median(dif,0),-12,25) if dif else np.zeros(4)
    med=lambda f:float(np.median([v for v in map(f,R) if v is not None]))
    # linear prediction from the average autocorrelation implied by each record's AR(2)
    def rho(a1,a2):
        r1=a1/(1-a2) if abs(1-a2)>1e-6 else .99; r1=min(max(r1,-.999),.9995); return 1,r1,min(a1*r1+a2,.999)
    ar=[]
    for g in range(4):
        L=[rho(*r['ampAR'][g][:2]) for r in R if r['ampAR'][g]]
        ar.append(ar_from(np.mean(L,0)).tolist() if L else [1.7,-.8])
    sd=[float(np.median([r['ampSd'][g] for r in R if r['ampSd'][g] is not None] or [2])) for g in range(4)]
    df=44100/65536
    nz=[]
    for r in R:
        if r['key']>K0+14: continue
        tot=10*np.log10(sum(10**(v/10) for v in r['A'])); ff=np.array(r['N']); 
        if len(ff)<6: continue
        i=ff[:,0]<10000; nz.append((10*np.log10((10**(ff[i,1]/10)).sum()*r['f']/df)-tot))
    m=dict(kind='sec' if ins in('violins','violas','cellos') else 'solo',key0=float(K0),S0=(S0-S0.max()).round(1).tolist(),S1=S1.round(1).tolist(),eq=[[round(float(np.exp(par[c])),0),round(float(np.exp(par[c+1])),2),round(par[c+2],1)] for c in range(0,30,3)],
      dyn=np.round(dyn,1).tolist(),ar=np.round(ar,4).tolist(),sd=np.round(sd,2).tolist(),noise=round(float(np.median(nz)),1),attack=med(lambda r:r['attack']),rel=med(lambda r:r.get('rel60')),bloom=med(lambda r:r['bloom']))
    if m['kind']=='solo':
        q=lambda key,p:float(np.percentile([r[key] for r in R if key in r],p))
        L=[rho(*r['pitchAR'][:2]) for r in R if 'pitchAR' in r]
        m.update(vibHz=q('vibHz',50),vib=q('vibCents',70),vibVar=q('vibVar',50),pitchSd=q('pitchSd',40),pitchAr=np.round(ar_from(np.mean(L,0)),4).tolist())
    fit=res; print(ins,'residual dB %.1f'%np.median(np.abs(fit)),'eq err %.1f'%np.abs(cur-y).mean(),{k:v for k,v in m.items() if k not in('S1','eq')}); M[ins]=m
json.dump(M,open('fit.json','w'))
