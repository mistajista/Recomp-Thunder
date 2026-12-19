import sys, re, collections
sys.path.insert(0, 'tools'); from dis6809 import decode
asm, rom, base = sys.argv[1], open(sys.argv[2], 'rb').read(), int(sys.argv[3], 16)
code = set()
for ln in open(asm):
    m = re.match(r'  ([0-9A-F]{4})  ([0-9A-F]+) ', ln)
    if m:
        a = int(m.group(1), 16); n = len(m.group(2)) // 2
        code.update(range(a, a + n))
rd = lambda a: rom[a - base] if base <= a < base + len(rom) else None
# 16-bit words anywhere in ROM -> how often each address is referenced
refs = collections.Counter((rom[i] << 8 | rom[i+1]) for i in range(len(rom) - 1))
gaps = []; a = base
while a < base + len(rom):
    if a in code: a += 1; continue
    s = a
    while a < base + len(rom) and a not in code: a += 1
    gaps.append((s, a))
fill = lambda s, e: all(rom[x - base] in (0xFF,) for x in range(s, e))
tot = sum(e - s for s, e in gaps); ff = sum(e - s for s, e in gaps if fill(s, e))
print(f'untraced {tot} bytes in {len(gaps)} gaps; {ff} bytes are $FF padding')
sus = []
for s, e in gaps:
    if fill(s, e) or e - s < 6: continue
    # does the gap start look like a run of valid code ending in RTS/JMP/BRA that is pointed to somewhere?
    p = s; n = 0; ok = False
    while p < e:
        i = decode(rd, p)
        if i is None: break
        n += 1; p += i.size
        if i.name in ('RTS', 'RTI', 'JMP', 'BRA', 'LBRA', 'PULS') and (i.name != 'PULS' or 'PC' in i.text): ok = True; break
    if ok and n >= 4 and refs[s] > 0: sus.append((s, e, n, refs[s]))
print('gaps that look like referenced code:', len(sus))
for s, e, n, r in sus[:40]: print(f'  {s:04X}-{e-1:04X} ({e-s} bytes) {n} insns to return, referenced {r}x')
