#!/usr/bin/env python3
"""Tracing (recursive-descent) disassembler for the Motorola 6809, with support for a
switched (banked) window. Built for Rolling Thunder (Namco System 86), but the CPU
tables are generic.

Usage: dis6809.py <cpu1|cpu2> <rom_dir> <out_dir>
"""
import sys, os, json, re
from collections import defaultdict

# ---------------------------------------------------------------- opcode tables
# mode codes: inh, imm8, imm16, dir, ext, idx, rel8, rel16, r2r (TFR/EXG), pshs/puls etc (stk)
OPS = {}
def op(code, name, mode): OPS[code] = (name, mode)

for b, n in [(0x00,'NEG'),(0x03,'COM'),(0x04,'LSR'),(0x06,'ROR'),(0x07,'ASR'),(0x08,'ASL'),
             (0x09,'ROL'),(0x0A,'DEC'),(0x0C,'INC'),(0x0D,'TST'),(0x0E,'JMP'),(0x0F,'CLR')]:
    op(b, n, 'dir'); op(b+0x60, n, 'idx'); op(b+0x70, n, 'ext')
    if n != 'JMP':
        op(b+0x40, n+'A', 'inh'); op(b+0x50, n+'B', 'inh')
for c, n, m in [(0x12,'NOP','inh'),(0x13,'SYNC','inh'),(0x16,'LBRA','rel16'),(0x17,'LBSR','rel16'),
                (0x19,'DAA','inh'),(0x1A,'ORCC','imm8'),(0x1C,'ANDCC','imm8'),(0x1D,'SEX','inh'),
                (0x1E,'EXG','r2r'),(0x1F,'TFR','r2r'),(0x30,'LEAX','idx'),(0x31,'LEAY','idx'),
                (0x32,'LEAS','idx'),(0x33,'LEAU','idx'),(0x34,'PSHS','stkS'),(0x35,'PULS','stkS'),
                (0x36,'PSHU','stkU'),(0x37,'PULU','stkU'),(0x39,'RTS','inh'),(0x3A,'ABX','inh'),
                (0x3B,'RTI','inh'),(0x3C,'CWAI','imm8'),(0x3D,'MUL','inh'),(0x3F,'SWI','inh'),
                (0x8D,'BSR','rel8')]:
    op(c, n, m)
BR = ['BRA','BRN','BHI','BLS','BCC','BCS','BNE','BEQ','BVC','BVS','BPL','BMI','BGE','BLT','BGT','BLE']
for i, n in enumerate(BR): op(0x20+i, n, 'rel8')
# accumulator groups 0x80-0xFF
GA = ['SUBA','CMPA','SBCA','SUBD','ANDA','BITA','LDA','STA','EORA','ADCA','ORA','ADDA','CMPX','JSR','LDX','STX']
GB = ['SUBB','CMPB','SBCB','ADDD','ANDB','BITB','LDB','STB','EORB','ADCB','ORB','ADDB','LDD','STD','LDU','STU']
W16 = {'SUBD','CMPX','LDX','ADDD','LDD','LDU','STX','STD','STU'}
for base, grp in [(0x80, GA), (0xC0, GB)]:
    for i, n in enumerate(grp):
        for j, mode in enumerate(['imm', 'dir', 'idx', 'ext']):
            c = base + j*0x10 + i
            if mode == 'imm':
                if n in ('STA','STB','STX','STD','STU','JSR'): continue
                mode = 'imm16' if n in W16 else 'imm8'
            op(c, n, mode)
OPS2 = {0x3F: ('SWI2','inh'), 0x83: ('CMPD','imm16'), 0x8C: ('CMPY','imm16'), 0x8E: ('LDY','imm16'),
        0xCE: ('LDS','imm16')}
for i, n in enumerate(BR[1:], 1): OPS2[0x20+i] = ('L'+n, 'rel16')
for lo, n in [(0x03,'CMPD'),(0x0C,'CMPY'),(0x0E,'LDY'),(0x0F,'STY')]:
    for j, mode in [(1,'dir'),(2,'idx'),(3,'ext')]: OPS2[0x80+j*0x10+lo] = (n, mode)
for lo, n in [(0x0E,'LDS'),(0x0F,'STS')]:
    for j, mode in [(1,'dir'),(2,'idx'),(3,'ext')]: OPS2[0xC0+j*0x10+lo] = (n, mode)
OPS3 = {0x3F: ('SWI3','inh'), 0x83: ('CMPU','imm16'), 0x8C: ('CMPS','imm16')}
for lo, n in [(0x03,'CMPU'),(0x0C,'CMPS')]:
    for j, mode in [(1,'dir'),(2,'idx'),(3,'ext')]: OPS3[0x80+j*0x10+lo] = (n, mode)

REGS_IDX = ['X', 'Y', 'U', 'S']
R2R = {0:'D',1:'X',2:'Y',3:'U',4:'S',5:'PC',8:'A',9:'B',10:'CC',11:'DP'}
STK_S = ['CC','A','B','DP','X','Y','U','PC']
STK_U = ['CC','A','B','DP','X','Y','S','PC']
BRANCH_COND = set(BR[1:]) | {'L'+b for b in BR[1:]}

def s8(v): return v - 256 if v & 0x80 else v
def s16(v): return v - 65536 if v & 0x8000 else v

class Insn:
    __slots__ = ('addr','size','name','mode','text','target','ea','flow','idx_indirect','bytes')

def decode(rd, addr):
    """rd(a) -> byte or None. Returns Insn or None if invalid."""
    pc = addr
    def nb():
        nonlocal pc
        v = rd(pc); pc = (pc + 1) & 0xFFFF
        if v is None: raise IndexError
        return v
    try:
        c = nb(); tab = OPS
        if c == 0x10: tab = OPS2; c = nb()
        elif c == 0x11: tab = OPS3; c = nb()
        if c not in tab: return None
        name, mode = tab[c]
        i = Insn(); i.addr = addr; i.name = name; i.mode = mode
        i.target = None; i.ea = None; i.flow = None; i.idx_indirect = False
        if mode == 'inh': opnd = ''
        elif mode == 'imm8': opnd = f'#${nb():02X}'
        elif mode == 'imm16': v = nb() << 8 | nb(); opnd = f'#${v:04X}'; i.ea = ('imm', v)
        elif mode == 'dir': v = nb(); opnd = f'<${v:02X}'; i.ea = ('dir', v)
        elif mode == 'ext': v = nb() << 8 | nb(); opnd = f'${v:04X}'; i.ea = ('ext', v)
        elif mode == 'rel8': o = s8(nb()); i.target = (pc + o) & 0xFFFF; opnd = f'${i.target:04X}'
        elif mode == 'rel16': o = s16(nb() << 8 | nb()); i.target = (pc + o) & 0xFFFF; opnd = f'${i.target:04X}'
        elif mode == 'r2r':
            v = nb(); a, b = R2R.get(v >> 4), R2R.get(v & 15)
            if a is None or b is None: return None
            opnd = f'{a},{b}'
            if b == 'PC': i.flow = 'indirect'
        elif mode in ('stkS', 'stkU'):
            v = nb(); names = STK_S if mode == 'stkS' else STK_U
            opnd = ','.join(names[k] for k in range(8) if v >> k & 1)
            if name == 'PULS' and v & 0x80: i.flow = 'return'
        elif mode == 'idx':
            pb = nb(); r = REGS_IDX[(pb >> 5) & 3]
            if not pb & 0x80:
                opnd = f'{s8((pb & 0x1F) << 3) >> 3},{r}'
            else:
                ind = bool(pb & 0x10); t = pb & 0x0F
                if t == 0: s = f',{r}+'
                elif t == 1: s = f',{r}++'
                elif t == 2: s = f',-{r}'
                elif t == 3: s = f',--{r}'
                elif t == 4: s = f',{r}'
                elif t == 5: s = f'B,{r}'
                elif t == 6: s = f'A,{r}'
                elif t == 8: s = f'{s8(nb())},{r}'
                elif t == 9: s = f'{s16(nb() << 8 | nb())},{r}'
                elif t == 11: s = f'D,{r}'
                elif t == 12: o = s8(nb()); s = f'${(pc + o) & 0xFFFF:04X},PCR'; i.ea = ('pcr', (pc + o) & 0xFFFF)
                elif t == 13: o = s16(nb() << 8 | nb()); s = f'${(pc + o) & 0xFFFF:04X},PCR'; i.ea = ('pcr', (pc + o) & 0xFFFF)
                elif t == 15 and ind: v = nb() << 8 | nb(); s = f'${v:04X}'; i.ea = ('ext_ind', v)
                else: return None
                if ind and t in (0, 2): return None
                opnd = f'[{s}]' if ind else s
                i.idx_indirect = ind
        else: return None
        i.size = (pc - addr) & 0xFFFF
        i.bytes = bytes(rd(addr + k) for k in range(i.size))
        if name in ('JMP', 'JSR'):
            if mode in ('ext', 'dir'): i.target = i.ea[1] if mode == 'ext' else None
            if i.target is None: i.flow = 'indirect_jmp' if name == 'JMP' else 'indirect_call'
            else: i.flow = 'jmp' if name == 'JMP' else 'call'
        elif name in ('BRA', 'LBRA'): i.flow = 'jmp'
        elif name in ('BSR', 'LBSR'): i.flow = 'call'
        elif name in BRANCH_COND: i.flow = 'branch' if name not in ('BRN', 'LBRN') else None
        elif name in ('RTS', 'RTI'): i.flow = 'return'
        elif name in ('SWI', 'SWI2', 'SWI3'): i.flow = 'call_vec'
        i.text = f'{name:<6}{opnd}'.rstrip()
        return i
    except IndexError:
        return None

# ---------------------------------------------------------------- machine description
VECTORS = [(0xFFF2,'SWI3'),(0xFFF4,'SWI2'),(0xFFF6,'FIRQ'),(0xFFF8,'IRQ'),(0xFFFA,'SWI'),(0xFFFC,'NMI'),(0xFFFE,'RESET')]

def machine(cpu, romdir):
    R = lambda f: open(os.path.join(romdir, f), 'rb').read()
    if cpu == 'cpu1':
        fixed = {0x8000: R('rt3_1b.9c')}
        banks = [b''.join(R(f) for f in ['rt1_17.f1','rt1_18.h1','rt3_19.k1','rt3_20.m1'])[k*0x2000:(k+1)*0x2000] for k in range(32)]
        hw = [(0x0000,0x1FFF,'TILE0_VRAM'),(0x2000,0x3FFF,'TILE1_VRAM'),(0x4000,0x43FF,'CUS30_SHARED'),
              (0x4400,0x57FF,'SHARED_RAM'),(0x5800,0x5FFF,'SPRITE_RAM'),
              (0x6000,0x61FF,'VOICE0'),(0x6200,0x63FF,'VOICE1'),(0x6400,0x65FF,'VOICE2'),(0x6600,0x67FF,'VOICE3'),
              (0x6800,0x69FF,'BANK_SELECT'),(0x8000,0x8000,'WATCHDOG'),(0x8400,0x8400,'IRQ_ACK'),
              (0x8800,0x8FFF,'TILEBANK_SEL'),(0x9000,0x9002,'TILE0_SCROLL_A'),(0x9003,0x9003,'BANK_OLD'),
              (0x9004,0x9006,'TILE0_SCROLL_B'),(0x9400,0x9402,'TILE1_SCROLL_A'),(0x9404,0x9406,'TILE1_SCROLL_B'),
              (0xA000,0xA000,'BACKCOLOR')]
        bank_reg = (0x6800, 0x69FF)
    else:
        cpu2 = R('rt3_3.12d') + R('rt3_2b.12c')
        fixed = {0x8000: cpu2[0x8000:]}
        banks = [cpu2[k*0x2000:(k+1)*0x2000] for k in range(4)]
        hw = [(0x0000,0x17FF,'SHARED_RAM'),(0x1800,0x1FFF,'SPRITE_RAM'),(0x2000,0x3FFF,'TILE0_VRAM'),
              (0x4000,0x5FFF,'TILE1_VRAM'),(0x8000,0x8000,'WATCHDOG'),(0x8800,0x8800,'IRQ_ACK'),
              (0xD803,0xD803,'BANK_SELECT')]
        bank_reg = (0xD803, 0xD803)
    return fixed, banks, hw, bank_reg

WIN = (0x6000, 0x7FFF)

def main():
    cpu, romdir, outdir = sys.argv[1:4]
    pc, pt = set(), set()
    for it in range(6):
        r = one_pass(cpu, romdir, outdir, pc, pt, write=False)
        if r == (pc, pt): break
        pc, pt = r
    one_pass(cpu, romdir, outdir, pc, pt, write=True)

def one_pass(cpu, romdir, outdir, PRIOR_CODE, PRIOR_TABLES, write):
    fixed, banks, hw, bank_reg = machine(cpu, romdir)
    fbase, fdata = next(iter(fixed.items()))

    def reader(bank):
        def rd(a):
            a &= 0xFFFF
            if fbase <= a < fbase + len(fdata): return fdata[a - fbase]
            if bank is not None and WIN[0] <= a <= WIN[1]: return banks[bank][a - WIN[0]]
            return None
        return rd

    def hwname(a):
        for lo, hi, n in hw:
            if lo <= a <= hi: return n if lo == hi else f'{n}+${a-lo:X}'
        return None

    # code locations are (bank or None, addr); bank None = fixed ROM
    insns = {}                    # (bank,addr) -> Insn
    labels = {}                   # (bank,addr) -> name
    work = []
    unresolved = []               # indirect jumps/calls
    win_targets = defaultdict(set)   # window addr -> set of callers
    bank_writes = []              # (loc, text)
    conflicts = []

    def add(loc, name=None):
        if name and loc not in labels: labels[loc] = name
        work.append(loc)

    rd_fixed = reader(None)
    for va, vn in VECTORS:
        t = rd_fixed(va) << 8 | rd_fixed(va + 1)
        if fbase <= t: add((None, t), f'vec_{vn}')

    tables = {}   # table loc -> dict

    def preds(loc, n=16):
        """up to n instructions before loc in address order (crossing labels)."""
        out = []; cur = loc
        by_end = preds.by_end
        while len(out) < n:
            p = by_end.get((cur[0], cur[1]))
            if p is None: break
            out.append(insns[p]); cur = p
        return list(reversed(out))
    preds.by_end = {}

    def acc_range(seq, k, acc):
        """max value of accumulator `acc` as used by seq[k], from AND masks and shifts before it."""
        for j in range(k - 1, -1, -1):
            h = seq[j]
            if h.name == 'AND' + acc and h.mode == 'imm8':
                m = int(h.text.split('$')[1], 16)
                for h2 in seq[j+1:k]:
                    if h2.name == 'LSR' + acc: m >>= 1
                    elif h2.name == 'ASL' + acc: m = (m << 1) & 0xFF
                    elif h2.name.endswith(acc) and h2.name not in ('ST'+acc, 'CMP'+acc, 'TST'+acc, 'BIT'+acc): return None
                return m
            if h.name in ('LD' + acc, 'CLR' + acc, 'TFR', 'EXG') or (h.name.startswith('LD') and h.name[2:] in ('D',) and acc in 'AB'):
                return None
        return None

    def read_table(base, maxoff, rd, bank, kind_site, allow_win):
        entries = []; limit = 0x10000; seen_kind = None
        for off in range(0, (maxoff if maxoff is not None else 0x7E) + 1, 2):
            a = base + off
            if a >= limit: break
            aloc = (bank if WIN[0] <= a <= WIN[1] else None, a)
            if off and (aloc in insns or aloc in PRIOR_CODE or aloc in PRIOR_TABLES): break
            hi, lo = rd(a), rd(a + 1)
            if hi is None or lo is None: break
            t = hi << 8 | lo
            inwin = WIN[0] <= t <= WIN[1]
            if inwin and not allow_win: break
            if seen_kind is not None and inwin != seen_kind: break   # fixed/window mix = ran off the end
            if not (fbase <= t < fbase + len(fdata) or inwin): break
            if not inwin and decode(reader(None), t) is None: break
            seen_kind = inwin
            if not inwin and t > base: limit = min(limit, t)
            entries.append((off, t, 'win' if inwin else 'ok'))
        return entries

    def resolve_table(i, hist, rd, loc):
        m = re.fullmatch(r'(JSR|JMP)\s+\[([AB]),([XYU])\]', i.text)
        if not m: return None
        acc, reg = m.group(2), m.group(3)
        seq = preds(loc) + [i]; k = len(seq) - 1
        # find the definition of reg
        d = None
        for j in range(k - 1, -1, -1):
            h = seq[j]
            if h.name == 'LD' + reg or h.name == 'LEA' + reg or (h.name == 'TFR' and h.text.endswith(','+reg)):
                d = j; break
        if d is None: return None
        h = seq[d]
        kind = 'call' if i.name == 'JSR' else 'jmp'
        allow_win = cpu != 'cpu1'
        bank = loc[0]
        subs = []
        if h.mode == 'imm16':
            # every immediate load of reg reachable by fall-through/branch-around before the jump
            subs = [h.ea[1]]
            for j in range(d - 1, -1, -1):
                g = seq[j]
                if g.flow in ('jmp', 'return', 'indirect_jmp') : break
                if g.name == 'LD' + reg and g.mode == 'imm16': subs.append(g.ea[1])
                elif g.name in ('LD' + reg, 'LEA' + reg): break
        else:
            m2 = re.fullmatch(r'LD' + reg + r'\s+([AB]),' + reg, h.text)
            if not m2: return None
            acc2 = m2.group(1)
            outer = None
            for j in range(d - 1, -1, -1):
                if seq[j].name == 'LD' + reg and seq[j].mode == 'imm16': outer = seq[j].ea[1]; break
            if outer is None: return None
            r2 = acc_range(seq, d, acc2)
            for off in range(0, (r2 if r2 is not None else 0x7E) + 1, 2):
                a = outer + off
                if off and ((None, a) in PRIOR_TABLES or (None, a) in insns or (None, a) in PRIOR_CODE): break
                hi, lo = rd(a), rd(a + 1)
                if hi is None or lo is None: break
                t = hi << 8 | lo
                if not (fbase <= t < fbase + len(fdata)): break
                if (None, t) in PRIOR_CODE or (None, t) in insns: break   # a sub-table can't be code
                subs.append(t)
                if r2 is None and len(subs) > 1 and outer + off + 2 >= min(subs): break
            tables[(None, outer)] = {'site': loc, 'kind': 'subtables', 'mask': r2,
                                     'entries': [(o * 2, t, 'sub') for o, t in enumerate(subs)]}
        maxoff = acc_range(seq, k, acc)
        res = None
        for base in dict.fromkeys(subs):
            tloc = (bank if WIN[0] <= base <= WIN[1] else None, base)
            ents = read_table(base, maxoff, rd, bank, loc, allow_win)
            tables[tloc] = {'site': loc, 'kind': kind, 'mask': maxoff, 'entries': ents}
            for off, t, st in ents:
                if st == 'ok':
                    add((None, t), f"{'sub' if kind == 'call' else 'L'}_{t:04X}")
                elif st == 'win':
                    if bank is not None: add((bank, t), f'L_b{bank:02X}_{t:04X}')
                    else: win_targets[t].add(loc)
            res = tables[tloc]
        return res

    def run():
        while work:
            bank, a = work.pop()
            rd = reader(bank)
            hist = []
            while True:
                loc = (bank if WIN[0] <= a <= WIN[1] else None, a)
                if loc in insns: break
                i = decode(rd, a)
                if i is None:
                    conflicts.append((loc, 'invalid opcode'))
                    break
                insns[loc] = i
                preds.by_end[(loc[0], (a + i.size) & 0xFFFF)] = loc
                hist.append(i); hist[:] = hist[-10:]
                # hardware / bank register accesses
                if i.ea and i.ea[0] in ('ext', 'dir') and i.ea[0] == 'ext':
                    if bank_reg[0] <= i.ea[1] <= bank_reg[1] and i.name.startswith('ST'):
                        bank_writes.append((loc, i.text))
                if i.flow in ('jmp', 'call', 'branch') and i.target is not None:
                    t = i.target
                    if WIN[0] <= t <= WIN[1]:
                        if loc[0] is not None: tl = (loc[0], t)   # within same bank: stays in bank
                        else:
                            win_targets[t].add(loc); tl = None
                    elif fbase <= t: tl = (None, t)
                    else: tl = None; conflicts.append((loc, f'target ${t:04X} outside ROM'))
                    if tl:
                        pre = 'sub' if i.flow == 'call' else 'L'
                        add(tl, f'{pre}_{t:04X}' if tl[0] is None else f'{pre}_b{tl[0]:02X}_{t:04X}')
                if i.flow in ('indirect_jmp', 'indirect_call', 'indirect', 'call_vec'):
                    tab = resolve_table(i, hist, rd, loc)
                    if tab is None:
                        unresolved.append((loc, i.text))
                if i.flow in ('jmp', 'return', 'indirect_jmp', 'indirect'): break
                a = (a + i.size) & 0xFFFF
                if not (fbase <= a or (loc[0] is not None and WIN[0] <= a <= WIN[1])): break
    run()
    if not write:
        return set(insns), set(tables)

    # write listing
    os.makedirs(outdir, exist_ok=True)
    def fmt_loc(l): return f'{l[1]:04X}' if l[0] is None else f'b{l[0]:02X}:{l[1]:04X}'
    with open(os.path.join(outdir, f'{cpu}.asm'), 'w') as f:
        prev_end = None
        for loc in sorted(insns, key=lambda l: (-1 if l[0] is None else l[0], l[1])):
            i = insns[loc]
            if prev_end is not None and prev_end != loc: f.write('\n')
            if loc in labels: f.write(f'{labels[loc]}:\n')
            cmt = ''
            if i.ea and i.ea[0] == 'ext':
                n = hwname(i.ea[1]); cmt = f'  ; {n}' if n else ''
            tgt = (loc[0] if i.target is not None and WIN[0] <= i.target <= WIN[1] else None, i.target)
            if i.target is not None and tgt in labels: cmt += f'  ; -> {labels[tgt]}'
            f.write(f'  {fmt_loc(loc)}  {i.bytes.hex().upper():<10} {i.text}{cmt}\n')
            prev_end = (loc[0], loc[1] + i.size)

    fixed_bytes = sum(i.size for l, i in insns.items() if l[0] is None)
    bank_bytes = sum(i.size for l, i in insns.items() if l[0] is not None)
    rep = {
        'cpu': cpu,
        'traced_fixed_bytes': fixed_bytes, 'fixed_rom_bytes': len(fdata),
        'traced_banked_bytes': bank_bytes,
        'instructions': len(insns),
        'subroutines': sum(1 for n in labels.values() if n.startswith('sub_')),
        'jumps_from_fixed_into_window': {f'{t:04X}': sorted(fmt_loc(c) for c in cs) for t, cs in sorted(win_targets.items())},
        'bank_register_writes': [f'{fmt_loc(l)}  {t}' for l, t in bank_writes],
        'unresolved_indirect': [f'{fmt_loc(l)}  {t}' for l, t in unresolved],
        'problems': [f'{fmt_loc(l)}  {m}' for l, m in conflicts],
        'jump_tables': {fmt_loc(t): {'site': fmt_loc(v['site']), 'kind': v['kind'], 'mask': v['mask'],
                         'entries': [f'{o:02X}:{a:04X}:{st}' for o, a, st in v['entries']]} for t, v in tables.items()},
    }
    json.dump(rep, open(os.path.join(outdir, f'{cpu}_report.json'), 'w'), indent=1)
    print(json.dumps({k: (v if not isinstance(v, (list, dict)) else len(v)) for k, v in rep.items()}, indent=1))
    return insns, labels, tables

def trace_cpu(cpu, romdir, outdir):
    """Run the fixpoint trace and return (insns, labels, tables) for the code generator."""
    pc, pt = set(), set()
    for it in range(6):
        r = one_pass(cpu, romdir, outdir, pc, pt, write=False)
        if r == (pc, pt): break
        pc, pt = r
    return one_pass(cpu, romdir, outdir, pc, pt, write=True)

if __name__ == '__main__':
    main()
