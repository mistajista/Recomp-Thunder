#!/usr/bin/env python3
"""Static recompiler: HD63701 traced code -> C (same structure as gen6809.py).
Usage: gen6301.py <rom_dir> <out_dir>
"""
import sys, os
sys.path.insert(0, os.path.dirname(__file__))
import dis6301 as D

CYC = [int(x) for x in open(os.path.join(os.path.dirname(__file__), 'cycles6301.txt')).read().split()]
RMW = {'NEG': 'o_neg', 'COM': 'o_com', 'LSR': 'o_lsr', 'ROR': 'o_ror', 'ASR': 'o_asr', 'ASL': 'o_asl',
       'ROL': 'o_rol', 'DEC': 'o_dec', 'INC': 'o_inc'}
ACC = {'SUB': 'o_sub', 'SBC': 'o_sbc', 'ADD': 'o_add', 'ADC': 'o_adc', 'AND': 'o_and', 'EOR': 'o_eor', 'OR': 'o_or'}
REGA = {'A': 'c->a', 'B': 'c->b'}

def ea_of(i):
    if i.mode in ('dir', 'bit_dir'): return f'0x{i.ea[1]:02X}'
    if i.mode == 'ext': return f'0x{i.ea[1]:04X}'
    if i.mode == 'idx': return f'(uint16_t)(c->x + 0x{i.idx_off:02X})'
    if i.mode == 'bit_idx': return f'(uint16_t)(c->x + 0x{i.bytes[2]:02X})'
    raise ValueError(i.mode)

def opnd8(i):
    return f'0x{i.bytes[1]:02X}' if i.mode == 'imm8' else f'RD8(c, {ea_of(i)})'
def opnd16(i):
    return f'0x{i.ea[1]:04X}' if i.mode == 'imm16' else f'RD16(c, {ea_of(i)})'

def gen(i):
    n, m = i.name, i.mode
    nxt = (i.addr + i.size) & 0xFFFF
    end = False
    if n in RMW and m in ('idx', 'ext'):
        b = f'{{ uint16_t ea = {ea_of(i)}; WR8(c, ea, {RMW[n]}(c, RD8(c, ea))); }}'
    elif n == 'TST' and m in ('idx', 'ext'): b = f'o_tst(c, RD8(c, {ea_of(i)}));'
    elif n == 'CLR' and m in ('idx', 'ext'): b = f'{{ uint16_t ea = {ea_of(i)}; (void)RD8(c, ea); WR8(c, ea, o_clr(c)); }}'
    elif m == 'inh' and n[:-1] in list(RMW) + ['TST', 'CLR'] and n[-1] in 'AB' and len(n) == 4:
        r = REGA[n[-1]]; op = n[:-1]
        b = f'o_tst(c, {r});' if op == 'TST' else (f'{r} = o_clr(c);' if op == 'CLR' else f'{r} = {RMW[op]}(c, {r});')
    elif n in ('AIM', 'OIM', 'EIM', 'TIM'):
        mask = i.bytes[1]; op = {'AIM': '&', 'OIM': '|', 'EIM': '^', 'TIM': '&'}[n]
        b = f'{{ uint16_t ea = {ea_of(i)}; uint8_t r = (uint8_t)(RD8(c, ea) {op} 0x{mask:02X}); CLR_NZV(c); nz8(c, r);' + ('' if n == 'TIM' else ' WR8(c, ea, r);') + ' }'
    elif n == 'JMP': b = f'c->pc = {ea_of(i)};'; end = True
    elif n == 'JSR': b = f'{{ uint16_t ea = {ea_of(i)}; c->pc = 0x{nxt:04X}; push16(c, c->pc); c->pc = ea; }}'; end = True
    elif n == 'BSR': b = f'push16(c, 0x{nxt:04X}); c->pc = 0x{i.target:04X};'; end = True
    elif n == 'BRA': b = f'c->pc = 0x{i.target:04X};'; end = True
    elif n == 'BRN': b = ''
    elif m == 'rel8': b = f'if (C_{n}(c)) {{ c->cyc += {CYC[i.bytes[0]]}; c->pc = 0x{i.target:04X}; goto dispatch; }}'
    elif n == 'RTS': b = 'c->pc = pull16(c);'; end = True
    elif n == 'RTI': b = 'o_rti(c);'; end = True
    elif n[:-1] in ACC and n[-1] in 'AB' and m != 'inh': r = REGA[n[-1]]; b = f'{r} = {ACC[n[:-1]]}(c, {r}, {opnd8(i)});'
    elif n in ('ORAA', 'ORAB'): r = REGA[n[-1]]; b = f'{r} = o_or(c, {r}, {opnd8(i)});'
    elif n in ('CMPA', 'CMPB'): b = f'(void)o_sub(c, {REGA[n[-1]]}, {opnd8(i)});'
    elif n in ('BITA', 'BITB'): b = f'(void)o_and(c, {REGA[n[-1]]}, {opnd8(i)});'
    elif n in ('LDAA', 'LDAB'): b = f'{REGA[n[-1]]} = o_ld(c, {opnd8(i)});'
    elif n in ('STAA', 'STAB'): b = f'WR8(c, {ea_of(i)}, o_ld(c, {REGA[n[-1]]}));'
    elif n == 'SUBD': b = f'setD(c, o_sub16(c, D(c), {opnd16(i)}));'
    elif n == 'ADDD': b = f'setD(c, o_add16(c, D(c), {opnd16(i)}));'
    elif n == 'CPX': b = f'(void)o_sub16(c, c->x, {opnd16(i)});'
    elif n == 'LDD': b = f'setD(c, o_ld16(c, {opnd16(i)}));'
    elif n == 'LDX': b = f'c->x = o_ld16(c, {opnd16(i)});'
    elif n == 'LDS': b = f'c->s = o_ld16(c, {opnd16(i)});'
    elif n == 'STD': b = f'WR16(c, {ea_of(i)}, o_ld16(c, D(c)));'
    elif n == 'STX': b = f'WR16(c, {ea_of(i)}, o_ld16(c, c->x));'
    elif n == 'STS': b = f'WR16(c, {ea_of(i)}, o_ld16(c, c->s));'
    else:
        b = {
            'NOP': '', 'LSRD': 'o_lsrd(c);', 'ASLD': 'o_asld(c);', 'TAP': 'c->cc = c->a | 0xC0;', 'TPA': 'c->a = c->cc;',
            'INX': 'c->x++; c->cc &= ~F_Z; if (!c->x) c->cc |= F_Z;', 'DEX': 'c->x--; c->cc &= ~F_Z; if (!c->x) c->cc |= F_Z;',
            'CLV': 'c->cc &= ~F_V;', 'SEV': 'c->cc |= F_V;', 'CLC': 'c->cc &= ~F_C;', 'SEC': 'c->cc |= F_C;',
            'CLI': 'c->cc &= ~F_I;', 'SEI': 'c->cc |= F_I;',
            'SBA': 'c->a = o_sub(c, c->a, c->b);', 'CBA': '(void)o_sub(c, c->a, c->b);',
            'TAB': 'c->b = o_ld(c, c->a);', 'TBA': 'c->a = o_ld(c, c->b);', 'XGDX': '{ uint16_t t = c->x; c->x = D(c); setD(c, t); }',
            'DAA': 'o_daa(c);', 'ABA': 'c->a = o_add(c, c->a, c->b);',
            'TSX': 'c->x = (uint16_t)(c->s + 1);', 'INS': 'c->s++;', 'PULA': 'c->a = pull8(c);', 'PULB': 'c->b = pull8(c);',
            'DES': 'c->s--;', 'TXS': 'c->s = (uint16_t)(c->x - 1);', 'PSHA': 'push8(c, c->a);', 'PSHB': 'push8(c, c->b);',
            'PULX': 'c->x = pull16(c);', 'ABX': 'c->x = (uint16_t)(c->x + c->b);', 'PSHX': 'push16(c, c->x);', 'MUL': 'o_mul(c);',
            'ASX1': 'c->x = (uint16_t)(c->x + RD8(c, (uint16_t)(c->s + 1)));', 'ASX2': 'c->x = (uint16_t)(c->x + RD8(c, (uint16_t)(c->s + 1)));',
        }.get(n)
        if b is None:
            b = f'c->pc = 0x{i.addr:04X}; c->bad_pc(c); return; /* {n} not used by this game */'; end = True
    return b, CYC[i.bytes[0]], end

def main():
    romdir, outdir = sys.argv[1:3]
    insns, labels = D.trace_mcu(romdir, os.path.join(outdir, 'trace'))
    items = sorted(insns.items())
    out = ['/* mcu_rec.c - generated by gen6301.py from the traced MCU program. Do not edit. */',
           '#include "cpu6301.h"', '', 'void mcu_run(M6301 *c) {', 'dispatch:',
           '    if (c->cyc >= c->budget || c->halted) return;',
           '    if (m6301_take_interrupts(c)) goto dispatch;',
           '    switch (c->pc) {']
    for k, (a, i) in enumerate(items):
        b, cy, end = gen(i)
        lab = labels.get(a)
        out.append(f'    case 0x{a:04X}: /* {i.text}' + (f'  [{lab}]' if lab else '') + ' */')
        if b: out.append(f'        {b}')
        out.append(f'        c->cyc += {cy};')
        nxt = (a + i.size) & 0xFFFF
        if end: out.append('        goto dispatch;')
        elif k + 1 < len(items) and items[k + 1][0] == nxt:
            out.append(f'        if (c->cyc >= c->budget || m6301_int_pending(c)) {{ c->pc = 0x{nxt:04X}; goto dispatch; }}')
        else:
            out.append(f'        c->pc = 0x{nxt:04X}; goto dispatch;')
    out += ['    default:', '        c->bad_pc(c); return;', '    }', '}', '']
    open(os.path.join(outdir, 'mcu_rec.c'), 'w').write('\n'.join(out))
    print(f'mcu: {len(items)} instructions -> mcu_rec.c')

if __name__ == '__main__':
    main()
