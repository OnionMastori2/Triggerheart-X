"""om.py - Onion Mastori, the model: built by code on Faintear's joints (y up, front +z)."""
import numpy as np, ctypes, json, math
from PIL import Image
import tex; R=tex.R
PID_=[]
P=[]   # (bone, tri 3x8)
sub=lambda *a: np.array(a,float)
def uv(reg,u,v):
    x,y,w,h=R[reg]; return (x+.8+u*(w-1.6))/256,(y+.8+v*(h-1.6))/256
CUR=[0]
def emit(b,vs,ns,ts):
    PID_.append(CUR[0])
    P.append((b,np.array([[*v,*n,*t] for v,n,t in zip(vs,ns,ts)],float)))
def norm(v): return v/(np.linalg.norm(v)+1e-9)
def loft(b,rings,reg,flat=False,cap=True,vr=(0,1),uvf=None,us=0,closed=True):
    """rings: list of (n,3); outward is away from the ring centres"""
    CUR[0]+=1
    G=np.array(rings,float); m,n=G.shape[:2]; C=G.mean(1)
    d=np.r_[0,np.cumsum(np.linalg.norm(np.diff(C,axis=0),axis=1))]; d=d/(d[-1] or 1)
    def T(i,j,p):
        if uvf: return uvf(p)
        r=reg[min(i,len(reg)-1)] if isinstance(reg,list) else reg
        return uv(r,((j/n+us)%1.0001),vr[0]+(vr[1]-vr[0])*d[i])
    F={}
    N=np.zeros_like(G)
    for i in range(m-1):
        for j in range(n):
            k=(j+1)%n; a,q,c,e=G[i,j],G[i,k],G[i+1,k],G[i+1,j]; f=np.cross(c-a,e-q)
            mid=(a+q+c+e)/4; o=mid-(C[i]+C[i+1])/2
            if f@o<0: f=-f
            f=norm(f); F[i,j]=f
            for x,y in((i,j),(i,k),(i+1,k),(i+1,j)): N[x,y]+=f
    N/=np.linalg.norm(N,axis=2,keepdims=True)+1e-9
    for i in range(m-1):
        for j in range(n):
            k=(j+1)%n; I=[(i,j),(i,k),(i+1,k),(i+1,j)]; t=[T(i,j,G[i,j]),T(i,j+1,G[i,k]),T(i+1,j+1,G[i+1,k]),T(i+1,j,G[i+1,j])]
            if isinstance(reg,list) and not uvf:
                r=reg[min(i,len(reg)-1)]; t=[uv(r,(j/n+us)%1.0001,0),uv(r,((j+1)/n+us)%1.0001,0),uv(r,((j+1)/n+us)%1.0001,1),uv(r,(j/n+us)%1.0001,1)]
            for s in((0,1,2),(0,2,3)):
                v=[G[I[x]] for x in s]
                if np.linalg.norm(np.cross(v[1]-v[0],v[2]-v[0]))<1e-7: continue
                emit(b,v,[F[i,j] if flat else N[I[x]] for x in s],[t[x] for x in s])
    if cap:
        for i,o in((0,C[0]-C[1]),(m-1,C[-1]-C[-2])):
            o=norm(o)
            if np.ptp(G[i],axis=0).max()<1e-3: continue
            for j in range(n):
                k=(j+1)%n; emit(b,[C[i],G[i,j],G[i,k]],[o]*3,[T(i,j,C[i]),T(i,j,G[i,j]),T(i,j+1,G[i,k])] if uvf else [uv(reg if isinstance(reg,str) else reg[0 if i==0 else -1],.5,.5)]*3)
def ell(cx,cy,cz,a,b,n=10,ax='y',sq=1.0,ph=0):
    """ring; for ax y: u=.5 at the front (+z)"""
    t=np.arange(n)/n*2*np.pi+ph; s,c=np.sin(t),np.cos(t); s=np.sign(s)*abs(s)**sq; c=np.sign(c)*abs(c)**sq
    if ax=='y': return np.stack([cx-a*s,cy+0*t,cz-b*c],1)
    if ax=='x': return np.stack([cx+0*t,cy+a*c,cz+b*s],1)
    return np.stack([cx-a*s,cy+b*c,cz+0*t],1)
def blade(b,pts,reg,w,th,edge=None,up=(0,1,0)):
    """diamond-section blade along pts, w widths (across), th thickness along up"""
    pts=np.array(pts,float); up=np.array(up,float); G=[]
    for i,p in enumerate(pts):
        d=norm(pts[min(i+1,len(pts)-1)]-pts[max(i-1,0)]); s=norm(np.cross(d,up)); u=norm(np.cross(s,d))
        G.append([p+s*w[i],p+u*th[i],p-s*w[i],p-u*th[i]])
    loft(b,G,reg,flat=True)
def box(b,c,h,reg,ch=.2,ax=1,top=None):
    """chamfered box; axis ax is the thin one; top = region planar-mapped on +ax face"""
    c=np.array(c,float); h=np.array(h,float); o=[k for k in range(3) if k!=ax]; e=ch
    base=[(-1,-1+e),(-1+e,-1),(1-e,-1),(1,-1+e),(1,1-e),(1-e,1),(-1+e,1),(-1,1-e)]
    def rg(y,s): 
        r=np.zeros((8,3)); 
        for i,(p,q) in enumerate(base): r[i,o[0]]=p*h[o[0]]*s; r[i,o[1]]=q*h[o[1]]*s; r[i,ax]=y*h[ax]
        return r+c
    loft(b,[rg(-1,.9),rg(-.6,1),rg(.6,1),rg(1,.9)],reg,flat=True)
    if top:
        for s in ((1,) if len(top)==1 else (1,-1)):
            r=rg(1.04*s,.86); n=np.zeros(3); n[ax]=s; m=c.copy(); m[ax]+=1.04*s*h[ax]
            f=top[0 if s>0 else 1]; q=lambda p:uv(f[0],.5+f[1]*(p-c)[f[2]]/h[f[2]]/1.74,.5+f[3]*(p-c)[f[4]]/h[f[4]]/1.74)
            for j in range(8): k=(j+1)%8; emit(b,[m,r[j],r[k]],[n]*3,[q(m),q(r[j]),q(r[k])])
def disc(b,c,r,reg='disc',n=20,th=.1,ax=1):
    o=[k for k in range(3) if k!=ax]; c=np.array(c,float); t=np.arange(n)/n*2*np.pi; g=np.zeros((n,3)); g[:,o[0]]=np.cos(t)*r; g[:,o[1]]=np.sin(t)*r; e=np.zeros(3); e[ax]=th
    loft(b,[c+g-e,c+g*1.04,c+g+e],'cyan',cap=False,flat=True)
    for s in(1,-1):
        for j in range(n):
            k=(j+1)%n; emit(b,[c+s*e,c+g[j]+s*e,c+g[k]+s*e],[e*s/th]*3,[uv(reg,.5,.5)]+[uv(reg,.5+.49*math.cos(t[q]),.5+.49*math.sin(t[q])) for q in(j,k)])
def mir(k0,bones):
    """mirror everything emitted since k0; bones: left->right"""
    n0=len(P); src=PID_[k0:n0]
    for (b,t),i in zip(list(P[k0:]),src):
        PID_.append(i+5000); q=t[::-1].copy(); q[:,0]*=-1; q[:,3]*=-1; P.append((bones.get(b,b),q))
SIRI,LA,LB,LC,LS=1,2,3,4,5; UA,UB,UC=10,11,12; MUNE,KUBI,ATAMA=16,17,18; PACK,BL,BR=19,20,21; TL=[22,23,24,25,26]; LOL=32
MIR={2:6,3:7,4:8,5:9,10:13,11:14,12:15,20:21,32:33}
# ---- torso
ty=lambda y:(3.35-y)/5.9
def tor(b,rs): loft(b,[ell(0,y,cz,a,d,14,'y',.9) for y,a,d,cz in rs],'torso',cap=False,vr=(ty(rs[0][0]),ty(rs[-1][0])))
tor(MUNE,[(3.3,.45,.42,-.05),(3.02,1.05,.62,-.05),(2.5,1.3,.88,0),(1.7,1.16,.86,.05),(.9,.84,.66,.03),(.3,.80,.6,0)])
tor(SIRI,[(.5,.80,.6,0),(-.2,.92,.68,0),(-1.0,1.14,.8,0),(-1.7,1.12,.82,0),(-2.4,.6,.6,0)])
# collar and belt
loft(MUNE,[ell(0,3.0,-.02,.86,.62,12),ell(0,3.45,-.02,.8,.62,12),ell(0,3.62,-.02,.62,.5,12)],'white',cap=False,vr=(.2,.6))
loft(SIRI,[ell(0,-.72,0,1.2,.86,12),ell(0,-.95,0,1.3,.95,12),ell(0,-1.2,0,1.26,.93,12)],'black',cap=False)
# handheld as chest core
box(MUNE,(0,2.05,.95),(.78,.36,.16),'blue',.3,2,[('hand',1,0,-1,1)])
box(SIRI,(0,-.96,.95),(.26,.2,.12),'cyan',.4,2)
k0=len(P)
# hip plates
blade(SIRI,[(1.05,-.8,.1),(1.55,-1.7,.15),(1.75,-3.3,.0)],'redarm',[.55,.72,.04],[.16,.16,.02],up=(1,.2,0))
# thigh, knee
loft(LA,[ell(.72,-1.7,.03,.62,.74,10),ell(.76,-2.7,.05,.72,.82,10),ell(.74,-4.2,.0,.6,.7,10),ell(.7,-5.6,-.1,.46,.55,10),ell(.69,-6.2,-.15,.42,.5,10)],'fur',vr=(0,1))
loft(LA,[ell(.76,-3.9,0,.7,.8,10),ell(.76,-4.15,0,.72,.82,10),ell(.76,-4.35,0,.66,.76,10)],'black',cap=False)
# boot: flared cuff, calf, ankle, paw
loft(LC,[ell(.72,-5.7,-.1,.72,.86,8,'y',.8),ell(.74,-6.4,-.12,.8,.92,8,'y',.8),ell(.76,-8.0,-.25,.96,1.1,8,'y',.8),ell(.74,-9.6,-.2,.72,.84,8,'y',.8),ell(.72,-11.0,-.1,.5,.58,8,'y',.8)],'white',flat=True)
blade(LC,[(.72,-5.0,.62),(.74,-6.2,1.0),(.75,-8.6,1.12),(.73,-10.8,.5)],'redarm',[.12,.62,.5,.1],[.1,.3,.22,.05],up=(0,0,1))
loft(LC,[ell(.72,-10.7,-.08,.56,.64,8),ell(.72,-11.0,-.06,.62,.7,8),ell(.72,-11.3,-.04,.56,.64,8)],'cyan',cap=False)
loft(LC,[ell(.72,-11.2,-.05,.5,.58,8),ell(.72,-11.9,.12,.66,.85,8),ell(.72,-12.7,.45,.78,.98,8),ell(.72,-13.3,.75,.6,.62,8)],'fur',vr=(.1,.8))
for s in(-.46,0,.46): blade(LC,[(.72+s,-12.7,.95),(.72+s*1.15,-13.6,1.2),(.72+s*1.2,-14.5,1.15)],'pure',[.17,.17,.01],[.17,.17,.01],up=(0,0,1))
# calf fin
blade(LS,[(1.5,-6.6,-.5),(2.3,-7.4,-.9),(2.5,-9.6,-1.5),(2.1,-11.8,-2.0)],['redarm','white','cyan'],[.25,.75,.6,.02],[.08,.22,.16,.02],up=(1,0,.3))
# arm (T pose, along x)
A=lambda x,a,b,cy=2.5:ell(x,cy,-.1,a,b,8,'x',.9)
loft(UA,[A(1.0,.4,.42,2.62),A(2.0,.42,.42,2.55),A(3.6,.32,.34,2.45)],'fur')
blade(UA,[(.75,3.1,-.1),(1.5,3.35,-.1),(2.4,3.0,-.1),(3.35,2.55,-.1)],['white','white','redarm'],[.45,.95,.8,.1],[.12,.4,.3,.05],up=(0,1,0))
blade(UA,[(1.3,3.5,-.35),(2.1,4.15,-.75),(3.0,4.75,-1.3)],'cyan',[.3,.24,.01],[.1,.09,.01],up=(-.5,1,0))
loft(UB,[A(3.4,.34,.36,2.44),A(3.8,.5,.54,2.44),A(5.0,.62,.66,2.42),A(5.55,.5,.54,2.42)],['black','white','redarm'],flat=True)
blade(UB,[(3.7,2.7,-.5),(3.3,2.9,-1.1),(2.2,3.1,-1.7)],'cyan',[.35,.25,.01],[.1,.08,.01],up=(0,1,0))
loft(UC,[A(5.45,.3,.34,2.42),A(5.9,.36,.48,2.42),A(6.4,.33,.5,2.4),A(6.6,.22,.4,2.38)],'fur')
for s in(-.38,-.02,.34): blade(UC,[(6.4,2.4,-.1+s),(6.9,2.36,-.1+s*1.2),(7.4,2.22,-.1+s*1.3)],['fur','pure'],[.14,.14,.01],[.15,.14,.01])
blade(UC,[(5.8,2.35,.3),(6.15,2.3,.68),(6.5,2.25,.85)],['fur','pure'],[.13,.12,.01],[.13,.11,.01])
mir(k0,MIR)
# ---- neck, head (bigger than theirs)
loft(KUBI,[ell(0,3.0,-.05,.4,.4,8),ell(0,3.9,-.0,.38,.38,8)],'black',cap=False)
HX,HY=0,5.05
def fuv(p): return uv('face',min(1,max(0,.5+(p[0])/3.9)),min(1,max(0,.5-(p[1]-HY+.12)/3.1)))
def hr(z,w,t,bt,n=16,sq=.92):  # ring in xy: half width, top, bottom
    a=np.arange(n)/n*2*np.pi; s=np.sin(a); c=np.cos(a); s=np.sign(s)*abs(s)**sq; c=np.sign(c)*abs(c)**sq
    return np.stack([-w*s,HY+np.where(c>0,c*t,c*bt),0*a+z],1)
loft(ATAMA,[hr(-1.7,.35,.5,.3),hr(-1.45,1.0,1.02,.8),hr(-.7,1.55,1.42,1.12),hr(.1,1.72,1.48,1.22)],'fur',cap=True,vr=(1,0))
loft(ATAMA,[hr(.1,1.72,1.48,1.22),hr(.65,1.58,1.3,1.14),hr(1.05,1.26,.98,1.0),hr(1.3,.9,.4,.9),hr(1.75,.66,.02,.86),hr(2.12,.48,-.14,.8),hr(2.3,.26,-.26,.68)],None,uvf=fuv)
# nose
loft(ATAMA,[ell(0,HY-.24,2.15,.24,.16,8,'z'),ell(0,HY-.25,2.38,.22,.15,8,'z'),ell(0,HY-.27,2.48,.1,.07,8,'z')],'black')
# visor: curved shell with eyes
def vis():
    CUR[0]+=1
    n=10; T=[]
    for i in range(n+1):
        f=i/n*2-1; x=1.42*math.sin(f*1.12)/math.sin(1.12); z=.72+.92*math.cos(f*1.25)
        h=.40*(1-.32*abs(f)**3); T.append(((x,HY+.42+h+.05,z-.16),(x,HY+.42+h*.8,z),(x,HY+.36-h*.8,z+.02),(x,HY+.36-h-.05,z-.12)))
    T=np.array(T); V=[0,.12,.88,1]
    for i in range(n):
        for j in range(3):
            q=[(i,j),(i+1,j),(i+1,j+1),(i,j+1)]; f=np.cross(T[i+1,j+1]-T[i,j],T[i,j+1]-T[i+1,j]); f=norm(f); f=f if f[2]>0 else -f
            ns=[]
            for (a,b) in q: fr=a/n*2-1; ns.append(norm(sub(math.sin(fr*1.1),(.8,.15,-.15,-.8)[b],math.cos(fr*1.1))))
            for s in((0,1,2),(0,2,3)): emit(ATAMA,[T[q[k]] for k in s],[ns[k] for k in s],[uv('visor',q[k][0]/n,V[q[k][1]]) for k in s])
vis()
k0=len(P)
# visor side pods, cheek tufts, fangs, ears
box(ATAMA,(1.66,HY+.38,.35),(.2,.42,.5),'cyan',.4,0); box(ATAMA,(1.8,HY+.38,.35),(.14,.25,.3),'black',.4,0)
for p in([(1.35,HY-.35,.45),(2.0,HY-.55,.2),(2.55,HY-.6,-.1)],[(1.3,HY-.7,.4),(1.8,HY-1.05,.15),(2.1,HY-1.4,-.1)]): blade(ATAMA,p,'fur' if p[0][1]>HY-.5 else 'pure',[.42,.3,.01],[.3,.18,.01],up=(0,0,1))
blade(ATAMA,[(.42,HY-.40,1.86),(.44,HY-.66,1.93),(.42,HY-1.0,1.9)],'pure',[.1,.1,.005],[.1,.09,.005],up=(0,0,1))
# ear: cupped blade; outside white->cyan, inside red panel, brown fur at the base
E0,E1=sub(1.0,HY+.75,-.1),sub(2.25,HY+3.75,-.55); d=E1-E0; sd=norm(np.cross(d,(0,0,1))); fr=norm(np.cross(sd,d)); fr=fr if fr[2]>0 else -fr
er=[]
for t,w,k in((0,.62,.3),(.22,.86,.36),(.5,.8,.3),(.78,.45,.18),(1,.01,.01)):
    m=E0+d*t; er.append([m+sd*w+fr*.08,m+fr*k*-.1+sd*w*.45,m-sd*w*.45-fr*k*.1,m-sd*w+fr*.08,m-sd*w*.7-fr*k*1.3,m-fr*k*2,m+sd*w*.7-fr*k*1.3])
loft(ATAMA,er,'ear',flat=True,vr=(1,0),cap=False)
G=[]
for t,w in((.03,.42),(.22,.58),(.45,.5),(.68,.03)): m=E0+d*t+fr*.12; G.append((m+sd*w,m-sd*w))
for i in range(3):
    a,b=G[i],G[i+1]; vv=[1-.62*i/3,1-.62*(i+1)/3]; q=[a[0],a[1],b[1],b[0]]; t=[uv('red',0,vv[0]),uv('red',1,vv[0]),uv('red',1,vv[1]),uv('red',0,vv[1])]
    for s in((0,1,2),(0,2,3)): emit(ATAMA,[q[k] for k in s],[fr]*3,[t[k] for k in s])
for x,y,x2,y2 in((.75,.95,1.0,2.05),(1.15,.85,1.55,1.95),(1.5,.6,2.35,1.35)): blade(ATAMA,[(x,HY+y-.25,.25),((x+x2)/2,HY+(y+y2)/2-.1,.3),(x2,HY+y2-.1,.12)],'brown',[.3,.24,.01],[.2,.14,.01],up=(0,0,1))
mir(k0,MIR)
# hair tuft
for p,w in(([(0,HY+1.2,.55),(-.2,HY+1.95,.55),(.0,HY+2.75,.1)],.4),([(.25,HY+1.2,.4),(.5,HY+1.8,.35),(.75,HY+2.2,-.1)],.34),([(-.25,HY+1.2,.45),(-.75,HY+1.65,.5),(-1.15,HY+1.75,.35)],.3),([(0,HY+1.25,-.2),(.1,HY+1.9,-.5),(.3,HY+2.3,-1.2)],.4)): blade(ATAMA,p,'fur',[w,w*.75,.01],[w*.6,w*.45,.01],up=(0,0,1))
# ---- back pack and wings
box(PACK,(0,1.6,-1.25),(.85,1.15,.6),'white',.3,2); box(PACK,(0,1.7,-1.95),(.5,.7,.25),'redarm',.3,2)
k0=len(P)
loft(PACK,[ell(.55,.75,-1.4,.3,.3,8,'z'),ell(.6,.65,-2.1,.42,.42,8,'z'),ell(.62,.6,-2.7,.5,.5,8,'z')],['metal','black']); loft(PACK,[ell(.62,.6,-2.72,.38,.38,8,'z'),ell(.62,.6,-2.5,.1,.1,8,'z')],'glow')
blade(BL,[(.8,2.2,-1.5),(2.2,3.6,-2.4),(4.2,5.6,-4.3),(6.2,7.0,-7.2)],['black','white','white'],[.3,.85,.7,.02],[.15,.24,.18,.02],up=(-.6,.7,.2))
blade(BL,[(2.6,3.55,-2.1),(4.5,5.5,-3.6),(6.4,6.9,-6.4)],'cyan',[.16,.2,.02],[.12,.1,.01],up=(-.6,.7,.2))
blade(BL,[(.8,1.3,-1.6),(2.4,.9,-2.8),(4.4,-.5,-4.8),(5.8,-2.4,-7.4)],['black','redarm','white'],[.25,.75,.62,.02],[.14,.22,.16,.02],up=(.3,1,.2))
mir(k0,MIR)
# ---- tail: five segments
TP=np.array([(0,-1.15,-.7),(0,-2.1,-2.2),(0,-2.6,-4.2),(0,-1.9,-6.3),(0,-.3,-8.0),(0,2.1,-8.9)]); TW=[.34,.95,1.4,1.5,1.12,.02]
def seg(i,p,w,d):
    d=norm(np.array(d,float)); u=norm(np.cross((1,0,0),d)); t=np.arange(12)/12*2*np.pi; r=w*(1+.10*np.cos(6*t)); return np.array(p)+np.outer(np.sin(t)*r,(1,0,0))+np.outer(np.cos(t)*r,u)
Tan=[TP[min(i+1,5)]-TP[max(i-1,0)] for i in range(6)]
for i in range(4): 
    m=(TP[i]+TP[i+1])/2; loft(TL[i],[seg(i,TP[i]-norm(Tan[i])*.15,TW[i]*.96,Tan[i]),seg(i,m,(TW[i]+TW[i+1])/2*1.04,TP[i+1]-TP[i]),seg(i,TP[i+1]+norm(Tan[i+1])*.1,TW[i+1]*.98,Tan[i+1])],'fur' if i<3 else 'tailtip',cap=True,vr=(0.05,.75) if i<3 else (0,.9))
m=(TP[4]+TP[5])/2; loft(TL[4],[seg(4,TP[4]-norm(Tan[4])*.1,1.1,Tan[4]),seg(4,m+sub(0,.0,-.15),.72,TP[5]-TP[4]),seg(4,TP[5],.01,TP[5]-TP[4])],'pure')
loft(TL[0],[seg(0,TP[0]+sub(0,-.1,-.15),.52,Tan[0]),seg(0,TP[0]+sub(0,-.3,-.5),.66,Tan[0]),seg(0,TP[0]+sub(0,-.5,-.8),.6,Tan[0])],['white','cyan'],flat=True)
for i in(1,2): blade(TL[i],[TP[i]+sub(0,TW[i]*.8,-.2),TP[i]+sub(0,TW[i]*1.25,-1.0),TP[i]+sub(0,TW[i]*1.35+.35,-2.0)],'white',[.5,.36,.02],[.18,.14,.02])
# ---- floating disc launchers: handheld + disc
k0=len(P); X=8.0; Y=.4; Z=1.0
box(LOL,(X,Y,Z),(1.35,.5,2.5),'blue',.42,1,[('hand',1,2,1,0),('hand',1,2,-1,0)])
for s in(-1,1): blade(LOL,[(X+s*1.45,Y,Z+2.2),(X+s*1.7,Y,Z+.4),(X+s*1.65,Y+.1,Z-2.2),(X+s*1.2,Y+.5,Z-4.6)],['white','redarm','white'],[.25,.42,.45,.02],[.35,.62,.55,.03])
box(LOL,(X,Y+.0,Z+2.9),(1.3,.62,.7),'white',.5,1); disc(LOL,(X,Y,Z+4.0),1.75)
for s in(-1,1): blade(LOL,[(X+s*1.2,Y,Z+2.6),(X+s*2.1,Y,Z+3.9),(X+s*1.7,Y,Z+6.2)],['redarm','cyan'],[.3,.36,.02],[.36,.3,.02])
loft(LOL,[ell(X,Y,Z-2.4,.5,.4,8,'z'),ell(X,Y,Z-3.4,.72,.5,8,'z')],'metal'); loft(LOL,[ell(X,Y,Z-3.42,.58,.38,8,'z'),ell(X,Y,Z-3.2,.1,.1,8,'z')],'glow')
mir(k0,MIR)
PID=PID_
assert len(PID)==len(P)
BO=np.array([b for b,_ in P]); TR=np.array([t for _,t in P])
if __name__=='__main__': print('triangles',len(TR),{int(b):int((BO==b).sum()) for b in sorted(set(BO))})
