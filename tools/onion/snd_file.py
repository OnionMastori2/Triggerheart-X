"""snd_file.py - reads a MUGEN voice pack (.snd)."""
import struct


def read(path):
    b=open(path,"rb").read(); o=struct.unpack_from("<I",b,20)[0]; S={}; seen=set()
    while o and o<len(b)-16 and o not in seen:
        seen.add(o); nx,l,g,i=struct.unpack_from("<4I",b,o); S[g,i]=b[o+16:o+16+l]; o=nx
    return S


def dec(d):
    if d[:4]!=b'RIFF': return None
    p=12; f=None; a=None
    while p+8<=len(d):
        t,l=d[p:p+4],struct.unpack_from('<I',d,p+4)[0]
        if t==b'fmt ': f=struct.unpack_from('<HHIIHH',d,p+8)
        if t==b'data': a=d[p+8:p+8+l]
        p+=8+l+(l&1)
    return f,a
