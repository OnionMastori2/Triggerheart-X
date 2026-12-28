"""art.py - his pictures: select screen, stage clear, ranking, icon, bubble (python art.py: a.png)."""
import numpy as np, ctypes, math, cv2
from PIL import Image
import om, view
from view import AT, PAR, B0, TB
L=ctypes.CDLL('./ras2.so')
C={k:B0[k][:3,3] for k in range(34)}
for k in om.TL: C[k]=TB[k][:3,3]
C[32]=np.array([8.,.4,1.]); C[33]=np.array([-8.,.4,1.])
PA=list(PAR); PA[22]=1
def rot(x,y,z):
    x,y,z=[math.radians(a) for a in(x,y,z)]; c,s=math.cos,math.sin
    return np.array([[c(y),0,s(y)],[0,1,0],[-s(y),0,c(y)]])@np.array([[1,0,0],[0,c(x),-s(x)],[0,s(x),c(x)]])@np.array([[c(z),-s(z),0],[s(z),c(z),0],[0,0,1]])
def posed(P,move={},order=None):
    """P: bone -> (x,y,z) degrees about the joint, in the bind pose's axes"""
    W={}
    def g(k):
        if k<0: return np.eye(4)
        if k not in W:
            m=np.eye(4); R=rot(*P.get(k,(0,0,0))); m[:3,:3]=R; m[:3,3]=C[k]-R@C[k]+np.array(move.get(k,(0,0,0)),float); W[k]=g(PA[k])@m
        return W[k]
    return [g(k) for k in range(34)]
IDS=np.zeros(len(om.TR),np.int32)
# part ids: a new one whenever a new shape was emitted
def ids():
    pr=None; n=0
    for i,(b,t) in enumerate(om.P):
        IDS[i]=om.PID[i]
ids()
def extra_disc(M,c,r,n):
    k=len(om.P); om.disc(0,c,r,ax=1,n=28); q=np.array([t for _,t in om.P[k:]]); del om.P[k:]
    q[:,:,:3]=q[:,:,:3]@M[:3,:3].T+M[:3,3]; q[:,:,3:6]=q[:,:,3:6]@M[:3,:3].T; return q
def render(S,az=0,el=0,roll=0,sc=30,c=(0,0,0),W=512,H=512,ss=4,extra=[],persp=70,at=None,light=(-.45,.62,.64)):
    t=view.tris(S); I=IDS
    for e in extra: t=np.concatenate([t,e]); I=np.concatenate([I,np.full(len(e),9000,np.int32)])
    M=rot(el,0,0)@rot(0,az,0); M=rot(0,0,roll)@M
    p=(t[...,:3]-np.array(c))@M.T; n=t[...,3:6]@M.T; f=persp/(persp-p[...,2:3]) if persp else 1; X0,Y0=at or(W/2,H/2)
    o=np.ascontiguousarray(np.concatenate([(X0+p[...,:1]*sc*f)*ss,(Y0-p[...,1:2]*sc*f)*ss,p[...,2:3],n,t[...,6:]],-1).astype(np.float32))
    w,h=W*ss,H*ss; im=np.zeros((h,w,3),np.uint8); z=np.full((h,w),-1e9,np.float32); nm=np.zeros((h,w,3),np.float32); ib=np.full((h,w),-1,np.int32); q=lambda a,ty:a.ctypes.data_as(ctypes.POINTER(ty))
    l=np.array(light,np.float32); l/=np.linalg.norm(l); I=np.ascontiguousarray(I.astype(np.int32))
    L.ras2(q(o,ctypes.c_float),q(I,ctypes.c_int),len(o),q(AT,ctypes.c_ubyte),AT.shape[1],AT.shape[0],q(im,ctypes.c_ubyte),q(z,ctypes.c_float),q(nm,ctypes.c_float),q(ib,ctypes.c_int),w,h,q(l,ctypes.c_float))
    E=np.zeros((h,w),np.uint8)
    for d in(1,0):
        a=np.roll(ib,1,d)!=ib; dz=abs(np.roll(z,1,d)-z)>.10; cr=(np.roll(nm,1,d)*nm).sum(-1)<.62
        E|=((a&dz)|(abs(np.roll(z,1,d)-z)>.8)).astype(np.uint8)*255; E|=(cr&(ib>=0)).astype(np.uint8)*110
    S1=cv2.dilate((E>200).astype(np.uint8)*255,np.ones((5,5),np.uint8)); S2=cv2.dilate((E==110).astype(np.uint8)*150,np.ones((2,2),np.uint8)); E=cv2.GaussianBlur(np.maximum(S1,S2),(3,3),0)
    al=((ib>=0)*255).astype(np.uint8); al=cv2.dilate(al,np.ones((5,5),np.uint8))
    k=1-E[...,None]/255.; im=(im*k+np.array([26,6,20])*(1-k)).astype(np.uint8)
    a=cv2.resize(al,(W,H),interpolation=cv2.INTER_AREA); pm=cv2.resize((im*(al[...,None]/255.)).astype(np.float32),(W,H),interpolation=cv2.INTER_AREA)
    rgb=np.where(a[...,None]>0,pm/(a[...,None]/255.+1e-6),0).clip(0,255).astype(np.uint8); return Image.fromarray(np.dstack([rgb,a]))
def bubble(n,ss=4,body=.16):
    """a soap bubble, n x n, RGBA"""
    m=n*ss; y,x=(np.mgrid[0:m,0:m]+.5)/m*2-1; r=np.hypot(x,y); an=np.arctan2(y,x); I=np.clip((1-r)*m/2,0,1)
    f=np.clip(r,0,1)**5; w=.5+.5*np.sin(an*2+1.2+r*3)
    col=np.stack([120+110*w*f+60*(1-r),215+25*(1-w)*f+0*r,np.full_like(r,255.)],-1); A=body+(.94-body)*f if body>.2 else body+.62*f
    if body>.2: col=col*(.55+.45*np.clip(r,0,1))[...,None]+np.array([20,150,235])*(.45*(1-np.clip(r,0,1)))[...,None]
    ink=np.clip((r-.955)/.02,0,1); col=col*(1-ink[...,None])+np.array([10,90,150])*ink[...,None]; A=np.maximum(A,ink*.9)
    def spot(cx,cy,a,b,t,al):
        nonlocal col,A
        u=(x-cx)*math.cos(t)+(y-cy)*math.sin(t); v=-(x-cx)*math.sin(t)+(y-cy)*math.cos(t); k=np.clip((1-np.hypot(u/a,v/b))*6,0,1)*al; col=col*(1-k[...,None])+255*k[...,None]; A=np.maximum(A,k)
    spot(-.42,-.48,.30,.15,-.75,.97); spot(-.68,-.12,.09,.07,0,.9); arc=np.clip(1-abs(r-.80)/.045,0,1)*np.clip(1-abs(an-.75)/.6,0,1); col=col*(1-arc[...,None])+np.array([255,225,250])*arc[...,None]; A=np.maximum(A,arc*.8)
    A=A*I; pm=(col*A[...,None]).reshape(n,ss,n,ss,3).mean((1,3)); A=A.reshape(n,ss,n,ss).mean((1,3)); return Image.fromarray(np.dstack([pm/(A[...,None]+1e-6),A*255]).clip(0,255).astype(np.uint8))
def ring(n,ss=4):
    """its burst"""
    m=n*ss; y,x=(np.mgrid[0:m,0:m]+.5)/m*2-1; r=np.hypot(x,y); an=np.arctan2(y,x); k=.5+.5*np.cos(an*10); A=np.clip(1-abs(r-.70)/.10,0,1)*(.35+.65*k)
    for i in range(10):
        t=i*math.pi/5+math.pi/10; d=np.hypot(x-.86*math.cos(t),y-.86*math.sin(t)); A=np.maximum(A,np.clip((.085-d)*25,0,1))
    A=np.maximum(A,np.clip(1-r/.7,0,1)*.30); col=np.stack([190+60*k,240+0*k,255+0*k],-1)
    pm=(col*A[...,None]).reshape(n,ss,n,ss,3).mean((1,3)); A=A.reshape(n,ss,n,ss).mean((1,3)); return Image.fromarray(np.dstack([pm/(A[...,None]+1e-6),A*255]).clip(0,255).astype(np.uint8))
def scene(S,B,hard=False,**k):
    """him, with the bubbles B around: (x, y, z, radius) each"""
    im=render(S,**k); az,el,sc,c=k.get('az',0),k.get('el',0),k['sc'],np.array(k.get('c',(0,0,0))); W,H=im.size; X0,Y0=k.get('at') or (W/2,H/2); M=rot(el,0,0)@rot(0,az,0); ps=k.get('persp',70)
    for b in sorted(B,key=lambda b:(M@np.array(b[:3]))[2]):
        p=M@(np.array(b[:3])-c); f=ps/(ps-p[2]) if ps else 1; n=max(4,int(round(2*b[3]*sc*f))); q=np.array(bubble(n)); y,x=(np.mgrid[0:n,0:n]+.5)/n*2-1; r=np.hypot(x,y)
        if hard: q[...,3]=np.where((q[...,3]>120)|((r>.84)&(r<1)),255,q[...,3])        # for the texture that knows only clear and solid
        o=Image.new('RGBA',im.size); o.paste(Image.fromarray(q),(int(round(X0+p[0]*sc*f-n/2)),int(round(Y0-p[1]*sc*f-n/2)))); im=Image.alpha_composite(im,o)
    return im
def glow(fg,col=(0,200,255),bg=None):
    a=np.array(fg)[...,3]; g=cv2.GaussianBlur(cv2.dilate(a,np.ones((7,7),np.uint8)),(0,0),7)/255.; out=(np.array(bg,float) if bg is not None else np.zeros((*a.shape,3)))+g[...,None]*np.array(col)*.8
    b=Image.fromarray(out.clip(0,255).astype(np.uint8)); b.paste(fg,(0,0),fg); return b
def bub(S,b,dx,off,r):       # a bubble near joint b
    h=S[b]@np.r_[C[b]+[dx,0,0],1]; return (*(h[:3]+np.array(off)),r)
LEGS={2:(-6,0,7),6:(8,0,-9),3:(12,0,0),7:(20,0,0)}
def pA():   # portrait: a disc spinning on his raised hand, the other hand on the hip
    S=posed({16:(0,-10,3),18:(2,14,-8),13:(0,-22,-44),14:(0,-12,-26),15:(0,0,-6),10:(0,24,-58),11:(0,-46,-34),**LEGS,22:(0,18,0),23:(0,14,0),24:(0,12,8),25:(0,10,10)},{32:(-2.4,-3.2,-3),33:(1.2,-6.4,-3)})
    return S,[bub(S,15,-2.4,(-.2,.75,.6),1.35),bub(S,15,-2.4,(-1.7,-2.2,-.5),.7),(5.6,4.2,-1,.9),(6.6,1.6,0,.5)]
def pB():   # jump for joy
    S=posed({0:(-6,0,0),16:(-6,0,0),18:(-8,8,8),10:(0,-20,58),11:(0,0,22),13:(0,20,-58),14:(0,0,-22),2:(-38,0,16),3:(70,0,0),6:(6,0,-14),7:(58,0,0),4:(20,0,0),8:(24,0,0),22:(-14,26,0),23:(0,16,0),24:(0,16,0)},{32:(2,3,-4),33:(-2,2,-4)}); return S,[(-6.5,7.5,-2,1.5),(6.2,9,-2,1.9),(-7.6,-5,1,1.0),(7.5,-5.5,0,1.5),(2.6,9.6,1,.7),(-3.6,-8.5,1,.6)]
def pC():   # throws a disc at us
    S=posed({0:(16,24,0),16:(6,-34,0),18:(-14,18,4),13:(0,68,-8),14:(0,16,6),10:(0,40,-50),11:(0,-70,-20),2:(-30,0,10),3:(62,0,0),6:(22,0,-12),7:(40,0,0),22:(0,-16,0),23:(0,-14,0)},{32:(1,2,-3),33:(-3,-3,-4)})
    return S,[bub(S,15,-2.2,(-.7,.3,2.6),2.6),bub(S,15,-2.2,(-2.6,3.6,1),1.1),bub(S,15,-2.2,(1.6,-3.6,3),.9),(7,6,-2,1.3),(6.4,-6,1,1.7)]
def pD():   # arms crossed... both units before him
    S=posed({16:(-4,8,0),18:(6,-12,6),10:(0,-20,-62),11:(0,-40,-14),13:(0,62,-14),14:(0,14,14),2:(0,0,12),6:(0,0,-12),22:(0,-30,0),23:(0,-20,0),24:(0,-12,-8)},{32:(-.5,-6,3),33:(.5,-6,3)}); return S,[bub(S,15,-2.3,(0,0,1.6),1.9),(-6.8,-1.5,0,1.1),(5.5,8,-2,1.4),(7.6,2,0,.7),(-5.4,8.6,-1,.6)]

import sys, struct, cairocffi as cc
def text(t,size,W,H,x,y,fill,line=None,stretch=1.35,slant=True,lw=3,spacing=0,ss=4):
    sf=cc.ImageSurface(cc.FORMAT_ARGB32,W*ss,H*ss); c=cc.Context(sf); c.scale(ss,ss); c.translate(x,y); c.scale(stretch,1)
    c.select_font_face('DejaVu Sans',cc.FONT_SLANT_OBLIQUE if slant else cc.FONT_SLANT_NORMAL,cc.FONT_WEIGHT_BOLD if lw else cc.FONT_WEIGHT_NORMAL); c.set_font_size(size)
    for ch in t: c.text_path(ch); e=c.text_extents(ch); q=c.get_current_point(); c.new_sub_path(); c.move_to(q[0]+spacing,q[1])
    w=c.get_current_point()[0]*stretch
    if line: c.set_line_join(cc.LINE_JOIN_ROUND); c.set_source_rgb(*line); c.set_line_width(lw); c.stroke_preserve()
    g=cc.LinearGradient(0,-size*.75,0,0); [g.add_color_stop_rgb(p,*v) for p,v in fill]; c.set_source(g); c.fill()
    sf.write_to_png('/tmp/t.png'); im=np.array(Image.open('/tmp/t.png').convert('RGBA')).astype(float); a=im[...,3:]/255; pm=im[...,:3]*a
    pm=pm.reshape(H,ss,W,ss,3).mean((1,3)); a=a.reshape(H,ss,W,ss,1).mean((1,3)); return Image.fromarray(np.concatenate([pm/(a+1e-6),a*255],-1).clip(0,255).astype(np.uint8)),w
def space(seed,hue,W=512,H=512):
    r=np.random.default_rng(seed); n=np.zeros((H,W),np.float32)
    for o,a in((4,1),(8,.6),(16,.35),(32,.2)): n+=a*cv2.resize(r.random((o,o)).astype(np.float32),(W,H),interpolation=cv2.INTER_CUBIC)
    n=((n-n.min())/np.ptp(n))**2.6; b=n[...,None]*np.array(hue); 
    for i in range(150): x,y=r.integers(2,W-2),r.integers(2,H-2); b[y,x]+=r.random()*200; 
    for i in range(9): x,y=r.integers(9,W-9),r.integers(9,H-9); b[y,x-3:x+4]+=120; b[y-3:y+4,x]+=120
    return b.clip(0,255)
RP=dict(az=0,sc=32.5,c=(0,.2,0),at=(262,292))
def pictures():
    O={}
    S,x=pA(); O['portrait']=scene(S,x,**RP); h=np.array(scene(S,x,hard=True,**RP)); h[...,3]=(h[...,3]>=128)*255; O['select']=Image.fromarray(h)
    q=space(1,(60,10,30)); clear=[]
    for i,(f,k,h) in enumerate(((pB,dict(az=22,el=-6,sc=23,c=(0,-1.2,0),at=(236,262)),(20,40,120)),(pC,dict(az=-12,el=8,sc=26,c=(-1.2,-2,0)),(100,20,40)),(pD,dict(az=-16,el=4,sc=22.5,c=(-.6,-2.6,0)),(10,90,100)),(pA,dict(az=-6,el=-4,sc=46,c=(-1.0,3.6,0),at=(256,262)),(90,60,10)))):
        S,x=f(); clear.append(glow(scene(S,x,**k),(0,190,255),space(i+3,h)))
    O['clear']=clear
    R=[(0,(1,.93,.9)),(.45,(1,.35,.25)),(1,(.55,0,.04))]
    nm,w=text('ONION MASTORI',19,512,128,4,21,R,(1,1,1),1.42,True,3.0); print('name width',w); O['name']=nm
    # shot icon, 128 x 128
    ic=np.zeros((128,128,4),np.uint8); ss=4; sf=cc.ImageSurface(cc.FORMAT_ARGB32,512,512); c=cc.Context(sf); c.scale(4,4)
    def oct(m,k): c.new_path(); [c.line_to(*p) for p in((m+k,m),(128-m-k,m),(128-m,m+k),(128-m,128-m-k),(128-m-k,128-m),(m+k,128-m),(m,128-m-k),(m,m+k))]; c.close_path()
    oct(0,4); c.set_source_rgb(.97,.97,.97); c.fill(); c.new_path(); c.rectangle(3,4,122,108); c.set_source_rgb(0,0,0); c.fill()
    c.new_path(); [c.line_to(*p) for p in((64,84),(75.5,107.5),(52.5,107.5))]; c.close_path(); c.set_source_rgb(.95,.75,.75); c.fill(); sf.write_to_png('/tmp/i.png'); icon=Image.open('/tmp/i.png').convert('RGBA').resize((128,128),Image.LANCZOS)
    
    for X,Y,n in((64,30,44),(64,66,26),(28,44,22),(100,44,22),(18,20,12),(110,20,12)): icon.alpha_composite(bubble(n),(X-n//2,Y-n//2))
    t,w=text('BUBBLE',12.5,128,128,8,124,[(0,(.02,.02,.05)),(1,(.02,.02,.05))],None,1.95,False,1); icon.alpha_composite(t); O['icon']=icon; print('icon text',w)
    # ranking: strip 200 x 29, name 168 x 16 at 0,40
    S,x=pA(); face=render(S,az=-14,sc=64,c=(0,5.35,0),W=140,H=29,at=(78,14),persp=0)
    pg=Image.new('RGBA',(256,64)); st=np.zeros((29,200,4),np.uint8)
    for y in range(29):
        for X in range(200):
            ins=(y>=8 or X>=60-y) and X<=186+y/2 and X>=(y-21 if y>21 else 0) and not(y<8 and X<52)
            if ins: st[y,X]=(*((60,190-3*y,214-3*y) if (X*7+y//4*31)%23>3 else (170,240,250)),255)
    st=Image.fromarray(st); m=np.array(st)[...,3]; f=Image.new('RGBA',(200,29)); f.paste(face,(56,0)); st.alpha_composite(f); a=np.array(st); a[...,3]=m; pg.paste(Image.fromarray(a),(0,0))
    t,w=text('ONION MASTORI',12.5,168,16,1,13,[(0,(1,1,1)),(1,(1,1,1))],None,1.36,False,0,.55); print('rank name',w); pg.paste(t,(0,40)); O['rank']=pg
    sp=Image.new('RGBA',(128,128),(255,255,255,0)); sp.paste(bubble(64,body=.42),(0,0)); sp.paste(ring(64),(64,0)); O['disc']=sp     # the shot: a bubble, and its burst
    return O
if __name__=='__main__':
    O=pictures(); W=Image.new('RGB',(1536,1160),(90,90,120)); W.paste(O['select'],(0,0),O['select'])
    for i,p in enumerate(O['clear']): W.paste(p,(512+(i%2)*512,(i//2)*512))
    for n,(x,y,s) in dict(name=(0,520,1),icon=(0,650,3),rank=(0,1030,2),disc=(400,700,1)).items(): i=O[n]; i=i.resize((i.width*s,i.height*s),Image.NEAREST); W.paste(i,(x,y),i)
    W.save('a.png')
