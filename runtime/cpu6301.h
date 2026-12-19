/* cpu6301.h - CPU state and helpers for recompiled HD63701 code.
 * Instruction semantics, interrupt entry and the on-chip timer follow MAME's m6800/m6801 cores.
 */
#ifndef CPU6301_H
#define CPU6301_H
#include <stdint.h>

typedef struct M6301 M6301;
struct M6301 {
    uint8_t a, b, cc;
    uint16_t x, s, pc;
    int64_t cyc, budget;
    int irq1_line;               /* IRQ1 input (vblank, hold-line: cleared when taken) */
    int halted;
    /* on-chip timer */
    uint16_t counter, ocr, icr;
    uint8_t tcsr, pending_tcsr, latch09;
    int64_t timer_cyc;           /* cycle count the counter was last brought up to date at */
    /* on-chip registers we just store */
    uint8_t regs[0x20];
    uint8_t (*rd)(M6301 *c, uint16_t a);       /* external bus (0x20-0xFFFF except internal RAM) */
    void (*wr)(M6301 *c, uint16_t a, uint8_t v);
    void (*bad_pc)(M6301 *c);
    uint8_t (*port_rd)(M6301 *c, int port);
    void (*port_wr)(M6301 *c, int port, uint8_t v);
    uint8_t iram[0x80];          /* internal RAM 0x80-0xFF */
    void *user;
};

enum { TCSR_OLVL = 0x01, TCSR_IEDG = 0x02, TCSR_ETOI = 0x04, TCSR_EOCI = 0x08, TCSR_EICI = 0x10,
       TCSR_TOF = 0x20, TCSR_OCF = 0x40, TCSR_ICF = 0x80 };

/* bring the free-running counter up to c->cyc; set OCF / TOF when passed */
static inline void m6301_timer_update(M6301 *c) {
    int64_t delta = c->cyc - c->timer_cyc;
    if (delta <= 0) return;
    c->timer_cyc = c->cyc;
    while (delta > 0) {
        uint32_t step = delta > 0x8000 ? 0x8000 : (uint32_t)delta;
        uint16_t old = c->counter;
        uint16_t now = (uint16_t)(old + step);
        /* output compare: counter reached OCR somewhere in (old, now] */
        if ((uint16_t)(c->ocr - old - 1) < step) { c->tcsr |= TCSR_OCF; c->pending_tcsr |= TCSR_OCF; }
        /* overflow: wrapped past 0xFFFF */
        if ((uint32_t)old + step > 0xFFFF) { c->tcsr |= TCSR_TOF; c->pending_tcsr |= TCSR_TOF; }
        c->counter = now; delta -= step;
    }
}

static inline uint8_t m6301_reg_rd(M6301 *c, uint8_t r) {
    m6301_timer_update(c);
    switch (r) {
    case 0x02: return c->port_rd ? c->port_rd(c, 1) : 0xFF;
    case 0x03: return c->port_rd ? c->port_rd(c, 2) : 0xFF;
    case 0x08: c->pending_tcsr = 0; return c->tcsr;
    case 0x09: if (!(c->pending_tcsr & TCSR_TOF)) c->tcsr &= ~TCSR_TOF; return c->counter >> 8;
    case 0x0A: return (uint8_t)c->counter;
    case 0x0B: return c->ocr >> 8;
    case 0x0C: return (uint8_t)c->ocr;
    case 0x0D: if (!(c->pending_tcsr & TCSR_ICF)) c->tcsr &= ~TCSR_ICF; return c->icr >> 8;
    case 0x0E: return (uint8_t)c->icr;
    default: return c->regs[r];
    }
}
static inline void m6301_reg_wr(M6301 *c, uint8_t r, uint8_t v) {
    m6301_timer_update(c);
    c->regs[r] = v;
    switch (r) {
    case 0x02: if (c->port_wr) c->port_wr(c, 1, v); break;
    case 0x03: if (c->port_wr) c->port_wr(c, 2, v); break;
    case 0x08: v &= 0x1F; c->tcsr = v | (c->tcsr & 0xE0); c->pending_tcsr &= c->tcsr; break;
    case 0x09: c->latch09 = v; c->counter = 0xFFF8; break;
    case 0x0A: c->counter = (uint16_t)(c->latch09 << 8 | v); break;
    case 0x0B: if (!(c->pending_tcsr & TCSR_OCF)) c->tcsr &= ~TCSR_OCF; c->ocr = (uint16_t)((v << 8) | (c->ocr & 0xFF)); break;
    case 0x0C: if (!(c->pending_tcsr & TCSR_OCF)) c->tcsr &= ~TCSR_OCF; c->ocr = (uint16_t)((c->ocr & 0xFF00) | v); break;
    }
}

static inline uint8_t RD8(M6301 *c, uint16_t a) {
    if (a < 0x20) return m6301_reg_rd(c, (uint8_t)a);
    if (a >= 0x80 && a < 0x100) return c->iram[a - 0x80];
    return c->rd(c, a);
}
static inline void WR8(M6301 *c, uint16_t a, uint8_t v) {
    if (a < 0x20) { m6301_reg_wr(c, (uint8_t)a, v); return; }
    if (a >= 0x80 && a < 0x100) { c->iram[a - 0x80] = v; return; }
    c->wr(c, a, v);
}
static inline uint16_t RD16(M6301 *c, uint16_t a) { return (uint16_t)(RD8(c, a) << 8 | RD8(c, (uint16_t)(a + 1))); }
static inline void WR16(M6301 *c, uint16_t a, uint16_t v) { WR8(c, a, v >> 8); WR8(c, (uint16_t)(a + 1), (uint8_t)v); }
#define D(c) ((uint16_t)((c)->a << 8 | (c)->b))
static inline void setD(M6301 *c, uint16_t v) { c->a = v >> 8; c->b = (uint8_t)v; }

/* ---- flags (MAME m6800.cpp macros) ---- */
#define F_C 0x01
#define F_V 0x02
#define F_Z 0x04
#define F_N 0x08
#define F_I 0x10
#define F_H 0x20
static inline void nz8(M6301 *c, uint8_t r)   { c->cc |= (r & 0x80) >> 4; if (!r) c->cc |= F_Z; }
static inline void nz16(M6301 *c, uint16_t r) { c->cc |= (r & 0x8000) >> 12; if (!r) c->cc |= F_Z; }
static inline void flags8(M6301 *c, uint32_t a, uint32_t b, uint32_t r) {
    nz8(c, (uint8_t)r); c->cc |= ((a ^ b ^ r ^ (r >> 1)) & 0x80) >> 6; c->cc |= (r & 0x100) >> 8;
}
static inline void flags16(M6301 *c, uint32_t a, uint32_t b, uint32_t r) {
    nz16(c, (uint16_t)r); c->cc |= ((a ^ b ^ r ^ (r >> 1)) & 0x8000) >> 14; c->cc |= (r & 0x10000) >> 16;
}
static inline void nxorc_v(M6301 *c) { if (((c->cc >> 3) ^ c->cc) & 1) c->cc |= F_V; }   /* V = N ^ C */
#define CLR_HNZVC(c) ((c)->cc &= 0xD0)
#define CLR_NZV(c)   ((c)->cc &= 0xF1)
#define CLR_NZVC(c)  ((c)->cc &= 0xF0)

static inline uint8_t o_neg(M6301 *c, uint8_t t) { uint16_t r = (uint16_t)-t; CLR_NZVC(c); flags8(c, 0, t, r); return (uint8_t)r; }
static inline uint8_t o_com(M6301 *c, uint8_t t) { t = (uint8_t)~t; CLR_NZV(c); nz8(c, t); c->cc |= F_C; return t; }
static inline uint8_t o_lsr(M6301 *c, uint8_t t) { CLR_NZVC(c); c->cc |= t & 1; t >>= 1; if (!t) c->cc |= F_Z; nxorc_v(c); return t; }
static inline uint8_t o_ror(M6301 *c, uint8_t t) { uint8_t r = (uint8_t)((c->cc & 1) << 7); CLR_NZVC(c); c->cc |= t & 1; r |= t >> 1; nz8(c, r); nxorc_v(c); return r; }
static inline uint8_t o_asr(M6301 *c, uint8_t t) { CLR_NZVC(c); c->cc |= t & 1; t = (uint8_t)((t >> 1) | (t & 0x80)); nz8(c, t); nxorc_v(c); return t; }
static inline uint8_t o_asl(M6301 *c, uint8_t t) { uint16_t r = (uint16_t)(t << 1); CLR_NZVC(c); flags8(c, t, t, r); return (uint8_t)r; }
static inline uint8_t o_rol(M6301 *c, uint8_t t) { uint16_t r = (uint16_t)((c->cc & 1) | (t << 1)); CLR_NZVC(c); flags8(c, t, t, r); return (uint8_t)r; }
static inline uint8_t o_dec(M6301 *c, uint8_t t) { t--; CLR_NZV(c); nz8(c, t); if (t == 0x7F) c->cc |= F_V; return t; }
static inline uint8_t o_inc(M6301 *c, uint8_t t) { t++; CLR_NZV(c); nz8(c, t); if (t == 0x80) c->cc |= F_V; return t; }
static inline void    o_tst(M6301 *c, uint8_t t) { CLR_NZVC(c); nz8(c, t); }
static inline uint8_t o_clr(M6301 *c)            { CLR_NZVC(c); c->cc |= F_Z; return 0; }

static inline uint8_t o_sub(M6301 *c, uint8_t a, uint8_t t) { uint16_t r = (uint16_t)(a - t); CLR_NZVC(c); flags8(c, a, t, r); return (uint8_t)r; }
static inline uint8_t o_sbc(M6301 *c, uint8_t a, uint8_t t) { uint16_t r = (uint16_t)(a - t - (c->cc & 1)); CLR_NZVC(c); flags8(c, a, t, r); return (uint8_t)r; }
static inline uint8_t o_add(M6301 *c, uint8_t a, uint8_t t) { uint16_t r = (uint16_t)(a + t); CLR_HNZVC(c); flags8(c, a, t, r); c->cc |= ((a ^ t ^ r) & 0x10) << 1; return (uint8_t)r; }
static inline uint8_t o_adc(M6301 *c, uint8_t a, uint8_t t) { uint16_t r = (uint16_t)(a + t + (c->cc & 1)); CLR_HNZVC(c); flags8(c, a, t, r); c->cc |= ((a ^ t ^ r) & 0x10) << 1; return (uint8_t)r; }
static inline uint8_t o_and(M6301 *c, uint8_t a, uint8_t t) { a &= t; CLR_NZV(c); nz8(c, a); return a; }
static inline uint8_t o_eor(M6301 *c, uint8_t a, uint8_t t) { a ^= t; CLR_NZV(c); nz8(c, a); return a; }
static inline uint8_t o_or (M6301 *c, uint8_t a, uint8_t t) { a |= t; CLR_NZV(c); nz8(c, a); return a; }
static inline uint8_t o_ld (M6301 *c, uint8_t t)            { CLR_NZV(c); nz8(c, t); return t; }
static inline uint16_t o_ld16(M6301 *c, uint16_t t)         { CLR_NZV(c); nz16(c, t); return t; }
static inline uint16_t o_sub16(M6301 *c, uint16_t d, uint16_t b) { uint32_t r = (uint32_t)d - b; CLR_NZVC(c); flags16(c, d, b, r); return (uint16_t)r; }
static inline uint16_t o_add16(M6301 *c, uint16_t d, uint16_t b) { uint32_t r = (uint32_t)d + b; CLR_NZVC(c); flags16(c, d, b, r); return (uint16_t)r; }
static inline void o_daa(M6301 *c) {
    uint8_t msn = c->a & 0xF0, lsn = c->a & 0x0F; uint16_t t, cf = 0;
    if (lsn > 0x09 || (c->cc & F_H)) cf |= 0x06;
    if (msn > 0x80 && lsn > 0x09) cf |= 0x60;
    if (msn > 0x90 || (c->cc & F_C)) cf |= 0x60;
    t = (uint16_t)(cf + c->a); CLR_NZV(c); nz8(c, (uint8_t)t); c->cc |= (t & 0x100) >> 8; c->a = (uint8_t)t;
}
static inline void o_mul(M6301 *c) { uint16_t t = (uint16_t)(c->a * c->b); c->cc &= ~F_C; if (t & 0x80) c->cc |= F_C; setD(c, t); }
static inline void o_lsrd(M6301 *c) { uint16_t t = D(c); CLR_NZVC(c); c->cc |= t & 1; t >>= 1; if (!t) c->cc |= F_Z; nxorc_v(c); setD(c, t); }
static inline void o_asld(M6301 *c) { uint16_t t = D(c); uint32_t r = (uint32_t)t << 1; CLR_NZVC(c); flags16(c, t, t, r); setD(c, (uint16_t)r); }

/* ---- stack (6800 style: write at S, then decrement) ---- */
static inline void push8(M6301 *c, uint8_t v) { WR8(c, c->s, v); c->s--; }
static inline uint8_t pull8(M6301 *c) { c->s++; return RD8(c, c->s); }
static inline void push16(M6301 *c, uint16_t v) { push8(c, (uint8_t)v); push8(c, v >> 8); }
static inline uint16_t pull16(M6301 *c) { uint8_t h = pull8(c); return (uint16_t)(h << 8 | pull8(c)); }

static inline void m6301_enter_interrupt(M6301 *c, uint16_t vec) {
    push16(c, c->pc); push16(c, c->x); push8(c, c->a); push8(c, c->b); push8(c, c->cc);
    c->cc |= F_I; c->pc = RD16(c, vec); c->cyc += 12;
}
static inline void o_rti(M6301 *c) { c->cc = pull8(c); c->b = pull8(c); c->a = pull8(c); c->x = pull16(c); c->pc = pull16(c); }

/* returns 1 if an interrupt is waiting to be taken (I clear and a source active) */
static inline int m6301_int_pending(M6301 *c) {
    if (c->cc & F_I) return 0;
    m6301_timer_update(c);
    if (c->irq1_line) return 1;
    if ((c->tcsr & (TCSR_EICI|TCSR_ICF)) == (TCSR_EICI|TCSR_ICF)) return 1;
    if ((c->tcsr & (TCSR_EOCI|TCSR_OCF)) == (TCSR_EOCI|TCSR_OCF)) return 1;
    if ((c->tcsr & (TCSR_ETOI|TCSR_TOF)) == (TCSR_ETOI|TCSR_TOF)) return 1;
    return 0;
}
static inline int m6301_take_interrupts(M6301 *c) {
    if (!m6301_int_pending(c)) return 0;
    if (c->irq1_line) { c->irq1_line = 0; m6301_enter_interrupt(c, 0xFFF8); return 1; }   /* hold line */
    if ((c->tcsr & (TCSR_EICI|TCSR_ICF)) == (TCSR_EICI|TCSR_ICF)) { m6301_enter_interrupt(c, 0xFFF6); return 1; }
    if ((c->tcsr & (TCSR_EOCI|TCSR_OCF)) == (TCSR_EOCI|TCSR_OCF)) { m6301_enter_interrupt(c, 0xFFF4); return 1; }
    if ((c->tcsr & (TCSR_ETOI|TCSR_TOF)) == (TCSR_ETOI|TCSR_TOF)) { m6301_enter_interrupt(c, 0xFFF2); return 1; }
    return 0;
}
static inline void m6301_reset(M6301 *c) {
    c->cc = 0xC0 | F_I; c->a = c->b = 0; c->x = 0; c->s = 0;
    c->counter = 0; c->ocr = 0xFFFF; c->tcsr = 0; c->pending_tcsr = 0; c->timer_cyc = c->cyc;
    for (int i = 0; i < 0x20; i++) c->regs[i] = 0;
    c->pc = RD16(c, 0xFFFE); c->halted = 0;
}

#define C_BHI(c) (!((c)->cc & (F_C|F_Z)))
#define C_BLS(c) (((c)->cc & (F_C|F_Z)) != 0)
#define C_BCC(c) (!((c)->cc & F_C))
#define C_BCS(c) (((c)->cc & F_C) != 0)
#define C_BNE(c) (!((c)->cc & F_Z))
#define C_BEQ(c) (((c)->cc & F_Z) != 0)
#define C_BVC(c) (!((c)->cc & F_V))
#define C_BVS(c) (((c)->cc & F_V) != 0)
#define C_BPL(c) (!((c)->cc & F_N))
#define C_BMI(c) (((c)->cc & F_N) != 0)
#define C_BGE(c) (!((((c)->cc >> 3) ^ ((c)->cc >> 1)) & 1))
#define C_BLT(c) (!C_BGE(c))
#define C_BGT(c) (C_BGE(c) && !((c)->cc & F_Z))
#define C_BLE(c) (!C_BGT(c))
#endif
