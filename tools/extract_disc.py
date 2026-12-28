#!/usr/bin/env python3
"""Extract files from the GD-ROM high-density area (track03) of a .gdi dump.

Usage:
  extract_disc.py <track03.bin> --list
  extract_disc.py <track03.bin> <outdir> [--all | --ext .BIN,.DRV,...]

IP.BIN (the first 16 sectors of track03) and 1ST_READ.BIN are always extracted.
track03 of HDR-0115 starts at LBA 45000 with raw 2352-byte Mode 1 sectors.
"""
import argparse, os, struct, sys

SECTOR_RAW, SECTOR_DATA, HEADER = 2352, 2048, 16

class Track:
    def __init__(self, path, base_lba):
        self.f, self.base = open(path, 'rb'), base_lba
    def read(self, lba, count=1):
        out = bytearray()
        for i in range(count):
            self.f.seek((lba - self.base + i) * SECTOR_RAW + HEADER)
            out += self.f.read(SECTOR_DATA)
        return bytes(out)

def walk(trk, lba, size, path, files):
    data = trk.read(lba, (size + SECTOR_DATA - 1) // SECTOR_DATA)
    i = 0
    while i < len(data):
        rec_len = data[i]
        if rec_len == 0:                       # pad to next sector
            i = (i // SECTOR_DATA + 1) * SECTOR_DATA
            continue
        rec = data[i:i + rec_len]
        ext_lba = struct.unpack_from('<I', rec, 2)[0]
        ext_size = struct.unpack_from('<I', rec, 10)[0]
        flags, name_len = rec[25], rec[32]
        name = rec[33:33 + name_len]
        if name not in (b'\0', b'\1'):
            name = name.decode('ascii', 'replace').split(';')[0]
            if flags & 2:
                walk(trk, ext_lba, ext_size, path + name + '/', files)
            else:
                files.append((path + name, ext_lba, ext_size))
        i += rec_len

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('track03')
    ap.add_argument('outdir', nargs='?')
    ap.add_argument('--base-lba', type=int, default=45000)
    ap.add_argument('--list', action='store_true')
    ap.add_argument('--all', action='store_true')
    ap.add_argument('--ext', default='.BIN,.DRV')
    ap.add_argument('--skip-existing', action='store_true', help='leave files that already exist with the right size')
    a = ap.parse_args()

    trk = Track(a.track03, a.base_lba)
    pvd = trk.read(a.base_lba + 16)
    if pvd[1:6] != b'CD001':
        sys.exit('no ISO9660 PVD at LBA %d — wrong track or base LBA?' % (a.base_lba + 16))
    root = pvd[156:190]
    files = []
    walk(trk, struct.unpack_from('<I', root, 2)[0], struct.unpack_from('<I', root, 10)[0], '/', files)

    if a.list or not a.outdir:
        for p, l, s in files:
            print(f'{l:7d} {s:11d} {p}')
        print(f'{len(files)} files', file=sys.stderr)
        return

    exts = tuple(e.strip().upper() for e in a.ext.split(','))
    os.makedirs(a.outdir, exist_ok=True)
    with open(os.path.join(a.outdir, 'IP.BIN'), 'wb') as f:
        f.write(trk.read(a.base_lba, 16))
    n = 0
    for p, l, s in files:
        if a.all or p.upper().endswith(exts) or p.upper() == '/1ST_READ.BIN':
            dst = os.path.join(a.outdir, p.lstrip('/'))
            if a.skip_existing and os.path.exists(dst) and os.path.getsize(dst) == s:
                continue
            os.makedirs(os.path.dirname(dst), exist_ok=True)
            with open(dst, 'wb') as f:
                left, lba = s, l
                while left > 0:                       # in 1 MB pieces: SOUND.AFS alone is 92 MB
                    k = min(left, 512 * SECTOR_DATA)
                    f.write(trk.read(lba, (k + SECTOR_DATA - 1) // SECTOR_DATA)[:k])
                    left -= k; lba += 512
            n += 1
    print(f'extracted {n} files + IP.BIN to {a.outdir}')

if __name__ == '__main__':
    main()
