/* interp6809.c - a plain 6809 interpreter used only to cross-check the recompiler.
 * It decodes instruction bytes itself (independently of the generator) and shares only the
 * MAME-derived ALU/flag helpers in cpu6809.h. */
#include <stddef.h>
#include "cpu6809.h"

static uint8_t fetch(M6809 *c) { return RD8(c, c->pc++); }
static uint16_t fetch16(M6809 *c) { uint16_t h = fetch(c); return (uint16_t)(h << 8 | fetch(c)); }

static uint16_t *idxreg(M6809 *c, int r) {
    switch (r & 3) { case 0: return &c->x; case 1: return &c->y; case 2: return &c->u; default: return &c->s; }
}
static uint16_t indexed(M6809 *c) {
    uint8_t pb = fetch(c);
    uint16_t *R = idxreg(c, pb >> 5);
    uint16_t ea;
    if (!(pb & 0x80)) { int off = pb & 0x1F; if (off & 0x10) off -= 32; return (uint16_t)(*R + off); }
    switch (pb & 0x0F) {
    case 0x0: ea = *R; *R += 1; break;
    case 0x1: ea = *R; *R += 2; break;
    case 0x2: *R -= 1; ea = *R; break;
    case 0x3: *R -= 2; ea = *R; break;
    case 0x4: ea = *R; break;
    case 0x5: ea = (uint16_t)(*R + (int8_t)c->b); break;
    case 0x6: ea = (uint16_t)(*R + (int8_t)c->a); break;
    case 0x8: { int8_t o = (int8_t)fetch(c); ea = (uint16_t)(*R + o); break; }
    case 0x9: { int16_t o = (int16_t)fetch16(c); ea = (uint16_t)(*R + o); break; }
    case 0xB: ea = (uint16_t)(*R + D(c)); break;
    case 0xC: { int8_t o = (int8_t)fetch(c); ea = (uint16_t)(c->pc + o); break; }
    case 0xD: { int16_t o = (int16_t)fetch16(c); ea = (uint16_t)(c->pc + o); break; }
    case 0xF: ea = fetch16(c); break;
    default: ea = 0; break;
    }
    if (pb & 0x10) ea = RD16(c, ea);
    return ea;
}
/* addressing for the 0x80-0xFF groups: column (op>>4)&3 = imm, dir, idx, ext */
static uint16_t ea_mode(M6809 *c, int col) {
    switch (col) {
    case 1: return (uint16_t)(c->dp << 8 | fetch(c));
    case 2: return indexed(c);
    default: return fetch16(c);
    }
}
static int cond(M6809 *c, int k) {
    switch (k) {
    case 0x0: return 1; case 0x1: return 0;
    case 0x2: return C_BHI(c); case 0x3: return C_BLS(c); case 0x4: return C_BCC(c); case 0x5: return C_BCS(c);
    case 0x6: return C_BNE(c); case 0x7: return C_BEQ(c); case 0x8: return C_BVC(c); case 0x9: return C_BVS(c);
    case 0xA: return C_BPL(c); case 0xB: return C_BMI(c); case 0xC: return C_BGE(c); case 0xD: return C_BLT(c);
    case 0xE: return C_BGT(c); default: return C_BLE(c);
    }
}
static uint16_t getreg(M6809 *c, int r) {
    switch (r) { case 0: return D(c); case 1: return c->x; case 2: return c->y; case 3: return c->u; case 4: return c->s;
                 case 5: return c->pc; case 8: return c->a; case 9: return c->b; case 10: return c->cc; case 11: return c->dp; }
    return 0xFFFF;
}
static void setreg(M6809 *c, int r, uint16_t v) {
    switch (r) { case 0: setD(c, v); break; case 1: c->x = v; break; case 2: c->y = v; break; case 3: c->u = v; break;
                 case 4: c->s = v; break; case 5: c->pc = v; break; case 8: c->a = (uint8_t)v; break; case 9: c->b = (uint8_t)v; break;
                 case 10: c->cc = (uint8_t)v; break; case 11: c->dp = (uint8_t)v; break; }
}

/* executes one instruction; returns 0 if the opcode is not supported */
int interp6809_step(M6809 *c) {
    uint8_t op = fetch(c);
    if (op == 0x10 || op == 0x11) {
        uint8_t op2 = fetch(c);
        if (op == 0x10 && op2 >= 0x21 && op2 <= 0x2F) {           /* long branches */
            int16_t o = (int16_t)fetch16(c);
            if (cond(c, op2 & 0x0F)) c->pc = (uint16_t)(c->pc + o);
            return 1;
        }
        int col = (op2 >> 4) & 3, lo = op2 & 0x0F, hi = op2 & 0xF0;
        uint16_t *reg = NULL; int is_cmp = 0, is_ld = 0, is_st = 0, isD = 0;
        if (op == 0x10) {
            if (lo == 0x03 && hi >= 0x80 && hi < 0xC0) { is_cmp = 1; isD = 1; }
            else if (lo == 0x0C && hi >= 0x80 && hi < 0xC0) { is_cmp = 1; reg = &c->y; }
            else if (lo == 0x0E && hi >= 0x80 && hi < 0xC0) { is_ld = 1; reg = &c->y; }
            else if (lo == 0x0F && hi >= 0x90 && hi < 0xC0) { is_st = 1; reg = &c->y; }
            else if (lo == 0x0E && hi >= 0xC0) { is_ld = 1; reg = &c->s; }
            else if (lo == 0x0F && hi >= 0xD0) { is_st = 1; reg = &c->s; }
            else return 0;
        } else {
            if (lo == 0x03 && hi >= 0x80 && hi < 0xC0) { is_cmp = 1; reg = &c->u; }
            else if (lo == 0x0C && hi >= 0x80 && hi < 0xC0) { is_cmp = 1; reg = &c->s; }
            else return 0;
        }
        uint16_t m, ea = 0;
        if (col == 0) { if (is_st) return 0; m = fetch16(c); }
        else { ea = ea_mode(c, col); m = is_st ? 0 : RD16(c, ea); }
        if (is_cmp) op_cmp16(c, isD ? D(c) : *reg, m);
        else if (is_ld) *reg = op_ld16(c, m);
        else WR16(c, ea, op_ld16(c, *reg));
        return 1;
    }
    /* 0x00-0x0F direct, 0x40/0x50 inherent A/B, 0x60 indexed, 0x70 extended: read-modify-write group */
    if (op < 0x10 || (op >= 0x40 && op < 0x80)) {
        int k = op & 0x0F, grp = op >> 4;
        if (k == 0x01 || k == 0x02 || k == 0x05 || k == 0x0B) return 0;
        if (grp == 4 || grp == 5) {
            uint8_t *r = grp == 4 ? &c->a : &c->b;
            if (k == 0x0E) return 0;
            switch (k) {
            case 0x0: *r = op_neg(c, *r); break; case 0x3: *r = op_com(c, *r); break; case 0x4: *r = op_lsr(c, *r); break;
            case 0x6: *r = op_ror(c, *r); break; case 0x7: *r = op_asr(c, *r); break; case 0x8: *r = op_asl(c, *r); break;
            case 0x9: *r = op_rol(c, *r); break; case 0xA: *r = op_dec(c, *r); break; case 0xC: *r = op_inc(c, *r); break;
            case 0xD: op_tst(c, *r); break; case 0xF: *r = op_clr(c); break;
            }
            return 1;
        }
        uint16_t ea = grp == 0 ? (uint16_t)(c->dp << 8 | fetch(c)) : grp == 6 ? indexed(c) : fetch16(c);
        if (k == 0x0E) { c->pc = ea; return 1; }
        uint8_t m;
        switch (k) {
        case 0x0: WR8(c, ea, op_neg(c, RD8(c, ea))); break; case 0x3: WR8(c, ea, op_com(c, RD8(c, ea))); break;
        case 0x4: WR8(c, ea, op_lsr(c, RD8(c, ea))); break; case 0x6: WR8(c, ea, op_ror(c, RD8(c, ea))); break;
        case 0x7: WR8(c, ea, op_asr(c, RD8(c, ea))); break; case 0x8: WR8(c, ea, op_asl(c, RD8(c, ea))); break;
        case 0x9: WR8(c, ea, op_rol(c, RD8(c, ea))); break; case 0xA: WR8(c, ea, op_dec(c, RD8(c, ea))); break;
        case 0xC: WR8(c, ea, op_inc(c, RD8(c, ea))); break; case 0xD: op_tst(c, RD8(c, ea)); break;
        case 0xF: m = RD8(c, ea); (void)m; WR8(c, ea, op_clr(c)); break;
        }
        return 1;
    }
    if (op >= 0x20 && op < 0x30) { int8_t o = (int8_t)fetch(c); if (cond(c, op & 0x0F)) c->pc = (uint16_t)(c->pc + o); return 1; }
    switch (op) {
    case 0x12: return 1;
    case 0x16: { int16_t o = (int16_t)fetch16(c); c->pc = (uint16_t)(c->pc + o); return 1; }
    case 0x17: { int16_t o = (int16_t)fetch16(c); PSHS(c, 0x80); c->pc = (uint16_t)(c->pc + o); return 1; }
    case 0x19: op_daa(c); return 1;
    case 0x1A: c->cc |= fetch(c); return 1;
    case 0x1C: c->cc &= fetch(c); return 1;
    case 0x1D: op_sex(c); return 1;
    case 0x1E: { uint8_t p = fetch(c); int r1 = p >> 4, r2 = p & 15; if ((r1 >= 8) != (r2 >= 8)) return 0;
                 uint16_t a = getreg(c, r1), b = getreg(c, r2); setreg(c, r1, b); setreg(c, r2, a); return 1; }
    case 0x1F: { uint8_t p = fetch(c); int r1 = p >> 4, r2 = p & 15; if ((r1 >= 8) != (r2 >= 8)) return 0;
                 setreg(c, r2, getreg(c, r1)); return 1; }
    case 0x30: { uint16_t ea = indexed(c); c->x = ea; c->cc = (c->cc & ~CC_Z) | (ea ? 0 : CC_Z); return 1; }
    case 0x31: { uint16_t ea = indexed(c); c->y = ea; c->cc = (c->cc & ~CC_Z) | (ea ? 0 : CC_Z); return 1; }
    case 0x32: c->s = indexed(c); return 1;
    case 0x33: c->u = indexed(c); return 1;
    case 0x34: PSHS(c, fetch(c)); return 1;
    case 0x35: PULS(c, fetch(c)); return 1;
    case 0x36: PSHU(c, fetch(c)); return 1;
    case 0x37: PULU(c, fetch(c)); return 1;
    case 0x39: PULS(c, 0x80); return 1;
    case 0x3A: c->x = (uint16_t)(c->x + c->b); return 1;
    case 0x3B: op_rti(c); return 1;
    case 0x3D: op_mul(c); return 1;
    case 0x8D: { int8_t o = (int8_t)fetch(c); PSHS(c, 0x80); c->pc = (uint16_t)(c->pc + o); return 1; }
    }
    if (op >= 0x80) {
        int col = (op >> 4) & 3, lo = op & 0x0F, isB = op >= 0xC0;
        uint8_t *r = isB ? &c->b : &c->a;
        /* 16-bit and special columns */
        if (lo == 0x03 || lo == 0x0C || lo == 0x0E || (lo == 0x0D && isB) || (lo == 0x0F) || (lo == 0x0D && !isB)) {
            if (!isB && lo == 0x0D) {                       /* JSR */
                if (col == 0) return 0;
                uint16_t ea = ea_mode(c, col); PSHS(c, 0x80); c->pc = ea; return 1;
            }
            uint16_t ea = 0, m = 0;
            int store = (lo == 0x0F) || (isB && lo == 0x0D);
            if (col == 0) { if (store) return 0; m = fetch16(c); }
            else { ea = ea_mode(c, col); if (!store) m = RD16(c, ea); }
            if (!isB) {
                if (lo == 0x03) setD(c, op_sub16(c, D(c), m));
                else if (lo == 0x0C) op_cmp16(c, c->x, m);
                else if (lo == 0x0E) c->x = op_ld16(c, m);
                else if (lo == 0x0F) WR16(c, ea, op_ld16(c, c->x));
            } else {
                if (lo == 0x03) setD(c, op_add16(c, D(c), m));
                else if (lo == 0x0C) setD(c, op_ld16(c, m));
                else if (lo == 0x0D) WR16(c, ea, op_ld16(c, D(c)));
                else if (lo == 0x0E) c->u = op_ld16(c, m);
                else if (lo == 0x0F) WR16(c, ea, op_ld16(c, c->u));
            }
            return 1;
        }
        if (lo == 0x07) {                                   /* STA / STB */
            if (col == 0) return 0;
            uint16_t ea = ea_mode(c, col); WR8(c, ea, op_ld8(c, *r)); return 1;
        }
        uint8_t m;
        if (col == 0) m = fetch(c); else m = RD8(c, ea_mode(c, col));
        switch (lo) {
        case 0x0: *r = op_sub(c, *r, m); break; case 0x1: op_cmp(c, *r, m); break; case 0x2: *r = op_sbc(c, *r, m); break;
        case 0x4: *r = op_and(c, *r, m); break; case 0x5: op_bit(c, *r, m); break; case 0x6: *r = op_ld8(c, m); break;
        case 0x8: *r = op_eor(c, *r, m); break; case 0x9: *r = op_adc(c, *r, m); break; case 0xA: *r = op_or(c, *r, m); break;
        case 0xB: *r = op_add(c, *r, m); break;
        default: return 0;
        }
        return 1;
    }
    return 0;
}
