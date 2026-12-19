#!/usr/bin/env python3
"""Tracing disassembler for the Hitachi HD63701 (6801 + HD6301 extensions).
Built for Rolling Thunder's MCU: internal ROM at F000-FFFF (cus60-60a1.mcu) and the
external program ROM at 4000-BFFF (rt3_4.6b).

Usage: dis6301.py <rom_dir> <out_dir>
"""
import sys, os, json, re
from collections import defaultdict

OPS = {}
def op(c, n, m): OPS[c] = (n, m)

for c, n in [(0x01,'NOP'),(0x04,'LSRD'),(0x05,'ASLD'),(0x06,'TAP'),(0x07,'TPA'),(0x08,'INX'),(0x09,'DEX'),
             (0x0A,'CLV'),(0x0B,'SEV'),(0x0C,'CLC'),(0x0D,'SEC'),(0x0E,'CLI'),(0x0F,'SEI'),(0x10,'SBA'),
             (0x11,'CBA'),(0x16,'TAB'),(0x17,'TBA'),(0x18,'XGDX'),(0x19,'DAA'),(0x1A,'SLP'),(0x1B,'ABA'),
             (0x30,'TSX'),(0x31,'INS'),(0x32,'PULA'),(0x33,'PULB'),(0x34,'DES'),(0x35,'TXS'),(0x36,'PSHA'),
             (0x37,'PSHB'),(0x38,'PULX'),(0x39,'RTS'),(0x3A,'ABX'),(0x3B,'RTI'),(0x3C,'PSHX'),(0x3D,'MUL'),
             (0x3E,'WAI'),(0x3F,'SWI'),
             (0x12,'ASX1'),(0x13,'ASX2')]:   # undocumented: X += M[S+1] (per MAME undoc1/undoc2)
    op(c, n, 'inh')
BR = ['BRA','BRN','BHI','BLS','BCC','BCS','BNE','BEQ','BVC','BVS','BPL','BMI','BGE','BLT','BGT','BLE']
for i, n in enumerate(BR): op(0x20 + i, n, 'rel8')
for lo, n in [(0,'NEG'),(3,'COM'),(4,'LSR'),(6,'ROR'),(7,'ASR'),(8,'ASL'),(9,'ROL'),(0xA,'DEC'),
              (0xC,'INC'),(0xD,'TST'),(0xE,'JMP'),(0xF,'CLR')]:
    if n != 'JMP': op(0x40 + lo, n + 'A', 'inh'); op(0x50 + lo, n + 'B', 'inh')
    op(0x60 + lo, n, 'idx'); op(0x70 + lo, n, 'ext')
for lo, n in [(1,'AIM'),(2,'OIM'),(5,'EIM'),(0xB,'TIM')]:
    op(0x60 + lo, n, 'bit_idx'); op(0x70 + lo, n, 'bit_dir')
GA = ['SUBA','CMPA','SBCA','SUBD','ANDA','BITA','LDAA','STAA','EORA','ADCA','ORAA','ADDA','CPX','JSR','LDS','STS']
GB = ['SUBB','CMPB','SBCB','ADDD','ANDB','BITB','LDAB','STAB','EORB','ADCB','ORAB','ADDB','LDD','STD','LDX','STX']
W16 = {'SUBD','ADDD','CPX','LDS','LDD','LDX'}
for base, grp in [(0x80, GA), (0xC0, GB)]:
    for i, n in enumerate(grp):
        for j, mode in enumerate(['imm', 'dir', 'idx', 'ext']):
            c = base + j * 0x10 + i
            if mode == 'imm':
                if n in ('STAA','STAB','STS','STD','STX'): continue
                if n == 'JSR': op(0x8D, 'BSR', 'rel8'); continue
                mode = 'imm16' if n in W16 else 'imm8'
            op(c, n, mode)
BRANCH_COND = set(BR[1:])

def s8(v): return v - 256 if v & 0x80 else v

class Insn:
    __slots__ = ('addr','size','name','mode','text','target','ea','flow','bytes','idx_off')

def decode(rd, addr):
    pc = addr
    def nb():
        nonlocal pc
        v = rd(pc); pc = (pc + 1) & 0xFFFF
        if v is None: raise IndexError
        return v
    try:
        c = nb()
        if c not in OPS: return None
        name, mode = OPS[c]
        i = Insn(); i.addr = addr; i.name = name; i.mode = mode
        i.target = i.ea = i.flow = i.idx_off = None
        if mode == 'inh': o = ''
        elif mode == 'imm8': o = f'#${nb():02X}'
        elif mode == 'imm16': v = nb() << 8 | nb(); o = f'#${v:04X}'; i.ea = ('imm', v)
        elif mode == 'dir': v = nb(); o = f'<${v:02X}'; i.ea = ('dir', v)
        elif mode == 'ext': v = nb() << 8 | nb(); o = f'${v:04X}'; i.ea = ('ext', v)
        elif mode == 'idx': v = nb(); o = f'${v:02X},X'; i.idx_off = v
        elif mode == 'rel8': v = s8(nb()); i.target = (pc + v) & 0xFFFF; o = f'${i.target:04X}'
        elif mode == 'bit_idx': m = nb(); v = nb(); o = f'#${m:02X},${v:02X},X'
        elif mode == 'bit_dir': m = nb(); v = nb(); o = f'#${m:02X},<${v:02X}'; i.ea = ('dir', v)
        i.size = (pc - addr) & 0xFFFF
        i.bytes = bytes(rd(addr + k) for k in range(i.size))
        if name in ('JMP', 'JSR'):
            if mode == 'ext': i.target = i.ea[1]
            if i.target is None: i.flow = 'indirect_jmp' if name == 'JMP' else 'indirect_call'
            else: i.flow = 'jmp' if name == 'JMP' else 'call'
        elif name == 'BRA': i.flow = 'jmp'
        elif name == 'BSR': i.flow = 'call'
        elif name in BRANCH_COND: i.flow = 'branch' if name != 'BRN' else None
        elif name in ('RTS', 'RTI'): i.flow = 'return'
        elif name == 'SWI': i.flow = 'call_vec'
        i.text = f'{name:<6}{o}'.rstrip()
        return i
    except IndexError:
        return None

VECTORS = [(0xFFEE,'TRAP'),(0xFFF0,'SCI'),(0xFFF2,'TOF'),(0xFFF4,'OCF'),(0xFFF6,'ICF'),(0xFFF8,'IRQ1'),
           (0xFFFA,'SWI'),(0xFFFC,'NMI'),(0xFFFE,'RESET')]
HW = [(0x0000,0x001F,'MCU_REGS'),(0x0080,0x00FF,'IRAM'),(0x1000,0x13FF,'CUS30'),(0x1400,0x1FFF,'RAM'),
      (0x2000,0x2000,'YM2151_ADDR'),(0x2001,0x2001,'YM2151_DATA'),(0x2020,0x2020,'IN0'),(0x2021,0x2021,'IN1'),
      (0x2030,0x2030,'DSW0'),(0x2031,0x2031,'DSW1'),(0xB000,0xB000,'UNK_B000'),(0xB800,0xB800,'UNK_B800')]

def main():
    romdir, outdir = sys.argv[1:3]
    irom = open(os.path.join(romdir, 'cus60-60a1.mcu'), 'rb').read()
    xrom = open(os.path.join(romdir, 'rt3_4.6b'), 'rb').read()
    def rd(a):
        a &= 0xFFFF
        if 0xF000 <= a: return irom[a - 0xF000]
        if 0x4000 <= a < 0xC000: return xrom[a - 0x4000]
        return None
    is_rom = lambda a: rd(a) is not None
    def hwname(a):
        for lo, hi, n in HW:
            if lo <= a <= hi: return n if lo == hi else f'{n}+${a-lo:X}'
        return None

    PRIOR_CODE, PRIOR_TABLES, PRIOR_INSNS = set(), set(), None
    for it in range(12):
        insns, labels, tables, unresolved, problems = trace(rd, is_rom, PRIOR_CODE, PRIOR_TABLES, PRIOR_INSNS)
        if (set(insns), set(tables)) == (PRIOR_CODE, PRIOR_TABLES): break
        PRIOR_CODE, PRIOR_TABLES, PRIOR_INSNS = set(insns), set(tables), insns

    main.result = (insns, labels)
    os.makedirs(outdir, exist_ok=True)
    with open(os.path.join(outdir, 'mcu.asm'), 'w') as f:
        prev = None
        for a in sorted(insns):
            i = insns[a]
            if prev is not None and prev != a: f.write('\n')
            if a in labels: f.write(f'{labels[a]}:\n')
            cmt = ''
            if i.ea and i.ea[0] in ('ext', 'dir'):
                n = hwname(i.ea[1]); cmt = f'  ; {n}' if n else ''
            if i.target is not None and i.target in labels: cmt += f'  ; -> {labels[i.target]}'
            f.write(f'  {a:04X}  {i.bytes.hex().upper():<10} {i.text}{cmt}\n')
            prev = a + i.size
    ib = sum(i.size for a, i in insns.items() if a >= 0xF000)
    xb = sum(i.size for a, i in insns.items() if a < 0xF000)
    rep = {'traced_internal_bytes': ib, 'internal_rom_bytes': len(irom),
           'traced_external_bytes': xb, 'external_rom_bytes': len(xrom),
           'instructions': len(insns), 'subroutines': sum(1 for n in labels.values() if n.startswith('sub_')),
           'unresolved_indirect': [f'{a:04X}  {t}' for a, t in unresolved],
           'problems': [f'{a:04X}  {m}' for a, m in problems],
           'hook_dispatch': {f'{a:04X}': [t if isinstance(t, str) else f'{t:04X}' for t in v] for a, v in sorted(trace.hooks.items())},
           'jump_tables': {f'{t:04X}': {'site': f"{v['site']:04X}", 'kind': v['kind'],
                           'entries': [f'{e:04X}' for e in v['entries']]} for t, v in tables.items()}}
    json.dump(rep, open(os.path.join(outdir, 'mcu_report.json'), 'w'), indent=1)
    print(json.dumps({k: (v if not isinstance(v, (list, dict)) else len(v)) for k, v in rep.items()}, indent=1))

TASK_BASE = 0x11C0
HOOK_OFFSETS = set()      # task-block offsets the code uses as handler addresses
DP_FROM_BLK = {}          # dp address -> task-block offsets copied into it      # BIOS keeps a pointer to the current task block in <$AE

def build_slots(rd, is_rom, insns):
    """Candidate 16-bit code pointers for each 'slot': ('blk', offset) in the task block, ('dp', addr) in RAM."""
    slots = {}
    def put(k, v):
        if is_rom(v) and decode(rd, v) is not None: slots.setdefault(k, set()).add(v)
    blk = bytearray(rd(0xF18E + k) for k in range(0x7C))          # BIOS default task block
    if rd(0x8000) == 0xA6:                                         # game's patch script
        p = 0x8007
        while rd(p) != 0xFF:
            off, n = rd(p), rd(p + 1)
            for k in range(n): blk[off + k] = rd(p + 2 + k)
            p += 2 + n
    for off in range(0, 0x7C - 1): put(('blk', off), blk[off] << 8 | blk[off + 1])
    # symbolic walk over straight-line code: track X (= task block?) and D/X immediate values
    for a in sorted(insns):
        pass
    changed = True
    while changed:
        changed = False
        before = sum(len(v) for v in slots.values())
        x_is_blk = False; dval = set(); xval = set(); dsrc = None
        prev_end = None
        for a in sorted(insns):
            i = insns[a]
            if prev_end != a: x_is_blk = False; dval = set(); xval = set(); dsrc = None
            prev_end = a + i.size
            n, t = i.name, i.text
            if n == 'LDX':
                if i.mode == 'dir' and i.ea[1] == 0xAE: x_is_blk = True; xval = set()
                elif i.mode == 'imm16': x_is_blk = False; xval = {i.ea[1]}
                elif i.mode == 'dir': x_is_blk = False; xval = set(slots.get(('dp', i.ea[1]), ()))
                elif i.mode == 'idx' and x_is_blk: xval = set(slots.get(('blk', i.idx_off), ())); x_is_blk = False
                else: x_is_blk = False; xval = set()
            elif n == 'LDD':
                dsrc = None
                if i.mode == 'imm16': dval = {i.ea[1]}
                elif i.mode == 'idx' and x_is_blk: dval = set(slots.get(('blk', i.idx_off), ())); dsrc = i.idx_off
                elif i.mode == 'dir': dval = set(slots.get(('dp', i.ea[1]), ()))
                else: dval = set()
            elif n in ('STD', 'STX'):
                vals = dval if n == 'STD' else xval
                if i.mode == 'dir': k = ('dp', i.ea[1])
                elif i.mode == 'idx' and x_is_blk: k = ('blk', i.idx_off)
                else: k = None
                if k:
                    for v in vals: put(k, v)
                    if n == 'STD' and k[0] == 'dp' and dsrc is not None: DP_FROM_BLK.setdefault(k[1], set()).add(dsrc)
            elif n in ('XGDX',): dval, xval = xval, dval; x_is_blk = False
            elif n.endswith(('A', 'B')) and n not in ('STAA', 'STAB', 'CMPA', 'CMPB', 'TSTA', 'TSTB', 'BITA', 'BITB', 'PSHA', 'PSHB'):
                dval = set()
            elif n in ('INX', 'DEX', 'ABX', 'TSX', 'PULX'): x_is_blk = False; xval = set()
            elif i.flow in ('call', 'indirect_call'): x_is_blk = False; dval = set(); xval = set()
        changed = sum(len(v) for v in slots.values()) != before
    return slots

def trace(rd, is_rom, PRIOR_CODE, PRIOR_TABLES, PRIOR_INSNS=None):
    insns, labels, tables, hooks = {}, {}, {}, {}
    unresolved, problems = [], []
    by_end = {}; branch_src = {}
    work = []
    def add(a, name):
        if a not in labels: labels[a] = name
        work.append(a)
    for va, vn in VECTORS:
        t = rd(va) << 8 | rd(va + 1)
        if is_rom(t): add(t, f'vec_{vn}')
    # external program header: $A6 signature at 8000, entry point at 8001 (checked by the BIOS reset code)
    if rd(0x8000) == 0xA6: add(rd(0x8001) << 8 | rd(0x8002), 'ext_entry')
    # BIOS default handlers (replaced by the game's patch script, traced for completeness)
    for off in sorted(HOOK_OFFSETS):
        t = rd(0xF18E + off) << 8 | rd(0xF18F + off)
        if 0xF000 <= t and decode(rd, t) is not None: add(t, f'bios_default_{off:02X}')

    def preds(a, n=12):
        out = []
        while len(out) < n:
            p = by_end.get(a)
            if p is None or insns[p].flow in ('jmp', 'return', 'indirect_jmp'):
                p = branch_src.get(a)     # reached only by a branch: walk back through the branch
            if p is None: break
            a = p; out.append(insns[a])
        return list(reversed(out))

    def read_table(base, kind, site):
        ents = []; limit = 0x10000
        for off in range(0, 0x100, 2):
            a = base + off
            if a >= limit: break
            if off and (a in insns or a in PRIOR_CODE or a in PRIOR_TABLES): break
            hi, lo = rd(a), rd(a + 1)
            if hi is None or lo is None: break
            t = hi << 8 | lo
            if not is_rom(t) or decode(rd, t) is None: break
            if t > base: limit = min(limit, t)
            ents.append(t)
        tables[base] = {'site': site, 'kind': kind, 'entries': ents}
        for t in ents: add(t, f"{'sub' if kind == 'call' else 'L'}_{t:04X}")
        return ents

    slots = build_slots(rd, is_rom, PRIOR_INSNS or {})

    def resolve_hook(i):
        if i.mode != 'idx' or i.idx_off != 0: return False
        seq = preds(i.addr, 3) + [i]
        if len(seq) < 2: return False
        g = seq[-2]
        cands = None
        if g.name == 'LDX' and g.mode == 'dir':
            cands = slots.get(('dp', g.ea[1]))
            HOOK_OFFSETS.update(DP_FROM_BLK.get(g.ea[1], ()))
        elif g.name == 'LDX' and g.mode == 'idx' and len(seq) >= 3 and seq[-3].name == 'LDX' and seq[-3].mode == 'dir' and seq[-3].ea[1] == 0xAE:
            HOOK_OFFSETS.add(g.idx_off)
            cands = slots.get(('blk', g.idx_off))
        if not cands:
            if g.name == 'LDX' and g.mode == 'idx' and seq[-3].ea and seq[-3].ea[1] == 0xAE:
                hooks[i.addr] = ['UNUSED']   # placeholder 0000-0003: interrupt never enabled
                return True
            return False
        hooks[i.addr] = sorted(cands)
        for t in cands:
            if t == 'UNUSED': continue
            add(t, f"{'hook' if i.name == 'JSR' else 'hookj'}_{t:04X}")
        return True

    def resolve(i):
        if resolve_hook(i): return True
        if i.mode == 'idx' and i.idx_off == 0:
            for g in reversed(preds(i.addr, 4)):
                if g.name == 'LDX':
                    if g.mode == 'ext' and is_rom(g.ea[1]):
                        t = rd(g.ea[1]) << 8 | rd(g.ea[1] + 1)
                        hooks[i.addr] = [t] if is_rom(t) else []
                        if is_rom(t): add(t, f'hookj_{t:04X}')
                        return True
                    break
        # pattern: LDX #tbl ... ABX ... LDX 0,X ... JMP/JSR 0,X   (or JMP/JSR n,X directly after ABX)
        seq = preds(i.addr) + [i]
        k = len(seq) - 1
        if i.mode != 'idx': return False
        j = k - 1; deref = False
        while j >= 0 and seq[j].name in ('PULA', 'PULB', 'INS'): j -= 1
        if j >= 0 and seq[j].name == 'LDX' and seq[j].mode == 'idx':
            deref = True; off = seq[j].idx_off; j -= 1
        if not deref: return False
        bases = []
        while j >= 0:
            g = seq[j]
            if g.flow in ('jmp', 'return', 'indirect_jmp'): break
            if g.name == 'LDX' and g.mode == 'imm16': bases.append(g.ea[1] + off); break
            if g.name in ('LDX', 'TSX', 'PULX', 'XGDX'): break
            j -= 1
        if not bases: return False
        kind = 'call' if i.name == 'JSR' else 'jmp'
        for b in bases: read_table(b, kind, i.addr)
        return True

    while work:
        a = work.pop()
        while True:
            if a in insns: break
            i = decode(rd, a)
            if i is None: problems.append((a, 'invalid opcode')); break
            insns[a] = i; by_end[(a + i.size) & 0xFFFF] = a
            if i.flow in ('jmp', 'call', 'branch'):
                if i.flow == 'branch': branch_src.setdefault(i.target, a)
                if is_rom(i.target):
                    add(i.target, f"{'sub' if i.flow == 'call' else 'L'}_{i.target:04X}")
                else: problems.append((a, f'target ${i.target:04X} outside ROM'))
            if i.flow in ('indirect_jmp', 'indirect_call', 'call_vec'):
                if not resolve(i): unresolved.append((a, i.text))
            if i.flow in ('jmp', 'return', 'indirect_jmp'): break
            a = (a + i.size) & 0xFFFF
            if not is_rom(a): break
    trace.hooks = hooks
    return insns, labels, tables, unresolved, problems

def trace_mcu(romdir, outdir):
    sys.argv = [sys.argv[0], romdir, outdir]
    main()
    return main.result

if __name__ == '__main__':
    main()
