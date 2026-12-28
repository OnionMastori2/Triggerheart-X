"""view.py - poses the model and draws a plain preview of it (python view.py: v.png)."""
import os
HERE = os.path.dirname(os.path.abspath(__file__))
os.chdir(HERE)
for n in ('ras','ras2'):
    if not os.path.exists(n+'.so'): os.system('gcc -O3 -march=native -ffast-math -shared -fPIC %s.c -o %s.so -lm'%(n,n))
import numpy as np, ctypes, math, json, sys
from PIL import Image
import om
L=ctypes.CDLL('./ras.so'); AT=np.ascontiguousarray(np.array(Image.open('atlas4.png').convert('RGB')))
rig=json.load(open(os.path.join(HERE,'rig.json')))
def mat(q):
    h,p,b=-q[3],-q[4],q[5]; c,s=math.cos,math.sin
    M=np.eye(4); M[:3,:3]=np.array([[c(h),0,s(h)],[0,1,0],[-s(h),0,c(h)]])@np.array([[1,0,0],[0,c(p),-s(p)],[0,s(p),c(p)]])@np.array([[c(b),-s(b),0],[s(b),c(b),0],[0,0,1]]); M[:3,3]=q[0],q[1],-q[2]; return M
base=rig['FAIS08']; PAR=list(base['parent']); REST=[mat((*r[0],*r[1])) for r in base['rest']]
def world(L):
    W=[None]*len(L)
    def g(k):
        if W[k] is None: W[k]=L[k] if PAR[k]<0 else g(PAR[k])@L[k]
        return W[k]
    return [g(k) for k in range(len(L))]
# tail bones sit where our tail is (parent: hips)
B0=world(REST); T=om.TP; TB={}
for i,k in enumerate(om.TL): m=np.eye(4); m[:3,3]=T[i]; TB[k]=m
def pose(m,f,flap=1.0):
    p=rig[m]['pose'][f]; Lc=[mat(q) for q in p]; D=[np.linalg.inv(REST[k])@Lc[k] for k in range(len(Lc))]
    W=world(Lc); S=[W[k]@np.linalg.inv(B0[k]) for k in range(len(Lc))]
    prev=S[1]; pp=1
    for k in om.TL: 
        loc=TB[k].copy(); R=D[k].copy(); R[:3,3]=0; E=np.eye(4); E[:3,:3]=R[:3,:3]; Wk=prev@TB[k]@E; S[k]=Wk@np.linalg.inv(TB[k]); prev=S[k]
    for k,c in((32,(8.,.4,1.)),(33,(-8.,.4,1.))):
        w=W[k].copy(); w[0,3]*=.78; w[2,3]=w[2,3]*.8; T0=np.eye(4); T0[:3,3]=[-x for x in c]; S[k]=w@T0
    return S
def tris(S=None):
    t=om.TR.copy()
    if S is not None:
        for b in set(om.BO):
            i=om.BO==b; M=S[b]; t[i,:,:3]=t[i,:,:3]@M[:3,:3].T+M[:3,3]; t[i,:,3:6]=t[i,:,3:6]@M[:3,:3].T
    return t
def pic(t,az,el=0.,W=500,H=640,sc=26,c=(0,-3.4,0),ss=3,bg=(30,32,42)):
    t=t.copy(); ca,sa,ce,se=math.cos(az),math.sin(az),math.cos(el),math.sin(el)
    M=np.array([[1,0,0],[0,ce,-se],[0,se,ce]])@np.array([[ca,0,sa],[0,1,0],[-sa,0,ca]])
    p=(t[...,:3]-np.array(c))@M.T; n=t[...,3:6]@M.T
    o=np.concatenate([(W/2+p[...,:1]*sc)*ss,(H/2-p[...,1:2]*sc)*ss,p[...,2:3],n,t[...,6:]],-1).astype(np.float32); o=np.ascontiguousarray(o)
    im=np.zeros((H*ss,W*ss,3),np.uint8); im[:]=bg; z=np.full((H*ss,W*ss),-1e9,np.float32); q=lambda a,ty:a.ctypes.data_as(ctypes.POINTER(ty))
    L.ras(q(o,ctypes.c_float),len(o),q(AT,ctypes.c_ubyte),AT.shape[1],AT.shape[0],q(im,ctypes.c_ubyte),q(z,ctypes.c_float),W*ss,H*ss)
    return Image.fromarray(im).resize((W,H),Image.BOX)
def sheet(L,cols,name):
    w,h=L[0].size; r=-(-len(L)//cols); S=Image.new('RGB',(w*cols,h*r))
    for i,x in enumerate(L): S.paste(x,(i%cols*w,i//cols*h))
    S.save(name)
if __name__=='__main__':
    t=tris(); sheet([pic(t,0),pic(t,.65,.1),pic(t,math.pi-.6,.25),pic(t,.35,.08,sc=95,c=(0,5.9,0)),pic(t,-.9,.08,sc=95,c=(0,5.9,0)),pic(tris(pose('FAIS08',0)),.6,.2)],3,'v.png')
