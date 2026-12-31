/* SteamNX 1.2.7: pe_info_read on made-up program headers, and the crash
 * report date and build. Run in an empty folder:
 * cc -std=gnu11 -DSTEAMNX_VERSION=\"t\" -Isource test/pe_info_test.c source/pe_scan.c source/logshare.c source/autorun_env.c $(pkg-config --cflags --libs sdl2) */
#include "pe_scan.h"
#include "logshare.h"
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

static void w16(uint8_t *p, unsigned v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static void w32(uint8_t *p, uint32_t v) { w16(p, v & 0xffff); w16(p + 2, v >> 16); }
/* A PE file: machine, 64-bit optional header or not, image base, relocations
 * size, file and DLL characteristics, entry, sections (name, va, size). */
static size_t make(uint8_t *f, int pe64, uint64_t base, uint32_t relocs, unsigned fchar, unsigned dchar, uint32_t entry,
                   int nsec, const char *const *names, const uint32_t *va)
{
    uint32_t lfanew = 0x80, opt = lfanew + 24, optsize = pe64 ? 240 : 224, sec;
    int i;
    memset(f, 0, 4096);
    f[0] = 'M'; f[1] = 'Z'; w32(f + 60, lfanew);
    memcpy(f + lfanew, "PE\0\0", 4);
    w16(f + lfanew + 4, pe64 ? 0x8664 : 0x14c); w16(f + lfanew + 6, (unsigned)nsec);
    w16(f + lfanew + 20, optsize); w16(f + lfanew + 22, fchar);
    w16(f + opt, pe64 ? 0x20B : 0x10B); w32(f + opt + 16, entry);
    if (pe64) { w32(f + opt + 24, (uint32_t)base); w32(f + opt + 28, (uint32_t)(base >> 32)); w32(f + opt + 108, 16); w32(f + opt + 112 + 5 * 8 + 4, relocs); }
    else { w32(f + opt + 28, (uint32_t)base); w32(f + opt + 92, 16); w32(f + opt + 96 + 5 * 8 + 4, relocs); }
    w32(f + opt + 56, 0x86e000); w16(f + opt + 70, dchar);
    sec = opt + optsize;
    for (i = 0; i < nsec; ++i) { memcpy(f + sec + i * 40, names[i], strlen(names[i])); w32(f + sec + i * 40 + 8, 0x1000); w32(f + sec + i * 40 + 12, va[i]); }
    return sec + (size_t)nsec * 40;
}
static void put(const char *p, const uint8_t *b, size_t n) { FILE *f = fopen(p, "wb"); assert(f); fwrite(b, 1, n, f); fclose(f); }

int main(void)
{
    static uint8_t f[4096];
    struct pe_info pi;
    const char *q3[] = {".text", ".rdata", ".data", ".rsrc", ".bind"};
    const uint32_t q3va[] = {0x1000, 0x9a000, 0xbd000, 0x85f000, 0x86d000};
    const char *plain[] = {".text", ".data"};
    const uint32_t plainva[] = {0x1000, 0x5000};
    char out[200];
    size_t n;
    /* Steam's quake3.exe as its log describes it: no relocations, 0x400000, entry in the last section, .bind */
    n = make(f, 0, 0x400000, 0, 0x0103, 0, 0x86d000, 5, q3, q3va); put("q3.exe", f, n);
    assert(pe_info_read("q3.exe", &pi) && pi.machine == 32 && pi.needs_low && pi.steam_wrapped && pi.entry_last &&
           !strcmp(pi.entry_section, ".bind") && pi.image_base == 0x400000 && pi.sections == 5);
    /* the same without Steam's wrapper */
    n = make(f, 0, 0x400000, 0, 0x0103, 0, 0x1200, 2, plain, plainva); put("a.exe", f, n);
    assert(pe_info_read("a.exe", &pi) && pi.needs_low && !pi.steam_wrapped && !strcmp(pi.entry_section, ".text"));
    /* movable: relocations listed */
    n = make(f, 0, 0x400000, 0x200, 0x0102, 0, 0x1200, 2, plain, plainva); put("b.exe", f, n);
    assert(pe_info_read("b.exe", &pi) && !pi.needs_low);
    /* relocations listed but stripped flag set: Autorun's rule says it can't be moved */
    n = make(f, 0, 0x400000, 0x200, 0x0103, 0, 0x1200, 2, plain, plainva); put("c.exe", f, n);
    assert(pe_info_read("c.exe", &pi) && pi.needs_low);
    /* movable: dynamic base */
    n = make(f, 0, 0x400000, 0, 0x0103, 0x0040, 0x1200, 2, plain, plainva); put("d.exe", f, n);
    assert(pe_info_read("d.exe", &pi) && !pi.needs_low);
    /* 64-bit above 4 GB, no relocations */
    n = make(f, 1, 0x140000000ull, 0, 0x0023, 0, 0x1200, 2, plain, plainva); put("e.exe", f, n);
    assert(pe_info_read("e.exe", &pi) && pi.machine == 64 && !pi.needs_low && pi.image_base == 0x140000000ull);
    /* entry point outside every section */
    n = make(f, 0, 0x400000, 0x200, 0x0102, 0, 0x900000, 2, plain, plainva); put("g.exe", f, n);
    assert(pe_info_read("g.exe", &pi) && !pi.entry_section[0] && !pi.steam_wrapped);
    /* damaged: cut short, bad PE offset, too many sections, not MZ, missing */
    n = make(f, 0, 0x400000, 0, 0x0103, 0, 0x86d000, 5, q3, q3va);
    put("cut.exe", f, 0x90); assert(!pe_info_read("cut.exe", &pi) && !pi.needs_low);
    put("cut2.exe", f, n - 20); assert(!pe_info_read("cut2.exe", &pi));
    w32(f + 60, 0x7fffffff); put("off.exe", f, n); assert(!pe_info_read("off.exe", &pi));
    n = make(f, 0, 0x400000, 0, 0x0103, 0, 0x86d000, 5, q3, q3va); w16(f + 0x80 + 6, 60000); put("many.exe", f, n); assert(!pe_info_read("many.exe", &pi));
    f[0] = 'X'; put("notmz.exe", f, n); assert(!pe_info_read("notmz.exe", &pi));
    assert(!pe_info_read("nothing.exe", &pi));
    /* section names with odd bytes are made printable */
    {
        const char *odd[] = {"\x01\x02xyz"};
        const uint32_t va1[] = {0x1000};
        n = make(f, 0, 0x400000, 0x200, 0x0102, 0, 0x1200, 1, odd, va1); put("odd.exe", f, n);
        assert(pe_info_read("odd.exe", &pi) && !strcmp(pi.entry_section, "??xyz"));
    }
    /* crash report date and build: Gregory's old 1.2.2 report */
    {
        const char rep[] = "Module Info:\n    Module 00:\n        Name:                    SteamNX\n        Module Id:               D38DCFDA3AAF170FB3F2629D5C4B4ADB41862BFE000000000000000000000000\n";
        logshare_crash_detail("01797906745_05446530aca7e000.log", rep, sizeof(rep) - 1, out, sizeof(out));
        puts(out);
        assert(strstr(out, "2026-12-22 02:32 UTC") && strstr(out, "SteamNX 1.2.2, an older version"));
        logshare_crash_detail("x.log", "no id", 5, out, sizeof(out));
        assert(!strcmp(out, "Written unknown time"));
    }
    puts("pe_info tests passed");
    return 0;
}
