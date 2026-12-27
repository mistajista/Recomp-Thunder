/* romset.c - ROM files from a folder or a zip, recognised by CRC-32 */
#include "romset.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <dirent.h>
#include <sys/stat.h>
#endif

static const struct { const char *name; uint32_t size, crc; } chips[ROMSET_COUNT] = {
    /* programs and level data; the rt3_ files are what makes this revision 3 */
    { "rt3_1b.9c", 0x8000, 0x7d252a1b }, { "rt3_3.12d", 0x8000, 0xa13f601c }, { "rt3_2b.12c", 0x8000, 0xa7ea46ee },
    { "rt3_4.6b", 0x8000, 0x00cf293f }, { "rt3_19.k1", 0x10000, 0xc16675e9 }, { "rt3_20.m1", 0x10000, 0xc470681b },
    { "rt1_17.f1", 0x10000, 0x766af455 }, { "rt1_18.h1", 0x10000, 0x3f9f2f5d }, { "cus60-60a1.mcu", 0x1000, 0x076ea82a },
    /* voices */
    { "rt1_21.f3", 0x10000, 0x454968f3 }, { "rt2_22.h3", 0x10000, 0xfe963e72 },
    /* scenery, characters, colours */
    { "rt1_7.7r", 0x10000, 0xa85efa39 }, { "rt1_8.7s", 0x8000, 0xf7a95820 }, { "rt1_5.4r", 0x8000, 0xd0fc470b }, { "rt1_6.4s", 0x4000, 0x6b57edb2 },
    { "rt1_9.12h", 0x10000, 0x8e070561 }, { "rt1_10.12k", 0x10000, 0xcb8fb607 }, { "rt1_11.12l", 0x10000, 0x2bdf5ed9 }, { "rt1_12.12m", 0x10000, 0xe6c6c7dc },
    { "rt1_13.12p", 0x10000, 0x489686d7 }, { "rt1_14.12r", 0x10000, 0x689e56a8 }, { "rt1_15.12t", 0x10000, 0x1d8bf2ca }, { "rt1_16.12u", 0x10000, 0x1bbcf37b },
    { "rt1-1.3r", 0x200, 0x8ef3bb9d }, { "rt1-2.3s", 0x200, 0x6510a8f2 }, { "rt1-3.4v", 0x800, 0x95c7d944 },
    { "rt1-4.5v", 0x800, 0x1391fec9 }, { "rt1-5.6u", 0x20, 0xe4130804 },
};
static uint8_t *data[ROMSET_COUNT];
static int modified[ROMSET_COUNT], damaged;

void romset_free(void) { for (int i = 0; i < ROMSET_COUNT; i++) { free(data[i]); data[i] = NULL; modified[i] = 0; } damaged = 0; }
const uint8_t *romset_get(const char *name, size_t size) {
    for (int i = 0; i < ROMSET_COUNT; i++) if (!strcmp(chips[i].name, name) && chips[i].size == size) return data[i];
    return NULL;
}
static int count(void) { int n = 0; for (int i = 0; i < ROMSET_COUNT; i++) n += data[i] != NULL; return n; }

static uint32_t crc32_of(const uint8_t *p, size_t n) {
    static uint32_t t[256];
    if (!t[1]) for (uint32_t i = 0; i < 256; i++) { uint32_t c = i; for (int k = 0; k < 8; k++) c = c & 1 ? 0xEDB88320u ^ c >> 1 : c >> 1; t[i] = c; }
    uint32_t c = ~0u; while (n--) c = t[(c ^ *p++) & 255] ^ c >> 8; return ~c;
}
static int same_name(const char *a, const char *b) { for (; *a && *b; a++, b++) if (tolower((unsigned char)*a) != tolower((unsigned char)*b)) return 0; return *a == *b; }
static const char *base_name(const char *p) { const char *b = p; for (; *p; p++) if (*p == '/' || *p == '\\') b = p + 1; return b; }

/* which missing chip a file is: by contents (strict) or by name and size */
static int which(const char *name, uint32_t size, uint32_t crc, int by_name) {
    for (int i = 0; i < ROMSET_COUNT; i++)
        if (!data[i] && chips[i].size == size && (by_name ? same_name(base_name(name), chips[i].name) : chips[i].crc == crc)) return i;
    return -1;
}

/* ---------------- files, with UTF-8 names on every system ---------------- */
#ifdef _WIN32
static wchar_t *wide(const char *s) { int n = MultiByteToWideChar(CP_UTF8, 0, s, -1, NULL, 0); wchar_t *w = malloc((n + 1) * sizeof *w); if (w) MultiByteToWideChar(CP_UTF8, 0, s, -1, w, n); return w; }
static FILE *open_rb(const char *p) { wchar_t *w = wide(p); FILE *f = w ? _wfopen(w, L"rb") : NULL; free(w); return f; }
static int is_dir(const char *p) { wchar_t *w = wide(p); DWORD a = w ? GetFileAttributesW(w) : INVALID_FILE_ATTRIBUTES; free(w); return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY); }
#else
static FILE *open_rb(const char *p) { return fopen(p, "rb"); }
static int is_dir(const char *p) { struct stat s; return !stat(p, &s) && S_ISDIR(s.st_mode); }
#endif
static uint8_t *read_all(const char *p, size_t max, size_t *n) {
    FILE *f = open_rb(p); if (!f) return NULL;
    fseek(f, 0, SEEK_END); long len = ftell(f); fseek(f, 0, SEEK_SET);
    uint8_t *b = len > 0 && (size_t)len <= max ? malloc((size_t)len) : NULL;
    if (b && fread(b, 1, (size_t)len, f) != (size_t)len) { free(b); b = NULL; }
    fclose(f); *n = b ? (size_t)len : 0; return b;
}
typedef void (*Each)(const char *path, void *u);
static void each_file(const char *dir, Each fn, void *u) {
    char p[2048];
#ifdef _WIN32
    snprintf(p, sizeof p, "%s\\*", dir); wchar_t *w = wide(p); WIN32_FIND_DATAW d;
    HANDLE h = w ? FindFirstFileW(w, &d) : INVALID_HANDLE_VALUE; free(w); if (h == INVALID_HANDLE_VALUE) return;
    do {
        char n[1024]; if (d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        if (!WideCharToMultiByte(CP_UTF8, 0, d.cFileName, -1, n, sizeof n, NULL, NULL)) continue;
        snprintf(p, sizeof p, "%s\\%s", dir, n); fn(p, u);
    } while (FindNextFileW(h, &d));
    FindClose(h);
#else
    DIR *d = opendir(dir); if (!d) return;
    for (struct dirent *e; (e = readdir(d)); ) { snprintf(p, sizeof p, "%s/%s", dir, e->d_name); if (!is_dir(p)) fn(p, u); }
    closedir(d);
#endif
}

/* ---------------- unpacking (RFC 1951) ---------------- */
typedef struct { const uint8_t *in; size_t n, at; uint32_t bits; int have, bad; uint8_t *out; size_t cap, len; } Inf;
typedef struct { uint16_t cnt[16], sym[288]; } Huff;
static int getbits(Inf *s, int n) {
    while (s->have < n) { if (s->at >= s->n) { s->bad = 1; return 0; } s->bits |= (uint32_t)s->in[s->at++] << s->have; s->have += 8; }
    int v = (int)(s->bits & ((1u << n) - 1)); s->bits >>= n; s->have -= n; return v;
}
static void huff(Huff *h, const uint8_t *len, int n) {
    uint16_t off[16]; memset(h, 0, sizeof *h);
    for (int i = 0; i < n; i++) h->cnt[len[i]]++;
    h->cnt[0] = 0; off[1] = 0; for (int i = 1; i < 15; i++) off[i + 1] = off[i] + h->cnt[i];
    for (int i = 0; i < n; i++) if (len[i]) h->sym[off[len[i]]++] = (uint16_t)i;
}
static int symbol(Inf *s, const Huff *h) {
    int code = 0, first = 0, idx = 0;
    for (int l = 1; l < 16; l++) {
        code |= getbits(s, 1); int c = h->cnt[l];
        if (s->bad) return -1;
        if (code - c < first) return h->sym[idx + (code - first)];
        idx += c; first = (first + c) << 1; code <<= 1;
    }
    s->bad = 1; return -1;
}
static int inflate_to(const uint8_t *in, size_t n, uint8_t *out, size_t cap) {
    static const uint16_t lb[29] = {3,4,5,6,7,8,9,10,11,13,15,17,19,23,27,31,35,43,51,59,67,83,99,115,131,163,195,227,258};
    static const uint8_t  le[29] = {0,0,0,0,0,0,0,0,1,1,1,1,2,2,2,2,3,3,3,3,4,4,4,4,5,5,5,5,0};
    static const uint16_t db[30] = {1,2,3,4,5,7,9,13,17,25,33,49,65,97,129,193,257,385,513,769,1025,1537,2049,3073,4097,6145,8193,12289,16385,24577};
    static const uint8_t  ord[19] = {16,17,18,0,8,7,9,6,10,5,11,4,12,3,13,2,14,1,15};
    Inf s = { in, n, 0, 0, 0, 0, out, cap, 0 }; int last;
    do {
        last = getbits(&s, 1); int type = getbits(&s, 2);
        if (s.bad || type == 3) return 0;
        if (type == 0) {
            s.bits = 0; s.have = 0; if (s.at + 4 > n) return 0;
            size_t len = in[s.at] | in[s.at + 1] << 8; s.at += 4;
            if (s.at + len > n || s.len + len > cap) return 0;
            memcpy(out + s.len, in + s.at, len); s.at += len; s.len += len; continue;
        }
        uint8_t len[320] = {0}; Huff lit, dist; int nl = 288, nd = 30;
        if (type == 1) { for (int i = 0; i < 288; i++) len[i] = i < 144 ? 8 : i < 256 ? 9 : i < 280 ? 7 : 8; for (int i = 0; i < 30; i++) len[288 + i] = 5; }
        else {
            nl = getbits(&s, 5) + 257; nd = getbits(&s, 5) + 1; int nc = getbits(&s, 4) + 4; uint8_t cl[19] = {0}; Huff ch;
            if (nl > 286 || nd > 30) return 0;
            for (int i = 0; i < nc; i++) cl[ord[i]] = (uint8_t)getbits(&s, 3);
            huff(&ch, cl, 19);
            for (int i = 0; i < nl + nd; ) {
                int c = symbol(&s, &ch), rep, v = 0; if (c < 0) return 0;
                if (c < 16) { len[i++] = (uint8_t)c; continue; }
                if (c == 16) { if (!i) return 0; v = len[i - 1]; rep = 3 + getbits(&s, 2); }
                else rep = c == 17 ? 3 + getbits(&s, 3) : 11 + getbits(&s, 7);
                if (i + rep > nl + nd) return 0;
                while (rep--) len[i++] = (uint8_t)v;
            }
        }
        huff(&lit, len, nl); huff(&dist, len + nl, nd);
        for (;;) {
            int c = symbol(&s, &lit); if (c < 0) return 0;
            if (c < 256) { if (s.len >= cap) return 0; out[s.len++] = (uint8_t)c; continue; }
            if (c == 256) break;
            c -= 257; if (c > 28) return 0;
            size_t l = lb[c] + (size_t)getbits(&s, le[c]); int d = symbol(&s, &dist); if (d < 0 || d > 29) return 0;
            size_t back = db[d] + (size_t)getbits(&s, d < 4 ? 0 : d / 2 - 1);
            if (s.bad || back > s.len || s.len + l > cap) return 0;
            for (; l--; s.len++) out[s.len] = out[s.len - back];
        }
    } while (!last);
    return !s.bad && s.len == cap;
}

/* ---------------- looking inside ---------------- */
#define U16(p) ((uint32_t)(p)[0] | (uint32_t)(p)[1] << 8)
#define U32(p) (U16(p) | U16((p) + 2) << 16)
static void scan_zip(const char *path, int by_name) {
    size_t n; uint8_t *z = read_all(path, 256u << 20, &n); if (!z) return;
    if (n < 22) { free(z); return; }
    size_t e = n - 22; while (U32(z + e) != 0x06054b50) { if (!e || n - e > 65600) { free(z); damaged = 1; return; } e--; }
    size_t at = U32(z + e + 16); uint32_t files = U16(z + e + 10);
    for (uint32_t k = 0; k < files && at + 46 <= n && U32(z + at) == 0x02014b50; k++) {
        const uint8_t *c = z + at; uint32_t nl = U16(c + 28); char name[300] = "";
        if (at + 46 + nl > n) break;
        memcpy(name, c + 46, nl < 299 ? nl : 299);
        uint32_t method = U16(c + 10), crc = U32(c + 16), packed = U32(c + 20), size = U32(c + 24); size_t lo = U32(c + 42);
        at += 46 + nl + U16(c + 30) + U16(c + 32);
        int i = which(name, size, crc, by_name); if (i < 0) continue;
        if (U16(c + 8) & 1 || (method != 0 && method != 8) || lo + 30 > n || U32(z + lo) != 0x04034b50) { damaged = 1; continue; }
        size_t from = lo + 30 + U16(z + lo + 26) + U16(z + lo + 28);
        uint8_t *b = malloc(size);
        int ok = b && from <= n && packed <= n - from && (method ? inflate_to(z + from, packed, b, size) : packed == size && memcpy(b, z + from, size)) && crc32_of(b, size) == crc;
        if (!ok) { free(b); damaged = 1; continue; }
        data[i] = b; modified[i] = by_name;
    }
    free(z);
}
static void look_at_file(const char *path, void *by_name) {
    size_t n; uint8_t *b = read_all(path, 0x10000, &n); if (!b) return;   /* no chip is bigger */
    int i = which(path, (uint32_t)n, crc32_of(b, n), *(int *)by_name);
    if (i >= 0) { data[i] = b; modified[i] = *(int *)by_name; } else free(b);
}
static void look_for_zip(const char *path, void *u) {       /* a folder that holds rthunder.zip itself */
    const char *b = base_name(path); size_t l = strlen(b);
    if (l > 10 && same_name(b + l - 4, ".zip")) { char s[9] = {0}; memcpy(s, b, 8); if (same_name(s, "rthunder")) scan_zip(path, *(int *)u); }
}

int romset_open(const char *path_in, char *msg, size_t mn) {
    char path[2048], dir[2048]; snprintf(path, sizeof path, "%s", path_in);
    size_t l = strlen(path); while (l > 1 && (path[l - 1] == '/' || path[l - 1] == '\\') && path[l - 2] != ':') path[--l] = 0;
    romset_free();
    if (!l) { snprintf(msg, mn, "No ROMs chosen yet."); return 0; }
    int folder = is_dir(path), zip = 0;
    if (!folder) {
        FILE *f = open_rb(path); uint8_t h[4] = {0};
        if (!f) { snprintf(msg, mn, "That file or folder can't be found."); return 0; }
        size_t got = fread(h, 1, 4, f); fclose(f); (void)got;
        if (!memcmp(h, "PK", 2)) zip = 1;
        else if (!memcmp(h, "7z\xBC\xAF", 4) || !memcmp(h, "Rar!", 4)) { snprintf(msg, mn, "7z and RAR files can't be read. Unpack it and choose the folder, or make a normal zip."); return 0; }
        snprintf(dir, sizeof dir, "%s", path); char *b = (char *)base_name(dir);
        if (b == dir) snprintf(dir, sizeof dir, "."); else if (b - dir > 1 && b[-2] != ':') b[-1] = 0; else *b = 0;
        if (!zip) { snprintf(path, sizeof path, "%s", dir); folder = 1; }       /* one of the ROM files: use its folder */
    } else snprintf(dir, sizeof dir, "%s", path);
    for (int by_name = 0; by_name < 2 && count() < ROMSET_COUNT; by_name++) {
        if (zip) scan_zip(path, by_name); else each_file(path, look_at_file, &by_name);
        if (count() < ROMSET_COUNT && (!zip || count())) each_file(dir, look_for_zip, &by_name);   /* split sets: the rest is in the parent's zip */
    }
    int n = count(), mods = 0;
    if (n == ROMSET_COUNT) {
        for (int i = 0; i < ROMSET_COUNT; i++) mods += modified[i];
        if (mods) snprintf(msg, mn, "Ready to play. %d of the %d ROM files %s modified.", mods, ROMSET_COUNT, mods == 1 ? "is" : "are");
        else snprintf(msg, mn, "Ready to play. All %d ROM files found.", ROMSET_COUNT);
        return 1;
    }
    int prog_missing = 0; char miss[160] = ""; int listed = 0;
    for (int i = 0; i < ROMSET_COUNT; i++) {
        if (i < 6) prog_missing += !data[i];
        if (!data[i] && listed < 3) { size_t m = strlen(miss); snprintf(miss + m, sizeof miss - m, "%s%s", listed++ ? ", " : "", chips[i].name); }
    }
    if (ROMSET_COUNT - n > listed) { size_t m = strlen(miss); snprintf(miss + m, sizeof miss - m, " and %d more", ROMSET_COUNT - n - listed); }
    if (damaged) snprintf(msg, mn, "This zip looks damaged or password-protected. Can't read %s.", miss);
    else if (n < 4) snprintf(msg, mn, "No Rolling Thunder ROMs found %s.", zip ? "in this zip" : "in this folder");
    else if (prog_missing && n >= 14) snprintf(msg, mn, "This is a different version of the game. It needs revision 3 (MAME's \"rthunder\"). Missing: %s.", miss);
    else snprintf(msg, mn, "Some ROM files are missing: %s.", miss);
    romset_free();
    return 0;
}
