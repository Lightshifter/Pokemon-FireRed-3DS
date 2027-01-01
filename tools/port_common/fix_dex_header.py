#!/usr/bin/env python3
"""Size-neutral fix: Dex mode-select cursor treats LIST_HEADER (-3) like LIST_CANCEL (-2).
cmn r5,#2 / beq  ->  cmp r5,#0 / blt, so a negative header index uses the cancel icon
instead of indexing sTopMenuSelectionIconGfxPtrs[-3] and loading palette 0x00090000."""
import sys
from pathlib import Path
p = Path(sys.argv[1])
b = bytearray(p.read_bytes())
# Locate the function's section by symbol via simple scan of known instruction pair.
old_cmp = bytes.fromhex("020075e3")  # cmn r5, #2
new_cmp = bytes.fromhex("000055e3")  # cmp r5, #0
old_br = bytes.fromhex("1000000a")   # beq
new_br = bytes.fromhex("100000ba")   # blt
# Find pair 16 bytes apart: cmp at i, branch at i+16
hits = []
i = 0
while True:
    j = b.find(old_cmp, i)
    if j < 0:
        break
    if b[j+16:j+20] == old_br:
        hits.append(j)
    i = j + 1
if len(hits) != 1:
    # already patched?
    k = 0
    done = 0
    while True:
        j = b.find(new_cmp, k)
        if j < 0:
            break
        if b[j+16:j+20] == new_br:
            done += 1
        k = j + 1
    if done == 1 and not hits:
        sys.exit(0)
    raise SystemExit("fix_dex_header: expected one cmn/beq pair, found %d" % len(hits))
j = hits[0]
b[j:j+4] = new_cmp
b[j+16:j+20] = new_br
p.write_bytes(b)
