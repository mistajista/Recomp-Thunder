#!/usr/bin/env python3
"""Static recompiler: 6809 traced code -> C.

Each traced instruction becomes a `case` in one dispatch loop. Execution stays faithful
to the original: the 6809 stack lives in emulated memory, every instruction is a point
where the CPU can yield (for tight interleaving between CPUs) or take an interrupt.

Usage: gen6809.py <cpu1|cpu2> <rom_dir> <out_dir>
"""
import sys, os, re
sys.path.insert(0, os.path.dirname(__file__))
import dis6809 as D
import patches as P

REG16 = {'X': 'c->x', 'Y': 'c->y', 'U': 'c->u', 'S': 'c->s'}
TFR_REGS = {'D': ('D', 16), 'X': ('c->x', 16), 'Y': ('c->y', 16), 'U': ('c->u', 16), 'S': ('c->s', 16),
            'PC': ('c->pc', 16), 'A': ('c->a', 8), 'B': ('c->b', 8), 'CC': ('c->cc', 8), 'DP': ('c->dp', 8)}
RMW = {'NEG': 'op_neg', 'COM': 'op_com', 'LSR': 'op_lsr', 'ROR': 'op_ror', 'ASR': 'op_asr', 'ASL': 'op_asl',
       'ROL': 'op_rol', 'DEC': 'op_dec', 'INC': 'op_inc'}
ACC8 = {'SUB': 'op_sub', 'SBC': 'op_sbc', 'ADD': 'op_add', 'ADC': 'op_adc', 'AND': 'op_and', 'EOR': 'op_eor', 'OR': 'op_or'}

def s8(v): return v - 256 if v & 0x80 else v
def s16(v): return v - 65536 if v & 0x8000 else v

def postbyte_index(i):
    return 2 if i.bytes[0] in (0x10, 0x11) else 1

def idx_ea(i):
    """C statements that set `ea` for an indexed instruction, plus extra cycles."""
    k = postbyte_index(i); pb = i.bytes[k]; R = REG16['XYUS'[(pb >> 5) & 3]]
    rest = i.bytes[k + 1:]
    if not pb & 0x80:
        return f'ea = (uint16_t)({R} + ({s8((pb & 0x1F) << 3) >> 3}));', 1
    t = pb & 0x0F; ind = pb & 0x10
    if t == 0:   s, cy = f'ea = {R}; {R} += 1;', 2
    elif t == 1: s, cy = f'ea = {R}; {R} += 2;', 3
    elif t == 2: s, cy = f'{R} -= 1; ea = {R};', 2
    elif t == 3: s, cy = f'{R} -= 2; ea = {R};', 3
    elif t == 4: s, cy = f'ea = {R};', 0
    elif t == 5: s, cy = f'ea = (uint16_t)({R} + (int8_t)c->b);', 1
    elif t == 6: s, cy = f'ea = (uint16_t)({R} + (int8_t)c->a);', 1
    elif t == 8: s, cy = f'ea = (uint16_t)({R} + ({s8(rest[0])}));', 1
    elif t == 9: s, cy = f'ea = (uint16_t)({R} + ({s16(rest[0] << 8 | rest[1])}));', 4
    elif t == 11: s, cy = f'ea = (uint16_t)({R} + D(c));', 4
    elif t == 12: s, cy = f'ea = 0x{i.ea[1]:04X};', 1
    elif t == 13: s, cy = f'ea = 0x{i.ea[1]:04X};', 5
    elif t == 15: s, cy = f'ea = 0x{i.ea[1]:04X};', 2   # [n16]: +5 total with the +3 below
    else: raise ValueError(f'bad postbyte at {i.addr:04X}')
    if ind:
        s += ' ea = RD16(c, ea);'; cy += 3
    return s, cy

def ea_code(i):
    """Returns (setup C, extra cycles) leaving the effective address in `ea`."""
    if i.mode == 'dir': return f'ea = (uint16_t)(c->dp << 8 | 0x{i.ea[1]:02X});', 0
    if i.mode == 'ext': return f'ea = 0x{i.ea[1]:04X};', 0
    if i.mode == 'idx': return idx_ea(i)
    raise ValueError(i.mode)

# base cycle counts (6809 datasheet); indexed modes add idx extra
def base_cycles(i):
    n, m = i.name, i.mode
    tab_mem = {'dir': 0, 'idx': 0, 'ext': 1}
    if n in RMW or n in ('TST', 'CLR'): return {'dir': 6, 'idx': 6, 'ext': 7}[m]
    if n == 'JMP': return {'dir': 3, 'idx': 3, 'ext': 4}[m]
    if n == 'JSR': return {'dir': 7, 'idx': 7, 'ext': 8}[m]
    if m == 'inh':
        return {'NOP': 2, 'SYNC': 4, 'DAA': 2, 'SEX': 2, 'RTS': 5, 'ABX': 3, 'RTI': 6, 'MUL': 11,
                'SWI': 19, 'SWI2': 20, 'SWI3': 20}.get(n, 2)
    if n in ('ORCC', 'ANDCC'): return 3
    if n == 'CWAI': return 20
    if n == 'EXG': return 8
    if n == 'TFR': return 6
    if n.startswith('LEA'): return 4
    if n in ('PSHS', 'PULS', 'PSHU', 'PULU'): return 5
    if n == 'BSR': return 7
    if n == 'LBSR': return 9
    if n == 'LBRA': return 5
    if m == 'rel8': return 3
    if m == 'rel16': return 5
    if n in ('CMPD', 'CMPY', 'CMPU', 'CMPS'): return {'imm16': 5, 'dir': 7, 'idx': 7, 'ext': 8}[m]
    if n in ('LDY', 'LDS'): return {'imm16': 4, 'dir': 6, 'idx': 6, 'ext': 7}[m]
    if n in ('STY', 'STS'): return {'dir': 6, 'idx': 6, 'ext': 7}[m]
    if n in ('SUBD', 'ADDD', 'CMPX'): return {'imm16': 4, 'dir': 6, 'idx': 6, 'ext': 7}[m]
    if n in ('LDX', 'LDD', 'LDU'): return {'imm16': 3, 'dir': 5, 'idx': 5, 'ext': 6}[m]
    if n in ('STX', 'STD', 'STU'): return {'dir': 5, 'idx': 5, 'ext': 6}[m]
    return {'imm8': 2, 'dir': 4, 'idx': 4, 'ext': 5}[m]   # 8-bit accumulator ops

def operand8(i):
    if i.mode == 'imm8': return f'0x{int(i.text.split("$")[1], 16):02X}'
    return 'RD8(c, ea)'

def operand16(i):
    if i.mode == 'imm16': return f'0x{i.ea[1]:04X}'
    return 'RD16(c, ea)'

def gen_insn(i):
    """Returns (body C, cycles, ends_block)."""
    n, m = i.name, i.mode
    nxt = (i.addr + i.size) & 0xFFFF
    cy = base_cycles(i)
    pre = ''
    if m in ('dir', 'ext', 'idx'):
        pre, extra = ea_code(i); cy += extra
    b = ''; end = False
    reg_of = lambda s: {'A': 'c->a', 'B': 'c->b'}[s]

    if n in RMW or n in ('TST', 'CLR') and m != 'inh':
        if n == 'TST': b = 'op_tst(c, RD8(c, ea));'
        elif n == 'CLR': b = '(void)RD8(c, ea); WR8(c, ea, op_clr(c));'
        else: b = f'WR8(c, ea, {RMW[n]}(c, RD8(c, ea)));'
    elif m == 'inh' and n[:-1] in list(RMW) + ['TST', 'CLR'] and n[-1] in 'AB':
        r = reg_of(n[-1]); op = n[:-1]
        if op == 'TST': b = f'op_tst(c, {r});'
        elif op == 'CLR': b = f'{r} = op_clr(c);'
        else: b = f'{r} = {RMW[op]}(c, {r});'
    elif n == 'JMP':
        b = 'c->pc = ea;'; end = True
    elif n == 'JSR':
        b = f'c->pc = 0x{nxt:04X}; PSHS(c, 0x80); c->pc = ea;'; end = True
    elif n in ('BSR', 'LBSR'):
        b = f'c->pc = 0x{nxt:04X}; PSHS(c, 0x80); c->pc = 0x{i.target:04X};'; end = True
    elif n in ('BRA', 'LBRA'):
        b = f'c->pc = 0x{i.target:04X};'; end = True
    elif n in ('BRN', 'LBRN'):
        b = ''
    elif m in ('rel8', 'rel16'):
        cond = 'C_' + n.lstrip('L') if n.startswith('LB') else 'C_' + n
        taken_extra = 1 if m == 'rel16' else 0
        b = f'if ({cond}(c)) {{ c->cyc += {cy + taken_extra}; c->pc = 0x{i.target:04X}; goto dispatch; }}'
    elif n == 'RTS':
        b = 'PULS(c, 0x80);'; end = True
    elif n == 'RTI':
        b = 'c->cyc += op_rti(c);'; end = True
    elif n in ('PSHS', 'PULS', 'PSHU', 'PULU'):
        mask = i.bytes[1]; cy += sum(2 if k >= 4 else 1 for k in range(8) if mask >> k & 1)
        b = f'{n}(c, 0x{mask:02X});'
        if n.startswith('PUL') and mask & 0x80: end = True
    elif n.startswith('LEA'):
        r = REG16[n[3]]
        b = f'{r} = ea;' + (f' c->cc = (c->cc & ~CC_Z) | (ea ? 0 : CC_Z);' if n[3] in 'XY' else '')
    elif n in ('TFR', 'EXG'):
        src, dst = i.text.split()[1].split(',')
        (sr, sw), (dr, dw) = TFR_REGS[src], TFR_REGS[dst]
        if sw != dw: raise ValueError(f'mixed-size {n} at {i.addr:04X}')
        get = lambda r: 'D(c)' if r == 'D' else r
        def put(r, v): return f'setD(c, {v});' if r == 'D' else f'{r} = {v};'
        if n == 'TFR':
            b = put(dr, get(sr))
            if dst == 'PC': end = True
        else:
            b = f'{{ uint16_t t = {get(sr)}; {put(sr, get(dr))} {put(dr, "t")} }}'
            if 'PC' in (src, dst): end = True
    elif n == 'ORCC': b = f'c->cc |= 0x{i.bytes[1]:02X};'
    elif n == 'ANDCC': b = f'c->cc &= 0x{i.bytes[1]:02X};'
    elif n == 'ABX': b = 'c->x = (uint16_t)(c->x + c->b);'
    elif n == 'MUL': b = 'op_mul(c);'
    elif n == 'DAA': b = 'op_daa(c);'
    elif n == 'SEX': b = 'op_sex(c);'
    elif n == 'NOP': b = ''
    elif n in ('SWI', 'SWI2', 'SWI3', 'CWAI', 'SYNC'):
        b = f'c->pc = 0x{i.addr:04X}; c->bad_pc(c); return; /* {n} not used by this game */'; end = True
    elif n[:-1] in ACC8 and n[-1] in 'AB':
        r = reg_of(n[-1]); b = f'{r} = {ACC8[n[:-1]]}(c, {r}, {operand8(i)});'
    elif n in ('CMPA', 'CMPB'): b = f'op_cmp(c, {reg_of(n[-1])}, {operand8(i)});'
    elif n in ('BITA', 'BITB'): b = f'op_bit(c, {reg_of(n[-1])}, {operand8(i)});'
    elif n in ('LDA', 'LDB'): b = f'{reg_of(n[-1])} = op_ld8(c, {operand8(i)});'
    elif n in ('STA', 'STB'): b = f'WR8(c, ea, op_ld8(c, {reg_of(n[-1])}));'
    elif n in ('SUBD', 'ADDD'): b = f'setD(c, op_{n[:3].lower()}16(c, D(c), {operand16(i)}));'
    elif n.startswith('CMP') and n[3:] in ('D', 'X', 'Y', 'U', 'S'):
        r = 'D(c)' if n[3] == 'D' else REG16[n[3]]
        b = f'op_cmp16(c, {r}, {operand16(i)});'
    elif n in ('LDD', 'LDX', 'LDY', 'LDU', 'LDS'):
        b = f'setD(c, op_ld16(c, {operand16(i)}));' if n == 'LDD' else f'{REG16[n[2]]} = op_ld16(c, {operand16(i)});'
    elif n in ('STD', 'STX', 'STY', 'STU', 'STS'):
        r = 'D(c)' if n == 'STD' else REG16[n[2]]
        b = f'WR16(c, ea, op_ld16(c, {r}));'
    else:
        raise ValueError(f'unhandled {n} {m} at {i.addr:04X}')
    return (pre + ' ' + b).strip(), cy, end

def main():
    cpu, romdir, outdir = sys.argv[1:4]
    insns, labels, tables = D.trace_cpu(cpu, romdir, os.path.join(outdir, 'trace'))
    fixed = sorted((l[1], i) for l, i in insns.items() if l[0] is None)
    out = [f'/* {cpu}_rec.c - generated by gen6809.py from the traced program. Do not edit. */',
           '#include "cpu6809.h"', '',
           f'const int {cpu}_ninsns = {len(fixed)};', '',
           f'void {cpu}_run(M6809 *c) {{',
           '    uint16_t ea; (void)ea;',
           'dispatch:',
           '    if (c->cyc >= c->budget || c->halted) return;',
           '    { int n = take_interrupts(c); if (n) { c->cyc += n; goto dispatch; } }',
           '    switch (c->pc) {']
    pt = P.patches_for(cpu)
    switches = sorted({v[0] for v in pt.values()})
    out.insert(2, ''.join(f'extern int {sw};\n' for sw in switches) + P.HOOK_DECLS.get(cpu, ''))
    for k, (a, i) in enumerate(fixed):
        body, cy, end = gen_insn(i)
        if a in pt:
            sw, kind, data = pt[a]
            if kind == 'pre':
                body = f'if ({sw}) {{ {data} }} {body}'
            elif kind == 'imm':
                old, new = data
                w = 4 if old > 0xFF or new > 0xFF else 2
                tok_old, tok_new = f'0x{old:0{w}X}', f'0x{new:0{w}X}'
                if tok_old not in body: raise ValueError(f'patch {a:04X}: {tok_old} not in {body}')
                pbody = body.replace(tok_old, tok_new)
            else:
                pbody = data
            if kind != 'pre': body = f'if ({sw}) {{ {pbody} }} else {{ {body} }}'
        lab = labels.get((None, a))
        cmt = f'{i.text}' + (f'  [{lab}]' if lab else '')
        out.append(f'    case 0x{a:04X}: /* {cmt} */')
        if os.environ.get('DEBUG_PC'): out.append(f'        c->ipc = 0x{a:04X};')
        if body: out.append(f'        {{ {body} }}')
        if 'goto dispatch' in body and not end:
            out.append(f'        c->cyc += {cy};')
        else:
            out.append(f'        c->cyc += {cy};')
        nxt = (a + i.size) & 0xFFFF
        if end:
            out.append('        goto dispatch;')
        else:
            following = fixed[k + 1][0] if k + 1 < len(fixed) else None
            if following == nxt:
                out.append(f'        if (c->cyc >= c->budget || INT_PENDING(c)) {{ c->pc = 0x{nxt:04X}; goto dispatch; }}')
            else:
                out.append(f'        c->pc = 0x{nxt:04X}; goto dispatch;')
    out += ['    default:', '        c->bad_pc(c); return;', '    }', '}', '']
    os.makedirs(outdir, exist_ok=True)
    open(os.path.join(outdir, f'{cpu}_rec.c'), 'w').write('\n'.join(out))
    print(f'{cpu}: {len(fixed)} instructions -> {cpu}_rec.c')

if __name__ == '__main__':
    main()
