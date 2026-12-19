/* cpu6809.h - CPU state and instruction helpers used by recompiled 6809 code.
 *
 * Flag behaviour follows MAME's m6809 core (set_flags / rotate / daa / mul) so the
 * recompiled game can be compared against MAME instruction by instruction.
 */
#ifndef CPU6809_H
#define CPU6809_H
#include <stdint.h>

enum { CC_C = 0x01, CC_V = 0x02, CC_Z = 0x04, CC_N = 0x08, CC_I = 0x10, CC_H = 0x20, CC_F = 0x40, CC_E = 0x80 };

typedef struct M6809 M6809;
struct M6809 {
    uint8_t a, b, dp, cc;
    uint16_t x, y, u, s, pc;
    int64_t cyc;          /* cycles executed so far */
    int64_t budget;       /* run until cyc >= budget */
    int irq_line;         /* IRQ input level (1 = asserted) */
    int firq_line;
    uint8_t (*rd)(M6809 *c, uint16_t a);
    void (*wr)(M6809 *c, uint16_t a, uint8_t v);
    void (*bad_pc)(M6809 *c);   /* called when execution reaches an address that was not recompiled */
    void *user;
    int halted;
    uint16_t ipc;         /* debug builds only: address of the instruction being executed */
};

#define D(c) ((uint16_t)((c)->a << 8 | (c)->b))
static inline void setD(M6809 *c, uint16_t v) { c->a = v >> 8; c->b = (uint8_t)v; }

static inline uint8_t RD8(M6809 *c, uint16_t a) { return c->rd(c, a); }
static inline void WR8(M6809 *c, uint16_t a, uint8_t v) { c->wr(c, a, v); }
static inline uint16_t RD16(M6809 *c, uint16_t a) { return (uint16_t)(RD8(c, a) << 8 | RD8(c, (uint16_t)(a + 1))); }
static inline void WR16(M6809 *c, uint16_t a, uint16_t v) { WR8(c, a, v >> 8); WR8(c, (uint16_t)(a + 1), (uint8_t)v); }

/* MAME set_flags<uint8_t>(mask, a, b, r) */
static inline uint8_t SF8(M6809 *c, uint8_t mask, uint32_t a, uint32_t b, uint32_t r) {
    c->cc &= ~mask;
    if (mask & CC_H) c->cc |= ((a ^ b ^ r) & 0x10) ? CC_H : 0;
    if (mask & CC_N) c->cc |= (r & 0x80) ? CC_N : 0;
    if (mask & CC_Z) c->cc |= ((uint8_t)r == 0) ? CC_Z : 0;
    if (mask & CC_V) c->cc |= ((a ^ b ^ r ^ (r >> 1)) & 0x80) ? CC_V : 0;
    if (mask & CC_C) c->cc |= (r & 0x100) ? CC_C : 0;
    return (uint8_t)r;
}
static inline uint16_t SF16(M6809 *c, uint8_t mask, uint32_t a, uint32_t b, uint32_t r) {
    c->cc &= ~mask;
    if (mask & CC_N) c->cc |= (r & 0x8000) ? CC_N : 0;
    if (mask & CC_Z) c->cc |= ((uint16_t)r == 0) ? CC_Z : 0;
    if (mask & CC_V) c->cc |= ((a ^ b ^ r ^ (r >> 1)) & 0x8000) ? CC_V : 0;
    if (mask & CC_C) c->cc |= (r & 0x10000) ? CC_C : 0;
    return (uint16_t)r;
}
#define CARRY(c) ((c)->cc & CC_C ? 1u : 0u)

/* ---- 8-bit read-modify-write ops (return new value) ---- */
static inline uint8_t op_neg(M6809 *c, uint8_t m)  { return SF8(c, CC_N|CC_Z|CC_V|CC_C, 0, m, (uint32_t)(-(int32_t)m)); }
static inline uint8_t op_com(M6809 *c, uint8_t m)  { c->cc = (c->cc & ~CC_V) | CC_C; return SF8(c, CC_N|CC_Z, 0, (uint8_t)~m, (uint8_t)~m); }
static inline uint8_t op_lsr(M6809 *c, uint8_t m)  { c->cc = (c->cc & ~CC_C) | (m & 1 ? CC_C : 0); uint8_t r = m >> 1; return SF8(c, CC_N|CC_Z, 0, r, r); }
static inline uint8_t op_ror(M6809 *c, uint8_t m)  { uint8_t r = (uint8_t)((m >> 1) | (c->cc & CC_C ? 0x80 : 0)); c->cc = (c->cc & ~CC_C) | (m & 1 ? CC_C : 0); return SF8(c, CC_N|CC_Z, 0, r, r); }
static inline uint8_t op_asr(M6809 *c, uint8_t m)  { c->cc = (c->cc & ~CC_C) | (m & 1 ? CC_C : 0); uint8_t r = (uint8_t)((int8_t)m >> 1); return SF8(c, CC_N|CC_Z, 0, r, r); }
static inline uint8_t op_asl(M6809 *c, uint8_t m)  { return SF8(c, CC_N|CC_Z|CC_V|CC_C, m, m, (uint32_t)m << 1); }
static inline uint8_t op_rol(M6809 *c, uint8_t m)  {
    uint32_t r = ((uint32_t)m << 1) | CARRY(c);
    c->cc = (c->cc & ~CC_C) | (m & 0x80 ? CC_C : 0);
    return SF8(c, CC_N|CC_Z|CC_V, m, m, r);
}
static inline uint8_t op_dec(M6809 *c, uint8_t m)  { return SF8(c, CC_N|CC_Z|CC_V, m, 1, (uint32_t)m - 1); }
static inline uint8_t op_inc(M6809 *c, uint8_t m)  { return SF8(c, CC_N|CC_Z|CC_V, m, 1, (uint32_t)m + 1); }
static inline void    op_tst(M6809 *c, uint8_t m)  { SF8(c, CC_N|CC_Z|CC_V, 0, m, m); }
static inline uint8_t op_clr(M6809 *c)             { c->cc = (c->cc & ~(CC_N|CC_Z|CC_V|CC_C)) | CC_Z; return 0; }

/* ---- 8-bit accumulator ops: r = reg OP m ---- */
static inline uint8_t op_sub(M6809 *c, uint8_t r, uint8_t m) { return SF8(c, CC_N|CC_Z|CC_V|CC_C, r, m, (uint32_t)r - m); }
static inline void    op_cmp(M6809 *c, uint8_t r, uint8_t m) { SF8(c, CC_N|CC_Z|CC_V|CC_C, r, m, (uint32_t)r - m); }
static inline uint8_t op_sbc(M6809 *c, uint8_t r, uint8_t m) { return SF8(c, CC_N|CC_Z|CC_V|CC_C, r, m, (uint32_t)r - m - CARRY(c)); }
static inline uint8_t op_add(M6809 *c, uint8_t r, uint8_t m) { return SF8(c, CC_H|CC_N|CC_Z|CC_V|CC_C, r, m, (uint32_t)r + m); }
static inline uint8_t op_adc(M6809 *c, uint8_t r, uint8_t m) { return SF8(c, CC_H|CC_N|CC_Z|CC_V|CC_C, r, m, (uint32_t)r + m + CARRY(c)); }
static inline uint8_t op_and(M6809 *c, uint8_t r, uint8_t m) { c->cc &= ~CC_V; return SF8(c, CC_N|CC_Z, 0, r, r & m); }
static inline void    op_bit(M6809 *c, uint8_t r, uint8_t m) { c->cc &= ~CC_V; SF8(c, CC_N|CC_Z, 0, r, r & m); }
static inline uint8_t op_eor(M6809 *c, uint8_t r, uint8_t m) { c->cc &= ~CC_V; return SF8(c, CC_N|CC_Z, 0, r, r ^ m); }
static inline uint8_t op_or (M6809 *c, uint8_t r, uint8_t m) { c->cc &= ~CC_V; return SF8(c, CC_N|CC_Z, 0, r, r | m); }
static inline uint8_t op_ld8(M6809 *c, uint8_t m)            { SF8(c, CC_N|CC_Z|CC_V, 0, m, m); return m; }

/* ---- 16-bit ---- */
static inline uint16_t op_sub16(M6809 *c, uint16_t r, uint16_t m) { return SF16(c, CC_N|CC_Z|CC_V|CC_C, r, m, (uint32_t)r - m); }
static inline void     op_cmp16(M6809 *c, uint16_t r, uint16_t m) { SF16(c, CC_N|CC_Z|CC_V|CC_C, r, m, (uint32_t)r - m); }
static inline uint16_t op_add16(M6809 *c, uint16_t r, uint16_t m) { return SF16(c, CC_N|CC_Z|CC_V|CC_C, r, m, (uint32_t)r + m); }
static inline uint16_t op_ld16(M6809 *c, uint16_t m)              { SF16(c, CC_N|CC_Z|CC_V, 0, m, m); return m; }

/* ---- misc ---- */
static inline void op_daa(M6809 *c) {
    uint16_t t, cf = 0; uint8_t msn = c->a & 0xF0, lsn = c->a & 0x0F;
    if (lsn > 0x09 || (c->cc & CC_H)) cf |= 0x06;
    if (msn > 0x80 && lsn > 0x09) cf |= 0x60;
    if (msn > 0x90 || (c->cc & CC_C)) cf |= 0x60;
    t = c->a + cf;
    c->cc &= ~CC_V;
    if (t & 0x0100) c->cc |= CC_C;
    c->a = SF8(c, CC_N|CC_Z, 0, (uint8_t)t, (uint8_t)t);
}
static inline void op_mul(M6809 *c) {
    uint16_t r = (uint16_t)(c->a * c->b);
    SF16(c, CC_Z, 0, r, r); setD(c, r);
    c->cc = (c->cc & ~CC_C) | (r & 0x80 ? CC_C : 0);
}
static inline void op_sex(M6809 *c) { uint16_t r = (uint16_t)(int16_t)(int8_t)c->b; SF16(c, CC_N|CC_Z, 0, r, r); setD(c, r); }

/* ---- stack ---- (order and byte layout as MAME PUSH_REGISTERS / PULL_REGISTERS) */
static inline void push_regs(M6809 *c, uint16_t *sp, uint16_t *other, uint8_t mask) {
    if (mask & 0x80) { WR8(c, --*sp, (uint8_t)c->pc); WR8(c, --*sp, c->pc >> 8); }
    if (mask & 0x40) { WR8(c, --*sp, (uint8_t)*other); WR8(c, --*sp, *other >> 8); }
    if (mask & 0x20) { WR8(c, --*sp, (uint8_t)c->y); WR8(c, --*sp, c->y >> 8); }
    if (mask & 0x10) { WR8(c, --*sp, (uint8_t)c->x); WR8(c, --*sp, c->x >> 8); }
    if (mask & 0x08) WR8(c, --*sp, c->dp);
    if (mask & 0x04) WR8(c, --*sp, c->b);
    if (mask & 0x02) WR8(c, --*sp, c->a);
    if (mask & 0x01) WR8(c, --*sp, c->cc);
}
static inline void pull_regs(M6809 *c, uint16_t *sp, uint16_t *other, uint8_t mask) {
    if (mask & 0x01) c->cc = RD8(c, (*sp)++);
    if (mask & 0x02) c->a = RD8(c, (*sp)++);
    if (mask & 0x04) c->b = RD8(c, (*sp)++);
    if (mask & 0x08) c->dp = RD8(c, (*sp)++);
    if (mask & 0x10) { uint8_t h = RD8(c, (*sp)++); c->x = (uint16_t)(h << 8 | RD8(c, (*sp)++)); }
    if (mask & 0x20) { uint8_t h = RD8(c, (*sp)++); c->y = (uint16_t)(h << 8 | RD8(c, (*sp)++)); }
    if (mask & 0x40) { uint8_t h = RD8(c, (*sp)++); *other = (uint16_t)(h << 8 | RD8(c, (*sp)++)); }
    if (mask & 0x80) { uint8_t h = RD8(c, (*sp)++); c->pc = (uint16_t)(h << 8 | RD8(c, (*sp)++)); }
}
#define PSHS(c, m) push_regs((c), &(c)->s, &(c)->u, (m))
#define PULS(c, m) pull_regs((c), &(c)->s, &(c)->u, (m))
#define PSHU(c, m) push_regs((c), &(c)->u, &(c)->s, (m))
#define PULU(c, m) pull_regs((c), &(c)->u, &(c)->s, (m))
static inline int popcount8(uint8_t m) { int n = 0; while (m) { n += m & 1; m >>= 1; } return n; }
static inline int stack_bytes(uint8_t m) { return popcount8(m) + popcount8(m & 0xF0); }

/* RTI: pull CC, then everything if E set, else just PC. Returns extra cycles. */
static inline int op_rti(M6809 *c) {
    c->cc = RD8(c, c->s++);
    if (c->cc & CC_E) { PULS(c, 0xFE); return 9; }
    PULS(c, 0x80); return 0;
}

/* Interrupt entry; returns cycles used, or 0 if nothing taken. */
static inline int take_interrupts(M6809 *c) {
    if (c->firq_line && !(c->cc & CC_F)) {
        c->cc &= ~CC_E; PSHS(c, 0x81); c->cc |= CC_I | CC_F; c->pc = RD16(c, 0xFFF6); return 10;
    }
    if (c->irq_line && !(c->cc & CC_I)) {
        c->cc |= CC_E; PSHS(c, 0xFF); c->cc |= CC_I; c->pc = RD16(c, 0xFFF8); return 19;
    }
    return 0;
}
#define INT_PENDING(c) (((c)->irq_line && !((c)->cc & CC_I)) || ((c)->firq_line && !((c)->cc & CC_F)))

static inline void cpu6809_reset(M6809 *c) {
    c->cc = CC_I | CC_F; c->dp = 0; c->a = c->b = 0; c->x = c->y = c->u = c->s = 0;
    c->pc = RD16(c, 0xFFFE); c->halted = 0;
}

/* branch conditions */
#define C_BHI(c) (!((c)->cc & (CC_C|CC_Z)))
#define C_BLS(c) (((c)->cc & (CC_C|CC_Z)) != 0)
#define C_BCC(c) (!((c)->cc & CC_C))
#define C_BCS(c) (((c)->cc & CC_C) != 0)
#define C_BNE(c) (!((c)->cc & CC_Z))
#define C_BEQ(c) (((c)->cc & CC_Z) != 0)
#define C_BVC(c) (!((c)->cc & CC_V))
#define C_BVS(c) (((c)->cc & CC_V) != 0)
#define C_BPL(c) (!((c)->cc & CC_N))
#define C_BMI(c) (((c)->cc & CC_N) != 0)
#define C_BGE(c) (!(((c)->cc & CC_N) ? 1 : 0) == !(((c)->cc & CC_V) ? 1 : 0))
#define C_BLT(c) (!C_BGE(c))
#define C_BGT(c) (C_BGE(c) && !((c)->cc & CC_Z))
#define C_BLE(c) (!C_BGT(c))
#endif
