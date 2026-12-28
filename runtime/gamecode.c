/* gamecode.c - static recompiler, at the player's end. No game code comes with this program: gamedata.h
 * only says where instructions start. Here the instructions at those places in the player's ROMs become
 * C text (as tools/gen6809.py and gen6301.py do; the two are compared by tools/check_gamecode.py),
 * which TinyCC (libtcc, a separate library) compiles straight into memory. */
#include "gamecode.h"
#include "romset.h"
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct { uint16_t addr; const char *sw; char kind; uint16_t old, now; const char *code; } Patch;
#include "gamedata.h"

/* ---------------- text ---------------- */
typedef struct { char *p; size_t n, cap; } Text;
static void put(Text *t, const char *f, ...) {
    va_list a; va_start(a, f); int k = vsnprintf(NULL, 0, f, a); va_end(a);
    if (t->n + k + 1 > t->cap) { size_t c = (t->n + k + 1) * 2 + 4096; char *q = realloc(t->p, c); if (!q) abort(); t->p = q; t->cap = c; }
    va_start(a, f); vsnprintf(t->p + t->n, t->cap - t->n, f, a); va_end(a); t->n += k;
}
typedef struct { char s[400]; } Str;
static Str S(const char *f, ...) { Str r; va_list a; va_start(a, f); vsnprintf(r.s, sizeof r.s, f, a); va_end(a); return r; }

/* ---------------- instructions ---------------- */
enum { NONE, INH, IMM8, IMM16, DIR, EXT, IDX, REL8, REL16, R2R, STK, BIT_DIR, BIT_IDX };
typedef struct { uint16_t addr, val; char name[6]; uint8_t mode, size, b[6]; } Insn;    /* val: address or 16-bit number */
static uint8_t mem[0x10000];
static int s8(int v) { return v & 0x80 ? v - 256 : v; }
static int s16(int v) { return v & 0x8000 ? v - 65536 : v; }
static int is(const Insn *i, const char *list) {                /* name is one of the words in list */
    size_t l = strlen(i->name);
    for (const char *p = list; (p = strstr(p, i->name)); p += l) if ((p == list || p[-1] == ' ') && (p[l] == ' ' || !p[l])) return 1;
    return 0;
}
static const char *const BR[16] = { "BRA","BRN","BHI","BLS","BCC","BCS","BNE","BEQ","BVC","BVS","BPL","BMI","BGE","BLT","BGT","BLE" };
static const char *const RM[16] = { "NEG",0,0,"COM","LSR",0,"ROR","ASR","ASL","ROL","DEC",0,"INC","TST","JMP","CLR" };

static int decode09(uint16_t at, Insn *i) {
    static const char *const ga[16] = { "SUBA","CMPA","SBCA","SUBD","ANDA","BITA","LDA","STA","EORA","ADCA","ORA","ADDA","CMPX","JSR","LDX","STX" };
    static const char *const gb[16] = { "SUBB","CMPB","SBCB","ADDD","ANDB","BITB","LDB","STB","EORB","ADCB","ORB","ADDB","LDD","STD","LDU","STU" };
    static const uint8_t mm[4] = { IMM8, DIR, IDX, EXT };
    const char *n = NULL; int m = NONE, pg = 0; uint16_t pc = at; memset(i, 0, sizeof *i); i->addr = at;
    int c = mem[pc++]; if (c == 0x10 || c == 0x11) { pg = c; c = mem[pc++]; }
    int lo = c & 15, hi = c >> 4;
    if (pg) {
        if (pg == 0x10 && hi == 2 && lo) { i->name[0] = 'L'; strcpy(i->name + 1, BR[lo]); m = REL16; }
        else if (hi >= 8) {
            int g = hi >= 12;
            if (pg == 0x10) n = g ? (lo == 14 ? "LDS" : lo == 15 ? "STS" : 0) : lo == 3 ? "CMPD" : lo == 12 ? "CMPY" : lo == 14 ? "LDY" : lo == 15 ? "STY" : 0;
            else if (!g) n = lo == 3 ? "CMPU" : lo == 12 ? "CMPS" : 0;
            m = mm[hi & 3]; if (m == IMM8) m = IMM16;
            if (n && n[0] == 'S' && m == IMM16) return 0;
        } else if (c == 0x3F) { n = pg == 0x10 ? "SWI2" : "SWI3"; m = INH; }
    } else if (hi == 0 || hi == 6 || hi == 7) { n = RM[lo]; m = hi == 0 ? DIR : hi == 6 ? IDX : EXT; }
    else if (hi == 4 || hi == 5) { if (RM[lo] && lo != 14) { sprintf(i->name, "%s%c", RM[lo], hi == 4 ? 'A' : 'B'); m = INH; } }
    else if (hi == 2) { n = BR[lo]; m = REL8; }
    else if (hi >= 8) {
        n = hi < 12 ? ga[lo] : gb[lo]; m = mm[hi & 3];
        if (m == IMM8) {
            if (c == 0x8D) { n = "BSR"; m = REL8; }
            else if (n[0] == 'S' && n[1] == 'T') return 0;
            else if (lo == 3 || lo == 12 || lo == 14) m = IMM16;
        }
    } else switch (c) {
        case 0x12: n = "NOP"; m = INH; break;   case 0x13: n = "SYNC"; m = INH; break;
        case 0x16: n = "LBRA"; m = REL16; break; case 0x17: n = "LBSR"; m = REL16; break;
        case 0x19: n = "DAA"; m = INH; break;   case 0x1A: n = "ORCC"; m = IMM8; break;
        case 0x1C: n = "ANDCC"; m = IMM8; break; case 0x1D: n = "SEX"; m = INH; break;
        case 0x1E: n = "EXG"; m = R2R; break;   case 0x1F: n = "TFR"; m = R2R; break;
        case 0x30: n = "LEAX"; m = IDX; break;  case 0x31: n = "LEAY"; m = IDX; break;
        case 0x32: n = "LEAS"; m = IDX; break;  case 0x33: n = "LEAU"; m = IDX; break;
        case 0x34: n = "PSHS"; m = STK; break;  case 0x35: n = "PULS"; m = STK; break;
        case 0x36: n = "PSHU"; m = STK; break;  case 0x37: n = "PULU"; m = STK; break;
        case 0x39: n = "RTS"; m = INH; break;   case 0x3A: n = "ABX"; m = INH; break;
        case 0x3B: n = "RTI"; m = INH; break;   case 0x3C: n = "CWAI"; m = IMM8; break;
        case 0x3D: n = "MUL"; m = INH; break;   case 0x3F: n = "SWI"; m = INH; break;
    }
    if (n) strcpy(i->name, n);
    if (!i->name[0] || m == NONE) return 0;
#define B1 mem[pc]
#define W1 (mem[pc] << 8 | mem[(uint16_t)(pc + 1)])
    if (m == IMM8 || m == R2R || m == STK || m == DIR) { i->val = B1; pc++; }
    else if (m == IMM16 || m == EXT) { i->val = W1; pc += 2; }
    else if (m == REL8) { int o = s8(B1); pc++; i->val = (uint16_t)(pc + o); }
    else if (m == REL16) { int o = s16(W1); pc += 2; i->val = (uint16_t)(pc + o); }
    else if (m == IDX) {
        int pb = B1, t = pb & 15, ind = pb & 16; pc++;
        if (pb & 0x80) {
            if (t == 7 || t == 10 || t == 14 || (t == 15 && !ind) || (ind && (t == 0 || t == 2))) return 0;
            if (t == 8) pc++;
            else if (t == 9) pc += 2;
            else if (t == 12) { int o = s8(B1); pc++; i->val = (uint16_t)(pc + o); }
            else if (t == 13) { int o = s16(W1); pc += 2; i->val = (uint16_t)(pc + o); }
            else if (t == 15) { i->val = W1; pc += 2; }
        }
    }
    i->mode = m; i->size = (uint8_t)(pc - at);
    for (int k = 0; k < i->size && k < 6; k++) i->b[k] = mem[(uint16_t)(at + k)];
    return 1;
}
static int decode01(uint16_t at, Insn *i) {
    static const char *const lo0[32] = { 0,"NOP",0,0,"LSRD","ASLD","TAP","TPA","INX","DEX","CLV","SEV","CLC","SEC","CLI","SEI","SBA","CBA","ASX1","ASX2",0,0,"TAB","TBA","XGDX","DAA","SLP","ABA" };
    static const char *const lo3[16] = { "TSX","INS","PULA","PULB","DES","TXS","PSHA","PSHB","PULX","RTS","ABX","RTI","PSHX","MUL","WAI","SWI" };
    static const char *const ga[16] = { "SUBA","CMPA","SBCA","SUBD","ANDA","BITA","LDAA","STAA","EORA","ADCA","ORAA","ADDA","CPX","JSR","LDS","STS" };
    static const char *const gb[16] = { "SUBB","CMPB","SBCB","ADDD","ANDB","BITB","LDAB","STAB","EORB","ADCB","ORAB","ADDB","LDD","STD","LDX","STX" };
    static const uint8_t mm[4] = { IMM8, DIR, IDX, EXT };
    const char *n = NULL; int m = NONE; uint16_t pc = at; memset(i, 0, sizeof *i); i->addr = at;
    int c = mem[pc++], lo = c & 15, hi = c >> 4;
    if (hi < 2) { n = lo0[c]; m = INH; }
    else if (hi == 2) { n = BR[lo]; m = REL8; }
    else if (hi == 3) { n = lo3[lo]; m = INH; }
    else if (hi < 8 && (lo == 1 || lo == 2 || lo == 5 || lo == 11)) { if (hi < 6) return 0; n = lo == 1 ? "AIM" : lo == 2 ? "OIM" : lo == 5 ? "EIM" : "TIM"; m = hi == 6 ? BIT_IDX : BIT_DIR; }
    else if (hi < 6) { if (!RM[lo] || lo == 14) return 0; sprintf(i->name, "%s%c", RM[lo], hi == 4 ? 'A' : 'B'); m = INH; }
    else if (hi < 8) { n = RM[lo]; m = hi == 6 ? IDX : EXT; }
    else {
        n = hi < 12 ? ga[lo] : gb[lo]; m = mm[hi & 3];
        if (m == IMM8) {
            if (c == 0x8D) { n = "BSR"; m = REL8; }
            else if (n[0] == 'S' && n[1] == 'T') return 0;
            else if (lo == 3 || lo == 12 || lo == 14) m = IMM16;
        }
    }
    if (n) strcpy(i->name, n);
    if (!i->name[0]) return 0;
    if (m == IMM8 || m == DIR || m == IDX) { i->val = B1; pc++; }
    else if (m == IMM16 || m == EXT) { i->val = W1; pc += 2; }
    else if (m == REL8) { int o = s8(B1); pc++; i->val = (uint16_t)(pc + o); }
    else if (m == BIT_DIR || m == BIT_IDX) { i->val = mem[(uint16_t)(pc + 1)]; pc += 2; }
    i->mode = m; i->size = (uint8_t)(pc - at);
    for (int k = 0; k < i->size; k++) i->b[k] = mem[(uint16_t)(at + k)];
    return 1;
}

/* ---------------- 6809 -> C ---------------- */
static const char *reg16(char r) { return r == 'X' ? "c->x" : r == 'Y' ? "c->y" : r == 'U' ? "c->u" : "c->s"; }
static void low(char *d, const char *n, int len) { int k = 0; for (; k < len && n[k]; k++) d[k] = (char)(n[k] | 32); d[k] = 0; }
#define RMW "NEG COM LSR ROR ASR ASL ROL DEC INC"
static int rmw_acc(const Insn *i, char *op) {                   /* NEGA, TSTB, ... */
    static const char l[] = RMW " TST CLR"; char w[4];
    if (i->mode != INH || strlen(i->name) != 4 || (i->name[3] != 'A' && i->name[3] != 'B')) return 0;
    memcpy(w, i->name, 3); w[3] = 0; const char *p = strstr(l, w);
    if (!p || (p != l && p[-1] != ' ')) return 0;
    low(op, i->name, 3); return 1;
}
static const char *acc8(const Insn *i, const char *prefix, char *op) {      /* SUBA -> op_sub ... */
    static const char l[] = "SUB SBC ADD ADC AND EOR OR"; char w[6]; size_t n = strlen(i->name);
    if (n < 3 || n > 4 || i->mode == INH || (i->name[n - 1] != 'A' && i->name[n - 1] != 'B')) return NULL;
    memcpy(w, i->name, n - 1); w[n - 1] = 0;
    for (const char *p = l; (p = strstr(p, w)); p++) if ((p == l || p[-1] == ' ') && (p[n - 1] == ' ' || !p[n - 1])) {
        char t[6]; low(t, w, 5); sprintf(op, "%s%s", prefix, t); return op;
    }
    return NULL;
}
static int base09(const Insn *i) {
    int m = i->mode, e = m == EXT;
    if (m != INH && is(i, RMW " TST CLR")) return 6 + e;
    if (is(i, "JMP")) return 3 + e;
    if (is(i, "JSR")) return 7 + e;
    if (m == INH) return is(i, "SYNC") ? 4 : is(i, "RTS") ? 5 : is(i, "ABX") ? 3 : is(i, "RTI") ? 6 : is(i, "MUL") ? 11 : is(i, "SWI") ? 19 : is(i, "SWI2 SWI3") ? 20 : 2;
    if (is(i, "ORCC ANDCC")) return 3;
    if (is(i, "CWAI")) return 20;
    if (is(i, "EXG")) return 8;
    if (is(i, "TFR")) return 6;
    if (is(i, "LEAX LEAY LEAS LEAU")) return 4;
    if (m == STK) return 5;
    if (is(i, "BSR")) return 7;
    if (is(i, "LBSR")) return 9;
    if (is(i, "LBRA")) return 5;
    if (m == REL8) return 3;
    if (m == REL16) return 5;
    if (is(i, "CMPD CMPY CMPU CMPS")) return m == IMM16 ? 5 : 7 + e;
    if (is(i, "LDY LDS SUBD ADDD CMPX")) return m == IMM16 ? 4 : 6 + e;
    if (is(i, "STY STS")) return 6 + e;
    if (is(i, "LDX LDD LDU")) return m == IMM16 ? 3 : 5 + e;
    if (is(i, "STX STD STU")) return 5 + e;
    return m == IMM8 ? 2 : 4 + e;
}
static Str ea09(const Insn *i, int *cy) {
    if (i->mode == DIR) return S("ea = (uint16_t)(c->dp << 8 | 0x%02X);", i->val);
    if (i->mode == EXT) return S("ea = 0x%04X;", i->val);
    int k = i->b[0] == 0x10 || i->b[0] == 0x11 ? 2 : 1, pb = i->b[k], t = pb & 15; const char *R = reg16("XYUS"[pb >> 5 & 3]); Str s; int c;
    if (!(pb & 0x80)) { *cy += 1; return S("ea = (uint16_t)(%s + (%d));", R, s8((pb & 0x1F) << 3) >> 3); }
    switch (t) {
    case 0:  s = S("ea = %s; %s += 1;", R, R); c = 2; break;
    case 1:  s = S("ea = %s; %s += 2;", R, R); c = 3; break;
    case 2:  s = S("%s -= 1; ea = %s;", R, R); c = 2; break;
    case 3:  s = S("%s -= 2; ea = %s;", R, R); c = 3; break;
    case 4:  s = S("ea = %s;", R); c = 0; break;
    case 5:  s = S("ea = (uint16_t)(%s + (int8_t)c->b);", R); c = 1; break;
    case 6:  s = S("ea = (uint16_t)(%s + (int8_t)c->a);", R); c = 1; break;
    case 8:  s = S("ea = (uint16_t)(%s + (%d));", R, s8(i->b[k + 1])); c = 1; break;
    case 9:  s = S("ea = (uint16_t)(%s + (%d));", R, s16(i->b[k + 1] << 8 | i->b[k + 2])); c = 4; break;
    case 11: s = S("ea = (uint16_t)(%s + D(c));", R); c = 4; break;
    default: s = S("ea = 0x%04X;", i->val); c = t == 12 ? 1 : t == 13 ? 5 : 2; break;
    }
    if (pb & 16) { strcat(s.s, " ea = RD16(c, ea);"); c += 3; }
    *cy += c; return s;
}
static int gen09(const Insn *i, Str *out, int *cy_, int *end) {     /* 0 = can't translate */
    const char *n = i->name; int m = i->mode, cy = base09(i), memop = m == DIR || m == EXT || m == IDX; Str pre = { "" }, b = { "" }; char op[12];
    uint16_t nxt = (uint16_t)(i->addr + i->size); size_t L = strlen(n); const char *r8 = n[L - 1] == 'A' ? "c->a" : "c->b";
    Str o8 = m == IMM8 ? S("0x%02X", i->val) : S("RD8(c, ea)"), o16 = m == IMM16 ? S("0x%04X", i->val) : S("RD16(c, ea)");
    if (memop) pre = ea09(i, &cy);
    *end = 0;
    if (m != INH && is(i, RMW " TST CLR")) {
        low(op, n, 3);
        if (is(i, "TST")) b = S("op_tst(c, RD8(c, ea));");
        else if (is(i, "CLR")) b = S("(void)RD8(c, ea); WR8(c, ea, op_clr(c));");
        else b = S("WR8(c, ea, op_%s(c, RD8(c, ea)));", op);
    } else if (rmw_acc(i, op)) {
        if (!strcmp(op, "tst")) b = S("op_tst(c, %s);", r8);
        else if (!strcmp(op, "clr")) b = S("%s = op_clr(c);", r8);
        else b = S("%s = op_%s(c, %s);", r8, op, r8);
    }
    else if (is(i, "JMP")) { b = S("c->pc = ea;"); *end = 1; }
    else if (is(i, "JSR")) { b = S("c->pc = 0x%04X; PSHS(c, 0x80); c->pc = ea;", nxt); *end = 1; }
    else if (is(i, "BSR LBSR")) { b = S("c->pc = 0x%04X; PSHS(c, 0x80); c->pc = 0x%04X;", nxt, i->val); *end = 1; }
    else if (is(i, "BRA LBRA")) { b = S("c->pc = 0x%04X;", i->val); *end = 1; }
    else if (is(i, "BRN LBRN NOP")) ;
    else if (m == REL8 || m == REL16) b = S("if (C_%s(c)) { c->cyc += %d; c->pc = 0x%04X; goto dispatch; }", n + (m == REL16), cy + (m == REL16), i->val);
    else if (is(i, "RTS")) { b = S("PULS(c, 0x80);"); *end = 1; }
    else if (is(i, "RTI")) { b = S("c->cyc += op_rti(c);"); *end = 1; }
    else if (m == STK) {
        for (int k = 0; k < 8; k++) if (i->val >> k & 1) cy += k >= 4 ? 2 : 1;
        b = S("%s(c, 0x%02X);", n, i->val); if (n[1] == 'U' && n[2] == 'L' && i->val & 0x80) *end = 1;
    }
    else if (is(i, "LEAX LEAY LEAS LEAU")) b = S("%s = ea;%s", reg16(n[3]), n[3] == 'X' || n[3] == 'Y' ? " c->cc = (c->cc & ~CC_Z) | (ea ? 0 : CC_Z);" : "");
    else if (m == R2R) {
        static const char *const rn[16] = { "D(c)","c->x","c->y","c->u","c->s","c->pc",0,0,"c->a","c->b","c->cc","c->dp" };
        int s = i->val >> 4, d = i->val & 15; if (!rn[s] || !rn[d] || (s ^ d) & 8) return 0;
#define SETR(r, v) ((r) == 0 ? S("setD(c, %s);", v) : S("%s = %s;", rn[r], v))
        if (n[0] == 'T') { b = SETR(d, rn[s]); *end = d == 5; }
        else { Str x = SETR(s, rn[d]), y = SETR(d, "t"); b = S("{ uint16_t t = %s; %s %s }", rn[s], x.s, y.s); *end = d == 5 || s == 5; }
    }
    else if (is(i, "ORCC")) b = S("c->cc |= 0x%02X;", i->val);
    else if (is(i, "ANDCC")) b = S("c->cc &= 0x%02X;", i->val);
    else if (is(i, "ABX")) b = S("c->x = (uint16_t)(c->x + c->b);");
    else if (is(i, "MUL")) b = S("op_mul(c);");
    else if (is(i, "DAA")) b = S("op_daa(c);");
    else if (is(i, "SEX")) b = S("op_sex(c);");
    else if (is(i, "SWI SWI2 SWI3 CWAI SYNC")) { b = S("c->pc = 0x%04X; c->bad_pc(c); return;", i->addr); *end = 1; }
    else if (acc8(i, "op_", op)) b = S("%s = %s(c, %s, %s);", r8, op, r8, o8.s);
    else if (is(i, "CMPA CMPB")) b = S("op_cmp(c, %s, %s);", r8, o8.s);
    else if (is(i, "BITA BITB")) b = S("op_bit(c, %s, %s);", r8, o8.s);
    else if (is(i, "LDA LDB")) b = S("%s = op_ld8(c, %s);", r8, o8.s);
    else if (is(i, "STA STB")) b = S("WR8(c, ea, op_ld8(c, %s));", r8);
    else if (is(i, "SUBD ADDD")) { low(op, n, 3); b = S("setD(c, op_%s16(c, D(c), %s));", op, o16.s); }
    else if (is(i, "CMPD CMPX CMPY CMPU CMPS")) b = S("op_cmp16(c, %s, %s);", n[3] == 'D' ? "D(c)" : reg16(n[3]), o16.s);
    else if (is(i, "LDD")) b = S("setD(c, op_ld16(c, %s));", o16.s);
    else if (is(i, "LDX LDY LDU LDS")) b = S("%s = op_ld16(c, %s);", reg16(n[2]), o16.s);
    else if (is(i, "STD STX STY STU STS")) b = S("WR16(c, ea, op_ld16(c, %s));", n[2] == 'D' ? "D(c)" : reg16(n[2]));
    else return 0;
    *out = S("%s%s%s", pre.s, pre.s[0] && b.s[0] ? " " : "", b.s); *cy_ = cy; return 1;
}

/* ---------------- 6301 -> C ---------------- */
static int gen01(const Insn *i, Str *out, int *cy, int *end) {
    static const char *const inh[][2] = {
        {"NOP",""},{"LSRD","o_lsrd(c);"},{"ASLD","o_asld(c);"},{"TAP","c->cc = c->a | 0xC0;"},{"TPA","c->a = c->cc;"},
        {"INX","c->x++; c->cc &= ~F_Z; if (!c->x) c->cc |= F_Z;"},{"DEX","c->x--; c->cc &= ~F_Z; if (!c->x) c->cc |= F_Z;"},
        {"CLV","c->cc &= ~F_V;"},{"SEV","c->cc |= F_V;"},{"CLC","c->cc &= ~F_C;"},{"SEC","c->cc |= F_C;"},{"CLI","c->cc &= ~F_I;"},{"SEI","c->cc |= F_I;"},
        {"SBA","c->a = o_sub(c, c->a, c->b);"},{"CBA","(void)o_sub(c, c->a, c->b);"},{"TAB","c->b = o_ld(c, c->a);"},{"TBA","c->a = o_ld(c, c->b);"},
        {"XGDX","{ uint16_t t = c->x; c->x = D(c); setD(c, t); }"},{"DAA","o_daa(c);"},{"ABA","c->a = o_add(c, c->a, c->b);"},
        {"TSX","c->x = (uint16_t)(c->s + 1);"},{"INS","c->s++;"},{"PULA","c->a = pull8(c);"},{"PULB","c->b = pull8(c);"},{"DES","c->s--;"},
        {"TXS","c->s = (uint16_t)(c->x - 1);"},{"PSHA","push8(c, c->a);"},{"PSHB","push8(c, c->b);"},{"PULX","c->x = pull16(c);"},
        {"ABX","c->x = (uint16_t)(c->x + c->b);"},{"PSHX","push16(c, c->x);"},{"MUL","o_mul(c);"},
        {"ASX1","c->x = (uint16_t)(c->x + RD8(c, (uint16_t)(c->s + 1)));"},{"ASX2","c->x = (uint16_t)(c->x + RD8(c, (uint16_t)(c->s + 1)));"},{0,0} };
    const char *n = i->name; int m = i->mode; char op[12]; Str b = { "" }, e = { "" }; uint16_t nxt = (uint16_t)(i->addr + i->size); *end = 0; *cy = cycles6301[i->b[0]];
    const char *r = n[strlen(n) - 1] == 'A' ? "c->a" : "c->b";
    if (m == DIR || m == BIT_DIR) e = S("0x%02X", i->val);
    else if (m == EXT) e = S("0x%04X", i->val);
    else if (m == IDX || m == BIT_IDX) e = S("(uint16_t)(c->x + 0x%02X)", i->val);
    Str o8 = m == IMM8 ? S("0x%02X", i->val) : S("RD8(c, %s)", e.s), o16 = m == IMM16 ? S("0x%04X", i->val) : S("RD16(c, %s)", e.s);
    if ((m == IDX || m == EXT) && is(i, RMW)) { low(op, n, 3); b = S("{ uint16_t ea = %s; WR8(c, ea, o_%s(c, RD8(c, ea))); }", e.s, op); }
    else if ((m == IDX || m == EXT) && is(i, "TST")) b = S("o_tst(c, RD8(c, %s));", e.s);
    else if ((m == IDX || m == EXT) && is(i, "CLR")) b = S("{ uint16_t ea = %s; (void)RD8(c, ea); WR8(c, ea, o_clr(c)); }", e.s);
    else if (rmw_acc(i, op)) b = !strcmp(op, "tst") ? S("o_tst(c, %s);", r) : !strcmp(op, "clr") ? S("%s = o_clr(c);", r) : S("%s = o_%s(c, %s);", r, op, r);
    else if (m == BIT_DIR || m == BIT_IDX) b = S("{ uint16_t ea = %s; uint8_t r = (uint8_t)(RD8(c, ea) %c 0x%02X); CLR_NZV(c); nz8(c, r);%s }", e.s, n[0] == 'O' ? '|' : n[0] == 'E' ? '^' : '&', i->b[1], n[0] == 'T' ? "" : " WR8(c, ea, r);");
    else if (is(i, "JMP")) { b = S("c->pc = %s;", e.s); *end = 1; }
    else if (is(i, "JSR")) { b = S("{ uint16_t ea = %s; c->pc = 0x%04X; push16(c, c->pc); c->pc = ea; }", e.s, nxt); *end = 1; }
    else if (is(i, "BSR")) { b = S("push16(c, 0x%04X); c->pc = 0x%04X;", nxt, i->val); *end = 1; }
    else if (is(i, "BRA")) { b = S("c->pc = 0x%04X;", i->val); *end = 1; }
    else if (is(i, "BRN")) ;
    else if (m == REL8) b = S("if (C_%s(c)) { c->cyc += %d; c->pc = 0x%04X; goto dispatch; }", n, *cy, i->val);
    else if (is(i, "RTS")) { b = S("c->pc = pull16(c);"); *end = 1; }
    else if (is(i, "RTI")) { b = S("o_rti(c);"); *end = 1; }
    else if (acc8(i, "o_", op)) b = S("%s = %s(c, %s, %s);", r, op, r, o8.s);
    else if (is(i, "ORAA ORAB")) b = S("%s = o_or(c, %s, %s);", r, r, o8.s);
    else if (is(i, "CMPA CMPB")) b = S("(void)o_sub(c, %s, %s);", r, o8.s);
    else if (is(i, "BITA BITB")) b = S("(void)o_and(c, %s, %s);", r, o8.s);
    else if (is(i, "LDAA LDAB")) b = S("%s = o_ld(c, %s);", r, o8.s);
    else if (is(i, "STAA STAB")) b = S("WR8(c, %s, o_ld(c, %s));", e.s, r);
    else if (is(i, "SUBD")) b = S("setD(c, o_sub16(c, D(c), %s));", o16.s);
    else if (is(i, "ADDD")) b = S("setD(c, o_add16(c, D(c), %s));", o16.s);
    else if (is(i, "CPX")) b = S("(void)o_sub16(c, c->x, %s);", o16.s);
    else if (is(i, "LDD")) b = S("setD(c, o_ld16(c, %s));", o16.s);
    else if (is(i, "LDX")) b = S("c->x = o_ld16(c, %s);", o16.s);
    else if (is(i, "LDS")) b = S("c->s = o_ld16(c, %s);", o16.s);
    else if (is(i, "STD")) b = S("WR16(c, %s, o_ld16(c, D(c)));", e.s);
    else if (is(i, "STX")) b = S("WR16(c, %s, o_ld16(c, c->x));", e.s);
    else if (is(i, "STS")) b = S("WR16(c, %s, o_ld16(c, c->s));", e.s);
    else {
        int k = 0; while (inh[k][0] && strcmp(inh[k][0], n)) k++;
        if (inh[k][0]) b = S("%s", inh[k][1]);
        else { b = S("c->pc = 0x%04X; c->bad_pc(c); return;", i->addr); *end = 1; }
    }
    *out = b; return 1;
}

/* ---------------- whole programs ---------------- */
static int load(const char *name, uint32_t size, int at, uint32_t from, uint32_t n) {
    const uint8_t *r = romset_get(name, size); if (!r) return 0;
    memcpy(mem + at, r + from, n); return 1;
}
/* direct: jump through a table of labels instead of a switch, which TinyCC turns into a search */
static uint16_t where[3][0x10000];                             /* pc -> number of the label */
static char *translate(const char *cpu, char *err, int es, int direct) {
    int w = !strcmp(cpu, "cpu1") ? 0 : !strcmp(cpu, "cpu2") ? 1 : 2, ok, n = 0;
    const uint16_t (*map)[2] = w == 0 ? cpu1_map : w == 1 ? cpu2_map : mcu_map; const Patch *pt = w == 0 ? cpu1_patch : w == 1 ? cpu2_patch : NULL;
    static Insn ins[16384]; static uint8_t start[0x10000]; Text t = { 0 };
    memset(mem, 0, sizeof mem); memset(start, 0, sizeof start);
    if (w == 0) ok = load("rt3_1b.9c", 0x8000, 0x8000, 0, 0x8000);
    else if (w == 1) ok = load("rt3_2b.12c", 0x8000, 0x8000, 0, 0x8000);
    else ok = load("rt3_4.6b", 0x8000, 0x4000, 0, 0x8000) && load("cus60-60a1.mcu", 0x1000, 0xF000, 0, 0x1000);
    if (!ok) { snprintf(err, es, "Missing program ROM."); return NULL; }
#define FAIL(a) do { snprintf(err, es, "The game program in these ROMs has been changed in a way that can't be translated (%s, %04X).", cpu, a); free(t.p); return NULL; } while (0)
    for (int k = 0; map[k][0]; k++) {
        uint32_t a = map[k][0], e = map[k][1] ? map[k][1] : 0x10000;
        while (a < e) { Insn q; if (!(w == 2 ? decode01((uint16_t)a, &q) : decode09((uint16_t)a, &q)) || a + q.size > e) FAIL(a); start[a] = 1; a += q.size; }
    }
    for (int a = 0; a < 0x10000; a++) if (start[a] && n < 16384) { if (w == 2) decode01((uint16_t)a, &ins[n++]); else decode09((uint16_t)a, &ins[n++]); }
    put(&t, w == 2 ? "void mcu_run(M6301 *c) {\n" : "%s\nvoid %s_run(M6809 *c) {\n    uint16_t ea; (void)ea;\n", w == 0 ? cpu1_decl : cpu2_decl, cpu);
    put(&t, "dispatch:\n    if (c->cyc >= c->budget || c->halted) return;\n");
    put(&t, w == 2 ? "    if (m6301_take_interrupts(c)) goto dispatch;\n" : "    { int n = take_interrupts(c); if (n) { c->cyc += n; goto dispatch; } }\n");
    if (direct) {
        put(&t, "    {\n    static void *const lab[] = { &&bad");
        memset(where[w], 0, sizeof where[w]);
        for (int k = 0; k < n; k++) { put(&t, ",%s&&L%04X", k % 12 ? "" : "\n", ins[k].addr); where[w][ins[k].addr] = (uint16_t)(k + 1); }
        put(&t, " };\n    static const uint16_t *const where = (const uint16_t *)0x%llXull;\n    goto *lab[where[c->pc]];\n", (unsigned long long)(uintptr_t)where[w]);
    } else put(&t, "    switch (c->pc) {\n");
    for (int k = 0; k < n; k++) {
        const Insn *i = &ins[k]; Str b; int cy, end; uint16_t nxt = (uint16_t)(i->addr + i->size);
        if (!(w == 2 ? gen01(i, &b, &cy, &end) : gen09(i, &b, &cy, &end))) FAIL(i->addr);
        const Patch *p = pt; while (p && p->sw && p->addr != i->addr) p++;
        put(&t, direct ? "    L%04X:\n" : "    case 0x%04X:\n", i->addr);
        if (p && p->sw) {
            if (p->kind == 'p') put(&t, "        { if (%s) { %s } %s }\n", p->sw, p->code, b.s);
            else if (p->kind == 'c') put(&t, "        { if (%s) { %s } else { %s } }\n", p->sw, p->code, b.s);
            else {                                              /* another number in place of the instruction's own */
                int wd = p->old > 0xFF || p->now > 0xFF ? 4 : 2; Str o = S("0x%0*X", wd, p->old), q; const char *at = strstr(b.s, o.s);
                if (!at) FAIL(i->addr);
                q = S("%.*s0x%0*X%s", (int)(at - b.s), b.s, wd, p->now, at + strlen(o.s));
                put(&t, "        { if (%s) { %s } else { %s } }\n", p->sw, q.s, b.s);
            }
        } else if (b.s[0]) put(&t, w == 2 ? "        %s\n" : "        { %s }\n", b.s);
        put(&t, "        c->cyc += %d;\n", cy);
        if (end) put(&t, "        goto dispatch;\n");
        else if (k + 1 < n && ins[k + 1].addr == nxt) put(&t, "        if (c->cyc >= c->budget || %s(c)) { c->pc = 0x%04X; goto dispatch; }\n", w == 2 ? "m6301_int_pending" : "INT_PENDING", nxt);
        else put(&t, "        c->pc = 0x%04X; goto dispatch;\n", nxt);
    }
    put(&t, "    %s:\n        c->bad_pc(c); return;\n    }\n}\n", direct ? "bad" : "default");
    return t.p;
}
char *gamecode_translate(const char *cpu, char *err, int es) { return translate(cpu, err, es, 0); }

/* ---------------- compile ---------------- */
void (*cpu1_run)(M6809 *c), (*cpu2_run)(M6809 *c), (*mcu_run)(M6301 *c);
#ifndef NO_TCC
#include <libtcc.h>
#define IMPORTS(X) X(rt_widescreen) X(rt_clone) X(rt_exit_shots) X(rt_fence) X(rt_fly) X(rt_fly_moving) X(rt_fly_on) X(rt_infinite_ammo) X(rt_infinite_lives) X(rt_quick) X(rt_start_area)
#define IMPORTF(X) X(rt_ws_hook) X(rt_ws_hook2) X(rt_fence_jump) X(rt_fence_refuse) X(rt_give_life) X(rt_quick_input) X(rt_quick_input_end) X(rt_set_start_area) \
                   X(rt_end_wall) X(rt_shot_x) X(rt_fly_hold) X(rt_fly_move) X(rt_ledge_grace) X(rt_sprite_owner)
#define DI(n) extern int n;
IMPORTS(DI)
void rt_ws_hook(M6809 *, int); void rt_ws_hook2(M6809 *, int); void rt_fence_jump(M6809 *, int); void rt_fence_refuse(M6809 *); void rt_give_life(void);
void rt_quick_input(M6809 *); void rt_quick_input_end(M6809 *); void rt_set_start_area(M6809 *); void rt_end_wall(M6809 *); void rt_shot_x(M6809 *);
void rt_fly_hold(M6809 *); void rt_fly_move(M6809 *); int rt_ledge_grace(M6809 *); void rt_sprite_owner(M6809 *);
#define AH(n) { #n, (void *)n },
static const Helper helpers6809[] = { HELPERS6809(AH) { 0, 0 } };
static char cerr_[300];
static void on_error(void *u, const char *m) { (void)u; if (!cerr_[0] && !strstr(m, "warning")) snprintf(cerr_, sizeof cerr_, "%s", m); }
static const char types[] = "typedef signed char int8_t; typedef unsigned char uint8_t; typedef short int16_t; typedef unsigned short uint16_t;\n"
    "typedef int int32_t; typedef unsigned uint32_t; typedef long long int64_t; typedef unsigned long long uint64_t;\n";
static void *compile(const char *cpu, const char *head, const Helper *help, const char **error) {
    static char msg[700]; char err[300] = ""; char *body = translate(cpu, err, sizeof err, 1);
    if (!body) { snprintf(msg, sizeof msg, "%s", err); *error = msg; return NULL; }
    Text t = { 0 }; char *fn = strstr(body, "\nvoid "); while (fn && strncmp(fn + 6 + strlen(cpu), "_run(", 5)) fn = strstr(fn + 1, "\nvoid ");
    int decl = fn ? (int)(fn - body) : 0;
    put(&t, "%s%s\n%.*s\n", types, head, decl, body);
/* our switches go in by address, through pointers: tcc cuts short a 64-bit address used directly, and on Windows wants dllimport for a symbol */
#define AI(n) put(&t, "static int *const p_" #n " = (int *)0x%llXull;\n#define " #n " (*p_" #n ")\n", (unsigned long long)(uintptr_t)&n);
    IMPORTS(AI)
    put(&t, "%s", body + decl); free(body);
    TCCState *s = tcc_new(); void *f = NULL; cerr_[0] = 0; char name[16]; snprintf(name, sizeof name, "%s_run", cpu);
    if (s) {
        tcc_set_error_func(s, NULL, on_error); tcc_set_options(s, "-nostdlib -nostdinc -w"); tcc_set_output_type(s, TCC_OUTPUT_MEMORY);
#define AF(n) tcc_add_symbol(s, #n, (void *)n);
        IMPORTF(AF)
        for (; help->name; help++) tcc_add_symbol(s, help->name, help->fn);
        if (!tcc_compile_string(s, t.p) && !tcc_relocate(s)) f = tcc_get_symbol(s, name);
        /* s is kept: it owns the memory the code runs from */
    }
    free(t.p);
    if (!f) { snprintf(msg, sizeof msg, "The game could not be built (%s). %s", cpu, cerr_); *error = msg; }
    return f;
}
const char *gamecode_build(void) {
    const char *e = NULL;
    if (cpu1_run) return NULL;
    void *a = compile("cpu1", cpu6809_text, helpers6809, &e), *b = a ? compile("cpu2", cpu6809_text, helpers6809, &e) : NULL, *m = b ? compile("mcu", cpu6301_text, helpers6301, &e) : NULL;
    if (!m) return e;
    cpu1_run = (void (*)(M6809 *))a; cpu2_run = (void (*)(M6809 *))b; mcu_run = (void (*)(M6301 *))m;
    return NULL;
}
#endif
