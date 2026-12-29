import json,numpy as np
M=json.load(open('fit.json'));S=json.load(open('struck.json'));D=json.load(open('drums.json'))
o=[]
import os
ADJ=json.load(open('adj.json')) if os.path.exists('adj.json') else {}   # check.py --fit
def fl(v): 
    s='%.5g'%v
    return s+('f' if '.' in s or 'e' in s else '.0f')
def arr(v): return '{'+', '.join(fl(x) for x in v)+'}'
name=dict(violin='Violin',violins='Violins',violas='Violas',cellos='Cellos',bass='Contrabass',flute='Flute',oboe='Oboe',clarinet='Clarinet',bassoon='Bassoon',horn='Horn',trumpet='Trumpet',trombone='Trombone')
for k,n in name.items():
    m=M[k]
    if k in ADJ:
        f=440*2**((m['key0']-69)/12)*np.arange(1,len(m['S0'])+1); m['S0']=np.array(m['S0'])+np.interp(np.log(f),np.log(ADJ[k][0]),ADJ[k][1]); m['S0']=(m['S0']-m['S0'].max()).tolist()
    sec=m['kind']=='sec'; v=M['violin']
    ar=(v if sec else m)['ar']; sd=(v if sec else m)['sd']
    A=[]
    for (a1,a2),s in zip(ar,sd):
        a2=max(a2,-.95); a1=min(a1,(1-a2)*.985); r1=a1/(1-a2); r2=a1*r1+a2; A+= [a1,a2,s*np.sqrt(max(1-a1*r1-a2*r2,0))]
    q=v if k in('violas','violins','cellos') else m
    p1,p2=q['pitchAr']; r1=p1/(1-p2); r2=p1*r1+p2; ps=min(q['pitchSd'],4)*.8*np.sqrt(max(1-p1*r1-p2*r2,0))
    eq=[e for e in m['eq'] if abs(e[2])>.6]; eq+= [[1000,1,0]]*(10-len(eq))
    vib={'clarinet':0,'horn':0,'trombone':3,'trumpet':8,'bass':6,'bassoon':5}.get(k,(v if sec else m)['vib']*1.25)
    hz=5.0 if k in('clarinet','horn') else q['vibHz']
    o.append(f"const PlayedModel k{n} = {{\n    {fl(m['key0'])},\n    {arr(m['S0'])},\n    {arr(m['S1'])},\n    {{"+', '.join('{'+', '.join(fl(z) for z in e)+'}' for e in eq)+f"}},\n    {arr(np.clip(m['dyn'],-6,14))}, {{"+', '.join(arr(A[i:i+3]) for i in range(0,12,3))+f"}},\n    {arr([p1,p2,ps])}, {fl(hz)}, {fl(vib)}, {fl(min(q['vibVar'],.6))}, {fl(m['noise'])}, {fl(m['attack'])}, {fl(max(m['bloom'],0))}, {fl(m['rel'])}}};")
sk=dict(piano='Piano',harp='Harp',pizz='ViolinPizzicato',cpizz='CelloPizzicato',bpizz='BassPizzicato',glock='Glockenspiel',marimba='Marimba',xylo='Xylophone',timpani='Timpani')
for k,n in sk.items():
    R=S[k]; NP=max(len(r['p']) for r in R); NP=min(NP,16); keys=np.array([r['key'] for r in R]); 
    nodes=np.linspace(keys.min(),keys.max(),6 if len(R)>=8 else 4 if k=='glock' else 2)
    # decay: log T = a + b key + c log k, robust, from partials well above the noise
    X=[];Y=[];Z=[]
    for r in R:
        for i,q in enumerate(r['p']):
            if q[1]>-32 and .05<q[2]<25: X.append([1,(r['key']-60)/12,np.log(i+1)]);Y.append(np.log(q[2]));Z.append(np.log(min(q[3],25)))
    X=np.array(X);Y=np.array(Y);Z=np.array(Z)
    def rob(y):
        w=np.ones(len(y))
        for _ in range(12): c=np.linalg.lstsq(X*w[:,None],y*w,rcond=None)[0]; w=1/np.sqrt(np.abs(y-X@c)+.05)
        return c
    c1,c2=rob(Y),rob(Z); c2=np.maximum(c2,[c1[0]+.1,-9,-9])
    if k=='timpani': c1,c2=np.array([np.log(1.4),-.4,-.35]),np.array([np.log(3.6),-.4,-.35])   # four drums are too few to fit
    if k=='glock': c1[0],c2[0]=np.log(9.),np.log(12.)
    L=[];
    for nd in nodes:
        row=[]
        for i in range(NP):
            v=[(r['p'][i][1],np.exp(-.5*((r['key']-nd)/6)**2)) for r in R if len(r['p'])>i]
            row.append(sum(a*b for a,b in v)/sum(b for _,b in v)-0 if v and sum(b for _,b in v)>.05 else -60)
        mx=max(row); L.append([a-mx for a in row]+[-60]*(16-NP))
    ratio=[float(np.median([r['p'][i][0] for r in R if len(r['p'])>i])) if k in('glock','marimba','xylo','timpani') else i+1 for i in range(NP)]+[1]*(16-NP)
    Bk=np.array([[1,(r['key']-60)/12] for r in R]); bl=np.log(np.array([max(r['B'],2e-5) for r in R])); bc=np.linalg.lstsq(Bk,bl,rcond=None)[0]
    harm=k not in('glock','marimba','xylo','timpani')
    print(k,'T1 %.2f oct %.2f k %.2f'%(np.exp(c1[0]),c1[1],c1[2]),'T2 %.2f'%np.exp(c2[0]),'B',np.exp(bc[0]))
    o.append(f"const StruckModel k{n} = {{\n    {NP}, {len(nodes)}, {fl(nodes[0])}, {fl(nodes[1]-nodes[0])},\n    {{"+',\n     '.join(arr(r) for r in L+[[-60]*16]*(6-len(L)))+f"}},\n    {arr(ratio)},\n    {fl(np.exp(bc[0]) if harm else 0)}, {fl(np.clip(bc[1],0,1.2))}, {arr(c1)}, {arr(c2)}}};")
for k,m in D.items():
    P=m['p']+[[0,-99,1]]*(5-len(m['p']))
    top=max(b[0] for b in m['b']); ed=np.geomspace(60,16000,11); m['b']=[list(b) for b in m['b']]
    for q in m['p']:      # what a tone explains is not noise as well
        for i in range(10):
            if ed[i]<=q[0]<ed[i+1] and q[1]>m['b'][i][0]-9: m['b'][i][0]-=9
    o.append(f"const DrumModel k{k[0].upper()+k[1:]}Hit = {{\n    {arr([b[0]-top for b in m['b']])},\n    {arr([b[1] for b in m['b']])},\n    {{"+', '.join(arr([p[0],p[1]-top if p[0] else -99,p[2]]) for p in P)+"}};")
open('tables.inc','w').write('\n\n'.join(o)); print(len('\n'.join(o)))
