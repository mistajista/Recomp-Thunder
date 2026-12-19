/* difftest6809.c - check every recompiled 6809 instruction against the reference interpreter.
 * For each instruction address: random registers and memory (ROM in place), run one instruction
 * both ways, compare registers and all of memory.
 * usage: difftest6809 <cpu1|cpu2> <rom dir> <case list file> [trials per instruction] */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "cpu6809.h"

void cpu1_run(M6809 *c);
void cpu2_run(M6809 *c);
int interp6809_step(M6809 *c);

static uint8_t *mem;   /* current sandbox */
static uint8_t rdm(M6809 *c, uint16_t a) { (void)c; return mem[a]; }
static void wrm(M6809 *c, uint16_t a, uint8_t v) { (void)c; mem[a] = v; }
static int bad_flag;
static void badpc(M6809 *c) { (void)c; bad_flag = 1; c->halted = 1; }

static uint32_t rng = 12345;
static uint32_t rnd(void) { rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5; return rng; }

int main(int argc, char **argv) {
    if (argc < 4) return 1;
    int is1 = !strcmp(argv[1], "cpu1");
    int trials = argc > 4 ? atoi(argv[4]) : 20;
    static uint8_t rom[0x8000];
    char p[1024];
    if (is1) { snprintf(p, sizeof p, "%s/rt3_1b.9c", argv[2]); FILE *f = fopen(p, "rb"); fread(rom, 1, 0x8000, f); fclose(f); }
    else { snprintf(p, sizeof p, "%s/rt3_2b.12c", argv[2]); FILE *f = fopen(p, "rb"); fread(rom, 1, 0x8000, f); fclose(f); }
    FILE *lf = fopen(argv[3], "r");
    static unsigned addrs[20000]; int n = 0;
    while (n < 20000 && fscanf(lf, "%x", &addrs[n]) == 1) n++;
    fclose(lf);
    static uint8_t base[0x10000], m1[0x10000], m2[0x10000];
    int fails = 0, unsupported = 0, reported = 0;
    for (int k = 0; k < n; k++) {
        uint16_t pc = (uint16_t)addrs[k];
        for (int t = 0; t < trials; t++) {
            for (int i = 0; i < 0x8000; i++) base[i] = (uint8_t)rnd();
            memcpy(base + 0x8000, rom, 0x8000);
            M6809 a = {0}, b;
            a.a = rnd(); a.b = rnd(); a.dp = rnd(); a.cc = (uint8_t)(rnd() | CC_I | CC_F);  /* interrupts masked */
            a.x = rnd(); a.y = rnd(); a.u = rnd(); a.s = rnd(); a.pc = pc;
            /* keep pointers mostly in RAM so pushes/pulls don't hit ROM */
            a.s = (uint16_t)(0x1000 + rnd() % 0x6000); a.u = (uint16_t)(0x1000 + rnd() % 0x6000);
            if (t & 1) { a.x = (uint16_t)(rnd() % 0x8000); a.y = (uint16_t)(rnd() % 0x8000); }
            a.rd = rdm; a.wr = wrm; a.bad_pc = badpc;
            b = a;
            memcpy(m1, base, sizeof base); memcpy(m2, base, sizeof base);
            /* recompiled: exactly one instruction */
            mem = m1; bad_flag = 0; a.cyc = 0; a.budget = 1;
            if (is1) cpu1_run(&a); else cpu2_run(&a);
            /* interpreter */
            mem = m2;
            if (!interp6809_step(&b)) { unsupported++; break; }
            int diff = bad_flag || a.a != b.a || a.b != b.b || a.dp != b.dp || a.cc != b.cc || a.x != b.x || a.y != b.y ||
                       a.u != b.u || a.s != b.s || a.pc != b.pc || memcmp(m1, m2, sizeof m1);
            if (diff) {
                fails++;
                if (reported++ < 40) {
                    printf("MISMATCH at %04X (bytes %02X %02X %02X %02X):\n", pc, base[pc], base[pc + 1], base[pc + 2], base[pc + 3]);
                    printf("  recompiled: A=%02X B=%02X DP=%02X CC=%02X X=%04X Y=%04X U=%04X S=%04X PC=%04X%s\n", a.a, a.b, a.dp, a.cc, a.x, a.y, a.u, a.s, a.pc, bad_flag ? " (bad pc)" : "");
                    printf("  interpreter: A=%02X B=%02X DP=%02X CC=%02X X=%04X Y=%04X U=%04X S=%04X PC=%04X\n", b.a, b.b, b.dp, b.cc, b.x, b.y, b.u, b.s, b.pc);
                    for (int i = 0; i < 0x10000; i++) if (m1[i] != m2[i]) { printf("  mem %04X: rec=%02X int=%02X\n", i, m1[i], m2[i]); break; }
                }
                break;
            }
        }
    }
    printf("%s: %d instructions, %d mismatching, %d not supported by the interpreter\n", argv[1], n, fails, unsupported);
    return 0;
}
