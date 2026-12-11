/* Loads the game library image (relocations, imports) and runs recompiled code. */
#include "host.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>

Cpu cpu;
uint32_t rt_fall_elr;
uint32_t img_base;
static uint8_t *img;
static uint32_t img_size;

/* ---------------------------------------------------------------- host functions with guest addresses */
#define MAX_HOST 1024
static HostFn host_fns[MAX_HOST];
static const char *host_names[MAX_HOST];
static int n_host;
static uint32_t host_area[MAX_HOST];        /* each host function's guest address is &host_area[i] */

uint32_t host_addr(HostFn f, const char *name) {
    for (int i = 0; i < n_host; i++) if (host_fns[i] == f) return (uint32_t)(uintptr_t)&host_area[i];
    if (n_host >= MAX_HOST) { host_log("too many host functions"); abort(); }
    host_fns[n_host] = f; host_names[n_host] = name;
    return (uint32_t)(uintptr_t)&host_area[n_host++];
}

static int find_func(uint32_t off) {
    int lo = 0, hi = sh_func_count - 1;
    while (lo <= hi) {
        int m = (lo + hi) / 2;
        if (sh_func_table[m].addr == off) return m;
        if (sh_func_table[m].addr < off) lo = m + 1; else hi = m - 1;
    }
    return -1;
}

void rt_dispatch(uint32_t t) {
    uint32_t ha = (uint32_t)(uintptr_t)host_area;
    if (t >= ha && t < ha + sizeof host_area) { host_fns[(t - ha) / 4](); return; }
    int k = find_func(t - img_base);
    if (k < 0) k = find_func((t - img_base) ^ 1);
    if (k >= 0) { sh_func_table[k].fn(); return; }
    host_log("call to unknown address %08x (image offset %x), lr %x", t, t - img_base, cpu.r[14] - img_base);
    rt_trap(t - img_base);
}

void rt_trap(uint32_t where) {
    host_log("TRAP at image offset %x", where);
    host_fatal("The game stopped (trap at %x).", where);
}
void rt_bad_jump(uint32_t where, uint32_t t) { host_log("bad jump %x -> %x", where, t); host_fatal("bad jump"); }
void H_unsupported(uint32_t where) { host_log("unsupported runtime function at %x called", where); }

/* call a guest function with up to 8 word arguments */
#define GUEST_STACK (512 * 1024)
static uint8_t *gstack;
uint32_t guest_call(uint32_t addr, int n, ...) {
    va_list ap; va_start(ap, n);
    uint32_t a[8] = { 0 };
    for (int i = 0; i < n && i < 8; i++) a[i] = va_arg(ap, uint32_t);
    va_end(ap);
    Cpu saved = cpu;
    uint32_t sp = saved.r[13] ? saved.r[13] : (uint32_t)(uintptr_t)(gstack + GUEST_STACK);
    sp = (sp - 64) & ~7u;
    for (int i = 4; i < n; i++) ST32(sp + 4 * (i - 4), a[i]);
    for (int i = 0; i < 4; i++) cpu.r[i] = a[i];
    cpu.r[13] = sp;
    cpu.r[14] = (uint32_t)(uintptr_t)host_area;  /* never jumped to: returns are C returns */
    rt_dispatch(addr);
    uint32_t r = cpu.r[0];
    uint32_t r1 = cpu.r[1];
    cpu = saved; cpu.r[0] = r; cpu.r[1] = r1;
    return r;
}

uint32_t guest_sym(const char *name) {
    for (const SymEnt *s = sh_symbols; s->name; s++) if (!strcmp(s->name, name)) return img_base + s->addr;
    host_log("symbol %s not found", name);
    return 0;
}

/* ---------------------------------------------------------------- ELF loading */
typedef struct { uint32_t name, value, size; uint8_t info, other; uint16_t shndx; } Sym32;
static uint32_t rd32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
static uint16_t rd16(const uint8_t *p) { return (uint16_t)(p[0] | p[1] << 8); }

int rt_load(const char *path) {
    FILE *f = fopen(path, "rb"); if (!f) return -1;
    fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    uint8_t *file = (uint8_t *)malloc(n);
    if (fread(file, 1, n, f) != (size_t)n) { fclose(f); return -2; }
    fclose(f);
    if (memcmp(file, "\177ELF", 4) || file[4] != 1) return -3;
    uint32_t phoff = rd32(file + 28); int phnum = rd16(file + 44), phent = rd16(file + 42);
    uint32_t top = 0, dyn = 0;
    for (int i = 0; i < phnum; i++) {
        const uint8_t *ph = file + phoff + i * phent;
        if (rd32(ph) == 1 && rd32(ph + 8) + rd32(ph + 20) > top) top = rd32(ph + 8) + rd32(ph + 20);
        if (rd32(ph) == 2) dyn = rd32(ph + 8);
    }
    img_size = (top + 4095) & ~4095u;
    img = (uint8_t *)calloc(1, img_size + 4096);
    img = (uint8_t *)(((uintptr_t)img + 4095) & ~(uintptr_t)4095);
    img_base = (uint32_t)(uintptr_t)img;
    for (int i = 0; i < phnum; i++) {
        const uint8_t *ph = file + phoff + i * phent;
        if (rd32(ph) == 1) memcpy(img + rd32(ph + 8), file + rd32(ph + 4), rd32(ph + 16));
    }
    /* dynamic section */
    uint32_t symtab = 0, strtab = 0, rel = 0, relsz = 0, jmprel = 0, pltrelsz = 0, init_arr = 0, init_sz = 0;
    for (const uint8_t *d = img + dyn; rd32(d); d += 8) {
        uint32_t tag = rd32(d), v = rd32(d + 4);
        if (tag == 6) symtab = v; else if (tag == 5) strtab = v; else if (tag == 17) rel = v; else if (tag == 18) relsz = v;
        else if (tag == 23) jmprel = v; else if (tag == 2) pltrelsz = v; else if (tag == 25) init_arr = v; else if (tag == 27) init_sz = v;
    }
    int missing = 0;
    for (int pass = 0; pass < 2; pass++) {
        uint32_t r0 = pass ? jmprel : rel, rn = pass ? pltrelsz : relsz;
        for (uint32_t o = 0; o < rn; o += 8) {
            uint32_t off = rd32(img + r0 + o), info = rd32(img + r0 + o + 4);
            uint32_t type = info & 255, si = info >> 8;
            uint8_t *p = img + off;
            if (type == 23) { ST32(p, rd32(p) + img_base); continue; }          /* R_ARM_RELATIVE */
            const uint8_t *s = img + symtab + si * 16;
            const char *nm = (const char *)img + strtab + rd32(s);
            uint32_t val;
            if (rd16(s + 14)) val = img_base + rd32(s + 4);                       /* defined in the library */
            else { val = host_import(nm); if (!val) { if (missing++ < 40) host_log("unresolved import %s", nm); } }
            if (type == 2) ST32(p, rd32(p) + val);                                /* R_ARM_ABS32 */
            else if (type == 21 || type == 22) ST32(p, val);                     /* GLOB_DAT, JUMP_SLOT */
            else host_log("relocation type %u at %x", type, off);
        }
    }
    free(file);
    gstack = (uint8_t *)malloc(GUEST_STACK + 64);
    memset(&cpu, 0, sizeof cpu);
    cpu.r[13] = (uint32_t)(uintptr_t)(gstack + GUEST_STACK);
    /* static constructors */
    for (uint32_t i = 0; i < init_sz; i += 4) {
        uint32_t fnp = LD32(img + init_arr + i);
        if (fnp && fnp != 0xFFFFFFFFu) guest_call(fnp, 0);
    }
    host_log("library loaded at %08x (%u bytes), %d imports missing", img_base, img_size, missing);
    return 0;
}
