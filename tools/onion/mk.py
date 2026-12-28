"""mk.py - packs him: tools/enhanced/onion.dat, and with a MUGEN .snd as argument onion_voices.dat.
Needs numpy, scipy, opencv, pillow, cairocffi, gcc and rig.json (python rig.py <PS2 iso>)."""
import numpy as np, struct, sys, json, wave
import os
HERE=os.path.dirname(os.path.abspath(__file__)); OUT=os.path.join(HERE,'..','enhanced'); sys.path.insert(0,OUT)
import art, om, view, ninja
from PIL import Image
SC=.94*1.2; ID=0x4F4E0000
# ---- meshes: triangles to strips, per joint
def strips(T):
    """T: list of 3 vertex keys, same winding -> [(reversed, keys)]"""
    E={}; 
    for i,t in enumerate(T):
        for k in range(3): E.setdefault((t[k],t[(k+1)%3]),[]).append(i)
    used=[0]*len(T); out=[]
    def grow(a,b,c,first):
        S=[a,b,c]; U=[first]; loc={first}
        while 1:
            # next triangle holds edge (S[-2],S[-1]) in the winding that a strip needs
            e=(S[-1],S[-2]) if len(S)%2 else (S[-2],S[-1])
            nx=[i for i in E.get(e,()) if not used[i] and i not in loc]
            if not nx: return S,U
            i=nx[0]; t=T[i]; w=[x for x in t if x not in e]
            if len(w)!=1: return S,U
            S.append(w[0]); U.append(i); loc.add(i)
    for i in range(len(T)):
        if used[i]: continue
        best=None
        for k in range(3):
            q=grow(T[i][k],T[i][(k+1)%3],T[i][(k+2)%3],i)
            if best is None or len(q[1])>len(best[1]): best=q
        for j in best[1]: used[j]=1
        out.append((False,best[0]))
    return out
AT=np.array(Image.open('atlas.png').convert('RGB')).astype(int)
def model(k,textured):
    t=om.TR[om.BO==k]
    if not len(t): return None
    c=np.linalg.inv(view.B0[k]) if k<22 or 26<k<32 else None
    if c is None: c=np.eye(4); c[:3,3]=-art.C[k]
    V={}; runs={}; keys={}
    for q in t:
        p=(q[:,:3]@c[:3,:3].T+c[:3,3])*SC; n=q[:,3:6]@c[:3,:3].T; n/=np.linalg.norm(n,axis=1,keepdims=True)+1e-9
        if np.cross(p[1]-p[0],p[2]-p[0])@n.sum(0)<0: p,n,u=p[::-1],n[::-1],q[::-1,6:]
        else: u=q[:,6:]
        ks=[]
        for a in range(3):
            v=tuple(np.round(p[a],4))+tuple(np.round(n[a],2)); i=V.setdefault(v,len(V)); ks.append((i,round(float(u[a,0])*256)/256,round(float(u[a,1])*256)/256) if textured else (i,0,0))
        if len({x[0] for x in ks})<3: continue
        if textured: key=0
        else: m=u.mean(0)*256; r=AT[int(m[1]),int(m[0])]; key=tuple(int(x)//40*40+20 for x in r); key=tuple(min(255,x) for x in key)
        runs.setdefault(key,[]).append(tuple(ks))
    vs=np.array(list(V)); lo,hi=vs[:,:3].min(0),vs[:,:3].max(0); mid=(lo+hi)/2; far=float(np.linalg.norm(vs[:,:3]-mid,axis=1).max()); poly=b''; ns=nt=0
    for n,(key,T) in enumerate(runs.items()):
        st=strips(T); ns+=len(st); nt+=len(T)
        poly+=ninja.material((255,255,255) if textured else key,not n)
        if textured: poly+=struct.pack('<2H',0x0408,0x4000)
        for a in range(0,len(st),400): poly+=ninja.strips(st[a:a+400],textured)
    d=ninja.vertices([tuple(v) for v in vs]); poly+=struct.pack('<H',255); poly+=bytes(-len(poly)&3)
    return struct.pack('<4f2I',*mid,far,len(d),len(poly))+d+poly,len(vs),nt,ns
F={}
for base,tx in((0x1000,1),(0x2000,0)):
    tot=np.zeros(3,int)
    for k in range(34):
        m=model(k,tx)
        if m: F[base+k]=m[0]; tot+=m[1:]
    print('model',hex(base),'vertices, triangles, strips',tot)
F[0x3000]=struct.pack('<15f',*[float(x) for k in om.TL for x in art.C[k]])
# ---- textures and pictures
def rgba(im): a=np.array(im.convert('RGBA')); return [bytes(int(v) for v in p) for p in a.reshape(-1,4)]
O=art.pictures()
def tex(n,im,f): F[n]=ninja.pvr(ID+n,im.width,im.height,rgba(im),f)
tex(0x711,Image.open('atlas.png'),1); w=Image.new('RGB',(32,32),(255,255,255)); tex(0x712,w,1); tex(0x713,O['disc'],2)
tex(0x900,O['select'],0); tex(0x904,O['portrait'],2); tex(0x901,O['name'],2); tex(0x902,O['icon'],0); tex(0x903,O['rank'],2)
for i,p in enumerate(O['clear']): tex(0x6A0+i,p,1)
def pack(out):
    h,b,o=b'FAI1'+struct.pack('<I',len(out)),b'',8+12*len(out)
    for n,d in sorted(out.items()): d=d+bytes(-len(d)&31); h+=struct.pack('<3I',n,o+len(b),len(d)); b+=d
    return h+b
d=pack(F); open(os.path.join(OUT,'onion.dat'),'wb').write(d); print('onion.dat',len(d))
# ---- voices: ADX, one channel, 22050 Hz
def adx(x,rate):
    c1,c2=6687,-2729 if rate<=40000 else -3342; x=np.clip(x*32767,-32768,32767).astype(int); x=np.r_[x,np.zeros(-len(x)%32,int)]; h1=h2=0; out=bytearray()
    for b in range(0,len(x),32):
        s=x[b:b+32]; best=None
        # scale from an open-loop estimate, raised until nothing clips
        p1=h1;p2=h2;mx=1
        for v in s: mx=max(mx,abs(v-((c1*p1+c2*p2)>>12))); p2=p1;p1=int(v)
        sc=max(1,mx//7+1)
        for tr in range(6):
            a1,a2=h1,h2; nb=[]; bad=0
            for v in s:
                pr=(c1*a1+c2*a2)>>12; q=int(round((v-pr)/sc)); bad|=q>7 or q<-8; q=max(-8,min(7,q)); r=max(-32768,min(32767,q*sc+pr)); a2=a1;a1=int(r); nb.append(q&15)
            if not bad: break
            sc=int(sc*1.15)+1
        h1,h2=a1,a2; sc=min(sc,0x1000*8-1); out+=struct.pack('>H',sc-1)+bytes(nb[i]<<4|nb[i+1] for i in range(0,32,2))
    head=struct.pack('>2H4B2I',0x8000,0x20,3,18,4,1,rate,len(x))+struct.pack('>H2BI',500,3,0,0)+bytes(8)
    head=head[:0x20-2]+bytes(max(0,0x1E-len(head)))+b'(c)CRI'
    return head+bytes(out)+b'\x80\x01'+struct.pack('>H',14)+bytes(14)
if len(sys.argv)<2: sys.exit('no voice pack given: onion_voices.dat stays as it is')
from snd_file import read,dec; from scipy.signal import resample_poly; from math import gcd
D=read(sys.argv[1])
# in the game's order: chosen, looked at, hit, hit, hit with no ship left, next ship, the last one, power up, full power,
# four for a thrown enemy, bomb, the last bomb, a bomb found
ORDER='81,98 81,74 51,1 81,67 81,60 81,88 81,77 81,84 81,78 81,16 81,89 81,91 81,46 81,41 81,83 81,25'.split()
V={}
for n,s in enumerate(ORDER):
    f,a=dec(D[tuple(map(int,s.split(',')))]); x=np.frombuffer(a[:len(a)//2*2],np.int16).astype(float)/32768
    if f[1]==2: x=x[:len(x)//2*2].reshape(-1,2).mean(1)
    k=gcd(22050,f[2]); x=resample_poly(x,22050//k,f[2]//k); w=441; e=np.sqrt(np.add.reduceat(x**2,range(0,len(x),w))/w); q=np.where(e>.03*max(e))[0]; x=x[max(0,q[0]-2)*w:(q[-1]+4)*w]
    v=e[e>.3*e.max()]; x=np.clip(x*.2/np.sqrt((v**2).mean()),-.98,.98); V[0xA00+n+1]=adx(x,22050)
d=pack(V); open(os.path.join(OUT,'onion_voices.dat'),'wb').write(d); print('voices',len(V),len(d))
