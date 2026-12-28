"""own.py - tools/enhanced/niigi.dat, our own part of Niigi Gorgeous Blue: her name in our own lettering, the shot icon, a white texture. (python own.py)"""
import sys,os,struct,math
HERE=os.path.dirname(os.path.abspath(__file__)); sys.path[:0]=[HERE,os.path.join(HERE,'..','enhanced')]
from art import text, cc, np, Image
import ninja
ID=0x4E470000
def rgba(im): a=np.array(im.convert('RGBA')); return [bytes(int(v) for v in p) for p in a.reshape(-1,4)]
F={}
G=[(0,(1,1,.9)),(.45,(1,.82,.25)),(1,(.72,.42,0))]
nm,w=text('NIIGI G.B.',19,512,128,4,21,G,(1,1,1),1.6,True,3.0); print(w)
sf=cc.ImageSurface(cc.FORMAT_ARGB32,512,512); c=cc.Context(sf); c.scale(4,4)
c.new_path(); [c.line_to(*p) for p in((4,0),(124,0),(128,4),(128,124),(124,128),(4,128),(0,124),(0,4))]; c.close_path(); c.set_source_rgb(.97,.97,.97); c.fill(); c.rectangle(3,4,122,108); c.set_source_rgb(0,0,0); c.fill()
for x in(64,36,92):
    for y,a in((22,1),(42,.8),(62,.55)):
        for lw,q in((5,.35),(2,1)):
            c.save(); c.translate(x,y+(12 if x!=64 else 0)); c.scale(1,.34); c.new_path(); c.arc(0,0,12,0,7); c.restore(); c.set_line_width(lw); c.set_source_rgba(.3,.85,1,a*q) if lw>3 else c.set_source_rgba(.85,1,1,a); c.stroke()
    if x!=64:
        g=cc.RadialGradient(x-1,91,0,x,92,6); g.add_color_stop_rgb(0,1,1,1); g.add_color_stop_rgb(1,.35,.5,1); c.set_source(g); c.arc(x,92,5.5,0,7); c.fill()
c.new_path(); [c.line_to(*p) for p in((64,84),(75.5,107.5),(52.5,107.5))]; c.close_path(); c.set_source_rgb(1,.9,.6); c.fill(); sf.write_to_png('/tmp/i.png'); icon=Image.open('/tmp/i.png').convert('RGBA').resize((128,128),Image.LANCZOS)
t,w=text('HALO',12.5,128,128,26,124,[(0,(.02,.02,.05)),(1,(.02,.02,.05))],None,2.1,False,1); icon.alpha_composite(t)
r,w=text('NIIGI G.B.',12.5,168,16,1,13,[(0,(1,1,1)),(1,(1,1,1))],None,1.55,False,0,.7); print(w)
F[0x901]=ninja.pvr(ID+0x901,512,128,rgba(nm),2); F[0x902]=ninja.pvr(ID+0x902,128,128,rgba(icon),0); F[0x712]=ninja.pvr(ID+0x712,32,32,[b'\xff'*4]*1024,1); F[0x3000]=np.array(r)[...,3].tobytes()
h,b,o=b'FAI1'+struct.pack('<I',len(F)),b'',8+12*len(F)
for n,d in sorted(F.items()): d+=bytes(-len(d)&31); h+=struct.pack('<3I',n,o+len(b),len(d)); b+=d
open(sys.argv[1] if len(sys.argv)>1 else os.path.join(HERE,'..','enhanced','niigi.dat'),'wb').write(h+b)
W=Image.new('RGB',(520,300),(60,60,90)); W.paste(nm,(0,0),nm); W.paste(icon,(0,140),icon); W.paste(r,(200,160),r); W.save('/tmp/own.png')
