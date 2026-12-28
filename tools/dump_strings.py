#!/usr/bin/env python3
"""Dump the Shift-JIS text strings from 1ST_READ.BIN as a TSV for translation.

Output columns: address (guest, 0x8C010000 base), byte length, Japanese text
(newlines shown as \\n), plus empty English and notes columns.

A string is kept when it is NUL-terminated, decodes as cp932, and contains
real kana/kanji (so random binary that happens to decode is mostly skipped).

The output is derived from the game, so write it outside the repo
(README §7: only translation-authored files are committed).

Usage: dump_strings.py <1ST_READ.BIN> <out.tsv> [--base 0x8C010000]
"""
import argparse, re

def is_text(s):
    kana = sum(1 for ch in s if '\u3040' <= ch <= '\u30ff')
    cjk = sum(1 for ch in s if '\u4e00' <= ch <= '\u9fff')
    odd = sum(1 for ch in s if ('\uff61' <= ch <= '\uff9f') or ch in '\ufffd')  # half-width kana = junk here
    return kana + cjk >= 2 and kana >= cjk and odd <= len(s) // 8

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('bin'); ap.add_argument('out')
    ap.add_argument('--base', type=lambda v: int(v, 0), default=0x8C010000)
    a = ap.parse_args()
    d = open(a.bin, 'rb').read()
    rows, i = [], 0
    # candidate runs: printable ASCII / SJIS lead+trail bytes / newline, ended by NUL
    for m in re.finditer(rb'(?:[\x20-\x7e\n]|[\x81-\x9f\xe0-\xfc][\x40-\x7e\x80-\xfc])+\x00', d):
        raw = m.group()[:-1]
        try:
            s = raw.decode('cp932')
        except UnicodeDecodeError:
            continue
        # trim leading garbage before the first kana/full-width char
        k = next((j for j, ch in enumerate(s) if '\u3000' <= ch <= '\u30ff' or '\uff01' <= ch <= '\uff5e'), None)
        if k is None:
            continue
        lead = len(s[:k].encode('cp932'))
        s = s[k:]
        if is_text(s):
            rows.append((a.base + m.start() + lead, len(raw) - lead, s))
    with open(a.out, 'w', encoding='utf-8') as f:
        f.write('address\tbytes\tjapanese\tenglish\tnotes\n')
        for addr, n, s in rows:
            f.write(f'{addr:08X}\t{n}\t' + s.replace('\n', '\\n').replace('\t', '\\t') + '\t\t\n')
    print(f'{len(rows)} strings -> {a.out}')

if __name__ == '__main__':
    main()
