"""story_art.py - Onion Mastori's story portraits and pictures: tools/enhanced/onion_story.dat (python story_art.py)"""
import os,sys,struct,zlib,math,numpy as np,cv2
import art,view
from art import rot,posed,render,scene,bub,LEGS,cc,Image,C
# ---- faces: the visor's eyes and the mouth, drawn again for each expression
SRC=open('tex.py').read().split("sf.write_to_png")[0]
def atlas(eyes,mouth):
    G={}; exec(compile(SRC,'tex','exec'),G); c,reg,end,grad,col,poly,line=[G[k] for k in('c','reg','end','grad','col','poly','line')]
    c.reset_clip()
    if mouth:
        reg('face',0,192,64,64); c.scale(.5,.5)
        if mouth=='open': col(70,0,10); c.move_to(48,90); c.curve_to(54,87,74,87,80,90); c.curve_to(79,112,49,112,48,90); c.fill_preserve(); col(24,0,4); c.set_line_width(2); c.stroke(); col(236,86,96); c.save(); c.translate(64,103); c.scale(1.5,.8); c.arc(0,0,6,0,7); c.restore(); c.fill()
        if mouth=='o': col(70,0,10); c.save(); c.translate(64,99); c.scale(.8,1); c.arc(0,0,8,0,7); c.restore(); c.fill_preserve(); col(24,0,4); c.set_line_width(2); c.stroke()
        if mouth=='sad': c.move_to(52,102); c.curve_to(58,94,70,94,76,102); col(60,0,8); c.set_line_width(2.6); c.stroke()
        if mouth=='grin': c.move_to(46,92); c.curve_to(54,104,74,104,82,92); col(60,0,8); c.set_line_width(2.6); c.stroke()
        if mouth=='teeth': col(250,250,255); c.rectangle(47,91,34,12); c.fill_preserve(); col(40,0,6); c.set_line_width(2.2); c.stroke(); [line([(x,91),(x,103)],1.2,40,0,6) for x in(55.5,64,72.5)]
        end()
    if eyes:
        reg('visor',64,192,64,32); grad(64,32,[(0,(84,92,124)),(.2,(26,28,40)),(.6,(8,8,14)),(1,(22,22,36))]); col(255,255,255,.13); poly([(4,0),(22,0),(12,32),(-4,32)]); c.fill()
        for s in(-1,1):
            x=32+s*13
            def base(top=0):
                col(150,66,6); poly([(x-s*7,8),(x+s*6.5,5.5),(x+s*7.5,17),(x+s*4,25),(x-s*4,25.5),(x-s*6.5,20)]); c.fill(); col(206,110,28); poly([(x-s*5,17),(x+s*6,15),(x+s*3.6,23.5),(x-s*3.6,24)]); c.fill()
            def pupil(r,y=15.5,dx=0,sp=True):
                col(14,6,2); c.save(); c.translate(x+dx,y); c.scale(.62*r,r); c.arc(0,0,5.6,0,7); c.restore(); c.fill()
                if sp: col(255,255,255); c.arc(x+dx+2.2*r,y-4.5*r,2.1*r,0,7); c.fill(); col(255,255,255,.75); c.arc(x+dx-2*r,y+5*r,r,0,7); c.fill()
            if eyes=='happy':
                c.move_to(x-6.5,20); c.curve_to(x-4,7.5,x+4,7.5,x+6.5,20); col(255,176,60); c.set_line_width(3.6); c.set_line_cap(1); c.stroke()
            elif eyes=='shock': base(); col(255,236,200); c.save(); c.translate(x,15.5); c.scale(.85,1.12); c.arc(0,0,7.6,0,7); c.restore(); c.fill(); pupil(.5,sp=False)
            elif eyes=='angry': base(); pupil(.92,17); col(10,10,18); poly([(x-s*9,16),(x-s*9,3),(x+s*10,3),(x+s*10,6)]); c.fill(); line([(x-s*8,15.2),(x+s*9,6.2)],2.2,255,150,40)
            elif eyes=='sad': base(); pupil(1.02,17); col(10,10,18); poly([(x+s*9,15),(x+s*9,3),(x-s*10,3),(x-s*10,6)]); c.fill(); line([(x+s*8,14.6),(x-s*8,6.6)],1.8,214,120,40)
            elif eyes=='wide': base(); pupil(1.18,15)
        end()
    G['sf'].flush(); b=np.frombuffer(bytes(G['sf'].get_data()),np.uint8).reshape(1024,-1,4)[:,:1024,2::-1]; return np.ascontiguousarray(b)
AT0=art.AT
def with_face(eyes,mouth): art.AT=atlas(eyes,mouth) if eyes or mouth else AT0
ARM={10:(0,24,-58),11:(0,-46,-34)}
POSE={'rest':posed({16:(0,-6,0),18:(2,8,-4),10:(0,10,-66),11:(0,-20,-10),13:(0,-10,66),14:(0,20,10),**LEGS},{32:(-1,-3,-3),33:(1,-3,-3)}),
 'up':posed({16:(-4,0,0),18:(-8,6,6),10:(0,-20,58),11:(0,0,22),13:(0,20,-58),14:(0,0,-22),**LEGS},{32:(2,3,-4),33:(-2,2,-4)}),
 'fist':posed({16:(4,-16,0),18:(4,14,4),13:(0,60,-10),14:(0,60,-60),10:(0,10,-60),11:(0,-20,-20),**LEGS},{32:(1,2,-3),33:(-3,-3,-4)}),
 'back':posed({16:(-12,8,0),18:(-10,-4,-6),10:(0,40,-20),11:(0,-70,-30),13:(0,-40,20),14:(0,70,30),**LEGS},{32:(-1,-3,-3),33:(1,-3,-3)}),
 'droop':posed({16:(10,0,0),18:(16,-10,4),10:(0,10,-76),11:(0,-10,-6),13:(0,-10,76),14:(0,10,6),**LEGS},{32:(-1,-6,-3),33:(1,-6,-3)})}
def burst(h,s1,s2,seed,W=256,H=512,cx=.5,cy=.42,lines=26):
    y,x=np.mgrid[0:H,0:W].astype(float); a=np.arctan2(y-H*cy,x-W*cx); r=np.hypot(x-W*cx,y-H*cy)/H; g=np.random.default_rng(seed); k=np.zeros((H,W))
    for i in range(lines): t=g.uniform(-math.pi,math.pi); w=g.uniform(.01,.06); d=np.abs((a-t+math.pi)%(2*math.pi)-math.pi); k+=np.clip(1-d/w,0,1)*np.clip((r-.16)*3,0,1)*g.uniform(.3,.9)
    m=(y/H)[...,None]; return ((1-m)*np.array(s1)+m*np.array(s2))*(1-np.clip(k,0,1)[...,None]*.75)+255*np.clip(k,0,1)[...,None]*.75
FACES=[('calm',None,None,'rest',-16,(90,170,240),(210,240,255)),('happy','happy','open','up',-14,(255,190,80),(255,244,200)),('shock','shock','o','back',14,(150,70,210),(240,190,255)),
 ('fight','angry','teeth','fist',18,(220,40,40),(255,190,110)),('sad','sad','sad','droop',-12,(50,70,130),(150,180,220)),('wonder','wide','grin','rest',18,(70,200,180),(220,255,240))]
def portrait(i):
    n,e,m,p,az,c1,c2=FACES[i]; with_face(e,m); im=render(POSE[p],az=az,el=0,sc=50,c=(0,5.0,0),W=256,H=512,at=(128,222),persp=70); b=Image.fromarray(burst(0,c1,c2,i).clip(0,255).astype(np.uint8)); b.paste(im,(0,0),im); return b.resize((64,128),Image.LANCZOS)
# ---- places, 640 x 448
W,H=640,448
def noise(seed,octs,w=W,h=H,sx=1.):
    g=np.random.default_rng(seed); n=np.zeros((h,w),np.float32); a=1.
    for o in octs: n+=a*cv2.resize(g.random((max(2,int(o*h/w*2)),max(2,int(o*sx)))).astype(np.float32),(w,h),interpolation=cv2.INTER_CUBIC); a*=.55
    return (n-n.min())/np.ptp(n)
def ramp(st):
    y=np.linspace(0,1,H); return np.stack([np.interp(y,[p for p,_ in st],[v[k] for _,v in st]) for k in range(3)],-1)[:,None,:].repeat(W,1)
def clouds(b,seed,lit,dark,lo=.52,amount=1.,flat=1.6):
    n=noise(seed,(5,10,20,40,80),sx=1/flat*1.4); y=np.linspace(0,1,H)[:,None]; k=np.clip((n+.22*(y-.45)*amount-lo)/.09,0,1); sh=np.clip((n-cv2.warpAffine(n,np.float32([[1,0,-10],[0,1,16]]),(W,H),borderMode=1))*5+.55,0,1); sh=np.round(sh*4)/4*.7+sh*.3
    c=np.array(dark)*(1-sh[...,None])+np.array(lit)*sh[...,None]; return b*(1-k[...,None])+c*k[...,None]
def draw(b,f,ss=2):
    sf=cc.ImageSurface(cc.FORMAT_ARGB32,W*ss,H*ss); c=cc.Context(sf); c.scale(ss,ss); f(c); sf.flush(); a=np.frombuffer(bytes(sf.get_data()),np.uint8).reshape(H*ss,-1,4)[:,:W*ss].astype(np.float32).reshape(H,ss,W,ss,4).mean((1,3)); return b*(1-a[...,3:]/255)+a[...,2::-1]
def day(seed=4): return clouds(ramp([(0,(38,110,214)),(.6,(130,200,250)),(1,(214,240,255))]),seed,(255,255,255),(170,200,236))
def dusk(seed=9): return clouds(ramp([(0,(60,40,110)),(.45,(200,90,110)),(.75,(255,170,90)),(1,(255,226,150))]),seed,(255,214,160),(150,70,110))
def storm(seed=13):
    b=clouds(ramp([(0,(24,4,20)),(.5,(96,10,26)),(1,(214,60,30))]),seed,(170,30,34),(36,4,20),lo=.46); y,x=np.mgrid[0:H,0:W]; r=np.hypot((x-320)/1.0,(y-150)); g=np.exp(-(r/120)**2); ring=np.clip(1-abs(r-104)/5,0,1); return b+g[...,None]*np.array([190,60,50])+ring[...,None]*np.array([255,150,130])
def night(seed=21):
    b=ramp([(0,(6,8,34)),(.6,(22,36,92)),(1,(60,84,150))]); g=np.random.default_rng(seed)
    for i in range(260): x,y=g.integers(1,W-1),int(g.integers(1,H*.7)); b[y,x]+=g.random()*200
    for i in range(12): x,y=g.integers(6,W-6),int(g.integers(6,H*.5)); b[y,x-3:x+4]+=110; b[y-3:y+4,x]+=110
    return b
def rgb(c,v,a=1): c.set_source_rgba(v[0]/255,v[1]/255,v[2]/255,a)
def hill(c,pts,top,bot,y0,line=None):
    c.move_to(-5,H+99); c.line_to(-5,pts[0][1]); 
    for i in range(len(pts)-1): (x,y),(X,Y)=pts[i],pts[i+1]; c.curve_to((x+X)/2,y,(x+X)/2,Y,X,Y)
    c.line_to(W+5,H+99); c.close_path(); g=cc.LinearGradient(0,y0,0,H); g.add_color_stop_rgb(0,*[v/255 for v in top]); g.add_color_stop_rgb(1,*[v/255 for v in bot]); c.set_source(g); c.fill_preserve(); rgb(c,line or [v*.45 for v in top]); c.set_line_width(1.6); c.stroke()
def house(c,x,y,s,skin,win,k=1.):
    """an onion for a roof, on a round white wall"""
    q=lambda v:[a*k for a in v]
    c.save(); c.translate(x,y); c.scale(s,s); rgb(c,q((252,244,226))); c.new_path(); c.rectangle(-15,-20,30,21); c.fill_preserve(); rgb(c,q((70,44,60))); c.set_line_width(1.4); c.stroke()
    rgb(c,q((214,196,186))); c.rectangle(6,-19,8.3,19); c.fill()
    c.move_to(0,-66); c.curve_to(-3,-52,-24,-48,-24,-32); c.curve_to(-24,-20,-10,-17,0,-17); c.curve_to(10,-17,24,-20,24,-32); c.curve_to(24,-48,3,-52,0,-66); c.close_path(); rgb(c,q(skin)); c.fill_preserve(); rgb(c,q((70,30,50))); c.stroke()
    for t in(-.62,-.22,.22,.62): c.move_to(0,-60); c.curve_to(t*8,-50,t*32,-44,t*30,-31); c.curve_to(t*28,-22,t*12,-18,t*6,-17.5); rgb(c,q([v*.72 for v in skin])); c.set_line_width(.9); c.stroke()
    c.move_to(-14,-40); c.curve_to(-19,-36,-20,-32,-18,-27); rgb(c,(255,255,255),.7*k); c.set_line_width(2.2); c.stroke()
    c.move_to(0,-66); c.curve_to(-1,-72,-5,-75,-9,-76); c.move_to(0,-66); c.curve_to(1,-73,4,-77,8,-79); rgb(c,q((90,170,70))); c.set_line_width(2.6); c.stroke()
    rgb(c,q((120,70,50))); c.move_to(-5,1); c.line_to(-5,-8); c.arc(0,-8,5,math.pi,0); c.line_to(5,1); c.close_path(); c.fill()
    for X in(-10.5,10.5): (rgb(c,win,.35),c.arc(X,-11,6.5,0,7),c.fill()) if k<.7 else 0; rgb(c,win); c.arc(X,-11,3.6,0,7); c.fill_preserve(); rgb(c,q((70,44,60))); c.set_line_width(1); c.stroke()
    c.restore()
def onitopia(sky,k,win,crack=True,tint=(1,1,1)):
    T=lambda v:[a*k*b for a,b in zip(v,tint)]
    def f(c):
        c.translate(0,-92)                      # the text window hides the lower third
        hill(c,[(-5,300),(120,250),(260,290),(420,236),(560,284),(645,262)],T((120,180,190)),T((150,210,190)),236)
        for x,y,s in((60,276,.32),(96,268,.36),(330,270,.34),(372,262,.4),(410,254,.36),(520,284,.34),(560,290,.38)): house(c,x,y,s,T((236,190,120)),win,k)
        hill(c,[(-5,330),(150,296),(330,340),(480,300),(645,330)],T((108,190,104)),T((70,150,84)),296)
        for x,y,s,v in((40,330,.86,(222,160,70)),(112,318,1.02,(178,60,110)),(196,322,.8,(240,232,206)),(262,340,.94,(222,160,70)),(334,352,.8,(178,60,110))): house(c,x,y,s,T(v),win,k)
        hill(c,[(-5,410),(180,378),(360,392),(500,322),(600,300),(645,306)],T((86,170,76)),T((30,96,58)),310)
        for i in range(150):
            r=np.random.default_rng(i); x=r.uniform(0,W); y=r.uniform(400,H+92) if x<400 else r.uniform(360,H+92); rgb(c,T((150,220,110)),.6); c.set_line_width(1); c.move_to(x,y); c.line_to(x+r.uniform(-3,3),y-6); c.stroke()
        if crack:
            P=[(540,318),(548,338),(538,352),(552,372),(544,398),(566,430),(592,424),(604,396),(590,378),(600,352),(584,336),(588,316),(566,326)]
            c.move_to(*P[0]); [c.line_to(*p) for p in P[1:]]; c.close_path(); g=cc.RadialGradient(568,384,4,568,380,64); g.add_color_stop_rgb(0,1,1,1); g.add_color_stop_rgb(.35,.35,.98,1); g.add_color_stop_rgb(1,.02,.12,.2); c.set_source(g); c.fill_preserve(); rgb(c,(30,16,20)); c.set_line_width(3); c.stroke()
            for a in(-2.2,-1.9,-1.57,-1.25,-.95): g=cc.LinearGradient(568,380,568+190*math.cos(a),380+190*math.sin(a)); g.add_color_stop_rgba(0,.6,1,1,.5); g.add_color_stop_rgba(1,.6,1,1,0); c.set_source(g); c.move_to(568,384); c.line_to(568+200*math.cos(a-.05),380+200*math.sin(a-.05)); c.line_to(568+200*math.cos(a+.05),380+200*math.sin(a+.05)); c.close_path(); c.fill()
    return draw(sky,f)
def city(b,k=1.,base=(120,150,190)):
    def f(c):
        g=np.random.default_rng(5)
        for d,(y0,n,v) in enumerate(((300,26,1.25),(330,20,1.),(366,15,.74))):
            x=-20
            while x<W:
                w=g.uniform(24,56)+d*8; h=g.uniform(20,150)*(1-.12*d); rgb(c,[min(255,a*v*k) for a in base]); c.rectangle(x,y0-h,w,H); c.fill_preserve(); rgb(c,[a*v*k*.6 for a in base]); c.set_line_width(1.2); c.stroke()
                for yy in range(int(y0-h+8),H,11):
                    for xx in range(int(x+5),int(x+w-6),9):
                        if g.random()<.6: rgb(c,(235,245,255) if g.random()<.75 else (255,226,150),.55*k); c.rectangle(xx,yy,4.5,5.5); c.fill()
                x+=w+g.uniform(0,10)
    return draw(b,f)
def lights(b,seed,n=26):
    def f(c):
        g=np.random.default_rng(seed)
        for i in range(n):
            x,y=g.uniform(60,W),g.uniform(0,210); L=g.uniform(40,120); q=cc.LinearGradient(x,y,x+L,y-L*.7); q.add_color_stop_rgba(0,1,.35,.5,.95); q.add_color_stop_rgba(1,.8,.1,.6,0); c.set_source(q); c.set_line_width(g.uniform(1.5,4)); c.move_to(x,y); c.line_to(x+L,y-L*.7); c.stroke(); rgb(c,(255,240,240)); c.arc(x,y,g.uniform(1.5,3.4),0,7); c.fill()
    return draw(b,f)
def im(b): return Image.fromarray(np.asarray(b).clip(0,255).astype(np.uint8)).convert('RGB')
def over(b,S,x,face=(None,None),**k):
    k['at']=(k['at'][0],k['at'][1]+DOWN); with_face(*face); f=scene(S,x,W=W,H=H,ss=3,**k); o=im(b); o.paste(f,(0,0),f); return o
DOWN=54
WINDAY,WINNIGHT=(140,200,230),(255,220,110)
def places():
    P={}; A,B,CC,D=art.pA(),art.pB(),art.pC(),art.pD(); D=(D[0],D[1][1:]+[(6.5,-3.5,1,1.3)])
    P[0x100]=im(onitopia(day(4),1.,WINDAY)); P[0x101]=over(lights(onitopia(clouds(ramp([(0,(70,30,120)),(.6,(210,110,170)),(1,(255,210,200))]),4,(255,220,230),(150,90,160)),.9,WINDAY),3),*A,face=('angry','teeth'),az=-10,sc=29,c=(0,-1,0),at=(400,232))
    P[0x102]=over(day(7),*CC,face=('angry','open'),az=-12,el=8,sc=24,c=(-1.2,-1,0),at=(330,226)); P[0x103]=over(city(day(11)),*A,face=('happy','open'),az=22,sc=25,c=(0,-1.5,0),at=(170,226)); P[0x104]=over(dusk(9),*D,face=('wide','grin'),az=20,sc=25,c=(0,-1.5,0),at=(170,226))
    P[0x105]=over(storm(13),*D,face=('angry','teeth'),az=-14,sc=26,c=(0,-1.6,0),at=(330,240)); P[0x106]=im(onitopia(night(21),.58,WINNIGHT,False,(.75,.9,1.5))); P[0x107]=over(onitopia(night(22),.58,WINNIGHT,False,(.75,.9,1.5)),*B,face=('happy','open'),az=18,el=-6,sc=21,c=(0,-1.2,0),at=(420,196))
    P[0x108]=im(day(15)); P[0x109]=im(city(day(11))); P[0x10A]=im(dusk(17)); P[0x10B]=im(storm(19)); P[0x10C]=over(storm(19),*CC,face=('angry','open'),az=12,el=6,sc=23,c=(0,-1.4,0),at=(180,230)); P[0x10D]=im(lights(city(clouds(ramp([(0,(70,30,120)),(.6,(210,110,170)),(1,(255,210,200))]),11,(255,220,230),(150,90,160)),.8,(150,120,180)),8,44)); return P
def pal(i,dither=True):
    q=i.quantize(256,method=Image.MEDIANCUT,kmeans=2,dither=1 if dither else 0); q=i.quantize(palette=q,dither=1 if dither else 0); p=(q.getpalette()+[0]*768)[:768]; return struct.pack('<2H',*i.size)+bytes(p)+q.tobytes()
if __name__=='__main__':
    F=[portrait(i) for i in range(6)]; P=places(); O={0x10+i:pal(f,False) for i,f in enumerate(F)}; O.update({k:pal(v) for k,v in P.items()})
    h,b,o=b'FAI1'+struct.pack('<I',len(O)),b'',8+12*len(O)
    for n,d in sorted(O.items()): d=zlib.compress(d,9); h+=struct.pack('<3I',n,o+len(b),len(d)); b+=d
    open(sys.argv[1] if len(sys.argv)>1 else os.path.join('..','enhanced','onion_story.dat'),'wb').write(h+b); print(len(h+b))
    S=Image.new('RGB',(1600,1280)); [S.paste(f.resize((192,384)),(i*200,0)) for i,f in enumerate(F)]; [S.paste(v.resize((320,224)),(i%5*320,390+i//5*228)) for i,(k,v) in enumerate(sorted(P.items()))]; S.save('/tmp/story.png')
