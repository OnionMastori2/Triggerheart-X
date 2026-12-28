"""tex.py - his texture, 256 x 256: atlas.png."""
import cairocffi as C, numpy as np
from PIL import Image
S=4; N=256
sf=C.ImageSurface(C.FORMAT_RGB24,N*S,N*S); c=C.Context(sf); c.scale(S,S)
R={}
def reg(n,x,y,w,h): R[n]=(x,y,w,h); c.save(); c.rectangle(x,y,w,h); c.clip(); c.translate(x,y)
def end(): c.restore()
def grad(w,h,st,horiz=False):
    g=C.LinearGradient(0,0,w if horiz else 0,0 if horiz else h)
    for p,q in st: g.add_color_stop_rgb(p,*[v/255 for v in q])
    c.set_source(g); c.rectangle(0,0,w,h); c.fill()
def col(r,g,b,a=1): c.set_source_rgba(r/255,g/255,b/255,a)
def poly(p,close=True):
    c.move_to(*p[0]); [c.line_to(*q) for q in p[1:]]
    if close: c.close_path()
def line(p,w,*q): col(*q); c.set_line_width(w); poly(p,False); c.stroke()
RED,DR,HR=(134,8,10),(78,0,8),(184,26,24)
# fur/suit: u around, v along
reg('fur',0,0,64,64); grad(64,64,[(0,HR),(.35,RED),(1,DR)])
for i in range(9): line([(3+7*i,0),(5+7*i,64)],.5,60,0,6,.35)
end()
reg('white',64,0,64,64); grad(64,64,[(0,(255,255,255)),(.5,(232,236,244)),(1,(164,172,196))])
for x in(16,48): line([(x,0),(x,64)],1,96,104,136,.8)
line([(0,44),(16,38),(48,38),(64,44)],1,96,104,136,.8); line([(16,12),(48,12)],.8,150,158,184,.8)
col(0,214,236); c.rectangle(26,42,12,3); c.fill(); end()
reg('redarm',128,0,64,64); grad(64,64,[(0,(214,34,30)),(.4,(150,12,14)),(1,(84,0,10))])
line([(0,20),(20,26),(44,26),(64,20)],1.2,50,0,8); line([(32,26),(32,64)],1,50,0,8); col(255,255,255,.85); poly([(20,28),(44,28),(40,34),(24,34)]); c.fill(); col(0,230,245); c.rectangle(8,46,14,3); c.rectangle(42,46,14,3); c.fill(); end()
reg('brown',192,0,32,32); grad(32,32,[(0,(166,82,22)),(.5,(127,51,0)),(1,(84,32,0))]); end()
reg('cyan',224,0,32,32); grad(32,32,[(0,(180,255,255)),(.4,(0,240,250)),(1,(0,168,200))]); end()
reg('red',192,32,32,32); grad(32,32,[(0,(255,70,60)),(.5,(236,10,10)),(1,(150,0,8))]); end()
reg('black',224,32,32,32); grad(32,32,[(0,(110,120,150)),(.18,(44,46,60)),(.6,(16,16,24)),(1,(8,8,14))]); line([(0,16),(32,16)],.7,90,96,120,.6); end()
reg('metal',0,64,32,32); grad(32,32,[(0,(150,156,176)),(.5,(92,96,118)),(1,(48,50,68))]); line([(0,10),(32,10)],.8,30,32,46); line([(0,22),(32,22)],.8,30,32,46); end()
reg('pure',32,64,32,32); grad(32,32,[(0,(255,255,255)),(1,(222,226,238))]); end()
reg('blue',0,96,32,32); grad(32,32,[(0,(196,232,255)),(.4,(155,211,255)),(1,(92,150,214))]); end()
reg('glow',32,96,32,32); grad(32,32,[(0,(255,255,255)),(.5,(170,250,255)),(1,(0,220,245))]); end()
# tail tip: jagged white/red
reg('tailtip',64,64,64,64); grad(64,64,[(0,HR),(.4,RED),(1,DR)]); col(250,250,255); poly([(0,28),(6,16),(12,30),(19,12),(26,28),(33,14),(40,30),(47,13),(54,28),(60,16),(64,28),(64,64),(0,64)]); c.fill_preserve(); col(40,0,6); c.set_line_width(1.2); c.stroke(); end()
# ear outside (white tip over cyan), v 0 tip -> 1 base
reg('ear',128,64,32,64); grad(32,64,[(0,(255,255,255)),(.6,(226,230,242)),(.62,(20,24,36)),(.65,(0,245,255)),(1,(0,160,196))]); line([(16,0),(16,40)],.8,150,158,184,.8); end()
reg('earin',160,64,32,64); grad(32,64,[(0,(255,255,255)),(.34,(226,230,242)),(.36,(30,0,6)),(.39,(255,44,36)),(1,(170,0,10))]); end()
# torso around (u .5 = front), v 0 top
reg('torso',0,128,96,64); grad(96,64,[(0,HR),(.4,RED),(1,DR)])
W=[(35,0),(33,22),(37,44),(48,56),(59,44),(63,22),(61,0)]
col(246,247,252); poly(W); c.fill(); g=C.LinearGradient(0,10,0,60); g.add_color_stop_rgba(0,.6,.64,.76,0); g.add_color_stop_rgba(1,.55,.6,.74,.9); c.set_source(g); poly(W); c.fill()
line(W,1.6,24,10,18); line([(x+(-2.4 if x<48 else 2.4 if x>48 else 0),y+(2.5 if x==48 else 0)) for x,y in W],1.1,0,236,248)
line([(48,30),(48,55)],.8,130,138,164,.9); line([(38,36),(58,36)],.8,130,138,164,.7)
for x in(12,84): line([(x,0),(x+(4 if x<48 else -4),64)],1,54,0,8)
end()
# handheld face (top/screen)
reg('hand',96,128,64,32); grad(64,32,[(0,(190,230,255)),(.5,(155,211,255)),(1,(104,166,226))]); col(60,96,150); c.rectangle(13,3,38,26); c.fill(); g=C.LinearGradient(14,4,50,28); g.add_color_stop_rgb(0,1,1,1); g.add_color_stop_rgb(.5,.82,.97,1); g.add_color_stop_rgb(1,.5,.9,1); c.set_source(g); c.rectangle(14.5,4.5,35,23); c.fill()
line([(7,10),(7,18)],2,70,112,170); line([(3,14),(11,14)],2,70,112,170)
for x,y in((57,9),(57,19),(53.5,14),(60.5,14)): col(70,112,170); c.arc(x,y,1.6,0,7); c.fill()
end()
# disc
reg('disc',160,128,64,64); grad(64,64,[(0,(60,70,96)),(1,(60,70,96))])      # the hoop of a bubble blower: film and rim
g=C.RadialGradient(26,22,2,32,32,32); [g.add_color_stop_rgb(p,*[v/255 for v in q]) for p,q in ((0,(255,255,255)),(.3,(206,240,255)),(.6,(150,214,255)),(.8,(196,190,255)),(1,(150,240,250)))]
c.set_source(g); c.arc(32,32,31,0,7); c.fill()
col(255,255,255,.75); c.set_line_width(3); c.arc(32,32,21,3.5,4.6); c.stroke(); col(255,190,240,.6); c.set_line_width(2.5); c.arc(32,32,22,.3,1.5); c.stroke()
col(250,252,255); c.set_line_width(4); c.arc(32,32,29,0,7); c.stroke(); col(0,214,236); c.set_line_width(1.5); c.arc(32,32,26.6,0,7); c.stroke(); end()
# face, front projection
reg('face',0,192,64,64); c.scale(.5,.5)
grad(128,128,[(0,(150,68,14)),(.3,(127,51,0)),(.55,(104,38,0)),(1,(104,38,0))])
col(134,8,10); poly([(0,66),(20,60),(64,62),(108,60),(128,66),(128,128),(0,128)]); c.fill()
line([(0,66),(20,60),(64,62),(108,60),(128,66)],2.5,30,4,6)
line([(26,68),(42,70),(56,80)],2,60,0,6); line([(102,68),(86,70),(72,80)],2,60,0,6)
col(250,250,254); poly([(0,78),(30,79),(52,83),(76,83),(98,79),(128,78),(128,128),(0,128)]); c.fill(); line([(0,78),(30,79),(52,83),(76,83),(98,79),(128,78)],2.5,30,4,6)
end()
# visor with eyes: u across, v down
reg('visor',64,192,64,32); grad(64,32,[(0,(84,92,124)),(.2,(26,28,40)),(.6,(8,8,14)),(1,(22,22,36))]); col(255,255,255,.13); poly([(4,0),(22,0),(12,32),(-4,32)]); c.fill()
for s in(-1,1):
    x=32+s*13
    col(150,66,6); poly([(x-s*7,8),(x+s*6.5,5.5),(x+s*7.5,17),(x+s*4,25),(x-s*4,25.5),(x-s*6.5,20)]); c.fill()
    col(206,110,28); poly([(x-s*5,17),(x+s*6,15),(x+s*3.6,23.5),(x-s*3.6,24)]); c.fill()
    col(14,6,2); c.save(); c.translate(x,15.5); c.scale(.62,1); c.arc(0,0,5.6,0,7); c.restore(); c.fill()
    col(255,255,255); c.arc(x+2.2,11,2.1,0,7); c.fill(); col(255,255,255,.75); c.arc(x-2,20.5,1,0,7); c.fill()
end()
sf.write_to_png('atlas4.png'); A=Image.open('atlas4.png').convert('RGB').resize((N,N),Image.BOX); A.save('atlas.png')
