#!/usr/bin/env python3
"""Annotate addresses in text (stdin) with symbol names and library regions.
Usage: ... | annotate.py symbols/sdk_symbols.tsv symbols/regions.tsv"""
import csv, re, sys, bisect
sym = {}
for line in open(sys.argv[1], encoding='utf-8'):
    if line.startswith(('#', 'address')): continue
    p = line.rstrip('\n').split('\t')
    if len(p) > 1 and p[1]: sym[int(p[0], 16)] = p[1]
regs = [(int(r['start'], 16), int(r['end'], 16), r['library']) for r in csv.DictReader(open(sys.argv[2]), delimiter='\t')]
def note(m):
    a = int(m.group(0), 16)
    lib = next((l for lo, hi, l in regs if lo <= a < hi), None)
    if lib is None: return m.group(0)
    return m.group(0) + f' [{lib}' + (f': {sym[a]}' if a in sym else '') + ']'
for line in sys.stdin:
    sys.stdout.write(re.sub(r'\b8C0[0-9A-F]{5}\b', note, line) if 'CS ' in line else line)
